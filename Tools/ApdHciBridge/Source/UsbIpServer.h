//
// A single-device USB/IP server on 127.0.0.1. One client session at a time.
//
// Threads:
//   - Run(): accepts connections and, for an imported device, reads CMD_SUBMIT / CMD_UNLINK.
//   - the completion thread: drains the I/O completion port the device handle is bound to and
//     sends RET_SUBMIT / RET_UNLINK.
// One mutex (_mutex) covers the pending-URB table and the socket writes, so a reply for an URB
// can never overtake the decision to unlink it.
//

#pragma once

#include "HciTrace.h"
#include "UsbIpProtocol.h"
#include "WinUsbDevice.h"

#include <winsock2.h>

#include <atomic>
#include <condition_variable>
#include <functional>
#include <memory>
#include <mutex>
#include <optional>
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
        std::string busId{"1-1"};
        bool verbose{false};
        // Log HCI command and event metadata (names, status, modes; see HciTrace.h).
        bool hciTrace{false};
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
    void Run();  // returns after Stop()
    void Stop(); // safe to call from a console control handler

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
        bool hciEvent{false};              // interrupt IN read, traced under --hci-trace
    };

    // Feeds one described HCI packet to the tracer and logs what it returns.
    void TraceHci(const Hci::Described &d);

    void HandleConnection(SOCKET s);
    void RunUrbSession(SOCKET s);
    void HandleSubmit(const UsbIp::CmdSubmit &cmd, std::vector<uint8_t> outData);
    void HandleControl(std::unique_ptr<PendingUrb> urb, const UsbIp::CmdSubmit &cmd);
    void HandleUnlink(const UsbIp::CmdUnlink &cmd);
    void IssueOrFail(
        std::unique_ptr<PendingUrb> urb, const char *what,
        const std::function<BOOL(OVERLAPPED *)> &issue);
    void CompleteImmediately(const UsbIp::CmdSubmit &cmd, int32_t status);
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
    std::unordered_map<uint32_t, std::unique_ptr<PendingUrb>> _pending;

    std::mutex _traceMutex; // commands are traced on the session thread, events on completion
    Hci::Tracer _tracer;
};

} // namespace Bridge
