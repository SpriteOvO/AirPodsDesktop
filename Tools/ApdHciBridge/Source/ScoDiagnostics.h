//
// Diagnostics for SCO audio over the isochronous endpoints (AapAccess.md 8.24): during HFP the
// host sends a 63-byte packet every 6 ms while the link drains one every 7.5 ms. These counters
// say what the extra packets are, without keeping or logging any audio.
//
// The isochronous data is a stream of HCI SCO packets (Bluetooth Core, Vol 4, Part E, 5.4.3):
// a 12-bit connection handle with 2 flag bits, a one-byte length, then the data. With mSBC
// (wideband speech) every packet carries one 60-byte frame that starts with the H2 header
// 01 08 / 01 38 / 01 C8 / 01 F8, a sequence number that cycles through those four values
// (the H2 synchronization header of the Hands-Free Profile).
//

#pragma once

#include <array>
#include <cstddef>
#include <cstdint>
#include <optional>
#include <span>
#include <vector>

namespace Bridge::Sco {

class FrameCounter
{
public:
    struct Counts {
        uint64_t packets{};    // HCI SCO packets
        uint64_t badHeaders{}; // a length that cannot be one; the buffered bytes are dropped
        uint32_t minLength{UINT32_MAX}, maxLength{}; // their data lengths
        uint64_t msbc{};                             // packets whose data starts with an H2 header
        uint64_t inOrder{};                          // H2 sequence one after the previous frame's
        uint64_t repeated{};       // the same sequence number as the previous frame
        uint64_t skipped{};        // one or more sequence numbers missing
        uint64_t sameAsPrevious{}; // the previous packet's data again (mSBC: without the H2 header)
        uint64_t repeatsRecent{};  // data equal to one of the last 8 packets' (same rule)

        bool operator==(const Counts &rhs) const = default;
    };

    // Bytes from one isochronous packet, in order. A packet may end in the middle of an HCI SCO
    // packet; the rest is expected in the next one.
    void Feed(std::span<const uint8_t> bytes);
    // Returns the counts so far and starts new ones; the stream position is kept.
    Counts Take();
    // A new stream: alternate setting change, new session.
    void Reset();

private:
    void CountPacket(std::span<const uint8_t> data);

    std::vector<uint8_t> _partial; // an unfinished HCI SCO packet, header included
    std::optional<uint8_t> _lastSequence;
    std::optional<uint64_t> _lastHash;
    std::array<uint64_t, 8> _recent{}; // hashes of the last packets' data
    size_t _recentNext{0};
    Counts _counts;
};

} // namespace Bridge::Sco
