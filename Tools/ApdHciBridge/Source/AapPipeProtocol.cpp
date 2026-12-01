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

bool ForwardToApp(std::span<const uint8_t> sdu)
{
    // 04 00 04 00 [opcode lo] [opcode hi] ...
    if (sdu.size() < 6 || sdu[0] != 0x04 || sdu[1] != 0x00 || sdu[2] != 0x04 || sdu[3] != 0x00) {
        return false;
    }
    const uint16_t opcode = static_cast<uint16_t>(sdu[4] | (sdu[5] << 8));
    // Battery, ear state, primary pod, settings. Not 0x002B (known hosts and their addresses),
    // 0x001D (device information) or 0x0031 (keys).
    return opcode == 0x0004 || opcode == 0x0006 || opcode == 0x0008 || opcode == 0x0009;
}

void ReplayCache::Put(std::span<const uint8_t> sdu)
{
    if (!ForwardToApp(sdu)) {
        return;
    }
    const uint32_t opcode = static_cast<uint32_t>(sdu[4] | (sdu[5] << 8));
    uint32_t key = opcode << 8;
    if (opcode == 0x0009 && sdu.size() >= 7) {
        key |= sdu[6]; // one entry per setting id
    }
    _latest[key].assign(sdu.begin(), sdu.end());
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
