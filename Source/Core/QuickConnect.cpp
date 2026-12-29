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

#include "QuickConnect.h"

#include <algorithm>
#include <condition_variable>
#include <optional>
#include <utility>

#include <QMetaObject>

#include "../Assert.h"
#ifdef Q_OS_WIN
    #include "AudioProfiles.h"
#endif

namespace Core::QuickConnect {
namespace {

QString NormalizeId(QString id)
{
    id = id.trimmed();
    if (id.startsWith('{') && id.endsWith('}')) {
        id = id.mid(1, id.size() - 2);
    }
    return id.toLower();
}

// Cancel may block inside a WinRT callback. The cancellation task owns only
// the stop state. Qt must not wait for it when the application shuts down.
void CancelBackend(std::stop_source source)
{
    std::thread{[source = std::move(source)]() mutable { source.request_stop(); }}.detach();
}

} // namespace

struct Controller::RequestState {
    RequestState(const QString &id, std::chrono::milliseconds timeout)
        : key{NormalizeId(id)}, reconnect{workerStop.get_token(), timeout}
    {
    }

    const QString key;
    std::stop_source workerStop; // local waits and synchronous endpoint stop checks
    const Backend::ReconnectToken reconnect;
    std::stop_source backendStop;

    void Cancel()
    {
        workerStop.request_stop();
        CancelBackend(backendStop);
    }

    std::mutex mutex;
    std::condition_variable_any changed;
    uint64_t revision{};

    struct Completion {
        Outcome outcome;
        QString name;
        Backend::ReconnectToken::Clock::time_point finishedAt;
    };
    std::optional<Completion> completion;

    // The timer and the queued completion can arrive in either order after a
    // GUI stall. Publish the decision before cleanup, using the worker's clock.
    void RecordCompletion(Outcome outcome, const QString &name)
    {
        std::lock_guard lock{mutex};
        completion = Completion{outcome, name, Backend::ReconnectToken::Clock::now()};
    }

    std::optional<Completion> TimelyCompletion()
    {
        std::lock_guard lock{mutex};
        if (completion && completion->finishedAt < reconnect.Deadline()) {
            return completion;
        }
        return std::nullopt;
    }

    void Notify()
    {
        {
            std::lock_guard lock{mutex};
            ++revision;
        }
        changed.notify_all();
    }

    // The callback reports one endpoint, not the whole headset. Treat it as a
    // wakeup only. Also recheck periodically in case Windows replaces an endpoint.
    bool Confirm(Backend &backend, const QString &id, bool accepted)
    {
        const auto stop = workerStop.get_token();
        std::unique_lock lock{mutex};
        // Allow closely spaced activate/deactivate callbacks to settle before the first read.
        changed.wait_until(
            lock, stop, reconnect.Until(std::chrono::milliseconds{35}), [] { return false; });
        while (!reconnect.stop_requested()) {
            const auto snapshot = revision;
            lock.unlock();
            const bool active = backend.IsConnected(id, backendStop.get_token());
            lock.lock();
            if (revision != snapshot) {
                continue;
            }
            if (active || !accepted) {
                return active;
            }
            changed.wait_until(lock, stop, reconnect.Until(std::chrono::milliseconds{750}), [&] {
                return revision != snapshot;
            });
        }
        return false;
    }
};

bool Backend::IsConnected(const QString &id, std::stop_token stopToken)
{
    const auto key = NormalizeId(id);
    for (const auto &device : ListDevices(stopToken)) {
        if (device.connected && NormalizeId(device.id) == key) {
            return true;
        }
    }
    return false;
}

void Backend::SetController(Controller *controller)
{
    Q_UNUSED(controller)
}

Controller::Controller(
    std::shared_ptr<Backend> backend, std::chrono::milliseconds resolveTimeout,
    std::chrono::milliseconds autoRetryCooldown)
    : QObject{nullptr}, _backend{std::move(backend)}, _autoRetryCooldown{autoRetryCooldown}
{
    APD_ASSERT(_backend != nullptr);

    _link->controller = this;
    _backend->SetController(this);

    _resolveTimer.setSingleShot(true);
    _resolveTimer.setTimerType(Qt::PreciseTimer);
    _resolveTimer.setInterval(resolveTimeout);
    QObject::connect(&_resolveTimer, &QTimer::timeout, this, &Controller::ResolveTimedOut);
}

Controller::~Controller()
{
    // Detach the workers from this object first, so anything still running posts nowhere.
    {
        std::lock_guard<std::mutex> lock{_link->mutex};
        _link->controller = nullptr;
    }

    if (_request) {
        _request->Cancel();
    }
    if (_deviceRefreshThread.joinable()) {
        // Refresh also uses WinRT enumeration. It holds the backend and uses the
        // same invalidated link as reconnect, so it can finish after teardown.
        if (_deviceRefreshRunning) {
            CancelBackend(_deviceRefreshThread.get_stop_source());
        }
        _deviceRefreshThread.detach();
    }

    // The reconnect worker can be inside a blocking KsProperty call that has no cancellation point,
    // and the driver decides when that returns. Joining it here would freeze the GUI thread on
    // quit, so let it finish on its own; it holds a shared reference to the backend and posts
    // through `_link`, so it cannot outlive anything it touches.
    if (_requestThread.joinable()) {
        _requestThread.detach();
    }

    _backend->SetController(nullptr);
}

void Controller::PostToController(
    const std::shared_ptr<Link> &link, std::function<void(Controller &)> work)
{
    std::lock_guard<std::mutex> lock{link->mutex};
    if (link->controller == nullptr) {
        return;
    }

    QMetaObject::invokeMethod(
        link->controller,
        [controller = link->controller, work = std::move(work)]() { work(*controller); },
        Qt::QueuedConnection);
}

void Controller::SetEnabled(bool enabled)
{
    _enabled = enabled;
}

bool Controller::IsEnabled() const
{
    return _enabled;
}

void Controller::SetAudioAutoConnectEnabled(bool enabled)
{
    _audioAutoConnectEnabled = enabled;
    if (!enabled) {
        _playbackActive = false;
    }
}

bool Controller::IsBusy() const
{
    return _profileChangePending || _request != nullptr;
}

void Controller::OnPlaybackStateChanged(bool playing)
{
    const bool started = playing && !_playbackActive;
    _playbackActive = playing;
    if (!started || !_audioAutoConnectEnabled || _deviceId.isEmpty() || IsBusy() ||
        std::chrono::steady_clock::now() < _nextAutoRetry)
    {
        return;
    }
    Request(true, _deviceId);
}

void Controller::SetDeviceId(QString id)
{
    _deviceId = std::move(id);
}

std::vector<Device> Controller::Devices()
{
    return _devices;
}

QString Controller::DeviceNameFor(const QString &id) const
{
    const auto iter = std::find_if(_devices.begin(), _devices.end(), [&](const Device &device) {
        return NormalizeId(device.id) == NormalizeId(id);
    });
    return iter != _devices.end() ? iter->name : QString{};
}

void Controller::RefreshDevices()
{
    if (_deviceRefreshRunning.exchange(true)) {
        return;
    }

    if (_deviceRefreshThread.joinable()) {
        _deviceRefreshThread.join();
    }

    _deviceRefreshThread =
        std::jthread{[backend = _backend, link = _link](std::stop_token stopToken) {
            auto devices = backend->ListDevices(stopToken);
            if (stopToken.stop_requested()) {
                return;
            }

            PostToController(link, [devices = std::move(devices)](Controller &self) mutable {
                self._devices = std::move(devices);
                self._deviceRefreshRunning = false;
                emit self.DevicesChanged();
            });
        }};
}

Outcome Controller::Request()
{
    return Request(false, _deviceId);
}

Outcome Controller::RequestDevice(const QString &id)
{
    return Request(false, id, true);
}

void Controller::SetProfileChangePending(bool pending)
{
    _profileChangePending = pending;
}

Outcome Controller::Request(bool automatic, const QString &id, bool explicitDevice)
{
    if (_profileChangePending) {
        return Outcome::RequestStarted;
    }
    if (!automatic && IsBusy()) {
        _manualRequestJoined = true;
    }
    // A click while work is already under way always answers with the same outcome, whether that
    // work is the enumeration/reconnect round trip or the wait for the endpoint to come up. The
    // caller decides how loudly to report it.
    if (_request) {
        EmitOutcome(Outcome::RequestStarted, _requestName);
        return Outcome::RequestStarted;
    }

    if (!automatic && !explicitDevice && !_enabled) {
        EmitOutcome(Outcome::Disabled, {});
        return Outcome::Disabled;
    }

    if (id.isEmpty()) {
        EmitOutcome(Outcome::NoDevice, {});
        return Outcome::NoDevice;
    }

#ifdef Q_OS_WIN
    // The tray may have timed out waiting while the elevated helper is still running.
    // Reserve the operation before launching any manual or playback-driven request.
    _operation = AudioProfiles::TryBeginOperation();
    if (!_operation) {
        if (!automatic) {
            EmitOutcome(Outcome::ProfileBusy, {});
        }
        return Outcome::ProfileBusy;
    }
#endif

    _automaticRequest = automatic;
    _manualRequestJoined = !automatic;
    _request =
        std::make_shared<RequestState>(id, std::chrono::milliseconds{_resolveTimer.interval()});
    _requestName = DeviceNameFor(id);
    _resolveTimer.start();

    _requestThread =
        std::thread{[backend = _backend, link = _link, request = _request, requestedDeviceId = id,
                     explicitDevice, operation = _operation]() mutable {
            const auto &stopToken = request->reconnect;
            const auto backendToken = request->backendStop.get_token();
            const auto &key = request->key;
            const auto findDevice = [&]() -> std::optional<Device> {
                if (stopToken.stop_requested()) {
                    return std::nullopt;
                }
                const auto devices = backend->ListDevices(backendToken);
                if (stopToken.stop_requested()) {
                    return std::nullopt;
                }
                for (const auto &device : devices) {
                    if (NormalizeId(device.id) == key) {
                        return device;
                    }
                }
                return std::nullopt;
            };
            const auto pollAgain = [&]() -> std::optional<Device> {
                std::this_thread::sleep_until(stopToken.Until(std::chrono::milliseconds{300}));
                return stopToken.stop_requested() ? std::nullopt : findDevice();
            };

            // Discovery and driver readiness have separate budgets. Even an endpoint
            // that appears on the final poll gets all three connection attempts.
            auto device = findDevice();
            for (int i = 0; explicitDevice && !device && i < 10 && !stopToken.stop_requested(); ++i)
            {
                device = pollAgain();
            }
            auto outcome = Outcome::DeviceUnavailable;
            QString deviceName;
            if (device) {
                deviceName = device->name;
                PostToController(link, [request, deviceName](Controller &self) {
                    if (self._request == request) {
                        self._requestName = deviceName;
                    }
                });
                const int attempts = explicitDevice ? 3 : 1;
                for (int i = 0; i < attempts && !stopToken.stop_requested(); ++i) {
                    if (i != 0) {
                        device = pollAgain();
                        if (!device || stopToken.stop_requested()) {
                            continue;
                        }
                    }
                    // Enumeration can report an endpoint that has already dropped.
                    // Treat that snapshot as a hint on both discovery and retries.
                    if (device->connected && request->Confirm(*backend, requestedDeviceId, false)) {
                        outcome = i == 0 ? Outcome::AlreadyConnected : Outcome::Connected;
                        break;
                    }
                    if (stopToken.stop_requested()) {
                        break;
                    }
                    // Never queue the endpoint stop signal behind WinRT cancellation.
                    // A running driver call can finish, but the next endpoint must stop.
                    if (backend->RequestReconnect(requestedDeviceId, stopToken)) {
                        outcome = Outcome::RequestStarted;
                        break;
                    }
                    outcome = Outcome::Failed;
                }
            }

            const bool accepted = outcome == Outcome::RequestStarted;
            if (accepted && !stopToken.stop_requested()) {
                PostToController(link, [request, deviceName](Controller &self) {
                    if (self._request == request && !request->reconnect.stop_requested()) {
                        self.EmitOutcome(Outcome::RequestStarted, deviceName);
                    }
                });
            }

            if (accepted || outcome == Outcome::Failed) {
                const bool active = request->Confirm(*backend, requestedDeviceId, accepted);
                outcome = active ? Outcome::Connected : Outcome::Failed;
            }
            request->RecordCompletion(outcome, deviceName);
            if (accepted) {
                backend->StopObserving();
            }

            // Keep the reservation through uncancellable calls, even past the GUI
            // deadline. The controller holds its own copy until normal completion.
            operation.reset();
            if (!stopToken.stop_requested()) {
                PostToController(link, [request](Controller &self) {
                    if (self._request == request) {
                        self.Complete();
                    }
                });
            }
        }};

    return Outcome::RequestStarted;
}

Outcome Controller::OnEndpointStateChanged(const QString &id, bool connected)
{
    if (!_request) {
        return connected ? Outcome::Connected : Outcome::RequestStarted;
    }
    if (_request->key == NormalizeId(id)) {
        _request->Notify();
    }
    return Outcome::RequestStarted;
}

Outcome Controller::ResolveTimedOut()
{
    return _request ? Complete() : Outcome::TimedOut;
}

Outcome Controller::Complete()
{
    _resolveTimer.stop();
    const auto request = std::exchange(_request, {});
    const auto completion = request->TimelyCompletion();
    const auto outcome = completion ? completion->outcome : Outcome::TimedOut;
    auto deviceName = std::exchange(_requestName, QString{});
    if (completion && !completion->name.isEmpty()) {
        deviceName = completion->name;
    }
    if (outcome == Outcome::TimedOut) {
        request->Cancel();
    }
    // A blocked driver must not hold up the GUI or a subsequent request. Any
    // queued completions carry the old request identity and will be discarded.
    if (_requestThread.joinable()) {
        _requestThread.detach();
    }
    EmitOutcome(outcome, deviceName);
    return outcome;
}

void Controller::EmitOutcome(Outcome outcome, const QString &deviceName)
{
    // An automatic check of an already connected device must not open the battery window.
    const bool silent =
        _automaticRequest && !_manualRequestJoined && outcome == Outcome::AlreadyConnected;
    if (_automaticRequest && (outcome == Outcome::Failed || outcome == Outcome::TimedOut ||
                              outcome == Outcome::DeviceUnavailable))
    {
        _nextAutoRetry = std::chrono::steady_clock::now() + _autoRetryCooldown;
    }
    if (outcome != Outcome::RequestStarted) {
        _operation.reset();
        _automaticRequest = false;
    }
    if (silent) {
        return;
    }
    emit OutcomeChanged(outcome, deviceName);
}

} // namespace Core::QuickConnect
