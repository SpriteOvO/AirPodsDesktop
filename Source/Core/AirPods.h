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

#pragma once

#include <atomic>
#include <chrono>
#include <cstdint>
#include <functional>
#include <limits>
#include <memory>
#include <mutex>
#include <optional>
#include <thread>
#include <utility>
#include <vector>

#include <QObject>

#include "Bluetooth.h"
#include "AppleCP.h"
#include "Aap.h"
#include "AapClient.h"
#include "../Helper.h"

namespace Core::AirPods {

//
// Structures
//

namespace Details {

struct BasicState {
    Battery battery;
    bool isCharging{false};

    bool operator==(const BasicState &rhs) const = default;
};
} // namespace Details

struct PodState : Details::BasicState {
    bool isInEar{false};
    // The advertisement only says "both in case"; a pod that charges while the other does not
    // is the one still sitting in the case (see `Advertisement`).
    bool isInCase{false};

    bool operator==(const PodState &rhs) const = default;
};

struct CaseState : Details::BasicState {
    bool isBothPodsInCase{false};
    bool isLidOpened{false};

    bool operator==(const CaseState &rhs) const = default;
};

struct PodsState {
    PodState left, right;

    bool operator==(const PodsState &rhs) const = default;
};

struct State {
    Model model{Model::Unknown};
    AppleCP::Color color{AppleCP::Color::White};
    PodsState pods;
    CaseState caseBox;
    QString displayName;
    // Known only while the route C bridge has an AAP channel to the AirPods, and each only once
    // they reported it; empty otherwise (the advertisement carries none of them).
    Aap::Controls controls;
    // The AirPods' own device information over AAP (route C): their name as they keep it, model
    // number and firmware version. Empty without the bridge.
    std::optional<Aap::DeviceInfo> deviceInfo;
    // Whether `controls` can be read and changed now, and why not: surfaces explain a missing
    // setting with it instead of hiding the setting.
    Aap::Availability aap{Aap::Availability::NoBridge};

    bool operator==(const State &rhs) const = default;
};

// The listening modes a model physically has, in the order every surface shows them (Off,
// Noise cancellation, Transparency, Adaptive). Empty for models without noise control: their
// surfaces show no noise control at all, which is not a missing capability (critique F3).
// `reported` is kept even if the table lacks it, so a firmware that adds a mode still shows.
std::vector<Aap::ListeningMode>
SupportedListeningModes(Model model, std::optional<Aap::ListeningMode> reported = std::nullopt);

//
// Classes
//

namespace Details {

QString ResolveDisplayName(QString deviceName, Model model);

class Advertisement
{
public:
    using AddressType = decltype(Bluetooth::AdvertisementWatcher::ReceivedData::address);
    using TimestampType = decltype(Bluetooth::AdvertisementWatcher::ReceivedData::timestamp);

    struct AdvState : AirPods::State {
        Side side;
    };

    static bool IsDesiredAdv(const Bluetooth::AdvertisementWatcher::ReceivedData &data);

    Advertisement(const Bluetooth::AdvertisementWatcher::ReceivedData &data);

    int16_t GetRssi() const;
    const TimestampType &GetTimestamp() const;
    AddressType GetAddress() const;
    std::vector<uint8_t> GetDesensitizedData() const;
    const AdvState &GetAdvState() const;

private:
    Bluetooth::AdvertisementWatcher::ReceivedData _data;
    AppleCP::AirPods _protocol;
    AdvState _state;

    const std::vector<uint8_t> &GetMfrData() const;
};

// AirPods use Random Non-resolvable device addresses for privacy reasons. This means we
// can't "Remember" the user's AirPods by any device property. Here we track our desired
// devices in some non-elegant ways, but obviously it is sometimes unreliable.
//
class StateManager
{
public:
    struct UpdateEvent {
        std::optional<State> oldState;
        State newState;
    };

    // How long a side may stay silent before its cached advertisement is dropped, and how long
    // the whole device may stay silent before it is reported lost. Tests shorten them.
    struct Intervals {
        std::chrono::milliseconds lost{std::chrono::seconds{10}};
        std::chrono::milliseconds stateReset{std::chrono::seconds{10}};
    };

    explicit StateManager(Intervals intervals = {});
    ~StateManager();

    void SetOnDiscardState(std::function<void()> callback);
    std::optional<State> GetCurrentState() const;

    std::optional<UpdateEvent> OnAdvReceived(Advertisement adv);
    void Disconnect();

    void OnRssiMinChanged(int16_t rssiMin);

private:
    using Clock = std::chrono::steady_clock;
    using Timestamp = std::chrono::time_point<Clock>;

    mutable std::mutex _mutex;

    std::function<void()> _onDiscardState;
    Helper::Timer _lostTimer;
    Helper::Sides<Helper::Timer> _stateResetTimer;
    Helper::Sides<std::optional<std::pair<Advertisement, Timestamp>>> _adv;
    // Outlives `_adv`: a side that goes quiet loses its cached advertisement after
    // `Intervals::stateReset`, but its address stays valid until the device disconnects.
    Helper::Sides<std::optional<Advertisement::AddressType>> _knownAddress;
    std::optional<State> _cachedState;
    int16_t _rssiMin{std::numeric_limits<int16_t>::max()};

    bool IsPossibleDesiredAdv(const Advertisement &adv) const;
    bool IsKnownAddress(Advertisement::AddressType address) const;
    void UpdateAdv(Advertisement adv);
    std::optional<UpdateEvent> UpdateState();
    std::function<void()> ResetAll();

    std::function<void()> DoLost();
    void DoStateReset(Side side);
};

// Decides whether the case lid opened or closed between two states.
//
// StateManager drops its state after 10 seconds without advertisements, and that also happens
// while the lid stays open. The first state after such a gap has no previous state to compare
// with, so it used to count as a fresh "lid opened" every time and reopened the popup (#233).
// Remembering the last lid state for a while after the device is lost tells those gaps apart
// from a real opening. It is reset when the Bluetooth connection drops or another device is
// bound, because the lid can close without being advertised then.
//
// The lid is only advertised while both pods sit in the case. Taking the pods out is neither an
// opening nor a closing, so the popup that came up for an opened case stays while they come out.
//
class LidTracker
{
public:
    using Clock = std::chrono::steady_clock;
    using Timestamp = std::chrono::time_point<Clock>;

    enum class Lid : uint8_t {
        Opened,
        Closed,
        Unobservable, // At least one pod is out of the case.
    };

    // How long the last seen lid state is trusted after the device was lost.
    static constexpr std::chrono::seconds kMemory{60};

    // Returns true when the lid was seen opening, false when it was seen closing, and nothing
    // otherwise. `oldLid` is empty for the first state after the device was lost or bound.
    std::optional<bool> Update(std::optional<Lid> oldLid, Lid newLid, Timestamp now);
    void OnLost(Timestamp now);
    void Reset();

private:
    mutable std::mutex _mutex;
    std::optional<Lid> _lastLid;
    std::optional<Timestamp> _lostAt;
};

// Remembers the last "both pods in ear" value across state updates so that a transition is still
// detected after `StateManager` has dropped and re-created its cached state (issue #86).
//
class EarDetectionTracker
{
public:
    std::optional<bool> Update(const State &state);
    void Reset();

private:
    std::optional<bool> _lastBothInEar;
};
} // namespace Details

class Manager : public QObject
{
    Q_OBJECT

public:
    explicit Manager(QObject *parent = nullptr);
    ~Manager();

    void StartScanner();
    void StopScanner();

    void OnRssiMinChanged(int16_t rssiMin);
    void OnAutomaticEarDetectionChanged(bool enable);
    void OnBoundDeviceAddressChanged(uint64_t address);

    // Through the route C bridge's AAP channel; ignored when there is none.
    void SetListeningMode(Aap::ListeningMode mode);
    // Runs the bridge's takeover repair elevated, on a thread of its own; AapRepairFinished
    // reports the result. Ignored while a repair is running.
    void RepairAapBridge();
    void SetConversationAwareness(bool enabled);
    void SetPersonalizedVolume(bool enabled);
    void SetPressAndHoldModes(uint8_t modeBits); // Aap::ModeBit() bits, at least two
    void SetOneBudNoiseCancellation(bool enabled);
    void SetAdaptiveStrength(uint8_t level); // 0-100
    void SetSleepDetection(bool enabled);
    void SetPressAndHoldDuration(uint8_t duration); // 0 default, 1 shorter, 2 shortest
    void SetToneVolume(uint8_t level);              // 0-100

private:
    // What the AAP channel adds to the advertised state (route C, Docs/Research/AapAccess.md).
    struct AapView {
        bool channelUp{false};
        std::optional<Aap::BatteryReport> battery;
        Aap::Controls controls;
        std::optional<Aap::EarState> ear;
        std::optional<Aap::PrimaryPod> primary;
        std::optional<Aap::DeviceInfo> info;
        // The press-and-hold modes the app last set, for AirPods that never report them.
        std::optional<uint8_t> savedPressAndHold;
    };

    std::mutex _mutex;
    Details::StateManager _stateMgr;
    Details::LidTracker _lidTracker;
    Details::EarDetectionTracker _earDetection;
    std::optional<Bluetooth::Device> _boundDevice;
    // Counts bindings; a device's callback carries the value it was registered under.
    uint64_t _boundDeviceGeneration{0};
    QString _deviceName;
    Model _boundModel{Model::Unknown};
    bool _deviceConnected{false};
    bool _scannerWanted{false};
    bool _automaticEarDetection{false};
    uint64_t _requestedDeviceAddress{0};
    std::jthread _deviceLookupThread;
    // The last advertised state as emitted, before the AAP overlay, so an AAP update can be
    // re-emitted on top of it. Empty while the device is lost or disconnected.
    std::optional<State> _lastAdvertisedState;
    AapView _aap;
    bool _aapRadioTaken{false};
    Aap::Availability _aapAvailability{Aap::Availability::NoBridge};
    std::atomic<bool> _aapRepairing{false};
    std::jthread _aapRepairThread;

    // Destroyed before the members above: its thread's callbacks reach them and `_mutex`.
    std::unique_ptr<Aap::Client> _aapClient;

    // Declared last so that it is destroyed first: its destructor stops the watcher and waits
    // for in-flight callbacks, which reach `_stateMgr` and `_mutex` above.
    Bluetooth::AdvertisementWatcher _adWatcher;

    void CompleteBoundDeviceLookup(uint64_t address, std::optional<Bluetooth::Device> device);
    void OnBoundDeviceConnectionStateChanged(Bluetooth::DeviceState state);
    void OnStateChanged(Details::StateManager::UpdateEvent updateEvent);
    void OnLidOpened(bool opened);
    void OnBothInEar(bool isBothInEar);
    bool OnAdvertisementReceived(const Bluetooth::AdvertisementWatcher::ReceivedData &data);
    void OnAdvWatcherStateChanged(
        Bluetooth::AdvertisementWatcher::State state, const std::optional<std::string> &optError);
    void OnAapStatus(Aap::Pipe::Status status);
    void OnAapPacket(std::vector<uint8_t> sdu);
    // Caller holds `_mutex`.
    State WithAap(State state) const;
    // Caller holds `_mutex`. Emits the last advertised state with the AAP overlay and runs ear
    // detection on it: AAP reports a pod leaving the ear sooner than the advertisement.
    void ReemitWithAapLocked();
    void SendAap(std::span<const uint8_t> sdu);
    // Sends a 0x0009 setting the AirPods may not echo, and records it in the AAP view. Not for
    // the listening mode: that one is echoed, and an Off the AirPods refuse must not show as set.
    void SendAndRecordSetting(const std::vector<uint8_t> &sdu);

Q_SIGNALS:
    void StateUpdated(const Core::AirPods::State &newState);
    void BoundDeviceUnavailable();
    void Disconnected();
    void LidToggled(bool opened);
    void ScannerAvailabilityChanged(bool available);
    void DeviceConnectionChanged(bool connected);
    // The bound AirPods' display name, known before they advertise; empty when none is bound.
    void BoundDeviceNameChanged(const QString &name);
    // The route C bridge reports that another driver took its radio (or no longer does).
    // Whether the AirPods' own settings can be used now, and why not (Aap::Availability). Also
    // emitted while no AirPods are seen, so surfaces can explain before the first state.
    void AapAvailabilityChanged(Core::Aap::Availability availability);
    void AapRepairFinished(Core::Aap::RepairResult result);
};

std::vector<Core::Bluetooth::Device> GetDevices();

} // namespace Core::AirPods
