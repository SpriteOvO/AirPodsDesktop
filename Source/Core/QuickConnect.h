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
#include <memory>
#include <mutex>
#include <stop_token>
#include <thread>
#include <vector>

#include <QObject>
#include <QMetaType>
#include <QString>
#include <QTimer>

namespace Core::AudioProfiles {
struct OperationGuard;
}

namespace Core::QuickConnect {

class Controller;

enum class Outcome : uint32_t {
    Disabled,
    NoDevice,          // nothing is configured yet
    DeviceUnavailable, // configured, but it is not reporting an audio endpoint right now
    AlreadyConnected,
    RequestStarted,
    Failed,
    Connected,
    TimedOut,
    ProfileBusy
};

struct Device {
    QString id;
    QString name;
    bool connected{};
};

class Backend
{
public:
    virtual ~Backend() = default;

    virtual void SetController(Controller *controller);
    virtual std::vector<Device> ListDevices(std::stop_token stopToken) = 0;
    // Re-read the target's active audio endpoints on the worker, independently of
    // whether the driver accepted the request or delivered a notification.
    virtual bool IsConnected(const QString &id, std::stop_token stopToken);
    // Poll before each endpoint and driver request, even if the GUI is too
    // busy to deliver its timeout. Only WinRT discovery uses stop callbacks.
    class ReconnectToken
    {
    public:
        using Clock = std::chrono::steady_clock;

        ReconnectToken(std::stop_token stop, std::chrono::milliseconds timeout)
            : _stop{stop}, _deadline{Clock::now() + timeout}
        {
        }

        bool stop_requested() const noexcept
        {
            return _stop.stop_requested() || Clock::now() >= _deadline;
        }

        Clock::time_point Deadline() const noexcept
        {
            return _deadline;
        }

        Clock::time_point Until(std::chrono::milliseconds delay) const noexcept
        {
            const auto next = Clock::now() + delay;
            return next < _deadline ? next : _deadline;
        }

    private:
        std::stop_token _stop;
        Clock::time_point _deadline;
    };

    virtual bool RequestReconnect(const QString &id, ReconnectToken stopToken) = 0;

    // Called once the Controller stops caring about endpoint-state changes for the device it last
    // asked to reconnect. A backend that arms system notifications must disarm them here, otherwise
    // it keeps doing that work for every device on the machine until the process exits.
    virtual void StopObserving() {}
};

class NullBackend final : public Backend
{
public:
    std::vector<Device> ListDevices(std::stop_token) override
    {
        return {};
    }
    bool RequestReconnect(const QString &, ReconnectToken) override
    {
        return false;
    }
};

class Controller final : public QObject
{
    Q_OBJECT

public:
    // Deadline for discovery, driver calls, retries and endpoint confirmation combined.
    static constexpr std::chrono::milliseconds kDefaultResolveTimeout{10'000};
    static constexpr std::chrono::milliseconds kAutoRetryCooldown{30'000};

    // The backend is shared rather than borrowed because a reconnect request can still be inside a
    // blocking driver call when the Controller goes away; that worker is detached and keeps the
    // backend alive for as long as it needs it.
    //
    // `resolveTimeout` is a parameter so tests can drive the real timer instead of calling the
    // timeout slot by hand.
    explicit Controller(
        std::shared_ptr<Backend> backend,
        std::chrono::milliseconds resolveTimeout = kDefaultResolveTimeout,
        std::chrono::milliseconds autoRetryCooldown = kAutoRetryCooldown);
    ~Controller() override;

    void SetEnabled(bool enabled);
    bool IsEnabled() const;
    bool IsBusy() const;
    void SetAudioAutoConnectEnabled(bool enabled);
    void OnPlaybackStateChanged(bool playing);
    void SetDeviceId(QString id);
    std::vector<Device> Devices();
    void RefreshDevices();
    Outcome Request();
    Outcome RequestDevice(const QString &id);
    void SetProfileChangePending(bool pending);
    Outcome OnEndpointStateChanged(const QString &id, bool connected);
    Outcome ResolveTimedOut();

signals:
    void DevicesChanged();
    void OutcomeChanged(Core::QuickConnect::Outcome outcome, QString deviceName);

private:
    // Lets a worker post back without ever dereferencing a Controller that has started tearing
    // down. `~Controller` clears the pointer under the mutex before anything else happens, so a
    // worker either posts to a live Controller or finds nothing and gives up.
    struct Link {
        std::mutex mutex;
        Controller *controller{};
    };

    std::shared_ptr<Backend> _backend;
    std::shared_ptr<Link> _link{std::make_shared<Link>()};
    std::shared_ptr<AudioProfiles::OperationGuard> _operation;
    bool _profileChangePending{};
    bool _enabled{};
    bool _audioAutoConnectEnabled{};
    bool _playbackActive{};
    bool _automaticRequest{};
    bool _manualRequestJoined{};
    std::chrono::milliseconds _autoRetryCooldown;
    std::chrono::steady_clock::time_point _nextAutoRetry{};
    struct RequestState;
    std::shared_ptr<RequestState> _request;
    QString _deviceId;
    QString _requestName;
    std::vector<Device> _devices;
    std::atomic<bool> _deviceRefreshRunning{};
    std::jthread _deviceRefreshThread;
    std::thread _requestThread;
    QTimer _resolveTimer;

    static void
    PostToController(const std::shared_ptr<Link> &link, std::function<void(Controller &)> work);

    QString DeviceNameFor(const QString &id) const;
    Outcome Request(bool automatic, const QString &id, bool explicitDevice = false);
    Outcome Complete();
    void EmitOutcome(Outcome outcome, const QString &deviceName);
};

} // namespace Core::QuickConnect

Q_DECLARE_METATYPE(Core::QuickConnect::Outcome)
