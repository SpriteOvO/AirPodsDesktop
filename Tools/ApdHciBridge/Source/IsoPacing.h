//
// Timing for isochronous OUT transfers (SCO audio, host to controller).
//
// The host paces SCO by URB completions: it queues a few URBs and submits the next one when one
// completes. Natively a URB of N packets completes after N service intervals, one packet each,
// starting at the frame it was scheduled for, so the host sends exactly the air rate. Two things
// can make the bridge answer too early. The first is FrameDelayUs below (start frames ignored
// because usbip-win2 marks every URB ASAP); it is what happens with the Intel radio during HFP.
// The second is packing. WinUSB cannot take per-packet lengths for a write; it fills each
// interval up to the endpoint's maximum (WinUsb_WriteIsochPipeAsap). Host packets shorter than
// that go out in fewer intervals, and the URB completes early. With the Intel radio's 63-byte
// mSBC packets on alternate setting 6 this does not happen (8.28); OutPacer covers it anyway.
//
// Either way the host then sends faster than the link drains: during HFP the bridge saw 25% more
// OUT than IN and a Data_Buffer_Overflow every 30 ms (AapAccess.md 8.19, 8.28). Each OUT answer
// waits for the later of the two times.
//
// OutPacer: each URB is answered no earlier than it would have finished with one interval per
// packet, continuing from the previous URB while the host keeps the stream going.
//

#pragma once

#include "UsbIpProtocol.h"

#include <cstddef>
#include <cstdint>
#include <optional>

namespace Bridge::Iso {

// Microseconds between an isochronous endpoint's packets: 2^(bInterval-1) frames of 1 ms at
// full speed, microframes of 125 us at high speed (USB 2.0, 9.6.6). bInterval is clamped to 1-16.
int64_t PacketPeriodUs(UsbIp::Speed speed, uint8_t bInterval);

// Bytes one service interval carries: bits 0-10 of wMaxPacketSize, times the additional
// transactions in bits 11-12 at high speed.
uint32_t MaxBytesPerInterval(UsbIp::Speed speed, uint16_t wMaxPacketSize);

// The intervals WinUSB needs for `bytes` when it fills each one up to `maxPerInterval`.
size_t IntervalsWinUsbUses(size_t bytes, uint32_t maxPerInterval);

// The bus frame clock usbip-win2 (v.0.9.8.1) gives Windows: QueryBusTime is the system interrupt
// time in milliseconds, truncated to 32 bits. Every isochronous URB reaches the server marked ASAP
// (usbip-win2 adds the flag), but its start_frame is still the frame the client driver scheduled
// it for. The Intel driver schedules mSBC packets 7.5 frames apart and submits the next one when
// one completes; answered at once, it sends every 6 ms instead of 7.5 (AapAccess.md 8.28).
//
// The delay from `busTimeUs` (interrupt time in microseconds) until a transfer of `frames` frames
// that starts at `startFrame` would end. Nothing when start_frame does not look like that clock:
// more than kFrameBehindMs behind or kFrameAheadMs ahead (another client build, or a start_frame
// of 0 from a client that does not set it).
inline constexpr int64_t kFrameBehindMs = 100;
inline constexpr int64_t kFrameAheadMs = 500;
std::optional<int64_t> FrameDelayUs(uint32_t startFrame, size_t frames, int64_t busTimeUs);

class OutPacer
{
public:
    static constexpr int64_t kRestartGapUs = 100'000;

    // A URB of `packets` packets submitted at `nowUs`: returns the time to answer it. It starts
    // where the previous URB ended, even if that is a little in the past (an answer that went
    // out late must not slow the stream down), or now if the stream stopped for longer than
    // kRestartGapUs.
    int64_t Schedule(int64_t nowUs, size_t packets, int64_t periodUs);
    // A new stream (alternate setting change, new session).
    void Reset();

private:
    std::optional<int64_t> _end;
};

} // namespace Bridge::Iso
