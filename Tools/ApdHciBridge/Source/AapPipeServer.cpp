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
    HANDLE pipe = CreateInstance();
    if (pipe == INVALID_HANDLE_VALUE) {
        error = "CreateNamedPipe failed: " + std::to_string(GetLastError());
        return false;
    }
    _thread = std::thread([this, pipe] {
        while (WaitForSingleObject(_stop, 0) != WAIT_OBJECT_0) {
            Serve(pipe); // returns disconnected, ready for the next client
        }
        CloseHandle(pipe);
    });
    Log("AAP pipe: listening");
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
        Log("AAP pipe: refused a client outside the console session ({} vs {})", clientSession,
            consoleSession);
        DisconnectNamedPipe(pipe);
        cleanup();
        WaitForSingleObject(_stop, 100);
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
        const DWORD which = WaitForMultipleObjects(3, waits, FALSE, INFINITE);
        if (which == WAIT_OBJECT_0 + 2) {
            break;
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
