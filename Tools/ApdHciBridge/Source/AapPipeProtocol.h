//
// The bridge's named pipe protocol for the AirPodsDesktop app (Docs/Research/AapAccess.md 3.6).
// Pure: framing and the replay cache, no Windows.
//
// Every message: version (u16), type (u16), payload length (u32), all little-endian, then the
// payload (at most kMaxPayload bytes). A message with another version, an unknown type or an
// oversized payload ends the connection.
//
//   bridge -> app   Status      u8 channelUp, u8 peerConnected, u8 radio (RadioState; added
//                               after version 1 shipped, so a reader must accept 2 bytes)
//   bridge -> app   AapPacket   one AAP SDU from the AirPods (never 0x0031, proximity keys)
//   bridge -> app   SendResult  u8 accepted
//   app -> bridge   SendAap     one AAP SDU; the bridge accepts only the control settings it allows
//   (0x0009)
//
// When the app connects, the bridge sends Status, then the latest AapPacket of each kind it has
// seen on the current channel (ReplayCache), so the app does not wait for the next change.
//

#pragma once

#include <cstdint>
#include <map>
#include <string>
#include <optional>
#include <span>
#include <vector>

namespace AapPipe {

inline constexpr uint16_t kVersion = 1;
inline constexpr size_t kHeaderSize = 8;
inline constexpr size_t kMaxPayload = 1024;
inline constexpr wchar_t kPipeName[] = L"\\\\.\\pipe\\AirPodsDesktop.Aap.v1";

enum class Type : uint16_t {
    Status = 1,
    AapPacket = 2,
    SendResult = 3,
    SendAap = 16,
};

// Why the bridge has a radio or not (8.25). OtherDriver: the radio is present but bound to
// another driver, typically a vendor package from Windows Update that replaced the takeover; the
// app offers the repair then.
enum class RadioState : uint8_t {
    Serving = 0,
    Unavailable = 1,
    OtherDriver = 2,
};

struct Header {
    uint16_t version{};
    Type type{};
    uint32_t length{};
};

std::vector<uint8_t> Encode(Type type, std::span<const uint8_t> payload);
std::vector<uint8_t>
EncodeStatus(bool channelUp, bool peerConnected, RadioState radio = RadioState::Serving);
// nullopt when the header is not valid for this version (the connection must end).
std::optional<Header> ParseHeader(std::span<const uint8_t> header8);

// What of an AAP packet from the AirPods goes to the app: only what it uses, battery (0x0004),
// ear state (0x0006), primary pod (0x0008) and control settings (0x0009) as they are, and of the
// device information (0x001D) only the name, model number and versions, rebuilt without its
// undocumented header, the serial numbers and the encrypted fields. Nothing else, such as the
// known hosts with their addresses (0x002B) or the keys (0x0031).
std::optional<std::vector<uint8_t>> ForApp(std::span<const uint8_t> sdu);
bool ForwardToApp(std::span<const uint8_t> sdu);

// Device information (0x001D): null-terminated UTF-8 strings, name, model number, manufacturer
// ("Apple Inc."), serial number, version 1, version 2, then more serials and encrypted data
// (LibrePods device-info.md, AAP Definitions). The bytes before the name are not documented, so
// the strings are found from the manufacturer.
struct DeviceInfo {
    std::string name, modelNumber, version1, version2;
};
std::optional<DeviceInfo> ParseDeviceInfo(std::span<const uint8_t> sdu);
std::vector<uint8_t> EncodeDeviceInfo(const DeviceInfo &info);

// A rename the app sent (opcode 0x001A, AapInjector::AppSduAllowed checked it): the new name.
std::optional<std::string> RenamedTo(std::span<const uint8_t> sdu);

// The latest AAP packet per kind (only ForApp ones, as ForApp gives them): per opcode, and for
// control (0x0009) per setting id. A rename the app sent updates the kept device information,
// since the AirPods do not answer one.
class ReplayCache
{
public:
    void Put(std::span<const uint8_t> sdu);
    void Clear()
    {
        _latest.clear();
    }
    std::vector<std::vector<uint8_t>> All() const;

private:
    std::map<uint32_t, std::vector<uint8_t>> _latest;
};

} // namespace AapPipe
