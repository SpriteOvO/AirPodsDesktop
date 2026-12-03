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

#include <array>
#include <functional>

#include <QSystemTrayIcon>
#include <QMenu>
#include <QAction>
#include <QActionGroup>

#include "../Core/AirPods.h"
#include "../Core/QuickConnect.h"
#include "../Core/Update.h"
#include "Base.h"
#include "TrayActivation.h"
#include "SettingsWindow.h"
#include "NotificationWindow.h"
#include "LowBatteryAlert.h"
#include "TrayMenu.h"

namespace Gui {

class TrayIcon : public QWidget
{
    Q_OBJECT

public:
    explicit TrayIcon(
        std::function<int()> getCurrentLocaleIndex, Core::QuickConnect::Controller &quickConnect);

    void ShowMessage(
        const QString &title, const QString &text,
        QSystemTrayIcon::MessageIcon icon = QSystemTrayIcon::Information);

    void UpdateState(const Core::AirPods::State &state);
    void SetBoundDeviceName(const QString &name);
    void Unavailable();
    void Disconnect();
    void Unbind();
    void VersionUpdateAvailable(const Core::Update::ReleaseInfo &releaseInfo);
    // Route C: whether the AirPods' own settings can be used, and why not; offers the repair
    // when another driver took the bridge's radio.
    void SetAapAvailability(Core::Aap::Availability availability);
    void AapRepairFinished(Core::Aap::RepairResult result);
    void ShowContextMenu(const QPoint &position);

Q_SIGNALS:
    void OnTrayIconBatteryChangedSafely(Core::Settings::TrayIconBatteryBehavior value);
    void OnLowAudioLatencyChangedSafely(bool enabled);
    void ShowMainWindowRequested();
    void UserUpdateRequested(const Core::Update::ReleaseInfo &releaseInfo);
    void ToolTipChanged(const QString &text);
    void ListeningModeRequested(Core::Aap::ListeningMode mode);
    void AapRepairRequested();
    void ConversationAwarenessRequested(bool enabled);
    void PersonalizedVolumeRequested(bool enabled);
    void PressAndHoldModesRequested(uint8_t modeBits); // Core::Aap::ModeBit() bits
    void OneBudNoiseCancellationRequested(bool enabled);
    void AdaptiveStrengthRequested(uint8_t level);
    void SleepDetectionRequested(bool enabled);
    void PressAndHoldDurationRequested(uint8_t duration);
    void ToneVolumeRequested(uint8_t level);

private:
    struct IconRenderState {
        std::optional<QString> text;
        bool showUpdateDot{false};

        bool operator==(const IconRenderState &rhs) const = default;
    };

    QSystemTrayIcon *_tray = new QSystemTrayIcon{this};
    QMenu *_menu = new TrayMenu{this};
    TrayMenuHeader *_header = new TrayMenuHeader;
    QAction *_actionNewVersion = new QAction{tr("New version available!"), this};
    QAction *_actionLowAudioLatency = new QAction{tr("Low audio latency (may cause hiss)"), this};
    QAction *_actionSettings = new QAction{tr("Settings"), this};
    QAction *_actionAbout = new QAction{tr("About"), this};
    QAction *_actionQuit = new QAction{tr("Quit"), this};
    // The AirPods' own settings over AAP (route C bridge), laid out like the AirPods page on iOS.
    // Each item is shown only once the AirPods reported that setting.
    QMenu *_menuListeningMode = new TrayMenu{this};
    QActionGroup *_listeningModeGroup = new QActionGroup{this};
    std::array<QAction *, 4> _actionListeningMode{}; // in Core::Aap::ListeningMode order
    // Shown only while the route C bridge reports its radio taken by another driver.
    QAction *_actionRepairAap = new QAction{this};
    // Bluetooth is off: the way to turn it on, right under the header saying so (critique F12).
    QAction *_actionBluetoothSettings = new QAction{this};
    QMenu *_menuPressAndHold = new TrayMenu{this};
    std::array<QAction *, 4> _actionPressAndHold{}; // in Core::Aap::ListeningMode order
    uint8_t _pendingPressAndHold{0}; // picks while the setting is unknown, until there are two
    Core::Aap::Availability _aapAvailability{Core::Aap::Availability::NoBridge};
    QMenu *_menuAudio = new TrayMenu{this};
    QAction *_actionPersonalizedVolume = new QAction{this};
    QAction *_actionConversationAwareness = new QAction{this};
    QAction *_actionSleepDetection = new QAction{this};
    // Accessibility, as on iOS: one-AirPod noise cancellation, tone volume, press-and-hold
    // duration.
    QMenu *_menuAccessibility = new TrayMenu{this};
    QAction *_actionOneBudNoiseCancellation = new QAction{this};
    QMenu *_menuToneVolume = new TrayMenu{this};
    QActionGroup *_toneVolumeGroup = new QActionGroup{this};
    static constexpr std::array<uint8_t, 5> kToneLevels{20, 40, 60, 80, 100};
    std::array<QAction *, kToneLevels.size()> _actionToneVolume{};
    QMenu *_menuHoldDuration = new TrayMenu{this};
    QActionGroup *_holdDurationGroup = new QActionGroup{this};
    std::array<QAction *, 3> _actionHoldDuration{}; // default, shorter, shortest (iOS names)
    // Inside Noise control, for the Adaptive mode. Ordered like the iOS slider, from "less noise"
    // to "more noise": 100 is the quietest on AirPods 5 (heard by the user, AapAccess.md 8.29).
    QMenu *_menuAdaptiveStrength = new TrayMenu{this};
    QActionGroup *_adaptiveStrengthGroup = new QActionGroup{this};
    static constexpr std::array<uint8_t, 5> kAdaptiveLevels{100, 75, 50, 25, 0};
    std::array<QAction *, kAdaptiveLevels.size()> _actionAdaptiveStrength{};
    LowBatteryAlert _lowBatteryAlert;
    Core::Settings::TrayIconBatteryBehavior _trayIconBatteryBehavior{
        Core::Settings::TrayIconBatteryBehavior::Disable};
    Status _status{Status::Unavailable};
    std::optional<Core::AirPods::State> _airPodsState;
    std::optional<QString> _displayName;
    QString _boundName; // the bound AirPods' name, shown while they are away
    std::optional<Core::Update::ReleaseInfo> _updateReleaseInfo;
    std::optional<IconRenderState> _lastIconRenderState;
    Core::QuickConnect::Controller &_quickConnect;
    NotificationWindow *_notification = new NotificationWindow{this};

    void ShowMainWindow();
    void Repaint();
    void UpdateAapMenus();
    void UpdateHeader();
    void OnPressAndHoldToggled(Core::Aap::ListeningMode mode, bool checked);
    void ExecuteTrayActivation(TrayActivationAction action);

    static std::optional<QImage>
    GenerateIcon(int size, const std::optional<QString> &optText, const std::optional<QColor> &dot);

    void OnNewVersionClicked();
    void OnSettingsClicked();
    void OnAboutClicked();
    void OnIconClicked(QSystemTrayIcon::ActivationReason reason);
    void OnQuickConnectOutcome(Core::QuickConnect::Outcome outcome, const QString &deviceName);
    void OnTrayIconBatteryChanged(Core::Settings::TrayIconBatteryBehavior value);
    void OnLowAudioLatencyChanged(bool enabled);

protected:
    SettingsWindow _settingsWindow;

    UTILS_QT_REGISTER_LANGUAGECHANGE(QWidget, [this] { Repaint(); });
};
} // namespace Gui
