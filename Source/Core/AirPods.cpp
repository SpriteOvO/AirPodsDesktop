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

#include "AirPods.h"

#include <algorithm>
#include <utility>

#include "GlobalMedia.h"
#include "../Error.h"
#include "../Helper.h"
#include "../Logger.h"

namespace Core::AirPods {

QString Details::ResolveDisplayName(QString deviceName, Model model)
{
    deviceName.remove(" - Find My");

    const bool isDefaultModelName =
        (model == Model::AirPods_Max_USB_C && deviceName == "AirPods Max") ||
        (model == Model::AirPods_5 && deviceName == "AirPods");
    return deviceName.isEmpty() || isDefaultModelName ? Helper::ToString(model) : deviceName;
}

std::optional<bool> Details::EarDetectionTracker::Update(const State &state)
{
    const bool bothInEar = state.pods.left.isInEar && state.pods.right.isInEar;
    const bool changed = _lastBothInEar.has_value() && _lastBothInEar != bothInEar;
    _lastBothInEar = bothInEar;
    return changed ? std::optional{bothInEar} : std::nullopt;
}

void Details::EarDetectionTracker::Reset()
{
    _lastBothInEar.reset();
}

Manager::Manager(QObject *parent) : QObject{parent}
{
    _stateMgr.SetOnDiscardState([this] {
        _lidTracker.OnLost(Details::LidTracker::Clock::now());
        QMetaObject::invokeMethod(
            this,
            [this] {
                {
                    std::lock_guard<std::mutex> lock{_mutex};
                    _lastAdvertisedState.reset();
                }
                emit Disconnected();
            },
            Qt::QueuedConnection);
    });

    _adWatcher.CbReceived() += [this](auto &&...args) {
        std::lock_guard<std::mutex> lock{_mutex};
        OnAdvertisementReceived(std::forward<decltype(args)>(args)...);
    };

    _adWatcher.CbStateChanged() += [this](auto &&...args) {
        std::lock_guard<std::mutex> lock{_mutex};
        OnAdvWatcherStateChanged(std::forward<decltype(args)>(args)...);
    };

    _aapClient = std::make_unique<Aap::Client>(
        [this](Aap::Pipe::Status status) { OnAapStatus(status); },
        [this](std::vector<uint8_t> sdu) { OnAapPacket(std::move(sdu)); });
}

Manager::~Manager()
{
    StopScanner();

    _deviceLookupThread.request_stop();
    if (_deviceLookupThread.joinable()) {
        _deviceLookupThread.join();
    }
}

void Manager::StartScanner()
{
    {
        std::lock_guard<std::mutex> lock{_mutex};
        if (!_boundDevice.has_value() || !_deviceConnected) {
            LOG(Info, "Skip Bluetooth AdvWatcher start because the bound device is disconnected.");
            return;
        }
        if (_scannerWanted) {
            return;
        }
        _scannerWanted = true;
    }

    if (!_adWatcher.Start()) {
        std::lock_guard<std::mutex> lock{_mutex};
        _scannerWanted = false;
        LOG(Warn, "Bluetooth AdvWatcher start failed.");
    }
    else {
        LOG(Info, "Bluetooth AdvWatcher start succeeded.");
    }
}

void Manager::StopScanner()
{
    {
        std::lock_guard<std::mutex> lock{_mutex};
        if (!_scannerWanted) {
            return;
        }
        _scannerWanted = false;
    }

    if (!_adWatcher.Stop()) {
        LOG(Warn, "AsyncScanner::Stop() failed.");
    }
    else {
        LOG(Info, "AsyncScanner::Stop() succeeded.");
    }
}

void Manager::OnRssiMinChanged(int16_t rssiMin)
{
    std::lock_guard<std::mutex> lock{_mutex};
    _stateMgr.OnRssiMinChanged(rssiMin);
}

void Manager::OnAutomaticEarDetectionChanged(bool enable)
{
    std::lock_guard<std::mutex> lock{_mutex};
    _automaticEarDetection = enable;
}

void Manager::OnBoundDeviceAddressChanged(uint64_t address)
{
    _deviceLookupThread.request_stop();
    if (_deviceLookupThread.joinable()) {
        _deviceLookupThread.join();
    }

    std::lock_guard<std::mutex> lock{_mutex};

    _requestedDeviceAddress = address;
    _boundDevice.reset();
    _boundModel = Model::Unknown;
    _deviceConnected = false;
    _lastAdvertisedState.reset();
    _stateMgr.Disconnect();
    _lidTracker.Reset();
    _earDetection.Reset();
    emit DeviceConnectionChanged(false);
    QMetaObject::invokeMethod(this, [this] { StopScanner(); }, Qt::QueuedConnection);

    if (address == 0) {
        LOG(Info, "Unbind device.");
        return;
    }

    LOG(Info, "Bind a new device.");

    _deviceLookupThread = std::jthread{[this, address](std::stop_token stopToken) {
        OS::Windows::Winrt::Initialize();
        auto device = Bluetooth::DeviceManager::FindDevice(address);
        if (stopToken.stop_requested()) {
            return;
        }

        QMetaObject::invokeMethod(
            this,
            [this, address, device = std::move(device)]() mutable {
                CompleteBoundDeviceLookup(address, std::move(device));
            },
            Qt::QueuedConnection);
    }};
}

void Manager::CompleteBoundDeviceLookup(uint64_t address, std::optional<Bluetooth::Device> device)
{
    std::lock_guard<std::mutex> lock{_mutex};

    if (address != _requestedDeviceAddress) {
        LOG(Info, "Ignore a stale bound-device lookup result.");
        return;
    }

    if (!device.has_value()) {
        LOG(Warn, "The bound device address is no longer available.");
        emit BoundDeviceUnavailable();
        return;
    }

    _boundDevice = std::move(device);
    _boundModel = AppleCP::AirPods::GetModel(_boundDevice->GetProductId());

    _deviceName = QString::fromStdString([&] {
        auto name = _boundDevice->GetName();
        return name.find("Bluetooth") != std::string::npos ? std::string{} : name;
    }());

    _boundDevice->CbConnectionStatusChanged() += [this](auto &&...args) {
        std::lock_guard<std::mutex> lock{_mutex};
        OnBoundDeviceConnectionStateChanged(std::forward<decltype(args)>(args)...);
    };

    OnBoundDeviceConnectionStateChanged(_boundDevice->GetConnectionState());
}

void Manager::OnBoundDeviceConnectionStateChanged(Bluetooth::DeviceState state)
{
    const bool oldDeviceConnected = _deviceConnected;
    bool newDeviceConnected = state == Bluetooth::DeviceState::Connected;
    bool doDisconnect = oldDeviceConnected && !newDeviceConnected;
    _deviceConnected = newDeviceConnected;
    emit DeviceConnectionChanged(newDeviceConnected);

    QMetaObject::invokeMethod(
        this,
        [this, newDeviceConnected] {
            if (newDeviceConnected) {
                StartScanner();
            }
            else {
                StopScanner();
            }
        },
        Qt::QueuedConnection);

    if (doDisconnect) {
        _lastAdvertisedState.reset();
        _stateMgr.Disconnect();
        // The AirPods drop the Bluetooth connection when the lid closes, and the scanner stops
        // before the closed lid is advertised. Forget the last lid state so that the next
        // opening always shows the popup.
        _lidTracker.Reset();
        _earDetection.Reset();
    }

    LOG(Info, "The device we bound is updated. current: {}, new: {}", oldDeviceConnected,
        newDeviceConnected);
}

void Manager::OnStateChanged(Details::StateManager::UpdateEvent updateEvent)
{
    const auto &oldState = updateEvent.oldState;
    auto &newState = updateEvent.newState;

    newState.displayName = Details::ResolveDisplayName(_deviceName, newState.model);

    _lastAdvertisedState = newState;
    emit StateUpdated(WithAap(newState));

    using Lid = Details::LidTracker::Lid;
    const auto lidOf = [](const State &state) {
        if (!state.caseBox.isBothPodsInCase) {
            return Lid::Unobservable;
        }
        return state.caseBox.isLidOpened ? Lid::Opened : Lid::Closed;
    };
    std::optional<Lid> oldLid;
    if (oldState.has_value()) {
        oldLid = lidOf(*oldState);
    }
    const auto lidOpened =
        _lidTracker.Update(oldLid, lidOf(newState), Details::LidTracker::Clock::now());
    if (lidOpened.has_value()) {
        OnLidOpened(*lidOpened);
    }

    // Compared against the tracker rather than `oldState`: `StateManager` drops its cached state
    // when the device is lost, and the next update would otherwise start over without a baseline.
    if (auto changed = _earDetection.Update(newState)) {
        OnBothInEar(*changed);
    }
}

void Manager::SetListeningMode(Aap::ListeningMode mode)
{
    LOG(Info, "AAP: set listening mode {}.", static_cast<int>(mode));
    for (const auto &sdu : Aap::EncodeSetListeningMode(mode)) {
        _aapClient->Send(sdu);
    }
}

void Manager::RepairAapBridge()
{
    if (_aapRepairing.exchange(true)) {
        return;
    }
    LOG(Info, "AAP: repairing the bridge's takeover.");
    _aapRepairThread = std::jthread{[this] {
        const auto result = Aap::RunRepair();
        _aapRepairing = false;
        emit AapRepairFinished(result);
    }};
}

void Manager::OnAapStatus(Aap::Pipe::Status status)
{
    const bool taken = status.radio == Aap::Pipe::RadioState::OtherDriver;
    bool takenChanged = false;
    {
        std::lock_guard<std::mutex> lock{_mutex};
        if (taken != _aapRadioTaken) {
            _aapRadioTaken = taken;
            takenChanged = true;
            LOG(Info, "AAP: the bridge's radio is {}.",
                taken ? "bound to another driver" : "no longer bound to another driver");
        }
        if (status.channelUp != _aap.channelUp) {
            LOG(Info, "AAP: channel {}.", status.channelUp ? "up" : "down");
            _aap = AapView{.channelUp = status.channelUp};
            ReemitWithAapLocked();
        }
    }
    if (takenChanged) {
        emit AapRadioTakenChanged(taken);
    }
}

void Manager::OnAapPacket(std::vector<uint8_t> sdu)
{
    const auto packet = Aap::Parse(sdu);
    if (!packet.has_value()) {
        return;
    }
    std::lock_guard<std::mutex> lock{_mutex};
    if (!_aap.channelUp) {
        return;
    }
    if (const auto *battery = std::get_if<Aap::BatteryReport>(&*packet)) {
        _aap.battery = *battery;
    }
    else if (const auto *setting = std::get_if<Aap::ControlSetting>(&*packet)) {
        const auto mode = Aap::ListeningModeOf(*setting);
        if (!mode.has_value()) {
            return;
        }
        _aap.listeningMode = mode;
    }
    ReemitWithAapLocked();
}

State Manager::WithAap(State state) const
{
    if (!_aap.channelUp) {
        return state;
    }
    // AAP reports exact percentages; the advertisement rounds to tens.
    const auto apply = [](Details::BasicState &target,
                          const std::optional<Aap::ComponentBattery> &c) {
        if (c.has_value()) {
            target.battery = c->level;
            target.isCharging = c->charging;
        }
    };
    if (_aap.battery.has_value() && !HasSingleBattery(state.model)) {
        apply(state.pods.left, _aap.battery->left);
        apply(state.pods.right, _aap.battery->right);
        apply(state.caseBox, _aap.battery->caseBox);
    }
    state.listeningMode = _aap.listeningMode;
    return state;
}

void Manager::ReemitWithAapLocked()
{
    if (_lastAdvertisedState.has_value()) {
        emit StateUpdated(WithAap(*_lastAdvertisedState));
    }
}

void Manager::OnLidOpened(bool opened)
{
    emit LidToggled(opened);
}

void Manager::OnBothInEar(bool isBothInEar)
{
    if (!_automaticEarDetection) {
        LOG(Info, "automatic_ear_detection: Do nothing because it is disabled. ({})", isBothInEar);
        return;
    }

    LOG(Info, "automatic_ear_detection: bothInEar changed to {}", isBothInEar);

    if (isBothInEar) {
        GlobalMedia::Play();
    }
    else {
        GlobalMedia::Pause();
    }
}

bool Manager::OnAdvertisementReceived(const Bluetooth::AdvertisementWatcher::ReceivedData &data)
{
    if (!Details::Advertisement::IsDesiredAdv(data)) {
        return false;
    }

    Details::Advertisement adv{data};

    if (!_deviceConnected) {
        LOG(Info, "AirPods advertisement received, but device disconnected.");
        return false;
    }

    if (_boundModel != Model::Unknown && adv.GetAdvState().model != _boundModel) {
        LOG(Trace, "Ignore advertisement for a model other than the bound device.");
        return false;
    }

    LOG(Trace, "AirPods advertisement received. Data: {}, Address Hash: {}, RSSI: {}",
        Helper::ToString(adv.GetDesensitizedData()), Helper::Hash(data.address), data.rssi);

    auto optUpdateEvent = _stateMgr.OnAdvReceived(std::move(adv));
    if (optUpdateEvent.has_value()) {
        OnStateChanged(std::move(optUpdateEvent.value()));
    }
    return true;
}

void Manager::OnAdvWatcherStateChanged(
    Bluetooth::AdvertisementWatcher::State state, const std::optional<std::string> &optError)
{
    switch (state) {
    case Bluetooth::AdvertisementWatcher::State::Started:
        emit ScannerAvailabilityChanged(true);
        LOG(Info, "Bluetooth AdvWatcher started.");
        break;

    case Bluetooth::AdvertisementWatcher::State::Stopped:
        if (_scannerWanted) {
            emit ScannerAvailabilityChanged(false);
            LOG(Warn, "Bluetooth AdvWatcher stopped. Error: '{}'.", optError.value_or("nullopt"));
        }
        else {
            LOG(Info, "Bluetooth AdvWatcher stopped intentionally.");
        }
        break;

    default:
        FatalError("Unhandled adv watcher state: '{}'", Helper::ToUnderlying(state));
    }
}

std::vector<Bluetooth::Device> GetDevices()
{
    std::vector<Bluetooth::Device> devices =
        Bluetooth::DeviceManager::GetDevicesByState(Bluetooth::DeviceState::Paired);

    LOG(Info, "Paired devices count: {}", devices.size());

    devices.erase(
        std::remove_if(
            devices.begin(), devices.end(),
            [](const auto &device) {
                const auto vendorId = device.GetVendorId();
                const auto productId = device.GetProductId();
                const auto doErase = vendorId != AppleCP::VendorId ||
                                     AppleCP::AirPods::GetModel(productId) == Model::Unknown;

                LOG(Trace, "Device VendorId: '{}', ProductId: '{}', doErase: {}", vendorId,
                    productId, doErase);
                return doErase;
            }),
        devices.end());

    LOG(Info, "AirPods devices count: {} (filtered)", devices.size());
    return devices;
}

} // namespace Core::AirPods
