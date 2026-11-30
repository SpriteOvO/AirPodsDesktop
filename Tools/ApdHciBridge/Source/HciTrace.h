//
// HCI metadata for the bridge's --hci-trace log (Docs/Research/AapAccess.md 8.15).
//
// HCI carries secrets: link keys (Link_Key_Notification, Link_Key_Request_Reply), LE long-term
// keys, IRKs, and the Bluetooth addresses of every nearby device. So this decoder is an
// allowlist: it always names the command or event, and it decodes a parameter only when the
// code below names that field explicitly and the field is a mode, status, reason or connection
// handle. Addresses, keys, names, class of device and advertising data are never decoded.
//
// Opcode and event code values are from the Bluetooth Core Specification, Vol 4, Part E,
// section 7.
//

#pragma once

#include <cstdint>
#include <map>
#include <optional>
#include <span>
#include <string>
#include <vector>

namespace Hci {

struct Described {
    std::string text;
    // Non-empty for high-rate packets (completed-packet counts, advertising reports) that the
    // tracer counts instead of logging one by one. The key is the packet's name.
    std::string noisyKey;
};

// An HCI command packet, as sent in the data stage of the class control request
// bmRequestType 0x20 / bRequest 0x00: opcode (2, little-endian), parameter length (1), params.
Described DescribeCommand(std::span<const uint8_t> packet);

// An HCI event packet, as read from the interrupt IN endpoint: event code (1), parameter length
// (1), params. A transfer that does not hold exactly one whole event is reported as such.
Described DescribeEvent(std::span<const uint8_t> packet);

// The status of a Command_Complete for HCI_Reset; nullopt for any other packet. A controller
// that lost its firmware (power loss across hibernate) answers Reset with an error: the Intel
// bootloader returns 0x01, Unknown HCI Command (seen on 2026-11-30).
std::optional<uint8_t> ResetCompleteStatus(std::span<const uint8_t> event);

// The status of a Command_Complete for `opcode`; nullopt for any other packet.
std::optional<uint8_t> CommandCompleteStatus(std::span<const uint8_t> event, uint16_t opcode);

// HCI ACL data packets as carried by one bulk transfer (possibly several back to back).
// Decodes only the L2CAP signaling channels (CID 0x0001 BR/EDR, 0x0005 LE), and only command
// codes, identifiers, PSMs, CIDs, results and credits: never configuration options, echo data or
// any channel payload. Every other frame, SMP (0x0006, 0x0007) included, is only counted.
// `fromHost` is true for host-to-controller data. Call it only once the controller is up
// (after a successful HCI_Read_Buffer_Size): during the Intel firmware download the bulk
// endpoint carries vendor data that is not ACL at all.
std::vector<Described> DescribeAcl(std::span<const uint8_t> transfer, bool fromHost);

// ACL connection handles opened (Connection_Complete, LE_(Enhanced_)Connection_Complete with
// status 0) or closed (Disconnection_Complete) by an event. The bridge decodes ACL only for
// handles it saw open, so vendor data on the bulk endpoint (the Intel firmware download, which
// can also happen mid-session after hibernate) is never read as L2CAP.
struct HandleChange {
    bool open{};
    uint16_t handle{};
};
std::optional<HandleChange> AclHandleChange(std::span<const uint8_t> event);

// The connection handle of the first ACL packet in a transfer.
std::optional<uint16_t> FirstAclHandle(std::span<const uint8_t> transfer);

std::string CommandName(uint16_t opcode);
std::string EventName(uint8_t code);

// Folds the noisy packets into periodic summary lines. Not thread-safe.
class Tracer
{
public:
    explicit Tracer(int64_t summaryIntervalMs = 5000) : _intervalMs(summaryIntervalMs) {}

    // Returns the lines to log for this packet, in order: a summary of the noisy packets
    // counted so far (before a non-noisy line, or once the interval has passed), then the
    // packet's own line unless it is noisy.
    std::vector<std::string> Feed(const Described &d, int64_t nowMs);

private:
    std::optional<std::string> TakeSummary(int64_t nowMs);

    int64_t _intervalMs;
    int64_t _lastSummaryMs{-1};
    std::map<std::string, uint64_t> _counts;
};

} // namespace Hci
