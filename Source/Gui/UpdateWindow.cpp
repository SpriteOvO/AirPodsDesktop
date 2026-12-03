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

#include "UpdateWindow.h"

#include <algorithm>
#include <limits>
#include <QCloseEvent>
#include <QFrame>
#include <QHBoxLayout>
#include <QLabel>
#include <QLocale>
#include <QPainter>
#include <QPlainTextEdit>
#include <QProgressBar>
#include <QPushButton>
#include <QStackedWidget>
#include <QStyle>
#include <QSvgRenderer>
#include <QTextBlockFormat>
#include <QTextCursor>
#include <QTextLayout>
#include <QVBoxLayout>
#include <QVariantAnimation>

#include "SettingsUi.h"
#include "Theme.h"
#include "Utils.h"

namespace Gui {

using namespace SettingsUi;

namespace {

constexpr int kWidth = 400;
constexpr auto kAppIcon = ":/Resource/Image/Icon.svg";

QString Css(const QColor &color)
{
    return color.alpha() == 255 ? color.name(QColor::HexRgb)
                                : QStringLiteral("rgba(%1, %2, %3, %4)")
                                      .arg(color.red())
                                      .arg(color.green())
                                      .arg(color.blue())
                                      .arg(color.alphaF());
}

QLabel *MakeText(const char *cssClass, const QString &objectName, QWidget *parent)
{
    auto *label = new QLabel{parent};
    label->setObjectName(objectName);
    label->setProperty("cssClass", cssClass);
    label->setAlignment(Qt::AlignHCenter | Qt::AlignTop);
    label->setWordWrap(true);
    return label;
}

QPushButton *MakeQuietButton(const QString &objectName, QWidget *parent)
{
    auto *button = new QPushButton{parent};
    button->setObjectName(objectName);
    button->setProperty("cssClass", "quiet");
    button->setFlat(true);
    button->setAutoDefault(false);
    button->setCursor(Qt::PointingHandCursor);
    return button;
}

Button *MakeWideButton(const QString &objectName, Button::Kind kind, QWidget *parent)
{
    auto *button = new Button{parent};
    button->setObjectName(objectName);
    button->SetKind(kind);
    button->setAutoDefault(false);
    button->setFixedHeight(40);
    button->setSizePolicy(QSizePolicy::Expanding, QSizePolicy::Fixed);
    return button;
}

// The quiet buttons under a wide one: two text buttons split by a short rule.
QWidget *MakeQuietRow(QPushButton *first, QPushButton *second, QWidget *parent)
{
    auto *row = new QWidget{parent};
    auto *layout = new QHBoxLayout{row};
    layout->setContentsMargins(0, 0, 0, 0);
    layout->setSpacing(4);
    layout->addStretch(1);
    first->setParent(row);
    layout->addWidget(first);
    auto *rule = new QFrame{row};
    rule->setProperty("cssClass", "quietRule");
    rule->setFixedSize(1, 14);
    layout->addWidget(rule, 0, Qt::AlignVCenter);
    second->setParent(row);
    layout->addWidget(second);
    layout->addStretch(1);
    return row;
}

QWidget *MakeHeaderPage(QWidget *parent, QVBoxLayout *&layout)
{
    auto *page = new QWidget{parent};
    layout = new QVBoxLayout{page};
    layout->setContentsMargins(0, 0, 0, 0);
    layout->setSpacing(0);
    return page;
}

} // namespace

//////////////////////////////////////////////////
// Header pictures
//

// The app's icon with a round badge at its corner: a download arrow, or an error mark.
class UpdateWindow::HeroIcon final : public QWidget
{
public:
    enum class Badge { Download, Error };

    HeroIcon(Badge badge, QWidget *parent) : QWidget{parent}, _badge{badge}
    {
        setFixedSize(72, 72);
    }

protected:
    void paintEvent(QPaintEvent *) override
    {
        const auto f = Fluent::Current();
        QPainter painter{this};
        painter.setRenderHint(QPainter::Antialiasing);
        QSvgRenderer{QString::fromLatin1(kAppIcon)}.render(&painter, QRectF{4, 4, 64, 64});
        const QRectF badge{44, 44, 28, 28};
        painter.setPen(Qt::NoPen);
        painter.setBrush(f.window);
        painter.drawEllipse(badge.adjusted(-3, -3, 3, 3));
        painter.setBrush(_badge == Badge::Download ? f.accent : f.critical);
        painter.drawEllipse(badge);
        if (_badge == Badge::Download) {
            PaintSvg(
                painter, badge.adjusted(7, 7, -7, -7),
                QStringLiteral(R"(<path d="M8 2.5v9M4.2 8l3.8 3.8L11.8 8"/>)"),
                QStringLiteral("0 0 16 16"), f.onAccent, 1.8);
        }
        else {
            PaintSvg(
                painter, badge.adjusted(7, 7, -7, -7),
                QStringLiteral(R"(<path d="M8 3v6"/><circle cx="8" cy="12.6" r="1.2" )"
                               R"(fill="currentColor" stroke="none"/>)"),
                QStringLiteral("0 0 16 16"), Qt::white, 2.2);
        }
    }

private:
    Badge _badge;
};

// The download's progress as a ring around the app's icon; a turning arc before the size is
// known.
class UpdateWindow::ProgressRing final : public QProgressBar
{
public:
    explicit ProgressRing(QWidget *parent)
        : QProgressBar{parent}, _spin{new QVariantAnimation{this}}
    {
        setFixedSize(72, 72);
        setTextVisible(false);
        _spin->setStartValue(0.0);
        _spin->setEndValue(360.0);
        _spin->setDuration(1100);
        _spin->setLoopCount(-1);
        connect(_spin, &QVariantAnimation::valueChanged, this, [this] { update(); });
    }

protected:
    void paintEvent(QPaintEvent *) override
    {
        const auto f = Fluent::Current();
        const bool busy = maximum() <= minimum();
        if (busy && _spin->state() != QAbstractAnimation::Running) {
            _spin->start();
        }
        else if (!busy) {
            _spin->stop();
        }
        QPainter painter{this};
        painter.setRenderHint(QPainter::Antialiasing);
        const QRectF ring = QRectF{rect()}.adjusted(2, 2, -2, -2);
        painter.setBrush(Qt::NoBrush);
        painter.setPen(QPen{f.batteryTrack, 4});
        painter.drawEllipse(ring);
        painter.setPen(QPen{f.accent, 4, Qt::SolidLine, Qt::RoundCap});
        if (busy) {
            const int start = static_cast<int>((90 - _spin->currentValue().toReal()) * 16);
            painter.drawArc(ring, start, -90 * 16);
        }
        else if (value() > minimum()) {
            const qreal fraction = qreal(value() - minimum()) / std::max(1, maximum() - minimum());
            painter.drawArc(ring, 90 * 16, -static_cast<int>(fraction * 360 * 16));
        }
        QSvgRenderer{QString::fromLatin1(kAppIcon)}.render(&painter, QRectF{14, 14, 44, 44});
    }

    void hideEvent(QHideEvent *event) override
    {
        _spin->stop();
        QProgressBar::hideEvent(event);
    }

private:
    QVariantAnimation *_spin;
};

// The download's figures ("75% · 2.8 MB / 3.7 MB"), its percentage in bold accent. The text stays
// one translated string; only the drawing picks the percentage out of it.
class UpdateWindow::ProgressText final : public QLabel
{
public:
    using QLabel::QLabel;

    void SetEmphasis(QString emphasis)
    {
        _emphasis = std::move(emphasis);
        update();
    }

protected:
    void paintEvent(QPaintEvent *) override
    {
        const auto f = Fluent::Current();
        QPainter painter{this};
        painter.setRenderHint(QPainter::TextAntialiasing);
        QTextLayout layout{text(), font()};
        const auto at = _emphasis.isEmpty() ? -1 : text().indexOf(_emphasis);
        if (at >= 0) {
            QTextLayout::FormatRange range;
            range.start = static_cast<int>(at);
            range.length = static_cast<int>(_emphasis.size());
            range.format.setFontWeight(QFont::DemiBold);
            range.format.setForeground(f.accent);
            layout.setFormats({range});
        }
        layout.beginLayout();
        QTextLine line = layout.createLine();
        line.setLineWidth(1e6);
        layout.endLayout();
        const QPointF origin{
            (width() - line.naturalTextWidth()) / 2.0, (height() - line.height()) / 2.0};
        painter.setPen(f.textSecondary);
        layout.draw(&painter, origin);
    }

private:
    QString _emphasis;
};

//////////////////////////////////////////////////
// Window
//

UpdateWindow::UpdateWindow(
    Core::Update::ReleaseInfo info, QWidget *parent, DownloadFunction download)
    : QDialog{parent}, _info{std::move(info)}, _download{std::move(download)}
{
    setObjectName("UpdateWindow");
    // Drawn like the settings window: its own title bar on Windows' frame (FramelessFrame).
    setWindowFlags(Qt::Dialog | Qt::FramelessWindowHint | Qt::WindowCloseButtonHint);
    setFixedWidth(kWidth);

    _rootLayout = new QVBoxLayout{this};
    _rootLayout->setContentsMargins(0, 0, 0, 0);
    _rootLayout->setSpacing(0);
    _titleBar = new TitleBar{this};
    _titleBar->SetMinimizeVisible(false);
    _titleBar->SetIconVisible(false);
    _rootLayout->addWidget(_titleBar);
    _frame = std::make_unique<FramelessFrame>(this, _titleBar, false);

    auto *body = new QWidget{this};
    auto *bodyLayout = new QVBoxLayout{body};
    bodyLayout->setContentsMargins(24, 4, 24, 0);
    bodyLayout->setSpacing(0);
    _rootLayout->addWidget(body);

    // Header: one page per state, the prompt's and the download's of one height (FitContent).
    _headerStack = new QStackedWidget{body};
    _headerStack->setObjectName("headerStack");
    QVBoxLayout *layout = nullptr;

    _promptHeader = MakeHeaderPage(_headerStack, layout);
    _promptHeader->setObjectName("promptHeader");
    layout->addWidget(new HeroIcon{HeroIcon::Badge::Download, _promptHeader}, 0, Qt::AlignHCenter);
    layout->addSpacing(16);
    _promptTitle = MakeText("heroTitle", "promptTitle", _promptHeader);
    layout->addWidget(_promptTitle);
    layout->addSpacing(8);
    auto *versionRow = new QHBoxLayout;
    versionRow->setSpacing(8);
    versionRow->addStretch(1);
    _rowSubtitle = new QLabel{_promptHeader};
    _rowSubtitle->setObjectName("rowSubtitle");
    _rowSubtitle->setProperty("cssClass", "meta");
    _rowSubtitle->setTextFormat(Qt::RichText);
    versionRow->addWidget(_rowSubtitle);
    _releaseType = new QLabel{_promptHeader};
    _releaseType->setObjectName("releaseType");
    versionRow->addWidget(_releaseType, 0, Qt::AlignVCenter);
    versionRow->addStretch(1);
    layout->addLayout(versionRow);
    layout->addStretch(1);
    _headerStack->addWidget(_promptHeader);

    _downloadHeader = MakeHeaderPage(_headerStack, layout);
    _downloadHeader->setObjectName("downloadHeader");
    _progressBar = new ProgressRing{_downloadHeader};
    _progressBar->setObjectName("progressBar");
    layout->addWidget(_progressBar, 0, Qt::AlignHCenter);
    layout->addSpacing(16);
    _downloadTitle = MakeText("heroTitle", "downloadTitle", _downloadHeader);
    layout->addWidget(_downloadTitle);
    layout->addSpacing(8);
    _progressDetails = new ProgressText{_downloadHeader};
    _progressDetails->setObjectName("progressDetails");
    _progressDetails->setProperty("cssClass", "meta");
    _progressDetails->setAlignment(Qt::AlignHCenter | Qt::AlignTop);
    layout->addWidget(_progressDetails);
    layout->addSpacing(2);
    _status = MakeText("note", "status", _downloadHeader);
    _status->setWordWrap(false);
    _status->setSizePolicy(QSizePolicy::Ignored, QSizePolicy::Preferred);
    layout->addWidget(_status);
    layout->addStretch(1);
    _headerStack->addWidget(_downloadHeader);

    _failedHeader = MakeHeaderPage(_headerStack, layout);
    _failedHeader->setObjectName("failedHeader");
    layout->addWidget(new HeroIcon{HeroIcon::Badge::Error, _failedHeader}, 0, Qt::AlignHCenter);
    layout->addSpacing(16);
    _title = MakeText("heroTitle", "title", _failedHeader);
    layout->addWidget(_title);
    layout->addSpacing(8);
    _failedVersion = MakeText("meta", "failedVersion", _failedHeader);
    _failedVersion->setTextFormat(Qt::RichText);
    layout->addWidget(_failedVersion);
    layout->addSpacing(14);
    _failureDescription = MakeText("meta", "failureDescription", _failedHeader);
    layout->addWidget(_failureDescription);
    layout->addStretch(1);
    _headerStack->addWidget(_failedHeader);
    bodyLayout->addWidget(_headerStack);

    // Release notes.
    _changeLogSection = new QWidget{body};
    _changeLogSection->setObjectName("changeLogSection");
    auto *notesLayout = new QVBoxLayout{_changeLogSection};
    notesLayout->setContentsMargins(0, 20, 0, 0);
    notesLayout->setSpacing(8);
    auto *notesHead = new QHBoxLayout;
    notesHead->setContentsMargins(0, 0, 0, 0);
    _notesTitle = new QLabel{_changeLogSection};
    _notesTitle->setObjectName("notesTitle");
    _notesTitle->setProperty("cssClass", "section");
    notesHead->addWidget(_notesTitle, 1, Qt::AlignBottom);
    _viewButton = new QPushButton{_changeLogSection};
    _viewButton->setObjectName("viewButton");
    _viewButton->setProperty("cssClass", "link");
    _viewButton->setFlat(true);
    _viewButton->setAutoDefault(false);
    _viewButton->setCursor(Qt::PointingHandCursor);
    notesHead->addWidget(_viewButton);
    notesLayout->addLayout(notesHead);
    auto *notesCard = MakeCard(_changeLogSection);
    auto *notesCardLayout = static_cast<QVBoxLayout *>(notesCard->layout());
    notesCardLayout->setContentsMargins(16, 10, 6, 10);
    _releaseNotes = new QPlainTextEdit{notesCard};
    _releaseNotes->setObjectName("releaseNotes");
    _releaseNotes->setReadOnly(true);
    _releaseNotes->setFrameShape(QFrame::NoFrame);
    _releaseNotes->setHorizontalScrollBarPolicy(Qt::ScrollBarAlwaysOff);
    _releaseNotes->setFixedHeight(156);
    _releaseNotes->setPlainText(_info.changeLog);
    _releaseNotes->document()->setDocumentMargin(0);
    QTextCursor cursor{_releaseNotes->document()};
    cursor.select(QTextCursor::Document);
    QTextBlockFormat format;
    format.setLineHeight(21, QTextBlockFormat::FixedHeight);
    cursor.mergeBlockFormat(format);
    ScrollBar::Attach(_releaseNotes);
    notesCardLayout->addWidget(_releaseNotes);
    notesLayout->addWidget(notesCard);
    bodyLayout->addWidget(_changeLogSection);

    // A release without notes says so in place of them.
    _noChangeLogRow = new QWidget{body};
    _noChangeLogRow->setObjectName("noChangeLogRow");
    auto *emptyLayout = new QVBoxLayout{_noChangeLogRow};
    emptyLayout->setContentsMargins(0, 20, 0, 0);
    auto *emptyCard = MakeCard(_noChangeLogRow);
    auto *emptyCardLayout = static_cast<QVBoxLayout *>(emptyCard->layout());
    emptyCardLayout->setContentsMargins(16, 14, 16, 14);
    _emptyNotesText = MakeText("meta", "emptyNotesText", emptyCard);
    emptyCardLayout->addWidget(_emptyNotesText);
    emptyLayout->addWidget(emptyCard);
    bodyLayout->addWidget(_noChangeLogRow);

    // Actions: a wide button over quieter ones.
    auto *footer = new QWidget{this};
    auto *footerLayout = new QVBoxLayout{footer};
    footerLayout->setContentsMargins(24, 16, 24, 16);
    footerLayout->setSpacing(0);
    _rootLayout->addWidget(footer);

    _promptActions = new QWidget{footer};
    auto *promptLayout = new QVBoxLayout{_promptActions};
    promptLayout->setContentsMargins(0, 0, 0, 0);
    promptLayout->setSpacing(6);
    _updateButton = MakeWideButton("updateButton", Button::Kind::Accent, _promptActions);
    promptLayout->addWidget(_updateButton);
    _laterButton = MakeQuietButton("laterButton", _promptActions);
    _skipButton = MakeQuietButton("skipButton", _promptActions);
    promptLayout->addWidget(MakeQuietRow(_laterButton, _skipButton, _promptActions));
    footerLayout->addWidget(_promptActions);

    _downloadActions = new QWidget{footer};
    auto *downloadLayout = new QVBoxLayout{_downloadActions};
    downloadLayout->setContentsMargins(0, 0, 0, 0);
    downloadLayout->setSpacing(8);
    // Cancel is the button; the way out that quits the app is the quieter choice, with what it
    // does right under it (critique F27).
    _cancelButton =
        MakeWideButton("cancelDownloadButton", Button::Kind::Standard, _downloadActions);
    downloadLayout->addWidget(_cancelButton);
    _downloadManually = MakeQuietButton("pushButtonDownloadManually", _downloadActions);
    downloadLayout->addWidget(_downloadManually, 0, Qt::AlignHCenter);
    _hint = MakeText("note", "hint", _downloadActions);
    downloadLayout->addWidget(_hint);
    footerLayout->addWidget(_downloadActions);

    _failedActions = new QWidget{footer};
    auto *failedLayout = new QVBoxLayout{_failedActions};
    failedLayout->setContentsMargins(0, 0, 0, 0);
    failedLayout->setSpacing(6);
    // Try again first: most failures are a dropped connection (critique F28).
    auto *retry = MakeWideButton("retryButton", Button::Kind::Accent, _failedActions);
    _retryButton = retry;
    failedLayout->addWidget(retry);
    _failedManual = MakeWideButton("failedManualButton", Button::Kind::Standard, _failedActions);
    failedLayout->addWidget(_failedManual);
    _closeButton = MakeQuietButton("closeButton", _failedActions);
    _failedView = MakeQuietButton("failedViewButton", _failedActions);
    failedLayout->addWidget(MakeQuietRow(_closeButton, _failedView, _failedActions));
    footerLayout->addWidget(_failedActions);

    setTabOrder(_releaseNotes, _viewButton);
    setTabOrder(_viewButton, _updateButton);
    setTabOrder(_updateButton, _laterButton);
    setTabOrder(_laterButton, _skipButton);

    connect(_titleBar, &TitleBar::CloseClicked, this, &UpdateWindow::reject);
    connect(_updateButton, &QPushButton::clicked, this, &UpdateWindow::StartDownload);
    connect(_skipButton, &QPushButton::clicked, this, [this] {
        _action = Action::Skip;
        accept();
    });
    connect(_laterButton, &QPushButton::clicked, this, &UpdateWindow::reject);
    connect(_closeButton, &QPushButton::clicked, this, &UpdateWindow::reject);
    connect(_viewButton, &QPushButton::clicked, this, [this] { _info.OpenUrl(); });
    connect(_failedView, &QPushButton::clicked, this, [this] { _info.OpenUrl(); });
    connect(_downloadManually, &QPushButton::clicked, this, &UpdateWindow::DownloadManually);
    connect(_failedManual, &QPushButton::clicked, this, &UpdateWindow::DownloadManually);
    connect(_cancelButton, &QPushButton::clicked, this, &UpdateWindow::CancelDownload);
    connect(_retryButton, &QPushButton::clicked, this, [this] {
        _state = State::Prompt;
        _downloaded = _total = 0;
        StartDownload();
    });
    connect(this, &UpdateWindow::UpdateProgressSafely, this, &UpdateWindow::UpdateProgress);
    connect(this, &UpdateWindow::FinishedSafely, this, &UpdateWindow::OnFinished);
    connect(&Theme::Manager::Instance(), &Theme::Manager::Changed, this, &UpdateWindow::ApplyTheme);
    ApplyTheme();
    _updateButton->setFocus();
}

UpdateWindow::~UpdateWindow()
{
    _downloadThread.request_stop();
    if (_downloadThread.joinable()) {
        _downloadThread.join();
    }
}

void UpdateWindow::ApplyTheme()
{
    const auto f = Fluent::Current();
    QString sheet = StyleSheet(f) + QStringLiteral(R"(
QLabel[cssClass="heroTitle"] { font-size: 20px; font-weight: 600; color: @text; }
QLabel[cssClass="meta"] { font-size: 13px; color: @textSecondary; }
QLabel[cssClass="note"] { font-size: 12px; color: @textSecondary; }
QLabel[cssClass="section"] { font-size: 12px; font-weight: 600; color: @textSecondary; }
QLabel#releaseType {
    font-size: 12px; border-radius: 9px; padding: 1px 8px; color: @stableText; background: @stableFill;
}
QLabel#releaseType[preview="true"] { color: @previewText; background: @previewFill; }
QFrame[cssClass="quietRule"] { background: @rule; border: none; }
QPushButton[cssClass="quiet"] {
    font-size: 13px; color: @text; background: transparent; border: none; border-radius: 4px;
    padding: 0 12px; min-height: 32px; max-height: 32px;
}
QPushButton[cssClass="quiet"]:hover { background: @quietHover; }
QPushButton[cssClass="quiet"]:pressed { color: @textSecondary; }
QPushButton[cssClass="link"] {
    font-size: 12px; color: @accent; background: transparent; border: none; padding: 0 7px;
    min-height: 24px; max-height: 24px;
}
QPushButton[cssClass="link"]:hover { text-decoration: underline; }
QProgressBar#progressBar {
    min-width: 72px; max-width: 72px; min-height: 72px; max-height: 72px; border: none;
    background: transparent;
}
QPlainTextEdit#releaseNotes {
    background: transparent; border: none; border-radius: 0; padding: 0; font-size: 13px;
    color: @text;
}
)");
    const std::pair<const char *, QColor> tokens[] = {
        {"@stableText", f.textSecondary},
        {"@stableFill", f.dark ? QColor{"#2D2D2D"} : QColor{"#EBEBEB"}},
        {"@previewText", f.dark ? QColor{"#FCE100"} : QColor{"#8A5300"}},
        {"@previewFill", f.dark ? QColor{"#433519"} : QColor{"#FFF4CE"}},
        {"@rule", f.dark ? QColor{"#454545"} : QColor{"#D6D6D6"}},
        {"@quietHover", f.captionHover},
        {"@textSecondary", f.textSecondary},
        {"@text", f.text},
        {"@accent", f.accent},
    };
    for (const auto &[token, color] : tokens) {
        sheet.replace(QString::fromLatin1(token), Css(color));
    }
    setStyleSheet(sheet);
    _frame->SetBorderColor(f.windowBorder);
    UpdateText();
    update();
}

void UpdateWindow::StartDownload()
{
    if (_state != State::Prompt) {
        return;
    }
    _action = Action::Update;
    if (!_info.CanAutoUpdate()) {
        DownloadManually();
        return;
    }
    _state = State::Downloading;
    UpdateText();
    _cancelButton->setFocus();
    emit DownloadStarted();
    _downloadThread = std::jthread{[this](std::stop_token stopToken) {
        const auto successful =
            _download(_info, [this, stopToken](size_t downloaded, size_t total) {
                if (stopToken.stop_requested()) {
                    return false;
                }
                emit UpdateProgressSafely(downloaded, total);
                return true;
            });
        if (!stopToken.stop_requested()) {
            emit FinishedSafely(successful);
        }
    }};
}

UpdateWindow::Action UpdateWindow::SelectedAction() const
{
    return _action;
}

UpdateWindow::Outcome UpdateWindow::Result() const
{
    return _result;
}

void UpdateWindow::DownloadManually()
{
    _info.OpenUrl();
    if (_state != State::Failed) {
        _result = Outcome::ManualDownload;
        _downloadThread.request_stop();
        QDialog::accept();
    }
}

void UpdateWindow::CancelDownload()
{
    if (_state != State::Downloading) {
        return;
    }
    _downloadThread.request_stop();
    _state = State::Prompt;
    _downloaded = _total = 0;
    LOG(Info, "Update download cancelled by the user.");
    UpdateText();
    _updateButton->setFocus();
}

void UpdateWindow::UpdateProgress(quint64 downloaded, quint64 total)
{
    if (_state != State::Downloading || _result != Outcome::KeepRunning) {
        return;
    }
    _downloaded = downloaded;
    _total = total;
    UpdateText();
}

void UpdateWindow::OnFinished(bool successful)
{
    if (_state != State::Downloading || _result != Outcome::KeepRunning) {
        return;
    }
    _state = successful ? State::Finished : State::Failed;
    if (successful) {
        _result = Outcome::InstallerStarted;
        accept();
        return;
    }
    LOG(Warn, "DownloadInstall failed. Awaiting user's manual-download or close action.");
    // Keep the native window and its modal loop intact throughout every state change.
    UpdateText();
    _closeButton->setFocus();
}

void UpdateWindow::UpdateText()
{
    const auto f = Fluent::Current();
    const bool prompt = _state == State::Prompt;
    const bool failed = _state == State::Failed;
    const bool downloading = _state == State::Downloading;
    const bool preparing = downloading && _total != 0 && _downloaded >= _total;
    const bool emptyNotes = _info.changeLog.isEmpty();
    _headerStack->setCurrentWidget(
        prompt   ? _promptHeader
        : failed ? _failedHeader
                 : _downloadHeader);

    setWindowTitle(tr("Software Update"));
    _titleBar->SetTexts(QStringLiteral("AirPodsDesktop"), {}, {}, tr("Close"));

    // "0.7.0 → 0.8.0": from the version in use to the new one.
    const auto local = Core::Update::GetLocalVersion().toString();
    const auto remote = _info.version.toString();
    const auto versions = [&](const QColor &to) {
        return QStringLiteral(
                   "<span style='color:%1'>%2</span>&nbsp;&nbsp;<span style='color:%3'>&#8594;"
                   "</span>&nbsp;&nbsp;<span style='color:%4; font-weight:600'>%5</span>")
            .arg(
                Css(f.textSecondary), local.toHtmlEscaped(), Css(f.textTertiary), Css(to),
                remote.toHtmlEscaped());
    };
    _promptTitle->setText(tr("A new version is available"));
    _rowSubtitle->setText(versions(f.accent));
    _rowSubtitle->setAccessibleName(QStringLiteral("%1 → %2").arg(local, remote));
    _releaseType->setText(_info.isPreRelease ? tr("Preview release") : tr("Stable release"));
    _releaseType->setProperty("preview", _info.isPreRelease);
    _releaseType->style()->unpolish(_releaseType);
    _releaseType->style()->polish(_releaseType);
    _downloadTitle->setText(
        preparing ? tr("Installing %1").arg(remote) : tr("Downloading %1").arg(remote));
    _title->setText(tr("Unable to update"));
    _failedVersion->setText(versions(f.text));
    _failedVersion->setAccessibleName(_rowSubtitle->accessibleName());
    switch (Core::Update::LastDownloadError()) {
    case Core::Update::DownloadError::Integrity:
        _failureDescription->setText(
            tr("The downloaded file didn't match the release, so it was deleted. Try again, or "
               "download the update from GitHub in your browser."));
        break;
    case Core::Update::DownloadError::Disk:
        _failureDescription->setText(
            tr("The update couldn't be saved on this PC. Free some disk space and try again."));
        break;
    case Core::Update::DownloadError::Installer:
        _failureDescription->setText(
            tr("The installer couldn't start. Download the update in your browser and run it "
               "yourself."));
        break;
    default:
        _failureDescription->setText(
            tr("The download stopped, most often because the connection dropped. Check your "
               "internet connection and try again."));
        break;
    }

    _notesTitle->setText(tr("What's new"));
    _viewButton->setText(tr("View on GitHub"));
    _failedView->setText(tr("View on GitHub"));
    _emptyNotesText->setText(tr("No release notes for this version"));
    _changeLogSection->setVisible(!failed && !emptyNotes);
    _noChangeLogRow->setVisible(!failed && emptyNotes);
    _releaseNotes->setAccessibleName(_notesTitle->text());

    _updateButton->setText(tr("Update now"));
    _laterButton->setText(tr("Remind me later"));
    _skipButton->setText(tr("Skip this version"));
    _closeButton->setText(tr("Close"));
    _downloadManually->setText(tr("Download in your browser instead"));
    _failedManual->setText(tr("Download manually"));
    _retryButton->setText(tr("Try again"));
    _cancelButton->setText(tr("Cancel download"));
    _hint->setText(tr("AirPodsDesktop will close; download the update in your browser instead."));
    _promptActions->setVisible(prompt);
    _downloadActions->setVisible(!prompt && !failed);
    _failedActions->setVisible(failed);
    _hint->setVisible(downloading && !preparing);
    _downloadManually->setEnabled(downloading && !preparing);
    _cancelButton->setVisible(downloading && !preparing);
    // The window stays while it downloads; its close says so instead of doing nothing (F7).
    _titleBar->SetCloseEnabled(
        !downloading, preparing ? tr("Installing; the window closes by itself")
                                : tr("Cancel the download to close this window"));

    const QLocale locale;
    const auto formatBytes = [&locale](quint64 bytes) {
        // KB, MB, GB as Windows writes them (base 1024), not KiB, MiB, GiB.
        return locale.formattedDataSize(
            static_cast<qint64>(std::min(bytes, quint64{std::numeric_limits<qint64>::max()})), 1,
            QLocale::DataSizeTraditionalFormat);
    };
    if (_total == 0) {
        _progressBar->setRange(0, 0);
        _status->setText(tr("Waiting for download size…"));
        _progressDetails->setText(tr("%1 downloaded").arg(formatBytes(_downloaded)));
        _progressDetails->SetEmphasis({});
    }
    else {
        const auto ratio =
            std::min(static_cast<double>(_downloaded) / static_cast<double>(_total), 1.0);
        _progressBar->setRange(0, 1000);
        _progressBar->setValue(static_cast<int>(ratio * 1000));
        _status->setText(
            preparing ? tr("Preparing to install…") : tr("Installs when the download finishes"));
        const auto percent = locale.toString(static_cast<int>(ratio * 100));
        const auto details = tr("%1% · %2 of %3")
                                 .arg(percent)
                                 .arg(formatBytes(_downloaded))
                                 .arg(formatBytes(_total));
        _progressDetails->setText(details);
        // The percentage with its sign, wherever the translation puts it ("75%", "75 %").
        QString emphasis = percent;
        for (const auto &withSign :
             {percent + QLatin1Char('%'), percent + QStringLiteral(" %"),
              percent + QChar{0x00A0} + QLatin1Char('%')})
        {
            if (details.contains(withSign)) {
                emphasis = withSign;
                break;
            }
        }
        _progressDetails->SetEmphasis(emphasis);
    }
    _progressBar->setAccessibleName(_status->text());
    _progressBar->setAccessibleDescription(_progressDetails->text());
    _status->setAccessibleName(_status->text());
    _status->setToolTip(_status->text());
    FitContent();
}

void UpdateWindow::FitContent()
{
    // The prompt's and the download's headers share one height, so the release notes stay where
    // they are when the download starts, whatever the translation or the version number.
    const bool failed = _state == State::Failed;
    const int headerWidth = kWidth - 48;
    _headerStack->setMinimumHeight(0);
    _headerStack->setMaximumHeight(QWIDGETSIZE_MAX);
    int headerHeight = 0;
    for (auto *page : {_promptHeader, _downloadHeader, _failedHeader}) {
        if ((page == _failedHeader) != failed) {
            continue;
        }
        page->layout()->activate();
        headerHeight = std::max(headerHeight, page->layout()->totalHeightForWidth(headerWidth));
        headerHeight = std::max(headerHeight, page->layout()->totalMinimumSize().height());
    }
    _headerStack->setFixedHeight(headerHeight);
    _rootLayout->invalidate();
    _rootLayout->activate();
    setFixedHeight(_rootLayout->totalHeightForWidth(kWidth));
    // A long status translation ends in an ellipsis; the whole message stays available to
    // assistive technology and in a tooltip.
    _status->setText(
        _status->fontMetrics().elidedText(_status->accessibleName(), Qt::ElideRight, headerWidth));
}

void UpdateWindow::reject()
{
    if (_state != State::Downloading) {
        QDialog::reject();
    }
}

void UpdateWindow::closeEvent(QCloseEvent *event)
{
    if (_state == State::Downloading) {
        event->ignore();
    }
    else {
        QDialog::closeEvent(event);
    }
}

void UpdateWindow::showEvent(QShowEvent *event)
{
    _frame->TakeOver();
    QDialog::showEvent(event);
}

void UpdateWindow::paintEvent(QPaintEvent *)
{
    QPainter painter{this};
    painter.fillRect(rect(), Fluent::Current().window);
}

bool UpdateWindow::nativeEvent(const QByteArray &eventType, void *message, qintptr *result)
{
    return _frame->NativeEvent(eventType, message, result) ||
           QDialog::nativeEvent(eventType, message, result);
}

void UpdateWindow::changeEvent(QEvent *event)
{
    if (event->type() == QEvent::LanguageChange) {
        UpdateText();
    }
    QDialog::changeEvent(event);
}

} // namespace Gui
