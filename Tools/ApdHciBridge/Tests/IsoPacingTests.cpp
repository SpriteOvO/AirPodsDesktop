//
// Tests for the isochronous OUT timing (Source/IsoPacing.h).
//

#include "IsoPacing.h"

#include <cstdio>
#include <cstdlib>

namespace {

int g_failures = 0;

#define CHECK(cond)                                                                                \
    do {                                                                                           \
        if (!(cond)) {                                                                             \
            std::fprintf(stderr, "%s:%d: CHECK failed: %s\n", __FILE__, __LINE__, #cond);          \
            ++g_failures;                                                                          \
        }                                                                                          \
    } while (false)

using Bridge::Iso::OutPacer;
using UsbIp::Speed;

void Periods()
{
    CHECK(Bridge::Iso::PacketPeriodUs(Speed::Full, 1) == 1000);
    CHECK(Bridge::Iso::PacketPeriodUs(Speed::Full, 2) == 2000);
    CHECK(Bridge::Iso::PacketPeriodUs(Speed::High, 1) == 125);
    CHECK(Bridge::Iso::PacketPeriodUs(Speed::High, 4) == 1000);
    CHECK(Bridge::Iso::PacketPeriodUs(Speed::Full, 0) == 1000);         // clamped up to 1
    CHECK(Bridge::Iso::PacketPeriodUs(Speed::High, 99) == 125LL << 15); // clamped to 16
}

void Sizes()
{
    CHECK(Bridge::Iso::MaxBytesPerInterval(Speed::Full, 49) == 49);
    CHECK(Bridge::Iso::MaxBytesPerInterval(Speed::Full, 0x0800 | 49) == 49); // FS: no extras
    CHECK(Bridge::Iso::MaxBytesPerInterval(Speed::High, 0x0800 | 100) == 200);
    CHECK(Bridge::Iso::MaxBytesPerInterval(Speed::High, 0x1000 | 100) == 300);

    // 48 bytes the host spread over three 16-byte packets: WinUSB fills two 25-byte intervals.
    CHECK(Bridge::Iso::IntervalsWinUsbUses(51, 25) == 3);
    CHECK(Bridge::Iso::IntervalsWinUsbUses(51, 17) == 3);
    CHECK(Bridge::Iso::IntervalsWinUsbUses(48, 25) == 2);
    CHECK(Bridge::Iso::IntervalsWinUsbUses(0, 25) == 0);
    CHECK(Bridge::Iso::IntervalsWinUsbUses(10, 0) == 0);
}

void Pacing()
{
    OutPacer pacer;
    // The host queues three 8-packet URBs at once: each ends 8 ms after the previous one.
    CHECK(pacer.Schedule(1'000'000, 8, 1000) == 1'008'000);
    CHECK(pacer.Schedule(1'000'100, 8, 1000) == 1'016'000);
    CHECK(pacer.Schedule(1'000'200, 8, 1000) == 1'024'000);
    // The next one, submitted when the first was answered, continues the stream.
    CHECK(pacer.Schedule(1'008'050, 8, 1000) == 1'032'000);
    // Submitted a little after the stream's end (an answer went out late): still continues.
    CHECK(pacer.Schedule(1'040'000, 8, 1000) == 1'040'000);
    // After a pause the stream starts over from now, without catching up.
    CHECK(pacer.Schedule(2'000'000, 4, 1000) == 2'004'000);
    // A reset forgets the stream even if it was still running.
    pacer.Reset();
    CHECK(pacer.Schedule(2'001'000, 2, 125) == 2'001'250);
}

void FrameDelays()
{
    using Bridge::Iso::FrameDelayUs;
    // Bus time 5000.300 ms: frame 5000. One packet scheduled for frame 5007 ends at 5008.000.
    CHECK(FrameDelayUs(5007, 1, 5'000'300) == std::optional<int64_t>{7'700});
    // Scheduled for the current frame: ends at the next frame boundary.
    CHECK(FrameDelayUs(5000, 1, 5'000'300) == std::optional<int64_t>{700});
    // A little in the past: a negative delay, which means "answer now".
    CHECK(FrameDelayUs(4990, 1, 5'000'300) == std::optional<int64_t>{-9'300});
    // Too far either way is not this clock.
    CHECK(!FrameDelayUs(4800, 1, 5'000'300).has_value());
    CHECK(!FrameDelayUs(6000, 1, 5'000'300).has_value());
    CHECK(!FrameDelayUs(0, 1, 5'000'300).has_value());
    // Across the 32-bit wrap: bus time just below 2^32 ms, start frame just after it.
    const int64_t nearWrapUs = (int64_t{0xFFFFFFFF} - 2) * 1000; // frame 0xFFFFFFFD
    CHECK(FrameDelayUs(0x00000002, 1, nearWrapUs) == std::optional<int64_t>{6'000});
}

} // namespace

int main()
{
    Periods();
    Sizes();
    Pacing();
    FrameDelays();
    if (g_failures != 0) {
        std::fprintf(stderr, "%d check(s) failed\n", g_failures);
        return EXIT_FAILURE;
    }
    std::puts("All IsoPacing tests passed");
    return EXIT_SUCCESS;
}
