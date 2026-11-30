//
// Tests for the SCO OUT pacer (Source/ScoPacer.h).
//

#include "ScoPacer.h"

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

using Sco::OutPacer;

constexpr size_t kPacket = 63; // alternate setting 6, as measured on 2026-11-30

void UnpacedWithoutIn()
{
    OutPacer p;
    for (int i = 0; i < 20; ++i) {
        const auto d = p.Submit(kPacket, i * 6);
        CHECK(d.sendNow && d.releaseHeld == 0);
    }
    CHECK(p.HeldCount() == 0);
    CHECK(p.TakeStats().unpaced == 20);

    // Empty IN frames are no clock either.
    p.OnIn(0, 200);
    CHECK(p.Submit(kPacket, 201).sendNow);
}

void BurstThenHold()
{
    OutPacer p;
    CHECK(p.OnIn(kPacket, 0) == 0);
    // A full burst of credit: four packets go, the fifth waits.
    for (int i = 0; i < 4; ++i) {
        CHECK(p.Submit(kPacket, 1).sendNow);
    }
    const auto d = p.Submit(kPacket, 1);
    CHECK(!d.sendNow && d.releaseHeld == 0);
    CHECK(p.HeldCount() == 1);
    // Less than a packet of IN releases nothing; the rest of it does.
    CHECK(p.OnIn(40, 5) == 0);
    CHECK(p.OnIn(40, 9) == 1);
    CHECK(p.HeldCount() == 0);
    // Credit left over (17 bytes) is not enough for the next one, and order is kept: a new
    // transfer never overtakes a held one.
    CHECK(!p.Submit(kPacket, 10).sendNow);
    CHECK(!p.Submit(1, 10).sendNow);
    CHECK(p.OnIn(kPacket, 12) == 2);
    CHECK(p.TakeStats().held == 3);
}

// The 2026-11-30 HFP pattern: IN delivers one 63-byte packet per 7.5 ms (in transfers of
// about 13 ms), the host offers one 63-byte OUT every 6 ms. Paced OUT must follow IN.
void FollowsTheInRate()
{
    OutPacer p;
    size_t sent = 0;
    size_t dropped = 0;
    size_t offered = 0;
    size_t inBytes = 0;
    int64_t nextOut = 0;
    int64_t nextIn = 0;
    double inCarry = 0;
    for (int64_t t = 0; t < 5000; ++t) {
        if (t == nextIn) {
            inCarry += 13.0 / 7.5 * kPacket;
            const auto bytes = static_cast<size_t>(inCarry);
            inCarry -= static_cast<double>(bytes);
            inBytes += bytes;
            sent += p.OnIn(bytes, t) * kPacket;
            nextIn += 13;
        }
        if (t == nextOut) {
            const auto d = p.Submit(kPacket, t);
            offered += kPacket;
            sent += d.releaseHeld * kPacket + (d.sendNow ? kPacket : 0);
            dropped += d.dropHeld * kPacket;
            nextOut += 6;
        }
    }
    // Never more than IN plus one burst, the held queue does not grow without bound, and a host
    // that does not slow down loses only its surplus.
    CHECK(sent <= inBytes + OutPacer::kBurstBytes);
    CHECK(sent + kPacket >= inBytes);
    CHECK(p.HeldCount() <= OutPacer::kMaxHeld);
    CHECK(sent + dropped + p.HeldCount() * kPacket == offered);
    CHECK(p.TakeStats().dropped * kPacket == dropped);
}

void OverflowDropsTheOldest()
{
    OutPacer p;
    p.OnIn(kPacket, 0);
    for (int i = 0; i < 4; ++i) {
        p.Submit(kPacket, 1);
    }
    for (size_t i = 0; i < OutPacer::kMaxHeld; ++i) {
        const auto d = p.Submit(kPacket, 2);
        CHECK(!d.sendNow && d.releaseHeld == 0);
    }
    const auto d = p.Submit(kPacket, 3);
    CHECK(!d.sendNow && d.releaseHeld == 0 && d.dropHeld == 1);
    CHECK(p.HeldCount() == OutPacer::kMaxHeld);
    CHECK(p.TakeStats().dropped == 1);
}

void StaleInReleasesEverything()
{
    OutPacer p;
    p.OnIn(kPacket, 0);
    for (int i = 0; i < 4; ++i) {
        p.Submit(kPacket, 1);
    }
    p.Submit(kPacket, 2);
    p.Submit(kPacket, 3);
    CHECK(p.HeldCount() == 2);
    // IN stopped: the next OUT goes with everything that was held, in order.
    const auto d = p.Submit(kPacket, 3 + OutPacer::kStaleMs + 1);
    CHECK(d.sendNow && d.releaseHeld == 2);
    CHECK(p.HeldCount() == 0);

    // IN starts again with a full burst.
    p.OnIn(1, 500);
    for (int i = 0; i < 4; ++i) {
        CHECK(p.Submit(kPacket, 501).sendNow);
    }
    CHECK(!p.Submit(kPacket, 501).sendNow);
}

void RemoveAndReset()
{
    OutPacer p;
    p.OnIn(kPacket, 0);
    for (int i = 0; i < 4; ++i) {
        p.Submit(kPacket, 1);
    }
    p.Submit(10, 2);
    p.Submit(20, 2);
    p.Submit(30, 2);
    p.Remove(1); // the 20-byte one was unlinked
    p.Remove(7); // out of range: ignored
    CHECK(p.HeldCount() == 2);
    CHECK(p.OnIn(40, 3) == 2); // 10 + 30
    p.Submit(kPacket, 4);
    p.Reset();
    CHECK(p.HeldCount() == 0);
    CHECK(p.Submit(kPacket, 5).sendNow); // no IN since the reset: unpaced
}

} // namespace

int main()
{
    UnpacedWithoutIn();
    BurstThenHold();
    FollowsTheInRate();
    OverflowDropsTheOldest();
    StaleInReleasesEverything();
    RemoveAndReset();
    if (g_failures != 0) {
        std::fprintf(stderr, "%d check(s) failed\n", g_failures);
        return EXIT_FAILURE;
    }
    std::puts("All ScoPacer tests passed");
    return EXIT_SUCCESS;
}
