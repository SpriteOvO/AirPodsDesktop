//
// AirPodsDesktop - AirPods Desktop User Experience Enhancement Program.
// Copyright (C) 2021-2022 SpriteOvO
//
// This program is free software: you can redistribute it and/or modify
// it under the terms of the GNU General Public License as published by
// the Free Software Foundation, either version 3 of the License, or
// (at your option) any later version.
//
// This program is distributed in the hope that it will be useful,
// but WITHOUT ANY WARRANTY; without even the implied warranty of
// MERCHANTABILITY or FITNESS FOR A PARTICULAR PURPOSE.  See the
// GNU General Public License for more details.
//
// You should have received a copy of the GNU General Public License
// along with this program.  If not, see <https://www.gnu.org/licenses/>.
//

#include "Aap.h"

#include <algorithm>
#include <iterator>

namespace Core::Aap {

namespace {

constexpr uint8_t kHeader[] = {0x04, 0x00, 0x04, 0x00};

bool HasHeader(std::span<const uint8_t> sdu)
{
    return sdu.size() >= 6 && std::equal(std::begin(kHeader), std::end(kHeader), sdu.begin());
}

uint16_t Opcode(std::span<const uint8_t> sdu)
{
    return static_cast<uint16_t>(sdu[4] | (sdu[5] << 8));
}

std::vector<uint8_t> Control(uint8_t id, uint8_t value)
{
    return {0x04, 0x00, 0x04, 0x00, 0x09, 0x00, id, value, 0x00, 0x00, 0x00};
}

// 04 00 04 00 04 00 [count] ([component] 01 [level] [status] 01) x count.
// Component 02 right, 04 left, 08 case; status 01 charging, 02 discharging, 04 not connected.
std::optional<BatteryReport> ParseBattery(std::span<const uint8_t> sdu)
{
    if (sdu.size() < 7) {
        return std::nullopt;
    }
    const size_t count = sdu[6];
    if (sdu.size() < 7 + 5 * count) {
        return std::nullopt;
    }
    BatteryReport report;
    for (size_t i = 0; i < count; ++i) {
        const auto c = sdu.subspan(7 + 5 * i, 5);
        const uint8_t status = c[3];
        if ((status != 0x01 && status != 0x02) || c[2] > 100) {
            continue; // unknown or not connected: the level is a placeholder
        }
        const ComponentBattery value{c[2], status == 0x01};
        switch (c[0]) {
        case 0x02:
            report.right = value;
            break;
        case 0x04:
            report.left = value;
            break;
        case 0x08:
            report.caseBox = value;
            break;
        default:
            break;
        }
    }
    return report;
}

} // namespace

std::optional<Packet> Parse(std::span<const uint8_t> sdu)
{
    if (!HasHeader(sdu)) {
        return std::nullopt;
    }
    switch (Opcode(sdu)) {
    case 0x0004:
        if (auto battery = ParseBattery(sdu)) {
            return Packet{*battery};
        }
        break;
    case 0x0009:
        if (sdu.size() == 11) {
            return Packet{ControlSetting{sdu[6], {sdu[7], sdu[8], sdu[9], sdu[10]}}};
        }
        break;
    default:
        break;
    }
    return std::nullopt;
}

std::optional<ListeningMode> ListeningModeOf(const ControlSetting &setting)
{
    if (setting.id != 0x0D || setting.data[0] < 1 || setting.data[0] > 4) {
        return std::nullopt;
    }
    return static_cast<ListeningMode>(setting.data[0]);
}

std::vector<std::vector<uint8_t>> EncodeSetListeningMode(ListeningMode mode)
{
    std::vector<std::vector<uint8_t>> out;
    if (mode == ListeningMode::Off) {
        out.push_back(Control(0x34, 0x01));
    }
    out.push_back(Control(0x0D, static_cast<uint8_t>(mode)));
    return out;
}

namespace Pipe {

std::vector<uint8_t> Encode(Type type, std::span<const uint8_t> payload)
{
    std::vector<uint8_t> out;
    out.reserve(kHeaderSize + payload.size());
    const auto put16 = [&](uint16_t v) {
        out.push_back(static_cast<uint8_t>(v & 0xFF));
        out.push_back(static_cast<uint8_t>(v >> 8));
    };
    put16(kVersion);
    put16(static_cast<uint16_t>(type));
    const auto length = static_cast<uint32_t>(payload.size());
    for (int i = 0; i < 4; ++i) {
        out.push_back(static_cast<uint8_t>(length >> (8 * i)));
    }
    out.insert(out.end(), payload.begin(), payload.end());
    return out;
}

std::optional<Status> ParseStatus(std::span<const uint8_t> payload)
{
    if (payload.size() < 2) {
        return std::nullopt;
    }
    Status status{.channelUp = payload[0] != 0, .peerConnected = payload[1] != 0};
    if (payload.size() < 3) {
        status.radio = RadioState::Serving;
    }
    else if (payload[2] <= static_cast<uint8_t>(RadioState::OtherDriver)) {
        status.radio = static_cast<RadioState>(payload[2]);
    }
    return status;
}

std::vector<Frame> FrameReader::Push(std::span<const uint8_t> bytes)
{
    std::vector<Frame> frames;
    if (_broken) {
        return frames;
    }
    _buffer.insert(_buffer.end(), bytes.begin(), bytes.end());
    size_t at = 0;
    while (_buffer.size() - at >= kHeaderSize) {
        const auto *h = _buffer.data() + at;
        const uint16_t version = static_cast<uint16_t>(h[0] | (h[1] << 8));
        const uint16_t type = static_cast<uint16_t>(h[2] | (h[3] << 8));
        const uint32_t length =
            static_cast<uint32_t>(h[4] | (h[5] << 8) | (h[6] << 16) | (h[7] << 24));
        const bool known = type == static_cast<uint16_t>(Type::Status) ||
                           type == static_cast<uint16_t>(Type::AapPacket) ||
                           type == static_cast<uint16_t>(Type::SendResult);
        if (version != kVersion || !known || length > kMaxPayload) {
            _broken = true;
            _buffer.clear();
            return frames;
        }
        if (_buffer.size() - at < kHeaderSize + length) {
            break;
        }
        frames.push_back(
            {static_cast<Type>(type),
             std::vector<uint8_t>(h + kHeaderSize, h + kHeaderSize + length)});
        at += kHeaderSize + length;
    }
    _buffer.erase(_buffer.begin(), _buffer.begin() + at);
    return frames;
}

} // namespace Pipe

} // namespace Core::Aap
