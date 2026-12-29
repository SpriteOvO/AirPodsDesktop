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
#include "../Core/AudioProfiles.h"
#include <QInputDialog>
#include <QScopeGuard>
#include <QDir>
#include <QThread>
#include "Theme.h"
#include "Utils.h"

#include <QFont>
#include <QApplication>
#include <QPainter>
#include <QSvgRenderer>

#include <Config.h>
namespace Gui {

TrayIcon::TrayIcon(
    std::function<int()> getCurrentLocaleIndex, Core::QuickConnect::Controller &quickConnect)
    : _quickConnect{quickConnect}, _settingsWindow{std::move(getCurrentLocaleIndex), quickConnect}
{
    Theme::ConfigurePopupSurface(_menu);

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

    _menu->addAction(_actionNewVersion);
    _menu->addSeparator();
#ifdef Q_OS_WIN
    connect(_actionConnect, &QAction::triggered, this, [this] { ChangeAudioProfiles(false); });
    connect(_actionPause, &QAction::triggered, this, [this] { ChangeAudioProfiles(true); });
    connect(_menu, &QMenu::aboutToShow, this, [this] {
        _actionConnect->setText(tr("Connect AirPods"));
        _actionPause->setText(tr("Disconnect and block reconnection"));
        _actionConnect->setEnabled(!_quickConnect.IsBusy());
        _actionPause->setEnabled(!_quickConnect.IsBusy());
    });
    _menu->addAction(_actionConnect);
    _menu->addAction(_actionPause);
    _menu->addSeparator();
#endif
    _menu->addAction(_actionLowAudioLatency);
    _menu->addAction(_actionSettings);
    _menu->addSeparator();
    _menu->addAction(_actionAbout);
    _menu->addAction(_actionQuit);

    _tray->setContextMenu(_menu);
    _tray->setIcon(qApp->windowIcon());
    _tray->show();
}

void TrayIcon::UpdateState(const Core::AirPods::State &state)
{
    _status = Status::Updating;
    _airPodsState = state;
    Repaint();
}

void TrayIcon::Unavailable()
{
    _status = Status::Unavailable;
    _airPodsState.reset();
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
    Repaint();
}

void TrayIcon::Unbind()
{
    _status = Status::Unbind;
    _airPodsState.reset();
    Repaint();
}

void TrayIcon::VersionUpdateAvailable(const Core::Update::ReleaseInfo &releaseInfo)
{
    _updateReleaseInfo = releaseInfo;
    _actionNewVersion->setVisible(true);
    Repaint();
}

void TrayIcon::ShowMainWindow()
{
    emit ShowMainWindowRequested();
}

void TrayIcon::ShowContextMenu(const QPoint &position)
{
    _menu->popup(position);
}

void TrayIcon::Repaint()
{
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
        _settingsWindow.GetTabCurrentIndex() == _settingsWindow.GetTabLastVisibleIndex())
    {
        _settingsWindow.SetTabIndex(0);
    }

    _settingsWindow.show();
    _settingsWindow.raise();
}

void TrayIcon::OnAboutClicked()
{
    _settingsWindow.SetTabIndex(_settingsWindow.GetTabLastVisibleIndex());
    _settingsWindow.show();
    _settingsWindow.raise();
}

#ifdef Q_OS_WIN
void TrayIcon::ChangeAudioProfiles(bool pause)
{
    ChangeAudioProfiles(
        pause, Core::AudioProfiles::Devices(), Core::Settings::GetCurrent().device_address);
}

void TrayIcon::ChangeAudioProfiles(
    bool pause, const std::vector<Core::AudioProfiles::Device> &devices, uint64_t boundAddress)
{
    using namespace Core::AudioProfiles;
    if (_quickConnect.IsBusy()) {
        return;
    }

    // The modal picker pumps playback notifications and tray activations.
    // Reserve before entering its nested event loop and release on every early exit.
    _quickConnect.SetProfileChangePending(true);
    auto release = qScopeGuard([this] { _quickConnect.SetProfileChangePending(false); });
    const auto title = pause ? _actionPause->text() : _actionConnect->text();
    auto index = PreferredDevice(devices, boundAddress);
    if (!index && !devices.empty()) {
        QStringList labels;
        for (const auto &device : devices) {
            auto name = QString::fromStdWString(device.name);
            if (name.isEmpty()) {
                name = tr("Apple headphones");
            }
            labels << QString("%1. %2").arg(labels.size() + 1).arg(name);
        }
        bool ok{};
        const auto prompt =
            boundAddress ? tr("Saved headphones unavailable. Choose headphones for this action.")
                         : tr("Choose headphones");
        const auto choice = QInputDialog::getItem(nullptr, title, prompt, labels, 0, false, &ok);
        if (!ok) {
            return;
        }
        const auto chosen = labels.indexOf(choice);
        if (chosen >= 0) {
            index = static_cast<size_t>(chosen);
        }
    }
    if (!index) {
        ShowMessage(
            title, tr("Check Bluetooth and the selected AirPods pairing."),
            QSystemTrayIcon::Warning);
        return;
    }
    const auto id = devices[*index].id;
    const auto helper = QDir::toNativeSeparators(
                            QCoreApplication::applicationDirPath() + "/AirPodsAudioControl.exe")
                            .toStdWString();
    auto result = std::make_shared<Result>(Result::Failed);
    auto *worker =
        QThread::create([id, pause, helper, result] { *result = Request(id, pause, helper); });
    connect(worker, &QThread::finished, worker, &QObject::deleteLater);
    connect(worker, &QThread::finished, this, [this, title, id, pause, result] {
        _quickConnect.SetProfileChangePending(false);
        _quickConnect.RefreshDevices();
        if (*result == Result::Cancelled) {
            ShowMessage(title, tr("Cancelled. No changes were made."));
        }
        else if (*result == Result::MissingProfiles) {
            ShowMessage(
                title, tr("Incomplete audio services. Check Bluetooth and try again."),
                QSystemTrayIcon::Warning);
        }
        else if (*result == Result::TimedOut || *result == Result::Busy) {
            ShowMessage(
                title,
                *result == Result::TimedOut
                    ? tr("Switch timed out. It may still be running. Check Bluetooth before "
                         "retrying.")
                    : tr("A previous switch is still running. Please wait."),
                QSystemTrayIcon::Warning);
        }
        else if (*result == Result::Incomplete) {
            ShowMessage(
                title,
                tr("Some profiles may still be disabled. Choose Connect AirPods to restore them."),
                QSystemTrayIcon::Warning);
        }
        else if (*result != Result::Ok) {
            ShowMessage(
                title, tr("Could not switch audio profiles. Check Bluetooth and try again."),
                QSystemTrayIcon::Warning);
        }
        else if (pause) {
            ShowMessage(title, tr("PC audio paused. Choose Connect AirPods to resume."));
        }
        else {
            _quickConnect.RequestDevice(QString::fromStdWString(id));
        }
    });
    worker->start();
    release.dismiss();
}
#endif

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
    case Core::QuickConnect::Outcome::ProfileBusy:
        text = tr("A previous switch is still running. Please wait.");
        icon = QSystemTrayIcon::Warning;
        break;
    case Core::QuickConnect::Outcome::Disabled:
        text = tr("Quick connection is disabled.");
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
        text = tr("Connecting to %1...").arg(deviceName);
        break;
    case Core::QuickConnect::Outcome::TimedOut:
        text = deviceName.isEmpty() ? tr("Connection timed out.")
                                    : tr("Connection to %1 timed out.").arg(deviceName);
        icon = QSystemTrayIcon::Warning;
        break;
    case Core::QuickConnect::Outcome::Failed:
        text = tr("Windows could not connect to %1.").arg(deviceName);
        icon = QSystemTrayIcon::Warning;
        break;
    default:
        return;
    }

    _notification->Show(
        tr("Quick connect"), text, icon == QSystemTrayIcon::Warning,
        outcome == Core::QuickConnect::Outcome::RequestStarted, _tray->geometry());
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
