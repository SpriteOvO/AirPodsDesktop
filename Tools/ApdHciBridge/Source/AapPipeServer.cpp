#include "AapPipeServer.h"

#include "AapPipeProtocol.h"
#include "Log.h"

#include <sddl.h>

namespace Bridge {

namespace {

// SYSTEM and administrators: full; interactive users: read and write. Protected: nothing is
// inherited.
constexpr wchar_t kSddl[] = L"D:P(A;;GA;;;SY)(A;;GA;;;BA)(A;;GRGW;;;IU)";
constexpr DWORD kBufferSize = 4096;
constexpr DWORD kWriteTimeoutMs = 2000;
// How often a connected client's session is compared with the console session again.
constexpr DWORD kSessionCheckMs = 1000;
// How often the pipe name is tried again while another program holds it.
constexpr DWORD kClaimRetryMs = 5000;
// A refused client can reconnect as fast as it likes; its refusals are logged this often at most.
constexpr ULONGLONG kRefusalLogIntervalMs = 60'000;

} // namespace

AapPipeServer::AapPipeServer(SendHandler onSend, GreetHandler onConnect)
    : _onSend{std::move(onSend)}, _onConnect{std::move(onConnect)}
{
}

AapPipeServer::~AapPipeServer()
{
    Stop();
    if (_stop != nullptr) {
        CloseHandle(_stop);
    }
    if (_queued != nullptr) {
        CloseHandle(_queued);
    }
    if (_security != nullptr) {
        LocalFree(_security);
    }
}

bool AapPipeServer::Start(std::string &error)
{
    PSECURITY_DESCRIPTOR sd = nullptr;
    if (!ConvertStringSecurityDescriptorToSecurityDescriptorW(kSddl, SDDL_REVISION_1, &sd, nullptr))
    {
        error = "security descriptor: " + std::to_string(GetLastError());
        return false;
    }
    _security = sd;
    _stop = CreateEventW(nullptr, TRUE, FALSE, nullptr);
    _queued = CreateEventW(nullptr, FALSE, FALSE, nullptr);
    if (_stop == nullptr || _queued == nullptr) {
        error = "CreateEvent failed";
        return false;
    }
    // One instance for the bridge's whole life, created with FILE_FLAG_FIRST_PIPE_INSTANCE: it
    // claims the name (so nobody else can serve it, not even another bridge), and it is never
    // closed between clients, only disconnected, so there is no moment without it in which
    // another process could create the name with its own security descriptor.
    //
    // If the name is already taken (a program that created it before the bridge started), the
    // thread keeps trying: the bridge runs for weeks, and giving up once would leave the app
    // without its link until an administrator restarted the task. The app does not trust such a
    // pipe meanwhile (it checks the owner).
    _thread = std::thread([this] {
        HANDLE pipe = INVALID_HANDLE_VALUE;
        bool reported = false;
        while (WaitForSingleObject(_stop, 0) != WAIT_OBJECT_0) {
            if (pipe == INVALID_HANDLE_VALUE) {
                pipe = CreateInstance();
                if (pipe == INVALID_HANDLE_VALUE) {
                    if (!reported) {
                        Log("AAP pipe: cannot claim the name ({}); another program holds it. "
                            "Retrying every {} s",
                            GetLastError(), kClaimRetryMs / 1000);
                        reported = true;
                    }
                    WaitForSingleObject(_stop, kClaimRetryMs);
                    continue;
                }
                Log("AAP pipe: listening");
            }
            Serve(pipe); // returns disconnected, ready for the next client
        }
        if (pipe != INVALID_HANDLE_VALUE) {
            CloseHandle(pipe);
        }
    });
    return true;
}

void AapPipeServer::Stop()
{
    if (_stop != nullptr) {
        SetEvent(_stop);
    }
    if (_thread.joinable()) {
        _thread.join();
    }
}

void AapPipeServer::Publish(std::vector<uint8_t> message)
{
    if (!_clientConnected) {
        return;
    }
    {
        std::lock_guard lock(_queueMutex);
        if (_queue.size() >= 1024) {
            _queue.pop_front(); // a client that does not read loses the oldest
        }
        _queue.push_back(std::move(message));
    }
    SetEvent(_queued);
}

HANDLE AapPipeServer::CreateInstance()
{
    SECURITY_ATTRIBUTES sa{sizeof(sa), _security, FALSE};
    return CreateNamedPipeW(
        AapPipe::kPipeName,
        PIPE_ACCESS_DUPLEX | FILE_FLAG_OVERLAPPED | FILE_FLAG_FIRST_PIPE_INSTANCE,
        PIPE_TYPE_BYTE | PIPE_READMODE_BYTE | PIPE_WAIT | PIPE_REJECT_REMOTE_CLIENTS, 1,
        kBufferSize, kBufferSize, 0, &sa);
}

bool AapPipeServer::WriteAll(HANDLE pipe, const std::vector<uint8_t> &bytes)
{
    OVERLAPPED ov{};
    ov.hEvent = CreateEventW(nullptr, TRUE, FALSE, nullptr);
    DWORD written = 0;
    bool ok = WriteFile(pipe, bytes.data(), static_cast<DWORD>(bytes.size()), nullptr, &ov) ||
              GetLastError() == ERROR_IO_PENDING;
    if (ok) {
        if (WaitForSingleObject(ov.hEvent, kWriteTimeoutMs) != WAIT_OBJECT_0) {
            CancelIoEx(pipe, &ov);
            GetOverlappedResult(pipe, &ov, &written, TRUE);
            ok = false;
        }
        else {
            ok = GetOverlappedResult(pipe, &ov, &written, FALSE) && written == bytes.size();
        }
    }
    CloseHandle(ov.hEvent);
    return ok;
}

void AapPipeServer::Serve(HANDLE pipe)
{
    OVERLAPPED ov{};
    ov.hEvent = CreateEventW(nullptr, TRUE, FALSE, nullptr);
    const auto cleanup = [&] { CloseHandle(ov.hEvent); };

    // Wait for a client.
    if (!ConnectNamedPipe(pipe, &ov)) {
        const DWORD err = GetLastError();
        if (err == ERROR_IO_PENDING) {
            const HANDLE waits[] = {ov.hEvent, _stop};
            if (WaitForMultipleObjects(2, waits, FALSE, INFINITE) != WAIT_OBJECT_0) {
                CancelIoEx(pipe, &ov);
                DWORD ignored = 0;
                GetOverlappedResult(pipe, &ov, &ignored, TRUE);
                cleanup();
                return;
            }
            DWORD ignored = 0;
            if (!GetOverlappedResult(pipe, &ov, &ignored, FALSE)) {
                DisconnectNamedPipe(pipe); // ready the same instance for the next client
                cleanup();
                return;
            }
        }
        else if (err != ERROR_PIPE_CONNECTED) {
            // e.g. a client that connected and left before we looked (ERROR_NO_DATA).
            DisconnectNamedPipe(pipe);
            cleanup();
            WaitForSingleObject(_stop, 100);
            return;
        }
    }

    // Only the user at the console. The DACL lets any interactive user open the pipe, which
    // includes other users signed in through fast user switching; they must not read the
    // AirPods' state or change their settings.
    ULONG clientSession = 0;
    const DWORD consoleSession = WTSGetActiveConsoleSessionId();
    if (!GetNamedPipeClientSessionId(pipe, &clientSession) || clientSession != consoleSession) {
        // No pause here: with one instance, every moment spent not listening is a moment the
        // console user's app finds the pipe busy, and a refused client could keep it that way.
        ++_refusedSinceLog;
        const ULONGLONG now = GetTickCount64();
        if (_lastRefusalLogMs == 0 || now - _lastRefusalLogMs >= kRefusalLogIntervalMs) {
            Log("AAP pipe: refused {} client(s) outside the console session (last: {} vs {})",
                _refusedSinceLog, clientSession, consoleSession);
            _lastRefusalLogMs = now;
            _refusedSinceLog = 0;
        }
        DisconnectNamedPipe(pipe);
        cleanup();
        return;
    }

    {
        std::lock_guard lock(_queueMutex);
        _queue.clear();
    }
    _clientConnected = true;
    Log("AAP pipe: app connected");

    bool alive = true;
    for (const auto &message : _onConnect()) {
        alive = alive && WriteAll(pipe, message);
    }

    std::vector<uint8_t> rx;
    uint8_t chunk[kBufferSize];
    bool reading = false;
    while (alive) {
        if (!reading) {
            ResetEvent(ov.hEvent);
            if (!ReadFile(pipe, chunk, sizeof(chunk), nullptr, &ov) &&
                GetLastError() != ERROR_IO_PENDING)
            {
                break;
            }
            reading = true;
        }
        const HANDLE waits[] = {ov.hEvent, _queued, _stop};
        const DWORD which = WaitForMultipleObjects(3, waits, FALSE, kSessionCheckMs);
        if (which == WAIT_OBJECT_0 + 2) {
            break;
        }
        // The check at connect is not enough: after fast user switching the client keeps its
        // handle, and would go on reading the next user's AirPods state and changing their
        // settings. Checked before anything is written to it or accepted from it.
        if (WTSGetActiveConsoleSessionId() != clientSession) {
            Log("AAP pipe: the client's session is no longer at the console; disconnecting");
            break;
        }
        if (which == WAIT_TIMEOUT) {
            continue;
        }
        if (which == WAIT_OBJECT_0 + 1) {
            std::deque<std::vector<uint8_t>> out;
            {
                std::lock_guard lock(_queueMutex);
                out.swap(_queue);
            }
            for (const auto &message : out) {
                if (!WriteAll(pipe, message)) {
                    alive = false;
                    break;
                }
            }
            continue;
        }
        DWORD got = 0;
        reading = false;
        if (!GetOverlappedResult(pipe, &ov, &got, FALSE) || got == 0) {
            break;
        }
        rx.insert(rx.end(), chunk, chunk + got);
        // Complete messages only; anything malformed ends the connection.
        while (rx.size() >= AapPipe::kHeaderSize) {
            const auto header = AapPipe::ParseHeader(rx);
            if (!header || header->type != AapPipe::Type::SendAap) {
                Log("AAP pipe: bad message from the app; disconnecting");
                alive = false;
                break;
            }
            if (rx.size() < AapPipe::kHeaderSize + header->length) {
                break;
            }
            const std::span<const uint8_t> payload(
                rx.data() + AapPipe::kHeaderSize, header->length);
            const uint8_t accepted = _onSend(payload) ? 1 : 0;
            alive = WriteAll(pipe, AapPipe::Encode(AapPipe::Type::SendResult, {&accepted, 1}));
            rx.erase(rx.begin(), rx.begin() + AapPipe::kHeaderSize + header->length);
            if (!alive) {
                break;
            }
        }
    }
    if (reading) {
        CancelIoEx(pipe, &ov);
        DWORD ignored = 0;
        GetOverlappedResult(pipe, &ov, &ignored, TRUE);
    }
    _clientConnected = false;
    DisconnectNamedPipe(pipe);
    Log("AAP pipe: app disconnected");
    cleanup();
}

} // namespace Bridge
