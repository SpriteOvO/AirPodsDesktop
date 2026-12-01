//
// Tests for the bridge-to-app pipe protocol (Source/AapPipeProtocol.h).
//

#include "AapPipeProtocol.h"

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

void Frames()
{
    const Bytes payload{0x04, 0x00, 0x04, 0x00, 0x06, 0x00, 0x00, 0x01};
    const auto msg = AapPipe::Encode(AapPipe::Type::AapPacket, payload);
    CHECK(msg.size() == 8 + payload.size());
    CHECK(
        (msg == Bytes{
                    0x01, 0x00, 0x02, 0x00, 0x08, 0x00, 0x00, 0x00, 0x04, 0x00, 0x04, 0x00, 0x06,
                    0x00, 0x00, 0x01}));
    const auto h = AapPipe::ParseHeader(msg);
    CHECK(h && h->type == AapPipe::Type::AapPacket && h->length == payload.size());

    const auto status = AapPipe::EncodeStatus(true, false);
    CHECK(status.size() == 11 && status[8] == 1 && status[9] == 0 && status[10] == 0);
    const auto taken = AapPipe::EncodeStatus(false, false, AapPipe::RadioState::OtherDriver);
    CHECK(taken.size() == 11 && taken[4] == 3 && taken[8] == 0 && taken[10] == 2);

    // Wrong version, unknown type, oversized, short.
    CHECK(!AapPipe::ParseHeader(Bytes{0x02, 0x00, 0x10, 0x00, 0, 0, 0, 0}));
    CHECK(!AapPipe::ParseHeader(Bytes{0x01, 0x00, 0x07, 0x00, 0, 0, 0, 0}));
    CHECK(!AapPipe::ParseHeader(Bytes{0x01, 0x00, 0x10, 0x00, 0x01, 0x04, 0, 0})); // 1025
    CHECK(!AapPipe::ParseHeader(Bytes{0x01, 0x00, 0x10}));
    CHECK(AapPipe::ParseHeader(Bytes{0x01, 0x00, 0x10, 0x00, 0x00, 0x04, 0, 0})); // 1024
}

void Replays()
{
    AapPipe::ReplayCache cache;
    cache.Put(Bytes{0x04, 0x00, 0x04, 0x00, 0x04, 0x00, 0x01, 0x02, 0x01, 0x50, 0x02, 0x01});
    cache.Put(Bytes{0x04, 0x00, 0x04, 0x00, 0x04, 0x00, 0x01, 0x02, 0x01, 0x4F, 0x02, 0x01});
    cache.Put(Bytes{0x04, 0x00, 0x04, 0x00, 0x09, 0x00, 0x0D, 0x02, 0x00, 0x00, 0x00});
    cache.Put(Bytes{0x04, 0x00, 0x04, 0x00, 0x09, 0x00, 0x0A, 0x01, 0x00, 0x00, 0x00});
    cache.Put(Bytes{0x04, 0x00, 0x04, 0x00, 0x31, 0x00, 0x02}); // keys: never kept
    cache.Put(Bytes{0x04, 0x00, 0x04, 0x00, 0x2B, 0x00, 0x01}); // known hosts: not for the app
    cache.Put(Bytes{0x04, 0x00, 0x04, 0x00, 0x06, 0x00, 0x01, 0x01}); // ear state
    cache.Put(Bytes{0x04, 0x00, 0x04, 0x00, 0x06, 0x00, 0x00, 0x00}); // replaces the one above
    CHECK(AapPipe::ForwardToApp(Bytes{0x04, 0x00, 0x04, 0x00, 0x04, 0x00}));
    CHECK(AapPipe::ForwardToApp(Bytes{0x04, 0x00, 0x04, 0x00, 0x09, 0x00}));
    CHECK(AapPipe::ForwardToApp(Bytes{0x04, 0x00, 0x04, 0x00, 0x06, 0x00, 0x00, 0x01}));
    CHECK(AapPipe::ForwardToApp(Bytes{0x04, 0x00, 0x04, 0x00, 0x08, 0x00, 0x01, 0x00}));
    CHECK(!AapPipe::ForwardToApp(Bytes{0x04, 0x00, 0x04, 0x00, 0x1D, 0x00}));
    CHECK(!AapPipe::ForwardToApp(Bytes{0x04, 0x00, 0x04, 0x00, 0x2B, 0x00}));
    CHECK(!AapPipe::ForwardToApp(Bytes{0x04, 0x00, 0x04, 0x00, 0x31, 0x00}));
    cache.Put(Bytes{0x01, 0x00, 0x04, 0x00}); // not an AAP data packet
    const auto all = cache.All();
    CHECK(all.size() == 4); // the latest battery and ear state, and one per control setting id
    bool sawLatestBattery = false;
    for (const auto &sdu : all) {
        CHECK(sdu[4] != 0x31);
        if (sdu[4] == 0x04) {
            sawLatestBattery = sdu[9] == 0x4F;
        }
    }
    CHECK(sawLatestBattery);
    cache.Clear();
    CHECK(cache.All().empty());
}

} // namespace

int main()
{
    Frames();
    Replays();
    if (g_failures != 0) {
        std::fprintf(stderr, "%d check(s) failed\n", g_failures);
        return EXIT_FAILURE;
    }
    std::puts("All AapPipe tests passed");
    return EXIT_SUCCESS;
}
