//
// Tests for the bridge-to-app pipe protocol (Source/AapPipeProtocol.h).
//

#include "AapPipeProtocol.h"

#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <string>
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

Bytes DeviceInfoFromAirPods()
{
    // As LibrePods' example lays it out: undocumented header bytes, then the strings, then more
    // serials and encrypted data the app never gets.
    Bytes sdu{0x04, 0x00, 0x04, 0x00, 0x1D, 0x00, 0x00, 0x02, 0xD5, 0x00, 0x04, 0x00};
    for (const char *s :
         {"AirPods", "A3053", "Apple Inc.", "SERIAL123", "8A356", "8A356", "1.0.0",
          "com.apple.accessoryupdater.app.71", "LEFTSERIAL", "RIGHTSERIAL"})
    {
        sdu.insert(sdu.end(), s, s + std::strlen(s));
        sdu.push_back(0x00);
    }
    sdu.insert(sdu.end(), {0x9A, 0x00, 0x11, 0x22});
    return sdu;
}

bool Contains(const Bytes &haystack, const char *needle)
{
    const std::string h(haystack.begin(), haystack.end());
    return h.find(needle) != std::string::npos;
}

void FiltersDeviceInfo()
{
    const auto info = AapPipe::ParseDeviceInfo(DeviceInfoFromAirPods());
    CHECK(
        info && info->name == "AirPods" && info->modelNumber == "A3053" &&
        info->version1 == "8A356" && info->version2 == "8A356");
    const auto forApp = AapPipe::ForApp(DeviceInfoFromAirPods());
    CHECK(forApp.has_value());
    CHECK(forApp && Contains(*forApp, "AirPods") && Contains(*forApp, "A3053"));
    CHECK(forApp && !Contains(*forApp, "SERIAL") && !Contains(*forApp, "updater"));
    // What the app gets parses the same way.
    const auto again = forApp ? AapPipe::ParseDeviceInfo(*forApp) : std::nullopt;
    CHECK(again && again->name == "AirPods" && again->version1 == "8A356");
    // Without the manufacturer the strings cannot be placed: nothing goes.
    Bytes noMaker{0x04, 0x00, 0x04, 0x00, 0x1D, 0x00, 'A', 0x00, 'B', 0x00};
    CHECK(!AapPipe::ForApp(noMaker));

    // A rename the app sent replaces the kept name; the AirPods do not answer one.
    AapPipe::ReplayCache cache;
    cache.Put(DeviceInfoFromAirPods());
    Bytes rename{0x04, 0x00, 0x04, 0x00, 0x1A, 0x00, 0x01, 0x04, 0x00, 'N', 'e', 'w', '!'};
    cache.Put(rename);
    const auto all = cache.All();
    CHECK(all.size() == 1);
    const auto renamed = all.empty() ? std::nullopt : AapPipe::ParseDeviceInfo(all[0]);
    CHECK(renamed && renamed->name == "New!" && renamed->modelNumber == "A3053");
    CHECK(!all.empty() && !Contains(all[0], "SERIAL"));
}

int main()
{
    FiltersDeviceInfo();
    Frames();
    Replays();
    if (g_failures != 0) {
        std::fprintf(stderr, "%d check(s) failed\n", g_failures);
        return EXIT_FAILURE;
    }
    std::puts("All AapPipe tests passed");
    return EXIT_SUCCESS;
}
