#include "WinUsbDevice.h"

// clang-format off
#include <initguid.h>
#include <usbiodef.h>
// clang-format on
#include <cfgmgr32.h>
#include <setupapi.h>

#include <algorithm>
#include <cwctype>

namespace Bridge {

namespace {

std::string Narrow(const std::wstring &w)
{
    if (w.empty()) {
        return {};
    }
    const int n = WideCharToMultiByte(
        CP_UTF8, 0, w.data(), static_cast<int>(w.size()), nullptr, 0, nullptr, nullptr);
    std::string s(static_cast<size_t>(n), '\0');
    WideCharToMultiByte(
        CP_UTF8, 0, w.data(), static_cast<int>(w.size()), s.data(), n, nullptr, nullptr);
    return s;
}

bool EqualsIgnoreCase(const std::wstring &a, const std::wstring &b)
{
    return a.size() == b.size() &&
           std::equal(a.begin(), a.end(), b.begin(), [](wchar_t x, wchar_t y) {
               return std::towlower(x) == std::towlower(y);
           });
}

std::wstring DevNodeService(const std::wstring &instanceId)
{
    DEVINST inst{};
    if (CM_Locate_DevNodeW(
            &inst, const_cast<DEVINSTID_W>(instanceId.c_str()), CM_LOCATE_DEVNODE_NORMAL) !=
        CR_SUCCESS)
    {
        return {};
    }
    wchar_t buf[256]{};
    ULONG size = sizeof(buf);
    ULONG type = 0;
    if (CM_Get_DevNode_Registry_PropertyW(inst, CM_DRP_SERVICE, &type, buf, &size, 0) != CR_SUCCESS)
    {
        return {};
    }
    return buf;
}

// The interface WinUSB registers for a radio that is a function of a composite device (the
// MediaTek RZ616's MI_00): usbhub registers GUID_DEVINTERFACE_USB_DEVICE only for the device, so
// the takeover INF names this one in DeviceInterfaceGUIDs (ApdHciBridgeMediaTek.inf, 8.26).
// {5A782440-F118-4820-96D4-3C257DF185F8}
constexpr GUID kApdBridgeInterface = {
    0x5a782440, 0xf118, 0x4820, {0x96, 0xd4, 0x3c, 0x25, 0x7d, 0xf1, 0x85, 0xf8}};

// A whole device by GUID_DEVINTERFACE_USB_DEVICE, a composite function by the bridge's GUID.
constexpr const GUID *kDeviceInterfaces[] = {&GUID_DEVINTERFACE_USB_DEVICE, &kApdBridgeInterface};

std::wstring InterfacePath(const std::wstring &instanceId, const GUID &guid)
{
    ULONG len = 0;
    if (CM_Get_Device_Interface_List_SizeW(
            &len, const_cast<LPGUID>(&guid), const_cast<DEVINSTID_W>(instanceId.c_str()),
            CM_GET_DEVICE_INTERFACE_LIST_PRESENT) != CR_SUCCESS ||
        len <= 1)
    {
        return {};
    }
    std::wstring list(len, L'\0');
    if (CM_Get_Device_Interface_ListW(
            const_cast<LPGUID>(&guid), const_cast<DEVINSTID_W>(instanceId.c_str()), list.data(),
            len, CM_GET_DEVICE_INTERFACE_LIST_PRESENT) != CR_SUCCESS)
    {
        return {};
    }
    return std::wstring(list.c_str()); // first entry of the multi-sz
}

std::wstring UsbDeviceInterfacePath(const std::wstring &instanceId)
{
    for (const auto *guid : kDeviceInterfaces) {
        if (auto path = InterfacePath(instanceId, *guid); !path.empty()) {
            return path;
        }
    }
    return {};
}

bool ReadDescriptor(WINUSB_INTERFACE_HANDLE h, UCHAR type, std::vector<uint8_t> &out, ULONG size)
{
    out.assign(size, 0);
    ULONG got = 0;
    if (!WinUsb_GetDescriptor(h, type, 0, 0, out.data(), size, &got)) {
        return false;
    }
    out.resize(got);
    return true;
}

// WinUSB's DEVICE_SPEED query reports high speed or "low speed" for both low- and full-speed
// devices, so full speed is told apart from the endpoints: low-speed devices have no bulk or
// isochronous endpoints and no interrupt packets above 8 bytes.
UsbIp::Speed InferSpeed(
    ULONG winUsbSpeed, const UsbDesc::DeviceDescriptor &dev, const UsbDesc::Configuration &cfg)
{
    if (winUsbSpeed == HighSpeed) {
        return UsbIp::Speed::High;
    }
    if (dev.maxPacketSize0 > 8) {
        return UsbIp::Speed::Full;
    }
    for (const auto &i : cfg.interfaces) {
        for (const auto &a : i.altSettings) {
            for (const auto &e : a.endpoints) {
                if (e.type != UsbDesc::TransferType::Interrupt || e.maxPacketSize > 8) {
                    return UsbIp::Speed::Full;
                }
            }
        }
    }
    return UsbIp::Speed::Low;
}

} // namespace

std::vector<std::wstring> WinUsbDevice::ListWinUsbDevices()
{
    std::vector<std::wstring> result;
    for (const auto *guid : kDeviceInterfaces) {
        HDEVINFO set =
            SetupDiGetClassDevsW(guid, nullptr, nullptr, DIGCF_PRESENT | DIGCF_DEVICEINTERFACE);
        if (set == INVALID_HANDLE_VALUE) {
            continue;
        }
        SP_DEVINFO_DATA info{sizeof(info)};
        for (DWORD i = 0; SetupDiEnumDeviceInfo(set, i, &info); ++i) {
            wchar_t id[MAX_DEVICE_ID_LEN]{};
            if (CM_Get_Device_IDW(info.DevInst, id, MAX_DEVICE_ID_LEN, 0) != CR_SUCCESS) {
                continue;
            }
            if (EqualsIgnoreCase(DevNodeService(id), L"WinUSB") &&
                std::find(result.begin(), result.end(), id) == result.end())
            {
                result.emplace_back(id);
            }
        }
        SetupDiDestroyDeviceInfoList(set);
    }
    return result;
}

bool WinUsbDevice::BoundToOtherDriver(const std::wstring &instanceId)
{
    const auto service = DevNodeService(instanceId);
    return !service.empty() && !EqualsIgnoreCase(service, L"WinUSB");
}

std::unique_ptr<WinUsbDevice> WinUsbDevice::Open(const std::wstring &instanceId, std::string &error)
{
    const auto service = DevNodeService(instanceId);
    if (service.empty()) {
        error = "device not found or not present: " + Narrow(instanceId);
        return nullptr;
    }
    if (!EqualsIgnoreCase(service, L"WinUSB")) {
        // Design D2 / risk R15: Windows Update can put a newer vendor package on the device and
        // replace the takeover. The bridge only reports it, to the app too; the user repairs it
        // (elevated) from the app, it never repairs itself.
        error = "device is bound to '" + Narrow(service) +
                "', not WinUSB; refusing to open it (if this was the takeover, another driver "
                "replaced it, e.g. through Windows Update; repair it from the app's tray menu or "
                "run Install-Takeover.ps1 again)";
        return nullptr;
    }
    const auto path = UsbDeviceInterfacePath(instanceId);
    if (path.empty()) {
        error = "no GUID_DEVINTERFACE_USB_DEVICE or bridge interface for the device";
        return nullptr;
    }

    std::unique_ptr<WinUsbDevice> dev(new WinUsbDevice());
    dev->_instanceId = instanceId;
    dev->_file = CreateFileW(
        path.c_str(), GENERIC_READ | GENERIC_WRITE, FILE_SHARE_READ | FILE_SHARE_WRITE, nullptr,
        OPEN_EXISTING, FILE_ATTRIBUTE_NORMAL | FILE_FLAG_OVERLAPPED, nullptr);
    if (dev->_file == INVALID_HANDLE_VALUE) {
        error = "CreateFile failed: " + std::to_string(GetLastError());
        return nullptr;
    }

    WINUSB_INTERFACE_HANDLE first{};
    if (!WinUsb_Initialize(dev->_file, &first)) {
        error = "WinUsb_Initialize failed: " + std::to_string(GetLastError());
        return nullptr;
    }
    auto addInterface = [&dev](WINUSB_INTERFACE_HANDLE h) {
        USB_INTERFACE_DESCRIPTOR d{};
        WinUsb_QueryInterfaceSettings(h, 0, &d);
        UCHAR alt = 0;
        WinUsb_GetCurrentAlternateSetting(h, &alt);
        dev->_interfaces.push_back({d.bInterfaceNumber, h, alt});
    };
    addInterface(first);
    for (UCHAR i = 0;; ++i) {
        WINUSB_INTERFACE_HANDLE h{};
        if (!WinUsb_GetAssociatedInterface(first, i, &h)) {
            break; // ERROR_NO_MORE_ITEMS
        }
        addInterface(h);
    }

    std::vector<uint8_t> devBytes;
    if (!ReadDescriptor(first, USB_DEVICE_DESCRIPTOR_TYPE, devBytes, 18)) {
        error = "reading the device descriptor failed: " + std::to_string(GetLastError());
        return nullptr;
    }
    const auto parsedDev = UsbDesc::ParseDeviceDescriptor(devBytes);
    if (!parsedDev) {
        error = "malformed device descriptor";
        return nullptr;
    }
    dev->_device = *parsedDev;

    std::vector<uint8_t> cfgHead;
    if (!ReadDescriptor(first, USB_CONFIGURATION_DESCRIPTOR_TYPE, cfgHead, 9) || cfgHead.size() < 9)
    {
        error = "reading the configuration descriptor failed: " + std::to_string(GetLastError());
        return nullptr;
    }
    const ULONG total = static_cast<ULONG>(cfgHead[2] | (cfgHead[3] << 8));
    std::vector<uint8_t> cfgBytes;
    if (!ReadDescriptor(first, USB_CONFIGURATION_DESCRIPTOR_TYPE, cfgBytes, total)) {
        error = "reading the full configuration failed: " + std::to_string(GetLastError());
        return nullptr;
    }
    const auto parsedCfg = UsbDesc::ParseConfiguration(cfgBytes);
    if (!parsedCfg) {
        error = "malformed configuration descriptor";
        return nullptr;
    }
    dev->_config = *parsedCfg;

    ULONG speed = 0;
    ULONG speedLen = sizeof(speed);
    WinUsb_QueryDeviceInformation(first, DEVICE_SPEED, &speedLen, &speed);
    dev->_speed = InferSpeed(speed, dev->_device, dev->_config);
    return dev;
}

WinUsbDevice::~WinUsbDevice()
{
    Close();
}

void WinUsbDevice::Close()
{
    std::lock_guard lock(_altMutex);
    // Associated handles first, the initial handle last.
    for (auto it = _interfaces.rbegin(); it != _interfaces.rend(); ++it) {
        WinUsb_Free(it->handle);
    }
    _interfaces.clear();
    if (_file != INVALID_HANDLE_VALUE) {
        CloseHandle(_file);
        _file = INVALID_HANDLE_VALUE;
    }
}

UsbIp::ExportedDevice WinUsbDevice::Describe(const std::string &busId) const
{
    UsbIp::ExportedDevice d;
    d.busId = busId;
    d.path = "/sys/devices/apd-hci-bridge/" + busId;
    d.busNum = 1;
    d.devNum = 1;
    d.speed = _speed;
    d.idVendor = _device.idVendor;
    d.idProduct = _device.idProduct;
    d.bcdDevice = _device.bcdDevice;
    d.deviceClass = _device.deviceClass;
    d.deviceSubClass = _device.deviceSubClass;
    d.deviceProtocol = _device.deviceProtocol;
    d.configurationValue = _config.configurationValue;
    d.numConfigurations = _device.numConfigurations;
    for (const auto &i : _config.interfaces) {
        if (!i.altSettings.empty()) {
            const auto &a = i.altSettings.front();
            d.interfaces.push_back({a.interfaceClass, a.interfaceSubClass, a.interfaceProtocol});
        }
    }
    return d;
}

WINUSB_INTERFACE_HANDLE WinUsbDevice::InterfaceHandle(uint8_t number) const
{
    for (const auto &i : _interfaces) {
        if (i.number == number) {
            return i.handle;
        }
    }
    return nullptr;
}

std::optional<WinUsbDevice::Pipe> WinUsbDevice::FindPipe(uint8_t address) const
{
    std::lock_guard lock(_altMutex);
    for (const auto &state : _interfaces) {
        const auto *iface = UsbDesc::FindInterface(_config, state.number);
        if (iface == nullptr) {
            continue;
        }
        const auto *alt = UsbDesc::FindAltSetting(*iface, state.currentAlt);
        if (alt == nullptr) {
            continue;
        }
        for (const auto &e : alt->endpoints) {
            if (e.address == address) {
                return Pipe{state.handle, e};
            }
        }
    }
    return std::nullopt;
}

DWORD WinUsbDevice::SetAlternateSetting(uint8_t interfaceNumber, uint8_t alternateSetting)
{
    std::lock_guard lock(_altMutex);
    for (auto &state : _interfaces) {
        if (state.number != interfaceNumber) {
            continue;
        }
        if (!WinUsb_SetCurrentAlternateSetting(state.handle, alternateSetting)) {
            return GetLastError();
        }
        state.currentAlt = alternateSetting;
        return ERROR_SUCCESS;
    }
    return ERROR_INVALID_PARAMETER;
}

void WinUsbDevice::AbortInterface(uint8_t interfaceNumber)
{
    std::lock_guard lock(_altMutex);
    for (const auto &state : _interfaces) {
        if (state.number != interfaceNumber) {
            continue;
        }
        const auto *iface = UsbDesc::FindInterface(_config, state.number);
        const auto *alt = iface ? UsbDesc::FindAltSetting(*iface, state.currentAlt) : nullptr;
        if (alt != nullptr) {
            for (const auto &e : alt->endpoints) {
                WinUsb_AbortPipe(state.handle, e.address);
            }
        }
    }
}

DWORD WinUsbDevice::ResetPipe(uint8_t address)
{
    const auto pipe = FindPipe(address);
    if (!pipe) {
        return ERROR_INVALID_PARAMETER;
    }
    return WinUsb_ResetPipe(pipe->handle, address) ? ERROR_SUCCESS : GetLastError();
}

void WinUsbDevice::AbortAll()
{
    {
        std::lock_guard lock(_altMutex);
        for (const auto &state : _interfaces) {
            const auto *iface = UsbDesc::FindInterface(_config, state.number);
            const auto *alt = iface ? UsbDesc::FindAltSetting(*iface, state.currentAlt) : nullptr;
            if (alt == nullptr) {
                continue;
            }
            for (const auto &e : alt->endpoints) {
                WinUsb_AbortPipe(state.handle, e.address);
            }
        }
    }
    // Control transfers have no pipe to abort; cancel whatever is left on the file handle.
    CancelIoEx(_file, nullptr);
}

int32_t MapWin32ErrorToErrno(DWORD error)
{
    switch (error) {
    case ERROR_SUCCESS:
        return 0;
    case ERROR_GEN_FAILURE: // WinUSB reports a STALL this way
        return UsbIp::Errno::kPipe;
    case ERROR_OPERATION_ABORTED:
        return UsbIp::Errno::kConnReset;
    case ERROR_SEM_TIMEOUT:
        return UsbIp::Errno::kTimedOut;
    case ERROR_INVALID_PARAMETER:
        return UsbIp::Errno::kInval;
    case ERROR_MORE_DATA:
        return UsbIp::Errno::kOverflow;
    case ERROR_BAD_COMMAND:
    case ERROR_DEVICE_NOT_CONNECTED:
    case ERROR_FILE_NOT_FOUND:
    case ERROR_NO_SUCH_DEVICE:
        return UsbIp::Errno::kNoDev;
    default:
        return UsbIp::Errno::kProto;
    }
}

} // namespace Bridge
