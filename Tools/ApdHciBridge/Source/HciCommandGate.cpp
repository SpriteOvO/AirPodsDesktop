#include "HciCommandGate.h"

#include <algorithm>
#include <format>

namespace Hci {

namespace {

// Host_Number_Of_Completed_Packets: the one command a controller never answers and never counts
// against the host's command credit (Bluetooth Core, Vol 4, Part E, 7.3.40).
constexpr uint16_t kHostNumberOfCompletedPackets = 0x0C35;

constexpr uint8_t kEvtCommandComplete = 0x0E;
constexpr uint8_t kEvtCommandStatus = 0x0F;
constexpr uint8_t kEvtVendor = 0xFF;

uint16_t U16(std::span<const uint8_t> b, size_t at)
{
    return static_cast<uint16_t>(b[at] | (b[at + 1] << 8));
}

} // namespace

void CommandGate::Reset()
{
    _outstanding.reset();
    _held.clear();
}

void CommandGate::Send(uint16_t opcode, int64_t nowMs)
{
    _outstanding =
        Outstanding{opcode, nowMs, nowMs + (IsVendor(opcode) ? _o.vendorTimeoutMs : _o.timeoutMs)};
}

void CommandGate::Expire(int64_t nowMs)
{
    if (_outstanding && nowMs >= _outstanding->deadlineMs) {
        // Only worth a line when it made another command wait.
        if (!_held.empty() && !IsVendor(_outstanding->opcode)) {
            _log.push_back(std::format(
                "HCI gate: 0x{:04X} is unanswered after {} ms; no longer waiting for it",
                _outstanding->opcode, nowMs - _outstanding->sentMs));
        }
        _outstanding.reset();
    }
}

std::vector<uint32_t> CommandGate::Release(int64_t nowMs)
{
    std::vector<uint32_t> out;
    if (!_outstanding && !_held.empty()) {
        const auto next = _held.front();
        _held.pop_front();
        _log.push_back(std::format(
            "HCI gate: sending 0x{:04X} after holding it {} ms ({} more held)", next.opcode,
            nowMs - next.heldMs, _held.size()));
        Send(next.opcode, nowMs);
        out.push_back(next.token);
    }
    return out;
}

bool CommandGate::Submit(uint32_t token, std::span<const uint8_t> command, int64_t nowMs)
{
    if (command.size() < 2) {
        return true; // not a command the gate can read; the controller will reject it
    }
    const uint16_t opcode = U16(command, 0);
    if (opcode == kHostNumberOfCompletedPackets) {
        return true;
    }
    Expire(nowMs);
    if (!_outstanding && _held.empty()) {
        Send(opcode, nowMs);
        return true;
    }
    _held.push_back({token, opcode, nowMs});
    if (_outstanding) {
        _log.push_back(std::format(
            "HCI gate: holding 0x{:04X}: 0x{:04X} is unanswered for {} ms ({} held)", opcode,
            _outstanding->opcode, nowMs - _outstanding->sentMs, _held.size()));
    }
    return false;
}

std::vector<uint32_t> CommandGate::OnEvent(std::span<const uint8_t> event, int64_t nowMs)
{
    if (event.size() < 2 || !_outstanding) {
        return {};
    }
    const auto p = event.subspan(2);
    std::optional<uint16_t> answered;
    uint8_t credits = 0;
    if (event[0] == kEvtCommandComplete && p.size() >= 3) { // ncmd, opcode
        credits = p[0];
        answered = U16(p, 1);
    }
    else if (event[0] == kEvtCommandStatus && p.size() >= 4) { // status, ncmd, opcode
        credits = p[1];
        answered = U16(p, 2);
    }
    else if (event[0] == kEvtVendor && IsVendor(_outstanding->opcode)) {
        _outstanding.reset(); // a vendor command answered in the vendor's own way
        return Release(nowMs);
    }
    if (!answered) {
        return {};
    }
    // The answer to the command that is out, or the controller saying it can take one (opcode
    // 0 with credit). An answer to anything else is one the gate stopped waiting for.
    if (*answered == _outstanding->opcode || (*answered == 0 && credits > 0)) {
        _outstanding.reset();
        return Release(nowMs);
    }
    return {};
}

std::vector<uint32_t> CommandGate::Tick(int64_t nowMs)
{
    Expire(nowMs);
    return Release(nowMs);
}

std::optional<int64_t> CommandGate::NextDeadline() const
{
    if (_outstanding && !_held.empty()) {
        return _outstanding->deadlineMs;
    }
    return std::nullopt;
}

void CommandGate::Extend(int64_t nowMs)
{
    if (_outstanding) {
        _outstanding->deadlineMs = std::max(
            _outstanding->deadlineMs,
            nowMs + (IsVendor(_outstanding->opcode) ? _o.vendorTimeoutMs : _o.timeoutMs));
    }
}

bool CommandGate::Remove(uint32_t token)
{
    const auto it = std::find_if(
        _held.begin(), _held.end(), [token](const HeldCommand &h) { return h.token == token; });
    if (it == _held.end()) {
        return false;
    }
    _held.erase(it);
    return true;
}

std::vector<std::string> CommandGate::TakeLog()
{
    return std::exchange(_log, {});
}

} // namespace Hci
