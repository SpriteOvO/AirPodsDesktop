#include "AapInjector.h"

#include <algorithm>
#include <format>

namespace Hci {

namespace {

uint16_t U16(std::span<const uint8_t> b, size_t at)
{
    return static_cast<uint16_t>(b[at] | (b[at + 1] << 8));
}

void Put16(std::vector<uint8_t> &out, uint16_t v)
{
    out.push_back(static_cast<uint8_t>(v & 0xFF));
    out.push_back(static_cast<uint8_t>(v >> 8));
}

void Write16(std::span<uint8_t> b, size_t at, uint16_t v)
{
    b[at] = static_cast<uint8_t>(v & 0xFF);
    b[at + 1] = static_cast<uint8_t>(v >> 8);
}

// AAP bytes from section 3.1 ([P1] [P3]): the handshake, the notification subscription and the
// host capabilities.
constexpr uint8_t kHandshake[] = {0x00, 0x00, 0x04, 0x00, 0x01, 0x00, 0x02, 0x00,
                                  0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00};
constexpr uint8_t kSubscribeHeader[] = {0x04, 0x00, 0x04, 0x00, 0x0F, 0x00};
constexpr uint8_t kHostCapabilities[] = {0x04, 0x00, 0x04, 0x00, 0x4D, 0x00, 0xFF,
                                         0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00};

constexpr uint8_t kCmdReject = 0x01;
constexpr uint8_t kConnReq = 0x02;
constexpr uint8_t kConnRsp = 0x03;
constexpr uint8_t kConfReq = 0x04;
constexpr uint8_t kConfRsp = 0x05;
constexpr uint8_t kDiscReq = 0x06;
constexpr uint8_t kDiscRsp = 0x07;

} // namespace

const char *StateName(AapInjector::State s)
{
    switch (s) {
    case AapInjector::State::Idle:
        return "idle";
    case AapInjector::State::Settling:
        return "settling";
    case AapInjector::State::Connecting:
        return "connecting";
    case AapInjector::State::Configuring:
        return "configuring";
    case AapInjector::State::Handshaking:
        return "handshaking";
    case AapInjector::State::Subscribed:
        return "subscribed";
    case AapInjector::State::Closing:
        return "closing";
    case AapInjector::State::Done:
        return "done";
    }
    return "?";
}

std::optional<std::array<uint8_t, 6>> AapInjector::ParseAddress(const std::string &text)
{
    std::array<uint8_t, 6> msbFirst{};
    size_t at = 0;
    for (int i = 0; i < 6; ++i) {
        if (at + 2 > text.size()) {
            return std::nullopt;
        }
        unsigned v = 0;
        for (int k = 0; k < 2; ++k) {
            const char c = text[at + k];
            v <<= 4;
            if (c >= '0' && c <= '9') {
                v |= c - '0';
            }
            else if (c >= 'a' && c <= 'f') {
                v |= c - 'a' + 10;
            }
            else if (c >= 'A' && c <= 'F') {
                v |= c - 'A' + 10;
            }
            else {
                return std::nullopt;
            }
        }
        msbFirst[i] = static_cast<uint8_t>(v);
        at += 2;
        if (i < 5) {
            if (at >= text.size() || (text[at] != ':' && text[at] != '-')) {
                return std::nullopt;
            }
            ++at;
        }
    }
    if (at != text.size()) {
        return std::nullopt;
    }
    std::array<uint8_t, 6> hciOrder{};
    std::reverse_copy(msbFirst.begin(), msbFirst.end(), hciOrder.begin());
    return hciOrder;
}

AapInjector::AapInjector(Options options) : _o{options} {}

void AapInjector::Reset()
{
    const auto options = _o;
    auto log = std::move(_log);
    *this = AapInjector(options);
    _log = std::move(log);
}

void AapInjector::Log(std::string line)
{
    _log.push_back("AAP: " + std::move(line));
}

std::vector<std::string> AapInjector::TakeLog()
{
    return std::exchange(_log, {});
}

void AapInjector::Enter(State s, int64_t nowMs, int64_t timeoutMs)
{
    if (s != _state) {
        Log(std::format("{} -> {}", StateName(_state), StateName(s)));
    }
    _state = s;
    _deadline = timeoutMs > 0 ? nowMs + timeoutMs : -1;
}

uint8_t AapInjector::NextId()
{
    // Far from the host's counter (it is shared by all connections and counts up from 1).
    for (;;) {
        const auto id = static_cast<uint8_t>(_hostLastId + 128 + _nextId++);
        if (id != 0) {
            return id;
        }
    }
}

void AapInjector::QueueSignaling(uint8_t code, uint8_t id, std::span<const uint8_t> data)
{
    std::vector<uint8_t> frame;
    Put16(frame, static_cast<uint16_t>(4 + data.size()));
    Put16(frame, 0x0001);
    frame.push_back(code);
    frame.push_back(id);
    Put16(frame, static_cast<uint16_t>(data.size()));
    frame.insert(frame.end(), data.begin(), data.end());
    _queue.push_back(std::move(frame));
}

void AapInjector::QueueData(std::span<const uint8_t> sdu)
{
    std::vector<uint8_t> frame;
    Put16(frame, static_cast<uint16_t>(sdu.size()));
    Put16(frame, _remoteCid);
    frame.insert(frame.end(), sdu.begin(), sdu.end());
    _queue.push_back(std::move(frame));
}

void AapInjector::ForgetPeer()
{
    _peerHandle.reset();
    _rxOursContinuing = false;
    _rxRemaining = 0;
    _rxSdu.clear();
    _pendingId = 0;
    _remoteCid = 0;
    _ourConfigDone = _theirConfigDone = false;
    _sawBattery = false;
    _retries = 0;
    _plannedClose = false;
    _queue.clear();
    _rx.clear();
    _state = State::Idle;
    _deadline = -1;
}

void AapInjector::Fail(const std::string &why, int64_t nowMs)
{
    Log("failed: " + why);
    if (_remoteCid != 0 && _state != State::Closing && _state != State::Done) {
        const uint8_t id = NextId();
        std::vector<uint8_t> d;
        Put16(d, _remoteCid);
        Put16(d, kLocalCid);
        QueueSignaling(kDiscReq, id, d);
        _pendingId = id;
        Enter(State::Closing, nowMs, _o.stepTimeoutMs);
        return;
    }
    if (_state == State::Connecting) {
        // The connect may still complete: keep its identifier so a late success is closed
        // (3.1 [P10]), and do not open a second one on the same local CID meanwhile.
        Enter(State::Done, nowMs);
        return;
    }
    Finish(nowMs, !_plannedClose);
}

void AapInjector::Finish(int64_t nowMs, bool retry)
{
    _pendingId = 0;
    _remoteCid = 0;
    _ourConfigDone = _theirConfigDone = false;
    _sawBattery = false;
    _rxOursContinuing = false;
    _rxRemaining = 0;
    _rxSdu.clear();
    if (retry && _peerHandle && _retries < _o.maxRetries) {
        ++_retries;
        Log(std::format(
            "reopening in {} s (retry {} of {})", _o.retryMs / 1000, _retries, _o.maxRetries));
        Enter(State::Settling, nowMs, _o.retryMs);
        return;
    }
    Enter(State::Done, nowMs);
}

std::vector<std::vector<uint8_t>> AapInjector::TakeRxSdus()
{
    std::vector<std::vector<uint8_t>> out(
        std::make_move_iterator(_rx.begin()), std::make_move_iterator(_rx.end()));
    _rx.clear();
    return out;
}

bool AapInjector::AppRenameAllowed(std::span<const uint8_t> sdu)
{
    // 04 00 04 00 1A 00 01 [length] 00 [UTF-8 name] (LinuxPods aap/rename.md). The AirPods keep
    // up to 127 bytes and cut longer names mid-character, so nothing longer goes. The name must be
    // well-formed UTF-8 with no control characters.
    if (sdu.size() < 10 || sdu.size() > 9 + 127 || sdu[0] != 0x04 || sdu[1] != 0x00 ||
        sdu[2] != 0x04 || sdu[3] != 0x00 || sdu[4] != 0x1A || sdu[5] != 0x00 || sdu[6] != 0x01 ||
        sdu[7] != sdu.size() - 9 || sdu[8] != 0x00)
    {
        return false;
    }
    const auto name = sdu.subspan(9);
    for (size_t i = 0; i < name.size();) {
        const uint8_t c = name[i];
        size_t extra = 0;
        uint32_t cp = 0;
        if (c < 0x80) {
            if (c < 0x20 || c == 0x7F) {
                return false;
            }
            ++i;
            continue;
        }
        if ((c & 0xE0) == 0xC0) {
            extra = 1;
            cp = c & 0x1F;
        }
        else if ((c & 0xF0) == 0xE0) {
            extra = 2;
            cp = c & 0x0F;
        }
        else if ((c & 0xF8) == 0xF0) {
            extra = 3;
            cp = c & 0x07;
        }
        else {
            return false;
        }
        if (i + extra >= name.size()) { // the sequence runs past the end
            return false;
        }
        for (size_t k = 1; k <= extra; ++k) {
            if ((name[i + k] & 0xC0) != 0x80) {
                return false;
            }
            cp = (cp << 6) | (name[i + k] & 0x3F);
        }
        // Overlong forms, surrogates, beyond U+10FFFF and the C1 controls are not names.
        const uint32_t least = extra == 1 ? 0x80 : (extra == 2 ? 0x800 : 0x10000);
        if (cp < least || (cp >= 0xD800 && cp <= 0xDFFF) || cp > 0x10FFFF ||
            (cp >= 0x80 && cp <= 0x9F))
        {
            return false;
        }
        i += extra + 1;
    }
    return true;
}

bool AapInjector::AppSduAllowed(std::span<const uint8_t> sdu)
{
    if (AppRenameAllowed(sdu)) {
        return true;
    }
    // 04 00 04 00 09 00 [id] [d1] [d2] 00 00 (3.1, control command 0x09). Only what the app uses,
    // with the values 3.1 and 8.30 document for it. d2 is 0, except for the tone volume.
    if (sdu.size() != 11 || sdu[0] != 0x04 || sdu[1] != 0x00 || sdu[2] != 0x04 || sdu[3] != 0x00 ||
        sdu[4] != 0x09 || sdu[5] != 0x00 || sdu[9] != 0 || sdu[10] != 0)
    {
        return false;
    }
    const uint8_t id = sdu[6];
    const uint8_t value = sdu[7];
    const uint8_t second = sdu[8];
    if (id == 0x1F) {
        // Tone volume: the level, then 0x50, as LibrePods sends it and AirPods 5 reports it (8.30).
        return value <= 100 && second == 0x50;
    }
    if (second != 0) {
        return false;
    }
    const bool boolean = value == 0x01 || value == 0x02; // 01 on, 02 off
    switch (id) {
    case 0x0D: // listening mode: 1 off, 2 noise cancellation, 3 transparency, 4 adaptive
        return value >= 1 && value <= 4;
    case 0x34: // allow the Off mode; sent before Off
        return value == 0x01;
    case 0x28: // Conversation Awareness (booleans: 01 on, 02 off)
    case 0x26: // Personalized Volume
    case 0x1B: // noise cancellation with one AirPod
    case 0x35: // sleep detection: pause media when falling asleep (8.30)
        return boolean;
    case 0x2E: // Adaptive strength, 0-100
        return value <= 100;
    case 0x18: // press-and-hold duration: 00 default, 01 and 02 the other two choices (8.30)
        return value <= 2;
    case 0x1A: { // the modes press-and-hold cycles through: Off 01, ANC 02, Transp. 04, Adapt. 08
        const unsigned bits = value & 0x0F;
        return value == bits && (bits & (bits - 1)) != 0; // only those bits, at least two
    }
    default:
        return false;
    }
}

bool AapInjector::SendAppSdu(std::span<const uint8_t> sdu)
{
    if (!ChannelUp() || !AppSduAllowed(sdu)) {
        return false;
    }
    QueueData(sdu);
    if (sdu[4] == 0x1A) {
        Log(std::format("app renamed the AirPods ({} bytes)", sdu.size() - 9));
    }
    else {
        Log(std::format("app sent setting 0x{:02X} = {:02X} {:02X}", sdu[6], sdu[7], sdu[8]));
    }
    return true;
}

void AapInjector::OnHostCommand(std::span<const uint8_t> command)
{
    if (command.size() >= 2 && U16(command, 0) == 0x0C03) { // HCI_Reset
        if (_peerHandle || _controllerUp) {
            Log("host sent HCI_Reset; dropping all proxy state");
        }
        Reset();
    }
}

void AapInjector::OnEvent(std::span<uint8_t> event, int64_t nowMs)
{
    if (event.size() < 2 || static_cast<size_t>(event[1]) != event.size() - 2) {
        return;
    }
    const auto p = event.subspan(2);
    switch (event[0]) {
    case 0x0E: // Command_Complete: ncmd, opcode, status, ...
        // Read_Buffer_Size: status, ACL length (2), SCO length (1), ACL count (2), SCO count (2).
        if (p.size() >= 11 && U16(p, 1) == 0x1005 && p[3] == 0) {
            const uint16_t total = U16(p, 7);
            if (total > _o.reserve) {
                Write16(p, 7, static_cast<uint16_t>(total - _o.reserve));
                _proxyCredits = _o.reserve;
                _controllerUp = true;
                Log(std::format(
                    "controller has {} ACL buffers; host told {}, proxy keeps {}", total,
                    total - _o.reserve, _o.reserve));
            }
            else {
                Log(std::format("controller has only {} ACL buffers; not reserving", total));
            }
        }
        break;
    case 0x13: { // Number_Of_Completed_Packets: count, then (handle, completed) pairs
        if (p.empty()) {
            break;
        }
        const size_t n = p[0];
        for (size_t i = 0; i < n && 1 + 4 * i + 4 <= p.size(); ++i) {
            const size_t at = 1 + 4 * i;
            const uint16_t handle = U16(p, at) & 0x0FFF;
            const uint16_t completed = U16(p, at + 2);
            auto &owners = _owners[handle];
            uint16_t proxy = 0;
            for (uint16_t k = 0; k < completed && !owners.empty(); ++k) {
                proxy += owners.front() ? 1 : 0;
                owners.pop_front();
            }
            if (proxy > 0) {
                _proxyCredits += proxy;
                // A count of 0 for a handle is left in place rather than removing the entry.
                Write16(p, at + 2, static_cast<uint16_t>(completed - proxy));
            }
        }
        break;
    }
    case 0x03: // Connection_Complete: status, handle, BD_ADDR (6), link type, encryption
        if (p.size() >= 11 && p[0] == 0 && p[9] == 0x01) {
            const uint16_t handle = U16(p, 1) & 0x0FFF;
            _owners[handle].clear();
            _hostRemaining[handle] = 0;
            if (std::equal(_o.peer.begin(), _o.peer.end(), p.begin() + 3)) {
                ForgetPeer();
                _peerHandle = handle;
                Log(std::format("peer ACL is handle {}", handle));
            }
        }
        break;
    case 0x08: // Encryption_Change: status, handle, enabled
    case 0x59: // Encryption_Change v2: status, handle, enabled, key size
        if (p.size() >= 4 && p[0] == 0 && _peerHandle && (U16(p, 1) & 0x0FFF) == *_peerHandle &&
            p[3] != 0 && _state == State::Idle)
        {
            if (!_controllerUp) {
                Log("peer link encrypted, but no credits were reserved in this session; "
                    "not injecting");
                Enter(State::Done, nowMs);
            }
            else {
                Log("peer link encrypted");
                Enter(State::Settling, nowMs, _o.settleMs);
            }
        }
        break;
    case 0x05: // Disconnection_Complete: status, handle, reason
        if (p.size() >= 4 && p[0] == 0) {
            const uint16_t handle = U16(p, 1) & 0x0FFF;
            // The controller frees every buffer of the handle; the host assumes so too.
            const auto &owners = _owners[handle];
            _proxyCredits += static_cast<uint16_t>(std::count(owners.begin(), owners.end(), true));
            _owners.erase(handle);
            _hostRemaining.erase(handle);
            if (_peerHandle && handle == *_peerHandle) {
                Log(std::format(
                    "peer ACL closed (reason 0x{:02X}) while {}", p[3], StateName(_state)));
                ForgetPeer();
            }
        }
        break;
    default:
        break;
    }
}

void AapInjector::OnHostAcl(std::span<const uint8_t> transfer)
{
    size_t at = 0;
    while (at + 4 <= transfer.size()) {
        const uint16_t head = U16(transfer, at);
        const uint16_t handle = head & 0x0FFF;
        const uint8_t pb = (head >> 12) & 0x03;
        const size_t length = U16(transfer, at + 2);
        if (at + 4 + length > transfer.size()) {
            break;
        }
        const auto data = transfer.subspan(at + 4, length);
        at += 4 + length;

        _owners[handle].push_back(false);
        auto &remaining = _hostRemaining[handle];
        if (pb == 0x01) {
            remaining = remaining > length ? remaining - length : 0;
            continue;
        }
        if (data.size() < 4) {
            remaining = 0;
            continue;
        }
        const size_t total = static_cast<size_t>(U16(data, 0)) + 4;
        remaining = total > length ? total - length : 0;
        // The host's signaling identifier counter (one for all connections, I7).
        if (U16(data, 2) == 0x0001 && data.size() >= 6) {
            _hostLastId = data[5];
        }
    }
}

bool AapInjector::HandleSignaling(
    uint8_t code, uint8_t id, std::span<const uint8_t> data, int64_t nowMs)
{
    // Responses to the proxy's own requests.
    if (_pendingId != 0 && id == _pendingId &&
        (code == kCmdReject || code == kConnRsp || code == kConfRsp || code == kDiscRsp))
    {
        if (code == kCmdReject) {
            _pendingId = 0;
            Fail(
                std::format("Command_Reject reason={}", data.size() >= 2 ? U16(data, 0) : 0),
                nowMs);
        }
        else if (code == kConnRsp && data.size() >= 8) {
            const uint16_t dcid = U16(data, 0);
            const uint16_t result = U16(data, 4);
            if (result == 1) {
                Log(std::format("Connection_Response pending (status {})", U16(data, 6)));
            }
            else if (result == 0) {
                _pendingId = 0;
                _remoteCid = dcid;
                if (_state != State::Connecting) {
                    // A connect given up on still completed: close it rather than leave it
                    // open (an abandoned connect becomes an orphan channel, 3.1 [P10]).
                    Log(std::format("late Connection_Response; closing remote CID 0x{:04X}", dcid));
                    _state = State::Configuring;
                    Fail("late connect", nowMs);
                    return true;
                }
                Log(std::format("connected; remote CID 0x{:04X}", dcid));
                Enter(State::Configuring, nowMs, _o.stepTimeoutMs);
                const uint8_t confId = NextId();
                std::vector<uint8_t> d;
                Put16(d, _remoteCid);
                Put16(d, 0); // flags; no options: MTU 672, basic mode
                QueueSignaling(kConfReq, confId, d);
                _pendingId = confId;
            }
            else {
                _pendingId = 0;
                Fail(
                    std::format("Connection_Response result={} status={}", result, U16(data, 6)),
                    nowMs);
            }
        }
        else if (code == kConfRsp && data.size() >= 6) {
            _pendingId = 0;
            const uint16_t result = U16(data, 4);
            if (result != 0) {
                Fail(std::format("Configuration_Response result={}", result), nowMs);
            }
            else {
                _ourConfigDone = true;
                MaybeStartHandshake(nowMs);
            }
        }
        else if (code == kDiscRsp) {
            _pendingId = 0;
            Log("channel closed");
            _remoteCid = 0;
            Finish(nowMs, !_plannedClose);
        }
        return true;
    }

    // Requests from the peer aimed at the proxy's CID: Windows would answer them with a
    // Command_Reject (Invalid CID) and the peer would drop the channel (3.4).
    if (code == kConfReq && data.size() >= 4 && U16(data, 0) == kLocalCid) {
        const uint16_t flags = U16(data, 2);
        std::string options;
        for (size_t at = 4; at + 2 <= data.size();) {
            const uint8_t type = data[at] & 0x7F;
            const size_t len = data[at + 1];
            if (at + 2 + len > data.size()) {
                break;
            }
            if (type == 0x01 && len == 2) {
                options += std::format(" mtu={}", U16(data, at + 2));
            }
            else {
                options += std::format(" option=0x{:02X}", type);
            }
            at += 2 + len;
        }
        Log("peer configuration:" + (options.empty() ? std::string(" (no options)") : options));
        std::vector<uint8_t> d;
        Put16(d, _remoteCid);
        Put16(d, 0); // flags
        Put16(d, 0); // result: success
        QueueSignaling(kConfRsp, id, d);
        if ((flags & 0x0001) == 0) {
            _theirConfigDone = true;
            MaybeStartHandshake(nowMs);
        }
        return true;
    }
    if (code == kDiscReq && data.size() >= 4 && U16(data, 0) == kLocalCid) {
        std::vector<uint8_t> d;
        Put16(d, kLocalCid);
        Put16(d, U16(data, 2));
        QueueSignaling(kDiscRsp, id, d);
        Log(std::format("peer closed the channel while {}", StateName(_state)));
        _remoteCid = 0;
        Finish(nowMs, true);
        return true;
    }
    return false;
}

void AapInjector::MaybeStartHandshake(int64_t nowMs)
{
    if (_state == State::Configuring && _ourConfigDone && _theirConfigDone) {
        QueueData(kHandshake);
        _handshakeSentMs = nowMs;
        Enter(State::Handshaking, nowMs, _o.stepTimeoutMs);
    }
}

void AapInjector::HandleData(std::span<const uint8_t> sdu, int64_t nowMs)
{
    if (_state == State::Handshaking && sdu.size() >= 4 && sdu[0] == 0x01 && sdu[1] == 0x00 &&
        sdu[2] == 0x04 && sdu[3] == 0x00)
    {
        Log(std::format(
            "handshake response after {} ms ({} bytes)", nowMs - _handshakeSentMs, sdu.size()));
        std::vector<uint8_t> subscribe(std::begin(kSubscribeHeader), std::end(kSubscribeHeader));
        subscribe.insert(subscribe.end(), _o.subscribeMask.begin(), _o.subscribeMask.end());
        QueueData(subscribe);
        Log(std::format(
            "subscribing with mask {:02X} {:02X} {:02X} {:02X}", _o.subscribeMask[0],
            _o.subscribeMask[1], _o.subscribeMask[2], _o.subscribeMask[3]));
        if (_o.hostCapabilities) {
            QueueData(kHostCapabilities);
            Log("sending host capabilities (0x4D)");
        }
        _subscribedMs = nowMs;
        Enter(State::Subscribed, nowMs, _o.holdMs);
        return;
    }
    // Opcode and length only: payloads include keys (0x31) and personal settings.
    if (sdu.size() >= 6 && sdu[0] == 0x04 && sdu[1] == 0x00 && sdu[2] == 0x04 && sdu[3] == 0x00) {
        const uint16_t opcode = U16(sdu, 4);
        std::string note;
        if (opcode == 0x0004 && !_sawBattery && _state == State::Subscribed) {
            _sawBattery = true;
            note = std::format(" (first battery, {} ms after 0x0F)", nowMs - _subscribedMs);
        }
        if (opcode == 0x0004) {
            // Battery levels are not sensitive: count, then (component, 01, level, status, 01)
            // per component (3.1: component 02 right, 04 left, 08 case; status 01 charging,
            // 02 discharging, 04 not connected).
            const size_t count = sdu.size() > 6 ? sdu[6] : 0;
            for (size_t i = 0; i < count && 7 + 5 * i + 5 <= sdu.size(); ++i) {
                const auto *c = &sdu[7 + 5 * i];
                note += std::format(" [{:02X}:{}%/{:02X}]", c[0], c[2], c[3]);
            }
        }
        else if (opcode == 0x0009 && sdu.size() == 11) {
            // A setting id and its value (3.1): listening mode, toggles, levels. Which ids a
            // model reports is what the app can offer, so it is worth seeing.
            note = std::format(
                " [setting 0x{:02X} = {:02X} {:02X} {:02X} {:02X}]", sdu[6], sdu[7], sdu[8], sdu[9],
                sdu[10]);
        }
        else if (opcode == 0x0006 && sdu.size() >= 8) {
            note = std::format(" [ear primary {:02X} secondary {:02X}]", sdu[6], sdu[7]);
        }
        else if (opcode == 0x0008 && sdu.size() >= 10) {
            note = std::format(" [primary pod {:02X}, secondary {:02X}]", sdu[6], sdu[8]);
        }
        Log(std::format("rx opcode 0x{:04X}, {} bytes{}", opcode, sdu.size(), note));
        if (opcode == 0x0031) {
            return; // proximity keys: never kept, never forwarded
        }
        if (_state == State::Subscribed) {
            if (_rx.size() >= kMaxRxQueue) {
                _rx.pop_front();
            }
            _rx.emplace_back(sdu.begin(), sdu.end());
        }
        return;
    }
    Log(std::format("rx {} bytes in state {}", sdu.size(), StateName(_state)));
}

size_t AapInjector::OnControllerAcl(std::span<uint8_t> transfer, int64_t nowMs)
{
    if (!_peerHandle) {
        return transfer.size();
    }
    std::vector<uint8_t> out;
    out.reserve(transfer.size());
    bool changed = false;
    size_t at = 0;
    while (at + 4 <= transfer.size()) {
        const uint16_t head = U16(transfer, at);
        const uint16_t handle = head & 0x0FFF;
        const uint8_t pb = (head >> 12) & 0x03;
        const size_t length = U16(transfer, at + 2);
        if (at + 4 + length > transfer.size()) {
            break; // not ACL as we know it; leave the rest untouched below
        }
        const auto packet = transfer.subspan(at, 4 + length);
        const auto data = packet.subspan(4);
        at += 4 + length;

        if (handle != *_peerHandle) {
            out.insert(out.end(), packet.begin(), packet.end());
            continue;
        }
        if (pb == 0x01) { // continuation
            if (_rxOursContinuing) {
                const size_t take = std::min(length, _rxRemaining);
                _rxSdu.insert(_rxSdu.end(), data.begin(), data.begin() + take);
                _rxRemaining -= take;
                if (_rxRemaining == 0) {
                    _rxOursContinuing = false;
                    HandleData(std::exchange(_rxSdu, {}), nowMs);
                }
                changed = true;
                continue;
            }
            out.insert(out.end(), packet.begin(), packet.end());
            continue;
        }
        _rxOursContinuing = false;
        if (data.size() < 4) {
            out.insert(out.end(), packet.begin(), packet.end());
            continue;
        }
        const size_t l2len = U16(data, 0);
        const uint16_t cid = U16(data, 2);
        if (cid == kLocalCid) {
            const auto payload = data.subspan(4);
            if (l2len > payload.size()) {
                _rxSdu.assign(payload.begin(), payload.end());
                _rxRemaining = l2len - payload.size();
                _rxOursContinuing = true;
            }
            else {
                HandleData(payload.first(l2len), nowMs);
            }
            changed = true;
            continue;
        }
        if (cid != 0x0001 || l2len > data.size() - 4) {
            out.insert(out.end(), packet.begin(), packet.end());
            continue;
        }

        // BR/EDR signaling: keep the host's commands, take the proxy's out.
        std::vector<uint8_t> kept;
        auto cmds = data.subspan(4, l2len);
        bool consumed = false;
        while (cmds.size() >= 4) {
            const size_t clen = U16(cmds, 2);
            if (clen > cmds.size() - 4) {
                kept.insert(kept.end(), cmds.begin(), cmds.end());
                break;
            }
            const auto cmd = cmds.first(4 + clen);
            if (HandleSignaling(cmd[0], cmd[1], cmd.subspan(4), nowMs)) {
                consumed = true;
            }
            else {
                kept.insert(kept.end(), cmd.begin(), cmd.end());
            }
            cmds = cmds.subspan(4 + clen);
        }
        if (!consumed) {
            out.insert(out.end(), packet.begin(), packet.end());
            continue;
        }
        changed = true;
        if (kept.empty()) {
            continue;
        }
        Put16(out, head);
        Put16(out, static_cast<uint16_t>(4 + kept.size()));
        Put16(out, static_cast<uint16_t>(kept.size()));
        Put16(out, 0x0001);
        out.insert(out.end(), kept.begin(), kept.end());
    }
    if (!changed) {
        return transfer.size();
    }
    // Anything after an unparseable packet stays as it was.
    out.insert(out.end(), transfer.begin() + at, transfer.end());
    std::copy(out.begin(), out.end(), transfer.begin());
    return out.size();
}

void AapInjector::Tick(int64_t nowMs)
{
    if (_deadline < 0 || nowMs < _deadline) {
        return;
    }
    switch (_state) {
    case State::Settling: {
        const uint8_t id = NextId();
        std::vector<uint8_t> d;
        Put16(d, kPsm);
        Put16(d, kLocalCid);
        QueueSignaling(kConnReq, id, d);
        _pendingId = id;
        Log("opening PSM 0x1001");
        Enter(State::Connecting, nowMs, _o.stepTimeoutMs);
        break;
    }
    case State::Connecting:
    case State::Configuring:
    case State::Handshaking:
        Fail(std::format("timed out while {}", StateName(_state)), nowMs);
        break;
    case State::Subscribed:
        Log("hold time over; closing");
        _plannedClose = true;
        Fail("closing as planned", nowMs);
        break;
    case State::Closing:
        Log("no Disconnection_Response; giving up");
        _remoteCid = 0;
        Finish(nowMs, !_plannedClose);
        break;
    default:
        _deadline = -1;
        break;
    }
}

std::optional<int64_t> AapInjector::NextDeadline() const
{
    if (_deadline < 0) {
        return std::nullopt;
    }
    return _deadline;
}

void AapInjector::OnProxySendFailed()
{
    if (!_peerHandle) {
        return;
    }
    auto &owners = _owners[*_peerHandle];
    // Proxy packets complete in order, so the failed one is the oldest proxy entry left.
    const auto it = std::find(owners.begin(), owners.end(), true);
    if (it != owners.end()) {
        owners.erase(it);
        ++_proxyCredits;
    }
    Log("a proxy packet did not reach the controller");
}

std::vector<std::vector<uint8_t>> AapInjector::TakeReady()
{
    std::vector<std::vector<uint8_t>> ready;
    if (!_peerHandle) {
        return ready;
    }
    const uint16_t handle = *_peerHandle;
    while (!_queue.empty() && _proxyCredits > 0 && _hostRemaining[handle] == 0) {
        auto frame = std::move(_queue.front());
        _queue.pop_front();
        std::vector<uint8_t> packet;
        Put16(packet, handle); // PB 0b00: start of a non-automatically-flushable PDU
        Put16(packet, static_cast<uint16_t>(frame.size()));
        packet.insert(packet.end(), frame.begin(), frame.end());
        --_proxyCredits;
        _owners[handle].push_back(true);
        ready.push_back(std::move(packet));
    }
    return ready;
}

} // namespace Hci
