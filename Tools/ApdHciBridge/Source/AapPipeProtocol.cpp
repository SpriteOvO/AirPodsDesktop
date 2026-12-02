#include "AapPipeProtocol.h"

namespace AapPipe {

namespace {

void Put16(std::vector<uint8_t> &out, uint16_t v)
{
    out.push_back(static_cast<uint8_t>(v & 0xFF));
    out.push_back(static_cast<uint8_t>(v >> 8));
}

void Put32(std::vector<uint8_t> &out, uint32_t v)
{
    for (int i = 0; i < 4; ++i) {
        out.push_back(static_cast<uint8_t>(v >> (8 * i)));
    }
}

} // namespace

std::vector<uint8_t> Encode(Type type, std::span<const uint8_t> payload)
{
    std::vector<uint8_t> out;
    out.reserve(kHeaderSize + payload.size());
    Put16(out, kVersion);
    Put16(out, static_cast<uint16_t>(type));
    Put32(out, static_cast<uint32_t>(payload.size()));
    out.insert(out.end(), payload.begin(), payload.end());
    return out;
}

std::vector<uint8_t> EncodeStatus(bool channelUp, bool peerConnected, RadioState radio)
{
    const uint8_t payload[] = {
        static_cast<uint8_t>(channelUp ? 1 : 0), static_cast<uint8_t>(peerConnected ? 1 : 0),
        static_cast<uint8_t>(radio)};
    return Encode(Type::Status, payload);
}

std::optional<Header> ParseHeader(std::span<const uint8_t> b)
{
    if (b.size() < kHeaderSize) {
        return std::nullopt;
    }
    Header h;
    h.version = static_cast<uint16_t>(b[0] | (b[1] << 8));
    const auto type = static_cast<uint16_t>(b[2] | (b[3] << 8));
    h.length = static_cast<uint32_t>(b[4] | (b[5] << 8) | (b[6] << 16) | (b[7] << 24));
    if (h.version != kVersion || h.length > kMaxPayload) {
        return std::nullopt;
    }
    switch (static_cast<Type>(type)) {
    case Type::Status:
    case Type::AapPacket:
    case Type::SendResult:
    case Type::SendAap:
        h.type = static_cast<Type>(type);
        return h;
    }
    return std::nullopt;
}

std::optional<DeviceInfo> ParseDeviceInfo(std::span<const uint8_t> sdu)
{
    if (sdu.size() < 6 || sdu[0] != 0x04 || sdu[1] != 0x00 || sdu[2] != 0x04 || sdu[3] != 0x00 ||
        sdu[4] != 0x1D || sdu[5] != 0x00)
    {
        return std::nullopt;
    }
    const std::string body(sdu.begin() + 6, sdu.end());
    static const std::string kManufacturer{"Apple Inc.", 11}; // with its terminator
    const auto maker = body.find(kManufacturer);
    if (maker == std::string::npos || maker < 2 || body[maker - 1] != '\0') {
        return std::nullopt;
    }
    // Back from the manufacturer: the model number, then the name.
    const auto stringBefore = [&body](size_t end) -> std::optional<std::pair<size_t, size_t>> {
        // [start, end) ends at a terminator at body[end].
        if (end == 0) {
            return std::nullopt;
        }
        const auto zero = body.rfind('\0', end - 1);
        const size_t start = zero == std::string::npos ? 0 : zero + 1;
        if (start >= end) {
            return std::nullopt;
        }
        return std::pair{start, end};
    };
    const auto model = stringBefore(maker - 1);
    if (!model || model->first < 1) {
        return std::nullopt;
    }
    const auto name = stringBefore(model->first - 1);
    if (!name) {
        return std::nullopt;
    }
    // Forward from it: the serial number, version 1, version 2.
    std::vector<std::string> after;
    size_t at = maker + kManufacturer.size();
    for (int i = 0; i < 3; ++i) {
        const auto zero = body.find('\0', at);
        if (zero == std::string::npos) {
            return std::nullopt;
        }
        after.push_back(body.substr(at, zero - at));
        at = zero + 1;
    }
    DeviceInfo info;
    info.name = body.substr(name->first, name->second - name->first);
    info.modelNumber = body.substr(model->first, model->second - model->first);
    info.version1 = after[1];
    info.version2 = after[2];
    return info;
}

std::vector<uint8_t> EncodeDeviceInfo(const DeviceInfo &info)
{
    std::vector<uint8_t> out{0x04, 0x00, 0x04, 0x00, 0x1D, 0x00};
    for (const std::string &s :
         {info.name, info.modelNumber, std::string{"Apple Inc."}, std::string{}, info.version1,
          info.version2})
    {
        out.insert(out.end(), s.begin(), s.end());
        out.push_back(0x00);
    }
    return out;
}

std::optional<std::string> RenamedTo(std::span<const uint8_t> sdu)
{
    // 04 00 04 00 1A 00 01 [length] 00 [UTF-8 name] (LinuxPods aap/rename.md).
    if (sdu.size() < 10 || sdu[0] != 0x04 || sdu[1] != 0x00 || sdu[2] != 0x04 || sdu[3] != 0x00 ||
        sdu[4] != 0x1A || sdu[5] != 0x00 || sdu[6] != 0x01 || sdu[8] != 0x00 ||
        sdu[7] != sdu.size() - 9)
    {
        return std::nullopt;
    }
    return std::string(sdu.begin() + 9, sdu.end());
}

std::optional<std::vector<uint8_t>> ForApp(std::span<const uint8_t> sdu)
{
    // 04 00 04 00 [opcode lo] [opcode hi] ...
    if (sdu.size() < 6 || sdu[0] != 0x04 || sdu[1] != 0x00 || sdu[2] != 0x04 || sdu[3] != 0x00) {
        return std::nullopt;
    }
    const uint16_t opcode = static_cast<uint16_t>(sdu[4] | (sdu[5] << 8));
    if (opcode == 0x0004 || opcode == 0x0006 || opcode == 0x0008 || opcode == 0x0009) {
        return std::vector<uint8_t>(sdu.begin(), sdu.end());
    }
    if (opcode == 0x001D) {
        if (const auto info = ParseDeviceInfo(sdu)) {
            return EncodeDeviceInfo(*info);
        }
    }
    return std::nullopt;
}

bool ForwardToApp(std::span<const uint8_t> sdu)
{
    return ForApp(sdu).has_value();
}

void ReplayCache::Put(std::span<const uint8_t> sdu)
{
    if (const auto name = RenamedTo(sdu)) {
        const auto kept = _latest.find(0x001Du << 8);
        if (kept != _latest.end()) {
            if (auto info = ParseDeviceInfo(kept->second)) {
                info->name = *name;
                kept->second = EncodeDeviceInfo(*info);
            }
        }
        return;
    }
    const auto forApp = ForApp(sdu);
    if (!forApp) {
        return;
    }
    const uint32_t opcode = static_cast<uint32_t>(sdu[4] | (sdu[5] << 8));
    uint32_t key = opcode << 8;
    if (opcode == 0x0009 && sdu.size() >= 7) {
        key |= sdu[6]; // one entry per setting id
    }
    _latest[key] = *forApp;
}

std::vector<std::vector<uint8_t>> ReplayCache::All() const
{
    std::vector<std::vector<uint8_t>> out;
    out.reserve(_latest.size());
    for (const auto &[key, sdu] : _latest) {
        out.push_back(sdu);
    }
    return out;
}

} // namespace AapPipe
