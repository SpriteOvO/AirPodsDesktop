//
// A USB device bound to winusb.sys, opened by its PnP instance ID. Owns the file handle (opened
// for overlapped I/O) and one WinUSB interface handle per interface.
//

#pragma once

#include "UsbDescriptors.h"
#include "UsbIpProtocol.h"

#include <windows.h>
#include <winusb.h>

#include <memory>
#include <mutex>
#include <optional>
#include <string>
#include <vector>

namespace Bridge {

class WinUsbDevice
{
public:
    struct Pipe {
        WINUSB_INTERFACE_HANDLE handle{};
        UsbDesc::Endpoint endpoint;
    };

    // Lists present USB devices whose function driver is WinUSB, as "instance id" strings.
    static std::vector<std::wstring> ListWinUsbDevices();

    // Whether the device is present but its function driver is not WinUSB: another package took
    // it, e.g. through Windows Update (risk R15).
    static bool BoundToOtherDriver(const std::wstring &instanceId);

    // Fails (nullptr + message) unless the device is present and bound to WinUSB.
    static std::unique_ptr<WinUsbDevice> Open(const std::wstring &instanceId, std::string &error);

    ~WinUsbDevice();
    WinUsbDevice(const WinUsbDevice &) = delete;
    WinUsbDevice &operator=(const WinUsbDevice &) = delete;

    HANDLE FileHandle() const
    {
        return _file;
    }
    const UsbDesc::DeviceDescriptor &Device() const
    {
        return _device;
    }
    const UsbDesc::Configuration &Configuration() const
    {
        return _config;
    }
    UsbIp::Speed Speed() const
    {
        return _speed;
    }

    UsbIp::ExportedDevice Describe(const std::string &busId) const;

    // Handle that owns interface `number`; nullptr if the device has no such interface.
    WINUSB_INTERFACE_HANDLE InterfaceHandle(uint8_t number) const;
    WINUSB_INTERFACE_HANDLE DefaultHandle() const
    {
        return _interfaces.empty() ? nullptr : _interfaces.front().handle;
    }

    // Resolves an endpoint address against the currently selected alternate settings.
    std::optional<Pipe> FindPipe(uint8_t address) const;

    // These two are synchronous WinUSB calls. They return a Win32 error code (0 on success).
    DWORD SetAlternateSetting(uint8_t interfaceNumber, uint8_t alternateSetting);
    DWORD ResetPipe(uint8_t address);

    // Cancels the outstanding transfers on the pipes of one interface's current setting.
    void AbortInterface(uint8_t interfaceNumber);

    // Cancels every outstanding transfer on every pipe of every interface.
    void AbortAll();

    // Frees the WinUSB handles and closes the file. Idempotent. Call only once nothing else
    // uses the device (the server has stopped), e.g. when PnP asks to remove it.
    void Close();

private:
    struct InterfaceState {
        uint8_t number{};
        WINUSB_INTERFACE_HANDLE handle{};
        uint8_t currentAlt{};
    };

    WinUsbDevice() = default;

    HANDLE _file{INVALID_HANDLE_VALUE};
    UsbDesc::DeviceDescriptor _device;
    UsbDesc::Configuration _config;
    UsbIp::Speed _speed{UsbIp::Speed::Unknown};
    std::wstring _instanceId;

    mutable std::mutex _altMutex;
    std::vector<InterfaceState> _interfaces;
};

// Maps the Win32 error of a completed (or failed) WinUSB transfer to a negated Linux errno.
int32_t MapWin32ErrorToErrno(DWORD error);

} // namespace Bridge
