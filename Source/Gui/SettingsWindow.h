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
#include <optional>

#include <QDialog>

#include "../Core/AirPods.h"
#include "../Core/QuickConnect.h"
#include "../Core/Settings.h"
#include "Utils.h"

class QCheckBox;
class QComboBox;
class QFrame;
class QLabel;
class QPushButton;
class QScrollArea;
class QSlider;
class QStackedWidget;
class QTextBrowser;
class QTextEdit;
class QVBoxLayout;

namespace Gui {

namespace Widget {
class SegmentedControl;
class ToggleSwitch;
} // namespace Widget

namespace SettingsUi {
class DeviceCard;
class NavRow;
class CheckRow;
class SlideView;
} // namespace SettingsUi

using namespace Core::Settings;

//
// A small window in the style of Windows 11 Settings. The home page shows the AirPods (battery,
// noise control) and a list of categories; each category slides in as a page of its own, with a
// back button and a breadcrumb. The AirPods' own settings (route C bridge, AAP) appear only once
// the AirPods reported them; the rest are this PC's settings.
//
class SettingsWindow : public QDialog
{
    Q_OBJECT

public:
    enum class Page {
        Home,
        PressAndHold,
        Listening,
        Accessibility,
        Playback,
        BatteryDisplay,
        Connection,
        General,
        About,
    };

    explicit SettingsWindow(
        std::function<int()> getCurrentLocaleIndex, Core::QuickConnect::Controller &quickConnect,
        QWidget *parent = nullptr);

    void SetLowAudioLatencyChecked(bool checked);

    Page CurrentPage() const;
    void ShowPage(Page page, bool animated = false);

    // The latest AirPods state (battery, AAP controls), or none while there are no AirPods.
    void UpdateState(const Core::AirPods::State &state);
    void ClearState();

Q_SIGNALS:
    void ListeningModeRequested(Core::Aap::ListeningMode mode);
    void PressAndHoldModesRequested(uint8_t modeBits); // Core::Aap::ModeBit() bits
    void PressAndHoldDurationRequested(uint8_t duration);
    void AdaptiveStrengthRequested(uint8_t level);
    void PersonalizedVolumeRequested(bool enabled);
    void ConversationAwarenessRequested(bool enabled);
    void SleepDetectionRequested(bool enabled);
    void OneBudNoiseCancellationRequested(bool enabled);
    void ToneVolumeRequested(uint8_t level);

private:
    struct AapRow {
        QWidget *row{nullptr};
        QWidget *separator{nullptr};
    };

    bool _trigger{true};
    int _lastLanguageIndex{0};
    std::function<int()> _getCurrentLocaleIndex;
    Core::QuickConnect::Controller &_quickConnect;
    std::optional<Core::AirPods::State> _state;
    uint8_t _pendingPressAndHold{0}; // picks while the setting is unknown, until there are two
    Page _page{Page::Home};

    SettingsUi::SlideView *_slide{nullptr};
    QScrollArea *_homeScroll{nullptr}, *_pageScroll{nullptr};
    QStackedWidget *_pages{nullptr};
    QPushButton *_back{nullptr}, *_crumbHome{nullptr};
    QLabel *_crumbArrow{nullptr}, *_crumbTitle{nullptr};

    // Home
    SettingsUi::DeviceCard *_deviceCard{nullptr};
    QFrame *_noiseCard{nullptr};
    QLabel *_noiseTitle{nullptr};
    Widget::SegmentedControl *_noiseControl{nullptr};
    QLabel *_groupAirPods{nullptr}, *_groupThisPc{nullptr};
    QFrame *_airPodsNavCard{nullptr};
    std::array<SettingsUi::NavRow *, 8> _nav{}; // Page order, without Home
    std::array<QWidget *, 2> _airPodsNavSeparators{};

    // Press and hold
    QLabel *_cycleTitle{nullptr}, *_cycleDescription{nullptr}, *_cycleOrder{nullptr};
    std::array<SettingsUi::CheckRow *, 4> _cycleModes{}; // Core::Aap::ListeningMode order
    QFrame *_durationCard{nullptr};
    QLabel *_durationTitle{nullptr};
    QComboBox *_durationBox{nullptr};

    // Listening
    QFrame *_listeningCard{nullptr};
    QWidget *_strengthRow{nullptr};
    QLabel *_strengthTitle{nullptr}, *_strengthDescription{nullptr}, *_strengthValue{nullptr};
    QLabel *_strengthMore{nullptr}, *_strengthLess{nullptr};
    QSlider *_strengthSlider{nullptr};
    AapRow _personalizedRow, _conversationRow, _sleepRow;
    QLabel *_personalizedTitle{nullptr}, *_personalizedDescription{nullptr};
    QLabel *_conversationTitle{nullptr}, *_conversationDescription{nullptr};
    QLabel *_sleepTitle{nullptr}, *_sleepDescription{nullptr};
    Widget::ToggleSwitch *_personalizedSwitch{nullptr}, *_conversationSwitch{nullptr},
        *_sleepSwitch{nullptr};

    // Accessibility
    QFrame *_accessCard{nullptr};
    AapRow _oneBudRow, _toneRow;
    QLabel *_oneBudTitle{nullptr}, *_oneBudDescription{nullptr};
    Widget::ToggleSwitch *_oneBudSwitch{nullptr};
    QLabel *_toneTitle{nullptr}, *_toneDescription{nullptr}, *_toneValue{nullptr};
    QSlider *_toneSlider{nullptr};

    // This PC
    QLabel *_lbAutoEarDetection{nullptr}, *_lbDescAutoEarDetection{nullptr};
    QLabel *_lbLowAudioLatency{nullptr}, *_lbDescLowAudioLatency{nullptr};
    Widget::ToggleSwitch *_cbAutoEarDetection{nullptr}, *_cbLowAudioLatency{nullptr};
    QLabel *_lbTaskbar{nullptr}, *_lbTrayIcon{nullptr};
    QComboBox *_cbTaskbarBattery{nullptr}, *_cbTrayIconBattery{nullptr};
    QLabel *_lbLidPopup{nullptr}, *_lbDescLidPopup{nullptr};
    Widget::ToggleSwitch *_cbLidPopup{nullptr};
    QLabel *_lbQuickConnectDevice{nullptr};
    QComboBox *_cbTrayQuickConnectDevice{nullptr};
    QLabel *_lbTrayQuickConnect{nullptr}, *_lbDescTrayQuickConnect{nullptr};
    QLabel *_lbAudioAutoConnect{nullptr}, *_lbDescAudioAutoConnect{nullptr};
    Widget::ToggleSwitch *_cbTrayQuickConnectEnabled{nullptr}, *_cbAudioAutoConnectEnabled{nullptr};
    QLabel *_lbRange{nullptr}, *_lbDescRange{nullptr}, *_lbRangeValue{nullptr};
    QLabel *_lbRangeNear{nullptr}, *_lbRangeFar{nullptr};
    QSlider *_hsMaxReceivingRange{nullptr};
    QLabel *_lbAppearance{nullptr}, *_lbLanguage{nullptr}, *_lbAutoRun{nullptr};
    QComboBox *_cbAppearanceMode{nullptr}, *_cbLanguages{nullptr};
    Widget::ToggleSwitch *_cbAutoRun{nullptr};
    QLabel *_troubleshootingTitle{nullptr};
    QLabel *_lbLogs{nullptr}, *_lbDescLogs{nullptr}, *_lbRestore{nullptr}, *_lbDescRestore{nullptr};
    QLabel *_lbUnbind{nullptr}, *_lbDescUnbind{nullptr};
    QPushButton *_pbOpenLogsDirectory{nullptr}, *_pbRestoreDefaults{nullptr}, *_pbUnbind{nullptr};
    QCheckBox *_cbAdvOverride{nullptr};
    QTextEdit *_teAdvOverride{nullptr};

    // About
    QLabel *_lbAppName{nullptr}, *_lbVersion{nullptr}, *_lbCopyright{nullptr};
    QLabel *_lbSource{nullptr}, *_lbLicense{nullptr};
    QLabel *_lbCreditsTitle{nullptr};
    QTextBrowser *_tbCredits{nullptr};

    void BuildHome(QWidget *home);
    QWidget *BuildPressAndHold();
    QWidget *BuildListening();
    QWidget *BuildAccessibility();
    QWidget *BuildPlayback();
    QWidget *BuildBatteryDisplay();
    QWidget *BuildConnection();
    QWidget *BuildGeneral();
    QWidget *BuildAbout();
    void ConnectSettings();

    void Retranslate();
    void UpdateDescriptions();
    void UpdateSummaries();
    void UpdateAirPods();
    void UpdateCycleOrder();
    void InitCreditsText();
    void RestoreDefaults();
    void Update(const Fields &fields, bool trigger);
    void UpdateQuickConnectDevices(const Fields &fields);
    void UpdateAdvOverride();
    void OnCycleModeToggled(Core::Aap::ListeningMode mode, bool checked);
    void OnLanguageChanged(int index);
    QString PageTitle(Page page) const;

    void showEvent(QShowEvent *event) override;

    UTILS_QT_DISABLE_ESC_QUIT(QDialog);
    UTILS_QT_REGISTER_LANGUAGECHANGE(QDialog, [this] { Retranslate(); });
};
} // namespace Gui
