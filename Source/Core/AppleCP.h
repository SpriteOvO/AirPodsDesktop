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

#include <vector>

#include "Base.h"

// AppleCP = Apple Continuity Protocols
//
namespace Core::AppleCP {

#pragma pack(push)
#pragma pack(1)
enum class PacketType : uint8_t {
    AirPrint = 0x3,
    AirDrop = 0x5,
    HomeKit = 0x6,
    ProximityPairing = 0x7,
    HeySiri = 0x8,
    AirPlay = 0x9,
    MagicSwitch = 0xB,
    Handoff = 0xC,
    InstantHotspotTetheringTargetPresence = 0xD,
    InstantHotspotTetheringSourcePresence = 0xE,
    NearbyAction = 0xF,
    NearbyInfo = 0x10,
};

enum class Color : uint8_t {
    White = 0x0,
    Black = 0x1,
    Red = 0x2,
    Blue = 0x3,
    Pink = 0x4,
    Gray = 0x5,
    Silver = 0x6,
    Gold = 0x7,
    RoseGold = 0x8,
    SpaceGray = 0x9,
    DarkBlue = 0xA,
    LightBlue = 0xB,
    Yellow = 0xC,
    // Observed from a Space Gray AirPods Max (0x200A). Values for other Max colors are unknown.
    MaxSpaceGray = 0xF,
};

struct Header {
    PacketType packetType;
    uint8_t remainingLength; // Remaining length of this packet
};

constexpr uint16_t VendorId = 76;

// About "Flipped":
//
//      In other similar projects, you may see a variable called "IsFlipped".
//
//      When this variable is true, you need to return the right earphone data for the left
//      earphone, and vice versa.
//
//      In my guess, there is no distinction between left and right earphones in the protocol
//      structure, and the left and right earphones use almost the same program.
//
//      So there are no fields named "left" and "right", but "current" and "another" fields
//      instead.
//
//
// About 2 discoverable devices for 1 AirPods:
//
//      So, if you've researched the AirPods protocol, you may have noticed a rather strange
//      fact.
//
//      That is, the only AirPods you have sometimes have two discoverable devices, and
//      sometimes only one discoverable device.
//
//      This is because AirPods currently have two Bluetooth modules in two earphones and none
//      in the case.
//
//      Perhaps for power saving and the battery balancing feature of the two earphones (I'm not
//      sure if these are the reasons), when both earphones are working or charging at the same
//      time, only the Bluetooth device in one of the earphones is discoverable, and when only
//      one earphone is working and the other is charging (lid opened), the Bluetooth device in
//      both earphones is made discoverable, and the battery of the case is sent and synced.
//
//
// About trusting this packet:
//
//      Nothing in it proves who sent it. The model id, battery, in-ear, lid and case fields are
//      cleartext that any sender chooses, the advertiser address is random and can be copied,
//      and the encrypted tail cannot be checked without keys that only an AAP connection gives.
//
//      The checks around it (the bound model, `rssi_min`, the battery and RSSI plausibility
//      rules in `StateManager`) only tell a likely packet from an unlikely one. A sender in
//      Bluetooth range that copies the real AirPods' fields passes them.
//
//      What follows from that is limited, and accepted: such a sender can change the state the
//      app shows and, with automatic ear detection on, pause the user's media or resume what
//      the app itself paused. It cannot do more, and a limit on how often that happens would
//      not stop it (one packet pauses) while it would also swallow real ear changes.
//
//      When the HCI bridge has an AAP channel open, the in-ear state comes from that channel
//      instead (`Manager::WithAap`). The link behind it is encrypted with the pairing's link
//      key, so advertisements no longer decide ear detection there.
//
class AirPods : Header
{
public:
    static bool IsValid(const std::vector<uint8_t> &data);
    static Core::AirPods::Model GetModel(uint16_t modelId);

    Core::AirPods::Side GetBroadcastedSide() const;
    bool IsLeftBroadcasted() const;
    bool IsRightBroadcasted() const;

    Core::AirPods::Model GetModel() const;

    Core::AirPods::Battery GetLeftBattery() const;
    Core::AirPods::Battery GetRightBattery() const;
    Core::AirPods::Battery GetCaseBattery() const;

    bool IsLeftCharging() const;
    bool IsRightCharging() const;
    bool IsCaseCharging() const;

    bool IsBothPodsInCase() const;
    bool IsLidOpened() const;

    bool IsLeftInEar() const;
    bool IsRightInEar() const;

    Color GetColor() const;

    AirPods Desensitize() const;

private:
    uint8_t unk1[1];
    uint16_t modelId;
    struct {
        uint8_t unk4 : 1;
        uint8_t currInEar : 1;
        uint8_t bothInCase : 1;
        uint8_t anotInEar : 1;
        uint8_t unk6 : 1;
        uint8_t broadcastFrom : 1; // This advertisement is broadcast from which earphone.
        uint8_t unk7 : 1;
        uint8_t unk8 : 1;
    };
    struct {
        uint8_t curr : 4;         // Battery remaining [0, 10], otherwise unavailable
        uint8_t anot : 4;         // Battery remaining [0, 10], otherwise unavailable
        uint8_t caseBox : 4;      // Battery remaining [0, 10], otherwise unavailable
        uint8_t currCharging : 1; // If it's charging (value != 0)
        uint8_t anotCharging : 1; // If it's charging (value != 0)
        uint8_t caseCharging : 1; // If it's charging (value != 0)
        uint8_t unk9 : 1;
    } battery;
    struct {
        uint8_t switchCount : 3; // This count increases if the lid opened or closed once, and
                                 // resets if overflow or no longer broadcasting advertisements
        uint8_t closed : 1;
        uint8_t unk10 : 4;
    } lid;
    Color color; // Verified on white AirPods 5 (0x0) and Space Gray AirPods Max (0xF)
    uint8_t unk11[1];
    uint8_t unk12[16]; // Hash or encrypted payload
};
static_assert(sizeof(AirPods) == 27);
#pragma pack(pop)

template <class T>
concept KindOfACPStruct = std::is_base_of_v<Header, T>;

template <KindOfACPStruct T>
std::optional<T> As(const std::vector<uint8_t> &data)
{
    if (!T::IsValid(data)) {
        return std::nullopt;
    }

    return *(T *)data.data();
}
} // namespace Core::AppleCP
