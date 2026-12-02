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
#include <bit>
#include <iterator>
#include <string>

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

std::vector<uint8_t> Control(uint8_t id, uint8_t value, uint8_t second = 0x00)
{
    return {0x04, 0x00, 0x04, 0x00, 0x09, 0x00, id, value, second, 0x00, 0x00};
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

// Null-terminated strings around the manufacturer, which is always "Apple Inc." (see DeviceInfo).
std::optional<DeviceInfo> ParseDeviceInfo(std::span<const uint8_t> sdu)
{
    const std::string body(sdu.begin() + 6, sdu.end());
    static const std::string kManufacturer{"Apple Inc.", 11}; // with its terminator
    const auto maker = body.find(kManufacturer);
    if (maker == std::string::npos || maker < 2 || body[maker - 1] != '\0') {
        return std::nullopt;
    }
    // The string that ends at the terminator at body[end].
    const auto before = [&body](size_t end) -> std::optional<std::pair<size_t, size_t>> {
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
    const auto model = before(maker - 1);
    if (!model || model->first < 1) {
        return std::nullopt;
    }
    const auto name = before(model->first - 1);
    if (!name) {
        return std::nullopt;
    }
    // After the manufacturer: the serial number (the bridge leaves it empty), then the version.
    const size_t serialEnd = body.find('\0', maker + kManufacturer.size());
    if (serialEnd == std::string::npos) {
        return std::nullopt;
    }
    const size_t versionEnd = body.find('\0', serialEnd + 1);
    if (versionEnd == std::string::npos) {
        return std::nullopt;
    }
    DeviceInfo info;
    info.name = body.substr(name->first, name->second - name->first);
    info.modelNumber = body.substr(model->first, model->second - model->first);
    info.firmwareVersion = body.substr(serialEnd + 1, versionEnd - serialEnd - 1);
    if (const size_t secondEnd = body.find('\0', versionEnd + 1); secondEnd != std::string::npos) {
        info.secondVersion = body.substr(versionEnd + 1, secondEnd - versionEnd - 1);
    }
    return info;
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
    case 0x0006:
        // 04 00 04 00 06 00 [primary] [secondary]: 00 in ear, 01 out, 02 in the open case,
        // 03 in the closed case.
        if (sdu.size() >= 8 && sdu[6] <= 3 && sdu[7] <= 3) {
            return Packet{
                EarState{static_cast<EarPlacement>(sdu[6]), static_cast<EarPlacement>(sdu[7])}};
        }
        break;
    case 0x0008:
        // 04 00 04 00 08 00 [PP] 00 [SS] [TT]: PP 01 left is primary, 02 right.
        if (sdu.size() >= 10 && (sdu[6] == 0x01 || sdu[6] == 0x02)) {
            return Packet{PrimaryPod{sdu[6] == 0x01}};
        }
        break;
    case 0x0009:
        if (sdu.size() == 11) {
            return Packet{ControlSetting{sdu[6], {sdu[7], sdu[8], sdu[9], sdu[10]}}};
        }
        break;
    case 0x001D:
        if (auto info = ParseDeviceInfo(sdu)) {
            return Packet{std::move(*info)};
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

SidePlacement PlacementBySide(const EarState &ear, const PrimaryPod &primary)
{
    return primary.left ? SidePlacement{ear.primary, ear.secondary}
                        : SidePlacement{ear.secondary, ear.primary};
}

uint8_t ModeBit(ListeningMode mode)
{
    // Off 0x01, noise cancellation 0x02, transparency 0x04, adaptive 0x08 (3.1).
    return static_cast<uint8_t>(1u << (static_cast<unsigned>(mode) - 1));
}

bool Apply(Controls &controls, const ControlSetting &setting)
{
    // Booleans are 01 on and 02 off, not 1 and 0 (3.1).
    const auto boolean = [&]() -> std::optional<bool> {
        if (setting.data[0] == 0x01 || setting.data[0] == 0x02) {
            return setting.data[0] == 0x01;
        }
        return std::nullopt;
    };
    switch (setting.id) {
    case 0x0D:
        if (const auto mode = ListeningModeOf(setting)) {
            controls.listeningMode = mode;
            return true;
        }
        return false;
    case 0x28:
        if (const auto value = boolean()) {
            controls.conversationAwareness = value;
            return true;
        }
        return false;
    case 0x26:
        if (const auto value = boolean()) {
            controls.personalizedVolume = value;
            return true;
        }
        return false;
    case 0x1B:
        if (const auto value = boolean()) {
            controls.oneBudNoiseCancellation = value;
            return true;
        }
        return false;
    case 0x2E:
        if (setting.data[0] <= 100) {
            controls.adaptiveStrength = setting.data[0];
            return true;
        }
        return false;
    case 0x35:
        if (const auto value = boolean()) {
            controls.sleepDetection = value;
            return true;
        }
        return false;
    case 0x18:
        if (setting.data[0] <= 2) {
            controls.pressAndHoldDuration = setting.data[0];
            return true;
        }
        return false;
    case 0x1F:
        // The level, then a second byte (0x50 on AirPods 5) whose meaning is unknown.
        if (setting.data[0] <= 100) {
            controls.toneVolume = setting.data[0];
            return true;
        }
        return false;
    case 0x1A:
        if (setting.data[0] != 0 && (setting.data[0] & ~0x0F) == 0) {
            controls.pressAndHoldModes = setting.data[0];
            return true;
        }
        return false;
    default:
        return false;
    }
}

std::vector<uint8_t> EncodeSetConversationAwareness(bool enabled)
{
    return Control(0x28, enabled ? 0x01 : 0x02);
}

std::vector<uint8_t> EncodeSetPersonalizedVolume(bool enabled)
{
    return Control(0x26, enabled ? 0x01 : 0x02);
}

std::vector<uint8_t> EncodeSetOneBudNoiseCancellation(bool enabled)
{
    return Control(0x1B, enabled ? 0x01 : 0x02);
}

std::optional<std::vector<uint8_t>> EncodeSetAdaptiveStrength(uint8_t level)
{
    if (level > 100) {
        return std::nullopt;
    }
    return Control(0x2E, level);
}

std::optional<std::vector<uint8_t>> EncodeRename(std::string_view utf8Name)
{
    if (utf8Name.empty() || utf8Name.size() > kMaxNameBytes) {
        return std::nullopt;
    }
    for (const char c : utf8Name) {
        const auto b = static_cast<uint8_t>(c);
        if (b < 0x20 || b == 0x7F) {
            return std::nullopt;
        }
    }
    std::vector<uint8_t> sdu{
        0x04, 0x00, 0x04, 0x00, 0x1A, 0x00, 0x01, static_cast<uint8_t>(utf8Name.size()), 0x00};
    sdu.insert(sdu.end(), utf8Name.begin(), utf8Name.end());
    return sdu;
}

std::vector<uint8_t> EncodeSetSleepDetection(bool enabled)
{
    return Control(0x35, enabled ? 0x01 : 0x02);
}

std::optional<std::vector<uint8_t>> EncodeSetPressAndHoldDuration(uint8_t duration)
{
    if (duration > 2) {
        return std::nullopt;
    }
    return Control(0x18, duration);
}

std::optional<std::vector<uint8_t>> EncodeSetToneVolume(uint8_t level)
{
    if (level > 100) {
        return std::nullopt;
    }
    return Control(0x1F, level, 0x50);
}

std::optional<std::vector<uint8_t>> EncodeSetPressAndHoldModes(uint8_t modeBits)
{
    if ((modeBits & ~0x0F) != 0 || std::popcount(modeBits) < 2) {
        return std::nullopt;
    }
    return Control(0x1A, modeBits);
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
