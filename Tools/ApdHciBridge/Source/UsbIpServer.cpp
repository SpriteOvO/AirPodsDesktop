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
}

UsbIpServer::~UsbIpServer()
{
    Stop();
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
    return true;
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
            }
            HandleSubmit(cmd, std::move(outData));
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

void UsbIpServer::HandleSubmit(const UsbIp::CmdSubmit &cmd, std::vector<uint8_t> outData)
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
        CompleteImmediately(cmd, UsbIp::Errno::kInval);
        return;
    }
    if (pipe->endpoint.type == UsbDesc::TransferType::Isochronous || cmd.HasIsoPackets()) {
        // Needed for SCO in I5; the I3 test device has no isochronous endpoint.
        Log("seq {}: isochronous transfer on {:02x} is not implemented", cmd.base.seqnum, address);
        CompleteImmediately(cmd, UsbIp::Errno::kNoSys);
        return;
    }

    // HCI events arrive on the interrupt IN endpoint (Bluetooth Core, Vol 4, Part B).
    urb->hciEvent = _options.hciTrace && cmd.base.direction == UsbIp::kDirIn &&
                    pipe->endpoint.type == UsbDesc::TransferType::Interrupt;

    auto *raw = urb.get();
    const auto handle = pipe->handle;
    const auto length = static_cast<ULONG>(raw->buffer.size());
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
        const auto err = _device.SetAlternateSetting(
            static_cast<uint8_t>(setup.index & 0xFF), static_cast<uint8_t>(setup.value & 0xFF));
        Log("seq {}: SET_INTERFACE if {} alt {} -> {}", cmd.base.seqnum, setup.index & 0xFF,
            setup.value & 0xFF, err);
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

    WINUSB_SETUP_PACKET packet{};
    packet.RequestType = setup.requestType;
    packet.Request = setup.request;
    packet.Value = setup.value;
    packet.Index = setup.index;
    packet.Length = setup.length;

    // HCI commands are the class request bmRequestType 0x20 / bRequest 0x00 (Bluetooth Core,
    // Vol 4, Part B). Traced when issued: the data stage is already here.
    if (_options.hciTrace && setup.requestType == 0x20 && setup.request == 0x00) {
        TraceHci(Hci::DescribeCommand(urb->buffer));
    }

    auto *raw = urb.get();
    const auto length = static_cast<ULONG>(raw->buffer.size());
    if (_options.verbose && length != setup.length) {
        Log("seq {}: wLength {} but transfer_buffer_length {}", cmd.base.seqnum, setup.length,
            length);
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
        if (!_pending.try_emplace(seqnum, std::move(urb)).second) {
            Log("seq {}: duplicate in-flight seqnum; dropping the session", seqnum);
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
    Log("seq {}: {} failed immediately: {}", seqnum, what, err);

    std::lock_guard lock(_mutex);
    auto node = _pending.extract(seqnum);
    if (node.empty()) {
        return;
    }
    const auto &p = node.mapped();
    UsbIp::RetSubmit ret{seqnum,        MapWin32ErrorToErrno(err), 0,
                         p->startFrame, p->numberOfPackets,        0};
    SendLocked(UsbIp::EncodeRetSubmit(ret, {}));
    if (_pending.empty()) {
        _drained.notify_all();
    }
}

void UsbIpServer::CompleteImmediately(const UsbIp::CmdSubmit &cmd, int32_t status)
{
    UsbIp::RetSubmit ret{cmd.base.seqnum, status, 0, cmd.startFrame, cmd.numberOfPackets, 0};
    std::lock_guard lock(_mutex);
    SendLocked(UsbIp::EncodeRetSubmit(ret, {}));
}

void UsbIpServer::HandleUnlink(const UsbIp::CmdUnlink &cmd)
{
    std::lock_guard lock(_mutex);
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

    if (_options.verbose || (status != 0 && !urb.unlinked)) {
        Log("seq {}: done ep {:02x} {} status {} (win32 {}) actual {}", seqnum, urb.ep,
            DirName(urb.direction), status, error, bytes);
    }

    if (urb.hciEvent && status == 0 && !urb.unlinked) {
        const auto n = std::min<size_t>(bytes, urb.buffer.size());
        TraceHci(Hci::DescribeEvent(std::span<const uint8_t>(urb.buffer.data(), n)));
    }

    if (urb.unlinked) {
        SendLocked(UsbIp::EncodeRetUnlink({urb.unlinkSeqnum, status}));
    }
    else {
        const uint32_t actual = std::min<uint32_t>(bytes, static_cast<uint32_t>(urb.buffer.size()));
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
