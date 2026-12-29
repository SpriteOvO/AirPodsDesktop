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

#include <QtTest>

#include <algorithm>
#include <atomic>
#include <chrono>
#include <future>
#include <cmath>
#include <memory>
#include <mutex>

#include <QDataStream>
#include <QFile>
#include <QProcess>
#include <QScopeGuard>
#include <QProcessEnvironment>
#include <QTemporaryDir>
#include <QThreadPool>

#include "Source/Core/QuickConnect.h"
#ifdef Q_OS_WIN
#include "Source/Core/AudioProfiles.h"
#endif
#include "Source/Core/PlaybackMonitor.h"
#include "Source/Gui/TrayActivation.h"

using namespace std::chrono_literals;

namespace {

using Core::QuickConnect::Controller;
using Core::QuickConnect::Device;
using Core::QuickConnect::Outcome;

// Short enough to keep the suite fast, long enough that a queued completion always lands first.
constexpr auto kTestResolveTimeout = 250ms;

class FakeBackend final : public Core::QuickConnect::Backend
{
public:
    std::vector<Device> devices{{"{A}", "AirPods", false}};
    Controller *controller{};
    std::atomic<int> listCalls{};
    std::atomic<int> reconnectCalls{};
    std::atomic<int> setControllerCalls{};
    std::atomic<int> stopObservingCalls{};
    std::atomic<bool> active{};
    bool IsConnected(const QString &id, std::stop_token) override
    {
        return id == "{A}" && active.load();
    }

    void SetController(Controller *value) override
    {
        controller = value;
        ++setControllerCalls;
    }

    std::vector<Device> ListDevices(std::stop_token) override
    {
        ++listCalls;
        return devices;
    }

    bool RequestReconnect(const QString &id, ReconnectToken) override
    {
        ++reconnectCalls;
        return id == "{A}";
    }

    void StopObserving() override
    {
        ++stopObservingCalls;
    }
};

// Blocks inside ListDevices until released, so a test can prove the GUI thread was never in there.
class BlockingBackend final : public Core::QuickConnect::Backend
{
public:
    std::promise<void> entered;
    bool connected{};

    std::vector<Device> ListDevices(std::stop_token stopToken) override
    {
        std::stop_callback cancel{stopToken, [this] { Unblock(); }};
        entered.set_value();
        _release.wait();
        return {{"{A}", "AirPods", connected}};
    }

    bool RequestReconnect(const QString &, ReconnectToken) override
    {
        return false;
    }

    bool IsConnected(const QString &, std::stop_token) override { return connected; }

    void Unblock()
    {
        std::call_once(_releaseOnce, [this] { _releasePromise.set_value(); });
    }

private:
    std::promise<void> _releasePromise;
    std::shared_future<void> _release{_releasePromise.get_future()};
    std::once_flag _releaseOnce;
};

class BackendUnblockGuard final
{
public:
    explicit BackendUnblockGuard(std::shared_ptr<BlockingBackend> backend)
        : _backend{std::move(backend)}
    {
    }
    ~BackendUnblockGuard()
    {
        _backend->Unblock();
    }

private:
    std::shared_ptr<BlockingBackend> _backend;
};

} // namespace

class QuickConnectTests : public QObject
{
    Q_OBJECT

private slots:
    void initTestCase();

    void profileActionTargetsOnlyExplicitDevice()
    {
        auto backend = std::make_shared<FakeBackend>();
        Controller controller{backend, 2s};
        controller.SetDeviceId("{B}");
        controller.SetEnabled(false);
        controller.SetAudioAutoConnectEnabled(true);
        controller.SetProfileChangePending(true);
        QVERIFY(controller.IsBusy());
        controller.OnPlaybackStateChanged(true);
        controller.Request();
        QCOMPARE(backend->listCalls.load(), 0);
        controller.SetProfileChangePending(false);
        QSignalSpy outcomes{&controller, &Controller::OutcomeChanged};
        QCOMPARE(controller.RequestDevice("{A}"), Outcome::RequestStarted);
        QTRY_COMPARE(outcomes.size(), 1);
        QCOMPARE(outcomes.front().at(0).value<Outcome>(), Outcome::RequestStarted);
        backend->active = true;
        controller.OnEndpointStateChanged("{A}", true);
        QTRY_VERIFY(!controller.IsBusy());
        QCOMPARE(outcomes.last().at(0).value<Outcome>(), Outcome::Connected);
        QVERIFY(!controller.IsBusy());
        QCOMPARE(controller.Request(), Outcome::Disabled);
        controller.SetEnabled(true);
        controller.Request();
        QTRY_VERIFY(!controller.IsBusy());
        QCOMPARE(backend->reconnectCalls.load(), 1);
    }

#ifdef Q_OS_WIN
    void timedOutHelperBlocksAllReconnectPaths()
    {
        auto backend = std::make_shared<FakeBackend>();
        Controller controller{backend, 2s};
        controller.SetEnabled(true);
        controller.SetDeviceId("{A}");
        controller.SetAudioAutoConnectEnabled(true);
        controller.SetProfileChangePending(true);
        auto helper = Core::AudioProfiles::TryBeginOperation();
        QVERIFY(helper);
        controller.SetProfileChangePending(false); // tray timed out, helper still running
        QSignalSpy outcomes{&controller, &Controller::OutcomeChanged};
        controller.OnPlaybackStateChanged(true);
        QCOMPARE(outcomes.count(), 0);
        QCOMPARE(controller.Request(), Outcome::ProfileBusy);
        QCOMPARE(controller.RequestDevice("{A}"), Outcome::ProfileBusy);
        QCOMPARE(outcomes.count(), 2);
        QCOMPARE(backend->listCalls.load(), 0);
        QCOMPARE(backend->reconnectCalls.load(), 0);
        QVERIFY(!controller.IsBusy());

        helper.reset();
        controller.OnPlaybackStateChanged(false);
        controller.OnPlaybackStateChanged(true);
        QTRY_COMPARE(outcomes.count(), 3);
        QCOMPARE(outcomes.last().at(0).value<Outcome>(), Outcome::RequestStarted);
        QCOMPARE(backend->reconnectCalls.load(), 1);
        QVERIFY(!Core::AudioProfiles::TryBeginOperation());
        backend->active = true;
        controller.OnEndpointStateChanged("{A}", true);
        QTRY_VERIFY(!controller.IsBusy());
        QVERIFY(Core::AudioProfiles::TryBeginOperation());
    }
#endif

    void explicitConnectWaitsForReenabledEndpoints_data()
    {
        QTest::addColumn<int>("firstPoll");
        QTest::addColumn<int>("rejections");
        QTest::newRow("appears-ready") << 2 << 0;
        QTest::newRow("driver-still-starting") << 2 << 2;
        QTest::newRow("driver-never-ready") << 2 << 3;
        QTest::newRow("last-poll-third-attempt") << 11 << 2;
    }

    void explicitConnectWaitsForReenabledEndpoints()
    {
        class DelayedBackend final : public Core::QuickConnect::Backend
        {
        public:
            std::atomic<bool> active{};
            bool IsConnected(const QString &id, std::stop_token) override
            {
                return id == "{A}" && active.load();
            }
            int firstPoll{};
            int rejectCount{};
            std::atomic<int> polls{};
            std::atomic<int> requests{};
            std::vector<Device> ListDevices(std::stop_token) override
            {
                if (++polls < firstPoll) {
                    return {{"{B}", "Other", false}};
                }
                return {{"{A}", "AirPods", false}};
            }
            bool RequestReconnect(const QString &id, ReconnectToken) override
            {
                return ++requests > rejectCount && id == "{A}";
            }
        };
        QFETCH(int, firstPoll);
        QFETCH(int, rejections);
        auto backend = std::make_shared<DelayedBackend>();
        backend->firstPoll = firstPoll;
        backend->rejectCount = rejections;
        Controller controller{backend, 8s};
        QSignalSpy outcomes{&controller, &Controller::OutcomeChanged};
        QCOMPARE(controller.RequestDevice("{A}"), Outcome::RequestStarted);
        QTRY_COMPARE_WITH_TIMEOUT(outcomes.size(), 1, 8'000);
        const int attempts = std::min(rejections + 1, 3);
        QCOMPARE(backend->requests.load(), attempts);
        QCOMPARE(backend->polls.load(), firstPoll + attempts - 1);
        if (rejections == 3) {
            QCOMPARE(outcomes.front().at(0).value<Outcome>(), Outcome::Failed);
        }
        else {
            QCOMPARE(outcomes.front().at(0).value<Outcome>(), Outcome::RequestStarted);
            controller.OnEndpointStateChanged("{B}", true);
            QVERIFY(controller.IsBusy());
            backend->active = true;
            controller.OnEndpointStateChanged("{A}", true);
            QTRY_VERIFY(!controller.IsBusy());
            QCOMPARE(outcomes.size(), 2);
            QCOMPARE(outcomes.last().at(0).value<Outcome>(), Outcome::Connected);
        }
        QVERIFY(!controller.IsBusy());
    }

    void listedConnectionsRequireLiveConfirmation_data()
    {
        QTest::addColumn<int>("listedOn");
        QTest::addColumn<bool>("stillActive");
        QTest::newRow("stale-initial") << 1 << false;
        QTest::newRow("stale-retry") << 2 << false;
        QTest::newRow("confirmed-retry") << 2 << true;
    }

    void listedConnectionsRequireLiveConfirmation()
    {
        QFETCH(int, listedOn);
        QFETCH(bool, stillActive);
        class SnapshotBackend final : public Core::QuickConnect::Backend
        {
        public:
            int listedOn{};
            bool stillActive{};
            std::atomic<int> scans{}, checks{}, calls{};
            std::vector<Device> ListDevices(std::stop_token) override
            {
                return {{"{A}", "Mock", ++scans == listedOn}, {"{B}", "Other", true}};
            }
            bool IsConnected(const QString &id, std::stop_token) override
            {
                ++checks;
                return id == "{A}" && stillActive;
            }
            bool RequestReconnect(const QString &, ReconnectToken) override
            {
                ++calls;
                return false;
            }
        };
        auto backend = std::make_shared<SnapshotBackend>();
        backend->listedOn = listedOn;
        backend->stillActive = stillActive;
        Controller controller{backend, 3s};
        QSignalSpy outcomes{&controller, &Controller::OutcomeChanged};
        controller.RequestDevice("{A}");
        QTRY_COMPARE(outcomes.count(), 1);
        QCOMPARE(
            outcomes.first().at(0).value<Outcome>(),
            stillActive ? Outcome::Connected : Outcome::Failed);
        QCOMPARE(backend->calls.load(), stillActive ? 1 : 3);
        QCOMPARE(backend->checks.load(), stillActive ? 1 : 2);
        QVERIFY(!controller.IsBusy());
    }

    void timelyResultAfterGuiStall_data()
    {
        QTest::addColumn<bool>("timerFirst");
        QTest::addColumn<Outcome>("expected");
        QTest::newRow("connected-event") << false << Outcome::Connected;
        QTest::newRow("connected-timer") << true << Outcome::Connected;
        QTest::newRow("already-connected-event") << false << Outcome::AlreadyConnected;
        QTest::newRow("already-connected-timer") << true << Outcome::AlreadyConnected;
        QTest::newRow("failed-event") << false << Outcome::Failed;
        QTest::newRow("failed-timer") << true << Outcome::Failed;
    }

    void timelyResultAfterGuiStall()
    {
        QFETCH(bool, timerFirst);
        QFETCH(Outcome, expected);
        class PromptBackend final : public Core::QuickConnect::Backend
        {
        public:
            Outcome result{};
            std::atomic<int> reads{}, calls{};
            std::promise<void> finished;

            std::vector<Device> ListDevices(std::stop_token) override
            {
                if (++reads == 1) {
                    finished.set_value_at_thread_exit();
                }
                return {{"{A}", "Mock", result == Outcome::AlreadyConnected}};
            }
            bool RequestReconnect(const QString &, ReconnectToken) override
            {
                ++calls;
                return result == Outcome::Connected;
            }
            bool IsConnected(const QString &, std::stop_token) override
            {
                return result != Outcome::Failed;
            }
        };
        auto backend = std::make_shared<PromptBackend>();
        backend->result = expected;
        Controller controller{backend, kTestResolveTimeout};
        controller.SetDeviceId("{A}");
        controller.SetEnabled(true);
        controller.SetAudioAutoConnectEnabled(true);
        QSignalSpy outcomes{&controller, &Controller::OutcomeChanged};
        const bool automatic = expected == Outcome::AlreadyConnected;
        const auto deadline = std::chrono::steady_clock::now() + kTestResolveTimeout;
        if (automatic) {
            controller.OnPlaybackStateChanged(true);
        }
        else if (expected == Outcome::Connected) {
            controller.RequestDevice("{A}");
        }
        else {
            controller.Request();
        }
        // Verify worker completion before the deadline without processing GUI events.
        QVERIFY(backend->finished.get_future().wait_until(deadline) == std::future_status::ready);
        std::this_thread::sleep_until(deadline + 75ms);
        if (timerFirst) {
            QCOMPARE(controller.ResolveTimedOut(), expected);
        }
        QCoreApplication::sendPostedEvents(&controller, QEvent::MetaCall);
        QVERIFY(!controller.IsBusy());
        QCoreApplication::processEvents();
        QCOMPARE(outcomes.count(), automatic ? 0 : 1);
        if (automatic) {
            // A silent success must not put the next playback into failure cooldown.
            controller.OnPlaybackStateChanged(false);
            controller.OnPlaybackStateChanged(true);
            QTRY_COMPARE(backend->reads.load(), 2);
            QTRY_VERIFY(!controller.IsBusy());
            QCOMPARE(backend->calls.load(), 0);
            QVERIFY(outcomes.isEmpty());
        }
        else {
            QCOMPARE(outcomes.first().at(0).value<Outcome>(), expected);
            QCOMPARE(outcomes.first().at(1).toString(), QString{"Mock"});
            QCOMPARE(backend->calls.load(), 1);
        }
    }

    void deadlineWhileGuiBlocked_data()
    {
        QTest::addColumn<QString>("stage");
        QTest::newRow("discovery") << QStringLiteral("discovery");
        QTest::newRow("between-endpoints") << QStringLiteral("endpoints");
        QTest::newRow("retry") << QStringLiteral("retry");
        QTest::newRow("late-confirmation") << QStringLiteral("confirmation");
    }

    void deadlineWhileGuiBlocked()
    {
        QFETCH(QString, stage);
        class DelayedBackend final : public Core::QuickConnect::Backend
        {
        public:
            QString stage;
            std::promise<void> entered, resume, finished;
            std::atomic<int> lists{}, calls{};

            void Block()
            {
                entered.set_value();
                resume.get_future().wait_for(3s);
            }

            std::vector<Device> ListDevices(std::stop_token) override
            {
                if (++lists == 1) {
                    finished.set_value_at_thread_exit();
                    if (stage == "discovery") {
                        Block();
                    }
                }
                return {{"{A}", "Mock", false}};
            }

            bool RequestReconnect(const QString &, ReconnectToken stop) override
            {
                if (++calls == 1 && stage == "endpoints") {
                    Block();
                    if (!stop.stop_requested()) {
                        ++calls;
                    }
                }
                if (stage == "retry") {
                    if (calls == 1) {
                        entered.set_value();
                    }
                    return false;
                }
                return true;
            }

            bool IsConnected(const QString &, std::stop_token) override
            {
                if (stage == "confirmation") {
                    Block();
                }
                return true;
            }
        };
        auto backend = std::make_shared<DelayedBackend>();
        backend->stage = stage;
        Controller controller{backend, kTestResolveTimeout};
        QSignalSpy outcomes{&controller, &Controller::OutcomeChanged};
        controller.RequestDevice("{A}");
        // Do not pump Qt events until the worker exits. In particular, the GUI
        // timer cannot rescue a missing deadline check on the worker.
        QVERIFY(backend->entered.get_future().wait_for(1s) == std::future_status::ready);
        std::this_thread::sleep_for(kTestResolveTimeout + 50ms);
        backend->resume.set_value();
        QVERIFY(backend->finished.get_future().wait_for(1s) == std::future_status::ready);
        QCOMPARE(backend->lists.load(), 1);
        QCOMPARE(backend->calls.load(), stage == "discovery" ? 0 : 1);
        // Deliver any stale progress or success before Qt delivers the timer.
        QCoreApplication::sendPostedEvents(&controller, QEvent::MetaCall);
        QVERIFY(outcomes.isEmpty());
        QTRY_COMPARE(outcomes.count(), 1);
        QCOMPARE(outcomes.first().at(0).value<Outcome>(), Outcome::TimedOut);
        QVERIFY(!controller.IsBusy());
    }

    void endpointStopsEvenWithSaturatedQtPool()
    {
        // Occupy the only Qt pool thread until after the backend has tried to
        // advance to its second endpoint. Never rely on the order of two timers.
        auto *pool = QThreadPool::globalInstance();
        const int previousLimit = pool->maxThreadCount();
        pool->setMaxThreadCount(1);
        auto release = std::make_shared<std::promise<void>>();
        auto entered = std::make_shared<std::promise<void>>();
        auto cleanup = qScopeGuard([&] {
            release->set_value();
            pool->setMaxThreadCount(previousLimit);
        });
        pool->start([release, entered] {
            entered->set_value();
            release->get_future().wait_for(5s);
        });
        QVERIFY(entered->get_future().wait_for(1s) == std::future_status::ready);

        class MultiEndpointBackend final : public Core::QuickConnect::Backend
        {
        public:
            std::promise<ReconnectToken> first;
            std::promise<void> proceed;
            std::atomic<int> calls{};
            std::atomic<bool> returned{};
            std::vector<Device> ListDevices(std::stop_token) override
            {
                return {{"{A}", "Mock", false}};
            }
            bool RequestReconnect(const QString &, ReconnectToken stop) override
            {
                ++calls;
                first.set_value(stop);
                proceed.get_future().wait_for(3s);
                if (!stop.stop_requested()) {
                    ++calls;
                }
                returned = true;
                return false;
            }
        };
        auto backend = std::make_shared<MultiEndpointBackend>();
        Controller controller{backend, 3s};
        QSignalSpy outcomes{&controller, &Controller::OutcomeChanged};
        auto first = backend->first.get_future();
        controller.RequestDevice("{A}");
        QVERIFY(first.wait_for(1s) == std::future_status::ready);
        const auto token = first.get();
        QCOMPARE(controller.ResolveTimedOut(), Outcome::TimedOut);
        const bool stoppedAtDeadline = token.stop_requested();
        backend->proceed.set_value();
        QTRY_VERIFY(backend->returned.load());
        QVERIFY(stoppedAtDeadline);
        QCOMPARE(backend->calls.load(), 1);
        QCOMPARE(outcomes.count(), 1);
        QCOMPARE(outcomes.first().at(0).value<Outcome>(), Outcome::TimedOut);
#ifdef Q_OS_WIN
        QTRY_VERIFY(Core::AudioProfiles::TryBeginOperation());
#endif
    }

    void slowCancellationKeepsGuiResponsive_data()
    {
        QTest::addColumn<bool>("closeDuringRefresh");
        QTest::newRow("request-timeout") << false;
        QTest::newRow("shutdown-during-refresh") << true;
    }

    void slowCancellationKeepsGuiResponsive()
    {
        QFETCH(bool, closeDuringRefresh);
        class SlowCancelBackend final : public Core::QuickConnect::Backend
        {
        public:
            const std::thread::id guiThread = std::this_thread::get_id();
            std::atomic<bool> waiting{}, entered{}, onGuiThread{}, finished{};
            std::promise<void> release;
            std::vector<Device> ListDevices(std::stop_token stop) override
            {
                std::stop_callback cancel{stop, [this] {
                                              onGuiThread = std::this_thread::get_id() == guiThread;
                                              entered = true;
                                              // Fail safely if cancellation accidentally runs on
                                              // the GUI.
                                              release.get_future().wait_for(2s);
                                              finished = true;
                                          }};
                waiting = true;
                while (!stop.stop_requested()) {
                    std::this_thread::sleep_for(2ms);
                }
                return {};
            }
            bool RequestReconnect(const QString &, ReconnectToken) override
            {
                return false;
            }
        };
        auto backend = std::make_shared<SlowCancelBackend>();
        auto controller = std::make_unique<Controller>(backend, 250ms);
        QSignalSpy outcomes{controller.get(), &Controller::OutcomeChanged};
        if (closeDuringRefresh) {
            controller->RefreshDevices();
        }
        else {
            controller->RequestDevice("{A}");
        }
        QTRY_VERIFY(backend->waiting.load());
        if (closeDuringRefresh) {
            controller.reset();
        }
        else {
            QTRY_COMPARE(outcomes.count(), 1);
            QCOMPARE(outcomes.first().at(0).value<Outcome>(), Outcome::TimedOut);
            QVERIFY(!controller->IsBusy());
        }
        QTRY_VERIFY(backend->entered.load());
        QVERIFY(!backend->onGuiThread.load());
        // Qt drains this pool on exit. It must already be idle while cancellation
        // is deliberately blocked, including when the controller is gone.
        QVERIFY(QThreadPool::globalInstance()->waitForDone(100));
        QTimer heartbeat;
        heartbeat.setSingleShot(true);
        QSignalSpy beats{&heartbeat, &QTimer::timeout};
        heartbeat.start(0);
        QTRY_COMPARE(beats.count(), 1);
        QVERIFY(!backend->finished.load());
#ifdef Q_OS_WIN
        if (!closeDuringRefresh) {
            QVERIFY(!Core::AudioProfiles::TryBeginOperation());
        }
#endif
        backend->release.set_value();
        QTRY_VERIFY(backend->finished.load());
#ifdef Q_OS_WIN
        QTRY_VERIFY(Core::AudioProfiles::TryBeginOperation());
#endif
        QCOMPARE(outcomes.count(), closeDuringRefresh ? 0 : 1);
    }

    void endpointSnapshotOverridesDriverResult_data()
    {
        QTest::addColumn<bool>("accepted");
        QTest::newRow("rejected-but-active") << false;
        QTest::newRow("brief-activation-then-disconnect") << true;
    }

    void endpointSnapshotOverridesDriverResult()
    {
        QFETCH(bool, accepted);
        class RacingBackend final : public Core::QuickConnect::Backend
        {
        public:
            Controller *controller{};
            bool accept{};
            int attempts{};
            bool active{};
            void SetController(Controller *value) override
            {
                controller = value;
            }
            std::vector<Device> ListDevices(std::stop_token) override
            {
                return {{"{A}", "Mock", active}, {"{B}", "Other", true}};
            }
            bool RequestReconnect(const QString &, ReconnectToken) override
            {
                if (!accept && ++attempts < 3) {
                    return false;
                }
                active = !accept;
                QMetaObject::invokeMethod(
                    controller,
                    [target = controller, drop = accept] {
                        target->OnEndpointStateChanged("{A}", true);
                        if (drop) {
                            target->OnEndpointStateChanged("{A}", false);
                        }
                    },
                    Qt::QueuedConnection);
                return accept;
            }
        };
        auto backend = std::make_shared<RacingBackend>();
        backend->accept = accepted;
        Controller controller{backend, accepted ? 400ms : 2s};
        QSignalSpy outcomes{&controller, &Controller::OutcomeChanged};
        controller.RequestDevice("{A}");
        QTRY_VERIFY(!controller.IsBusy());
        QVERIFY(!outcomes.isEmpty());
        QCOMPARE(
            outcomes.last().at(0).value<Outcome>(),
            accepted ? Outcome::TimedOut : Outcome::Connected);
        if (!accepted) {
            QCOMPARE(backend->attempts, 3);
        }
    }

    void deadlineCoversBlockedDriverAndDiscovery_data()
    {
        QTest::addColumn<bool>("blockDiscovery");
        QTest::newRow("discovery") << true;
        QTest::newRow("driver") << false;
    }

    void deadlineCoversBlockedDriverAndDiscovery()
    {
        QFETCH(bool, blockDiscovery);
        class HungBackend final : public Core::QuickConnect::Backend
        {
        public:
            bool discovery{};
            std::atomic<bool> entered{}, released{}, returned{};
            void Block()
            {
                entered = true;
                while (!released.load()) {
                    std::this_thread::sleep_for(5ms);
                }
                returned = true;
            }
            std::vector<Device> ListDevices(std::stop_token) override
            {
                if (discovery) {
                    Block();
                }
                return {{"{A}", "Mock", false}};
            }
            bool RequestReconnect(const QString &, ReconnectToken) override
            {
                Block();
                return true;
            }
        };
        auto backend = std::make_shared<HungBackend>();
        backend->discovery = blockDiscovery;
        Controller controller{backend, 150ms};
        auto unblock = qScopeGuard([backend] { backend->released = true; });
        QSignalSpy outcomes{&controller, &Controller::OutcomeChanged};
        controller.RequestDevice("{A}");
        QTRY_VERIFY(backend->entered.load());
        QTRY_COMPARE_WITH_TIMEOUT(outcomes.count(), 1, 1500);
        QCOMPARE(outcomes.last().at(0).value<Outcome>(), Outcome::TimedOut);
        QVERIFY(!controller.IsBusy());
#ifdef Q_OS_WIN
        QVERIFY(!Core::AudioProfiles::TryBeginOperation());
        QCOMPARE(controller.RequestDevice("{A}"), Outcome::ProfileBusy);
#endif
        const auto count = outcomes.count();
        backend->released = true;
        QTRY_VERIFY(backend->returned.load());
#ifdef Q_OS_WIN
        QTRY_VERIFY(Core::AudioProfiles::TryBeginOperation());
#endif
        controller.OnEndpointStateChanged("{A}", true);
        QTest::qWait(50);
        QCOMPARE(outcomes.count(), count);
    }

    void acceptedExplicitRequestWithoutEndpointTimesOut()
    {
        auto backend = std::make_shared<FakeBackend>();
        Controller controller{backend, kTestResolveTimeout};
        QSignalSpy outcomes{&controller, &Controller::OutcomeChanged};
        controller.RequestDevice("{A}");
        QTRY_COMPARE(outcomes.size(), 2);
        QCOMPARE(outcomes.last().at(0).value<Outcome>(), Outcome::TimedOut);
        QCOMPARE(backend->reconnectCalls.load(), 1);
        QVERIFY(!controller.IsBusy());
    }

    void nativePlaybackProbeDetectsExternalPlayback()
    {
        if (!qEnvironmentVariableIsSet("APD_RUN_AUDIO_SMOKE_TEST")) {
            QSKIP("Set APD_RUN_AUDIO_SMOKE_TEST=1 to exercise Windows audio output");
        }
#if defined APD_OS_WIN
        const auto probe = Core::GlobalMedia::CreatePlaybackProbe();
        const auto read = [&] { return std::async(std::launch::async, probe).get(); };
        const auto initial = read();
        QVERIFY(initial.has_value());
        if (*initial) {
            QSKIP("Existing audio sessions are running; stop playback before the audio smoke test");
        }
        QTemporaryDir directory;
        QVERIFY(directory.isValid());
        QFile file{directory.filePath("playback.wav")};
        QVERIFY(file.open(QIODevice::WriteOnly));
        constexpr int sampleRate = 8000;
        constexpr int sampleCount = sampleRate * 2;
        QDataStream wav{&file};
        wav.setByteOrder(QDataStream::LittleEndian);
        wav.writeRawData("RIFF", 4);
        wav << quint32(36 + sampleCount * 2);
        wav.writeRawData("WAVEfmt ", 8);
        wav << quint32(16) << quint16(1) << quint16(1) << quint32(sampleRate)
            << quint32(sampleRate * 2) << quint16(2) << quint16(16);
        wav.writeRawData("data", 4);
        wav << quint32(sampleCount * 2);
        for (int i = 0; i < sampleCount; ++i) {
            wav << qint16(100 * std::sin(i * 2 * 3.141592653589793 * 250 / sampleRate));
        }
        file.close();
        auto environment = QProcessEnvironment::systemEnvironment();
        environment.insert("APD_PLAYBACK_TEST_WAV", file.fileName());
        QProcess player;
        player.setProcessEnvironment(environment);
        player.start(
            "powershell.exe",
            {"-NoProfile", "-NonInteractive", "-Command",
             "[System.Media.SoundPlayer]::new($env:APD_PLAYBACK_TEST_WAV).PlaySync()"});
        QVERIFY(player.waitForStarted());
        QTRY_VERIFY_WITH_TIMEOUT(read() == std::optional<bool>{true}, 5000);
        QVERIFY(player.waitForFinished(5000));
        QCOMPARE(player.exitCode(), 0);
        QTRY_VERIFY_WITH_TIMEOUT(read() == std::optional<bool>{false}, 5000);
#else
        QSKIP("The native playback smoke test requires Windows");
#endif
    }

    void manualClickJoinsAutomaticConnectedCheck()
    {
        auto backend = std::make_shared<BlockingBackend>();
        backend->connected = true;
        BackendUnblockGuard guard{backend};
        Controller controller{backend, kTestResolveTimeout};
        controller.SetDeviceId("{A}");
        controller.SetEnabled(true);
        controller.SetAudioAutoConnectEnabled(true);
        QSignalSpy outcomes{&controller, &Controller::OutcomeChanged};
        controller.OnPlaybackStateChanged(true);
        auto entered = backend->entered.get_future();
        QVERIFY(entered.wait_for(1s) == std::future_status::ready);
        QCOMPARE(controller.Request(), Outcome::RequestStarted);
        backend->Unblock();
        QTRY_VERIFY(!controller.IsBusy());
        QCOMPARE(outcomes.last().at(0).value<Outcome>(), Outcome::AlreadyConnected);
    }

    void playbackConnectsIndependentlyOfTrayAndDeduplicates()
    {
        auto backend = std::make_shared<FakeBackend>();
        Controller controller{backend, kTestResolveTimeout};
        controller.SetDeviceId("{A}");
        controller.SetAudioAutoConnectEnabled(true);
        QVERIFY(!controller.IsEnabled());
        QSignalSpy outcomes{&controller, &Controller::OutcomeChanged};
        controller.OnPlaybackStateChanged(true);
        QTRY_COMPARE(outcomes.count(), 1);
        QCOMPARE(outcomes.last().at(0).value<Outcome>(), Outcome::RequestStarted);
        controller.OnPlaybackStateChanged(true);
        controller.OnPlaybackStateChanged(false);
        controller.OnPlaybackStateChanged(true);
        QCOMPARE(backend->reconnectCalls.load(), 1);
        backend->active = true;
        controller.OnEndpointStateChanged("{A}", true);
        QTRY_VERIFY(!controller.IsBusy());
        QCOMPARE(outcomes.last().at(0).value<Outcome>(), Outcome::Connected);
        controller.OnPlaybackStateChanged(true);
        QCOMPARE(backend->listCalls.load(), 1);
    }

    void automaticConnectedCheckIsSilent()
    {
        auto backend = std::make_shared<FakeBackend>();
        backend->devices.front().connected = true;
        backend->active = true;
        Controller controller{backend, kTestResolveTimeout};
        controller.SetDeviceId("{A}");
        controller.SetAudioAutoConnectEnabled(true);
        QSignalSpy outcomes{&controller, &Controller::OutcomeChanged};
        controller.OnPlaybackStateChanged(true);
        QTRY_VERIFY(!controller.IsBusy());
        QCOMPARE(backend->listCalls.load(), 1);
        QCOMPARE(outcomes.count(), 0);
        controller.SetEnabled(true);
        QCOMPARE(controller.Request(), Outcome::RequestStarted);
        QTRY_VERIFY(
            !outcomes.isEmpty() &&
            outcomes.last().at(0).value<Outcome>() == Outcome::AlreadyConnected);
        QCOMPARE(backend->reconnectCalls.load(), 0);
        QCOMPARE(outcomes.count(), 1);
    }

    void disabledOrUnconfiguredAutomaticConnectDoesNothing()
    {
        auto backend = std::make_shared<FakeBackend>();
        Controller controller{backend, kTestResolveTimeout};
        controller.SetEnabled(true);
        controller.SetDeviceId("{A}");
        controller.OnPlaybackStateChanged(true);
        controller.SetDeviceId({});
        controller.SetAudioAutoConnectEnabled(true);
        controller.OnPlaybackStateChanged(false);
        controller.OnPlaybackStateChanged(true);
        QTest::qWait(20);
        QCOMPARE(backend->listCalls.load(), 0);
    }

    void automaticFailureRequiresCooldownAndNewPlayback()
    {
        auto backend = std::make_shared<FakeBackend>();
        backend->devices = {{"{B}", "Unavailable headphones", false}};
        Controller controller{backend, kTestResolveTimeout, 80ms};
        controller.SetDeviceId("{B}");
        controller.SetAudioAutoConnectEnabled(true);
        QSignalSpy outcomes{&controller, &Controller::OutcomeChanged};
        controller.OnPlaybackStateChanged(true);
        QTRY_COMPARE(outcomes.count(), 1);
        QCOMPARE(outcomes.last().at(0).value<Outcome>(), Outcome::Failed);
        controller.OnPlaybackStateChanged(false);
        controller.OnPlaybackStateChanged(true);
        QCOMPARE(backend->reconnectCalls.load(), 1);
        QTest::qWait(100);
        controller.OnPlaybackStateChanged(true);
        QCOMPARE(backend->reconnectCalls.load(), 1);
        controller.OnPlaybackStateChanged(false);
        controller.OnPlaybackStateChanged(true);
        QTRY_COMPARE(outcomes.count(), 2);
        QCOMPARE(backend->reconnectCalls.load(), 2);
        controller.SetAudioAutoConnectEnabled(false);
        QTest::qWait(100);
        controller.OnPlaybackStateChanged(false);
        controller.OnPlaybackStateChanged(true);
        QCOMPARE(backend->reconnectCalls.load(), 2);
    }

    void playbackMonitorDebouncesSilenceAndStopsWhenDisabled()
    {
        std::atomic<int> sample{1};
        std::atomic<int> polls{};
        Core::GlobalMedia::PlaybackMonitor monitor{
            [&]() -> std::optional<bool> {
                ++polls;
                const int value = sample.load();
                return value < 0 ? std::nullopt : std::optional<bool>{value != 0};
            },
            5ms, 80ms};
        QSignalSpy changed{&monitor, &Core::GlobalMedia::PlaybackMonitor::PlaybackChanged};
        QTest::qWait(10);
        QCOMPARE(polls.load(), 0);
        monitor.SetEnabled(true);
        QTRY_COMPARE(changed.count(), 1);
        QCOMPARE(changed.last().at(0).toBool(), true);
        sample = 0;
        QTest::qWait(20);
        sample = 1;
        QTest::qWait(20);
        QCOMPARE(changed.count(), 1);
        sample = -1;
        QTest::qWait(100);
        QCOMPARE(changed.count(), 1);
        sample = 0;
        QTRY_COMPARE(changed.count(), 2);
        QCOMPARE(changed.last().at(0).toBool(), false);
        monitor.SetEnabled(false);
        const int stoppedPolls = polls.load();
        sample = 1;
        QTest::qWait(30);
        QCOMPARE(polls.load(), stoppedPolls);
        QCOMPARE(changed.count(), 2);
        monitor.SetEnabled(true);
        QTRY_COMPARE(changed.count(), 3);
    }

    // Controller
    void disabledRequestDoesNotCallBackend();
    void emptyDeviceIdReturnsNoDevice();
    void configuredButMissingDeviceReportsUnavailable();
    void connectedDeviceReturnsAlreadyConnected();
    void failedReconnectReturnsFailed();
    void repeatedClicksAlwaysReportProgress();
    void pendingRequestKeepsOriginalDevice();
    void endpointActivationCompletesRequest();
    void resolveTimerFiresOnItsOwn();
    void completionStopsBackendObservation();
    void controllerDetachesBackendOnDestruction();

    // Threading
    void deviceRefreshDoesNotBlockTheGuiThread();
    void reconnectRequestDoesNotBlockTheGuiThread();
    void controllerDestructionCancelsInFlightRefresh();

    // Tray activation
    void singleClickOpensMainWindowWhenQuickConnectIsDisabled();
    void singleClickRequestsQuickConnectImmediately();
    void doubleClickDoesNotOpenMainWindow();
    void contextMenuDoesNotRequestQuickConnect();
    void unknownActivationDoesNothing();
};

void QuickConnectTests::initTestCase()
{
    qRegisterMetaType<Outcome>();
}

//////////////////////////////////////////////////
// Controller
//

void QuickConnectTests::disabledRequestDoesNotCallBackend()
{
    auto backend = std::make_shared<FakeBackend>();
    Controller controller{backend, kTestResolveTimeout};
    controller.SetDeviceId("{A}");

    QCOMPARE(controller.Request(), Outcome::Disabled);
    QCOMPARE(backend->reconnectCalls.load(), 0);
}

void QuickConnectTests::emptyDeviceIdReturnsNoDevice()
{
    auto backend = std::make_shared<FakeBackend>();
    Controller controller{backend, kTestResolveTimeout};
    controller.SetEnabled(true);

    QCOMPARE(controller.Request(), Outcome::NoDevice);
    QCOMPARE(backend->reconnectCalls.load(), 0);
}

// "Nothing configured" and "the configured device is not around" are different problems and the
// tray says different things about them.
void QuickConnectTests::configuredButMissingDeviceReportsUnavailable()
{
    auto backend = std::make_shared<FakeBackend>();
    Controller controller{backend, kTestResolveTimeout};
    QSignalSpy spy{&controller, &Controller::OutcomeChanged};
    controller.SetEnabled(true);
    controller.SetDeviceId("{Missing}");

    QCOMPARE(controller.Request(), Outcome::RequestStarted);
    QVERIFY(spy.wait(2'000));
    QCOMPARE(spy.at(0).at(0).value<Outcome>(), Outcome::DeviceUnavailable);
    QCOMPARE(backend->reconnectCalls.load(), 0);
}

void QuickConnectTests::connectedDeviceReturnsAlreadyConnected()
{
    auto backend = std::make_shared<FakeBackend>();
    backend->devices = {{"{A}", "AirPods", true}};
    backend->active = true;
    Controller controller{backend, kTestResolveTimeout};
    QSignalSpy spy{&controller, &Controller::OutcomeChanged};
    controller.SetEnabled(true);
    controller.SetDeviceId("{A}");

    QCOMPARE(controller.Request(), Outcome::RequestStarted);
    QVERIFY(spy.wait(2'000));
    QCOMPARE(spy.at(0).at(0).value<Outcome>(), Outcome::AlreadyConnected);
    QCOMPARE(backend->reconnectCalls.load(), 0);
}

void QuickConnectTests::failedReconnectReturnsFailed()
{
    auto backend = std::make_shared<FakeBackend>();
    backend->devices = {{"{B}", "AirPods Pro", false}};
    Controller controller{backend, kTestResolveTimeout};
    QSignalSpy spy{&controller, &Controller::OutcomeChanged};
    controller.SetEnabled(true);
    controller.SetDeviceId("{B}");

    QCOMPARE(controller.Request(), Outcome::RequestStarted);
    QVERIFY(spy.wait(2'000));
    QCOMPARE(spy.at(0).at(0).value<Outcome>(), Outcome::Failed);
    QCOMPARE(backend->reconnectCalls.load(), 1);
}

// An impatient user clicking again must always get an answer, and must never start a second
// reconnect - whichever internal phase the first one happens to be in.
void QuickConnectTests::repeatedClicksAlwaysReportProgress()
{
    auto backend = std::make_shared<FakeBackend>();
    Controller controller{backend, kTestResolveTimeout};
    QSignalSpy spy{&controller, &Controller::OutcomeChanged};
    controller.SetEnabled(true);
    controller.SetDeviceId("{A}");

    // First click starts the worker; the second lands while it is still running.
    QCOMPARE(controller.Request(), Outcome::RequestStarted);
    QCOMPARE(controller.Request(), Outcome::RequestStarted);
    QCOMPARE(spy.count(), 1);
    QCOMPARE(spy.at(0).at(0).value<Outcome>(), Outcome::RequestStarted);

    // Wait for the worker's completion, then click again while the resolve timer is pending.
    QTRY_COMPARE_WITH_TIMEOUT(spy.count(), 2, 2'000);
    QCOMPARE(controller.Request(), Outcome::RequestStarted);
    QCOMPARE(spy.count(), 3);

    QCOMPARE(backend->listCalls.load(), 1);
    QCOMPARE(backend->reconnectCalls.load(), 1);
}

void QuickConnectTests::pendingRequestKeepsOriginalDevice()
{
    auto backend = std::make_shared<FakeBackend>();
    Controller controller{backend, kTestResolveTimeout};
    QSignalSpy spy{&controller, &Controller::OutcomeChanged};
    controller.SetEnabled(true);
    controller.SetDeviceId("{A}");

    QCOMPARE(controller.Request(), Outcome::RequestStarted);
    QTRY_COMPARE_WITH_TIMEOUT(spy.count(), 1, 2'000);

    // Changing the selection mid-flight must not retarget the request already in progress.
    controller.SetDeviceId("{B}");
    QCOMPARE(controller.Request(), Outcome::RequestStarted);
    QCOMPARE(backend->listCalls.load(), 1);
    QCOMPARE(backend->reconnectCalls.load(), 1);
    backend->active = true;
    controller.OnEndpointStateChanged("{A}", true);
    QTRY_VERIFY(!controller.IsBusy());
}

void QuickConnectTests::endpointActivationCompletesRequest()
{
    auto backend = std::make_shared<FakeBackend>();
    Controller controller{backend, kTestResolveTimeout};
    QSignalSpy spy{&controller, &Controller::OutcomeChanged};
    controller.SetEnabled(true);
    controller.SetDeviceId("{A}");

    QCOMPARE(controller.Request(), Outcome::RequestStarted);
    QTRY_COMPARE_WITH_TIMEOUT(spy.count(), 1, 2'000);
    spy.clear();

    // Windows reports the container id in canonical `{GUID}` form; matching is case-insensitive.
    backend->active = true;
    controller.OnEndpointStateChanged("a", true);
    QTRY_COMPARE(spy.count(), 1);
    QCOMPARE(spy.at(0).at(0).value<Outcome>(), Outcome::Connected);
    QCOMPARE(spy.at(0).at(1).toString(), QString{"AirPods"});

    // A repeat notification for an already-completed request changes nothing.
    backend->active = true;
    controller.OnEndpointStateChanged("{A}", true);
    QTRY_VERIFY(!controller.IsBusy());
    QCOMPARE(spy.count(), 1);
}

// Drives the real QTimer the constructor wires up, rather than calling the slot by hand.
void QuickConnectTests::resolveTimerFiresOnItsOwn()
{
    auto backend = std::make_shared<FakeBackend>();
    Controller controller{backend, kTestResolveTimeout};
    QSignalSpy spy{&controller, &Controller::OutcomeChanged};
    controller.SetEnabled(true);
    controller.SetDeviceId("{A}");

    QCOMPARE(controller.Request(), Outcome::RequestStarted);
    QTRY_COMPARE_WITH_TIMEOUT(spy.count(), 1, 2'000);
    spy.clear();

    QTRY_COMPARE_WITH_TIMEOUT(spy.count(), 1, 5'000);
    QCOMPARE(spy.at(0).at(0).value<Outcome>(), Outcome::TimedOut);
    QCOMPARE(spy.at(0).at(1).toString(), QString{"AirPods"});

    // The timer is single-shot; nothing else arrives.
    QCOMPARE(controller.ResolveTimedOut(), Outcome::TimedOut);
    QCOMPARE(spy.count(), 1);
}

// Leaving the backend observing after a request resolves is what made it keep doing expensive work
// for every audio device on the machine.
void QuickConnectTests::completionStopsBackendObservation()
{
    auto backend = std::make_shared<FakeBackend>();
    Controller controller{backend, kTestResolveTimeout};
    QSignalSpy spy{&controller, &Controller::OutcomeChanged};
    controller.SetEnabled(true);
    controller.SetDeviceId("{A}");

    QCOMPARE(controller.Request(), Outcome::RequestStarted);
    QTRY_COMPARE_WITH_TIMEOUT(spy.count(), 1, 2'000);
    QCOMPARE(backend->stopObservingCalls.load(), 0);

    backend->active = true;
    controller.OnEndpointStateChanged("{A}", true);
    QTRY_VERIFY(!controller.IsBusy());
    QCOMPARE(backend->stopObservingCalls.load(), 1);
}

void QuickConnectTests::controllerDetachesBackendOnDestruction()
{
    auto backend = std::make_shared<FakeBackend>();
    {
        Controller controller{backend, kTestResolveTimeout};
        QCOMPARE(backend->controller, &controller);
    }

    QVERIFY(backend->controller == nullptr);
    QCOMPARE(backend->setControllerCalls.load(), 2);
}

//////////////////////////////////////////////////
// Threading
//

void QuickConnectTests::deviceRefreshDoesNotBlockTheGuiThread()
{
    auto backend = std::make_shared<BlockingBackend>();
    Controller controller{backend, kTestResolveTimeout};
    BackendUnblockGuard unblockGuard{backend};
    QSignalSpy spy{&controller, &Controller::DevicesChanged};

    controller.RefreshDevices();
    QVERIFY(backend->entered.get_future().wait_for(2s) == std::future_status::ready);
    QCOMPARE(spy.count(), 0);

    backend->Unblock();
    QVERIFY(spy.wait(2'000));
    QCOMPARE(controller.Devices().size(), std::size_t{1});
}

void QuickConnectTests::reconnectRequestDoesNotBlockTheGuiThread()
{
    auto backend = std::make_shared<BlockingBackend>();
    Controller controller{backend, kTestResolveTimeout};
    BackendUnblockGuard unblockGuard{backend};
    QSignalSpy spy{&controller, &Controller::OutcomeChanged};
    controller.SetEnabled(true);
    controller.SetDeviceId("{A}");

    QCOMPARE(controller.Request(), Outcome::RequestStarted);
    QVERIFY(backend->entered.get_future().wait_for(2s) == std::future_status::ready);
    QCOMPARE(spy.count(), 0);

    backend->Unblock();
    QVERIFY(spy.wait(2'000));
    QCOMPARE(spy.at(0).at(0).value<Outcome>(), Outcome::Failed);
}

// Quitting while a refresh is in flight must not hang, and must not touch the dead Controller.
void QuickConnectTests::controllerDestructionCancelsInFlightRefresh()
{
    auto backend = std::make_shared<BlockingBackend>();
    {
        Controller controller{backend, kTestResolveTimeout};
        controller.RefreshDevices();
        QVERIFY(backend->entered.get_future().wait_for(2s) == std::future_status::ready);
    }

    QCoreApplication::processEvents();
}

//////////////////////////////////////////////////
// Tray activation
//
// These exercise the same activation decisions that TrayIcon drives.
//

void QuickConnectTests::singleClickOpensMainWindowWhenQuickConnectIsDisabled()
{
    QCOMPARE(
        Gui::GetTrayActivationAction(QSystemTrayIcon::Trigger, false),
        Gui::TrayActivationAction::ShowMainWindow);
}

void QuickConnectTests::singleClickRequestsQuickConnectImmediately()
{
    QCOMPARE(
        Gui::GetTrayActivationAction(QSystemTrayIcon::Trigger, true),
        Gui::TrayActivationAction::QuickConnect);
}

void QuickConnectTests::doubleClickDoesNotOpenMainWindow()
{
    for (const bool enabled : {false, true}) {
        QCOMPARE(
            Gui::GetTrayActivationAction(QSystemTrayIcon::DoubleClick, enabled),
            Gui::TrayActivationAction::None);
    }
}

void QuickConnectTests::contextMenuDoesNotRequestQuickConnect()
{
    QCOMPARE(
        Gui::GetTrayActivationAction(QSystemTrayIcon::Context, true),
        Gui::TrayActivationAction::None);
}

void QuickConnectTests::unknownActivationDoesNothing()
{
    QCOMPARE(
        Gui::GetTrayActivationAction(QSystemTrayIcon::Unknown, true),
        Gui::TrayActivationAction::None);
}

QTEST_GUILESS_MAIN(QuickConnectTests)

#include "QuickConnectTests.moc"
