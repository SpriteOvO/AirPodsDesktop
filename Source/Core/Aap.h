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

#pragma once

// AAP, the AirPods' own control protocol on L2CAP PSM 0x1001 (Docs/Research/AapAccess.md 3.1).
// The bytes and their meaning come from GPL sources (LibrePods, GPL-3.0-or-later; LinuxPods,
// GPL-3.0), cited there. Pure: parsing and encoding only.
//
// Also the framing of the named pipe that the route C bridge (Tools/ApdHciBridge) serves AAP on
// (Tools/ApdHciBridge/Source/AapPipeProtocol.h; the two must stay in sync).

#include <array>
#include <cstdint>
#include <optional>
#include <span>
#include <variant>
#include <vector>

namespace Core::Aap {

// Control command 0x09, setting 0x0D (3.1).
enum class ListeningMode : uint8_t {
    Off = 1,
    NoiseCancellation = 2,
    Transparency = 3,
    Adaptive = 4,
};

struct ComponentBattery {
    uint8_t level{}; // percent
    bool charging{false};

    bool operator==(const ComponentBattery &rhs) const = default;
};

// 0x0004. A component that is not connected (status 04) is left empty: its level is a placeholder.
struct BatteryReport {
    std::optional<ComponentBattery> left, right, caseBox;

    bool operator==(const BatteryReport &rhs) const = default;
};

// 0x0009: one setting, as the AirPods report it.
struct ControlSetting {
    uint8_t id{};
    std::array<uint8_t, 4> data{};

    bool operator==(const ControlSetting &rhs) const = default;
};

using Packet = std::variant<BatteryReport, ControlSetting>;

// The packets the app uses; nullopt for anything else or anything malformed.
std::optional<Packet> Parse(std::span<const uint8_t> sdu);

std::optional<ListeningMode> ListeningModeOf(const ControlSetting &setting);

// The packets to send, in order. Off needs "allow off" (setting 0x34) first on several models
// (Pro 3, Pro 2 USB-C), and the other models accept it too (3.1).
std::vector<std::vector<uint8_t>> EncodeSetListeningMode(ListeningMode mode);

namespace Pipe {

inline constexpr wchar_t kName[] = L"\\\\.\\pipe\\AirPodsDesktop.Aap.v1";
inline constexpr uint16_t kVersion = 1;
inline constexpr size_t kHeaderSize = 8;
inline constexpr size_t kMaxPayload = 1024;

enum class Type : uint16_t {
    Status = 1,     // u8 channelUp, u8 peerConnected[, u8 RadioState]
    AapPacket = 2,  // one AAP SDU
    SendResult = 3, // u8 accepted
    SendAap = 16,   // app -> bridge: one AAP SDU (control commands only)
};

struct Frame {
    Type type{};
    std::vector<uint8_t> payload;
};

// Why the bridge has a radio or not. OtherDriver: the radio is present but another driver took
// it, typically a vendor package from Windows Update; the app offers the repair then
// (Docs/Research/AapAccess.md 8.25).
enum class RadioState : uint8_t {
    Serving = 0,
    Unavailable = 1,
    OtherDriver = 2,
};

struct Status {
    bool channelUp{false};
    bool peerConnected{false};
    RadioState radio{RadioState::Unavailable};

    bool operator==(const Status &rhs) const = default;
};

// A Status payload. Bridges before the radio byte send two bytes and are serving; an unknown
// radio value reads as Unavailable. nullopt when shorter than two bytes.
std::optional<Status> ParseStatus(std::span<const uint8_t> payload);

std::vector<uint8_t> Encode(Type type, std::span<const uint8_t> payload);

// Accumulates bytes from the pipe and returns complete frames. After a malformed header it is
// broken for good: the connection must be dropped.
class FrameReader
{
public:
    std::vector<Frame> Push(std::span<const uint8_t> bytes);
    bool Broken() const
    {
        return _broken;
    }

private:
    std::vector<uint8_t> _buffer;
    bool _broken{false};
};

} // namespace Pipe

} // namespace Core::Aap
