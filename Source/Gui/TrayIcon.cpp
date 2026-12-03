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

#include "TrayIcon.h"

#include <QDesktopServices>
#include <QUrl>
#include "AapStatus.h"
#include "SettingsUi.h"
#include "Theme.h"
#include "Utils.h"

#include <QFont>
#include <bit>
#include <QApplication>
#include <QPainter>
#include <QSvgRenderer>

#include <Config.h>
namespace Gui {

namespace {

// Icons of the tray menu's own entries; the rest are the settings window's.
// clang-format off
constexpr auto kIconDownload = R"(<path d="M8 2.5v7.5M4.8 7l3.2 3.2L11.2 7M3 13.2h10"/>)";
constexpr auto kIconLatency = R"(<path d="M9.2 1.5L3.6 9h4.1L6.8 14.5 12.4 7H8.3z"/>)";
constexpr auto kIconQuit = R"(<path d="M8 2v5.5"/><path d="M4.7 4.3a5 5 0 1 0 6.6 0"/>)";
// clang-format on

} // namespace

TrayIcon::TrayIcon(
    std::function<int()> getCurrentLocaleIndex, Core::QuickConnect::Controller &quickConnect)
    : _quickConnect{quickConnect}, _settingsWindow{std::move(getCurrentLocaleIndex), quickConnect}
{

    connect(_actionNewVersion, &QAction::triggered, this, &TrayIcon::OnNewVersionClicked);
    connect(_actionLowAudioLatency, &QAction::triggered, this, [](bool enabled) {
        Core::Settings::ModifiableAccess()->low_audio_latency = enabled;
    });
    connect(_actionSettings, &QAction::triggered, this, &TrayIcon::OnSettingsClicked);
    connect(_actionAbout, &QAction::triggered, this, &TrayIcon::OnAboutClicked);
    connect(_actionQuit, &QAction::triggered, this, [] { Utils::Qt::QuitApplicationSafely(); });
    connect(_tray, &QSystemTrayIcon::activated, this, &TrayIcon::OnIconClicked);
    connect(
        &_quickConnect, &Core::QuickConnect::Controller::OutcomeChanged, this,
        &TrayIcon::OnQuickConnectOutcome);

    connect(
        this, &TrayIcon::OnTrayIconBatteryChangedSafely, this, &TrayIcon::OnTrayIconBatteryChanged);
    connect(
        this, &TrayIcon::OnLowAudioLatencyChangedSafely, this, &TrayIcon::OnLowAudioLatencyChanged);

    _actionNewVersion->setVisible(false);
    _actionLowAudioLatency->setCheckable(true);

    // The settings window offers the AirPods' own settings too; its requests leave through ours.
    connect(
        &_settingsWindow, &SettingsWindow::ListeningModeRequested, this,
        &TrayIcon::ListeningModeRequested);
    connect(
        &_settingsWindow, &SettingsWindow::PressAndHoldModesRequested, this,
        &TrayIcon::PressAndHoldModesRequested);
    connect(
        &_settingsWindow, &SettingsWindow::PressAndHoldDurationRequested, this,
        &TrayIcon::PressAndHoldDurationRequested);
    connect(
        &_settingsWindow, &SettingsWindow::AdaptiveStrengthRequested, this,
        &TrayIcon::AdaptiveStrengthRequested);
    connect(
        &_settingsWindow, &SettingsWindow::PersonalizedVolumeRequested, this,
        &TrayIcon::PersonalizedVolumeRequested);
    connect(
        &_settingsWindow, &SettingsWindow::ConversationAwarenessRequested, this,
        &TrayIcon::ConversationAwarenessRequested);
    connect(
        &_settingsWindow, &SettingsWindow::SleepDetectionRequested, this,
        &TrayIcon::SleepDetectionRequested);
    connect(
        &_settingsWindow, &SettingsWindow::OneBudNoiseCancellationRequested, this,
        &TrayIcon::OneBudNoiseCancellationRequested);
    connect(
        &_settingsWindow, &SettingsWindow::ToneVolumeRequested, this,
        &TrayIcon::ToneVolumeRequested);
    // "Check for updates" on the About page asks like the tray's own update action does.
    connect(
        &_settingsWindow, &SettingsWindow::UpdateAvailable, this, &TrayIcon::UserUpdateRequested);
    _actionBluetoothSettings->setVisible(false);
    connect(_actionBluetoothSettings, &QAction::triggered, this, [] {
        QDesktopServices::openUrl(QUrl{QStringLiteral("ms-settings:bluetooth")});
    });
    _actionRepairAap->setVisible(false);
    connect(_actionRepairAap, &QAction::triggered, this, [this] {
        _actionRepairAap->setEnabled(false);
        emit AapRepairRequested();
    });
    // The settings window's notice offers the same repair.
    connect(&_settingsWindow, &SettingsWindow::AapRepairRequested, this, [this] {
        _actionRepairAap->setEnabled(false);
        emit AapRepairRequested();
    });

    _listeningModeGroup->setExclusive(true);
    for (size_t i = 0; i < _actionListeningMode.size(); ++i) {
        const auto mode = static_cast<Core::Aap::ListeningMode>(i + 1);
        auto *action = new QAction{this};
        action->setCheckable(true);
        _listeningModeGroup->addAction(action);
        _menuListeningMode->addAction(action);
        connect(
            action, &QAction::triggered, this, [this, mode] { emit ListeningModeRequested(mode); });
        _actionListeningMode[i] = action;
    }
    _adaptiveStrengthGroup->setExclusive(true);
    for (size_t i = 0; i < kAdaptiveLevels.size(); ++i) {
        const auto level = kAdaptiveLevels[i];
        auto *action = new QAction{this};
        action->setCheckable(true);
        _adaptiveStrengthGroup->addAction(action);
        _menuAdaptiveStrength->addAction(action);
        connect(action, &QAction::triggered, this, [this, level] {
            emit AdaptiveStrengthRequested(level);
        });
        _actionAdaptiveStrength[i] = action;
    }
    _menuListeningMode->addSeparator();
    _menuListeningMode->addMenu(_menuAdaptiveStrength);

    for (size_t i = 0; i < _actionPressAndHold.size(); ++i) {
        const auto mode = static_cast<Core::Aap::ListeningMode>(i + 1);
        auto *action = new QAction{this};
        action->setCheckable(true);
        _menuPressAndHold->addAction(action);
        connect(action, &QAction::triggered, this, [this, mode](bool checked) {
            OnPressAndHoldToggled(mode, checked);
        });
        _actionPressAndHold[i] = action;
    }

    _actionPersonalizedVolume->setCheckable(true);
    _actionConversationAwareness->setCheckable(true);
    _menuAudio->addAction(_actionPersonalizedVolume);
    _menuAudio->addAction(_actionConversationAwareness);
    _actionSleepDetection->setCheckable(true);
    _menuAudio->addAction(_actionSleepDetection);
    connect(_actionSleepDetection, &QAction::triggered, this, [this](bool checked) {
        emit SleepDetectionRequested(checked);
    });

    _actionOneBudNoiseCancellation->setCheckable(true);
    _menuAccessibility->addAction(_actionOneBudNoiseCancellation);
    connect(_actionOneBudNoiseCancellation, &QAction::triggered, this, [this](bool checked) {
        emit OneBudNoiseCancellationRequested(checked);
    });
    _toneVolumeGroup->setExclusive(true);
    for (size_t i = 0; i < kToneLevels.size(); ++i) {
        const auto level = kToneLevels[i];
        auto *action = new QAction{QString::number(level), this};
        action->setCheckable(true);
        _toneVolumeGroup->addAction(action);
        _menuToneVolume->addAction(action);
        connect(
            action, &QAction::triggered, this, [this, level] { emit ToneVolumeRequested(level); });
        _actionToneVolume[i] = action;
    }
    _menuAccessibility->addMenu(_menuToneVolume);
    _holdDurationGroup->setExclusive(true);
    for (size_t i = 0; i < _actionHoldDuration.size(); ++i) {
        const auto duration = static_cast<uint8_t>(i);
        auto *action = new QAction{this};
        action->setCheckable(true);
        _holdDurationGroup->addAction(action);
        _menuHoldDuration->addAction(action);
        connect(action, &QAction::triggered, this, [this, duration] {
            emit PressAndHoldDurationRequested(duration);
        });
        _actionHoldDuration[i] = action;
    }
    _menuAccessibility->addMenu(_menuHoldDuration);
    connect(_actionPersonalizedVolume, &QAction::triggered, this, [this](bool checked) {
        emit PersonalizedVolumeRequested(checked);
    });
    connect(_actionConversationAwareness, &QAction::triggered, this, [this](bool checked) {
        emit ConversationAwarenessRequested(checked);
    });

    // Laid out like the settings window's home page: the AirPods first, then their settings, then
    // this PC's (AirPodsDesktop 右鍵選單 design).
    TrayMenuHeader::AddTo(_menu, _header);
    _menu->addSeparator();
    _menu->addAction(_actionNewVersion);
    _menu->addAction(_actionBluetoothSettings);
    _menu->addAction(_actionRepairAap);
    _menu->addSeparator();
    _menu->addMenu(_menuListeningMode);
    _menu->addMenu(_menuPressAndHold);
    _menu->addMenu(_menuAudio);
    _menu->addMenu(_menuAccessibility);
    _menu->addAction(_actionLowAudioLatency);
    _menu->addSeparator();
    _menu->addAction(_actionSettings);
    _menu->addAction(_actionAbout);
    _menu->addSeparator();
    _menu->addAction(_actionQuit);

    TrayMenu::SetIcon(_actionNewVersion, kIconDownload);
    TrayMenu::SetAccent(_actionNewVersion, true);
    TrayMenu::SetIcon(_actionRepairAap, SettingsUi::Icons::kRestore);
    TrayMenu::SetIcon(_menuPressAndHold->menuAction(), SettingsUi::Icons::kPress);
    TrayMenu::SetIcon(_menuAudio->menuAction(), SettingsUi::Icons::kListening);
    TrayMenu::SetIcon(_menuAccessibility->menuAction(), SettingsUi::Icons::kAccessibility);
    TrayMenu::SetIcon(_actionLowAudioLatency, kIconLatency);
    TrayMenu::SetIcon(_actionSettings, SettingsUi::Icons::kGeneral);
    TrayMenu::SetIcon(_actionAbout, SettingsUi::Icons::kAbout);
    TrayMenu::SetIcon(_actionQuit, kIconQuit);
    for (size_t i = 0; i < _actionListeningMode.size(); ++i) {
        TrayMenu::SetIcon(_actionListeningMode[i], SettingsUi::Icons::kModes[i], "0 0 20 20");
        TrayMenu::SetIcon(_actionPressAndHold[i], SettingsUi::Icons::kModes[i], "0 0 20 20");
    }

    _tray->setContextMenu(_menu);
    _tray->setIcon(qApp->windowIcon());
    _tray->show();
    UpdateAapMenus();
    UpdateHeader(); // the menu always names the AirPods and their state (critique F31)
}

void TrayIcon::UpdateAapMenus()
{
    // Texts are set here, not at construction, so a language change reaches them too.
    const std::array modeNames{
        tr("Off"), tr("Noise cancellation"), tr("Transparency"), tr("Adaptive")};
    _menuAudio->setTitle(tr("Listening"));
    for (size_t i = 0; i < modeNames.size(); ++i) {
        _actionListeningMode[i]->setText(modeNames[i]);
        _actionPressAndHold[i]->setText(modeNames[i]);
    }
    _actionPersonalizedVolume->setText(tr("Personalized volume"));
    _actionConversationAwareness->setText(tr("Conversation awareness"));
    _actionSleepDetection->setText(tr("Pause media when falling asleep"));
    _menuAccessibility->setTitle(tr("Accessibility"));
    _actionOneBudNoiseCancellation->setText(tr("Noise cancellation with one AirPod"));
    _menuToneVolume->setTitle(tr("Tone volume"));
    _menuHoldDuration->setTitle(tr("Press and hold duration"));
    // iOS names the choices Default, Shorter, Shortest; LibrePods says slower and slowest for
    // the same values. The names here follow iOS (AapAccess.md 8.30).
    const std::array durationNames{tr("Default"), tr("Shorter"), tr("Shortest")};
    for (size_t i = 0; i < _actionHoldDuration.size(); ++i) {
        _actionHoldDuration[i]->setText(durationNames[i]);
    }
    _menuAdaptiveStrength->setTitle(tr("Adaptive strength"));
    for (size_t i = 0; i < kAdaptiveLevels.size(); ++i) {
        const auto level = kAdaptiveLevels[i];
        QString text = QString::number(level);
        if (level == 100) {
            text = tr("Less noise (%1)").arg(level);
        }
        else if (level == 0) {
            text = tr("More noise (%1)").arg(level);
        }
        _actionAdaptiveStrength[i]->setText(text);
    }
    _actionRepairAap->setText(tr("Repair noise control and 1% battery levels…"));
    _actionBluetoothSettings->setText(tr("Open Bluetooth settings"));
    _actionBluetoothSettings->setVisible(_status == Status::Unavailable);

    const Core::Aap::Controls controls =
        _airPodsState.has_value() ? _airPodsState->controls : Core::Aap::Controls{};

    // A submenu shows its current value in grey after the tab.
    // Noise control stays listed when it cannot be used, dimmed with the reason (PRODUCT.md,
    // principle 3); the AirPods' other settings appear once they are known.
    const auto mode = controls.listeningMode;
    // Only the modes this model has; no entry for a model without noise control (critique F3).
    const auto supported =
        _airPodsState.has_value()
            ? Core::AirPods::SupportedListeningModes(_airPodsState->model, mode)
            : std::vector<Core::Aap::ListeningMode>{
                  Core::Aap::ListeningMode::Off, Core::Aap::ListeningMode::NoiseCancellation,
                  Core::Aap::ListeningMode::Transparency, Core::Aap::ListeningMode::Adaptive};
    _menuListeningMode->menuAction()->setVisible(!supported.empty());
    for (size_t i = 0; i < _actionListeningMode.size(); ++i) {
        _actionListeningMode[i]->setVisible(i < supported.size());
    }
    _menuListeningMode->menuAction()->setEnabled(mode.has_value());
    _menuListeningMode->setTitle(
        tr("Noise control") + '	' +
        (_aapAvailability == Core::Aap::Availability::Ready ? AapStatus::NotReported()
                                                            : AapStatus::Short(_aapAvailability)));
    TrayMenu::SetIcon(_menuListeningMode->menuAction(), SettingsUi::Icons::kModes[1], "0 0 20 20");
    if (mode.has_value()) {
        const auto index = static_cast<size_t>(*mode) - 1;
        if (index < _actionListeningMode.size()) {
            _actionListeningMode[index]->setChecked(true);
            _menuListeningMode->setTitle(tr("Noise control") + '\t' + modeNames[index]);
            TrayMenu::SetIcon(
                _menuListeningMode->menuAction(), SettingsUi::Icons::kModes[index], "0 0 20 20");
        }
    }

    // Offered with noise control even when the AirPods do not report it: AirPods 5 applies the
    // setting but never reports it (AapAccess.md 8.28). Until it is known, the picks so far are
    // kept here until there are two to send.
    const auto hold = controls.pressAndHoldModes;
    if (hold.has_value()) {
        _pendingPressAndHold = 0;
    }
    const uint8_t shown = hold.value_or(_pendingPressAndHold);
    _menuPressAndHold->menuAction()->setVisible(mode.has_value() || hold.has_value());
    QStringList held;
    for (size_t i = 0; i < _actionPressAndHold.size(); ++i) {
        const auto bit = Core::Aap::ModeBit(static_cast<Core::Aap::ListeningMode>(i + 1));
        _actionPressAndHold[i]->setChecked((shown & bit) != 0);
        if (hold.has_value() && (shown & bit) != 0) {
            held.push_back(modeNames[i]);
        }
    }
    _menuPressAndHold->setTitle(
        held.isEmpty() ? tr("Press and hold")
                       : tr("Press and hold") + '\t' + held.join(QStringLiteral(" · ")));

    const auto setToggle = [](QAction *action, const std::optional<bool> &value) {
        action->setVisible(value.has_value());
        action->setChecked(value.value_or(false));
    };
    setToggle(_actionPersonalizedVolume, controls.personalizedVolume);
    setToggle(_actionConversationAwareness, controls.conversationAwareness);
    setToggle(_actionSleepDetection, controls.sleepDetection);
    _menuAudio->menuAction()->setVisible(
        controls.personalizedVolume.has_value() || controls.conversationAwareness.has_value() ||
        controls.sleepDetection.has_value());

    setToggle(_actionOneBudNoiseCancellation, controls.oneBudNoiseCancellation);
    const auto tone = controls.toneVolume;
    _menuToneVolume->menuAction()->setVisible(tone.has_value());
    for (size_t i = 0; i < kToneLevels.size(); ++i) {
        _actionToneVolume[i]->setChecked(tone == kToneLevels[i]);
    }
    const auto duration = controls.pressAndHoldDuration;
    _menuHoldDuration->menuAction()->setVisible(duration.has_value());
    for (size_t i = 0; i < _actionHoldDuration.size(); ++i) {
        _actionHoldDuration[i]->setChecked(duration == i);
    }
    _menuAccessibility->menuAction()->setVisible(
        controls.oneBudNoiseCancellation.has_value() || tone.has_value() || duration.has_value());

    const auto strength = controls.adaptiveStrength;
    _menuAdaptiveStrength->menuAction()->setVisible(strength.has_value());
    for (size_t i = 0; i < kAdaptiveLevels.size(); ++i) {
        // A level set elsewhere (the iPhone's slider) may match none of these.
        _actionAdaptiveStrength[i]->setChecked(strength == kAdaptiveLevels[i]);
    }
}

void TrayIcon::OnPressAndHoldToggled(Core::Aap::ListeningMode mode, bool checked)
{
    const auto known =
        _airPodsState.has_value() ? _airPodsState->controls.pressAndHoldModes : std::nullopt;
    const uint8_t current = known.value_or(_pendingPressAndHold);
    const auto bit = Core::Aap::ModeBit(mode);
    const auto next = static_cast<uint8_t>(checked ? (current | bit) : (current & ~bit));
    // Like iOS: press-and-hold switches between at least two modes. A known setting keeps its
    // last two; an unknown one waits for the second pick.
    if (std::popcount(next) < 2) {
        if (!known.has_value()) {
            _pendingPressAndHold = next;
        }
        UpdateAapMenus();
        return;
    }
    _pendingPressAndHold = 0;
    emit PressAndHoldModesRequested(next);
}

void TrayIcon::UpdateState(const Core::AirPods::State &state)
{
    _status = Status::Updating;
    _airPodsState = state;
    _settingsWindow.UpdateState(state);
    if (const auto level = _lowBatteryAlert.Update(state);
        level.has_value() && Core::Settings::GetCurrent().low_battery_notification)
    {
        // Name the pod that is low, as an iPhone does (critique F25).
        const auto out = [](const Core::AirPods::PodState &pod) {
            return pod.battery.Available() && !pod.isInCase;
        };
        const bool left = out(state.pods.left) && state.pods.left.battery.Value() == *level;
        const bool right = out(state.pods.right) && state.pods.right.battery.Value() == *level;
        const QString text = Core::AirPods::HasSingleBattery(state.model) || (left && right)
                                 ? tr("Your AirPods are at %1%.").arg(*level)
                             : left ? tr("Your left AirPod is at %1%.").arg(*level)
                                    : tr("Your right AirPod is at %1%.").arg(*level);
        ShowMessage(tr("Low battery"), text);
    }
    Repaint();
}

void TrayIcon::SetBoundDeviceName(const QString &name)
{
    _boundName = name;
    UpdateHeader();
    _settingsWindow.SetBoundDeviceName(name);
}

void TrayIcon::Unavailable()
{
    _status = Status::Unavailable;
    _airPodsState.reset();
    _settingsWindow.ClearState();
    Repaint();
}

void TrayIcon::Disconnect()
{
    // No device is bound yet, so "Waiting for Binding" outranks "Disconnected". The scanner
    // reports itself available on every (re)start, and that must not overwrite this state.
    if (_status == Status::Unbind) {
        return;
    }

    _status = Status::Disconnected;
    _airPodsState.reset();
    _settingsWindow.ClearState();
    _lowBatteryAlert.Reset();
    Repaint();
}

void TrayIcon::Unbind()
{
    _status = Status::Unbind;
    _airPodsState.reset();
    _settingsWindow.ClearState();
    _lowBatteryAlert.Reset();
    Repaint();
}

void TrayIcon::VersionUpdateAvailable(const Core::Update::ReleaseInfo &releaseInfo)
{
    _updateReleaseInfo = releaseInfo;
    _actionNewVersion->setText(tr("Update to %1").arg(releaseInfo.version.toString()));
    _actionNewVersion->setVisible(true);
    Repaint();
}

void TrayIcon::SetAapAvailability(Core::Aap::Availability availability)
{
    const bool wasTaken = AapStatus::CanRepair(_aapAvailability);
    _aapAvailability = availability;
    _settingsWindow.SetAapAvailability(availability);
    UpdateAapMenus();
    const bool taken = AapStatus::CanRepair(availability);
    _actionRepairAap->setVisible(taken);
    _actionRepairAap->setEnabled(true);
    if (taken && !wasTaken) {
        ShowMessage(
            tr("Noise control is unavailable"),
            tr("Another Bluetooth driver, for example from Windows Update, replaced the one that "
               "noise control and 1% battery levels need. Choose Repair in the tray menu or in "
               "Settings."),
            QSystemTrayIcon::Warning);
    }
}

void TrayIcon::AapRepairFinished(Core::Aap::RepairResult result)
{
    using Core::Aap::RepairResult;
    _actionRepairAap->setEnabled(true);
    _settingsWindow.AapRepairFinished();
    switch (result) {
    case RepairResult::Repaired:
    case RepairResult::NothingToRepair:
        _actionRepairAap->setVisible(false);
        ShowMessage(
            tr("Repaired"),
            tr("Bluetooth restarts briefly; noise control returns once the AirPods reconnect."));
        break;
    case RepairResult::RebootRequired:
        ShowMessage(
            tr("Restart required"),
            tr("The repair is done. Restart Windows to bring noise control back."),
            QSystemTrayIcon::Warning);
        break;
    case RepairResult::Declined:
        break;
    case RepairResult::NotInstalled:
        ShowMessage(
            tr("Repair unavailable"),
            tr("The repair tool is missing from the Bluetooth helper. Reinstall the helper to get "
               "it back."),
            QSystemTrayIcon::Warning);
        break;
    case RepairResult::Failed:
        ShowMessage(
            tr("Repair failed"),
            tr("Restart Windows and try again. If it still fails, reinstall the Bluetooth "
               "helper; the details are in the logs folder under Settings › General."),
            QSystemTrayIcon::Warning);
        break;
    }
}

void TrayIcon::ShowMainWindow()
{
    emit ShowMainWindowRequested();
}

void TrayIcon::ShowContextMenu(const QPoint &position)
{
    _menu->popup(position);
}

void TrayIcon::UpdateHeader()
{
    if (_status == Status::Updating && _airPodsState.has_value()) {
        const auto &state = *_airPodsState;
        const auto percent = [](const Core::AirPods::Battery &battery) {
            return battery.Available() ? QStringLiteral("%1%").arg(battery.Value())
                                       : QStringLiteral("—");
        };
        QString detail;
        if (Core::AirPods::HasSingleBattery(state.model)) {
            detail = percent(state.pods.left.battery);
        }
        else {
            detail = QStringLiteral("%1 %2 · %3 %4 · %5 %6")
                         .arg(
                             tr("Left"), percent(state.pods.left.battery), tr("Right"),
                             percent(state.pods.right.battery), tr("Case"),
                             percent(state.caseBox.battery));
        }
        _header->SetTexts(
            state.displayName.isEmpty() ? QStringLiteral("AirPods") : state.displayName, detail,
            true);
    }
    else {
        // Away AirPods come back when the case opens or they are put on.
        _header->SetTexts(
            _boundName.isEmpty() ? QStringLiteral("AirPods") : _boundName,
            _status == Status::Disconnected ? tr("Open the case or put on your AirPods")
                                            : DisplayableStatus(_status),
            false);
    }
}

void TrayIcon::Repaint()
{
    UpdateAapMenus();
    UpdateHeader();

    QString toolTipContent;
    Core::AirPods::Battery minBattery;

    switch (_status) {
    case Status::Unavailable:
    case Status::Disconnected:
    case Status::Unbind:
        toolTipContent = DisplayableStatus(_status);
        break;
    case Status::Updating: {
        if (!_airPodsState.has_value()) {
            break;
        }
        const auto &state = _airPodsState.value();

        toolTipContent += state.displayName;

        const auto strLeft{tr("Left")}, strRight{tr("Right")}, strCase{tr("Case")},
            strCharging{tr("charging")};

        const auto textCharging = QString{" (%1)"}.arg(strCharging),
                   textPlaceHolder = QString{"\n%1: %2%%3"};

        if (Core::AirPods::HasSingleBattery(state.model)) {
            if (state.pods.left.battery.Available()) {
                const auto batteryValue = state.pods.left.battery.Value();
                toolTipContent += textPlaceHolder.arg(tr("Battery"))
                                      .arg(batteryValue)
                                      .arg(state.pods.left.isCharging ? textCharging : QString{});
                minBattery = batteryValue;
            }
            break;
        }

        // clang-format off
        if (state.pods.left.battery.Available()) {
            const auto batteryValue = state.pods.left.battery.Value();

            toolTipContent += textPlaceHolder
                .arg(strLeft)
                .arg(batteryValue)
                .arg(state.pods.left.isCharging ? textCharging : QString{});

            minBattery = batteryValue;
        }

        if (state.pods.right.battery.Available()) {
            const auto batteryValue = state.pods.right.battery.Value();

            toolTipContent += textPlaceHolder
                .arg(strRight)
                .arg(batteryValue)
                .arg(state.pods.right.isCharging ? textCharging : QString{});

            if (minBattery.Available() && batteryValue < minBattery.Value() ||
                !minBattery.Available()) {
                minBattery = batteryValue;
            }
        }

        if (state.caseBox.battery.Available()) {
            toolTipContent += textPlaceHolder
                .arg(strCase)
                .arg(state.caseBox.battery.Value())
                .arg(state.caseBox.isCharging ? textCharging : QString{});
        }
        // clang-format on
        break;
    }
    default:
        APD_ASSERT(false);
    }

    if (_updateReleaseInfo.has_value()) {
        toolTipContent += '\n' + _actionNewVersion->text();
    }

    const auto toolTip = "AirPodsDesktop\n" + toolTipContent.trimmed();
    _tray->setToolTip(toolTip);
    emit ToolTipChanged(toolTip);

    // RepaintIcon

    std::optional<QString> iconText;

    do {
        if (minBattery.Available()) {
            const auto drawBattery = [&] {
                switch (_trayIconBatteryBehavior) {
                case Core::Settings::TrayIconBatteryBehavior::Disable:
                    return false;
                case Core::Settings::TrayIconBatteryBehavior::WhenLowBattery:
                    return minBattery.IsLowBattery();
                case Core::Settings::TrayIconBatteryBehavior::Always:
                    return true;
                default:
                    return false;
                }
            }();

            if (drawBattery) {
                iconText = QString::number(minBattery.Value());
                break;
            }
        }

        iconText.reset();
    } while (false);

    static const QColor kNewVersionAvailableDot = Qt::yellow;
    const IconRenderState nextIconRenderState{
        .text = iconText,
        .showUpdateDot = _updateReleaseInfo.has_value(),
    };

    if (_lastIconRenderState == nextIconRenderState) {
        return;
    }

    auto optIcon = GenerateIcon(
        64, nextIconRenderState.text,
        nextIconRenderState.showUpdateDot ? std::optional<QColor>{kNewVersionAvailableDot}
                                          : std::nullopt);
    if (optIcon.has_value()) {
        _tray->setIcon(QIcon{QPixmap::fromImage(optIcon.value())});
        _lastIconRenderState = nextIconRenderState;
    }
}

std::optional<QImage> TrayIcon::GenerateIcon(
    int size, const std::optional<QString> &optText, const std::optional<QColor> &dot)
{
    QImage result{size, size, QImage::Format_ARGB32};
    QPainter painter{&result};

    result.fill(Qt::transparent);

    QSvgRenderer{QString{Config::QrcIconSvg}}.render(&painter);

    painter.setRenderHint(QPainter::Antialiasing);

    painter.save();
    do {
        if (!optText.has_value() || optText->isEmpty()) {
            break;
        }
        const auto &text = optText.value();

        static std::unordered_map<int, std::optional<QFont>> trayIconFonts;

        const auto &adjustFont = [](const QString &family,
                                    int desiredSize) -> std::optional<QFont> {
            int lastHeight = 0;

            for (int i = 1; i < 100; i++) {
                QFont font{family, i};
                font.setBold(true);

                int currentHeight = QFontMetrics{font}.height();
                if (currentHeight == desiredSize ||
                    lastHeight < desiredSize && currentHeight > desiredSize) [[unlikely]]
                {
                    LOG(Info,
                        "Found a suitable font for the tray icon. "
                        "Family: '{}', desiredSize: '{}', fontHeight: '{}', fontSize: '{}'",
                        family, desiredSize, currentHeight, i);
                    return font;
                }
                lastHeight = currentHeight;
            }

            LOG(Warn,
                "Cannot find a suitable font for the tray icon. Family: '{}', desiredSize: "
                "'{}'",
                family, desiredSize);

            return std::nullopt;
        };

        auto textHeight = size * 0.8;

        if (!trayIconFonts.contains(textHeight)) {
            trayIconFonts[textHeight] = adjustFont(qApp->font().family(), textHeight);
        }

        const auto &optFont = trayIconFonts[textHeight];
        if (!optFont.has_value()) {
            break;
        }
        const auto &font = optFont.value();
        const auto &fontMetrics = QFontMetrics{font};

        const auto textWidth = fontMetrics.horizontalAdvance(text);
        textHeight = fontMetrics.height();

        constexpr auto kMargin = QSizeF{2, 0};

        const auto textRect = QRectF{
            (double)size - textWidth - kMargin.width(), size - textHeight - kMargin.height(),
            (double)textWidth, textHeight};
        const auto bgRect = QRectF{
            textRect.left() - kMargin.width(), textRect.top() - kMargin.height(),
            textRect.width() + kMargin.width() * 2, textRect.height() + kMargin.height() * 2};

        painter.setPen(Qt::white);
        painter.setBrush(QColor{255, 36, 66});
        painter.setFont(font);

        painter.drawRoundedRect(bgRect, 10, 10);
        painter.drawText(textRect, text);

    } while (false);
    painter.restore();

    painter.save();
    do {
        if (!dot.has_value()) {
            break;
        }

        const double dotDiameter = size * 0.4;

        painter.setBrush(dot.value());
        painter.drawEllipse(QRectF{size - dotDiameter, 0, dotDiameter, dotDiameter});
    } while (false);
    painter.restore();

    return result;
}

void TrayIcon::OnNewVersionClicked()
{
    APD_ASSERT(_updateReleaseInfo.has_value());

    _actionNewVersion->setVisible(false);

    auto releaseInfo = std::move(_updateReleaseInfo.value());
    _updateReleaseInfo.reset();
    Repaint();

    emit UserUpdateRequested(releaseInfo);
}

void TrayIcon::OnSettingsClicked()
{
    if (!_settingsWindow.isVisible() ||
        _settingsWindow.CurrentPage() == SettingsWindow::Page::About)
    {
        _settingsWindow.ShowPage(SettingsWindow::Page::Home);
    }

    _settingsWindow.show();
    _settingsWindow.raise();
    _settingsWindow.activateWindow();
}

void TrayIcon::OnAboutClicked()
{
    _settingsWindow.ShowPage(SettingsWindow::Page::About);
    _settingsWindow.show();
    _settingsWindow.raise();
    _settingsWindow.activateWindow();
}

void TrayIcon::OnIconClicked(QSystemTrayIcon::ActivationReason reason)
{
    ExecuteTrayActivation(GetTrayActivationAction(reason, _quickConnect.IsEnabled()));
}

void TrayIcon::ExecuteTrayActivation(TrayActivationAction action)
{
    if (action == TrayActivationAction::QuickConnect) {
        _quickConnect.Request();
        return;
    }

    if (action == TrayActivationAction::ShowMainWindow) {
        ShowMainWindow();
    }
}

void TrayIcon::OnQuickConnectOutcome(Core::QuickConnect::Outcome outcome, const QString &deviceName)
{
    QString text;
    QSystemTrayIcon::MessageIcon icon = QSystemTrayIcon::Information;

    switch (outcome) {
    case Core::QuickConnect::Outcome::Disabled:
        text = tr("Quick connect is off. Turn it on in Settings › Connection.");
        break;
    case Core::QuickConnect::Outcome::NoDevice:
        text = tr("Choose a Bluetooth audio device in Settings first.");
        icon = QSystemTrayIcon::Warning;
        break;
    case Core::QuickConnect::Outcome::DeviceUnavailable:
        text = tr("The selected device is not available. Turn it on or bring it into range.");
        icon = QSystemTrayIcon::Warning;
        break;
    case Core::QuickConnect::Outcome::AlreadyConnected:
    case Core::QuickConnect::Outcome::Connected:
        _notification->hide();
        ShowMainWindow();
        return;
    case Core::QuickConnect::Outcome::RequestStarted:
        text = tr("Connecting…");
        break;
    case Core::QuickConnect::Outcome::TimedOut:
        text = tr("The connection timed out. Take the AirPods out of the case near this PC "
                  "and click the icon again.");
        icon = QSystemTrayIcon::Warning;
        break;
    case Core::QuickConnect::Outcome::Failed:
        text = tr("Windows could not connect. Take the AirPods out of the case near this PC "
                  "and click the icon again.");
        icon = QSystemTrayIcon::Warning;
        break;
    default:
        return;
    }

    // Titled with the device, so the body is free for what is happening (F34).
    _notification->Show(
        deviceName.isEmpty() ? tr("Quick connect") : deviceName, text,
        icon == QSystemTrayIcon::Warning, outcome == Core::QuickConnect::Outcome::RequestStarted,
        _tray->geometry());
}

void TrayIcon::ShowMessage(
    const QString &title, const QString &text, QSystemTrayIcon::MessageIcon icon)
{
    _notification->Show(
        title, text, icon == QSystemTrayIcon::Warning || icon == QSystemTrayIcon::Critical, false,
        _tray->geometry());
}

void TrayIcon::OnTrayIconBatteryChanged(Core::Settings::TrayIconBatteryBehavior value)
{
    _trayIconBatteryBehavior = value;
    Repaint();
}

void TrayIcon::OnLowAudioLatencyChanged(bool enabled)
{
    _actionLowAudioLatency->setChecked(enabled);
    _settingsWindow.SetLowAudioLatencyChecked(enabled);
}

} // namespace Gui
