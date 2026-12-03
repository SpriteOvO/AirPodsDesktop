//
// A single-device USB/IP server on 127.0.0.1. One client session at a time.
//
// Threads:
//   - Run(): accepts connections and, for an imported device, reads CMD_SUBMIT / CMD_UNLINK.
//   - the completion thread: drains the I/O completion port the device handle is bound to and
//     sends RET_SUBMIT / RET_UNLINK.
//   - the isochronous release thread: sends the isochronous OUT answers held back until their
//     packets would have gone out natively (IsoPacing.h).
// One mutex (_mutex) covers the pending-URB table and the socket writes, so a reply for an URB
// can never overtake the decision to unlink it.
//

#pragma once

#include "AapInjector.h"
#include "AapPipeProtocol.h"
#include "AapPipeServer.h"
#include "HciCommandGate.h"
#include "HciTrace.h"
#include "ScoPacer.h"
#include "IsoPacing.h"
#include "Log.h"
#include "ScoDiagnostics.h"
#include "UsbIpProtocol.h"
#include "WinUsbDevice.h"

#include <winsock2.h>

#include <atomic>
#include <condition_variable>
#include <deque>
#include <format>
#include <functional>
#include <memory>
#include <mutex>
#include <optional>
#include <set>
#include <string>
#include <thread>
#include <unordered_map>
#include <vector>

namespace Bridge {

class UsbIpServer
{
public:
    struct Options {
        uint16_t port{UsbIp::kDefaultPort};
        // The socket already listening on 127.0.0.1:port (LoopbackListener.h). Owned by the
        // caller and kept open across servers.
        SOCKET listener{INVALID_SOCKET};
        std::string busId{"1-1"};
        // Serve an import to any local process instead of only to the usbip-win2 kernel client.
        // For a test client run by hand; never set by the installed task.
        bool allowAnyPeer{false};
        bool verbose{false};
        // Log HCI command and event metadata (names, status, modes; see HciTrace.h).
        bool hciTrace{false};
        // Log the setup fields and result of every control transfer that is not an HCI
        // command (vendor and standard requests), never their data; at most kControlTraceLines
        // per session (8.27).
        bool traceControl{false};
        // MediaTek register reads through WinUSB (UsbIp::IsMediaTekUhwRead, 8.27).
        bool mediatek{false};
        // Experiment (8.27): answer MediaTek's register writes that WinUSB cannot send (vendor
        // OUT, bRequest 2, a reserved recipient or an endpoint wIndex does not name) as done,
        // without sending them. They are the driver's subsystem reset, which the chip only
        // takes with the endpoint recipient.
        bool mediatekSkipWrites{false};
        // Hold SCO OUT transfers back to the rate SCO IN arrives at (ScoPacer.h, 8.24).
        bool paceSco{false};
        // I8: open an AAP channel to this peer through the proxy (AapInjector.h).
        std::optional<Hci::AapInjector::Options> injectAap;
        // The app's pipe (AapPipeServer.h). Owned by the caller, which outlives the server and
        // routes the pipe's callbacks to OnAppSdu and AppGreeting while the server runs.
        AapPipeServer *pipe{nullptr};
        // Test only: report this idProduct instead of the device's, in DEVLIST/IMPORT and in the
        // device descriptor, so the virtual copy does not match the INF that claims the
        // physical device. Main refuses it for Bluetooth radios.
        std::optional<uint16_t> testProductId;
    };

    UsbIpServer(WinUsbDevice &device, Options options);
    ~UsbIpServer();
    UsbIpServer(const UsbIpServer &) = delete;
    UsbIpServer &operator=(const UsbIpServer &) = delete;

    bool Start(std::string &error);
    // A USB/IP client has imported the device and the session is running.
    bool HasClient();
    void Run();  // returns after Stop()
    void Stop(); // safe to call from a console control handler

    // The pipe's callbacks while this server runs (AapPipeServer). An AAP SDU from the app;
    // returns whether it was accepted.
    bool OnAppSdu(std::span<const uint8_t> sdu);
    // What a client that just connected gets first: status, then the replay.
    std::vector<std::vector<uint8_t>> AppGreeting();

private:
    // OVERLAPPED must be the first member so a completion can be traced back to its URB.
    struct OverlappedSlot {
        OVERLAPPED ov;
        uint32_t seqnum;
    };

    struct PendingUrb {
        OverlappedSlot slot{};
        uint32_t seqnum{};
        uint32_t direction{};
        uint32_t ep{};
        uint32_t startFrame{};
        uint32_t numberOfPackets{};
        std::vector<uint8_t> buffer;
        bool unlinked{false};
        uint32_t unlinkSeqnum{};
        bool patchDeviceDescriptor{false}; // GET_DESCRIPTOR(DEVICE) under --test-product-id
        bool traced{false};                // a control transfer logged under --trace-control
        bool hciEvent{false};   // interrupt IN read: an HCI event (traced under --hci-trace)
        bool aclIn{false};      // bulk IN read: ACL data
        bool proxy{false};      // the proxy's own ACL write: no USB/IP reply
        bool hciCommand{false}; // control OUT 0x20/0x00: an HCI command
        int64_t issuedMs{0};    // when an HCI command was handed to WinUSB
        WINUSB_INTERFACE_HANDLE pipeHandle{}; // for reading again (bulk and interrupt)
        uint8_t pipeAddress{};

        // Isochronous transfers (SCO audio). The buffer is registered with WinUSB for this one
        // transfer and unregistered when it completes.
        bool iso{false};
        std::vector<UsbIp::IsoPacketDescriptor> isoRequested;
        std::vector<USBD_ISO_PACKET_DESCRIPTOR> isoResults; // IN only, filled by WinUSB
        WINUSB_ISOCH_BUFFER_HANDLE isoBuffer{nullptr};
        int64_t releaseUs{0};   // OUT: answer no earlier than this (IsoPacing.h)
        int64_t submittedUs{0}; // OUT: when it was issued, for the completion delay
    };

    // An isochronous OUT answer held back until its time. Guarded by _mutex.
    struct HeldIsoReply {
        int64_t dueUs{};
        uint32_t seqnum{};
        std::vector<uint8_t> reply;
    };

    // Counters for the periodic isochronous summary line. Guarded by _mutex.
    struct IsoStats {
        uint64_t inDone{}, inPackets{}, inBytes{}, inPacketErrors{};
        uint64_t outDone{}, outPackets{}, outBytes{};
        uint64_t outPacked{}; // URBs WinUSB sends in fewer intervals than they have packets
        uint64_t outHeld{}, outHeldUs{}; // answers held back by the pacer, and for how long
        uint32_t outMinPacket{UINT32_MAX}, outMaxPacket{}; // the host's OUT packet lengths
        uint32_t outMaxPerInterval{}; // what WinUSB puts in one interval of that endpoint
        // OUT timing (AapAccess.md 8.28): how often the host submits, the start frames it asks
        // for, how many are ASAP, and how long WinUSB takes to finish one.
        int64_t outGapMinUs{INT64_MAX}, outGapMaxUs{}, outGapSumUs{};
        uint64_t outGaps{};
        int64_t outFrameStepMin{INT64_MAX}, outFrameStepMax{INT64_MIN};
        uint64_t outAsap{};
        int64_t outDoneSumUs{}, outDoneMaxUs{};
        // OUT URBs answered by their start frame, and how far ahead of the bus clock it was.
        uint64_t outFrameTimed{};
        int64_t outAheadMinMs{INT64_MAX}, outAheadMaxMs{INT64_MIN};
        uint64_t failed{};
        int32_t lastFailure{};
        int64_t lastLogMs{-1};
    };

    void HandleIso(
        std::unique_ptr<PendingUrb> urb, const UsbIp::CmdSubmit &cmd,
        const WinUsbDevice::Pipe &pipe, uint8_t address,
        std::span<const UsbIp::IsoPacketDescriptor> iso);
    static void PaceIsoFailure(size_t packets);
    // Caller holds _mutex. Unregisters the isochronous buffer, if any.
    static void ReleaseIsoLocked(PendingUrb &urb);
    // Caller holds _mutex. Answers a finished isochronous URB and releases its buffer.
    void CompleteIsoLocked(PendingUrb &urb, int32_t status);
    // Caller holds _mutex. Logs the isochronous summary at most every 5 s.
    void LogIsoStatsLocked();
    // Caller holds _mutex. Issues an isochronous OUT transfer whose buffer is registered;
    // an immediate failure is answered like a failed completion.
    void IssueIsoOutLocked(std::unique_ptr<PendingUrb> urb);
    // Caller holds _mutex. Issues the `count` oldest held SCO OUT transfers.
    void ReleaseHeldScoLocked(size_t count);
    // Caller holds _mutex. Answers the `count` oldest held SCO OUT transfers as sent without
    // sending them (the pacer's surplus).
    void DropOldestHeldScoLocked(size_t count);
    // Caller holds _mutex. Drops every held SCO OUT transfer, answering each as cancelled when
    // `answer`, and resets the pacer.
    void DropHeldScoLocked(bool answer);

    using PendingMap = std::unordered_map<uint32_t, std::unique_ptr<PendingUrb>>;

    static int64_t NowMs();
    static int64_t NowUs();
    // Sends the held isochronous OUT answers that are due (all of them with `all`).
    void ReleaseHeldIsoLocked(bool all);
    // Caller holds _mutex. A new SCO stream: the counters and the previous OUT submit start over.
    void ResetScoDiagnosticsLocked();
    void IsoReleaseLoop();
    // Caller holds _mutex. Registers and issues; on immediate failure answers the client.
    void IssueLocked(
        std::unique_ptr<PendingUrb> urb, const char *what,
        const std::function<BOOL(OVERLAPPED *)> &issue);
    // Caller holds _mutex. Sends whatever the proxy has ready, before any later host packet.
    void SendProxyReadyLocked();
    void FlushInjectorLogLocked();
    // Caller holds _mutex. Issues the same read again (its data was all the proxy's).
    void ReissueReadLocked(PendingMap::node_type node);
    void InjectorTimerLoop();

    // An HCI command the gate holds back: everything needed to issue it later.
    struct HeldCommand {
        std::unique_ptr<PendingUrb> urb;
        WINUSB_INTERFACE_HANDLE handle{};
        WINUSB_SETUP_PACKET packet{};
    };
    // Caller holds _mutex. Issues a command the gate released.
    void IssueCommandLocked(uint32_t seqnum);
    // Caller holds _mutex.
    void FlushGateLogLocked();
    void GateTimerLoop();
    // Caller holds _mutex. Answers an IN transfer from data that arrived for a read the host
    // had cancelled. False when there is none for that endpoint.
    bool AnswerFromOrphanLocked(const PendingUrb &urb, uint8_t address);
    // Caller holds _mutex. One diagnostic line, up to a limit per session.
    template <class... Args>
    void DiagLocked(std::format_string<Args...> fmt, Args &&...args)
    {
        if (_diagLines < kDiagLines) {
            ++_diagLines;
            Log(fmt, std::forward<Args>(args)...);
        }
    }

    // Feeds one described HCI packet to the tracer and logs what it returns.
    void TraceHci(const Hci::Described &d);
    // Feeds the L2CAP signaling metadata of one ACL bulk transfer to the tracer.
    void TraceAcl(std::span<const uint8_t> transfer, bool fromHost);

    void HandleConnection(SOCKET s);
    void RunUrbSession(SOCKET s);
    void HandleSubmit(
        const UsbIp::CmdSubmit &cmd, std::vector<uint8_t> outData,
        std::span<const UsbIp::IsoPacketDescriptor> iso);
    void HandleControl(std::unique_ptr<PendingUrb> urb, const UsbIp::CmdSubmit &cmd);
    void HandleUnlink(const UsbIp::CmdUnlink &cmd);
    void IssueOrFail(
        std::unique_ptr<PendingUrb> urb, const char *what,
        const std::function<BOOL(OVERLAPPED *)> &issue);
    // An isochronous command is answered with one failed descriptor per requested packet.
    void CompleteImmediately(
        const UsbIp::CmdSubmit &cmd, int32_t status,
        std::span<const UsbIp::IsoPacketDescriptor> iso = {});
    void CompletionLoop();
    void OnCompleted(OVERLAPPED *ov, DWORD error, DWORD bytes);

    // Caller holds _mutex.
    void SendLocked(const std::vector<uint8_t> &bytes);

    WinUsbDevice &_device;
    Options _options;
    UsbIp::ExportedDevice _exported;

    SOCKET _listen{INVALID_SOCKET};
    HANDLE _iocp{nullptr};
    std::thread _completionThread;
    std::atomic<bool> _stopping{false};
    bool _wsaStarted{false};

    std::mutex _mutex;
    std::condition_variable _drained;
    SOCKET _client{INVALID_SOCKET};
    bool _sessionBroken{false};
    bool _resetSucceeded{false};             // an HCI_Reset succeeded in this session (design D3)
    uint64_t _recipientRewrites{0};          // vendor requests sent to the device instead (8.27)
    std::vector<uint8_t> _endpointAddresses; // every endpoint of every alternate setting
    uint32_t _controlTraceLines{0};          // --trace-control lines this session
    static constexpr uint32_t kControlTraceLines = 400;
    PendingMap _pending;
    IsoStats _isoStats;
    // --pace-sco: OUT transfers waiting for IN credit, oldest first, in the pacer's order. Not in
    // _pending: nothing is issued for them yet. Under _mutex. Qualified: ScoDiagnostics.h has a
    // Bridge::Sco of its own, which would hide the global ::Sco of ScoPacer.h here.
    ::Sco::OutPacer _scoPacer;
    std::deque<std::unique_ptr<PendingUrb>> _scoHeld;
    Iso::OutPacer _outPacer;
    // SCO diagnostics (ScoDiagnostics.h) and the previous OUT submit; kept across summaries.
    Sco::FrameCounter _scoOut, _scoIn;
    std::optional<int64_t> _lastOutSubmitUs;
    std::optional<uint32_t> _lastOutStartFrame;
    std::deque<HeldIsoReply> _heldIso;
    std::thread _isoReleaseThread;
    HANDLE _isoWake{nullptr};  // auto-reset: a reply was held, or stopping
    HANDLE _isoTimer{nullptr}; // high resolution: the wait for the next due reply

    // I8. All under _mutex, so the host's ACL writes and the proxy's keep their order.
    std::optional<Hci::AapInjector> _injector;
    std::thread _injectorThread;
    std::condition_variable _injectorWake;
    uint32_t _proxySeq{0};

    // The app's view of the channel (AapPipeServer). _replay and the last published status are
    // under _mutex; the pipe has its own thread.
    AapPipeServer *_pipe{nullptr}; // Options::pipe, while injecting
    AapPipe::ReplayCache _replay;
    bool _publishedUp{false};
    bool _publishedPeer{false};

    // HCI command flow control (HciCommandGate.h). Under _mutex.
    Hci::CommandGate _gate;
    std::unordered_map<uint32_t, HeldCommand> _heldCommands;
    std::thread _gateThread;
    std::condition_variable _gateWake;
    bool _gateStallLogged{false};

    // IN data that arrived for a read the host had already cancelled, per endpoint address,
    // oldest first. It was taken from the device, so it goes to the host's next read. Under
    // _mutex.
    std::unordered_map<uint8_t, std::deque<std::vector<uint8_t>>> _orphanIn;

    // Diagnostics for the idle and wake of the virtual radio (AapAccess.md 8.33). Under _mutex.
    static constexpr uint32_t kDiagLines = 400;
    uint32_t _diagLines{0};
    int64_t _eventReadCancelledMs{-1}; // the host cancelled its event read and has no other

    std::mutex _traceMutex; // commands are traced on the session thread, events on completion
    Hci::Tracer _tracer;
    std::set<uint16_t> _aclHandles; // open ACL connections this session; under _traceMutex
};

} // namespace Bridge
