#pragma once

//
// HCI command flow control for the bridge (pure logic, no I/O).
//
// A controller answers every command with Command_Complete or Command_Status, and a host sends
// the next command only after that. Windows keeps to it as long as answers come within about a
// second; after a slow one it sends the next commands anyway. Through the bridge an answer is
// sometimes that slow (the first command after the virtual radio sat idle), and the Intel AX211
// does not survive a command that arrives while another is unanswered: its control endpoint
// stops responding, even to GET_DESCRIPTOR, until the device is re-enumerated (2026-12-03, three
// times, each one right after two overlapping commands; AapAccess.md 8.33).
//
// So the bridge holds a command back while an earlier one is unanswered and sends it when the
// answer arrives. Nothing is dropped or reordered, and a host that keeps to the rules never
// notices.
//

#include <cstdint>
#include <deque>
#include <optional>
#include <span>
#include <string>
#include <vector>

namespace Hci {

class CommandGate
{
public:
    struct Options {
        // How long an unanswered command blocks the next one. Twice Windows' own command
        // timeout: by then the host has given the command up.
        int64_t timeoutMs{10'000};
        // Vendor commands may be answered by a vendor event, or by nothing at all (Intel's
        // reset into the firmware just loaded), so they block only briefly.
        int64_t vendorTimeoutMs{250};
    };

    CommandGate() = default;
    explicit CommandGate(Options options) : _o{options} {}

    // A new USB/IP session: forget everything.
    void Reset();

    // A command from the host, with the caller's token for it. True: send it now. False: it is
    // held; the token comes back from OnEvent or Tick when it may be sent.
    bool Submit(uint32_t token, std::span<const uint8_t> command, int64_t nowMs);

    // An HCI event from the controller. Returns the tokens to send now, in order.
    std::vector<uint32_t> OnEvent(std::span<const uint8_t> event, int64_t nowMs);

    // Time passed. Returns the tokens to send now, in order.
    std::vector<uint32_t> Tick(int64_t nowMs);

    // When Tick has something to do, if a command is held.
    [[nodiscard]] std::optional<int64_t> NextDeadline() const;

    // The answer cannot have arrived until now (nobody was reading events): the unanswered
    // command gets its full time again.
    void Extend(int64_t nowMs);

    // The host cancelled a held command. True when it was held.
    bool Remove(uint32_t token);

    [[nodiscard]] size_t Held() const
    {
        return _held.size();
    }
    [[nodiscard]] bool Waiting() const
    {
        return _outstanding.has_value();
    }

    // Lines for the bridge's log (opcodes and times only).
    std::vector<std::string> TakeLog();

private:
    struct Outstanding {
        uint16_t opcode{};
        int64_t sentMs{};
        int64_t deadlineMs{};
    };
    struct HeldCommand {
        uint32_t token{};
        uint16_t opcode{};
        int64_t heldMs{};
    };

    static bool IsVendor(uint16_t opcode)
    {
        return (opcode >> 10) == 0x3F;
    }
    void Send(uint16_t opcode, int64_t nowMs);
    void Expire(int64_t nowMs);
    std::vector<uint32_t> Release(int64_t nowMs);

    Options _o;
    std::optional<Outstanding> _outstanding;
    std::deque<HeldCommand> _held;
    std::vector<std::string> _log;
};

} // namespace Hci
