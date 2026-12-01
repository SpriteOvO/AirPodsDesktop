//
// Tests for the SCO frame counter (Source/ScoDiagnostics.h).
//

#include "ScoDiagnostics.h"

#include <cstdio>
#include <cstdlib>
#include <vector>

namespace {

int g_failures = 0;

#define CHECK(cond)                                                                                \
    do {                                                                                           \
        if (!(cond)) {                                                                             \
            std::fprintf(stderr, "%s:%d: CHECK failed: %s\n", __FILE__, __LINE__, #cond);          \
            ++g_failures;                                                                          \
        }                                                                                          \
    } while (false)

using Bytes = std::vector<uint8_t>;

// One HCI SCO packet on handle 0x0101 with a 60-byte mSBC frame: H2 header, then `fill`.
Bytes Msbc(uint8_t sequence, uint8_t fill)
{
    Bytes p{0x01, 0x01, 60, 0x01, sequence};
    p.resize(3 + 60, fill);
    return p;
}

Bytes Join(std::initializer_list<Bytes> parts)
{
    Bytes out;
    for (const auto &p : parts) {
        out.insert(out.end(), p.begin(), p.end());
    }
    return out;
}

void CountsSequences()
{
    Bridge::Sco::FrameCounter counter;
    // 08 38 C8 F8 08: four in order. Then 08 again (repeat), then C8 (38 skipped).
    for (const auto &p :
         {Msbc(0x08, 1), Msbc(0x38, 2), Msbc(0xC8, 3), Msbc(0xF8, 4), Msbc(0x08, 5), Msbc(0x08, 6),
          Msbc(0xC8, 7)})
    {
        counter.Feed(p);
    }
    const auto c = counter.Take();
    CHECK(c.packets == 7);
    CHECK(c.msbc == 7);
    CHECK(c.inOrder == 4);
    CHECK(c.repeated == 1);
    CHECK(c.skipped == 1);
    CHECK(c.sameAsPrevious == 0);
    CHECK(c.minLength == 60 && c.maxLength == 60);
    CHECK(c.badHeaders == 0);
    // Take() starts over, but the stream continues: F8 follows C8.
    counter.Feed(Msbc(0xF8, 8));
    const auto next = counter.Take();
    CHECK(next.packets == 1 && next.inOrder == 1);
}

void CountsDuplicates()
{
    Bridge::Sco::FrameCounter counter;
    counter.Feed(Msbc(0x08, 9));
    counter.Feed(Msbc(0x08, 9)); // the same packet again
    counter.Feed(Msbc(0x38, 9)); // the same audio under the next sequence number
    const auto c = counter.Take();
    CHECK(c.sameAsPrevious == 2); // compared without the H2 header
    CHECK(c.repeatsRecent == 2);
    CHECK(c.repeated == 1 && c.inOrder == 1);

    // One frame of silence every few frames: not consecutive, but a recent repeat.
    Bridge::Sco::FrameCounter padded;
    for (const auto &p : {Msbc(0x08, 0), Msbc(0x38, 1), Msbc(0xC8, 2), Msbc(0xF8, 0)}) {
        padded.Feed(p);
    }
    const auto d = padded.Take();
    CHECK(d.sameAsPrevious == 0 && d.repeatsRecent == 1);
}

void ReassemblesAcrossPackets()
{
    // Two packets split at odd places, as isochronous IN delivers them.
    const Bytes stream = Join({Msbc(0x08, 1), Msbc(0x38, 2)});
    Bridge::Sco::FrameCounter counter;
    counter.Feed(std::span<const uint8_t>(stream).first(2));
    counter.Feed(std::span<const uint8_t>(stream).subspan(2, 70));
    counter.Feed(std::span<const uint8_t>(stream).subspan(72));
    const auto c = counter.Take();
    CHECK(c.packets == 2 && c.inOrder == 1 && c.badHeaders == 0);
}

void CountsOtherData()
{
    Bridge::Sco::FrameCounter counter;
    // CVSD-like data without an H2 header, 48 bytes: counted, not mSBC.
    Bytes cvsd{0x01, 0x01, 48};
    cvsd.resize(3 + 48, 0x55);
    counter.Feed(cvsd);
    // A zero length is not a header: the rest of that isochronous packet is dropped, and the
    // next one starts clean.
    counter.Feed(Join({Bytes{0x00, 0x00, 0x00}, Msbc(0x38, 1)}));
    counter.Feed(Msbc(0x08, 1));
    const auto c = counter.Take();
    CHECK(c.packets == 2);
    CHECK(c.msbc == 1);
    CHECK(c.badHeaders == 1);
    CHECK(c.minLength == 48 && c.maxLength == 60);
    counter.Reset();
    CHECK((counter.Take() == Bridge::Sco::FrameCounter::Counts{}));
}

} // namespace

int main()
{
    CountsSequences();
    CountsDuplicates();
    ReassemblesAcrossPackets();
    CountsOtherData();
    if (g_failures != 0) {
        std::fprintf(stderr, "%d check(s) failed\n", g_failures);
        return EXIT_FAILURE;
    }
    std::puts("All ScoDiagnostics tests passed");
    return EXIT_SUCCESS;
}
