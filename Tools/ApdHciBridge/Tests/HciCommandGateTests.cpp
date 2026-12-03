// Tests for the HCI command gate (HciCommandGate.h). The first case replays the three failures
// of 2026-12-03 from the bridge log.

#include "HciCommandGate.h"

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
using Tokens = std::vector<uint32_t>;

Bytes Command(uint16_t opcode)
{
    return {static_cast<uint8_t>(opcode & 0xFF), static_cast<uint8_t>(opcode >> 8), 0x00};
}

Bytes Complete(uint16_t opcode, uint8_t credits = 1)
{
    return {
        0x0E, 0x04, credits, static_cast<uint8_t>(opcode & 0xFF), static_cast<uint8_t>(opcode >> 8),
        0x00};
}

Bytes Status(uint16_t opcode, uint8_t credits = 1)
{
    return {0x0F,
            0x04,
            0x00,
            credits,
            static_cast<uint8_t>(opcode & 0xFF),
            static_cast<uint8_t>(opcode >> 8)};
}

// 15:04:22: the answer to 0x2039 took 1252 ms; Windows sent 0x203C and 0x2036 together 1169 ms
// in, and the controller's control endpoint died. The gate keeps the two back until each one
// before it is answered.
void HoldsOverlappingCommandsUntilTheAnswer()
{
    Hci::CommandGate gate;
    CHECK(gate.Submit(1, Command(0x2039), 0));
    CHECK(!gate.Submit(2, Command(0x203C), 1169));
    CHECK(!gate.Submit(3, Command(0x2036), 1169));
    CHECK(gate.Held() == 2);
    CHECK(gate.NextDeadline().has_value());

    CHECK(gate.OnEvent(Complete(0x2039), 1252) == Tokens{2});
    CHECK(gate.Held() == 1);
    // An event that answers nothing releases nothing.
    CHECK(gate.OnEvent(Bytes{0x3E, 0x02, 0x0D, 0x00}, 1253).empty());
    CHECK(gate.OnEvent(Complete(0x203C), 1254) == Tokens{3});
    CHECK(gate.OnEvent(Complete(0x2036), 1256).empty());
    CHECK(!gate.Waiting());
    CHECK(!gate.TakeLog().empty());
}

void PassesAHostThatKeepsToTheRules()
{
    Hci::CommandGate gate;
    int64_t now = 0;
    for (const uint16_t opcode :
         std::initializer_list<uint16_t>{0x2039, 0x203C, 0x2036, 0x2037, 0x2035, 0x2039})
    {
        CHECK(gate.Submit(100 + static_cast<uint32_t>(now), Command(opcode), now));
        CHECK(gate.OnEvent(Complete(opcode), now + 2).empty());
        now += 3;
    }
    // Command_Status answers too (Create_Connection, Inquiry).
    CHECK(gate.Submit(200, Command(0x0405), now));
    CHECK(gate.OnEvent(Status(0x0405), now + 1).empty());
    CHECK(gate.Submit(201, Command(0x0401), now + 2));
    CHECK(gate.Held() == 0);
    CHECK(gate.TakeLog().empty());
}

void StopsWaitingAfterTheTimeout()
{
    Hci::CommandGate gate({.timeoutMs = 10'000, .vendorTimeoutMs = 250});
    CHECK(gate.Submit(1, Command(0x2039), 0));
    CHECK(!gate.Submit(2, Command(0x203C), 5000));
    CHECK(gate.Tick(9999).empty());
    CHECK(gate.NextDeadline() == 10'000);
    CHECK(gate.Tick(10'000) == Tokens{2});
    // The late answer to the first one does not release the command behind the second.
    CHECK(!gate.Submit(3, Command(0x2036), 10'001));
    CHECK(gate.OnEvent(Complete(0x2039), 10'002).empty());
    CHECK(gate.OnEvent(Complete(0x203C), 10'003) == Tokens{3});
}

// While nobody reads events the answer cannot arrive, so the wait starts over when reading
// resumes instead of running out.
void ExtendsTheWaitWhileNobodyReadsEvents()
{
    Hci::CommandGate gate({.timeoutMs = 10'000, .vendorTimeoutMs = 250});
    CHECK(gate.Submit(1, Command(0x2039), 0));
    CHECK(!gate.Submit(2, Command(0x203C), 5000));
    gate.Extend(9000);
    CHECK(gate.Tick(10'000).empty());
    CHECK(gate.NextDeadline() == 19'000);
    CHECK(gate.OnEvent(Complete(0x2039), 12'000) == Tokens{2});
}

void TreatsVendorCommandsAndCreditEvents()
{
    Hci::CommandGate gate({.timeoutMs = 10'000, .vendorTimeoutMs = 250});
    // Intel's reset (0xFC01) is answered by a vendor event, not Command_Complete.
    CHECK(gate.Submit(1, Command(0xFC01), 0));
    CHECK(!gate.Submit(2, Command(0xFC05), 10));
    CHECK(gate.OnEvent(Bytes{0xFF, 0x01, 0x02}, 20) == Tokens{2});
    // ...or by nothing: the next one goes out after the short vendor wait.
    CHECK(!gate.Submit(3, Command(0xFC09), 30));
    CHECK(gate.Tick(269).empty());
    CHECK(gate.Tick(270) == Tokens{3});
    CHECK(gate.OnEvent(Complete(0xFC09), 271).empty());

    // A vendor event is not an answer to a standard command.
    CHECK(gate.Submit(4, Command(0x2039), 300));
    CHECK(!gate.Submit(5, Command(0x203C), 301));
    CHECK(gate.OnEvent(Bytes{0xFF, 0x01, 0x02}, 302).empty());
    // Command_Complete for opcode 0 with credit: the controller can take a command.
    CHECK(gate.OnEvent(Complete(0x0000), 303) == Tokens{5});
    CHECK(gate.OnEvent(Complete(0x203C), 304).empty());

    // Host_Number_Of_Completed_Packets is never answered and never waits.
    CHECK(gate.Submit(6, Command(0x2039), 400));
    CHECK(gate.Submit(7, Command(0x0C35), 401));
    CHECK(gate.Held() == 0);
    CHECK(gate.Waiting());
}

void DropsACancelledCommandAndResets()
{
    Hci::CommandGate gate;
    CHECK(gate.Submit(1, Command(0x2039), 0));
    CHECK(!gate.Submit(2, Command(0x203C), 1));
    CHECK(!gate.Submit(3, Command(0x2036), 2));
    CHECK(gate.Remove(2));
    CHECK(!gate.Remove(2));
    CHECK(!gate.Remove(1)); // already sent: not the gate's to cancel
    CHECK(gate.OnEvent(Complete(0x2039), 3) == Tokens{3});

    gate.Reset();
    CHECK(!gate.Waiting() && gate.Held() == 0);
    CHECK(gate.Submit(4, Command(0x0C03), 10));
    // Truncated input is passed on, not parsed.
    CHECK(gate.Submit(5, Bytes{0x03}, 11));
    CHECK(gate.OnEvent(Bytes{0x0E}, 12).empty());
    CHECK(gate.OnEvent(Bytes{0x0E, 0x01, 0x01}, 13).empty());
}

} // namespace

int main()
{
    HoldsOverlappingCommandsUntilTheAnswer();
    PassesAHostThatKeepsToTheRules();
    StopsWaitingAfterTheTimeout();
    ExtendsTheWaitWhileNobodyReadsEvents();
    TreatsVendorCommandsAndCreditEvents();
    DropsACancelledCommandAndResets();

    if (g_failures != 0) {
        std::fprintf(stderr, "%d check(s) failed\n", g_failures);
        return EXIT_FAILURE;
    }
    std::puts("All HciCommandGate tests passed");
    return EXIT_SUCCESS;
}
