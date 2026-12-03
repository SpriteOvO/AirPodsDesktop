#include "UsbIpServer.h"

#include "Log.h"

#include <ws2tcpip.h>

#include <iphlpapi.h>

#include <algorithm>
#include <chrono>
#include <span>

namespace Bridge {

namespace {

#ifndef CREATE_WAITABLE_TIMER_HIGH_RESOLUTION
    #define CREATE_WAITABLE_TIMER_HIGH_RESOLUTION 0x00000002 // Windows 10 1803 and later
#endif

constexpr ULONG_PTR kQuitKey = 1;
constexpr uint32_t kMaxIsoPackets = 1024;
// What one session may have in flight at once (URBs issued and not yet completed).
constexpr size_t kMaxPendingUrbs = 1024;
constexpr size_t kMaxPendingBytes = 64 * 1024 * 1024;

bool RecvAll(SOCKET s, void *buffer, size_t length)
{
    auto *p = static_cast<char *>(buffer);
    while (length > 0) {
        const int chunk = static_cast<int>(std::min<size_t>(length, 1 << 20));
        const int got = recv(s, p, chunk, 0);
        if (got <= 0) {
            return false;
        }
        p += got;
        length -= static_cast<size_t>(got);
    }
    return true;
}

bool SendAll(SOCKET s, const uint8_t *data, size_t length)
{
    while (length > 0) {
        const int chunk = static_cast<int>(std::min<size_t>(length, 1 << 20));
        const int sent = send(s, reinterpret_cast<const char *>(data), chunk, 0);
        if (sent <= 0) {
            return false;
        }
        data += sent;
        length -= static_cast<size_t>(sent);
    }
    return true;
}

// The system interrupt time in microseconds, the clock usbip-win2 derives frame numbers from
// (IsoPacing.h). Precise, not the tick-granular QueryInterruptTime. Nothing before Windows 10.
std::optional<int64_t> BusTimeUs()
{
    using Fn = void(WINAPI *)(PULONGLONG);
    static const auto fn = reinterpret_cast<Fn>(reinterpret_cast<void *>(
        GetProcAddress(GetModuleHandleW(L"kernelbase.dll"), "QueryInterruptTimePrecise")));
    if (fn == nullptr) {
        return std::nullopt;
    }
    ULONGLONG t = 0;
    fn(&t);
    return static_cast<int64_t>(t / 10); // 100 ns units
}

const char *DirName(uint32_t direction)
{
    return direction == UsbIp::kDirIn ? "IN" : "OUT";
}

// The process that owns the other end of an accepted loopback connection, from the TCP table.
// usbip-win2 connects from its kernel driver, so its end belongs to the System process.
constexpr DWORD kSystemProcessId = 4;

std::optional<DWORD> PeerProcessId(SOCKET s)
{
    sockaddr_in peer{};
    sockaddr_in self{};
    int peerLen = sizeof(peer);
    int selfLen = sizeof(self);
    if (getpeername(s, reinterpret_cast<sockaddr *>(&peer), &peerLen) == SOCKET_ERROR ||
        getsockname(s, reinterpret_cast<sockaddr *>(&self), &selfLen) == SOCKET_ERROR)
    {
        return std::nullopt;
    }
    std::vector<uint8_t> buffer(16 * 1024);
    for (int attempt = 0; attempt < 4; ++attempt) {
        auto size = static_cast<ULONG>(buffer.size());
        const DWORD result = GetExtendedTcpTable(
            buffer.data(), &size, FALSE, AF_INET, TCP_TABLE_OWNER_PID_CONNECTIONS, 0);
        if (result == ERROR_INSUFFICIENT_BUFFER) {
            buffer.resize(size + 4096);
            continue;
        }
        if (result != NO_ERROR) {
            return std::nullopt;
        }
        const auto *table = reinterpret_cast<const MIB_TCPTABLE_OWNER_PID *>(buffer.data());
        for (DWORD i = 0; i < table->dwNumEntries; ++i) {
            const auto &row = table->table[i];
            // The peer's own row: its local end is our remote end. Ports sit in the low 16 bits,
            // in network byte order.
            if (row.dwLocalAddr == peer.sin_addr.s_addr &&
                static_cast<u_short>(row.dwLocalPort) == peer.sin_port &&
                row.dwRemoteAddr == self.sin_addr.s_addr &&
                static_cast<u_short>(row.dwRemotePort) == self.sin_port)
            {
                return row.dwOwningPid;
            }
        }
        return std::nullopt;
    }
    return std::nullopt;
}

void SetReceiveTimeout(SOCKET s, DWORD milliseconds)
{
    setsockopt(
        s, SOL_SOCKET, SO_RCVTIMEO, reinterpret_cast<const char *>(&milliseconds),
        sizeof(milliseconds));
}

// How long a connection may take to send its request before the accept loop moves on.
constexpr DWORD kHandshakeTimeoutMs = 5000;

} // namespace

UsbIpServer::UsbIpServer(WinUsbDevice &device, Options options)
    : _device{device}, _options{std::move(options)}, _exported{device.Describe(_options.busId)}
{
    if (_options.testProductId) {
        Log("TEST: reporting idProduct {:04x} instead of {:04x}", *_options.testProductId,
            _exported.idProduct);
        _exported.idProduct = *_options.testProductId;
    }
    if (_options.injectAap) {
        _injector.emplace(*_options.injectAap);
    }
    for (const auto &iface : _device.Configuration().interfaces) {
        for (const auto &alt : iface.altSettings) {
            for (const auto &ep : alt.endpoints) {
                _endpointAddresses.push_back(ep.address);
            }
        }
    }
}

UsbIpServer::~UsbIpServer()
{
    Stop();
    if (_injectorThread.joinable()) {
        _injectorWake.notify_all();
        _injectorThread.join();
    }
    if (_gateThread.joinable()) {
        _gateWake.notify_all();
        _gateThread.join();
    }
    if (_isoReleaseThread.joinable()) {
        SetEvent(_isoWake);
        _isoReleaseThread.join();
    }
    for (HANDLE h : {_isoWake, _isoTimer}) {
        if (h != nullptr) {
            CloseHandle(h);
        }
    }
    if (_completionThread.joinable()) {
        PostQueuedCompletionStatus(_iocp, 0, kQuitKey, nullptr);
        _completionThread.join();
    }
    if (_iocp != nullptr) {
        CloseHandle(_iocp);
    }
    if (_wsaStarted) {
        WSACleanup();
    }
}

bool UsbIpServer::Start(std::string &error)
{
    WSADATA wsa{};
    if (WSAStartup(MAKEWORD(2, 2), &wsa) != 0) {
        error = "WSAStartup failed";
        return false;
    }
    _wsaStarted = true;

    _iocp = CreateIoCompletionPort(_device.FileHandle(), nullptr, 0, 1);
    if (_iocp == nullptr) {
        error = "CreateIoCompletionPort failed: " + std::to_string(GetLastError());
        return false;
    }
    _completionThread = std::thread([this] { CompletionLoop(); });

    _isoWake = CreateEventW(nullptr, FALSE, FALSE, nullptr);
    // High resolution, so a held answer goes out within a millisecond of its time; a default
    // timer may wake up to 15.6 ms late.
    _isoTimer = CreateWaitableTimerExW(
        nullptr, nullptr, CREATE_WAITABLE_TIMER_HIGH_RESOLUTION, TIMER_ALL_ACCESS);
    if (_isoTimer == nullptr) {
        _isoTimer = CreateWaitableTimerExW(nullptr, nullptr, 0, TIMER_ALL_ACCESS);
    }
    if (_isoWake == nullptr || _isoTimer == nullptr) {
        error = "CreateEvent/CreateWaitableTimer failed: " + std::to_string(GetLastError());
        return false;
    }
    _isoReleaseThread = std::thread([this] { IsoReleaseLoop(); });
    _gateThread = std::thread([this] { GateTimerLoop(); });

    // The caller's socket (LoopbackListener.h): bound for the life of the process, so the port
    // is not free for another program between two sessions.
    _listen = _options.listener;
    if (_listen == INVALID_SOCKET) {
        error = "no listening socket";
        return false;
    }
    Log("listening on 127.0.0.1:{} as busid {} ({:04x}:{:04x}, speed {}, {} interface(s))",
        _options.port, _options.busId, _exported.idVendor, _exported.idProduct,
        static_cast<uint32_t>(_exported.speed), _exported.interfaces.size());
    if (_injector) {
        Log("AAP: injection on (I8); the peer address is set but not logged");
        _injectorThread = std::thread([this] { InjectorTimerLoop(); });
        _pipe = _options.pipe;
    }
    return true;
}

bool UsbIpServer::OnAppSdu(std::span<const uint8_t> sdu)
{
    std::lock_guard lock(_mutex);
    if (!_injector) {
        return false;
    }
    const bool accepted = _injector->SendAppSdu(sdu);
    if (accepted) {
        // Not every setting is echoed as a new 0x0009 (AirPods 5 answers some with
        // 0x004B/0x004C), so the replay keeps what was sent, or a reconnecting app
        // would get the old value.
        _replay.Put(sdu);
    }
    SendProxyReadyLocked();
    FlushInjectorLogLocked();
    return accepted;
}

std::vector<std::vector<uint8_t>> UsbIpServer::AppGreeting()
{
    std::lock_guard lock(_mutex);
    std::vector<std::vector<uint8_t>> greet;
    greet.push_back(AapPipe::EncodeStatus(_publishedUp, _publishedPeer));
    for (const auto &sdu : _replay.All()) {
        greet.push_back(AapPipe::Encode(AapPipe::Type::AapPacket, sdu));
    }
    return greet;
}

bool UsbIpServer::HasClient()
{
    std::lock_guard lock(_mutex);
    return _client != INVALID_SOCKET && !_sessionBroken;
}

void UsbIpServer::Stop()
{
    if (_stopping.exchange(true)) {
        return;
    }
    // Run() polls _stopping between accepts; the listening socket is the caller's and stays open.
    std::lock_guard lock(_mutex);
    if (_client != INVALID_SOCKET) {
        shutdown(_client, SD_BOTH); // unblocks recv() in the session
    }
    _injectorWake.notify_all();
    _gateWake.notify_all();
    if (_isoWake != nullptr) {
        SetEvent(_isoWake);
    }
}

void UsbIpServer::Run()
{
    while (!_stopping) {
        // Wait in short steps so Stop() takes effect without closing the shared socket.
        fd_set readable;
        FD_ZERO(&readable);
        FD_SET(_listen, &readable);
        timeval step{0, 200'000};
        const int ready = select(0, &readable, nullptr, nullptr, &step);
        if (ready == 0) {
            continue;
        }
        if (ready == SOCKET_ERROR) {
            if (!_stopping) {
                Log("waiting for a connection failed: {}", WSAGetLastError());
            }
            break;
        }
        sockaddr_in peer{};
        int peerLen = sizeof(peer);
        const SOCKET s = accept(_listen, reinterpret_cast<sockaddr *>(&peer), &peerLen);
        if (s == INVALID_SOCKET) {
            if (!_stopping) {
                Log("accept failed: {}", WSAGetLastError());
            }
            break;
        }
        BOOL noDelay = TRUE;
        setsockopt(
            s, IPPROTO_TCP, TCP_NODELAY, reinterpret_cast<const char *>(&noDelay), sizeof(noDelay));
        HandleConnection(s);
        if (_stopping) {
            // Abortive close: no TIME_WAIT on our side, so a --persist restart can bind the
            // port again at once (SO_EXCLUSIVEADDRUSE refuses while TIME_WAIT entries remain).
            linger abort{1, 0};
            setsockopt(
                s, SOL_SOCKET, SO_LINGER, reinterpret_cast<const char *>(&abort), sizeof(abort));
        }
        closesocket(s);
    }
}

void UsbIpServer::HandleConnection(SOCKET s)
{
    // One thread accepts and serves, so a connection that never sends its request must not hold
    // it: the real client could not attach until that connection closed.
    SetReceiveTimeout(s, kHandshakeTimeoutMs);
    uint8_t raw[UsbIp::kOpHeaderSize];
    if (!RecvAll(s, raw, sizeof(raw))) {
        return;
    }
    const auto op = UsbIp::ParseOpHeader(raw);
    if (op->version != UsbIp::kProtocolVersion) {
        Log("client speaks protocol {:04x}, we speak {:04x}; continuing", op->version,
            UsbIp::kProtocolVersion);
    }

    if (op->code == static_cast<uint16_t>(UsbIp::OpCode::ReqDevList)) {
        Log("OP_REQ_DEVLIST");
        const auto reply = UsbIp::EncodeDevListReply({_exported});
        SendAll(s, reply.data(), reply.size());
        return;
    }
    if (op->code == static_cast<uint16_t>(UsbIp::OpCode::ReqImport)) {
        uint8_t busIdRaw[UsbIp::kBusIdSize];
        if (!RecvAll(s, busIdRaw, sizeof(busIdRaw))) {
            return;
        }
        const auto busId = UsbIp::ParseBusId(busIdRaw);
        if (busId != _options.busId) {
            Log("OP_REQ_IMPORT for unknown busid '{}'", busId);
            const auto reply = UsbIp::EncodeImportReply(nullptr);
            SendAll(s, reply.data(), reply.size());
            return;
        }
        // An import hands over raw access to the radio (every HCI command, every link). Loopback
        // alone lets any local process ask for it, so only the usbip-win2 driver may: its
        // connection is made in the kernel and belongs to the System process.
        if (!_options.allowAnyPeer) {
            const auto owner = PeerProcessId(s);
            if (owner != kSystemProcessId) {
                Log("OP_REQ_IMPORT refused: the connection belongs to {}, not to the kernel "
                    "USB/IP client",
                    owner ? "process " + std::to_string(*owner)
                          : std::string{"an unknown process"});
                const auto reply = UsbIp::EncodeImportReply(nullptr);
                SendAll(s, reply.data(), reply.size());
                return;
            }
        }
        Log("OP_REQ_IMPORT {}: device attached", busId);
        const auto reply = UsbIp::EncodeImportReply(&_exported);
        if (SendAll(s, reply.data(), reply.size())) {
            SetReceiveTimeout(s, 0); // a session waits for the client as long as it stays
            RunUrbSession(s);
        }
        return;
    }
    Log("unknown op code {:04x}; closing", op->code);
}

void UsbIpServer::RunUrbSession(SOCKET s)
{
    {
        std::lock_guard lock(_mutex);
        _client = s;
        _sessionBroken = false;
        _resetSucceeded = false;
        _recipientRewrites = 0;
        _controlTraceLines = 0;
        _scoPacer.Reset();
        _outPacer.Reset();
        ResetScoDiagnosticsLocked();
        _heldIso.clear();
        _gate.Reset();
        _heldCommands.clear();
        _orphanIn.clear();
        _diagLines = 0;
        _eventReadCancelledMs = -1;
        _gateStallLogged = false;
        if (_injector) {
            _injector->Reset();
        }
    }
    {
        std::lock_guard lock(_traceMutex);
        _aclHandles.clear();
    }

    uint8_t header[UsbIp::kUrbHeaderSize];
    while (!_stopping && RecvAll(s, header, sizeof(header))) {
        const auto base = UsbIp::ParseBasicHeader(header);
        if (base->command == UsbIp::Command::CmdSubmit) {
            const auto cmd = UsbIp::ParseCmdSubmit(header);
            if (cmd.transferBufferLength > UsbIp::kMaxTransferLength) {
                Log("seq {}: transfer length {} exceeds the cap; dropping the session",
                    cmd.base.seqnum, cmd.transferBufferLength);
                break;
            }
            // The per-transfer cap alone lets a session park any number of 16 MiB buffers on
            // an endpoint that never answers. A Bluetooth host keeps a few dozen small
            // transfers in flight; far beyond that the session is not one.
            {
                std::lock_guard lock(_mutex);
                size_t bytes = cmd.transferBufferLength;
                for (const auto &entry : _pending) {
                    bytes += entry.second->buffer.size();
                }
                if (_pending.size() >= kMaxPendingUrbs || bytes > kMaxPendingBytes) {
                    Log("seq {}: {} transfer(s) and {} byte(s) in flight exceed the cap; dropping "
                        "the session",
                        cmd.base.seqnum, _pending.size(), bytes);
                    break;
                }
            }
            std::vector<uint8_t> outData;
            if (cmd.base.direction == UsbIp::kDirOut && cmd.transferBufferLength > 0) {
                outData.resize(cmd.transferBufferLength);
                if (!RecvAll(s, outData.data(), outData.size())) {
                    break;
                }
            }
            std::vector<UsbIp::IsoPacketDescriptor> iso;
            if (cmd.HasIsoPackets()) {
                if (cmd.numberOfPackets > kMaxIsoPackets) {
                    Log("seq {}: {} iso packets; dropping the session", cmd.base.seqnum,
                        cmd.numberOfPackets);
                    break;
                }
                std::vector<uint8_t> isoDesc(cmd.numberOfPackets * UsbIp::kIsoDescriptorSize);
                if (!RecvAll(s, isoDesc.data(), isoDesc.size())) {
                    break;
                }
                iso = UsbIp::ParseIsoDescriptors(isoDesc);
            }
            HandleSubmit(cmd, std::move(outData), iso);
        }
        else if (base->command == UsbIp::Command::CmdUnlink) {
            HandleUnlink(UsbIp::ParseCmdUnlink(header));
        }
        else {
            Log("unexpected command {}; dropping the session",
                static_cast<uint32_t>(base->command));
            break;
        }
    }

    // Detach: cancel everything that is still on the device, wait for the completions, and only
    // then forget the socket so no reply is written to a closed connection.
    Log("session ended; cancelling outstanding transfers");
    {
        std::lock_guard lock(_mutex);
        _sessionBroken = true;
        DropHeldScoLocked(false);
    }
    _device.AbortAll();
    {
        std::unique_lock lock(_mutex);
        if (!_drained.wait_for(lock, std::chrono::seconds(5), [this] { return _pending.empty(); }))
        {
            Log("{} transfer(s) did not complete after cancel", _pending.size());
        }
        _heldIso.clear(); // answers for a client that is gone
        _heldCommands.clear();
        _gate.Reset();
        _orphanIn.clear();
        _client = INVALID_SOCKET;
    }
}

void UsbIpServer::HandleSubmit(
    const UsbIp::CmdSubmit &cmd, std::vector<uint8_t> outData,
    std::span<const UsbIp::IsoPacketDescriptor> iso)
{
    auto urb = std::make_unique<PendingUrb>();
    urb->slot.seqnum = cmd.base.seqnum;
    urb->seqnum = cmd.base.seqnum;
    urb->direction = cmd.base.direction;
    urb->ep = cmd.base.ep;
    urb->startFrame = cmd.startFrame;
    urb->numberOfPackets = cmd.numberOfPackets;
    if (cmd.base.direction == UsbIp::kDirIn) {
        urb->buffer.resize(cmd.transferBufferLength);
    }
    else {
        urb->buffer = std::move(outData);
    }

    if (cmd.base.ep == 0) {
        HandleControl(std::move(urb), cmd);
        return;
    }

    const uint8_t address = static_cast<uint8_t>(
        (cmd.base.ep & 0x0F) | (cmd.base.direction == UsbIp::kDirIn ? 0x80 : 0));
    const auto pipe = _device.FindPipe(address);
    if (!pipe) {
        Log("seq {}: no endpoint {:02x} in the current alternate settings", cmd.base.seqnum,
            address);
        CompleteImmediately(cmd, UsbIp::Errno::kInval, iso);
        return;
    }
    if (pipe->endpoint.type == UsbDesc::TransferType::Isochronous || cmd.HasIsoPackets()) {
        HandleIso(std::move(urb), cmd, *pipe, address, iso);
        return;
    }

    // HCI events arrive on the interrupt IN endpoint (Bluetooth Core, Vol 4, Part B).
    urb->hciEvent = cmd.base.direction == UsbIp::kDirIn &&
                    pipe->endpoint.type == UsbDesc::TransferType::Interrupt;
    // ACL data is on the bulk endpoints: host-to-controller traced now, the other way on
    // completion.
    const bool bulk = pipe->endpoint.type == UsbDesc::TransferType::Bulk;
    urb->aclIn = bulk && cmd.base.direction == UsbIp::kDirIn;
    if (_options.hciTrace && bulk && cmd.base.direction != UsbIp::kDirIn) {
        TraceAcl(urb->buffer, true);
    }
    urb->pipeHandle = pipe->handle;
    urb->pipeAddress = address;

    auto *raw = urb.get();
    const auto handle = pipe->handle;
    const auto length = static_cast<ULONG>(raw->buffer.size());
    if (_injector && bulk && cmd.base.direction != UsbIp::kDirIn) {
        // With injection on, the host's ACL and the proxy's share the controller's buffers, so
        // recording the owner, issuing the write and sending whatever the proxy has ready
        // happen under one lock, in the order the controller will see them.
        std::lock_guard lock(_mutex);
        _injector->OnHostAcl(raw->buffer);
        IssueLocked(std::move(urb), "WritePipe", [=](OVERLAPPED *ov) {
            return WinUsb_WritePipe(handle, address, raw->buffer.data(), length, nullptr, ov);
        });
        SendProxyReadyLocked();
        return;
    }
    if (cmd.base.direction == UsbIp::kDirIn) {
        {
            std::lock_guard lock(_mutex);
            if (raw->hciEvent && _eventReadCancelledMs >= 0) {
                DiagLocked(
                    "seq {}: the host reads events again, {} ms after it cancelled its read",
                    cmd.base.seqnum, NowMs() - _eventReadCancelledMs);
                _eventReadCancelledMs = -1;
                _gate.Extend(NowMs()); // the answer could not arrive while nobody read
                _gateWake.notify_all();
            }
            if (AnswerFromOrphanLocked(*raw, address)) {
                return;
            }
        }
        IssueOrFail(std::move(urb), "ReadPipe", [=](OVERLAPPED *ov) {
            return WinUsb_ReadPipe(handle, address, raw->buffer.data(), length, nullptr, ov);
        });
    }
    else {
        IssueOrFail(std::move(urb), "WritePipe", [=](OVERLAPPED *ov) {
            return WinUsb_WritePipe(handle, address, raw->buffer.data(), length, nullptr, ov);
        });
    }
}

void UsbIpServer::HandleIso(
    std::unique_ptr<PendingUrb> urb, const UsbIp::CmdSubmit &cmd, const WinUsbDevice::Pipe &pipe,
    uint8_t address, std::span<const UsbIp::IsoPacketDescriptor> iso)
{
    const auto fail = [&](int32_t status, const char *what, DWORD err) {
        {
            std::lock_guard lock(_mutex);
            ++_isoStats.failed;
            _isoStats.lastFailure = status;
            if (_isoStats.failed <= 3) {
                Log("seq {}: isochronous {} on {:02x} failed: win32 {} ({} packets, {} bytes)",
                    cmd.base.seqnum, what, address, err, iso.size(), cmd.transferBufferLength);
            }
            LogIsoStatsLocked();
        }
        PaceIsoFailure(iso.size());
        CompleteImmediately(cmd, status, iso);
    };

    if (pipe.endpoint.type != UsbDesc::TransferType::Isochronous || !cmd.HasIsoPackets() ||
        iso.empty() || urb->buffer.empty())
    {
        fail(UsbIp::Errno::kInval, "request", ERROR_INVALID_PARAMETER);
        return;
    }

    urb->iso = true;
    urb->isoRequested.assign(iso.begin(), iso.end());
    WINUSB_ISOCH_BUFFER_HANDLE buffer = nullptr;
    // PipeID is the endpoint address, as returned by WinUsb_QueryPipeEx.
    if (!WinUsb_RegisterIsochBuffer(
            pipe.handle, address, urb->buffer.data(), static_cast<ULONG>(urb->buffer.size()),
            &buffer))
    {
        const DWORD err = GetLastError();
        fail(MapWin32ErrorToErrno(err), "RegisterIsochBuffer", err);
        return;
    }
    urb->isoBuffer = buffer;

    // ContinueStream = FALSE: each URB starts as soon as possible. Gaps between URBs are
    // tolerated; a TRUE that cannot be honoured fails the transfer instead.
    auto *raw = urb.get();
    const auto length = static_cast<ULONG>(raw->buffer.size());
    const auto packets = static_cast<ULONG>(iso.size());
    if (cmd.base.direction == UsbIp::kDirIn) {
        raw->isoResults.resize(packets);
        IssueOrFail(std::move(urb), "ReadIsochPipeAsap", [=](OVERLAPPED *ov) {
            return WinUsb_ReadIsochPipeAsap(
                buffer, 0, length, FALSE, packets, raw->isoResults.data(), ov);
        });
    }
    else if (_options.paceSco) {
        // Held transfers go first, so the controller sees OUT in the order the host sent it.
        std::lock_guard lock(_mutex);
        const auto d = _scoPacer.Submit(length, NowMs());
        ReleaseHeldScoLocked(d.releaseHeld);
        DropOldestHeldScoLocked(d.dropHeld);
        if (d.sendNow) {
            IssueIsoOutLocked(std::move(urb));
        }
        else {
            _scoHeld.push_back(std::move(urb));
        }
    }
    else {
        // Answer no earlier than the packets would take natively, one per interval (IsoPacing.h).
        const auto speed = _device.Speed();
        const auto maxPerInterval = Iso::MaxBytesPerInterval(speed, pipe.endpoint.maxPacketSize);
        {
            std::lock_guard lock(_mutex);
            const int64_t now = NowUs();
            raw->submittedUs = now;
            raw->releaseUs = _outPacer.Schedule(
                now, iso.size(), Iso::PacketPeriodUs(speed, pipe.endpoint.interval));
            auto &s = _isoStats;
            s.outPackets += iso.size();
            for (const auto &p : iso) {
                s.outMinPacket = std::min(s.outMinPacket, p.length);
                s.outMaxPacket = std::max(s.outMaxPacket, p.length);
                // Counted only (ScoDiagnostics.h); the audio is neither kept nor logged.
                if (p.offset <= raw->buffer.size() && p.length <= raw->buffer.size() - p.offset) {
                    _scoOut.Feed(std::span<const uint8_t>(raw->buffer).subspan(p.offset, p.length));
                }
            }
            if (_lastOutSubmitUs.has_value()) {
                const int64_t gap = now - *_lastOutSubmitUs;
                s.outGapMinUs = std::min(s.outGapMinUs, gap);
                s.outGapMaxUs = std::max(s.outGapMaxUs, gap);
                s.outGapSumUs += gap;
                ++s.outGaps;
            }
            _lastOutSubmitUs = now;
            if (_lastOutStartFrame.has_value()) {
                const auto step = static_cast<int32_t>(cmd.startFrame - *_lastOutStartFrame);
                s.outFrameStepMin = std::min<int64_t>(s.outFrameStepMin, step);
                s.outFrameStepMax = std::max<int64_t>(s.outFrameStepMax, step);
            }
            _lastOutStartFrame = cmd.startFrame;
            constexpr uint32_t kUrbIsoAsap = 0x0002; // Linux URB_ISO_ASAP, as USB/IP carries it
            s.outAsap += (cmd.transferFlags & kUrbIsoAsap) != 0;
            // Answer when the transfer would have ended at the frame the client scheduled it for,
            // although usbip-win2 marked it ASAP (IsoPacing.h).
            if (const auto bus = BusTimeUs()) {
                if (const auto delay = Iso::FrameDelayUs(cmd.startFrame, iso.size(), *bus)) {
                    raw->releaseUs = std::max(raw->releaseUs, now + *delay);
                    ++s.outFrameTimed;
                    const auto ahead =
                        static_cast<int32_t>(cmd.startFrame - static_cast<uint32_t>(*bus / 1000));
                    s.outAheadMinMs = std::min<int64_t>(s.outAheadMinMs, ahead);
                    s.outAheadMaxMs = std::max<int64_t>(s.outAheadMaxMs, ahead);
                }
            }
            s.outPacked +=
                Iso::IntervalsWinUsbUses(raw->buffer.size(), maxPerInterval) < iso.size();
            s.outMaxPerInterval = maxPerInterval;
        }
        IssueOrFail(std::move(urb), "WriteIsochPipeAsap", [=](OVERLAPPED *ov) {
            return WinUsb_WriteIsochPipeAsap(buffer, 0, length, FALSE, ov);
        });
    }
}

void UsbIpServer::IssueIsoOutLocked(std::unique_ptr<PendingUrb> urb)
{
    auto *raw = urb.get();
    const auto seqnum = raw->seqnum;
    if (!_pending.try_emplace(seqnum, std::move(urb)).second) {
        Log("seq {}: duplicate in-flight seqnum; dropping the session", seqnum);
        ReleaseIsoLocked(*urb);
        _sessionBroken = true;
        if (_client != INVALID_SOCKET) {
            shutdown(_client, SD_BOTH);
        }
        return;
    }
    const auto length = static_cast<ULONG>(raw->buffer.size());
    if (WinUsb_WriteIsochPipeAsap(raw->isoBuffer, 0, length, FALSE, &raw->slot.ov) ||
        GetLastError() == ERROR_IO_PENDING)
    {
        return;
    }
    const DWORD err = GetLastError();
    auto node = _pending.extract(seqnum);
    if (_isoStats.failed < 3) {
        Log("seq {}: paced WriteIsochPipeAsap failed immediately: win32 {}", seqnum, err);
    }
    CompleteIsoLocked(*node.mapped(), MapWin32ErrorToErrno(err));
    _drained.notify_all();
}

void UsbIpServer::ReleaseHeldScoLocked(size_t count)
{
    for (; count > 0 && !_scoHeld.empty(); --count) {
        auto urb = std::move(_scoHeld.front());
        _scoHeld.pop_front();
        IssueIsoOutLocked(std::move(urb));
    }
}

void UsbIpServer::DropOldestHeldScoLocked(size_t count)
{
    for (; count > 0 && !_scoHeld.empty(); --count) {
        auto urb = std::move(_scoHeld.front());
        _scoHeld.pop_front();
        ReleaseIsoLocked(*urb);
        SendLocked(UsbIp::EncodeIsoOutCompletion(urb->seqnum, urb->startFrame, urb->isoRequested));
    }
}

void UsbIpServer::DropHeldScoLocked(bool answer)
{
    const int32_t status = MapWin32ErrorToErrno(ERROR_OPERATION_ABORTED);
    for (auto &urb : _scoHeld) {
        ReleaseIsoLocked(*urb);
        if (answer) {
            SendLocked(
                UsbIp::EncodeIsoFailure(urb->seqnum, status, urb->startFrame, urb->isoRequested));
        }
    }
    _scoHeld.clear();
    _scoPacer.Reset();
}

void UsbIpServer::PaceIsoFailure(size_t packets)
{
    // Answer a failed isochronous URB no sooner than its packets would have taken (1 ms each at
    // full speed). The client resubmits at once, so an instant failure spins: about 35,000
    // URBs per second on 2026-11-30. Blocking the session thread here is the throttle.
    Sleep(static_cast<DWORD>(std::clamp<size_t>(packets, 1, 16)));
}

void UsbIpServer::ReleaseIsoLocked(PendingUrb &urb)
{
    if (urb.isoBuffer != nullptr) {
        WinUsb_UnregisterIsochBuffer(urb.isoBuffer);
        urb.isoBuffer = nullptr;
    }
}

void UsbIpServer::LogIsoStatsLocked()
{
    const auto nowMs = std::chrono::duration_cast<std::chrono::milliseconds>(
                           std::chrono::steady_clock::now().time_since_epoch())
                           .count();
    auto &s = _isoStats;
    if (s.lastLogMs < 0) {
        s.lastLogMs = nowMs;
        return;
    }
    if (nowMs - s.lastLogMs < 5000) {
        return;
    }
    s.lastLogMs = nowMs;
    if (s.inDone == 0 && s.outDone == 0 && s.failed == 0) {
        return;
    }
    Log("iso (5 s): IN {} URBs, {} packets, {} bytes, {} packet errors; OUT {} URBs, {} packets, "
        "{} bytes; failed {} (last {})",
        s.inDone, s.inPackets, s.inBytes, s.inPacketErrors, s.outDone, s.outPackets, s.outBytes,
        s.failed, s.lastFailure);
    if (_options.paceSco) {
        const auto p = _scoPacer.TakeStats();
        Log("sco pacing (5 s): held {}, dropped {}, unpaced {}, waiting now {}", p.held, p.dropped,
            p.unpaced, _scoHeld.size());
    }
    if (s.outPackets > 0) {
        // Lengths only (IsoPacing.h): host packets shorter than the interval maximum make WinUSB
        // pack them, and the pacer is what keeps the rate.
        Log("iso OUT shape: packets {}-{} bytes, interval max {}; packed URBs {}; held {} "
            "answers, {} ms in all",
            s.outMinPacket, s.outMaxPacket, s.outMaxPerInterval, s.outPacked, s.outHeld,
            s.outHeldUs / 1000);
    }
    if (s.outGaps > 0) {
        Log("iso OUT timing: a URB every {} us ({}-{}); start_frame steps {} to {}; ASAP {} of {}; "
            "WinUSB done after {} us on average, {} at most",
            s.outGapSumUs / static_cast<int64_t>(s.outGaps), s.outGapMinUs, s.outGapMaxUs,
            s.outFrameStepMin, s.outFrameStepMax, s.outAsap, s.outDone + s.failed,
            s.outDone > 0 ? s.outDoneSumUs / static_cast<int64_t>(s.outDone) : 0, s.outDoneMaxUs);
    }
    if (s.outFrameTimed > 0) {
        Log("iso OUT frames: {} answered by their start frame, scheduled {} to {} ms ahead of the "
            "bus clock",
            s.outFrameTimed, s.outAheadMinMs, s.outAheadMaxMs);
    }
    const auto logSco = [](const char *direction, const Sco::FrameCounter::Counts &c) {
        if (c.packets == 0 && c.badHeaders == 0) {
            return;
        }
        Log("sco {}: {} packets ({}-{} bytes), mSBC {}: in order {}, repeated {}, skipped {}; "
            "audio same as the previous {}, as one of the last 8 {}; bad headers {}",
            direction, c.packets, c.packets > 0 ? c.minLength : 0, c.maxLength, c.msbc, c.inOrder,
            c.repeated, c.skipped, c.sameAsPrevious, c.repeatsRecent, c.badHeaders);
    };
    logSco("OUT", _scoOut.Take());
    logSco("IN", _scoIn.Take());
    const auto keep = s.lastLogMs;
    s = {};
    s.lastLogMs = keep;
}

void UsbIpServer::HandleControl(std::unique_ptr<PendingUrb> urb, const UsbIp::CmdSubmit &cmd)
{
    const auto setup = UsbIp::ParseSetup(cmd.setup);

    switch (UsbIp::ClassifySetup(setup)) {
    case UsbIp::SpecialRequest::ClearEndpointHalt: {
        const auto err = _device.ResetPipe(static_cast<uint8_t>(setup.index & 0xFF));
        Log("seq {}: CLEAR_FEATURE(HALT) ep {:02x} -> {}", cmd.base.seqnum, setup.index & 0xFF,
            err);
        CompleteImmediately(cmd, MapWin32ErrorToErrno(err));
        return;
    }
    case UsbIp::SpecialRequest::SetInterface: {
        const auto iface = static_cast<uint8_t>(setup.index & 0xFF);
        const auto alt = static_cast<uint8_t>(setup.value & 0xFF);
        // Linux flushes the endpoints of the old setting on SET_INTERFACE. WinUSB refuses the
        // switch with ERROR_BUSY while isochronous transfers or buffers are still on it (seen on
        // 2026-11-30 when SCO ended), so cancel them and wait for their completions first.
        {
            std::lock_guard lock(_mutex);
            DropHeldScoLocked(true);
        }
        _device.AbortInterface(iface);
        {
            std::unique_lock lock(_mutex);
            _drained.wait_for(lock, std::chrono::seconds(1), [this] {
                return std::none_of(
                    _pending.begin(), _pending.end(), [](const auto &p) { return p.second->iso; });
            });
            // The stream ends with the setting: answer what is held now, start the next clean.
            ReleaseHeldIsoLocked(true);
            _outPacer.Reset();
            ResetScoDiagnosticsLocked();
        }
        DWORD err = _device.SetAlternateSetting(iface, alt);
        for (int retry = 0; err == ERROR_BUSY && retry < 5; ++retry) {
            Sleep(20);
            err = _device.SetAlternateSetting(iface, alt);
        }
        Log("seq {}: SET_INTERFACE if {} alt {} -> {}", cmd.base.seqnum, iface, alt, err);
        CompleteImmediately(cmd, MapWin32ErrorToErrno(err));
        return;
    }
    case UsbIp::SpecialRequest::SetConfiguration: {
        // WinUSB cannot change the configuration. Accept the one it already selected.
        const bool same = setup.value == _device.Configuration().configurationValue;
        Log("seq {}: SET_CONFIGURATION {} -> {}", cmd.base.seqnum, setup.value,
            same ? "already selected" : "unsupported");
        CompleteImmediately(cmd, same ? 0 : UsbIp::Errno::kPipe);
        return;
    }
    case UsbIp::SpecialRequest::ResetDevice:
        // WinUSB has no port reset. Report success; I5 must check whether ibtusb relies on it.
        Log("seq {}: port reset requested; not supported through WinUSB, reporting success",
            cmd.base.seqnum);
        CompleteImmediately(cmd, 0);
        return;
    case UsbIp::SpecialRequest::None:
        break;
    }

    constexpr uint8_t kReqSetAddress = 0x05;
    if (setup.requestType == 0x00 && setup.request == kReqSetAddress) {
        Log("seq {}: SET_ADDRESS is handled by the host controller; ignoring", cmd.base.seqnum);
        CompleteImmediately(cmd, 0);
        return;
    }

    // WinUSB rewrites the low byte of wIndex to the interface of the handle used for
    // interface-recipient requests, so send those on the handle of the addressed interface.
    WINUSB_INTERFACE_HANDLE handle = _device.DefaultHandle();
    if (setup.Recipient() == 0x01) {
        if (auto h = _device.InterfaceHandle(static_cast<uint8_t>(setup.index & 0xFF))) {
            handle = h;
        }
    }
    else if (setup.Recipient() == 0x02) {
        if (auto pipe = _device.FindPipe(static_cast<uint8_t>(setup.index & 0xFF))) {
            handle = pipe->handle;
        }
    }

    constexpr uint8_t kReqGetDescriptor = 0x06;
    constexpr uint8_t kDescDevice = 0x01;
    urb->patchDeviceDescriptor = _options.testProductId.has_value() && setup.requestType == 0x80 &&
                                 setup.request == kReqGetDescriptor &&
                                 (setup.value >> 8) == kDescDevice;

    constexpr uint8_t kMediaTekUhwWrite = 0x02;
    if (_options.mediatekSkipWrites && setup.request == kMediaTekUhwWrite &&
        UsbIp::VendorRecipientRewrite(setup.requestType, setup.index, _endpointAddresses))
    {
        if (++_recipientRewrites <= 20) {
            Log("seq {}: MediaTek register write {:04x}{:04x} answered without sending",
                cmd.base.seqnum, setup.value, setup.index);
        }
        std::lock_guard lock(_mutex);
        UsbIp::RetSubmit ret{
            cmd.base.seqnum,     0, static_cast<uint32_t>(urb->buffer.size()), cmd.startFrame,
            cmd.numberOfPackets, 0};
        SendLocked(UsbIp::EncodeRetSubmit(ret, {}));
        return;
    }

    WINUSB_SETUP_PACKET packet{};
    packet.RequestType = setup.requestType;
    // MediaTek's register accesses name a reserved recipient or an endpoint that is not one;
    // WinUSB refuses or loses them, so they go to the device (8.27).
    if (const auto rewritten =
            UsbIp::VendorRecipientRewrite(setup.requestType, setup.index, _endpointAddresses))
    {
        packet.RequestType = *rewritten;
        if (++_recipientRewrites <= 3) {
            Log("seq {}: vendor request type {:02x} index {:04x} is not for an endpoint; sent "
                "as {:02x}",
                cmd.base.seqnum, setup.requestType, setup.index, *rewritten);
        }
    }
    packet.Request = setup.request;
    if (_options.mediatek && UsbIp::IsMediaTekUhwRead(setup, _endpointAddresses)) {
        packet.RequestType = UsbIp::kMediaTekRegReadType;
        packet.Request = UsbIp::kMediaTekRegReadRequest;
        if (++_recipientRewrites <= 3) {
            Log("seq {}: MediaTek register read {:04x}{:04x} sent as {:02x}/{:02x}",
                cmd.base.seqnum, setup.value, setup.index, packet.RequestType, packet.Request);
        }
    }
    packet.Value = setup.value;
    packet.Index = setup.index;
    packet.Length = setup.length;

    // SET_FEATURE / CLEAR_FEATURE(DEVICE_REMOTE_WAKEUP): the host does this around a selective
    // suspend of the virtual radio. USB/IP carries no suspend, so the physical radio only sees
    // the request; logged because the failures of 8.33 start on the wake after such an idle.
    constexpr uint8_t kReqClearFeature = 0x01, kReqSetFeature = 0x03;
    constexpr uint16_t kFeatureRemoteWakeup = 0x0001;
    if (setup.requestType == 0x00 && setup.value == kFeatureRemoteWakeup &&
        (setup.request == kReqSetFeature || setup.request == kReqClearFeature))
    {
        std::lock_guard lock(_mutex);
        DiagLocked(
            "seq {}: the host {} remote wakeup on the virtual radio", cmd.base.seqnum,
            setup.request == kReqSetFeature ? "armed" : "disarmed");
    }

    // HCI commands are the class request bmRequestType 0x20 / bRequest 0x00 (Bluetooth Core,
    // Vol 4, Part B). Traced when issued: the data stage is already here.
    if (_options.hciTrace && setup.requestType == 0x20 && setup.request == 0x00) {
        TraceHci(Hci::DescribeCommand(urb->buffer));
    }
    if (_injector && setup.requestType == 0x20 && setup.request == 0x00) {
        std::lock_guard lock(_mutex);
        _injector->OnHostCommand(urb->buffer);
        FlushInjectorLogLocked();
    }
    if (_options.hciTrace && setup.requestType == 0x20 && setup.request == 0x00) {
        constexpr uint8_t kResetLo = 0x03, kResetHi = 0x0C;
        if (urb->buffer.size() >= 2 && urb->buffer[0] == kResetLo && urb->buffer[1] == kResetHi) {
            std::lock_guard lock(_traceMutex);
            _aclHandles.clear(); // HCI_Reset drops every connection without Disconnection_Complete
        }
    }

    auto *raw = urb.get();
    const auto length = static_cast<ULONG>(raw->buffer.size());
    if (_options.verbose && length != setup.length) {
        Log("seq {}: wLength {} but transfer_buffer_length {}", cmd.base.seqnum, setup.length,
            length);
    }
    // HCI commands are the class requests 0x20/0x00 and are traced by HciTrace instead.
    const bool hciCommand = setup.requestType == 0x20 && setup.request == 0x00;
    if (_options.traceControl && !hciCommand && _controlTraceLines < kControlTraceLines) {
        ++_controlTraceLines;
        raw->traced = true;
        Log("seq {}: control type {:02x} req {:02x} value {:04x} index {:04x} len {}",
            cmd.base.seqnum, packet.RequestType, packet.Request, setup.value, setup.index,
            setup.length);
    }
    raw->hciCommand = hciCommand;
    if (hciCommand) {
        // One command at a time at the controller (HciCommandGate.h): a command that arrives
        // while an earlier one is unanswered waits here until the answer is read.
        std::lock_guard lock(_mutex);
        const bool sendNow = _gate.Submit(cmd.base.seqnum, raw->buffer, NowMs());
        FlushGateLogLocked();
        if (!sendNow) {
            _heldCommands.emplace(cmd.base.seqnum, HeldCommand{std::move(urb), handle, packet});
            _gateWake.notify_all();
            return;
        }
    }
    raw->issuedMs = NowMs();
    IssueOrFail(std::move(urb), "ControlTransfer", [=](OVERLAPPED *ov) {
        return WinUsb_ControlTransfer(
            handle, packet, length ? raw->buffer.data() : nullptr, length, nullptr, ov);
    });
}

void UsbIpServer::IssueCommandLocked(uint32_t seqnum)
{
    auto node = _heldCommands.extract(seqnum);
    if (node.empty()) {
        return;
    }
    auto held = std::move(node.mapped());
    auto *raw = held.urb.get();
    const auto handle = held.handle;
    const auto packet = held.packet;
    const auto length = static_cast<ULONG>(raw->buffer.size());
    raw->issuedMs = NowMs();
    IssueLocked(std::move(held.urb), "ControlTransfer", [=](OVERLAPPED *ov) {
        return WinUsb_ControlTransfer(
            handle, packet, length ? raw->buffer.data() : nullptr, length, nullptr, ov);
    });
}

void UsbIpServer::FlushGateLogLocked()
{
    for (const auto &line : _gate.TakeLog()) {
        Log("{}", line);
    }
}

void UsbIpServer::GateTimerLoop()
{
    std::unique_lock lock(_mutex);
    while (!_stopping) {
        const auto deadline = _gate.NextDeadline();
        const int64_t wait =
            deadline ? std::clamp<int64_t>(*deadline - NowMs(), 0, 1000) : int64_t{1000};
        _gateWake.wait_for(lock, std::chrono::milliseconds(wait));
        if (_stopping) {
            break;
        }
        if (_client == INVALID_SOCKET || _sessionBroken || _gate.Held() == 0) {
            _gateStallLogged = false;
            continue;
        }
        // The answer comes as an event, and the bridge reads events only for the host's own
        // reads. While the host has none pending the answer cannot arrive, so the wait does not
        // run out: sending the next command then is exactly the overlap the gate exists to
        // prevent.
        const bool reading = std::any_of(_pending.begin(), _pending.end(), [](const auto &entry) {
            return entry.second->hciEvent && !entry.second->unlinked;
        });
        if (!reading) {
            _gate.Extend(NowMs());
            if (!_gateStallLogged) {
                _gateStallLogged = true;
                Log("HCI gate: {} command(s) held and the host has no event read pending; "
                    "waiting for it to read",
                    _gate.Held());
            }
            continue;
        }
        _gateStallLogged = false;
        for (const auto seqnum : _gate.Tick(NowMs())) {
            IssueCommandLocked(seqnum);
        }
        FlushGateLogLocked();
    }
}

bool UsbIpServer::AnswerFromOrphanLocked(const PendingUrb &urb, uint8_t address)
{
    const auto it = _orphanIn.find(address);
    if (it == _orphanIn.end() || it->second.empty()) {
        return false;
    }
    auto &data = it->second.front();
    const size_t take = std::min(data.size(), urb.buffer.size());
    UsbIp::RetSubmit ret{urb.seqnum,          0, static_cast<uint32_t>(take), urb.startFrame,
                         urb.numberOfPackets, 0};
    SendLocked(UsbIp::EncodeRetSubmit(ret, std::span<const uint8_t>(data.data(), take)));
    if (take < data.size()) {
        data.erase(data.begin(), data.begin() + static_cast<std::ptrdiff_t>(take));
    }
    else {
        it->second.pop_front();
    }
    return true;
}

void UsbIpServer::IssueOrFail(
    std::unique_ptr<PendingUrb> urb, const char *what,
    const std::function<BOOL(OVERLAPPED *)> &issue)
{
    auto *raw = urb.get();
    const auto seqnum = raw->seqnum;
    {
        // Registered before the I/O starts, so a fast completion always finds it. A seqnum that
        // is still in flight must not replace the entry: the kernel still owns that OVERLAPPED.
        // A client that reuses one is broken, so end the session without issuing anything.
        std::lock_guard lock(_mutex);
        // try_emplace leaves `urb` untouched when the key exists.
        if (!_pending.try_emplace(seqnum, std::move(urb)).second) {
            Log("seq {}: duplicate in-flight seqnum; dropping the session", seqnum);
            ReleaseIsoLocked(*urb);
            _sessionBroken = true;
            if (_client != INVALID_SOCKET) {
                shutdown(_client, SD_BOTH);
            }
            return;
        }
    }
    if (_options.verbose) {
        Log("seq {}: {} ep {:02x} {} len {}", seqnum, what, raw->ep, DirName(raw->direction),
            raw->buffer.size());
    }

    // TRUE or ERROR_IO_PENDING: the completion port delivers the result.
    if (issue(&raw->slot.ov) || GetLastError() == ERROR_IO_PENDING) {
        return;
    }
    const DWORD err = GetLastError();
    const int32_t status = MapWin32ErrorToErrno(err);

    std::unique_ptr<PendingUrb> failed;
    {
        std::lock_guard lock(_mutex);
        auto node = _pending.extract(seqnum);
        if (node.empty()) {
            return;
        }
        failed = std::move(node.mapped());
        if (_pending.empty() || failed->iso) {
            _drained.notify_all();
        }
        if (!failed->iso) {
            Log("seq {}: {} failed immediately: {}", seqnum, what, err);
            UsbIp::RetSubmit ret{seqnum, status, 0, failed->startFrame, failed->numberOfPackets, 0};
            SendLocked(UsbIp::EncodeRetSubmit(ret, {}));
            return;
        }
        ReleaseIsoLocked(*failed);
        ++_isoStats.failed;
        _isoStats.lastFailure = status;
        if (_isoStats.failed <= 3) {
            Log("seq {}: {} ep {:02x} failed immediately: win32 {} ({} packets, {} bytes)", seqnum,
                what, failed->ep, err, failed->isoRequested.size(), failed->buffer.size());
        }
        LogIsoStatsLocked();
    }
    PaceIsoFailure(failed->isoRequested.size());
    std::lock_guard lock(_mutex);
    SendLocked(UsbIp::EncodeIsoFailure(seqnum, status, failed->startFrame, failed->isoRequested));
}

void UsbIpServer::CompleteImmediately(
    const UsbIp::CmdSubmit &cmd, int32_t status, std::span<const UsbIp::IsoPacketDescriptor> iso)
{
    std::lock_guard lock(_mutex);
    if (cmd.HasIsoPackets()) {
        SendLocked(UsbIp::EncodeIsoFailure(cmd.base.seqnum, status, cmd.startFrame, iso));
        return;
    }
    UsbIp::RetSubmit ret{cmd.base.seqnum, status, 0, cmd.startFrame, cmd.numberOfPackets, 0};
    SendLocked(UsbIp::EncodeRetSubmit(ret, {}));
}

void UsbIpServer::HandleUnlink(const UsbIp::CmdUnlink &cmd)
{
    std::lock_guard lock(_mutex);
    for (size_t i = 0; i < _scoHeld.size(); ++i) {
        if (_scoHeld[i]->seqnum == cmd.unlinkSeqnum) {
            // Held by the pacer and never issued: cancelled as is.
            ReleaseIsoLocked(*_scoHeld[i]);
            _scoHeld.erase(_scoHeld.begin() + static_cast<std::ptrdiff_t>(i));
            _scoPacer.Remove(i);
            SendLocked(UsbIp::EncodeRetUnlink(
                {cmd.base.seqnum, MapWin32ErrorToErrno(ERROR_OPERATION_ABORTED)}));
            return;
        }
    }
    // An OUT answer the pacer is still holding: the transfer is done, but the client has not been
    // told, so it counts as unlinked and its RET_SUBMIT is never sent.
    const auto held = std::find_if(_heldIso.begin(), _heldIso.end(), [&](const HeldIsoReply &h) {
        return h.seqnum == cmd.unlinkSeqnum;
    });
    if (held != _heldIso.end()) {
        _heldIso.erase(held);
        SendLocked(UsbIp::EncodeRetUnlink({cmd.base.seqnum, UsbIp::Errno::kConnReset}));
        return;
    }
    if (const auto command = _heldCommands.find(cmd.unlinkSeqnum); command != _heldCommands.end()) {
        // Held by the gate and never issued: cancelled as is.
        _gate.Remove(cmd.unlinkSeqnum);
        _heldCommands.erase(command);
        Log("HCI gate: the host cancelled a held command (seq {})", cmd.unlinkSeqnum);
        SendLocked(UsbIp::EncodeRetUnlink({cmd.base.seqnum, UsbIp::Errno::kConnReset}));
        return;
    }
    const auto it = _pending.find(cmd.unlinkSeqnum);
    if (it == _pending.end()) {
        // Already completed and answered; the unlink itself succeeds with status 0.
        if (_options.verbose) {
            Log("seq {}: UNLINK {} (already completed)", cmd.base.seqnum, cmd.unlinkSeqnum);
        }
        SendLocked(UsbIp::EncodeRetUnlink({cmd.base.seqnum, 0}));
        return;
    }
    auto &urb = *it->second;
    if (_options.verbose) {
        Log("seq {}: UNLINK {} (cancelling)", cmd.base.seqnum, cmd.unlinkSeqnum);
    }
    // The completion answers with RET_UNLINK instead of RET_SUBMIT.
    urb.unlinked = true;
    urb.unlinkSeqnum = cmd.base.seqnum;
    if (urb.hciEvent) {
        const bool another = std::any_of(_pending.begin(), _pending.end(), [](const auto &entry) {
            return entry.second->hciEvent && !entry.second->unlinked;
        });
        if (!another) {
            _eventReadCancelledMs = NowMs();
            DiagLocked(
                "seq {}: the host cancelled its event read (the virtual radio is going "
                "idle?); nothing reads events until it asks again",
                cmd.unlinkSeqnum);
        }
    }
    else if (urb.hciCommand) {
        Log("seq {}: the host cancelled an HCI command {} ms after it was issued", cmd.unlinkSeqnum,
            NowMs() - urb.issuedMs);
    }
    CancelIoEx(_device.FileHandle(), &urb.slot.ov);
}

void UsbIpServer::CompletionLoop()
{
    for (;;) {
        DWORD bytes = 0;
        ULONG_PTR key = 0;
        OVERLAPPED *ov = nullptr;
        const BOOL ok = GetQueuedCompletionStatus(_iocp, &bytes, &key, &ov, INFINITE);
        if (key == kQuitKey && ov == nullptr) {
            return;
        }
        if (ov == nullptr) {
            continue; // the port itself failed; nothing to complete
        }
        OnCompleted(ov, ok ? ERROR_SUCCESS : GetLastError(), bytes);
    }
}

void UsbIpServer::OnCompleted(OVERLAPPED *ov, DWORD error, DWORD bytes)
{
    std::lock_guard lock(_mutex);
    // Matched by address. The port can also deliver a completion that is not one of our URBs
    // (WinUSB's own requests on the same handle), and reading a sequence number through such a
    // pointer would read memory that is not an OverlappedSlot and could complete the wrong URB.
    const auto found = std::find_if(_pending.begin(), _pending.end(), [ov](const auto &entry) {
        return &entry.second->slot.ov == ov;
    });
    if (found == _pending.end()) {
        return;
    }
    const uint32_t seqnum = found->first;
    auto node = _pending.extract(found);
    auto &urb = *node.mapped();
    const int32_t status = MapWin32ErrorToErrno(error);

    // idProduct is bytes 10-11 (little-endian) of the device descriptor.
    if (urb.patchDeviceDescriptor && status == 0 && bytes >= 12 && urb.buffer.size() >= 12) {
        urb.buffer[10] = static_cast<uint8_t>(*_options.testProductId & 0xFF);
        urb.buffer[11] = static_cast<uint8_t>(*_options.testProductId >> 8);
    }

    if (urb.traced && status == 0) {
        Log("seq {}: control done actual {}", seqnum, bytes);
    }
    if (urb.hciCommand && NowMs() - urb.issuedMs >= 200) {
        // Normally under a millisecond: the controller was slow to take the command.
        Log("seq {}: the HCI command transfer took {} ms (win32 {})", seqnum,
            NowMs() - urb.issuedMs, error);
    }
    if (_options.verbose || (status != 0 && !urb.unlinked && !urb.iso)) {
        Log("seq {}: done ep {:02x} {} status {} (win32 {}) actual {}", seqnum, urb.ep,
            DirName(urb.direction), status, error, bytes);
    }

    if (urb.iso) {
        CompleteIsoLocked(urb, status);
        _drained.notify_all(); // SET_INTERFACE waits for the isochronous transfers to finish
        return;
    }

    if (urb.proxy) {
        // The proxy's own ACL write: nobody on the USB/IP side is waiting for it.
        if (status != 0) {
            Log("AAP: proxy write failed: win32 {}", error);
            if (_injector) {
                _injector->OnProxySendFailed();
                FlushInjectorLogLocked();
            }
        }
        if (_pending.empty()) {
            _drained.notify_all();
        }
        return;
    }

    // Also for a read the host cancelled, when the cancel lost the race and the read completed:
    // the event was taken from the controller and is real.
    if (urb.hciEvent && status == 0) {
        const auto n = std::min<size_t>(bytes, urb.buffer.size());
        const std::span<const uint8_t> event(urb.buffer.data(), n);
        if (_options.hciTrace) {
            TraceHci(Hci::DescribeEvent(event));
            if (const auto change = Hci::AclHandleChange(event)) {
                std::lock_guard traceLock(_traceMutex);
                if (change->open) {
                    _aclHandles.insert(change->handle);
                }
                else {
                    _aclHandles.erase(change->handle);
                }
            }
        }
        // Design D3: across hibernate the controller loses power and falls back to its
        // bootloader, but the physical device is not re-enumerated and the session survives
        // (2026-11-30). The vendor driver re-initializes and downloads firmware only on a fresh
        // device, so an HCI_Reset that fails after one succeeded in this session ends it:
        // usbip-win2 removes the virtual radio and attaches a new one. Only "after one
        // succeeded", so a Reset the driver may try while still in the bootloader at a cold
        // start can never loop. This reply is not sent; the session is already broken.
        if (const auto reset = Hci::ResetCompleteStatus(event)) {
            if (*reset == 0) {
                _resetSucceeded = true;
            }
            else if (_resetSucceeded) {
                Log("HCI_Reset failed (0x{:02X}) after succeeding: the controller lost its "
                    "state; ending the session so the virtual radio starts over",
                    *reset);
                _sessionBroken = true;
                if (_client != INVALID_SOCKET) {
                    shutdown(_client, SD_BOTH);
                }
            }
        }
        // I8: credit reservation and completion accounting rewrite the event in place.
        if (_injector) {
            _injector->OnEvent(std::span<uint8_t>(urb.buffer.data(), n), NowMs());
            SendProxyReadyLocked();
            FlushInjectorLogLocked();
        }
        // A Command_Complete or Command_Status lets the next held command go.
        for (const auto next : _gate.OnEvent(event, NowMs())) {
            IssueCommandLocked(next);
        }
        FlushGateLogLocked();
    }

    uint32_t actual = std::min<uint32_t>(bytes, static_cast<uint32_t>(urb.buffer.size()));
    if (urb.aclIn && status == 0) {
        if (_options.hciTrace) {
            TraceAcl(std::span<const uint8_t>(urb.buffer.data(), actual), false);
        }
        if (_injector) {
            actual = static_cast<uint32_t>(
                _injector->OnControllerAcl(std::span<uint8_t>(urb.buffer.data(), actual), NowMs()));
            SendProxyReadyLocked();
            FlushInjectorLogLocked();
            if (actual == 0 && !urb.unlinked) {
                // Everything in it was the proxy's: read again for the host instead of
                // answering with an empty transfer.
                ReissueReadLocked(std::move(node));
                return;
            }
        }
    }

    if (urb.unlinked) {
        if (status == 0 && actual > 0 && (urb.hciEvent || urb.aclIn)) {
            // The host cancelled this read, but it had already completed with data. The host
            // will not take data for a cancelled transfer, and on a real bus the data would
            // still be in the device. Dropping it here lost an HCI event or an ACL packet for
            // good, so it is kept for the host's next read of this endpoint.
            _orphanIn[urb.pipeAddress].emplace_back(
                urb.buffer.begin(), urb.buffer.begin() + static_cast<std::ptrdiff_t>(actual));
            DiagLocked(
                "seq {}: {} byte(s) arrived on ep {:02x} for a read the host had "
                "cancelled; kept for its next read",
                seqnum, actual, urb.pipeAddress);
            SendLocked(UsbIp::EncodeRetUnlink({urb.unlinkSeqnum, UsbIp::Errno::kConnReset}));
        }
        else {
            SendLocked(UsbIp::EncodeRetUnlink({urb.unlinkSeqnum, status}));
        }
    }
    else {
        UsbIp::RetSubmit ret{seqnum, status, actual, urb.startFrame, urb.numberOfPackets, 0};
        std::span<const uint8_t> inData;
        if (urb.direction == UsbIp::kDirIn) {
            inData = std::span<const uint8_t>(urb.buffer.data(), actual);
        }
        SendLocked(UsbIp::EncodeRetSubmit(ret, inData));
    }
    if (_pending.empty()) {
        _drained.notify_all();
    }
}

void UsbIpServer::CompleteIsoLocked(PendingUrb &urb, int32_t status)
{
    ReleaseIsoLocked(urb);
    auto &s = _isoStats;
    if (urb.unlinked) {
        SendLocked(UsbIp::EncodeRetUnlink({urb.unlinkSeqnum, status}));
    }
    else if (status != 0) {
        ++s.failed;
        s.lastFailure = status;
        SendLocked(UsbIp::EncodeIsoFailure(urb.seqnum, status, urb.startFrame, urb.isoRequested));
    }
    else if (urb.direction == UsbIp::kDirIn) {
        // The overlapped byte count of an isochronous read is always 0; the per-packet
        // descriptors carry where each packet landed and how much arrived.
        std::vector<UsbIp::IsoPacketResult> results;
        results.reserve(urb.isoResults.size());
        size_t received = 0;
        for (const auto &d : urb.isoResults) {
            const int32_t packetStatus = d.Status == 0 ? 0 : UsbIp::Errno::kXDev;
            results.push_back({d.Offset, d.Length, packetStatus});
            received += packetStatus == 0 ? d.Length : 0;
            if (packetStatus == 0 && d.Offset <= urb.buffer.size() &&
                d.Length <= urb.buffer.size() - d.Offset)
            {
                _scoIn.Feed(std::span<const uint8_t>(urb.buffer).subspan(d.Offset, d.Length));
            }
            s.inBytes += d.Length;
            s.inPacketErrors += packetStatus != 0;
        }
        ++s.inDone;
        s.inPackets += results.size();
        SendLocked(UsbIp::EncodeIsoInCompletion(
            urb.seqnum, urb.startFrame, urb.isoRequested, results, urb.buffer));
        if (_options.paceSco) {
            ReleaseHeldScoLocked(_scoPacer.OnIn(received, NowMs()));
        }
    }
    else {
        ++s.outDone;
        s.outBytes += urb.buffer.size();
        const int64_t done = NowUs() - urb.submittedUs;
        s.outDoneSumUs += done;
        s.outDoneMaxUs = std::max(s.outDoneMaxUs, done);
        auto reply = UsbIp::EncodeIsoOutCompletion(urb.seqnum, urb.startFrame, urb.isoRequested);
        const int64_t now = NowUs();
        // Held answers keep their order: one that is due already still waits behind them.
        if (urb.releaseUs > now || !_heldIso.empty()) {
            ++s.outHeld;
            s.outHeldUs += static_cast<uint64_t>(std::max<int64_t>(urb.releaseUs - now, 0));
            _heldIso.push_back({urb.releaseUs, urb.seqnum, std::move(reply)});
            SetEvent(_isoWake);
        }
        else {
            SendLocked(reply);
        }
    }
    LogIsoStatsLocked();
}

void UsbIpServer::TraceHci(const Hci::Described &d)
{
    const auto nowMs = std::chrono::duration_cast<std::chrono::milliseconds>(
                           std::chrono::steady_clock::now().time_since_epoch())
                           .count();
    std::lock_guard lock(_traceMutex);
    for (const auto &line : _tracer.Feed(d, nowMs)) {
        Log("{}", line);
    }
}

int64_t UsbIpServer::NowMs()
{
    return std::chrono::duration_cast<std::chrono::milliseconds>(
               std::chrono::steady_clock::now().time_since_epoch())
        .count();
}

int64_t UsbIpServer::NowUs()
{
    return std::chrono::duration_cast<std::chrono::microseconds>(
               std::chrono::steady_clock::now().time_since_epoch())
        .count();
}

void UsbIpServer::ResetScoDiagnosticsLocked()
{
    _scoOut.Reset();
    _scoIn.Reset();
    _lastOutSubmitUs.reset();
    _lastOutStartFrame.reset();
}

void UsbIpServer::ReleaseHeldIsoLocked(bool all)
{
    const int64_t now = NowUs();
    while (!_heldIso.empty() && (all || _heldIso.front().dueUs <= now)) {
        SendLocked(_heldIso.front().reply);
        _heldIso.pop_front();
    }
}

void UsbIpServer::IsoReleaseLoop()
{
    const HANDLE handles[] = {_isoWake, _isoTimer};
    while (!_stopping) {
        int64_t waitUs = -1; // nothing held: wait for a wake only
        {
            std::lock_guard lock(_mutex);
            ReleaseHeldIsoLocked(false);
            if (!_heldIso.empty()) {
                waitUs = std::max<int64_t>(_heldIso.front().dueUs - NowUs(), 1);
            }
        }
        if (waitUs < 0) {
            WaitForSingleObject(_isoWake, INFINITE);
            continue;
        }
        LARGE_INTEGER due{};
        due.QuadPart = -waitUs * 10; // relative, in 100 ns units
        SetWaitableTimer(_isoTimer, &due, 0, nullptr, nullptr, FALSE);
        WaitForMultipleObjects(2, handles, FALSE, INFINITE);
    }
}

void UsbIpServer::IssueLocked(
    std::unique_ptr<PendingUrb> urb, const char *what,
    const std::function<BOOL(OVERLAPPED *)> &issue)
{
    auto *raw = urb.get();
    const auto seqnum = raw->seqnum;
    if (!_pending.try_emplace(seqnum, std::move(urb)).second) {
        Log("seq {}: duplicate in-flight seqnum; dropping the session", seqnum);
        _sessionBroken = true;
        if (_client != INVALID_SOCKET) {
            shutdown(_client, SD_BOTH);
        }
        return;
    }
    if (_options.verbose) {
        Log("seq {}: {} ep {:02x} {} len {}", seqnum, what, raw->ep, DirName(raw->direction),
            raw->buffer.size());
    }
    if (issue(&raw->slot.ov) || GetLastError() == ERROR_IO_PENDING) {
        return;
    }
    const DWORD err = GetLastError();
    Log("seq {}: {} failed immediately: {}", seqnum, what, err);
    auto node = _pending.extract(seqnum);
    if (!node.empty() && node.mapped()->proxy) {
        if (_injector) {
            _injector->OnProxySendFailed();
            FlushInjectorLogLocked();
        }
    }
    else if (!node.empty()) {
        const auto &p = node.mapped();
        UsbIp::RetSubmit ret{seqnum,        MapWin32ErrorToErrno(err), 0,
                             p->startFrame, p->numberOfPackets,        0};
        SendLocked(UsbIp::EncodeRetSubmit(ret, {}));
    }
    if (_pending.empty()) {
        _drained.notify_all();
    }
}

void UsbIpServer::SendProxyReadyLocked()
{
    if (!_injector) {
        return;
    }
    auto ready = _injector->TakeReady();
    if (ready.empty()) {
        _injectorWake.notify_all(); // a deadline may have moved
        return;
    }
    constexpr uint8_t kBulkOut = 0x02; // HCI ACL out (Bluetooth USB transport, design 8.4)
    const auto pipe = _device.FindPipe(kBulkOut);
    for (auto &packet : ready) {
        if (_options.hciTrace) {
            TraceAcl(packet, true);
        }
        if (!pipe) {
            Log("AAP: no bulk OUT pipe; dropping a proxy packet");
            continue;
        }
        auto urb = std::make_unique<PendingUrb>();
        const uint32_t seqnum = 0xF0000000u | (_proxySeq++ & 0x0FFFFFFFu);
        urb->slot.seqnum = seqnum;
        urb->seqnum = seqnum;
        urb->ep = kBulkOut;
        urb->direction = UsbIp::kDirOut;
        urb->proxy = true;
        urb->buffer = std::move(packet);
        auto *raw = urb.get();
        const auto handle = pipe->handle;
        const auto length = static_cast<ULONG>(raw->buffer.size());
        IssueLocked(std::move(urb), "proxy WritePipe", [=](OVERLAPPED *ov) {
            return WinUsb_WritePipe(handle, kBulkOut, raw->buffer.data(), length, nullptr, ov);
        });
    }
    _injectorWake.notify_all();
}

void UsbIpServer::FlushInjectorLogLocked()
{
    if (!_injector) {
        return;
    }
    for (const auto &line : _injector->TakeLog()) {
        Log("{}", line);
    }
    if (!_pipe) {
        return;
    }
    for (const auto &sdu : _injector->TakeRxSdus()) {
        const auto forApp = AapPipe::ForApp(sdu);
        if (!forApp) {
            continue;
        }
        _replay.Put(*forApp);
        _pipe->Publish(AapPipe::Encode(AapPipe::Type::AapPacket, *forApp));
    }
    const bool up = _injector->ChannelUp();
    const bool peer = _injector->PeerConnected();
    if (up != _publishedUp || peer != _publishedPeer) {
        if (!up) {
            _replay.Clear(); // a new channel starts with a fresh dump
        }
        _publishedUp = up;
        _publishedPeer = peer;
        _pipe->Publish(AapPipe::EncodeStatus(up, peer));
    }
}

void UsbIpServer::ReissueReadLocked(PendingMap::node_type node)
{
    auto &urb = *node.mapped();
    urb.slot.ov = OVERLAPPED{};
    const auto seqnum = urb.seqnum;
    const auto handle = urb.pipeHandle;
    const auto address = urb.pipeAddress;
    const auto length = static_cast<ULONG>(urb.buffer.size());
    auto *raw = &urb;
    _pending.insert(std::move(node));
    if (WinUsb_ReadPipe(handle, address, raw->buffer.data(), length, nullptr, &raw->slot.ov) ||
        GetLastError() == ERROR_IO_PENDING)
    {
        return;
    }
    const DWORD err = GetLastError();
    Log("seq {}: re-read after a proxy-only transfer failed: {}", seqnum, err);
    auto again = _pending.extract(seqnum);
    if (!again.empty()) {
        const auto &p = again.mapped();
        UsbIp::RetSubmit ret{seqnum,        MapWin32ErrorToErrno(err), 0,
                             p->startFrame, p->numberOfPackets,        0};
        SendLocked(UsbIp::EncodeRetSubmit(ret, {}));
    }
}

void UsbIpServer::InjectorTimerLoop()
{
    std::unique_lock lock(_mutex);
    while (!_stopping) {
        const auto deadline = _injector ? _injector->NextDeadline() : std::nullopt;
        if (deadline) {
            const auto wait = std::chrono::milliseconds(std::max<int64_t>(0, *deadline - NowMs()));
            _injectorWake.wait_for(lock, wait);
        }
        else {
            _injectorWake.wait_for(lock, std::chrono::seconds(1));
        }
        if (_stopping) {
            break;
        }
        if (_injector && _client != INVALID_SOCKET && !_sessionBroken) {
            _injector->Tick(NowMs()); // may queue packets
            SendProxyReadyLocked();
            FlushInjectorLogLocked();
        }
    }
}

void UsbIpServer::TraceAcl(std::span<const uint8_t> transfer, bool fromHost)
{
    const auto nowMs = std::chrono::duration_cast<std::chrono::milliseconds>(
                           std::chrono::steady_clock::now().time_since_epoch())
                           .count();
    std::lock_guard lock(_traceMutex);
    // Only for connections this session saw open: anything else on the bulk endpoints (the
    // Intel firmware download) is not ACL and is never parsed.
    const auto handle = Hci::FirstAclHandle(transfer);
    if (!handle || !_aclHandles.contains(*handle)) {
        return;
    }
    for (const auto &d : Hci::DescribeAcl(transfer, fromHost)) {
        for (const auto &line : _tracer.Feed(d, nowMs)) {
            Log("{}", line);
        }
    }
}

void UsbIpServer::SendLocked(const std::vector<uint8_t> &bytes)
{
    if (_client == INVALID_SOCKET || _sessionBroken) {
        return;
    }
    if (!SendAll(_client, bytes.data(), bytes.size())) {
        Log("send failed: {}; ending the session", WSAGetLastError());
        _sessionBroken = true;
        shutdown(_client, SD_BOTH);
    }
}

} // namespace Bridge
