//
// Paces isochronous SCO OUT to the rate SCO IN arrives at (Docs/Research/AapAccess.md 8.24).
// Pure: no Windows, no clock of its own; the caller passes the time.
//
// Through the bridge the host sends SCO OUT faster than the air interface drains it (about
// 25% more on 2026-11-30, one 63-byte packet every 6 ms instead of 7.5 ms), and the controller
// drops the surplus with Data_Buffer_Overflow. The host clocks itself on the OUT completions,
// so holding an OUT transfer until the controller has delivered as many bytes on IN slows the
// host down to the air rate. SCO links are symmetric, and both directions use the same packet
// size for the alternate setting, so IN bytes are the controller's own clock.
//
// Rules:
//   - Credit grows with every IN byte, capped at kBurstBytes, and each OUT transfer spends its
//     size. An OUT transfer goes at once when nothing is held and the credit covers it;
//     otherwise it is held, and held transfers leave in order as IN credit arrives.
//   - Without IN data for kStaleMs (a new stream, or IN stopped), nothing is paced: every held
//     transfer goes, then the new one, as without pacing. So pacing can delay OUT but never
//     stall it on a missing IN stream.
//   - At most kMaxHeld transfers are held; one more drops the oldest: it is answered as sent
//     but never reaches the controller. That only happens if the host does not slow down, and
//     it loses the same surplus the controller would drop, without the overflow and with a
//     bounded delay.
//

#pragma once

#include <cstddef>
#include <cstdint>
#include <deque>
#include <optional>

namespace Sco {

class OutPacer
{
public:
    // About four packets: below the six SCO buffers of the controller (Read_Buffer_Size on the
    // AX211, 8.19), so a burst after the host fell behind cannot overflow it either.
    static constexpr size_t kBurstBytes = 256;
    // IN transfers arrive every 8-13 ms while SCO runs.
    static constexpr int64_t kStaleMs = 50;
    // About 50 ms of audio at one transfer every 6 ms.
    static constexpr size_t kMaxHeld = 8;

    struct Decision {
        size_t releaseHeld{}; // send this many held transfers first, oldest first
        size_t dropHeld{};    // then drop this many, oldest first
        bool sendNow{};       // then this one; false: it is now the newest held transfer
    };

    struct Stats {
        uint64_t held{};    // transfers that had to wait
        uint64_t dropped{}; // held transfers dropped by kMaxHeld
        uint64_t unpaced{}; // transfers sent without pacing (no recent IN)
    };

    // An OUT transfer of `bytes` is ready at nowMs.
    Decision Submit(size_t bytes, int64_t nowMs);
    // IN delivered `bytes` at nowMs. Returns how many held transfers go now, oldest first.
    size_t OnIn(size_t bytes, int64_t nowMs);
    // The held transfer at `index` (0 = oldest) left without being sent, e.g. it was unlinked.
    void Remove(size_t index);
    // A new session or alternate setting: forget the credit, the held transfers and the clock.
    void Reset();

    size_t HeldCount() const
    {
        return _held.size();
    }
    // Returns the counters since the last call and clears them.
    Stats TakeStats();

private:
    bool Paced(int64_t nowMs) const;

    std::deque<size_t> _held; // sizes, oldest first
    size_t _credit{};
    std::optional<int64_t> _lastInMs;
    Stats _stats;
};

} // namespace Sco
