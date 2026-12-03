//
// ApdHciBridge prototype, steps I3-I6 of Docs/Research/AapAccess.md section 8.5: export one
// WinUSB-bound USB device over USB/IP on 127.0.0.1, transparently. --hci-trace logs HCI
// command and event metadata (allowlisted fields only, see HciTrace.h); nothing is changed.
//
//   ApdHciBridge --list
//   ApdHciBridge --instance "USB\VID_xxxx&PID_yyyy\..." [--port 3240] [--busid 1-1] [--verbose]
//                [--hci-trace] [--persist] [--log FILE] [--test-product-id HHHH]
//                [--inject-aap AA:BB:CC:DD:EE:FF [--aap-hold SECONDS] [--aap-mask HHHHHHHH]]
//                [--attach-with PATH-TO-usbip.exe] [--pace-sco]
//
// --pace-sco (8.24, experimental): hold SCO OUT transfers back to the rate SCO IN arrives at,
// so the controller is not sent more voice than the air interface drains (ScoPacer.h).
//
// --inject-aap (step I8): reserve an ACL buffer from the host and, once the link to that
// address is encrypted, open an AAP channel, handshake, subscribe, hold it, close it
// (AapInjector.h). The address is used in memory only and never logged.
//
// Then, in another console: usbip.exe attach -r 127.0.0.1 -b 1-1
//
// --persist (design D3): when the device goes away (disable, sleep, re-enumeration), drop the
// session, wait for the device to come back and serve it again, instead of exiting. The
// usbip-win2 client keeps retrying the attach on its own, so the virtual radio returns by itself.
//
// With --inject-aap the app's pipe lives as long as the process, not just while the radio is
// served, so the app also learns why there is no radio (8.25): another driver took it, and the
// app offers the repair.
//
// Exit codes: 0 stopped by Ctrl+C, 1 could not start, 2 bad arguments, 3 device removed
// (without --persist).
//

#include "AapPipeServer.h"
#include "Log.h"
#include "LoopbackListener.h"
#include "UsbIpServer.h"
#include "WinUsbDevice.h"

#include <cfgmgr32.h>
#include <share.h>

#include <algorithm>
#include <atomic>
#include <cstdio>
#include <mutex>
#include <string>
#include <thread>

namespace {

std::atomic<Bridge::UsbIpServer *> g_server{nullptr};
HANDLE g_stopEvent = nullptr; // manual reset; set by Ctrl+C

BOOL WINAPI OnConsoleCtrl(DWORD)
{
    SetEvent(g_stopEvent);
    if (auto *server = g_server.load()) {
        server->Stop();
    }
    return TRUE;
}

bool StopRequested()
{
    return WaitForSingleObject(g_stopEvent, 0) == WAIT_OBJECT_0;
}

// Routes the app's pipe to the server while one runs; otherwise answers with the radio state.
// The pipe thread calls in under _mutex, so Detach waits for a call into the server to finish
// before the server goes away.
class PipeRouter
{
public:
    bool OnSend(std::span<const uint8_t> sdu)
    {
        std::lock_guard lock(_mutex);
        return _server != nullptr && _server->OnAppSdu(sdu);
    }

    std::vector<std::vector<uint8_t>> Greet()
    {
        std::lock_guard lock(_mutex);
        if (_server != nullptr) {
            return _server->AppGreeting();
        }
        return {AapPipe::EncodeStatus(false, false, _radio)};
    }

    void Attach(Bridge::UsbIpServer *server, Bridge::AapPipeServer &pipe)
    {
        std::lock_guard lock(_mutex);
        _server = server;
        _radio = AapPipe::RadioState::Serving;
        pipe.Publish(AapPipe::EncodeStatus(false, false, _radio));
    }

    void Detach()
    {
        std::lock_guard lock(_mutex);
        _server = nullptr;
    }

    // While no server runs: tells the app when the reason changes.
    void SetRadio(AapPipe::RadioState radio, Bridge::AapPipeServer &pipe)
    {
        std::lock_guard lock(_mutex);
        if (_server != nullptr || radio == _radio) {
            return;
        }
        _radio = radio;
        pipe.Publish(AapPipe::EncodeStatus(false, false, radio));
    }

private:
    std::mutex _mutex;
    Bridge::UsbIpServer *_server{nullptr};
    AapPipe::RadioState _radio{AapPipe::RadioState::Unavailable};
};

PipeRouter g_router;

// PnP removal handling (design 3.4): when Windows wants the device back (driver change,
// disable, unplug), stop serving, close every handle and let the removal proceed instead of
// vetoing it with an open handle.
struct RemovalWatch {
    Bridge::UsbIpServer *server{};
    Bridge::WinUsbDevice *device{};
    HANDLE serverStopped{};
    std::atomic<bool> removed{false};
};

DWORD CALLBACK OnDeviceNotification(
    HCMNOTIFICATION, PVOID context, CM_NOTIFY_ACTION action, PCM_NOTIFY_EVENT_DATA, DWORD)
{
    auto *watch = static_cast<RemovalWatch *>(context);
    switch (action) {
    case CM_NOTIFY_ACTION_DEVICEQUERYREMOVE:
    case CM_NOTIFY_ACTION_DEVICEREMOVEPENDING:
    case CM_NOTIFY_ACTION_DEVICEREMOVECOMPLETE:
        if (!watch->removed.exchange(true)) {
            Bridge::Log(
                "PnP is removing the device (action {}); stopping and closing handles",
                static_cast<int>(action));
            watch->server->Stop();
            // Run() returns once the session has cancelled and drained its transfers.
            if (WaitForSingleObject(watch->serverStopped, 10'000) != WAIT_OBJECT_0) {
                Bridge::Log("server did not stop within 10 s; closing anyway");
            }
            watch->device->Close();
        }
        break;
    case CM_NOTIFY_ACTION_DEVICEQUERYREMOVEFAILED:
        Bridge::Log("device removal was vetoed elsewhere; the bridge has already closed it");
        break;
    default:
        break;
    }
    return ERROR_SUCCESS;
}

std::string Narrow(const std::wstring &w)
{
    const int n = WideCharToMultiByte(
        CP_UTF8, 0, w.data(), static_cast<int>(w.size()), nullptr, 0, nullptr, nullptr);
    std::string s(static_cast<size_t>(n), '\0');
    WideCharToMultiByte(
        CP_UTF8, 0, w.data(), static_cast<int>(w.size()), s.data(), n, nullptr, nullptr);
    return s;
}

std::string Narrow(const wchar_t *w)
{
    return Narrow(std::wstring(w));
}

int Usage()
{
    std::fputs(
        "usage: ApdHciBridge --list\n"
        "       ApdHciBridge --instance <PnP instance id> [--port N] [--busid ID] "
        "[--verbose] [--hci-trace] [--persist] [--log FILE] [--test-product-id HHHH]\n"
        "       [--inject-aap AA:BB:CC:DD:EE:FF [--aap-hold SECONDS] [--aap-mask HHHHHHHH]]\n"
        "       [--attach-with PATH-TO-usbip.exe] [--pace-sco] [--allow-any-peer]\n",
        stderr);
    return 2;
}

enum class Outcome {
    Stopped,     // Ctrl+C
    Removed,     // PnP took the device away while it was served
    Unavailable, // could not open the device (absent, disabled, other driver, in use)
    StartFailed, // could not listen
    Refused,     // bad option for this device
};

// One pass: open the device, serve it until Ctrl+C or removal, close it.
std::wstring g_attachWith; // --attach-with: path of usbip.exe

// After a (re)start the usbip-win2 client only retries on its own schedule (54 s after the
// bridge was ready at a reboot, 8.17). Ask it once to attach now; --once so this never adds a
// second set of automatic attempts next to the persistent one.
void KickAttach(const std::wstring &usbip, const std::string &busId)
{
    std::wstring cmd = L"\"" + usbip + L"\" attach -r 127.0.0.1 -b " +
                       std::wstring(busId.begin(), busId.end()) + L" --once";
    STARTUPINFOW si{sizeof(si)};
    PROCESS_INFORMATION pi{};
    if (!CreateProcessW(
            nullptr, cmd.data(), nullptr, nullptr, FALSE, CREATE_NO_WINDOW, nullptr, nullptr, &si,
            &pi))
    {
        Bridge::Log("attach: cannot start usbip: {}", GetLastError());
        return;
    }
    DWORD code = STILL_ACTIVE;
    if (WaitForSingleObject(pi.hProcess, 15'000) == WAIT_OBJECT_0) {
        GetExitCodeProcess(pi.hProcess, &code);
    }
    Bridge::Log("attach: usbip attach --once exited with {}", code);
    CloseHandle(pi.hProcess);
    CloseHandle(pi.hThread);
}

Outcome ServeOnce(
    const std::wstring &instanceId, const Bridge::UsbIpServer::Options &options, std::string &error)
{
    auto device = Bridge::WinUsbDevice::Open(instanceId, error);
    if (!device) {
        return Outcome::Unavailable;
    }

    // The override exists only so a test device's virtual copy stops matching the WinUSB INF that
    // claims the physical one. A Bluetooth radio must keep its real ID: the vendor driver (ibtusb)
    // is chosen by it.
    constexpr uint8_t kClassWirelessController = 0xE0;
    if (options.testProductId && device->Device().deviceClass == kClassWirelessController) {
        error = "--test-product-id is refused for a wireless-controller (Bluetooth) device";
        return Outcome::Refused;
    }

    Bridge::UsbIpServer server(*device, options);
    if (!server.Start(error)) {
        return Outcome::StartFailed;
    }
    if (options.pipe != nullptr) {
        g_router.Attach(&server, *options.pipe);
    }

    RemovalWatch watch;
    watch.server = &server;
    watch.device = device.get();
    watch.serverStopped = CreateEventW(nullptr, TRUE, FALSE, nullptr);
    CM_NOTIFY_FILTER filter{};
    filter.cbSize = sizeof(filter);
    filter.FilterType = CM_NOTIFY_FILTER_TYPE_DEVICEHANDLE;
    filter.u.DeviceHandle.hTarget = device->FileHandle();
    HCMNOTIFICATION notification{};
    if (CM_Register_Notification(&filter, &watch, OnDeviceNotification, &notification) !=
        CR_SUCCESS)
    {
        Bridge::Log("warning: no PnP removal notifications; a driver change will be blocked");
        notification = nullptr;
    }

    g_server = &server;
    if (StopRequested()) { // Ctrl+C arrived before g_server was set
        server.Stop();
    }
    std::jthread kicker;
    if (!g_attachWith.empty()) {
        kicker = std::jthread([&server, busId = options.busId](std::stop_token stop) {
            for (int i = 0; i < 30 && !stop.stop_requested(); ++i) {
                Sleep(100); // give an attach already under way 3 s to arrive
            }
            if (!stop.stop_requested() && !server.HasClient()) {
                KickAttach(g_attachWith, busId);
            }
        });
    }
    server.Run();
    kicker = {}; // requests stop and joins
    g_router.Detach();
    g_server = nullptr;
    SetEvent(watch.serverStopped);
    // Waits for a callback that is still running, so `watch`, the server and the device all
    // outlive it.
    if (notification != nullptr) {
        CM_Unregister_Notification(notification);
    }
    CloseHandle(watch.serverStopped);

    return watch.removed ? Outcome::Removed : Outcome::Stopped;
}

} // namespace

int wmain(int argc, wchar_t **argv)
{
    std::wstring instanceId;
    Bridge::UsbIpServer::Options options;
    bool list = false;
    bool persist = false;

    for (int i = 1; i < argc; ++i) {
        const std::wstring arg = argv[i];
        const bool hasValue = i + 1 < argc;
        if (arg == L"--list") {
            list = true;
        }
        else if (arg == L"--instance" && hasValue) {
            instanceId = argv[++i];
        }
        else if (arg == L"--port" && hasValue) {
            options.port = static_cast<uint16_t>(std::stoul(argv[++i]));
        }
        else if (arg == L"--busid" && hasValue) {
            options.busId = Narrow(argv[++i]);
        }
        else if (arg == L"--allow-any-peer") {
            options.allowAnyPeer = true;
        }
        else if (arg == L"--verbose") {
            options.verbose = true;
        }
        else if (arg == L"--hci-trace") {
            options.hciTrace = true;
        }
        else if (arg == L"--trace-control") {
            options.traceControl = true;
        }
        else if (arg == L"--mediatek") {
            options.mediatek = true;
        }
        else if (arg == L"--mediatek-skip-writes") {
            options.mediatekSkipWrites = true;
        }
        else if (arg == L"--attach-with" && hasValue) {
            g_attachWith = argv[++i];
        }
        else if (arg == L"--persist") {
            persist = true;
        }
        else if (arg == L"--pace-sco") {
            options.paceSco = true;
        }
        else if (arg == L"--inject-aap" && hasValue) {
            const auto peer = Hci::AapInjector::ParseAddress(Narrow(argv[++i]));
            if (!peer) {
                std::fputs(
                    "--inject-aap needs a Bluetooth address like AA:BB:CC:DD:EE:FF\n", stderr);
                return 2;
            }
            if (!options.injectAap) {
                options.injectAap.emplace();
            }
            options.injectAap->peer = *peer;
        }
        else if (arg == L"--aap-hold" && hasValue) {
            if (!options.injectAap) {
                options.injectAap.emplace();
            }
            options.injectAap->holdMs = static_cast<int64_t>(std::stoul(argv[++i])) * 1000;
        }
        else if (arg == L"--aap-mask" && hasValue) {
            // Eight hex digits, wire order: FFFFFFFF (default) or FFFFFEFF.
            const std::wstring text = argv[++i];
            if (text.size() != 8 ||
                text.find_first_not_of(L"0123456789abcdefABCDEF") != std::wstring::npos)
            {
                std::fputs("--aap-mask needs eight hex digits, e.g. FFFFFFFF\n", stderr);
                return 2;
            }
            if (!options.injectAap) {
                options.injectAap.emplace();
            }
            for (size_t k = 0; k < 4; ++k) {
                options.injectAap->subscribeMask[k] =
                    static_cast<uint8_t>(std::stoul(text.substr(k * 2, 2), nullptr, 16));
            }
        }
        else if (arg == L"--log" && hasValue) {
            // Append the log to a file, with a size limit (Log.h).
            if (!Bridge::OpenLogFile(argv[++i])) {
                return 1;
            }
        }
        else if (arg == L"--test-product-id" && hasValue) {
            options.testProductId = static_cast<uint16_t>(std::stoul(argv[++i], nullptr, 16));
        }
        else {
            return Usage();
        }
    }

    if (options.injectAap &&
        std::all_of(options.injectAap->peer.begin(), options.injectAap->peer.end(), [](uint8_t b) {
            return b == 0;
        }))
    {
        std::fputs("--aap-hold needs --inject-aap\n", stderr);
        return 2;
    }

    if (list) {
        const auto devices = Bridge::WinUsbDevice::ListWinUsbDevices();
        if (devices.empty()) {
            std::puts("no present USB device is bound to WinUSB");
        }
        for (const auto &d : devices) {
            std::printf("%s\n", Narrow(d).c_str());
        }
        return 0;
    }
    if (instanceId.empty()) {
        return Usage();
    }

    g_stopEvent = CreateEventW(nullptr, TRUE, FALSE, nullptr);
    SetConsoleCtrlHandler(OnConsoleCtrl, TRUE);

    std::unique_ptr<Bridge::AapPipeServer> pipe;
    if (options.injectAap) {
        pipe = std::make_unique<Bridge::AapPipeServer>(
            [](std::span<const uint8_t> sdu) { return g_router.OnSend(sdu); },
            [] { return g_router.Greet(); });
        std::string pipeError;
        if (pipe->Start(pipeError)) {
            options.pipe = pipe.get();
        }
        else {
            // The bridge still serves the radio; only the app link is missing.
            Bridge::Log("AAP pipe: not available: {}", pipeError);
            pipe.reset();
        }
    }
    const auto reportRadio = [&pipe, &instanceId] {
        if (pipe) {
            g_router.SetRadio(
                Bridge::WinUsbDevice::BoundToOtherDriver(instanceId)
                    ? AapPipe::RadioState::OtherDriver
                    : AapPipe::RadioState::Unavailable,
                *pipe);
        }
    };

    // Taken before the radio is opened and held until the process ends: the USB/IP client
    // trusts whoever answers on this port.
    Bridge::LoopbackListener listener;

    std::string lastWait; // log a wait reason once, not every second
    for (;;) {
        std::string error;
        auto outcome = Outcome::StartFailed;
        if (listener.Open(options.port, error)) {
            options.listener = listener.Socket();
            outcome = ServeOnce(instanceId, options, error);
        }
        switch (outcome) {
        case Outcome::Stopped:
            Bridge::Log("stopped");
            return 0;
        case Outcome::Refused:
            Bridge::Log("{}", error);
            return 2;
        case Outcome::Removed:
            if (!persist) {
                Bridge::Log("stopped: the device was removed");
                return 3;
            }
            Bridge::Log("the device was removed; waiting for it to return");
            lastWait.clear();
            reportRadio();
            break;
        case Outcome::Unavailable:
        case Outcome::StartFailed:
            if (!persist) {
                Bridge::Log(
                    "cannot {} {}: {}", outcome == Outcome::Unavailable ? "open" : "serve",
                    Narrow(instanceId), error);
                return 1;
            }
            if (error != lastWait) {
                Bridge::Log("waiting: {}", error);
                lastWait = error;
            }
            reportRadio();
            break;
        }
        listener.RefusePending();
        if (WaitForSingleObject(g_stopEvent, 1000) == WAIT_OBJECT_0) {
            Bridge::Log("stopped");
            return 0;
        }
    }
}
