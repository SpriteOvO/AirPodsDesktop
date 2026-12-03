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

#include "SettingsWindow.h"
#include "AapStatus.h"

#include <bit>
#include <cmath>
#include <vector>

#include <QApplication>
#include <QComboBox>
#include <QCursor>
#include <QDesktopServices>
#include <QHBoxLayout>
#include <QLabel>
#include <QMessageBox>
#include <QPointer>
#include <QPushButton>
#include <QScrollArea>
#include <QScrollBar>
#include <QStackedWidget>
#include <QStyle>
#include <QTextEdit>
#include <QTimer>
#include <QUrl>
#include <QVBoxLayout>
#include <QVariantAnimation>

#include <Config.h>

#include "../Core/Debug.h"
#include "../Logger.h"
#include "SettingsUi.h"
#include "Theme.h"

using namespace std::chrono_literals;

namespace Gui {

using namespace SettingsUi;

namespace {

constexpr auto kLibraries =
    "Qt · spdlog · cxxopts · magic_enum · Boost · cpr · nlohmann/json · SingleApplication";

QLabel *MakeHint(QWidget *parent, const QString &objectName = {})
{
    auto *hint = MakeLabel("rowHint", parent, objectName);
    hint->setWordWrap(true);
    return hint;
}

// A card row: a title, an optional hint under it and `control` on the right, as the prototype's
// rows are (10px 16px of padding; 60px tall with a hint, 56px without).
QWidget *MakeRow(
    QWidget *parent, QLabel *&title, QLabel **hint, QWidget *control, const QString &titleName = {},
    const QString &hintName = {})
{
    auto *row = new QWidget{parent};
    row->setMinimumHeight(hint != nullptr ? 60 : 56);
    auto *layout = new QHBoxLayout{row};
    layout->setContentsMargins(16, 10, 16, 10);
    layout->setSpacing(12);
    auto *texts = new QVBoxLayout;
    texts->setSpacing(1);
    title = MakeLabel(nullptr, row, titleName);
    title->setWordWrap(true);
    texts->addWidget(title);
    if (hint != nullptr) {
        *hint = MakeHint(row, hintName);
        texts->addWidget(*hint);
    }
    layout->addLayout(texts, 1);
    if (control != nullptr) {
        control->setParent(row);
        layout->addWidget(control, 0, Qt::AlignVCenter);
    }
    return row;
}

// A slider row: title and hint with the value on the right, then the slider, then (optionally)
// the captions of its two ends. `leading`/`trailing` sit beside the slider (the speaker icons).
QWidget *MakeSliderRow(
    QWidget *parent, Slider *slider, QLabel *&title, QLabel *&hint, QLabel *&value, QLabel **lower,
    QLabel **upper, QWidget *leading = nullptr, QWidget *trailing = nullptr)
{
    auto *row = new QWidget{parent};
    auto *layout = new QVBoxLayout{row};
    layout->setContentsMargins(16, 14, 16, lower != nullptr ? 10 : 12);
    layout->setSpacing(6);
    auto *head = new QHBoxLayout;
    head->setSpacing(12);
    auto *texts = new QVBoxLayout;
    texts->setSpacing(1);
    title = MakeLabel(nullptr, row);
    hint = MakeHint(row);
    texts->addWidget(title);
    texts->addWidget(hint);
    head->addLayout(texts, 1);
    value = MakeLabel(nullptr, row);
    head->addWidget(value, 0, Qt::AlignTop);
    layout->addLayout(head);
    auto *line = new QHBoxLayout;
    line->setSpacing(10);
    if (leading != nullptr) {
        leading->setParent(row);
        line->addWidget(leading, 0, Qt::AlignVCenter);
    }
    slider->setParent(row);
    line->addWidget(slider, 1);
    if (trailing != nullptr) {
        trailing->setParent(row);
        line->addWidget(trailing, 0, Qt::AlignVCenter);
    }
    layout->addLayout(line);
    if (lower != nullptr && upper != nullptr) {
        auto *ends = new QHBoxLayout;
        *lower = MakeLabel("rowHint", row);
        *upper = MakeLabel("rowHint", row);
        ends->addWidget(*lower);
        ends->addStretch(1);
        ends->addWidget(*upper);
        layout->addLayout(ends);
    }
    return row;
}

// The General page's dropdowns and buttons share one width, so their left edges line up.
constexpr int kTrailingWidth = 170;

// The receiving range in words: the RSSI floor is a dBm figure people cannot place.
QString DistanceName(int value)
{
    if (value <= 62) {
        return QCoreApplication::translate("Gui::SettingsWindow", "Near");
    }
    if (value <= 80) {
        return QCoreApplication::translate("Gui::SettingsWindow", "Medium");
    }
    return QCoreApplication::translate("Gui::SettingsWindow", "Far");
}

QWidget *MakePage(QVBoxLayout *&layout)
{
    auto *page = new QWidget;
    page->setObjectName("settingsPage");
    layout = new QVBoxLayout{page};
    layout->setContentsMargins(0, 0, 0, 0);
    layout->setSpacing(4);
    return page;
}

QScrollArea *MakeScrollArea(const QString &objectName, QWidget *content, QWidget *parent)
{
    auto *scroll = new QScrollArea{parent};
    scroll->setObjectName(objectName);
    scroll->setProperty("cssClass", "settingsScroll");
    scroll->setFrameShape(QFrame::NoFrame);
    scroll->setWidgetResizable(true);
    scroll->setHorizontalScrollBarPolicy(Qt::ScrollBarAlwaysOff);
    // A stable gutter: the content does not shift when a page starts to scroll.
    scroll->setVerticalScrollBarPolicy(Qt::ScrollBarAlwaysOn);
    scroll->setWidget(content);
    ScrollBar::Attach(scroll);
    return scroll;
}

// The first visible row of a card has no divider above it.
void RelayoutSeparators(std::initializer_list<std::pair<QWidget *, QWidget *>> rows)
{
    bool any = false;
    for (const auto &[row, separator] : rows) {
        const bool shown = !row->isHidden();
        if (separator != nullptr) {
            separator->setVisible(shown && any);
        }
        any = any || shown;
    }
}

int Snap(int value, int step, int minimum)
{
    return minimum + static_cast<int>(std::lround(double(value - minimum) / step)) * step;
}

QLabel *MakeIcon(const char *body, const QString &viewBox, const QSize &size, QWidget *parent)
{
    auto *icon = new QLabel{parent};
    icon->setFixedSize(size);
    icon->setProperty("svgBody", QString::fromUtf8(body));
    icon->setProperty("svgViewBox", viewBox);
    return icon;
}

void PaintIcon(QLabel *icon, const QColor &color, qreal stroke)
{
    icon->setPixmap(SvgPixmap(
        icon->property("svgBody").toString(), icon->property("svgViewBox").toString(), color,
        stroke, icon->size(), icon->devicePixelRatioF()));
}

} // namespace

SettingsWindow::SettingsWindow(
    std::function<int()> getCurrentLocaleIndex, Core::QuickConnect::Controller &quickConnect,
    QWidget *parent)
    : QDialog{parent}, _getCurrentLocaleIndex{std::move(getCurrentLocaleIndex)},
      _quickConnect{quickConnect}
{
    setObjectName("SettingsWindow");
    // The prototype draws its own title bar; Windows keeps the frame's shadow, rounded corners
    // and snapping (see FramelessFrame).
    setWindowFlags(Qt::Window | Qt::FramelessWindowHint | Qt::WindowMinimizeButtonHint);
    setMinimumSize(380, 480);
    resize(400, 600);

    auto *outer = new QVBoxLayout{this};
    outer->setContentsMargins(0, 0, 0, 0);
    outer->setSpacing(0);
    _titleBar = new TitleBar{this};
    outer->addWidget(_titleBar);
    _frame = std::make_unique<FramelessFrame>(this, _titleBar, true);

    // Home
    auto *homeContent = new QWidget;
    homeContent->setObjectName("settingsHome");
    BuildHome(homeContent);
    _homeScroll = MakeScrollArea("homeScrollArea", homeContent, nullptr);

    // A category: the breadcrumb scrolls with its page, as in the prototype.
    auto *pageView = new QWidget;
    pageView->setObjectName("pageView");
    pageView->setAttribute(Qt::WA_StyledBackground); // opaque: it slides over the home page
    auto *pageViewLayout = new QVBoxLayout{pageView};
    pageViewLayout->setContentsMargins(0, 0, 0, 0);
    auto *pageContent = new QWidget;
    pageContent->setObjectName("pageContent");
    auto *pageLayout = new QVBoxLayout{pageContent};
    pageLayout->setContentsMargins(16, 0, 4, 20);
    pageLayout->setSpacing(0);
    auto *crumb = new QWidget{pageContent};
    auto *crumbLayout = new QHBoxLayout{crumb};
    crumbLayout->setContentsMargins(2, 4, 2, 12);
    crumbLayout->setSpacing(8);
    _crumbHome = new QPushButton{crumb};
    _crumbHome->setProperty("cssClass", "crumbRoot");
    _crumbHome->setAutoDefault(false);
    _crumbHome->setCursor(Qt::PointingHandCursor);
    _crumbHome->setFocusPolicy(Qt::TabFocus);
    _crumbArrow = MakeIcon(Icons::kChevron, "0 0 12 12", QSize{10, 10}, crumb);
    _crumbTitle = MakeLabel("crumbCurrent", crumb, "lbPageTitle");
    crumbLayout->addWidget(_crumbHome, 0, Qt::AlignBaseline);
    crumbLayout->addWidget(_crumbArrow, 0, Qt::AlignVCenter);
    crumbLayout->addWidget(_crumbTitle, 1, Qt::AlignBaseline);
    pageLayout->addWidget(crumb);

    _pages = new QStackedWidget{pageContent};
    _pages->setObjectName("pages");
    for (auto *page :
         {BuildPressAndHold(), BuildListening(), BuildAccessibility(), BuildPlayback(),
          BuildBatteryDisplay(), BuildConnection(), BuildGeneral(), BuildAbout(),
          BuildAirPodsInfo()})
    {
        _pages->addWidget(page);
        // Only the open page counts toward the stack's size (see ShowPage).
        page->setSizePolicy(QSizePolicy::Ignored, QSizePolicy::Ignored);
    }
    pageLayout->addWidget(_pages);
    pageLayout->addStretch(1);
    _pageScroll = MakeScrollArea("pagesScrollArea", pageContent, pageView);
    pageViewLayout->addWidget(_pageScroll);

    _slide = new SlideView{_homeScroll, pageView, this};
    outer->addWidget(_slide, 1);

    connect(_titleBar, &TitleBar::BackClicked, this, [this] { ShowPage(Page::Home, true); });
    connect(_titleBar, &TitleBar::MinimizeClicked, this, [this] { showMinimized(); });
    connect(_titleBar, &TitleBar::CloseClicked, this, [this] { close(); });
    connect(_crumbHome, &QPushButton::clicked, this, [this] { ShowPage(Page::Home, true); });
    for (size_t i = 0; i < _nav.size(); ++i) {
        const auto page = static_cast<Page>(i + 1);
        connect(_nav[i], &QAbstractButton::clicked, this, [this, page] { ShowPage(page, true); });
    }

    for (const auto &locale : Utils::AvailableLocales()) {
        const auto displayName = locale.language() == QLocale::English
                                     ? QStringLiteral("English")
                                     : locale.nativeLanguageName();
        _cbLanguages->addItem(displayName);
    }
    _cbLanguages->addItem("...");

    _updateSpin = new QVariantAnimation{this};
    _updateSpin->setStartValue(0.0);
    _updateSpin->setEndValue(720.0);
    _updateSpin->setDuration(1400);
    _updateSpin->setEasingCurve(QEasingCurve::InOutCubic);
    connect(_updateSpin, &QVariantAnimation::valueChanged, this, [this](const QVariant &value) {
        _pbCheckUpdate->SetIconRotation(value.toReal());
    });
    connect(_updateSpin, &QVariantAnimation::finished, this, [this] {
        if (_updateCheck == UpdateCheck::Checking) {
            _updateSpin->start(); // keep turning until the answer arrives
        }
    });
    _updateReset = new QTimer{this};
    _updateReset->setSingleShot(true);
    _updateReset->setInterval(2500);
    connect(_updateReset, &QTimer::timeout, this, [this] { SetUpdateCheck(UpdateCheck::Idle); });

    ApplyTheme();
    Retranslate();
    connect(&Theme::Manager::Instance(), &Theme::Manager::Changed, this, [this] { ApplyTheme(); });

    connect(&_quickConnect, &Core::QuickConnect::Controller::DevicesChanged, this, [this] {
        UpdateQuickConnectDevices(GetCurrent());
    });

    Update(GetCurrent(), false);
    ConnectSettings();
    UpdateAirPods();
}

SettingsWindow::~SettingsWindow() = default;

void SettingsWindow::AddAapNotice(QVBoxLayout *layout, QWidget *parent)
{
    AapNotice notice;
    notice.frame = new QFrame{parent};
    notice.frame->setProperty("cssClass", "aapNotice");
    notice.frame->setObjectName("aapNotice");
    auto *column = new QVBoxLayout{notice.frame};
    column->setContentsMargins(14, 10, 10, 10);
    column->setSpacing(6);
    auto *row = new QHBoxLayout;
    row->setSpacing(12);
    notice.text = new QLabel{notice.frame};
    notice.text->setWordWrap(true);
    row->addWidget(notice.text, 1);
    notice.repair = new Button{notice.frame};
    notice.repair->SetKind(Button::Kind::Accent);
    row->addWidget(notice.repair, 0, Qt::AlignVCenter);
    notice.more = new Button{notice.frame};
    notice.more->SetKind(Button::Kind::Standard);
    notice.more->setObjectName("aapNoticeMore");
    row->addWidget(notice.more, 0, Qt::AlignVCenter);
    column->addLayout(row);
    // The longer answer stays folded until asked for, so the notice says its one thing once.
    notice.detail = new QLabel{notice.frame};
    notice.detail->setWordWrap(true);
    notice.detail->setProperty("cssClass", "rowHint");
    notice.detail->hide();
    column->addWidget(notice.detail);
    connect(notice.repair, &QPushButton::clicked, this, [this] {
        for (auto &each : _aapNotices) {
            each.repair->setEnabled(false);
        }
        emit AapRepairRequested();
    });
    connect(notice.more, &QPushButton::clicked, this, [this, detail = notice.detail] {
        detail->setVisible(!detail->isVisible());
    });
    notice.frame->hide();
    layout->addWidget(notice.frame);
    _aapNotices.push_back(notice);
}

void SettingsWindow::BuildHome(QWidget *home)
{
    auto *layout = new QVBoxLayout{home};
    layout->setContentsMargins(16, 4, 4, 20);
    layout->setSpacing(4);

    _deviceCard = new DeviceCard{home};
    layout->addWidget(_deviceCard);
    AddAapNotice(layout, home);

    _noiseCard = MakeCard(home);
    _noiseCard->setObjectName("noiseControlCard");
    auto *noiseLayout = static_cast<QVBoxLayout *>(_noiseCard->layout());
    noiseLayout->setContentsMargins(10, 10, 10, 10);
    noiseLayout->setSpacing(8);
    _noiseTitle = MakeLabel("cardCaption", _noiseCard);
    noiseLayout->addWidget(_noiseTitle);
    _noiseControl = new NoiseControl{_noiseCard};
    _noiseControl->setObjectName("noiseControl");
    noiseLayout->addWidget(_noiseControl);
    _noiseHint = MakeHint(_noiseCard, "lbNoiseControlHint");
    noiseLayout->addWidget(_noiseHint);
    layout->addWidget(_noiseCard);
    connect(_noiseControl, &NoiseControl::Activated, this, [this](int index) {
        emit ListeningModeRequested(static_cast<Core::Aap::ListeningMode>(index + 1));
    });

    const std::array icons{
        Icons::kPress,    Icons::kListening, Icons::kAccessibility,
        Icons::kPlayback, Icons::kBattery,   Icons::kConnection,
        Icons::kGeneral,  Icons::kAbout,     Icons::kEarbuds,
    };
    for (size_t i = 0; i < _nav.size(); ++i) {
        _nav[i] = new NavRow{icons[i], home};
    }

    // Groups: a 13px title 6px above its card, 14px between groups.
    const auto addGroup = [&](QLabel **title, std::initializer_list<size_t> rows) {
        const size_t first = *rows.begin(), last = *(rows.end() - 1);
        layout->addSpacing(10);
        if (title != nullptr) {
            *title = MakeLabel("sectionTitle", home);
            layout->addWidget(*title);
            layout->addSpacing(2);
        }
        auto *card = MakeCard(home);
        for (const size_t i : rows) {
            if (i != first) {
                card->layout()->addWidget(MakeDivider(card));
            }
            card->layout()->addWidget(_nav[i]);
            _nav[i]->SetEdge(static_cast<RowEdge>(
                (i == first ? static_cast<int>(RowEdge::Top) : 0) |
                (i == last ? static_cast<int>(RowEdge::Bottom) : 0)));
        }
        layout->addWidget(card);
    };
    addGroup(&_groupAirPods, {0, 1, 2, 8});
    addGroup(&_groupThisPc, {3, 4, 5, 6});
    addGroup(nullptr, {7});
    layout->addStretch(1);
}

QWidget *SettingsWindow::BuildPressAndHold()
{
    QVBoxLayout *layout{nullptr};
    auto *page = MakePage(layout);
    AddAapNotice(layout, page);

    auto *card = MakeCard(page);
    card->setObjectName("cardPressAndHold");
    auto *head = new QWidget{card};
    auto *headLayout = new QVBoxLayout{head};
    headLayout->setContentsMargins(16, 12, 16, 8);
    headLayout->setSpacing(1);
    _cycleTitle = MakeLabel(nullptr, head);
    _cycleDescription = MakeHint(head);
    headLayout->addWidget(_cycleTitle);
    headLayout->addWidget(_cycleDescription);
    card->layout()->addWidget(head);
    for (size_t i = 0; i < _cycleModes.size(); ++i) {
        const auto mode = static_cast<Core::Aap::ListeningMode>(i + 1);
        card->layout()->addWidget(MakeDivider(card));
        _cycleModes[i] = new CheckRow{Icons::kModes[i], card};
        _cycleModes[i]->setObjectName(QString{"cbCycleMode%1"}.arg(i + 1));
        card->layout()->addWidget(_cycleModes[i]);
        connect(_cycleModes[i], &QAbstractButton::clicked, this, [this, mode](bool checked) {
            OnCycleModeToggled(mode, checked);
        });
    }
    card->layout()->addWidget(MakeDivider(card));
    _cycleFooter = new CycleFooter{card};
    _cycleFooter->setObjectName("lbCycleOrder");
    card->layout()->addWidget(_cycleFooter);
    layout->addWidget(card);

    _durationBox = new QComboBox;
    _durationBox->setObjectName("cbPressAndHoldDuration");
    MakeDropdown(_durationBox, 120);
    for (int i = 0; i < 3; ++i) {
        _durationBox->addItem({});
    }
    _durationCard = MakeCard(page);
    _durationCard->layout()->addWidget(
        MakeRow(_durationCard, _durationTitle, &_durationDescription, _durationBox));
    layout->addWidget(_durationCard);
    connect(_durationBox, qOverload<int>(&QComboBox::activated), this, [this](int index) {
        emit PressAndHoldDurationRequested(static_cast<uint8_t>(index));
        UpdateSummaries();
    });

    layout->addStretch(1);
    return page;
}

QWidget *SettingsWindow::BuildListening()
{
    QVBoxLayout *layout{nullptr};
    auto *page = MakePage(layout);
    AddAapNotice(layout, page);
    _listeningCard = MakeCard(page);

    _strengthSlider = new Slider;
    _strengthSlider->setObjectName("hsAdaptiveStrength");
    _strengthSlider->setRange(0, 100);
    _strengthSlider->setSingleStep(25);
    _strengthSlider->setPageStep(25);
    _strengthSlider->SetStep(25);
    _strengthRow = MakeSliderRow(
        _listeningCard, _strengthSlider, _strengthTitle, _strengthDescription, _strengthValue,
        &_strengthMore, &_strengthLess);
    _listeningCard->layout()->addWidget(_strengthRow);

    const auto addToggle = [this](
                               AapRow &row, QLabel *&title, QLabel *&description, Toggle *&toggle,
                               const QString &name, auto signal) {
        row.separator = MakeDivider(_listeningCard);
        _listeningCard->layout()->addWidget(row.separator);
        toggle = new Toggle;
        toggle->setObjectName(name);
        row.row = MakeRow(_listeningCard, title, &description, toggle);
        _listeningCard->layout()->addWidget(row.row);
        connect(toggle, &QCheckBox::clicked, this, [this, signal](bool checked) {
            emit(this->*signal)(checked);
        });
    };
    addToggle(
        _personalizedRow, _personalizedTitle, _personalizedDescription, _personalizedSwitch,
        "cbPersonalizedVolume", &SettingsWindow::PersonalizedVolumeRequested);
    addToggle(
        _conversationRow, _conversationTitle, _conversationDescription, _conversationSwitch,
        "cbConversationAwareness", &SettingsWindow::ConversationAwarenessRequested);
    addToggle(
        _sleepRow, _sleepTitle, _sleepDescription, _sleepSwitch, "cbSleepDetection",
        &SettingsWindow::SleepDetectionRequested);
    layout->addWidget(_listeningCard);
    layout->addStretch(1);

    connect(_strengthSlider, &QSlider::valueChanged, this, [this](int value) {
        const int snapped = Snap(value, 25, 0);
        if (snapped != value) {
            _strengthSlider->setValue(snapped);
            return;
        }
        _strengthValue->setText(QString::number(value));
        if (_trigger && !_strengthSlider->isSliderDown()) {
            emit AdaptiveStrengthRequested(static_cast<uint8_t>(value));
        }
    });
    connect(_strengthSlider, &QSlider::sliderReleased, this, [this] {
        emit AdaptiveStrengthRequested(static_cast<uint8_t>(_strengthSlider->value()));
    });
    return page;
}

QWidget *SettingsWindow::BuildAccessibility()
{
    QVBoxLayout *layout{nullptr};
    auto *page = MakePage(layout);
    AddAapNotice(layout, page);
    _accessCard = MakeCard(page);

    _oneBudSwitch = new Toggle;
    _oneBudSwitch->setObjectName("cbOneBudNoiseCancellation");
    _oneBudRow.row = MakeRow(_accessCard, _oneBudTitle, &_oneBudDescription, _oneBudSwitch);
    _accessCard->layout()->addWidget(_oneBudRow.row);
    connect(_oneBudSwitch, &QCheckBox::clicked, this, [this](bool checked) {
        emit OneBudNoiseCancellationRequested(checked);
    });

    _toneRow.separator = MakeDivider(_accessCard);
    _accessCard->layout()->addWidget(_toneRow.separator);
    _toneSlider = new Slider;
    _toneSlider->setObjectName("hsToneVolume");
    _toneSlider->setRange(20, 100);
    _toneSlider->setSingleStep(20);
    _toneSlider->setPageStep(20);
    _toneSlider->SetStep(20);
    _toneSlider->SetFormatter([](int value) { return QString{"%1%"}.arg(value); });
    auto *quiet = MakeIcon(Icons::kSpeaker, "0 0 16 16", QSize{16, 16}, nullptr);
    auto *loud = MakeIcon(Icons::kSpeakerLoud, "0 0 18 16", QSize{18, 16}, nullptr);
    quiet->setObjectName("toneQuietIcon");
    loud->setObjectName("toneLoudIcon");
    _toneRow.row = MakeSliderRow(
        _accessCard, _toneSlider, _toneTitle, _toneDescription, _toneValue, nullptr, nullptr, quiet,
        loud);
    _accessCard->layout()->addWidget(_toneRow.row);
    layout->addWidget(_accessCard);
    layout->addStretch(1);

    connect(_toneSlider, &QSlider::valueChanged, this, [this](int value) {
        const int snapped = Snap(value, 20, 20);
        if (snapped != value) {
            _toneSlider->setValue(snapped);
            return;
        }
        _toneValue->setText(QString{"%1%"}.arg(value));
        if (_trigger && !_toneSlider->isSliderDown()) {
            emit ToneVolumeRequested(static_cast<uint8_t>(value));
        }
    });
    connect(_toneSlider, &QSlider::sliderReleased, this, [this] {
        emit ToneVolumeRequested(static_cast<uint8_t>(_toneSlider->value()));
    });
    return page;
}

QWidget *SettingsWindow::BuildPlayback()
{
    QVBoxLayout *layout{nullptr};
    auto *page = MakePage(layout);
    auto *card = MakeCard(page);
    card->setObjectName("cardPlayback");
    _cbAutoEarDetection = new Toggle;
    _cbAutoEarDetection->setObjectName("cbAutoEarDetection");
    card->layout()->addWidget(MakeRow(
        card, _lbAutoEarDetection, &_lbDescAutoEarDetection, _cbAutoEarDetection,
        "lbAutoEarDetection", "lbDescAutoEarDetection"));
    card->layout()->addWidget(MakeDivider(card));
    _cbLowAudioLatency = new Toggle;
    _cbLowAudioLatency->setObjectName("cbLowAudioLatency");
    card->layout()->addWidget(MakeRow(
        card, _lbLowAudioLatency, &_lbDescLowAudioLatency, _cbLowAudioLatency, "lbLowAudioLatency",
        "lbDescLowAudioLatency"));
    layout->addWidget(card);
    layout->addStretch(1);
    return page;
}

QWidget *SettingsWindow::BuildBatteryDisplay()
{
    QVBoxLayout *layout{nullptr};
    auto *page = MakePage(layout);
    auto *card = MakeCard(page);
    card->setObjectName("cardBatteryDisplay");
    _cbTaskbarBattery = new QComboBox;
    _cbTaskbarBattery->setObjectName("cbTaskbarBattery");
    _cbTrayIconBattery = new QComboBox;
    _cbTrayIconBattery->setObjectName("cbTrayIconBattery");
    MakeDropdown(_cbTaskbarBattery, 130);
    MakeDropdown(_cbTrayIconBattery, 130);
    for (int i = 0; i < 3; ++i) {
        _cbTaskbarBattery->addItem({});
        _cbTrayIconBattery->addItem({});
    }
    card->layout()->addWidget(MakeRow(card, _lbTaskbar, nullptr, _cbTaskbarBattery, "lbTaskbar"));
    card->layout()->addWidget(MakeDivider(card));
    card->layout()->addWidget(
        MakeRow(card, _lbTrayIcon, nullptr, _cbTrayIconBattery, "lbTrayIcon"));
    card->layout()->addWidget(MakeDivider(card));
    _cbLidPopup = new Toggle;
    _cbLidPopup->setObjectName("cbLidPopup");
    card->layout()->addWidget(
        MakeRow(card, _lbLidPopup, &_lbDescLidPopup, _cbLidPopup, "lbLidPopup", "lbDescLidPopup"));
    card->layout()->addWidget(MakeDivider(card));
    _cbLowBattery = new Toggle;
    _cbLowBattery->setObjectName("cbLowBatteryNotification");
    card->layout()->addWidget(MakeRow(
        card, _lbLowBattery, &_lbDescLowBattery, _cbLowBattery, "lbLowBatteryNotification",
        "lbDescLowBatteryNotification"));
    layout->addWidget(card);
    layout->addStretch(1);
    return page;
}

QWidget *SettingsWindow::BuildConnection()
{
    QVBoxLayout *layout{nullptr};
    auto *page = MakePage(layout);
    auto *card = MakeCard(page);
    card->setObjectName("cardTrayQuickConnect");

    auto *deviceRow = new QWidget{card};
    auto *deviceLayout = new QVBoxLayout{deviceRow};
    deviceLayout->setContentsMargins(16, 12, 16, 12);
    deviceLayout->setSpacing(8);
    _lbQuickConnectDevice = MakeLabel(nullptr, deviceRow, "lbQuickConnectDevice");
    _cbTrayQuickConnectDevice = new QComboBox{deviceRow};
    _cbTrayQuickConnectDevice->setObjectName("cbTrayQuickConnectDevice");
    MakeDropdown(_cbTrayQuickConnectDevice, 120);
    _cbTrayQuickConnectDevice->setSizeAdjustPolicy(
        QComboBox::AdjustToMinimumContentsLengthWithIcon);
    _cbTrayQuickConnectDevice->setMinimumContentsLength(12);
    _cbTrayQuickConnectDevice->setSizePolicy(QSizePolicy::Expanding, QSizePolicy::Fixed);
    deviceLayout->addWidget(_lbQuickConnectDevice);
    deviceLayout->addWidget(_cbTrayQuickConnectDevice);
    _pbOpenBluetooth = new Button{deviceRow};
    _pbOpenBluetooth->setObjectName("pbOpenBluetooth");
    _pbOpenBluetooth->SetKind(Button::Kind::Standard);
    _pbOpenBluetooth->hide();
    deviceLayout->addWidget(_pbOpenBluetooth, 0, Qt::AlignLeft);
    connect(_pbOpenBluetooth, &QPushButton::clicked, this, [] {
        QDesktopServices::openUrl(QUrl{QStringLiteral("ms-settings:bluetooth")});
    });
    card->layout()->addWidget(deviceRow);

    card->layout()->addWidget(MakeDivider(card));
    _cbTrayQuickConnectEnabled = new Toggle;
    _cbTrayQuickConnectEnabled->setObjectName("cbTrayQuickConnectEnabled");
    card->layout()->addWidget(MakeRow(
        card, _lbTrayQuickConnect, &_lbDescTrayQuickConnect, _cbTrayQuickConnectEnabled,
        "lbTrayQuickConnect", "lbDescTrayQuickConnect"));
    card->layout()->addWidget(MakeDivider(card));
    _cbAudioAutoConnectEnabled = new Toggle;
    _cbAudioAutoConnectEnabled->setObjectName("cbAudioAutoConnectEnabled");
    card->layout()->addWidget(MakeRow(
        card, _lbAudioAutoConnect, &_lbDescAudioAutoConnect, _cbAudioAutoConnectEnabled,
        "lbAudioAutoConnect", "lbDescAudioAutoConnect"));

    // The receiving range ends the same card, as in the prototype.
    card->layout()->addWidget(MakeDivider(card));
    _hsMaxReceivingRange = new Slider;
    _hsMaxReceivingRange->setObjectName("hsMaxReceivingRange");
    _hsMaxReceivingRange->setRange(50, 100);
    _hsMaxReceivingRange->SetFormatter([](int value) { return DistanceName(value); });
    card->layout()->addWidget(MakeSliderRow(
        card, _hsMaxReceivingRange, _lbRange, _lbDescRange, _lbRangeValue, &_lbRangeNear,
        &_lbRangeFar));
    layout->addWidget(card);
    layout->addStretch(1);
    return page;
}

QWidget *SettingsWindow::BuildGeneral()
{
    QVBoxLayout *layout{nullptr};
    auto *page = MakePage(layout);
    auto *card = MakeCard(page);
    _cbAppearanceMode = new QComboBox;
    _cbAppearanceMode->setObjectName("cbAppearanceMode");
    MakeDropdown(_cbAppearanceMode, kTrailingWidth);
    _cbAppearanceMode->setFixedWidth(kTrailingWidth); // one edge for the card's controls (F21)
    // The prototype's order: Light, Dark, then the system's; the data is the AppearanceMode.
    for (const auto mode : {AppearanceMode::Light, AppearanceMode::Dark, AppearanceMode::System}) {
        _cbAppearanceMode->addItem({}, static_cast<int>(mode));
    }
    card->layout()->addWidget(
        MakeRow(card, _lbAppearance, nullptr, _cbAppearanceMode, "lbAppearance"));
    card->layout()->addWidget(MakeDivider(card));
    _cbLanguages = new QComboBox;
    _cbLanguages->setObjectName("cbLanguages");
    MakeDropdown(_cbLanguages, kTrailingWidth);
    _cbLanguages->setFixedWidth(kTrailingWidth);
    card->layout()->addWidget(MakeRow(card, _lbLanguage, nullptr, _cbLanguages, "lbLanguage"));
    card->layout()->addWidget(MakeDivider(card));
    _cbAutoRun = new Toggle;
    _cbAutoRun->setObjectName("cbAutoRun");
    card->layout()->addWidget(MakeRow(card, _lbAutoRun, nullptr, _cbAutoRun, "lbAutoRun"));
    layout->addWidget(card);

    _troubleshootingTitle = MakeLabel("sectionTitle", page);
    layout->addSpacing(10);
    layout->addWidget(_troubleshootingTitle);
    layout->addSpacing(2);
    auto *trouble = MakeCard(page);
    const auto makeButton = [](const QString &name, const char *icon, Button::Kind kind) {
        auto *button = new Button;
        button->setObjectName(name);
        button->SetIcon(icon);
        button->SetKind(kind);
        // One width for the page's trailing controls, so their left edges line up.
        button->setMinimumWidth(kTrailingWidth);
        return button;
    };
    _pbOpenLogsDirectory =
        makeButton("pbOpenLogsDirectory", Icons::kFolder, Button::Kind::Standard);
    _pbRestoreDefaults = makeButton("pbRestoreDefaults", Icons::kRestore, Button::Kind::Standard);
    _pbUnbind = makeButton("pbUnbind", Icons::kUnlink, Button::Kind::Danger);
    trouble->layout()->addWidget(
        MakeRow(trouble, _lbLogs, nullptr, _pbOpenLogsDirectory, "lbLogs"));
    trouble->layout()->addWidget(MakeDivider(trouble));
    trouble->layout()->addWidget(
        MakeRow(trouble, _lbRestore, nullptr, _pbRestoreDefaults, "lbRestore"));
    trouble->layout()->addWidget(MakeDivider(trouble));
    trouble->layout()->addWidget(
        MakeRow(trouble, _lbUnbind, &_lbDescUnbind, _pbUnbind, "lbUnbind", "lbDescUnbind"));
    layout->addWidget(trouble);

#if defined APD_DEBUG
    auto *debug = MakeCard(page);
    auto *debugRow = new QWidget{debug};
    auto *debugLayout = new QVBoxLayout{debugRow};
    debugLayout->setContentsMargins(16, 12, 16, 12);
    _cbAdvOverride = new QCheckBox{QStringLiteral("Override advertisements"), debugRow};
    _cbAdvOverride->setObjectName("cbAdvOverride");
    _teAdvOverride = new QTextEdit{debugRow};
    _teAdvOverride->setObjectName("teAdvOverride");
    _teAdvOverride->setMinimumHeight(100);
    debugLayout->addWidget(_cbAdvOverride);
    debugLayout->addWidget(_teAdvOverride);
    debug->layout()->addWidget(debugRow);
    layout->addSpacing(10);
    layout->addWidget(debug);
    connect(_cbAdvOverride, &QCheckBox::toggled, this, [this] { UpdateAdvOverride(); });
    connect(_teAdvOverride, &QTextEdit::textChanged, this, [this] { UpdateAdvOverride(); });
#endif

    layout->addStretch(1);
    return page;
}

QWidget *SettingsWindow::BuildAirPodsInfo()
{
    QVBoxLayout *layout{nullptr};
    auto *page = MakePage(layout);
    AddAapNotice(layout, page);
    auto *card = MakeCard(page);
    card->setObjectName("cardAirPodsInfo");

    _nameValue = MakeLabel("secondary", nullptr, "lbAirPodsName");
    // The three values come from the AirPods themselves: never lay them out as markup.
    _nameValue->setTextFormat(Qt::PlainText);
    _nameValue->setTextInteractionFlags(Qt::TextSelectableByMouse);
    card->layout()->addWidget(MakeRow(card, _nameTitle, nullptr, _nameValue));
    card->layout()->addWidget(MakeDivider(card));
    _modelValue = MakeLabel("secondary", nullptr, "lbAirPodsModel");
    _modelValue->setTextFormat(Qt::PlainText);
    _modelValue->setTextInteractionFlags(Qt::TextSelectableByMouse);
    card->layout()->addWidget(MakeRow(card, _modelTitle, nullptr, _modelValue));
    card->layout()->addWidget(MakeDivider(card));
    _firmwareValue = MakeLabel("secondary", nullptr, "lbAirPodsFirmware");
    _firmwareValue->setTextFormat(Qt::PlainText);
    _firmwareValue->setTextInteractionFlags(Qt::TextSelectableByMouse);
    card->layout()->addWidget(MakeRow(card, _firmwareTitle, nullptr, _firmwareValue));
    layout->addWidget(card);
    layout->addStretch(1);
    return page;
}

QWidget *SettingsWindow::BuildAbout()
{
    QVBoxLayout *layout{nullptr};
    auto *page = MakePage(layout);

    auto *card = MakeCard(page);
    auto *head = new QWidget{card};
    auto *headLayout = new QVBoxLayout{head};
    headLayout->setContentsMargins(16, 20, 16, 20);
    headLayout->setSpacing(6);
    auto *icon = new QLabel{head};
    icon->setPixmap(qApp->windowIcon().pixmap(QSize{48, 48}, devicePixelRatioF()));
    icon->setAlignment(Qt::AlignHCenter);
    _lbAppName = MakeLabel("appName", head, "lbAppName");
    _lbAppName->setText(QStringLiteral("AirPodsDesktop"));
    _lbAppName->setAlignment(Qt::AlignHCenter);
    _lbVersion = MakeLabel("secondary", head, "lbVersion");
    _lbVersion->setAlignment(Qt::AlignHCenter);
    _pbCheckUpdate = new Button{head};
    _pbCheckUpdate->setObjectName("pbCheckUpdate");
    _pbCheckUpdate->SetIcon(Icons::kUpdate);
    _pbCheckUpdate->SetKind(Button::Kind::Accent);
    headLayout->addWidget(icon);
    headLayout->addSpacing(4);
    headLayout->addWidget(_lbAppName);
    headLayout->addWidget(_lbVersion);
    headLayout->addSpacing(8);
    headLayout->addWidget(_pbCheckUpdate, 0, Qt::AlignHCenter);
    card->layout()->addWidget(head);
    layout->addWidget(card);
    connect(_pbCheckUpdate, &QPushButton::clicked, this, [this] { CheckForUpdates(); });

    auto *links = MakeCard(page);
    const auto makeLink = [&](QPushButton *&row, QLabel *&title, const char *value, const char *url,
                              const QString &name) {
        row = new QPushButton{links};
        row->setObjectName(name);
        row->setProperty("cssClass", "linkRow");
        row->setCursor(Qt::PointingHandCursor);
        row->setAutoDefault(false);
        row->setToolTip(QString::fromUtf8(url));
        auto *rowLayout = new QHBoxLayout{row};
        rowLayout->setContentsMargins(16, 0, 16, 0);
        title = MakeLabel(nullptr, row);
        auto *accent = MakeLabel("accentValue", row);
        accent->setText(QString::fromUtf8(value));
        for (auto *label : {title, accent}) {
            label->setAttribute(Qt::WA_TransparentForMouseEvents);
        }
        rowLayout->addWidget(title, 1);
        rowLayout->addWidget(accent);
        connect(row, &QPushButton::clicked, this, [url] {
            QDesktopServices::openUrl(QUrl{QString::fromUtf8(url)});
        });
        links->layout()->addWidget(row);
    };
    makeLink(_rowSource, _lbSource, "GitHub", Config::UrlRepository, "rowSource");
    links->layout()->addWidget(MakeDivider(links));
    makeLink(_rowLicense, _lbLicense, "GPLv3", Config::UrlLicense, "rowLicense");
    links->layout()->addWidget(MakeDivider(links));
    auto *libraries = new QWidget{links};
    auto *librariesLayout = new QVBoxLayout{libraries};
    librariesLayout->setContentsMargins(16, 12, 16, 12);
    librariesLayout->setSpacing(4);
    _lbLibrariesTitle = MakeLabel(nullptr, libraries);
    _lbLibraries = MakeHint(libraries, "lbLibraries");
    _lbLibraries->setText(QString::fromUtf8(kLibraries));
    _lbTranslators = MakeHint(libraries, "lbTranslators");
    librariesLayout->addWidget(_lbLibrariesTitle);
    librariesLayout->addWidget(_lbLibraries);
    librariesLayout->addWidget(_lbTranslators);
    links->layout()->addWidget(libraries);
    layout->addWidget(links);

    _lbCopyright = MakeLabel("copyright", page, "lbCopyright");
    _lbCopyright->setAlignment(Qt::AlignHCenter);
    _lbCopyright->setText(QStringLiteral("Copyright © 2021-2022 SpriteOvO"));
    layout->addSpacing(4);
    layout->addWidget(_lbCopyright);
    layout->addStretch(1);
    return page;
}

void SettingsWindow::ConnectSettings()
{
    const auto onToggle = [this](QCheckBox *box, auto apply) {
        connect(box, &QCheckBox::toggled, this, [this, apply](bool checked) {
            if (_trigger) {
                apply(checked);
            }
        });
    };
    onToggle(_cbAutoRun, [](bool checked) { ModifiableAccess()->auto_run = checked; });
    onToggle(_cbTrayQuickConnectEnabled, [](bool checked) {
        ModifiableAccess()->tray_quick_connect_enabled = checked;
    });
    onToggle(_cbAudioAutoConnectEnabled, [](bool checked) {
        ModifiableAccess()->audio_auto_connect_enabled = checked;
    });
    onToggle(
        _cbLowAudioLatency, [](bool checked) { ModifiableAccess()->low_audio_latency = checked; });
    onToggle(_cbAutoEarDetection, [](bool checked) {
        ModifiableAccess()->automatic_ear_detection = checked;
    });
    onToggle(_cbLidPopup, [](bool checked) { ModifiableAccess()->popup_on_lid_open = checked; });
    onToggle(_cbLowBattery, [](bool checked) {
        ModifiableAccess()->low_battery_notification = checked;
    });

    connect(_cbLanguages, qOverload<int>(&QComboBox::currentIndexChanged), this, [this](int index) {
        if (_trigger) {
            OnLanguageChanged(index);
        }
    });
    connect(
        _cbAppearanceMode, qOverload<int>(&QComboBox::currentIndexChanged), this,
        [this](int index) {
            if (!_trigger || index < 0) {
                return;
            }
            ModifiableAccess()->appearance_mode =
                static_cast<AppearanceMode>(_cbAppearanceMode->itemData(index).toInt());
            UpdateSummaries();
        });
    connect(
        _cbTaskbarBattery, qOverload<int>(&QComboBox::currentIndexChanged), this,
        [this](int index) {
            if (_trigger) {
                ModifiableAccess()->battery_on_taskbar = static_cast<TaskbarStatusBehavior>(index);
                UpdateSummaries();
            }
        });
    connect(
        _cbTrayIconBattery, qOverload<int>(&QComboBox::currentIndexChanged), this,
        [this](int index) {
            if (_trigger) {
                ModifiableAccess()->tray_icon_battery = static_cast<TrayIconBatteryBehavior>(index);
            }
        });
    connect(
        _cbTrayQuickConnectDevice, qOverload<int>(&QComboBox::currentIndexChanged), this,
        [this](int index) {
            if (_trigger) {
                ModifiableAccess()->tray_quick_connect_device_id =
                    _cbTrayQuickConnectDevice->itemData(index).toString();
            }
        });
    connect(_hsMaxReceivingRange, &QSlider::valueChanged, this, [this](int value) {
        _lbRangeValue->setText(DistanceName(value));
        if (_trigger) {
            ModifiableAccess()->rssi_min = -value;
        }
    });
    connect(_pbOpenLogsDirectory, &QPushButton::clicked, this, [] {
        Utils::File::OpenFileLocation(Logger::GetLogFilePath());
    });
    connect(_pbRestoreDefaults, &QPushButton::clicked, this, [this] { RestoreDefaults(); });
    connect(_pbUnbind, &QPushButton::clicked, this, [this] { ConfirmUnbind(); });
    for (auto *box : {_cbTrayQuickConnectEnabled, _cbAutoEarDetection}) {
        connect(box, &QCheckBox::toggled, this, [this] { UpdateSummaries(); });
    }
}

SettingsWindow::Page SettingsWindow::CurrentPage() const
{
    return _page;
}

void SettingsWindow::ShowPage(Page page, bool animated)
{
    _page = page;
    if (page != Page::Home) {
        const int index = static_cast<int>(page) - 1;
        for (int i = 0; i < _pages->count(); ++i) {
            const auto policy = i == index ? QSizePolicy::Preferred : QSizePolicy::Ignored;
            _pages->widget(i)->setSizePolicy(policy, policy);
        }
        _pages->setCurrentIndex(index);
        // Lay the content out now, at the viewport's width, so the scroll range fits the new
        // page at once. (adjustSize() here shrank the stack to its size hint's width whenever
        // the policies above did not change, as on opening the same page again.)
        _pages->updateGeometry();
        _pageScroll->widget()->layout()->activate();
        _crumbTitle->setText(PageTitle(page));
        _crumbTitle->setAccessibleName(PageTitle(page));
        _pageScroll->verticalScrollBar()->setValue(0);
    }
    _titleBar->SetBackVisible(page != Page::Home);
    _slide->Slide(page != Page::Home, animated);
    if (page != Page::Home) {
        _titleBar->BackButton()->setFocus();
    }
    else if (isVisible()) {
        _homeScroll->setFocus();
    }
}

QString SettingsWindow::PageTitle(Page page) const
{
    switch (page) {
    case Page::PressAndHold:
        return tr("Press and hold AirPods");
    case Page::Listening:
        return tr("Listening");
    case Page::Accessibility:
        return tr("Accessibility");
    case Page::Playback:
        return tr("Playback");
    case Page::BatteryDisplay:
        return tr("Battery display");
    case Page::Connection:
        return tr("Connection");
    case Page::General:
        return tr("General");
    case Page::About:
        return tr("About");
    case Page::AirPodsInfo:
        return tr("AirPods info");
    default:
        return QStringLiteral("AirPods");
    }
}

QString SettingsWindow::SwitchState(bool on) const
{
    return on ? tr("On", "switch state") : tr("Off", "switch state");
}

void SettingsWindow::SetLowAudioLatencyChecked(bool checked)
{
    const auto oldTrigger = _trigger;
    _trigger = false;
    _cbLowAudioLatency->setChecked(checked);
    _trigger = oldTrigger;
}

void SettingsWindow::UpdateState(const Core::AirPods::State &state)
{
    _state = state;
    UpdateAirPods();
}

void SettingsWindow::ClearState()
{
    _state.reset();
    UpdateAirPods();
}

void SettingsWindow::SetBoundDeviceName(const QString &name)
{
    _deviceCard->SetBoundName(name);
}

void SettingsWindow::SetAapAvailability(Core::Aap::Availability availability)
{
    _aapAvailability = availability;
    for (auto &notice : _aapNotices) {
        notice.repair->setEnabled(true);
    }
    UpdateAirPods();
}

void SettingsWindow::AapRepairFinished()
{
    for (auto &notice : _aapNotices) {
        notice.repair->setEnabled(true);
    }
}

void SettingsWindow::UpdateAirPods()
{
    _deviceCard->SetState(_state);
    const Core::Aap::Controls controls =
        _state.has_value() ? _state->controls : Core::Aap::Controls{};

    // The AirPods' own settings stay listed. Unknown ones are dimmed: the notice says why while
    // the channel is not up, and a row says "not reported" when it is (PRODUCT.md, principle 3).
    const bool ready = _aapAvailability == Core::Aap::Availability::Ready;
    for (auto &notice : _aapNotices) {
        notice.frame->setVisible(!ready);
        notice.text->setText(AapStatus::Reason(_aapAvailability));
        notice.repair->setVisible(AapStatus::CanRepair(_aapAvailability));
        const auto explanation = AapStatus::Explanation(_aapAvailability);
        notice.more->setVisible(!explanation.isEmpty());
        notice.detail->setText(explanation);
        if (explanation.isEmpty()) {
            notice.detail->hide();
        }
    }
    const auto describe = [ready](QLabel *description, bool known) {
        const auto base = description->property("apdBase").toString();
        description->setText(known || !ready ? base : AapStatus::NotReported());
    };

    const auto mode = controls.listeningMode;
    // Only the modes this model has; no card for a model without noise control (critique F3).
    // The supported sets are prefixes of the order, so indices stay mode - 1.
    const int modeCount =
        _state.has_value()
            ? static_cast<int>(Core::AirPods::SupportedListeningModes(_state->model, mode).size())
            : 4;
    if (modeCount != _noiseModeCount) {
        _noiseModeCount = modeCount;
        _noiseControl->SetItems(_modeNames.mid(0, _noiseModeCount));
    }
    _noiseCard->setVisible(_noiseModeCount > 0);
    _noiseControl->setEnabled(mode.has_value());
    _noiseHint->setText(AapStatus::NotReported());
    _noiseHint->setVisible(ready && !mode.has_value());
    _noiseControl->SetSelected(
        mode.has_value() ? std::optional<int>{static_cast<int>(*mode) - 1} : std::nullopt);

    // Press and hold: offered with noise control even when the AirPods do not report it, since
    // AirPods 5 applies the setting but never reports it (AapAccess.md 8.28). The picks wait here
    // until there are two to send.
    const auto hold = controls.pressAndHoldModes;
    if (hold.has_value()) {
        _pendingPressAndHold = 0;
    }
    if (_requestedPressAndHold.has_value() && (hold == _requestedPressAndHold || !ready)) {
        _requestedPressAndHold.reset();
    }
    // One source for the checks and the chain: what was sent, else what the AirPods report.
    const uint8_t shown = _requestedPressAndHold.value_or(hold.value_or(_pendingPressAndHold));
    const bool pressVisible = mode.has_value() || hold.has_value();
    for (size_t i = 0; i < _cycleModes.size(); ++i) {
        const auto bit = Core::Aap::ModeBit(static_cast<Core::Aap::ListeningMode>(i + 1));
        const bool on = (shown & bit) != 0;
        _cycleModes[i]->setChecked(on);
        _cycleModes[i]->setEnabled(pressVisible);
        const bool locked = on && std::popcount(shown) <= 2 && hold.has_value();
        _cycleModes[i]->SetLocked(locked);
        _cycleModes[i]->setToolTip(
            locked ? tr("At least two modes stay selected.")
                   : (on ? tr("Remove from the cycle") : tr("Add to the cycle")));
    }
    UpdateCycleOrder();
    const auto duration = controls.pressAndHoldDuration;
    _durationCard->setEnabled(duration.has_value());
    _durationBox->setPlaceholderText(QStringLiteral("—"));
    if (!duration.has_value()) {
        _durationBox->setCurrentIndex(-1); // shows the dash, not an invented "Default"
    }
    describe(_durationDescription, duration.has_value());
    if (duration.has_value() && *duration < 3) {
        _durationBox->setCurrentIndex(*duration);
    }

    // Listening
    const auto previousTrigger = _trigger;
    _trigger = false;
    const auto strength = controls.adaptiveStrength;
    _strengthRow->setEnabled(strength.has_value());
    describe(_strengthDescription, strength.has_value());
    if (strength.has_value() && !_strengthSlider->isSliderDown()) {
        _strengthSlider->setValue(*strength);
        _strengthValue->setText(QString::number(*strength));
    }
    const auto setToggle = [&describe](
                               AapRow &row, QLabel *description, Toggle *toggle,
                               const std::optional<bool> &value) {
        row.row->setEnabled(value.has_value());
        describe(description, value.has_value());
        if (value.has_value() && toggle->isChecked() != *value) {
            toggle->setChecked(*value);
        }
    };
    setToggle(
        _personalizedRow, _personalizedDescription, _personalizedSwitch,
        controls.personalizedVolume);
    setToggle(
        _conversationRow, _conversationDescription, _conversationSwitch,
        controls.conversationAwareness);
    setToggle(_sleepRow, _sleepDescription, _sleepSwitch, controls.sleepDetection);
    RelayoutSeparators(
        {{_strengthRow, nullptr},
         {_personalizedRow.row, _personalizedRow.separator},
         {_conversationRow.row, _conversationRow.separator},
         {_sleepRow.row, _sleepRow.separator}});
    const bool listeningVisible = strength.has_value() || controls.personalizedVolume.has_value() ||
                                  controls.conversationAwareness.has_value() ||
                                  controls.sleepDetection.has_value();

    // Accessibility
    setToggle(_oneBudRow, _oneBudDescription, _oneBudSwitch, controls.oneBudNoiseCancellation);
    const auto tone = controls.toneVolume;
    _toneRow.row->setEnabled(tone.has_value());
    describe(_toneDescription, tone.has_value());
    if (tone.has_value() && !_toneSlider->isSliderDown()) {
        _toneSlider->setValue(std::max<int>(20, *tone));
        _toneValue->setText(QString{"%1%"}.arg(*tone));
    }
    RelayoutSeparators({{_oneBudRow.row, nullptr}, {_toneRow.row, _toneRow.separator}});
    const bool accessVisible = controls.oneBudNoiseCancellation.has_value() || tone.has_value();
    _trigger = previousTrigger;

    // The AirPods' own pages stay open; each says why its settings are dimmed.
    // AirPods info: the AirPods' own device information over AAP.
    const auto info = _state.has_value() ? _state->deviceInfo : std::nullopt;
    const QString unknown = QStringLiteral("—");
    _nameValue->setText(info.has_value() ? QString::fromStdString(info->name) : unknown);
    _modelValue->setText(info.has_value() ? QString::fromStdString(info->modelNumber) : unknown);
    _firmwareValue->setText(
        info.has_value() ? QString::fromStdString(info->firmwareVersion) : unknown);
    (void)listeningVisible;
    (void)accessVisible;
    UpdateSummaries();
}

void SettingsWindow::UpdateCycleOrder()
{
    QStringList names;
    for (auto *row : _cycleModes) {
        if (row->isChecked()) {
            names.push_back(row->text());
        }
    }
    _cycleFooter->SetContent(
        tr("When held:"), names,
        _cycleWarning                        ? tr("Keep at least two")
        : _requestedPressAndHold.has_value() ? tr("Sending to your AirPods…")
                                             : QString{},
        _cycleWarning);
}

void SettingsWindow::OnCycleModeToggled(Core::Aap::ListeningMode mode, bool checked)
{
    const auto known = _state.has_value() ? _state->controls.pressAndHoldModes : std::nullopt;
    const uint8_t current = known.value_or(_pendingPressAndHold);
    const auto bit = Core::Aap::ModeBit(mode);
    const auto next = static_cast<uint8_t>(checked ? (current | bit) : (current & ~bit));
    // Like iOS: press-and-hold switches between at least two modes. A known setting keeps its
    // last two; an unknown one waits for the second pick.
    if (std::popcount(next) < 2) {
        if (!known.has_value()) {
            _pendingPressAndHold = next;
        }
        _cycleWarning = known.has_value();
        UpdateAirPods();
        return;
    }
    _cycleWarning = false;
    _pendingPressAndHold = 0;
    _requestedPressAndHold = next;
    const int serial = ++_requestSerial;
    emit PressAndHoldModesRequested(next);
    // Shown as sent until the AirPods report back; if they never do, what they last reported.
    QTimer::singleShot(4000, this, [this, serial] {
        if (serial == _requestSerial && _requestedPressAndHold.has_value()) {
            _requestedPressAndHold.reset();
            UpdateAirPods();
        }
    });
    UpdateAirPods();
}

void SettingsWindow::UpdateSummaries()
{
    const Core::Aap::Controls controls =
        _state.has_value() ? _state->controls : Core::Aap::Controls{};
    QStringList cycle;
    for (auto *row : _cycleModes) {
        if (row->isChecked()) {
            cycle.push_back(row->text());
        }
    }
    const bool ready = _aapAvailability == Core::Aap::Availability::Ready;
    const QString why = QStringLiteral("—"); // the notice on the page says why, once
    QString press = cycle.join(QStringLiteral(" → "));
    if (controls.pressAndHoldDuration.has_value() && !press.isEmpty()) {
        press = tr("%1 · Hold %2").arg(press, _durationBox->currentText());
    }
    _nav[0]->SetSummary(ready ? press : why);
    // What is in effect: the strength while Adaptive is on, else the toggles that are on (F23).
    QStringList listening;
    if (controls.conversationAwareness == true) {
        listening.push_back(tr("Conversation awareness"));
    }
    if (controls.personalizedVolume == true) {
        listening.push_back(tr("Personalized volume"));
    }
    if (controls.sleepDetection == true) {
        listening.push_back(tr("Pause media when falling asleep"));
    }
    const bool adaptive = controls.listeningMode == Core::Aap::ListeningMode::Adaptive &&
                          controls.adaptiveStrength.has_value();
    _nav[1]->SetSummary(
        !ready     ? why
        : adaptive ? tr("Adaptive strength %1").arg(*controls.adaptiveStrength)
                   : listening.join(QStringLiteral(" · ")));
    _nav[2]->SetSummary(
        !ready                            ? why
        : controls.toneVolume.has_value() ? tr("Tone volume %1%").arg(*controls.toneVolume)
                                          : QString{});
    _nav[3]->SetSummary(tr("Ear detection: %1").arg(SwitchState(_cbAutoEarDetection->isChecked())));
    const auto taskbar = _cbTaskbarBattery->currentIndex();
    _nav[4]->SetSummary(
        taskbar <= 0 ? tr("Not shown on the taskbar")
                     : tr("Taskbar: %1").arg(_cbTaskbarBattery->currentText()));
    _nav[5]->SetSummary(
        _cbTrayQuickConnectEnabled->isChecked() ? tr("Click the icon to connect")
                                                : tr("Quick connect is off"));
    _nav[6]->SetSummary(
        QString{"%1 · %2"}.arg(_cbAppearanceMode->currentText(), _cbLanguages->currentText()));
    _nav[7]->SetSummary(tr("Version %1").arg(CONFIG_VERSION_STRING));
    const auto info = _state.has_value() ? _state->deviceInfo : std::nullopt;
    _nav[8]->SetSummary(
        !ready ? why
        : info.has_value() && !info->firmwareVersion.empty()
            ? tr("Firmware %1").arg(QString::fromStdString(info->firmwareVersion))
            : QString{});
}

void SettingsWindow::Retranslate()
{
    setWindowTitle(tr("AirPodsDesktop Settings"));
    // The window says what it is on every page, home included (F19).
    _titleBar->SetTexts(tr("AirPodsDesktop Settings"), tr("Back"), tr("Minimize"), tr("Close"));
    _crumbHome->setText(tr("Settings"));
    // A push button keeps an 80px minimum, which left a gap after a short root ("設定", F22).
    QFont crumbFont = _crumbHome->font();
    crumbFont.setPixelSize(20);
    crumbFont.setWeight(QFont::DemiBold);
    _crumbHome->setFixedWidth(
        static_cast<int>(
            std::ceil(QFontMetricsF{crumbFont}.horizontalAdvance(_crumbHome->text()))) +
        2);

    _noiseTitle->setText(tr("Noise control"));
    _modeNames = {tr("Off"), tr("Noise cancellation"), tr("Transparency"), tr("Adaptive")};
    _noiseControl->SetItems(_modeNames.mid(0, _noiseModeCount));
    _noiseControl->setAccessibleName(tr("Noise control"));
    _groupAirPods->setText(QStringLiteral("AirPods"));
    _groupThisPc->setText(tr("This PC"));
    for (size_t i = 0; i < _nav.size(); ++i) {
        const auto title = PageTitle(static_cast<Page>(i + 1));
        _nav[i]->setText(title);
        _nav[i]->setAccessibleName(title);
    }
    _deviceCard->SetTexts(
        tr("Left"), tr("Right"), tr("Case"),
        tr("Open the case or put on your AirPods to see their battery."));
    _deviceCard->SetLowText(tr("Low"));

    // AirPods info
    _nameTitle->setText(tr("Name"));
    _modelTitle->setText(tr("Model number"));
    _firmwareTitle->setText(tr("Firmware version"));

    // Press and hold
    _cycleTitle->setText(tr("Cycle through these modes"));
    _cycleDescription->setText(
        tr("Press and hold either stem to go through the modes you check (at least two)."));
    const std::array modeHints{
        tr("No noise processing"), tr("Blocks outside sound"), tr("Lets outside sound in"),
        tr("Adjusts to your surroundings")};
    for (size_t i = 0; i < _cycleModes.size(); ++i) {
        _cycleModes[i]->setText(_modeNames[static_cast<qsizetype>(i)]);
        _cycleModes[i]->setAccessibleName(_modeNames[static_cast<qsizetype>(i)]);
        _cycleModes[i]->SetHint(modeHints[i]);
    }
    _durationTitle->setText(tr("Press and hold duration"));
    _durationDescription->setText(tr("How long you press the stem to switch modes."));
    // iOS names the choices Default, Shorter, Shortest (AapAccess.md 8.30).
    _durationBox->setItemText(0, tr("Default"));
    _durationBox->setItemText(1, tr("Shorter"));
    _durationBox->setItemText(2, tr("Shortest"));
    _durationBox->setAccessibleName(_durationTitle->text());

    // Listening
    _strengthTitle->setText(tr("Adaptive strength"));
    _strengthDescription->setText(tr("Applies when noise control is Adaptive."));
    // 100 is the quietest on AirPods 5 (AapAccess.md 8.29).
    _strengthMore->setText(tr("More noise"));
    _strengthLess->setText(tr("Less noise"));
    _strengthSlider->setAccessibleName(_strengthTitle->text());
    _personalizedTitle->setText(tr("Personalized volume"));
    _personalizedDescription->setText(tr("Adjusts media volume to your surroundings."));
    _conversationTitle->setText(tr("Conversation awareness"));
    _conversationDescription->setText(tr("Lowers media volume when you start speaking."));
    _sleepTitle->setText(tr("Pause media when falling asleep"));
    _sleepDescription->setText(tr("Pauses playback when you fall asleep."));

    // Accessibility
    _oneBudTitle->setText(tr("Noise cancellation with one AirPod"));
    _oneBudDescription->setText(tr("Lets noise cancellation work with only one AirPod in."));
    _toneTitle->setText(tr("Tone volume"));
    _toneDescription->setText(tr("Sounds for switching modes, connecting and low battery."));
    _toneSlider->setAccessibleName(_toneTitle->text());
    for (QLabel *description :
         {_durationDescription, _strengthDescription, _personalizedDescription,
          _conversationDescription, _sleepDescription, _oneBudDescription, _toneDescription})
    {
        description->setProperty("apdBase", description->text());
    }
    for (auto &notice : _aapNotices) {
        notice.repair->setText(AapStatus::RepairAction());
        notice.more->setText(AapStatus::ExplanationAction());
    }

    // Playback
    _lbAutoEarDetection->setText(tr("Automatic ear detection"));
    _lbDescAutoEarDetection->setText(
        tr("Pauses or resumes playback as you take them out or put them in."));
    _lbLowAudioLatency->setText(tr("Low audio latency"));
    _lbDescLowAudioLatency->setText(tr("Short sounds play at once; may add a slight hiss."));

    // Battery display
    _lbTaskbar->setText(tr("Taskbar"));
    _cbTaskbarBattery->setItemText(0, tr("Don't show"));
    _cbTaskbarBattery->setItemText(1, tr("Text"));
    _cbTaskbarBattery->setItemText(2, tr("Icon"));
    _lbTrayIcon->setText(tr("Tray icon"));
    _cbTrayIconBattery->setItemText(0, tr("Don't show"));
    _cbTrayIconBattery->setItemText(1, tr("When low"));
    _cbTrayIconBattery->setItemText(2, tr("Always"));
    _lbLidPopup->setText(tr("Show battery when the case opens"));
    _lbDescLidPopup->setText(tr("Doesn't take focus from the app you're using."));
    _lbLowBattery->setText(tr("Low battery notifications"));
    _lbDescLowBattery->setText(tr("Once at 20% and once at 10%."));

    // Connection
    _lbQuickConnectDevice->setText(tr("Quick connect device"));
    _pbOpenBluetooth->setText(tr("Open Bluetooth settings"));
    _lbTrayQuickConnect->setText(tr("Connect on a tray icon click"));
    _lbDescTrayQuickConnect->setText(tr("Shows the battery when already connected."));
    _lbAudioAutoConnect->setText(tr("Connect when audio starts playing"));
    _lbDescAudioAutoConnect->setText(
        tr("After a failure, wait 30 seconds and play again to retry."));
    _lbRange->setText(tr("Detection distance"));
    _lbDescRange->setText(tr("The farther, the more likely it picks up other people's AirPods."));
    _lbRangeNear->setText(tr("Nearer"));
    _lbRangeFar->setText(tr("Farther"));
    _lbRangeValue->setText(DistanceName(_hsMaxReceivingRange->value()));
    _hsMaxReceivingRange->setAccessibleName(_lbRange->text());
    _cbTrayQuickConnectDevice->setAccessibleName(_lbQuickConnectDevice->text());

    // General
    _lbAppearance->setText(tr("Appearance"));
    for (int i = 0; i < _cbAppearanceMode->count(); ++i) {
        switch (static_cast<AppearanceMode>(_cbAppearanceMode->itemData(i).toInt())) {
        case AppearanceMode::Light:
            _cbAppearanceMode->setItemText(i, tr("Light"));
            break;
        case AppearanceMode::Dark:
            _cbAppearanceMode->setItemText(i, tr("Dark"));
            break;
        default:
            _cbAppearanceMode->setItemText(i, tr("Use Windows setting"));
            break;
        }
    }
    _lbLanguage->setText(tr("Language"));
    _lbAutoRun->setText(tr("Launch at startup"));
    _troubleshootingTitle->setText(tr("Troubleshooting"));
    _lbLogs->setText(tr("Log files"));
    _pbOpenLogsDirectory->setText(tr("Open folder"));
    _lbRestore->setText(tr("Restore defaults"));
    _pbRestoreDefaults->setText(tr("Restore…"));
    _lbUnbind->setText(tr("Forget these AirPods"));
    _pbUnbind->setText(tr("Forget…"));
    UpdateUnbindHint();

    // About
    QString version = tr("Version %1").arg(CONFIG_VERSION_STRING);
#if defined APD_BUILD_GIT_HASH
    version += QString{" (%1)"}.arg(QString{APD_BUILD_GIT_HASH}.left(7));
#endif
    _lbVersion->setText(version);
    _lbSource->setText(tr("Source code"));
    _lbLicense->setText(tr("License"));
    _rowSource->setAccessibleName(QString{"%1 GitHub"}.arg(_lbSource->text()));
    _rowLicense->setAccessibleName(QString{"%1 GPLv3"}.arg(_lbLicense->text()));
    _lbLibrariesTitle->setText(tr("Third-party libraries"));
    UpdateTranslators();
    SetUpdateCheck(_updateCheck);

    for (auto *toggle :
         {_cbAutoEarDetection, _cbLowAudioLatency, _cbLidPopup, _cbLowBattery,
          _cbTrayQuickConnectEnabled, _cbAudioAutoConnectEnabled, _cbAutoRun, _personalizedSwitch,
          _conversationSwitch, _sleepSwitch, _oneBudSwitch})
    {
        toggle->SetStateTexts(SwitchState(true), SwitchState(false));
    }
    for (auto [label, box] :
         {std::pair{_lbLowAudioLatency, static_cast<QWidget *>(_cbLowAudioLatency)},
          std::pair{_lbAutoEarDetection, static_cast<QWidget *>(_cbAutoEarDetection)},
          std::pair{_lbLidPopup, static_cast<QWidget *>(_cbLidPopup)},
          std::pair{_lbLowBattery, static_cast<QWidget *>(_cbLowBattery)},
          std::pair{_lbTrayQuickConnect, static_cast<QWidget *>(_cbTrayQuickConnectEnabled)},
          std::pair{_lbAudioAutoConnect, static_cast<QWidget *>(_cbAudioAutoConnectEnabled)},
          std::pair{_lbAppearance, static_cast<QWidget *>(_cbAppearanceMode)},
          std::pair{_lbLanguage, static_cast<QWidget *>(_cbLanguages)},
          std::pair{_lbAutoRun, static_cast<QWidget *>(_cbAutoRun)},
          std::pair{_lbTaskbar, static_cast<QWidget *>(_cbTaskbarBattery)},
          std::pair{_lbTrayIcon, static_cast<QWidget *>(_cbTrayIconBattery)},
          std::pair{_personalizedTitle, static_cast<QWidget *>(_personalizedSwitch)},
          std::pair{_conversationTitle, static_cast<QWidget *>(_conversationSwitch)},
          std::pair{_sleepTitle, static_cast<QWidget *>(_sleepSwitch)},
          std::pair{_oneBudTitle, static_cast<QWidget *>(_oneBudSwitch)},
          std::pair{_lbLogs, static_cast<QWidget *>(_pbOpenLogsDirectory)},
          std::pair{_lbRestore, static_cast<QWidget *>(_pbRestoreDefaults)},
          std::pair{_lbUnbind, static_cast<QWidget *>(_pbUnbind)}})
    {
        label->setBuddy(box);
        box->setAccessibleName(label->text());
    }

    for (auto *box :
         {_durationBox, _cbTaskbarBattery, _cbTrayIconBattery, _cbAppearanceMode, _cbLanguages})
    {
        FitDropdown(box);
    }

    if (_page != Page::Home) {
        _crumbTitle->setText(PageTitle(_page));
    }
    UpdateCycleOrder();
    UpdateAirPods(); // also the summaries; restores "not reported" over the new wording
}

void SettingsWindow::UpdateTranslators()
{
    //: To credit translators, you can leave your name here if you wish.
    //: (Sorted by time added, separated by "|" character, only single "|" for empty)
    const auto contributors = tr("|").split('|', Qt::SkipEmptyParts);
    QStringList names;
    for (const auto &contributor : contributors) {
        names.push_back(contributor.trimmed());
    }
    _lbTranslators->setVisible(!names.isEmpty());
    _lbTranslators->setText(
        names.isEmpty() ? QString{} : tr("Translation: %1").arg(names.join(QStringLiteral(" · "))));
}

void SettingsWindow::ApplyTheme()
{
    const auto fluent = Fluent::Current();
    setStyleSheet(StyleSheet(fluent));
    // A dimmed group title (the AirPods' categories before they report anything).
    PaintIcon(_crumbArrow, fluent.textSecondary, 1.3);
    if (auto *quiet = findChild<QLabel *>("toneQuietIcon")) {
        PaintIcon(quiet, fluent.textSecondary, 1.3);
    }
    if (auto *loud = findChild<QLabel *>("toneLoudIcon")) {
        PaintIcon(loud, fluent.textSecondary, 1.3);
    }
    _frame->SetBorderColor(fluent.windowBorder); // the prototype's 1px window border
    update();
}

void SettingsWindow::SetUpdateCheck(UpdateCheck state)
{
    _updateCheck = state;
    switch (state) {
    case UpdateCheck::Idle:
        _updateSpin->stop();
        _pbCheckUpdate->SetKind(Button::Kind::Accent);
        _pbCheckUpdate->SetIcon(Icons::kUpdate);
        _pbCheckUpdate->SetIconColor(std::nullopt);
        _pbCheckUpdate->setText(tr("Check for updates"));
        break;
    case UpdateCheck::Checking:
        _pbCheckUpdate->SetKind(Button::Kind::Busy);
        _pbCheckUpdate->setText(tr("Checking…"));
        if (_updateSpin->state() != QAbstractAnimation::Running) {
            _updateSpin->start();
        }
        break;
    case UpdateCheck::UpToDate:
        _updateSpin->stop();
        _pbCheckUpdate->SetKind(Button::Kind::Standard);
        _pbCheckUpdate->SetIcon(Icons::kDone);
        _pbCheckUpdate->SetIconColor(Fluent::Current().success);
        _pbCheckUpdate->setText(tr("You're up to date"));
        break;
    }
    _pbCheckUpdate->setAccessibleName(_pbCheckUpdate->text());
    _pbCheckUpdate->updateGeometry();
}

void SettingsWindow::CheckForUpdates()
{
    if (_updateCheck != UpdateCheck::Idle) {
        return;
    }
    SetUpdateCheck(UpdateCheck::Checking);
    if (_updateThread.joinable()) {
        _updateThread.join();
    }
    _updateThread = std::jthread{[self = QPointer<SettingsWindow>{this}] {
        auto release = Core::Update::FetchUpdateRelease();
        if (self.isNull()) {
            return;
        }
        QMetaObject::invokeMethod(
            self.data(),
            [self, release = std::move(release)] {
                if (self.isNull()) {
                    return;
                }
                if (release.has_value()) {
                    self->SetUpdateCheck(UpdateCheck::Idle);
                    emit self->UpdateAvailable(*release);
                }
                else {
                    self->SetUpdateCheck(UpdateCheck::UpToDate);
                    self->_updateReset->start();
                }
            },
            Qt::QueuedConnection);
    }};
}

void SettingsWindow::RestoreDefaults()
{
    QMessageBox box{this};
    box.setIcon(QMessageBox::Question);
    box.setWindowTitle(tr("Restore defaults"));
    box.setText(tr("Restore this PC's settings to their defaults?"));
    box.setInformativeText(tr("The AirPods' own settings stay as they are."));
    auto *restore = box.addButton(tr("Restore"), QMessageBox::AcceptRole);
    box.addButton(QMessageBox::Cancel);
    box.exec();
    if (box.clickedButton() != restore) {
        return;
    }
    Save(GetDefault());
    Update(GetCurrent(), false);
}

void SettingsWindow::UpdateUnbindHint()
{
    _lbDescUnbind->setText(
        _pbUnbind->isEnabled() ? tr("Choose another pair from the popup afterwards.")
                               : tr("No AirPods are set up yet."));
}

void SettingsWindow::ConfirmUnbind()
{
    QMessageBox box{this};
    box.setIcon(QMessageBox::Question);
    box.setWindowTitle(tr("Forget these AirPods"));
    box.setText(tr("Forget these AirPods?"));
    box.setInformativeText(tr("You can then choose another pair from the popup."));
    auto *unbind = box.addButton(tr("Forget"), QMessageBox::DestructiveRole);
    box.addButton(QMessageBox::Cancel);
    box.exec();
    if (box.clickedButton() != unbind) {
        return;
    }
    _pbUnbind->setDisabled(true);
    UpdateUnbindHint();
    ModifiableAccess()->device_address = 0;
}

void SettingsWindow::Update(const Fields &fields, bool trigger)
{
    _trigger = trigger;

    auto currentLangIndex = _getCurrentLocaleIndex();
    _lastLanguageIndex = currentLangIndex;
    _cbLanguages->setCurrentIndex(currentLangIndex);
    _cbAutoRun->setChecked(fields.auto_run);
    _cbAppearanceMode->setCurrentIndex(
        _cbAppearanceMode->findData(static_cast<int>(fields.appearance_mode)));
    _cbLowAudioLatency->setChecked(fields.low_audio_latency);
    _cbAutoEarDetection->setChecked(fields.automatic_ear_detection);
    _cbLidPopup->setChecked(fields.popup_on_lid_open);
    _cbLowBattery->setChecked(fields.low_battery_notification);
    _hsMaxReceivingRange->setValue(-fields.rssi_min);
    _lbRangeValue->setText(DistanceName(-fields.rssi_min));
    _cbTrayIconBattery->setCurrentIndex(static_cast<int>(fields.tray_icon_battery));
    _cbTaskbarBattery->setCurrentIndex(static_cast<int>(fields.battery_on_taskbar));
    _pbUnbind->setDisabled(fields.device_address == 0);
    UpdateUnbindHint();
    UpdateQuickConnectDevices(fields);

    _trigger = true;
    UpdateSummaries();
}

void SettingsWindow::UpdateQuickConnectDevices(const Fields &fields)
{
    const auto previousTrigger = _trigger;
    _trigger = false;

    const auto &selectedId = fields.tray_quick_connect_device_id;

    _cbTrayQuickConnectDevice->clear();
    for (const auto &device : _quickConnect.Devices()) {
        _cbTrayQuickConnectDevice->addItem(device.name, device.id);
    }

    auto selectedIndex = _cbTrayQuickConnectDevice->findData(selectedId);
    if (selectedIndex == -1 && !selectedId.isEmpty()) {
        // The saved device is paired but not reporting an audio endpoint right now - switched off,
        // out of range, or the enumeration has not finished. Show it as chosen but unavailable
        // rather than an empty box that reads like nothing was ever configured.
        _cbTrayQuickConnectDevice->addItem(tr("Saved device (not available)"), selectedId);
        selectedIndex = _cbTrayQuickConnectDevice->count() - 1;
    }
    _cbTrayQuickConnectDevice->setCurrentIndex(selectedIndex);
    _cbTrayQuickConnectDevice->setPlaceholderText(
        _cbTrayQuickConnectDevice->count() > 0 ? tr("Choose a Bluetooth audio device")
                                               : tr("No Bluetooth audio devices found"));
    // Nothing to choose: offer where devices are paired (critique F26).
    _pbOpenBluetooth->setVisible(_cbTrayQuickConnectDevice->count() == 0);

    _cbTrayQuickConnectEnabled->setChecked(fields.tray_quick_connect_enabled);
    _cbAudioAutoConnectEnabled->setChecked(fields.audio_auto_connect_enabled);
    // Always leave the switch usable: a transient empty enumeration must never trap the user in a
    // state they cannot turn off.
    _cbTrayQuickConnectEnabled->setEnabled(true);
    _cbTrayQuickConnectDevice->setEnabled(_cbTrayQuickConnectDevice->count() > 0);

    _trigger = previousTrigger;
}

void SettingsWindow::UpdateAdvOverride()
{
    if (_teAdvOverride == nullptr) {
        return;
    }
    auto advsStr = _teAdvOverride->toPlainText();
    auto vAdvsStr = advsStr.split('\n', Qt::SkipEmptyParts);

    std::vector<std::vector<uint8_t>> advs;
    for (const auto &advStr : vAdvsStr) {
        auto advBytesStr = advStr.split(' ', Qt::SkipEmptyParts);
        std::vector<uint8_t> bytes;
        for (const auto &advByteStr : advBytesStr) {
            bool success{false};
            auto byte = advByteStr.toUInt(&success, 16);
            APD_ASSERT(success);
            bytes.emplace_back(byte);
        }
        advs.emplace_back(std::move(bytes));
    }

    Core::Debug::DebugConfig::GetInstance().UpdateAdvOverride(
        _cbAdvOverride->isChecked(), std::move(advs));
}

bool SettingsWindow::nativeEvent(const QByteArray &eventType, void *message, qintptr *result)
{
    return _frame->NativeEvent(eventType, message, result) ||
           QDialog::nativeEvent(eventType, message, result);
}

void SettingsWindow::showEvent(QShowEvent *event)
{
    _frame->TakeOver();
    QDialog::showEvent(event);
    Update(GetCurrent(), false);

    // Enumerating paired Bluetooth devices and every audio endpoint is not free, so it happens
    // when the window is opened rather than on every application start.
    _quickConnect.RefreshDevices();
}

void SettingsWindow::OnLanguageChanged(int index)
{
    if (_cbLanguages->count() != index + 1) {
        _lastLanguageIndex = index;
        const auto &locale = Utils::AvailableLocales().at(index);
        ModifiableAccess()->language_locale = locale.name();
    }
    else {
        _cbLanguages->setCurrentIndex(_lastLanguageIndex);
        // clang-format off
        QDesktopServices::openUrl(QUrl{
            "https://github.com/SpriteOvO/AirPodsDesktop/blob/main/CONTRIBUTING.md#-translation-guide"
        });
        // clang-format on
    }
}

} // namespace Gui
