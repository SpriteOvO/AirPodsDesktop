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
#include <thread>
#include <QDialog>

#include "../Core/Update.h"

class QLabel;
class QPlainTextEdit;
class QPushButton;
class QStackedWidget;
class QVBoxLayout;
class QWidget;

namespace Gui {

namespace SettingsUi {
class Button;
class FramelessFrame;
class TitleBar;
} // namespace SettingsUi

//
// The software update dialog, laid out like the settings window: a centred header (the app's
// icon with a badge, a download ring while downloading), the release notes, and the actions as
// one full-width button over a row of quieter ones.
//
class UpdateWindow : public QDialog
{
    Q_OBJECT

public:
    enum class Action { Update, Skip, Later };
    enum class Outcome { KeepRunning, InstallerStarted, ManualDownload };
    using DownloadFunction =
        std::function<bool(const Core::Update::ReleaseInfo &, const Core::Update::FnProgress &)>;

    explicit UpdateWindow(
        Core::Update::ReleaseInfo info, QWidget *parent = nullptr,
        DownloadFunction download = Core::Update::DownloadInstall);
    ~UpdateWindow() override;
    void StartDownload();
    Action SelectedAction() const;
    Outcome Result() const;

Q_SIGNALS:
    void DownloadStarted();
    void UpdateProgressSafely(quint64 downloaded, quint64 total);
    void FinishedSafely(bool successful);

protected:
    void changeEvent(QEvent *event) override;
    void reject() override;
    void closeEvent(QCloseEvent *event) override;
    void showEvent(QShowEvent *event) override;
    void paintEvent(QPaintEvent *event) override;
    bool nativeEvent(const QByteArray &eventType, void *message, qintptr *result) override;

private:
    class HeroIcon;
    class ProgressRing;
    class ProgressText;

    Core::Update::ReleaseInfo _info;
    DownloadFunction _download;
    std::jthread _downloadThread;
    enum class State { Prompt, Downloading, Failed, Finished };
    State _state{State::Prompt};
    Action _action{Action::Later};
    Outcome _result{Outcome::KeepRunning};
    quint64 _downloaded{0}, _total{0};

    SettingsUi::TitleBar *_titleBar;
    std::unique_ptr<SettingsUi::FramelessFrame> _frame;
    QVBoxLayout *_rootLayout;
    QStackedWidget *_headerStack;
    QWidget *_promptHeader, *_downloadHeader, *_failedHeader;
    QLabel *_promptTitle, *_rowSubtitle, *_releaseType;
    QLabel *_downloadTitle, *_status;
    ProgressText *_progressDetails;
    QLabel *_title, *_failedVersion, *_failureDescription;
    ProgressRing *_progressBar;
    QWidget *_changeLogSection, *_noChangeLogRow;
    QLabel *_notesTitle, *_emptyNotesText;
    QPlainTextEdit *_releaseNotes;
    QPushButton *_viewButton;
    QWidget *_promptActions, *_downloadActions, *_failedActions;
    SettingsUi::Button *_updateButton, *_failedManual;
    QPushButton *_downloadManually;
    QPushButton *_laterButton, *_skipButton, *_closeButton, *_failedView, *_cancelButton,
        *_retryButton;
    QLabel *_hint;

    void ApplyTheme();
    void UpdateText();
    void UpdateProgress(quint64 downloaded, quint64 total);
    void OnFinished(bool successful);
    void DownloadManually();
    // Stops the download and goes back to the prompt; the app keeps running (critique F24).
    void CancelDownload();
    void FitContent();
};

} // namespace Gui
