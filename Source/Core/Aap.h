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
#include <string>
#include <string_view>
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

// 0x0006: where each pod is. The packet names the primary and the secondary pod only; 0x0008
// says which one is left (3.1).
enum class EarPlacement : uint8_t {
    InEar = 0,
    OutOfEar = 1,
    InCaseLidOpen = 2,
    InCaseLidClosed = 3,
};

struct EarState {
    EarPlacement primary{EarPlacement::OutOfEar};
    EarPlacement secondary{EarPlacement::OutOfEar};

    bool operator==(const EarState &rhs) const = default;
};

// 0x0008: which pod is the primary one.
struct PrimaryPod {
    bool left{false};

    bool operator==(const PrimaryPod &rhs) const = default;
};

// Device information (0x001D), as the bridge passes it on: the AirPods' name, model number and
// firmware version (the first of the two versions; LibrePods lists both without telling them
// apart). The strings are null-terminated UTF-8 with the manufacturer ("Apple Inc.") third; the
// bytes before the name are not documented, so the strings are found from the manufacturer.
struct DeviceInfo {
    std::string name, modelNumber, firmwareVersion;
    std::string secondVersion; // the second version string, its meaning undocumented

    bool operator==(const DeviceInfo &rhs) const = default;
};

using Packet = std::variant<BatteryReport, ControlSetting, EarState, PrimaryPod, DeviceInfo>;

// The packets the app uses; nullopt for anything else or anything malformed.
std::optional<Packet> Parse(std::span<const uint8_t> sdu);

std::optional<ListeningMode> ListeningModeOf(const ControlSetting &setting);

// Where each side is, once both packets have arrived.
struct SidePlacement {
    EarPlacement left, right;
};
SidePlacement PlacementBySide(const EarState &ear, const PrimaryPod &primary);

// Bits of setting 0x1A, the modes press-and-hold cycles through: one per listening mode.
uint8_t ModeBit(ListeningMode mode);

// The settings the app offers, each known once the AirPods reported it (0x0009). A model that
// never reports one does not have it, and the app does not offer it.
struct Controls {
    std::optional<ListeningMode> listeningMode;  // 0x0D
    std::optional<bool> conversationAwareness;   // 0x28
    std::optional<bool> personalizedVolume;      // 0x26
    std::optional<uint8_t> pressAndHoldModes;    // 0x1A, ModeBit() bits
    std::optional<uint8_t> adaptiveStrength;     // 0x2E, 0-100
    std::optional<bool> oneBudNoiseCancellation; // 0x1B, noise cancellation with one AirPod
    std::optional<bool> sleepDetection;          // 0x35, pause media when falling asleep
    std::optional<uint8_t> pressAndHoldDuration; // 0x18: 0 default, 1 shorter, 2 shortest (iOS)
    std::optional<uint8_t> toneVolume;           // 0x1F first byte, 0-100

    bool operator==(const Controls &rhs) const = default;
};

// Applies one reported setting. False when it is not one of Controls, or its value is not one
// the protocol defines (3.1).
bool Apply(Controls &controls, const ControlSetting &setting);

std::vector<uint8_t> EncodeSetConversationAwareness(bool enabled);
std::vector<uint8_t> EncodeSetPersonalizedVolume(bool enabled);
std::vector<uint8_t> EncodeSetOneBudNoiseCancellation(bool enabled);
// Nothing above 100.
std::optional<std::vector<uint8_t>> EncodeSetAdaptiveStrength(uint8_t level);
std::vector<uint8_t> EncodeSetSleepDetection(bool enabled);
// Nothing above 2.
std::optional<std::vector<uint8_t>> EncodeSetPressAndHoldDuration(uint8_t duration);
// Nothing above 100. The second byte is 0x50, as AirPods 5 reports it (AapAccess.md 8.30).
std::optional<std::vector<uint8_t>> EncodeSetToneVolume(uint8_t level);
// Nothing when the modes are fewer than two: press-and-hold needs two to switch between.
std::optional<std::vector<uint8_t>> EncodeSetPressAndHoldModes(uint8_t modeBits);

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

// Whether the AirPods' own settings can be read and changed now, and if not, why: what the
// surfaces tell the user instead of hiding the settings (PRODUCT.md, principle 3).
enum class Availability : uint8_t {
    NoBridge,          // no route C bridge serving a radio (not installed, or not running)
    RadioTaken,        // the bridge's radio was taken by another driver; the repair fixes it
    WaitingForAirPods, // the bridge serves, the AirPods are not connected to it
    Connecting,        // the AirPods are connected, the AAP channel is not up yet
    Ready,             // the AAP channel is up
};

Availability GetAvailability(const Pipe::Status &status);

} // namespace Core::Aap
