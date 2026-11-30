//
// ApdHciBridge prototype, steps I3-I5 of Docs/Research/AapAccess.md section 8.5: export one
// WinUSB-bound USB device over USB/IP on 127.0.0.1, transparently. --hci-trace logs HCI
// command and event metadata (allowlisted fields only, see HciTrace.h); nothing is changed.
//
//   ApdHciBridge --list
//   ApdHciBridge --instance "USB\VID_xxxx&PID_yyyy\..." [--port 3240] [--busid 1-1] [--verbose]
//                [--hci-trace] [--test-product-id HHHH]
//
// Then, in another console: usbip.exe attach -r 127.0.0.1 -b 1-1
//
// Exit codes: 0 stopped by Ctrl+C, 1 could not start, 2 bad arguments, 3 device removed.
//

#include "Log.h"
#include "UsbIpServer.h"
#include "WinUsbDevice.h"

#include <cfgmgr32.h>

#include <atomic>
#include <cstdio>
#include <string>

namespace {

Bridge::UsbIpServer *g_server = nullptr;

BOOL WINAPI OnConsoleCtrl(DWORD)
{
    if (g_server != nullptr) {
        g_server->Stop();
    }
    return TRUE;
}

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
        "[--verbose] [--hci-trace] [--test-product-id HHHH]\n",
        stderr);
    return 2;
}

} // namespace

int wmain(int argc, wchar_t **argv)
{
    std::wstring instanceId;
    Bridge::UsbIpServer::Options options;
    bool list = false;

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
        else if (arg == L"--verbose") {
            options.verbose = true;
        }
        else if (arg == L"--hci-trace") {
            options.hciTrace = true;
        }
        else if (arg == L"--test-product-id" && hasValue) {
            options.testProductId = static_cast<uint16_t>(std::stoul(argv[++i], nullptr, 16));
        }
        else {
            return Usage();
        }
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

    std::string error;
    auto device = Bridge::WinUsbDevice::Open(instanceId, error);
    if (!device) {
        Bridge::Log("cannot open {}: {}", Narrow(instanceId), error);
        return 1;
    }

    // The override exists only so a test device's virtual copy stops matching the WinUSB INF that
    // claims the physical one. A Bluetooth radio must keep its real ID: the vendor driver (ibtusb)
    // is chosen by it.
    constexpr uint8_t kClassWirelessController = 0xE0;
    if (options.testProductId && device->Device().deviceClass == kClassWirelessController) {
        Bridge::Log("--test-product-id is refused for a wireless-controller (Bluetooth) device");
        return 2;
    }

    Bridge::UsbIpServer server(*device, options);
    if (!server.Start(error)) {
        Bridge::Log("cannot start: {}", error);
        return 1;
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
    SetConsoleCtrlHandler(OnConsoleCtrl, TRUE);
    server.Run();
    g_server = nullptr;
    SetEvent(watch.serverStopped);
    // Waits for a callback that is still running, so `watch`, the server and the device all
    // outlive it.
    if (notification != nullptr) {
        CM_Unregister_Notification(notification);
    }
    CloseHandle(watch.serverStopped);

    if (watch.removed) {
        Bridge::Log("stopped: the device was removed");
        return 3;
    }
    Bridge::Log("stopped");
    return 0;
}
