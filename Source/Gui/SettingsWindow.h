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

#include <memory>

#include <array>
#include <functional>
#include <optional>
#include <thread>
#include <vector>

#include <QDialog>

#include "../Core/AirPods.h"
#include "../Core/QuickConnect.h"
#include "../Core/Settings.h"
#include "../Core/Update.h"
#include "Utils.h"

class QCheckBox;
class QComboBox;
class QFrame;
class QLabel;
class QPushButton;
class QScrollArea;
class QStackedWidget;
class QTextEdit;
class QTimer;
class QVBoxLayout;
class QVariantAnimation;

namespace Gui {

namespace SettingsUi {
class Button;
class CheckRow;
class CycleFooter;
class DeviceCard;
class FramelessFrame;
class NavRow;
class NoiseControl;
class SlideView;
class Slider;
class TitleBar;
class Toggle;
} // namespace SettingsUi

using namespace Core::Settings;

//
// A small window after the Windows 11 Settings prototype (the "AirPodsDesktop 設定重構" design
// canvas). Its own title bar holds the back button; the home page shows the AirPods (battery,
// noise control) and the categories, and each category slides in as a page of its own under a
// breadcrumb. The AirPods' own settings (route C bridge, AAP) are offered once the AirPods
// reported them; the rest are this PC's settings.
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
        AirPodsInfo, // listed with the AirPods' categories; last, so the others keep their index
    };

    explicit SettingsWindow(
        std::function<int()> getCurrentLocaleIndex, Core::QuickConnect::Controller &quickConnect,
        QWidget *parent = nullptr);
    ~SettingsWindow() override;

    void SetLowAudioLatencyChecked(bool checked);

    Page CurrentPage() const;
    void ShowPage(Page page, bool animated = false);

    // The latest AirPods state (battery, AAP controls), or none while there are no AirPods.
    void UpdateState(const Core::AirPods::State &state);
    void ClearState();
    // Names the device card while the bound AirPods are away; empty falls back to "AirPods".
    void SetBoundDeviceName(const QString &name);
    // Whether the AirPods' own settings can be used, and why not. They stay listed either way;
    // the pages say why they are dimmed (PRODUCT.md, principle 3).
    void SetAapAvailability(Core::Aap::Availability availability);
    // The repair the notice offered has finished (whatever the result).
    void AapRepairFinished();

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
    // The notice's Repair button: another driver took the bridge's radio.
    void AapRepairRequested();
    // "Check for updates" on the About page found a newer release.
    void UpdateAvailable(const Core::Update::ReleaseInfo &releaseInfo);

protected:
    bool nativeEvent(const QByteArray &eventType, void *message, qintptr *result) override;

private:
    struct AapRow {
        QWidget *row{nullptr};
        QWidget *separator{nullptr};
    };
    enum class UpdateCheck { Idle, Checking, UpToDate };

    bool _trigger{true};
    int _lastLanguageIndex{0};
    std::function<int()> _getCurrentLocaleIndex;
    Core::QuickConnect::Controller &_quickConnect;
    std::optional<Core::AirPods::State> _state;
    uint8_t _pendingPressAndHold{0}; // picks while the setting is unknown, until there are two
    bool _cycleWarning{false};       // the user tried to drop below two modes
    // Sent, not yet confirmed: the checks and the "When held" chain both show it, marked as
    // sending, until the AirPods report it (or a few seconds pass).
    std::optional<uint8_t> _requestedPressAndHold;
    int _requestSerial{0};
    Page _page{Page::Home};

    SettingsUi::TitleBar *_titleBar{nullptr};
    std::unique_ptr<SettingsUi::FramelessFrame> _frame;
    SettingsUi::SlideView *_slide{nullptr};
    QScrollArea *_homeScroll{nullptr}, *_pageScroll{nullptr};
    QStackedWidget *_pages{nullptr};
    QPushButton *_crumbHome{nullptr};
    QLabel *_crumbArrow{nullptr}, *_crumbTitle{nullptr};

    // Home
    SettingsUi::DeviceCard *_deviceCard{nullptr};
    QFrame *_noiseCard{nullptr};
    QLabel *_noiseHint{nullptr}; // "Not reported by these AirPods"
    QStringList _modeNames;      // all four, in ListeningMode order
    int _noiseModeCount{4};      // how many of them this model has (a prefix of the order)
    // Why the AirPods' own settings are dimmed: on the home page and each AirPods page.
    struct AapNotice {
        QFrame *frame{nullptr};
        QLabel *text{nullptr};
        SettingsUi::Button *repair{nullptr};
        SettingsUi::Button *more{nullptr}; // "What's this?" where there is no repair
        QLabel *detail{nullptr};
    };
    std::vector<AapNotice> _aapNotices;
    Core::Aap::Availability _aapAvailability{Core::Aap::Availability::NoBridge};
    QLabel *_noiseTitle{nullptr};
    SettingsUi::NoiseControl *_noiseControl{nullptr};
    QLabel *_groupAirPods{nullptr}, *_groupThisPc{nullptr};
    std::array<SettingsUi::NavRow *, 9> _nav{}; // Page order, without Home

    // AirPods info
    QLabel *_nameTitle{nullptr}, *_nameValue{nullptr}, *_modelTitle{nullptr}, *_modelValue{nullptr},
        *_firmwareTitle{nullptr}, *_firmwareValue{nullptr};

    // Press and hold
    QLabel *_cycleTitle{nullptr}, *_cycleDescription{nullptr};
    SettingsUi::CycleFooter *_cycleFooter{nullptr};
    std::array<SettingsUi::CheckRow *, 4> _cycleModes{}; // Core::Aap::ListeningMode order
    QFrame *_durationCard{nullptr};
    QLabel *_durationTitle{nullptr}, *_durationDescription{nullptr};
    QComboBox *_durationBox{nullptr};

    // Listening
    QFrame *_listeningCard{nullptr};
    QWidget *_strengthRow{nullptr};
    QLabel *_strengthTitle{nullptr}, *_strengthDescription{nullptr}, *_strengthValue{nullptr};
    QLabel *_strengthMore{nullptr}, *_strengthLess{nullptr};
    SettingsUi::Slider *_strengthSlider{nullptr};
    AapRow _personalizedRow, _conversationRow, _sleepRow;
    QLabel *_personalizedTitle{nullptr}, *_personalizedDescription{nullptr};
    QLabel *_conversationTitle{nullptr}, *_conversationDescription{nullptr};
    QLabel *_sleepTitle{nullptr}, *_sleepDescription{nullptr};
    SettingsUi::Toggle *_personalizedSwitch{nullptr}, *_conversationSwitch{nullptr},
        *_sleepSwitch{nullptr};

    // Accessibility
    QFrame *_accessCard{nullptr};
    AapRow _oneBudRow, _toneRow;
    QLabel *_oneBudTitle{nullptr}, *_oneBudDescription{nullptr};
    SettingsUi::Toggle *_oneBudSwitch{nullptr};
    QLabel *_toneTitle{nullptr}, *_toneDescription{nullptr}, *_toneValue{nullptr};
    SettingsUi::Slider *_toneSlider{nullptr};

    // This PC
    QLabel *_lbAutoEarDetection{nullptr}, *_lbDescAutoEarDetection{nullptr};
    QLabel *_lbLowAudioLatency{nullptr}, *_lbDescLowAudioLatency{nullptr};
    SettingsUi::Toggle *_cbAutoEarDetection{nullptr}, *_cbLowAudioLatency{nullptr};
    QLabel *_lbTaskbar{nullptr}, *_lbTrayIcon{nullptr};
    QComboBox *_cbTaskbarBattery{nullptr}, *_cbTrayIconBattery{nullptr};
    QLabel *_lbLidPopup{nullptr}, *_lbDescLidPopup{nullptr};
    SettingsUi::Toggle *_cbLidPopup{nullptr};
    QLabel *_lbLowBattery{nullptr}, *_lbDescLowBattery{nullptr};
    SettingsUi::Toggle *_cbLowBattery{nullptr};
    QLabel *_lbQuickConnectDevice{nullptr};
    QComboBox *_cbTrayQuickConnectDevice{nullptr};
    QLabel *_lbTrayQuickConnect{nullptr}, *_lbDescTrayQuickConnect{nullptr};
    QLabel *_lbAudioAutoConnect{nullptr}, *_lbDescAudioAutoConnect{nullptr};
    SettingsUi::Toggle *_cbTrayQuickConnectEnabled{nullptr}, *_cbAudioAutoConnectEnabled{nullptr};
    QLabel *_lbRange{nullptr}, *_lbDescRange{nullptr}, *_lbRangeValue{nullptr};
    QLabel *_lbRangeNear{nullptr}, *_lbRangeFar{nullptr};
    SettingsUi::Slider *_hsMaxReceivingRange{nullptr};
    QLabel *_lbAppearance{nullptr}, *_lbLanguage{nullptr}, *_lbAutoRun{nullptr};
    QComboBox *_cbAppearanceMode{nullptr}, *_cbLanguages{nullptr};
    SettingsUi::Toggle *_cbAutoRun{nullptr};
    QLabel *_troubleshootingTitle{nullptr};
    QLabel *_lbLogs{nullptr}, *_lbRestore{nullptr}, *_lbUnbind{nullptr}, *_lbDescUnbind{nullptr};
    SettingsUi::Button *_pbOpenBluetooth{nullptr};
    SettingsUi::Button *_pbOpenLogsDirectory{nullptr}, *_pbRestoreDefaults{nullptr},
        *_pbUnbind{nullptr};
    QCheckBox *_cbAdvOverride{nullptr};
    QTextEdit *_teAdvOverride{nullptr};

    // About
    QLabel *_lbAppName{nullptr}, *_lbVersion{nullptr}, *_lbCopyright{nullptr};
    SettingsUi::Button *_pbCheckUpdate{nullptr};
    QPushButton *_rowSource{nullptr}, *_rowLicense{nullptr};
    QLabel *_lbSource{nullptr}, *_lbLicense{nullptr}, *_lbLibrariesTitle{nullptr};
    QLabel *_lbLibraries{nullptr}, *_lbTranslators{nullptr};
    UpdateCheck _updateCheck{UpdateCheck::Idle};
    QVariantAnimation *_updateSpin{nullptr};
    QTimer *_updateReset{nullptr};
    std::jthread _updateThread;

    void BuildHome(QWidget *home);
    QWidget *BuildPressAndHold();
    QWidget *BuildListening();
    QWidget *BuildAccessibility();
    QWidget *BuildPlayback();
    QWidget *BuildBatteryDisplay();
    QWidget *BuildConnection();
    QWidget *BuildGeneral();
    QWidget *BuildAbout();
    QWidget *BuildAirPodsInfo();
    void AddAapNotice(QVBoxLayout *layout, QWidget *parent);
    void UpdateUnbindHint();
    void ConnectSettings();

    void Retranslate();
    void ApplyTheme();
    void UpdateSummaries();
    void UpdateAirPods();
    void UpdateCycleOrder();
    void UpdateTranslators();
    void SetUpdateCheck(UpdateCheck state);
    void CheckForUpdates();
    void RestoreDefaults();
    void ConfirmUnbind();
    void Update(const Fields &fields, bool trigger);
    void UpdateQuickConnectDevices(const Fields &fields);
    void UpdateAdvOverride();
    void OnCycleModeToggled(Core::Aap::ListeningMode mode, bool checked);
    void OnLanguageChanged(int index);
    QString PageTitle(Page page) const;
    QString SwitchState(bool on) const;

    void showEvent(QShowEvent *event) override;

    UTILS_QT_DISABLE_ESC_QUIT(QDialog);
    UTILS_QT_REGISTER_LANGUAGECHANGE(QDialog, [this] { Retranslate(); });
};
} // namespace Gui
