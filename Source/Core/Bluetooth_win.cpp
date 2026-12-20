//
// AirPodsDesktop - AirPods Desktop User Experience Enhancement Program.
// Copyright (C) 2021-2022 SpriteOvO
//
// This program is free software: you can redistribute it and/or modify
// it under the terms of the GNU General Public License as published by
// the Free Software Foundation, either version 3 of the License, or
// (at your option) any later version.
//
// This program is distributed in the hope that it will be useful,
// but WITHOUT ANY WARRANTY; without even the implied warranty of
// MERCHANTABILITY or FITNESS FOR A PARTICULAR PURPOSE.  See the
// GNU General Public License for more details.
//
// You should have received a copy of the GNU General Public License
// along with this program.  If not, see <https://www.gnu.org/licenses/>.
//

#include "Bluetooth_win.h"

#include <functional>
#include <thread>

#include "../Logger.h"
#include "AppleCP.h"
#include "Debug.h"
#include "OS/Windows.h"

namespace Core::Bluetooth {

using namespace WinrtFoundation;
using namespace WinrtBluetooth;
using namespace WinrtBluetoothAdv;
using namespace WinrtDevicesEnumeration;

using namespace Core::Debug;

//////////////////////////////////////////////////
// Device
//

Device::Device(BluetoothDevice device) : _device{std::move(device)}
{
    RegisterHandlers();
}

Device::Device(const Device &rhs)
{
    CopyFrom(rhs);
}

Device::Device(Device &&rhs) noexcept
{
    MoveFrom(std::move(rhs));
}

Device::~Device()
{
    UnregisterHandlers();
}

Device &Device::operator=(const Device &rhs)
{
    CopyFrom(rhs);
    return *this;
}

Device &Device::operator=(Device &&rhs) noexcept
{
    MoveFrom(std::move(rhs));
    return *this;
}

uint64_t Device::GetAddress() const
{
    return _device->BluetoothAddress();
}

std::string Device::GetName() const
{
    return winrt::to_string(_device->Name());
}

uint16_t Device::GetVendorId() const
{
    return GetProperty<uint16_t>(kPropertyBluetoothVendorId, 0);
}

uint16_t Device::GetProductId() const
{
    return GetProperty<uint16_t>(kPropertyBluetoothProductId, 0);
}

DeviceState Device::GetConnectionState() const
{
    return _device->ConnectionStatus() == BluetoothConnectionStatus::Connected
               ? DeviceState::Connected
               : DeviceState::Disconnected;
}

winrt::hstring Device::GetAepId() const
{
    return GetProperty<winrt::hstring>(kPropertyAepContainerId, {});
}

void Device::RegisterHandlers()
{
    UnregisterHandlers();

    _tokenConnectionStatusChanged = _device->ConnectionStatusChanged(
        [this](const BluetoothDevice &sender, IInspectable) { OnConnectionStatusChanged(sender); });

    _tokenNameChanged = _device->NameChanged(
        [this](const BluetoothDevice &sender, IInspectable) { OnNameChanged(sender); });
}

void Device::UnregisterHandlers()
{
    if (_tokenConnectionStatusChanged) {
        _device->ConnectionStatusChanged(_tokenConnectionStatusChanged);
        _tokenConnectionStatusChanged = {};
    }

    if (_tokenNameChanged) {
        _device->NameChanged(_tokenNameChanged);
        _tokenNameChanged = {};
    }
}

void Device::CopyFrom(const Device &rhs)
{
    _device = rhs._device;
    _info = rhs._info;
    RegisterHandlers();
}

void Device::MoveFrom(Device &&rhs) noexcept
{
    rhs.UnregisterHandlers();
    _device = std::move(rhs._device);
    _info = std::move(rhs._info);
    RegisterHandlers();
}

const std::optional<DeviceInformation> &Device::GetInfo() const
{
    if (_info.has_value()) {
        return _info;
    }

    // The blocking `get()` runs on a dedicated thread rather than the caller's. `GetProductId()`
    // and `GetVendorId()` are reached from the GUI thread - `CompleteBoundDeviceLookup` arrives
    // there by queued connection, and `MainWindow::ShowDeviceSelector` runs there outright - and
    // QApplication puts that thread in an STA, where blocking on a WinRT async asserts in debug
    // and can deadlock in release because the completion has to marshal back into the blocked
    // apartment.
    std::thread{[this]() {
        OS::Windows::Winrt::Initialize();
        try {
            // clang-format off
            _info = DeviceInformation::CreateFromIdAsync(
                _device->DeviceInformation().Id(),
                {
                    kPropertyBluetoothProductId, // uint16
                    kPropertyBluetoothVendorId,  // uint16
                    kPropertyAepContainerId,     // hstring
                }
            ).get();
            // clang-format on
        }
        catch (const OS::Windows::Winrt::Exception &ex) {
            LOG(Warn, "DeviceInformation::CreateFromIdAsync() failed. {}", Helper::ToString(ex));
        }
    }}.join();

    return _info;
}

void Device::OnConnectionStatusChanged(const BluetoothDevice &sender)
{
    CbConnectionStatusChanged().Invoke(GetConnectionState());
}

void Device::OnNameChanged(const BluetoothDevice &sender)
{
    CbNameChanged().Invoke(GetName());
}

//////////////////////////////////////////////////
// DevicesManager
//

namespace Details {
class DeviceManager final : public Helper::Singleton<DeviceManager>,
                            Details::DeviceManagerAbstract<Device>
{
protected:
    DeviceManager() = default;
    friend Helper::Singleton<DeviceManager>;

public:
    std::vector<Device> GetDevicesByState(DeviceState state) const override
    {
        std::vector<Device> result;

        try {
            winrt::hstring aqsString;

            switch (state) {
            case Core::Bluetooth::DeviceState::Paired:
                aqsString = BluetoothDevice::GetDeviceSelectorFromPairingState(true);
                break;
            case Core::Bluetooth::DeviceState::Disconnected:
                aqsString = BluetoothDevice::GetDeviceSelectorFromConnectionStatus(
                    BluetoothConnectionStatus::Disconnected);
                break;
            case Core::Bluetooth::DeviceState::Connected:
                aqsString = BluetoothDevice::GetDeviceSelectorFromConnectionStatus(
                    BluetoothConnectionStatus::Connected);
                break;
            default:
                APD_ASSERT(false);
                break;
            }

            auto collection =
                WinrtDevicesEnumeration::DeviceInformation::FindAllAsync(aqsString).get();

            result.reserve(collection.Size());

            for (uint32_t i = 0; i < collection.Size(); ++i) {
                const auto &deviceInfo = collection.GetAt(i);

                try {
                    auto device = BluetoothDevice::FromIdAsync(deviceInfo.Id()).get();
                    if (!device) {
                        LOG(Warn, "BluetoothDevice::FromIdAsync() returned no device.");
                        continue;
                    }
                    result.emplace_back(std::move(device));
                }
                catch (const OS::Windows::Winrt::Exception &ex) {
                    LOG(Warn, "BluetoothDevice::FromIdAsync() failed. {}", Helper::ToString(ex));
                }
            }

            return result;
        }
        catch (const OS::Windows::Winrt::Exception &ex) {
            LOG(Warn, "Bluetooth device enumeration failed. {}", Helper::ToString(ex));
            return result;
        }
    }

    std::optional<Device> FindDevice(uint64_t address) const override
    {
        auto devices = GetDevicesByState(Bluetooth::DeviceState::Paired);
        for (const auto &device : devices) {
            if (device.GetAddress() == address) {
                (void)device.GetProductId();
                return device;
            }
        }
        return std::nullopt;
    }
};
} // namespace Details

namespace DeviceManager {

std::vector<Device> GetDevicesByState(DeviceState state)
{
    return Details::DeviceManager::GetInstance().GetDevicesByState(state);
}

std::optional<Device> FindDevice(uint64_t address)
{
    return Details::DeviceManager::GetInstance().FindDevice(address);
}
} // namespace DeviceManager

//////////////////////////////////////////////////
// AdvertisementWatcher
//

AdvertisementWatcher::AdvertisementWatcher()
{
    _handlerGuard->owner = this;

    const auto guarded = [this](auto method) {
        return [guard = _handlerGuard, method](const auto &, const auto &args) {
            std::shared_lock<std::shared_mutex> lock{guard->mutex};
            if (guard->owner != nullptr) {
                std::invoke(method, *guard->owner, args);
            }
        };
    };
    _tokenReceived = _bleWatcher.Received(guarded(&AdvertisementWatcher::OnReceived));
    _tokenStopped = _bleWatcher.Stopped(guarded(&AdvertisementWatcher::OnStopped));
}

AdvertisementWatcher::~AdvertisementWatcher()
{
    try {
        _bleWatcher.Received(_tokenReceived);
        _bleWatcher.Stopped(_tokenStopped);
    }
    catch (const OS::Windows::Winrt::Exception &ex) {
        LOG(Warn, "Revoke adv watcher handlers exception: {}", Helper::ToString(ex));
    }

    // Also wakes a handler that waits to restart the watcher.
    Stop();

    std::unique_lock<std::shared_mutex> lock{_handlerGuard->mutex};
    _handlerGuard->owner = nullptr;
}

bool AdvertisementWatcher::Start()
{
    _stop = false;
    return StartWatcher();
}

bool AdvertisementWatcher::StartWatcher()
{
    try {
        _lastStartTime = std::chrono::steady_clock::now();

        std::lock_guard<std::mutex> lock{_mutex};
        _bleWatcher.Start();
        LOG(Info, "Bluetooth AdvWatcher start succeeded.");
        CbStateChanged().Invoke(State::Started, std::nullopt);
        return true;
    }
    catch (const OS::Windows::Winrt::Exception &ex) {
        LOG(Warn, "Start adv watcher exception: {}", Helper::ToString(ex));
        return false;
    }
}

bool AdvertisementWatcher::Stop()
{
    try {
        {
            std::lock_guard<std::mutex> lock{_conVarMutex};
            _stop = true;
        }
        _stopConVar.notify_all();

        std::lock_guard<std::mutex> lock{_mutex};
        _bleWatcher.Stop();
        LOG(Info, "Bluetooth AdvWatcher stop succeeded.");
        return true;
    }
    catch (const OS::Windows::Winrt::Exception &ex) {
        LOG(Warn, "Stop adv watcher exception: {}", Helper::ToString(ex));
        return false;
    }
}

void AdvertisementWatcher::OnReceived(const BluetoothLEAdvertisementReceivedEventArgs &args)
{
    ReceivedData receivedData;

    receivedData.rssi = args.RawSignalStrengthInDBm();
    receivedData.timestamp = args.Timestamp();
    receivedData.address = args.BluetoothAddress();

    const auto &manufacturerDataArray = args.Advertisement().ManufacturerData();
    for (uint32_t i = 0; i < manufacturerDataArray.Size(); ++i) {
        const auto &manufacturerData = manufacturerDataArray.GetAt(i);
        const auto companyId = manufacturerData.CompanyId();

#if defined APD_DEBUG
        auto overrideAdv = DebugConfig::GetInstance().GetOverrideAdv();
        if (overrideAdv.has_value()) {
            LOG(Trace, "Adv override: {}", Helper::ToString(overrideAdv.value()));
            receivedData.manufacturerDataMap.insert_or_assign(
                AppleCP::VendorId, std::move(overrideAdv.value()));
            break;
        }
#endif

        if (companyId != AppleCP::VendorId) {
            continue;
        }

        const auto &data = manufacturerData.Data();

        receivedData.manufacturerDataMap.try_emplace(
            companyId, data.data(), data.data() + data.Length());
    }

    if (receivedData.manufacturerDataMap.empty()) {
        return;
    }

    std::lock_guard<std::mutex> lock{_mutex};
    CbReceived().Invoke(receivedData);
}

void AdvertisementWatcher::OnStopped(const BluetoothLEAdvertisementWatcherStoppedEventArgs &args)
{
    static std::unordered_map<BluetoothError, std::string> errorReasons = {
        {BluetoothError::Success, "Success"},
        {BluetoothError::RadioNotAvailable, "RadioNotAvailable"},
        {BluetoothError::ResourceInUse, "ResourceInUse"},
        {BluetoothError::DeviceNotConnected, "DeviceNotConnected"},
        {BluetoothError::OtherError, "OtherError"},
        {BluetoothError::DisabledByPolicy, "DisabledByPolicy"},
        {BluetoothError::NotSupported, "NotSupported"},
        {BluetoothError::DisabledByUser, "DisabledByUser"},
        {BluetoothError::ConsentRequired, "ConsentRequired"},
        {BluetoothError::TransportNotSupported, "TransportNotSupported"},
    };

    std::unique_lock<std::mutex> lock{_mutex};
    auto status = _bleWatcher.Status();
    lock.unlock();

    auto errorCode = args.Error();
    std::optional<std::string> optError;

    if (errorCode == BluetoothError::Success &&
        status != BluetoothLEAdvertisementWatcherStatus::Aborted)
    {
        optError = std::nullopt;
    }
    else {
        std::string info;

        if (status == BluetoothLEAdvertisementWatcherStatus::Aborted) {
            info = "Aborted";
        }
        else {
            auto reasonIter = errorReasons.find(errorCode);
            if (reasonIter != errorReasons.end()) {
                info = (*reasonIter).second;
            }
            else {
                info = "Unknown error (" + std::to_string((uint32_t)errorCode) + ")";
            }
        }
        optError = std::move(info);
    }

    CbStateChanged().Invoke(State::Stopped, optError);

    do {
        std::unique_lock<std::mutex> lock{_conVarMutex};
        const auto retryTime = _lastStartTime.load() + kRetryInterval;
        if (_stopConVar.wait_until(lock, retryTime, [this] { return _stop.load(); })) {
            return;
        }
    } while (!StartWatcher());
}
} // namespace Core::Bluetooth
