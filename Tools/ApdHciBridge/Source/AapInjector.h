//
// Step I8 of Docs/Research/AapAccess.md section 8.5: the bridge opens its own L2CAP channel to
// the AirPods (PSM 0x1001) on the ACL link Windows already has, sends the AAP handshake and the
// notification subscription, keeps the channel for a while and closes it. Windows must not
// notice. The rules are the ones in section 3.4 and the I7 measurements (8.19):
//
//   - Credits: HCI_Read_Buffer_Size tells the host `reserve` fewer ACL buffers than the
//     controller has; the proxy owns those. Number_Of_Completed_Packets is split per handle in
//     send order, and the proxy's completions are taken out before the host sees the event.
//   - CIDs and identifiers: the proxy's local CID is 0xFFFF (Windows allocates from 0x0040 up,
//     per connection); its signaling identifiers sit 128 away from the host's last one.
//   - Filtering: signaling meant for the proxy (responses to its identifiers, requests aimed at
//     its CID) and data on its CID are removed before the host sees them.
//   - Fragments: the proxy never sends between a host start fragment and its continuations.
//
// Pure: no Windows, no I/O. The bridge feeds it what crosses the USB endpoints and sends what
// TakeReady returns. Its log lines are metadata only (states, CIDs, result codes, AAP opcodes and
// lengths); the peer address is matched in memory and never logged.
//

#pragma once

#include <array>
#include <cstdint>
#include <deque>
#include <map>
#include <optional>
#include <span>
#include <string>
#include <vector>

namespace Hci {

class AapInjector
{
public:
    struct Options {
        std::array<uint8_t, 6> peer{}; // BD_ADDR in HCI byte order (least significant first)
        uint16_t reserve{1};           // ACL buffers kept from the host
        int64_t settleMs{5000};        // after encryption, before opening
        int64_t holdMs{20000};         // after subscribing, before closing; 0 keeps it open
        int64_t retryMs{15000};        // after a failure or a close by the peer, reopen
        int maxRetries{3};             // per ACL connection
        int64_t stepTimeoutMs{10000};  // each wait (connect, configure, handshake)
        // The four bytes after the 0x0F opcode, in wire order (3.1: FF FF FE FF or FF FF FF FF).
        // FF FF FF FF: AirPods 5 sends battery (0x04) only with the last bit of byte 3 set (8.21).
        std::array<uint8_t, 4> subscribeMask{0xFF, 0xFF, 0xFF, 0xFF};
        // After the subscription, send host capabilities (0x4D, 3.1). It turns on the Adaptive
        // listening mode and Conversation Awareness during playback.
        bool hostCapabilities{true};
    };

    // Parses "AA:BB:CC:DD:EE:FF" (most significant first) into HCI byte order.
    static std::optional<std::array<uint8_t, 6>> ParseAddress(const std::string &text);

    explicit AapInjector(Options options);

    // A new USB/IP session, or the host sent HCI_Reset: forget everything.
    void Reset();

    // Host-to-controller HCI command (EP0 data stage).
    void OnHostCommand(std::span<const uint8_t> command);

    // Controller-to-host HCI event, rewritten in place when needed (the size never changes).
    void OnEvent(std::span<uint8_t> event, int64_t nowMs);

    // Host-to-controller ACL transfer about to be sent: records which buffers are the host's
    // and whether a host PDU is still being fragmented.
    void OnHostAcl(std::span<const uint8_t> transfer);

    // Controller-to-host ACL transfer. Removes what belongs to the proxy and returns the new
    // length; 0 means nothing is left for the host (the bridge reads again instead).
    size_t OnControllerAcl(std::span<uint8_t> transfer, int64_t nowMs);

    // Timers (settle, step timeouts, hold).
    void Tick(int64_t nowMs);
    std::optional<int64_t> NextDeadline() const;

    // ACL packets to send to the controller now, in this order. Each one has taken a proxy
    // credit; the caller must send them before any later host packet.
    std::vector<std::vector<uint8_t>> TakeReady();

    // A packet from TakeReady never reached the controller: no completion will come for it, so
    // its buffer goes back to the proxy and its place in the completion order is removed.
    void OnProxySendFailed();

    std::vector<std::string> TakeLog();

    // AAP packets from the peer since the last call, for the app. Never 0x0031 (proximity keys,
    // 3.1): the proxy does not request them, and drops them if they come anyway. At most
    // kMaxRxQueue are kept when nobody reads.
    std::vector<std::vector<uint8_t>> TakeRxSdus();
    static constexpr size_t kMaxRxQueue = 256;
    // At most this many L2CAP frames wait for a credit; the app's next setting is refused.
    static constexpr size_t kMaxTxQueue = 32;

    // The app's AAP packets: only control commands (0x0009, 11 bytes, 3.1), only while the
    // channel is subscribed. Returns false when refused.
    static bool AppSduAllowed(std::span<const uint8_t> sdu);
    bool SendAppSdu(std::span<const uint8_t> sdu);

    // An ACL link to the peer exists (it may not be encrypted yet).
    bool PeerConnected() const
    {
        return _peerHandle.has_value();
    }

    // True between 0x0F and the close: the channel carries AAP.
    bool ChannelUp() const
    {
        return _state == State::Subscribed;
    }

    enum class State {
        Idle,        // no encrypted link to the peer yet
        Settling,    // encrypted; waiting a moment before opening
        Connecting,  // Connection_Request sent
        Configuring, // connected; configuration in both directions
        Handshaking, // handshake sent, waiting for 01 00 04 00
        Subscribed,  // 0x0F sent; holding the channel
        Closing,     // Disconnection_Request sent
        Done,        // finished for this ACL connection
    };
    State CurrentState() const
    {
        return _state;
    }
    uint16_t ProxyCredits() const
    {
        return _proxyCredits;
    }

private:
    static constexpr uint16_t kLocalCid = 0xFFFF;
    static constexpr uint16_t kPsm = 0x1001;

    void Enter(State s, int64_t nowMs, int64_t timeoutMs = 0);
    void Fail(const std::string &why, int64_t nowMs);
    uint8_t NextId();
    void QueueSignaling(uint8_t code, uint8_t id, std::span<const uint8_t> data);
    void QueueData(std::span<const uint8_t> sdu);
    void Log(std::string line);

    // Returns true if the command was the proxy's and is consumed.
    bool HandleSignaling(uint8_t code, uint8_t id, std::span<const uint8_t> data, int64_t nowMs);
    void HandleData(std::span<const uint8_t> sdu, int64_t nowMs);
    void MaybeStartHandshake(int64_t nowMs);
    void ForgetPeer();
    // The channel is gone: reopen after retryMs while the link is up and retries remain.
    void Finish(int64_t nowMs, bool retry);

    Options _o;
    State _state{State::Idle};
    int64_t _deadline{-1};

    bool _controllerUp{false}; // Read_Buffer_Size rewritten in this session
    uint16_t _proxyCredits{0};
    std::map<uint16_t, std::deque<bool>> _owners; // per handle, in send order: true = proxy
    std::map<uint16_t, size_t> _hostRemaining;    // bytes of a fragmented host PDU still to come

    std::optional<uint16_t> _peerHandle;
    // The peer's link is encrypted, so the far end holds the link key. Until then the handle is
    // only a device that answered under the configured address, and the proxy takes nothing
    // from it and sends nothing to it.
    bool _peerEncrypted{false};
    bool _rxOursContinuing{false}; // the last rx start fragment on the peer was the proxy's
    size_t _rxRemaining{0};
    std::vector<uint8_t> _rxSdu;

    uint8_t _hostLastId{0};
    uint8_t _nextId{0};
    uint8_t _pendingId{0}; // identifier of the proxy request awaiting a response
    uint16_t _remoteCid{0};
    bool _ourConfigDone{false};
    bool _theirConfigDone{false};
    int64_t _handshakeSentMs{0};
    int64_t _subscribedMs{0};
    bool _sawBattery{false};
    int _retries{0};
    bool _plannedClose{false}; // the proxy closes on purpose (hold over): no retry

    std::deque<std::vector<uint8_t>> _queue; // L2CAP frames waiting for a credit
    std::deque<std::vector<uint8_t>> _rx;    // AAP packets for the app
    std::vector<std::string> _log;
};

const char *StateName(AapInjector::State s);

} // namespace Hci
