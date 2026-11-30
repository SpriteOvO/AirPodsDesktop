#include "UsbIpServer.h"

#include "Log.h"

#include <ws2tcpip.h>

#include <algorithm>
#include <chrono>
#include <span>

namespace Bridge {

namespace {

constexpr ULONG_PTR kQuitKey = 1;
constexpr uint32_t kMaxIsoPackets = 1024;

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

const char *DirName(uint32_t direction)
{
    return direction == UsbIp::kDirIn ? "IN" : "OUT";
}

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

    _listen = socket(AF_INET, SOCK_STREAM, IPPROTO_TCP);
    if (_listen == INVALID_SOCKET) {
        error = "socket failed: " + std::to_string(WSAGetLastError());
        return false;
    }
    BOOL exclusive = TRUE;
    setsockopt(
        _listen, SOL_SOCKET, SO_EXCLUSIVEADDRUSE, reinterpret_cast<const char *>(&exclusive),
        sizeof(exclusive));

    // Loopback only, by design: the bridge must never be reachable from the network.
    sockaddr_in addr{};
    addr.sin_family = AF_INET;
    addr.sin_port = htons(_options.port);
    addr.sin_addr.s_addr = htonl(INADDR_LOOPBACK);
    if (bind(_listen, reinterpret_cast<sockaddr *>(&addr), sizeof(addr)) == SOCKET_ERROR) {
        error = "bind 127.0.0.1:" + std::to_string(_options.port) +
                " failed: " + std::to_string(WSAGetLastError());
        return false;
    }
    if (listen(_listen, 1) == SOCKET_ERROR) {
        error = "listen failed: " + std::to_string(WSAGetLastError());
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
    if (_listen != INVALID_SOCKET) {
        closesocket(_listen); // unblocks accept()
        _listen = INVALID_SOCKET;
    }
    std::lock_guard lock(_mutex);
    if (_client != INVALID_SOCKET) {
        shutdown(_client, SD_BOTH); // unblocks recv() in the session
    }
    _injectorWake.notify_all();
}

void UsbIpServer::Run()
{
    while (!_stopping) {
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
        Log("OP_REQ_IMPORT {}: device attached", busId);
        const auto reply = UsbIp::EncodeImportReply(&_exported);
        if (SendAll(s, reply.data(), reply.size())) {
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
    Log("iso (5 s): IN {} URBs, {} packets, {} bytes, {} packet errors; OUT {} URBs, {} bytes; "
        "failed {} (last {})",
        s.inDone, s.inPackets, s.inBytes, s.inPacketErrors, s.outDone, s.outBytes, s.failed,
        s.lastFailure);
    if (_options.paceSco) {
        const auto p = _scoPacer.TakeStats();
        Log("sco pacing (5 s): held {}, dropped {}, unpaced {}, waiting now {}", p.held, p.dropped,
            p.unpaced, _scoHeld.size());
    }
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
    IssueOrFail(std::move(urb), "ControlTransfer", [=](OVERLAPPED *ov) {
        return WinUsb_ControlTransfer(
            handle, packet, length ? raw->buffer.data() : nullptr, length, nullptr, ov);
    });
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
    const auto seqnum = reinterpret_cast<OverlappedSlot *>(ov)->seqnum;

    std::lock_guard lock(_mutex);
    auto node = _pending.extract(seqnum);
    if (node.empty()) {
        return;
    }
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

    if (urb.hciEvent && status == 0 && !urb.unlinked) {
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
    }

    uint32_t actual = std::min<uint32_t>(bytes, static_cast<uint32_t>(urb.buffer.size()));
    if (urb.aclIn && status == 0 && !urb.unlinked) {
        if (_options.hciTrace) {
            TraceAcl(std::span<const uint8_t>(urb.buffer.data(), actual), false);
        }
        if (_injector) {
            actual = static_cast<uint32_t>(
                _injector->OnControllerAcl(std::span<uint8_t>(urb.buffer.data(), actual), NowMs()));
            SendProxyReadyLocked();
            FlushInjectorLogLocked();
            if (actual == 0) {
                // Everything in it was the proxy's: read again for the host instead of
                // answering with an empty transfer.
                ReissueReadLocked(std::move(node));
                return;
            }
        }
    }

    if (urb.unlinked) {
        SendLocked(UsbIp::EncodeRetUnlink({urb.unlinkSeqnum, status}));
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
        SendLocked(UsbIp::EncodeIsoOutCompletion(urb.seqnum, urb.startFrame, urb.isoRequested));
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
        if (!AapPipe::ForwardToApp(sdu)) {
            continue;
        }
        _replay.Put(sdu);
        _pipe->Publish(AapPipe::Encode(AapPipe::Type::AapPacket, sdu));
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
