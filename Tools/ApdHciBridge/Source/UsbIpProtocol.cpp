#include "UsbIpProtocol.h"

#include <algorithm>

namespace UsbIp {

namespace {

uint16_t ReadBe16(std::span<const uint8_t> b, size_t offset)
{
    return static_cast<uint16_t>((b[offset] << 8) | b[offset + 1]);
}

uint32_t ReadBe32(std::span<const uint8_t> b, size_t offset)
{
    return (static_cast<uint32_t>(b[offset]) << 24) | (static_cast<uint32_t>(b[offset + 1]) << 16) |
           (static_cast<uint32_t>(b[offset + 2]) << 8) | static_cast<uint32_t>(b[offset + 3]);
}

void PutBe16(std::vector<uint8_t> &out, uint16_t v)
{
    out.push_back(static_cast<uint8_t>(v >> 8));
    out.push_back(static_cast<uint8_t>(v));
}

void PutBe32(std::vector<uint8_t> &out, uint32_t v)
{
    out.push_back(static_cast<uint8_t>(v >> 24));
    out.push_back(static_cast<uint8_t>(v >> 16));
    out.push_back(static_cast<uint8_t>(v >> 8));
    out.push_back(static_cast<uint8_t>(v));
}

void PutFixedString(std::vector<uint8_t> &out, const std::string &s, size_t size)
{
    // NUL-terminated, zero-padded; truncate so the terminator always fits.
    const size_t n = std::min(s.size(), size - 1);
    out.insert(out.end(), s.begin(), s.begin() + static_cast<std::ptrdiff_t>(n));
    out.insert(out.end(), size - n, 0);
}

void PutOpHeader(std::vector<uint8_t> &out, OpCode code, uint32_t status)
{
    PutBe16(out, kProtocolVersion);
    PutBe16(out, static_cast<uint16_t>(code));
    PutBe32(out, status);
}

void PutDeviceRecord(std::vector<uint8_t> &out, const ExportedDevice &d)
{
    PutFixedString(out, d.path, kPathSize);
    PutFixedString(out, d.busId, kBusIdSize);
    PutBe32(out, d.busNum);
    PutBe32(out, d.devNum);
    PutBe32(out, static_cast<uint32_t>(d.speed));
    PutBe16(out, d.idVendor);
    PutBe16(out, d.idProduct);
    PutBe16(out, d.bcdDevice);
    out.push_back(d.deviceClass);
    out.push_back(d.deviceSubClass);
    out.push_back(d.deviceProtocol);
    out.push_back(d.configurationValue);
    out.push_back(d.numConfigurations);
    out.push_back(static_cast<uint8_t>(d.interfaces.size()));
}

void PutBasicHeader(std::vector<uint8_t> &out, Command command, uint32_t seqnum)
{
    PutBe32(out, static_cast<uint32_t>(command));
    PutBe32(out, seqnum);
    PutBe32(out, 0); // devid: 0 from the server
    PutBe32(out, 0); // direction: 0 from the server
    PutBe32(out, 0); // ep: 0 from the server
}

} // namespace

std::optional<OpHeader> ParseOpHeader(std::span<const uint8_t> bytes)
{
    if (bytes.size() < kOpHeaderSize) {
        return std::nullopt;
    }
    return OpHeader{ReadBe16(bytes, 0), ReadBe16(bytes, 2), ReadBe32(bytes, 4)};
}

std::string ParseBusId(std::span<const uint8_t> bytes)
{
    const auto n = std::min(bytes.size(), kBusIdSize);
    const auto end = std::find(bytes.begin(), bytes.begin() + static_cast<std::ptrdiff_t>(n), 0);
    return std::string(bytes.begin(), end);
}

std::vector<uint8_t> EncodeDevListReply(const std::vector<ExportedDevice> &devices)
{
    std::vector<uint8_t> out;
    PutOpHeader(out, OpCode::RepDevList, 0);
    PutBe32(out, static_cast<uint32_t>(devices.size()));
    for (const auto &d : devices) {
        PutDeviceRecord(out, d);
        for (const auto &i : d.interfaces) {
            out.push_back(i.interfaceClass);
            out.push_back(i.interfaceSubClass);
            out.push_back(i.interfaceProtocol);
            out.push_back(0); // padding
        }
    }
    return out;
}

std::vector<uint8_t> EncodeImportReply(const ExportedDevice *device)
{
    std::vector<uint8_t> out;
    if (device == nullptr) {
        PutOpHeader(out, OpCode::RepImport, 1);
        return out;
    }
    PutOpHeader(out, OpCode::RepImport, 0);
    PutDeviceRecord(out, *device); // no interface array in the import reply
    return out;
}

std::optional<BasicHeader> ParseBasicHeader(std::span<const uint8_t> bytes)
{
    if (bytes.size() < 20) {
        return std::nullopt;
    }
    BasicHeader h;
    h.command = static_cast<Command>(ReadBe32(bytes, 0));
    h.seqnum = ReadBe32(bytes, 4);
    h.devId = ReadBe32(bytes, 8);
    h.direction = ReadBe32(bytes, 12);
    h.ep = ReadBe32(bytes, 16);
    return h;
}

CmdSubmit ParseCmdSubmit(std::span<const uint8_t> header48)
{
    CmdSubmit c;
    c.base = *ParseBasicHeader(header48);
    c.transferFlags = ReadBe32(header48, 0x14);
    c.transferBufferLength = ReadBe32(header48, 0x18);
    c.startFrame = ReadBe32(header48, 0x1C);
    c.numberOfPackets = ReadBe32(header48, 0x20);
    c.interval = ReadBe32(header48, 0x24);
    std::copy_n(header48.begin() + 0x28, 8, c.setup.begin());
    return c;
}

CmdUnlink ParseCmdUnlink(std::span<const uint8_t> header48)
{
    CmdUnlink c;
    c.base = *ParseBasicHeader(header48);
    c.unlinkSeqnum = ReadBe32(header48, 0x14);
    return c;
}

std::vector<IsoPacketDescriptor> ParseIsoDescriptors(std::span<const uint8_t> bytes)
{
    std::vector<IsoPacketDescriptor> out;
    out.reserve(bytes.size() / kIsoDescriptorSize);
    for (size_t at = 0; at + kIsoDescriptorSize <= bytes.size(); at += kIsoDescriptorSize) {
        out.push_back(
            {ReadBe32(bytes, at), ReadBe32(bytes, at + 4), ReadBe32(bytes, at + 8),
             static_cast<int32_t>(ReadBe32(bytes, at + 12))});
    }
    return out;
}

std::vector<uint8_t> EncodeIsoFailure(
    uint32_t seqnum, int32_t status, uint32_t startFrame,
    std::span<const IsoPacketDescriptor> requested)
{
    std::vector<IsoPacketDescriptor> packets;
    packets.reserve(requested.size());
    for (const auto &r : requested) {
        packets.push_back({r.offset, r.length, 0, status});
    }
    const auto n = static_cast<uint32_t>(packets.size());
    return EncodeRetSubmit({seqnum, status, 0, startFrame, n, n}, {}, packets);
}

std::vector<uint8_t> EncodeIsoInCompletion(
    uint32_t seqnum, uint32_t startFrame, std::span<const IsoPacketDescriptor> requested,
    std::span<const IsoPacketResult> results, std::span<const uint8_t> buffer)
{
    std::vector<IsoPacketDescriptor> packets;
    std::vector<uint8_t> data;
    packets.reserve(requested.size());
    uint32_t errors = 0;
    for (size_t i = 0; i < requested.size(); ++i) {
        const auto &req = requested[i];
        IsoPacketResult r{req.offset, 0, Errno::kProto};
        if (i < results.size()) {
            r = results[i];
        }
        uint32_t length = std::min(r.length, req.length);
        if (r.offset >= buffer.size()) {
            length = 0;
        }
        else {
            length = std::min<uint32_t>(length, static_cast<uint32_t>(buffer.size() - r.offset));
        }
        if (length > 0) {
            const auto from = buffer.begin() + r.offset;
            data.insert(data.end(), from, from + length);
        }
        packets.push_back({req.offset, req.length, length, r.status});
        if (r.status != 0) {
            ++errors;
        }
    }
    const auto n = static_cast<uint32_t>(packets.size());
    return EncodeRetSubmit(
        {seqnum, 0, static_cast<uint32_t>(data.size()), startFrame, n, errors}, data, packets);
}

std::vector<uint8_t> EncodeIsoOutCompletion(
    uint32_t seqnum, uint32_t startFrame, std::span<const IsoPacketDescriptor> requested)
{
    std::vector<IsoPacketDescriptor> packets;
    packets.reserve(requested.size());
    uint32_t actual = 0;
    for (const auto &req : requested) {
        packets.push_back({req.offset, req.length, req.length, 0});
        actual += req.length;
    }
    const auto n = static_cast<uint32_t>(packets.size());
    return EncodeRetSubmit({seqnum, 0, actual, startFrame, n, 0}, {}, packets);
}

std::vector<uint8_t> EncodeRetSubmit(
    const RetSubmit &ret, std::span<const uint8_t> inData, std::span<const IsoPacketDescriptor> iso)
{
    std::vector<uint8_t> out;
    out.reserve(kUrbHeaderSize + inData.size() + iso.size() * kIsoDescriptorSize);
    PutBasicHeader(out, Command::RetSubmit, ret.seqnum);
    PutBe32(out, static_cast<uint32_t>(ret.status));
    PutBe32(out, ret.actualLength);
    PutBe32(out, ret.startFrame);
    PutBe32(out, ret.numberOfPackets);
    PutBe32(out, ret.errorCount);
    out.insert(out.end(), 8, 0); // padding
    out.insert(out.end(), inData.begin(), inData.end());
    for (const auto &d : iso) {
        PutBe32(out, d.offset);
        PutBe32(out, d.length);
        PutBe32(out, d.actualLength);
        PutBe32(out, static_cast<uint32_t>(d.status));
    }
    return out;
}

std::vector<uint8_t> EncodeRetUnlink(const RetUnlink &ret)
{
    std::vector<uint8_t> out;
    out.reserve(kUrbHeaderSize);
    PutBasicHeader(out, Command::RetUnlink, ret.seqnum);
    PutBe32(out, static_cast<uint32_t>(ret.status));
    out.insert(out.end(), 24, 0); // padding
    return out;
}

SetupPacket ParseSetup(const std::array<uint8_t, 8> &raw)
{
    SetupPacket s;
    s.requestType = raw[0];
    s.request = raw[1];
    s.value = static_cast<uint16_t>(raw[2] | (raw[3] << 8));
    s.index = static_cast<uint16_t>(raw[4] | (raw[5] << 8));
    s.length = static_cast<uint16_t>(raw[6] | (raw[7] << 8));
    return s;
}

std::optional<uint8_t>
VendorRecipientRewrite(uint8_t requestType, uint16_t index, std::span<const uint8_t> endpoints)
{
    constexpr uint8_t kTypeMask = 0x60;
    constexpr uint8_t kTypeVendor = 0x40;
    constexpr uint8_t kRecipientMask = 0x1F;
    constexpr uint8_t kRecipientEndpoint = 0x02;
    constexpr uint8_t kLastDefinedRecipient = 0x03; // other
    constexpr uint8_t kDeviceToHost = 0x80;
    if ((requestType & kTypeMask) != kTypeVendor || (requestType & kDeviceToHost) != 0) {
        return std::nullopt;
    }
    const uint8_t recipient = requestType & kRecipientMask;
    const auto endpoint = static_cast<uint8_t>(index & 0xFF);
    const bool reserved = recipient > kLastDefinedRecipient;
    const bool notAnEndpoint =
        recipient == kRecipientEndpoint &&
        std::find(endpoints.begin(), endpoints.end(), endpoint) == endpoints.end();
    if (!reserved && !notAnEndpoint) {
        return std::nullopt;
    }
    return static_cast<uint8_t>(requestType & ~kRecipientMask);
}

bool IsMediaTekUhwRead(const SetupPacket &setup, std::span<const uint8_t> endpoints)
{
    constexpr uint8_t kTypeMask = 0x60;
    constexpr uint8_t kTypeVendor = 0x40;
    constexpr uint8_t kRecipientEndpoint = 0x02;
    constexpr uint8_t kLastDefinedRecipient = 0x03;
    constexpr uint8_t kUhwRead = 0x01;
    if (!setup.IsDeviceToHost() || (setup.requestType & kTypeMask) != kTypeVendor ||
        setup.request != kUhwRead || setup.length != 4)
    {
        return false;
    }
    const auto endpoint = static_cast<uint8_t>(setup.index & 0xFF);
    return setup.Recipient() > kLastDefinedRecipient ||
           (setup.Recipient() == kRecipientEndpoint &&
            std::find(endpoints.begin(), endpoints.end(), endpoint) == endpoints.end());
}

SpecialRequest ClassifySetup(const SetupPacket &setup)
{
    constexpr uint8_t kReqClearFeature = 0x01;
    constexpr uint8_t kReqSetFeature = 0x03;
    constexpr uint8_t kReqSetConfiguration = 0x09;
    constexpr uint8_t kReqSetInterface = 0x0B;
    constexpr uint8_t kRecipDevice = 0x00;
    constexpr uint8_t kRecipInterface = 0x01;
    constexpr uint8_t kRecipEndpoint = 0x02;
    constexpr uint8_t kRtPort = 0x23; // class, other (port), host-to-device
    constexpr uint16_t kEndpointHalt = 0;
    constexpr uint16_t kPortFeatReset = 4;

    if (setup.request == kReqClearFeature && setup.requestType == kRecipEndpoint &&
        setup.value == kEndpointHalt)
    {
        return SpecialRequest::ClearEndpointHalt;
    }
    if (setup.request == kReqSetInterface && setup.requestType == kRecipInterface) {
        return SpecialRequest::SetInterface;
    }
    if (setup.request == kReqSetConfiguration && setup.requestType == kRecipDevice) {
        return SpecialRequest::SetConfiguration;
    }
    if (setup.request == kReqSetFeature && setup.requestType == kRtPort &&
        setup.value == kPortFeatReset)
    {
        return SpecialRequest::ResetDevice;
    }
    return SpecialRequest::None;
}

} // namespace UsbIp
