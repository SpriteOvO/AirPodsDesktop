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

#include <bit>
#include <cmath>
#include <vector>

#include <QAbstractButton>
#include <QAbstractItemView>
#include <QApplication>
#include <QCheckBox>
#include <QComboBox>
#include <QDesktopServices>
#include <QFocusEvent>
#include <QHBoxLayout>
#include <QLabel>
#include <QPainter>
#include <QParallelAnimationGroup>
#include <QPropertyAnimation>
#include <QPushButton>
#include <QScrollArea>
#include <QScrollBar>
#include <QSlider>
#include <QStackedWidget>
#include <QStyledItemDelegate>
#include <QSvgRenderer>
#include <QTextBrowser>
#include <QTextEdit>
#include <QUrl>
#include <QVBoxLayout>

#include <Config.h>

#include "../Core/Debug.h"
#include "../Logger.h"
#include "Theme.h"
#include "Widget/SegmentedControl.h"
#include "Widget/ToggleSwitch.h"

using namespace std::chrono_literals;

namespace Gui {

namespace {

//
// Icons, drawn from SVG so they follow the theme's text colour. `currentColor` becomes `color`.
//

namespace Icons {
constexpr auto kPress =
    R"(<rect x="6" y="1.5" width="4" height="13" rx="2"/><path d="M12.6 5.5a4 4 0 0 1 0 5M3.4 5.5a4 4 0 0 0 0 5"/>)";
constexpr auto kListening = R"(<path d="M2 7v2M5 5v6M8 2.5v11M11 5v6M14 7v2"/>)";
constexpr auto kAccessibility =
    R"(<circle cx="8" cy="3" r="1.3" fill="currentColor" stroke="none"/><path d="M3 6.2h10M8 6.2v4M8 10.2l-2.6 4.3M8 10.2l2.6 4.3"/>)";
constexpr auto kPlayback = R"(<path d="M3.5 3v10l7-5z"/><path d="M12.5 4v8"/>)";
constexpr auto kBattery =
    R"(<rect x="1.5" y="4.5" width="11" height="7" rx="2"/><path d="M14.5 7v2"/><rect x="3.5" y="6.5" width="5" height="3" rx="0.6" fill="currentColor" stroke="none"/>)";
constexpr auto kConnection = R"(<path d="M4.5 5l7 6-3.5 3V2l3.5 3-7 6"/>)";
constexpr auto kGeneral =
    R"(<circle cx="8" cy="8" r="2.3"/><path d="M8 1.5v2M8 12.5v2M1.5 8h2M12.5 8h2M3.4 3.4l1.4 1.4M11.2 11.2l1.4 1.4M3.4 12.6l1.4-1.4M11.2 4.8l1.4-1.4"/>)";
constexpr auto kAbout =
    R"(<circle cx="8" cy="8" r="6.5"/><path d="M8 7.2v4"/><circle cx="8" cy="4.8" r="0.9" fill="currentColor" stroke="none"/>)";
constexpr auto kChevron = R"(<path d="M6 3l5 5-5 5"/>)";
constexpr auto kBack = R"(<path d="M14 8H2.5M7 3.5L2.5 8 7 12.5"/>)";
// Listening modes, in Core::Aap::ListeningMode order (20 x 20).
constexpr std::array kModes{
    R"(<circle cx="10" cy="10" r="6.5"/><path d="M5.4 14.6l9.2-9.2"/>)",
    R"(<circle cx="10" cy="10" r="7"/><circle cx="10" cy="10" r="3.2" fill="currentColor"/>)",
    R"(<circle cx="10" cy="10" r="3"/><path d="M10 2v2.2M10 15.8V18M2 10h2.2M15.8 10H18M4.3 4.3l1.6 1.6M14.1 14.1l1.6 1.6M4.3 15.7l1.6-1.6M14.1 5.9l1.6-1.6"/>)",
    R"(<path d="M10 2.5L11.8 8.2L17.5 10L11.8 11.8L10 17.5L8.2 11.8L2.5 10L8.2 8.2Z"/>)",
};
constexpr auto kCheck = R"(<path d="M1.5 7l4.5 4.5L14.5 1.5"/>)";
constexpr auto kAirPods =
    R"(<rect x="11" y="12" width="18" height="18" rx="6.5" fill="@fill"/><path d="M11.5 17.5h17"/><circle cx="5" cy="10" r="3.6" fill="@fill"/><rect x="2.8" y="11.5" width="2.8" height="11" rx="1.4" fill="@fill"/><circle cx="35" cy="10" r="3.6" fill="@fill"/><rect x="34.4" y="11.5" width="2.8" height="11" rx="1.4" fill="@fill"/>)";
// Left pod, right pod and case (viewBox 18 16 36 38).
constexpr std::array kParts{
    R"(<rect x="31" y="30" width="6" height="21" rx="3" fill="@fill"/><circle cx="38.5" cy="27.5" r="8" fill="@fill"/>)",
    R"(<rect x="35" y="30" width="6" height="21" rx="3" fill="@fill"/><circle cx="33.5" cy="27.5" r="8" fill="@fill"/>)",
    R"(<rect x="21" y="24" width="30" height="25" rx="9.5" fill="@fill"/><path d="M21.8 32.5h28.4"/>)",
};
constexpr auto kBolt =
    R"(<path d="M6 0.8L1 8h3.4L3.6 13.2 9 5.8H5.5z" fill="currentColor" stroke="none"/>)";
} // namespace Icons

void PaintSvg(
    QPainter &painter, const QRectF &rect, const QString &body, const QString &viewBox,
    const QColor &color, qreal strokeWidth, const QColor &fill = Qt::transparent)
{
    QString svg =
        QStringLiteral(
            "<svg xmlns='http://www.w3.org/2000/svg' viewBox='%1' fill='none' stroke='%2' "
            "stroke-width='%3' stroke-linecap='round' stroke-linejoin='round'>%4</svg>")
            .arg(viewBox, color.name(QColor::HexRgb), QString::number(strokeWidth), body);
    svg.replace(QStringLiteral("currentColor"), color.name(QColor::HexRgb));
    svg.replace(
        QStringLiteral("@fill"),
        fill.alpha() == 0 ? QStringLiteral("none") : fill.name(QColor::HexRgb));
    QSvgRenderer renderer{svg.toUtf8()};
    renderer.render(&painter, rect);
}

QPixmap SvgPixmap(
    const QString &body, const QString &viewBox, const QColor &color, qreal strokeWidth, int size,
    qreal dpr)
{
    QPixmap pixmap{QSize{size, size} * dpr};
    pixmap.fill(Qt::transparent);
    pixmap.setDevicePixelRatio(dpr);
    QPainter painter{&pixmap};
    painter.setRenderHint(QPainter::Antialiasing);
    PaintSvg(painter, QRectF{0, 0, qreal(size), qreal(size)}, body, viewBox, color, strokeWidth);
    return pixmap;
}

QColor SuccessColor(const Theme::Palette &colors)
{
    return colors.dark ? QColor{"#6CCB5F"} : QColor{"#0F7B0F"};
}

class ComboPopupPaintFilter final : public QObject
{
public:
    explicit ComboPopupPaintFilter(QObject *parent) : QObject{parent} {}

protected:
    bool eventFilter(QObject *watched, QEvent *event) override
    {
        if (event->type() == QEvent::Paint) {
            auto *popup = qobject_cast<QWidget *>(watched);
            const auto &colors = Theme::Manager::Instance().Colors();
            QPainter painter{popup};
            painter.setCompositionMode(QPainter::CompositionMode_Source);
            painter.fillRect(popup->rect(), Qt::transparent);
            painter.setCompositionMode(QPainter::CompositionMode_SourceOver);
            painter.setRenderHint(QPainter::Antialiasing);
            painter.setPen(colors.popupBorder);
            painter.setBrush(colors.popupSurface);
            painter.drawRoundedRect(QRectF{popup->rect()}.adjusted(3, 3, -3, -3), 8, 8);
            // Consume the private QFrame paint event to avoid a second, native rectangular border.
            return true;
        }
        return QObject::eventFilter(watched, event);
    }
};

QComboBox *MakeComboBox(const QString &objectName, QWidget *parent)
{
    auto *comboBox = new QComboBox{parent};
    comboBox->setObjectName(objectName);
    comboBox->setSizeAdjustPolicy(QComboBox::AdjustToContents);
    // The default combo popup delegate ignores stylesheet item padding; the styled one honours it.
    comboBox->setItemDelegate(new QStyledItemDelegate{comboBox});
    auto *view = comboBox->view();
    view->setFrameShape(QFrame::NoFrame);
    // Qt wraps combo views in a private QFrame. Paint one antialiased surface on a translucent
    // window; a QRegion mask would discard the partially transparent pixels along its corners.
    auto *popup = view->window();
    popup->setObjectName("apdComboPopup");
    Theme::ConfigurePopupSurface(popup);
    popup->installEventFilter(new ComboPopupPaintFilter{popup});
    view->viewport()->setAutoFillBackground(false);
    return comboBox;
}

QFrame *MakeCard(QWidget *parent)
{
    auto *card = new QFrame{parent};
    card->setProperty("cssClass", "settingCard");
    auto *layout = new QVBoxLayout{card};
    layout->setContentsMargins(0, 0, 0, 0);
    layout->setSpacing(0);
    return card;
}

QFrame *MakeSeparator(QWidget *parent)
{
    auto *line = new QFrame{parent};
    line->setProperty("cssClass", "cardSeparator");
    line->setFixedHeight(1);
    return line;
}

QLabel *MakeLabel(const char *cssClass, QWidget *parent, const QString &objectName = {})
{
    auto *label = new QLabel{parent};
    label->setProperty("cssClass", cssClass);
    if (!objectName.isEmpty()) {
        label->setObjectName(objectName);
    }
    return label;
}

// A card row: a title and an optional description on the left, `control` on the right.
QWidget *MakeRow(
    QWidget *parent, QLabel *&title, QLabel *&description, QWidget *control,
    const QString &titleName = {}, const QString &descriptionName = {})
{
    auto *row = new QWidget{parent};
    row->setMinimumHeight(56);
    auto *layout = new QHBoxLayout{row};
    layout->setContentsMargins(16, 10, 14, 10);
    layout->setSpacing(12);
    auto *texts = new QVBoxLayout;
    texts->setSpacing(1);
    title = MakeLabel("cardTitle", row, titleName);
    title->setWordWrap(true);
    texts->addWidget(title);
    description = nullptr;
    if (!descriptionName.isNull()) {
        description = MakeLabel("cardDescription", row, descriptionName);
        description->setWordWrap(true);
        texts->addWidget(description);
    }
    layout->addLayout(texts, 1);
    if (control != nullptr) {
        control->setParent(row);
        layout->addWidget(control, 0, Qt::AlignVCenter);
    }
    return row;
}

// A card row with a slider under its title: value on the right, the ends' captions below.
QWidget *MakeSliderRow(
    QWidget *parent, QSlider *slider, QLabel *&title, QLabel *&description, QLabel *&value,
    QLabel *&lower, QLabel *&upper)
{
    auto *row = new QWidget{parent};
    auto *layout = new QVBoxLayout{row};
    layout->setContentsMargins(16, 12, 16, 10);
    layout->setSpacing(6);
    auto *head = new QHBoxLayout;
    auto *texts = new QVBoxLayout;
    texts->setSpacing(1);
    title = MakeLabel("cardTitle", row);
    description = MakeLabel("cardDescription", row);
    description->setWordWrap(true);
    texts->addWidget(title);
    texts->addWidget(description);
    head->addLayout(texts, 1);
    value = MakeLabel("cardValue", row);
    head->addWidget(value, 0, Qt::AlignTop);
    layout->addLayout(head);
    slider->setParent(row);
    slider->setOrientation(Qt::Horizontal);
    layout->addWidget(slider);
    auto *ends = new QHBoxLayout;
    lower = MakeLabel("cardDescription", row);
    upper = MakeLabel("cardDescription", row);
    ends->addWidget(lower);
    ends->addStretch(1);
    ends->addWidget(upper);
    layout->addLayout(ends);
    return row;
}

QWidget *MakePage(QWidget *parent, QVBoxLayout *&layout)
{
    auto *page = new QWidget{parent};
    layout = new QVBoxLayout{page};
    layout->setContentsMargins(16, 4, 12, 20);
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
    scroll->setWidget(content);
    content->setProperty("cssClass", "settingsPage");
    return scroll;
}

// The first visible row of a card has no separator above it.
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

} // namespace

namespace SettingsUi {

//
// The AirPods and their batteries, as on the home page of the design.
//
class DeviceCard : public QFrame
{
public:
    explicit DeviceCard(QWidget *parent) : QFrame{parent}
    {
        setProperty("cssClass", "settingCard");
        setObjectName("deviceCard");
        setMinimumHeight(124);
    }

    void SetState(const std::optional<Core::AirPods::State> &state)
    {
        _state = state;
        updateGeometry();
        update();
    }

    void SetTexts(QString left, QString right, QString caseName, QString disconnected)
    {
        _names = {std::move(left), std::move(right), std::move(caseName)};
        _disconnected = std::move(disconnected);
        update();
    }

protected:
    void paintEvent(QPaintEvent *event) override
    {
        QFrame::paintEvent(event);
        const auto &colors = Theme::Manager::Instance().Colors();
        QPainter painter{this};
        painter.setRenderHint(QPainter::Antialiasing);

        // Header: the AirPods and their name, centred.
        QFont nameFont = font();
        nameFont.setPointSizeF(12);
        nameFont.setWeight(QFont::DemiBold);
        const QString name = _state.has_value() && !_state->displayName.isEmpty()
                                 ? _state->displayName
                                 : QStringLiteral("AirPods");
        const QFontMetricsF nameMetrics{nameFont};
        const qreal nameWidth = std::min<qreal>(nameMetrics.horizontalAdvance(name), width() - 80);
        const qreal headerWidth = 34 + 10 + nameWidth;
        const qreal headerLeft = (width() - headerWidth) / 2;
        PaintSvg(
            painter, QRectF{headerLeft, 14, 34, 29}, Icons::kAirPods, "0 0 40 34",
            colors.textSecondary, 1.3, colors.surface);
        painter.setFont(nameFont);
        painter.setPen(colors.text);
        painter.drawText(
            QRectF{headerLeft + 44, 14, nameWidth, 29}, Qt::AlignVCenter | Qt::AlignLeft,
            nameMetrics.elidedText(name, Qt::ElideRight, nameWidth));

        QFont caption = font();
        caption.setPointSizeF(8.5);
        if (!_state.has_value()) {
            painter.setFont(caption);
            painter.setPen(colors.textSecondary);
            painter.drawText(
                QRectF{16, 52, width() - 32.0, height() - 60.0},
                Qt::AlignHCenter | Qt::AlignTop | Qt::TextWordWrap, _disconnected);
            return;
        }

        struct Item {
            int part;
            const Core::AirPods::Details::BasicState *state;
        };
        std::vector<Item> items;
        if (Core::AirPods::HasSingleBattery(_state->model)) {
            items.push_back({2, &_state->pods.left});
        }
        else {
            items.push_back({0, &_state->pods.left});
            items.push_back({1, &_state->pods.right});
            items.push_back({2, &_state->caseBox});
        }

        constexpr qreal kItemWidth = 72, kGap = 16;
        const qreal total = items.size() * kItemWidth + (items.size() - 1) * kGap;
        qreal x = (width() - total) / 2;
        QFont percent = font();
        percent.setPointSizeF(12);
        percent.setWeight(QFont::DemiBold);
        const QFontMetricsF percentMetrics{percent};
        for (const auto &item : items) {
            const auto &battery = item.state->battery;
            const bool available = battery.Available();
            const int value = available ? static_cast<int>(battery.Value()) : 0;
            const bool charging = available && item.state->isCharging;
            const bool low = available && !charging && value <= 20;
            const QString text = available ? QString{"%1%"}.arg(value) : QStringLiteral("—");
            const qreal textWidth = percentMetrics.horizontalAdvance(text);
            const qreal lineWidth = 18 + 6 + textWidth + (charging ? 4 + 7 : 0);
            qreal cx = x + (kItemWidth - lineWidth) / 2;
            const qreal top = 56;
            PaintSvg(
                painter, QRectF{cx, top, 18, 20}, Icons::kParts[item.part], "18 16 36 38",
                colors.textSecondary, 2.2, colors.surface);
            cx += 24;
            painter.setFont(percent);
            painter.setPen(low ? colors.errorText : colors.text);
            painter.drawText(QRectF{cx, top, textWidth + 1, 20}, Qt::AlignVCenter, text);
            cx += textWidth + 4;
            if (charging) {
                PaintSvg(
                    painter, QRectF{cx, top + 4.5, 7, 11}, Icons::kBolt, "0 0 10 14",
                    SuccessColor(colors), 1);
            }

            const QRectF bar{x, top + 26, kItemWidth, 3};
            painter.setPen(Qt::NoPen);
            painter.setBrush(colors.separator);
            painter.drawRoundedRect(bar, 1.5, 1.5);
            if (available) {
                painter.setBrush(
                    charging ? SuccessColor(colors) : (low ? colors.errorText : colors.accent));
                painter.drawRoundedRect(
                    QRectF{bar.left(), bar.top(), bar.width() * value / 100.0, bar.height()}, 1.5,
                    1.5);
            }

            painter.setFont(caption);
            painter.setPen(colors.textSecondary);
            painter.drawText(
                QRectF{x - 8, top + 34, kItemWidth + 16, 18}, Qt::AlignHCenter | Qt::AlignTop,
                _names[item.part]);
            x += kItemWidth + kGap;
        }
    }

private:
    std::optional<Core::AirPods::State> _state;
    std::array<QString, 3> _names;
    QString _disconnected;
};

//
// A home-page entry: icon, title, a summary of its current settings and a chevron.
//
class NavRow : public QAbstractButton
{
public:
    NavRow(const char *icon, QWidget *parent) : QAbstractButton{parent}, _icon{icon}
    {
        setCursor(Qt::PointingHandCursor);
        setAttribute(Qt::WA_Hover);
        setFocusPolicy(Qt::StrongFocus);
        setMinimumHeight(52);
        setSizePolicy(QSizePolicy::Expanding, QSizePolicy::Fixed);
    }

    void SetSummary(const QString &summary)
    {
        _summary = summary;
        setAccessibleDescription(summary);
        update();
    }

    QSize sizeHint() const override
    {
        return QSize{200, 52};
    }

protected:
    void paintEvent(QPaintEvent *) override
    {
        const auto &colors = Theme::Manager::Instance().Colors();
        QPainter painter{this};
        painter.setRenderHint(QPainter::Antialiasing);
        if (isDown()) {
            painter.fillRect(rect(), colors.controlPressed);
        }
        else if (underMouse()) {
            painter.fillRect(rect(), colors.controlHover);
        }
        if (hasFocus() && _keyboardFocus) {
            painter.setPen(QPen{colors.accent, 2});
            painter.setBrush(Qt::NoBrush);
            painter.drawRoundedRect(QRectF{rect()}.adjusted(2, 2, -2, -2), 5, 5);
        }
        PaintSvg(
            painter, QRectF{14, (height() - 20) / 2.0, 20, 20}, _icon, "0 0 16 16", colors.text,
            1.1);
        const qreal textLeft = 48, textRight = width() - 36.0;
        QFont title = font();
        QFont summary = font();
        summary.setPointSizeF(font().pointSizeF() * 0.86);
        const QFontMetricsF titleMetrics{title}, summaryMetrics{summary};
        const bool hasSummary = !_summary.isEmpty();
        const qreal blockHeight =
            titleMetrics.height() + (hasSummary ? summaryMetrics.height() + 1 : 0);
        qreal y = (height() - blockHeight) / 2;
        painter.setFont(title);
        painter.setPen(colors.text);
        painter.drawText(
            QRectF{textLeft, y, textRight - textLeft, titleMetrics.height()}, Qt::AlignLeft,
            titleMetrics.elidedText(text(), Qt::ElideRight, textRight - textLeft));
        if (hasSummary) {
            y += titleMetrics.height() + 1;
            painter.setFont(summary);
            painter.setPen(colors.textSecondary);
            painter.drawText(
                QRectF{textLeft, y, textRight - textLeft, summaryMetrics.height()}, Qt::AlignLeft,
                summaryMetrics.elidedText(_summary, Qt::ElideRight, textRight - textLeft));
        }
        const qreal nudge = underMouse() ? 2 : 0;
        PaintSvg(
            painter, QRectF{width() - 28.0 + nudge, (height() - 12) / 2.0, 12, 12}, Icons::kChevron,
            "0 0 16 16", colors.textSecondary, 1.4);
    }

    void focusInEvent(QFocusEvent *event) override
    {
        _keyboardFocus =
            event->reason() == Qt::TabFocusReason || event->reason() == Qt::BacktabFocusReason;
        QAbstractButton::focusInEvent(event);
    }

private:
    const char *_icon;
    QString _summary;
    bool _keyboardFocus{false};
};

//
// A listening mode to cycle through: icon, name and hint, and a check mark when chosen.
//
class CheckRow : public QAbstractButton
{
public:
    CheckRow(const char *icon, QWidget *parent) : QAbstractButton{parent}, _icon{icon}
    {
        setCheckable(true);
        setCursor(Qt::PointingHandCursor);
        setAttribute(Qt::WA_Hover);
        setFocusPolicy(Qt::StrongFocus);
        setMinimumHeight(52);
        setSizePolicy(QSizePolicy::Expanding, QSizePolicy::Fixed);
    }

    void SetHint(const QString &hint)
    {
        _hint = hint;
        update();
    }

    QSize sizeHint() const override
    {
        return QSize{200, 52};
    }

protected:
    void paintEvent(QPaintEvent *) override
    {
        const auto &colors = Theme::Manager::Instance().Colors();
        QPainter painter{this};
        painter.setRenderHint(QPainter::Antialiasing);
        if (isDown()) {
            painter.fillRect(rect(), colors.controlPressed);
        }
        else if (underMouse()) {
            painter.fillRect(rect(), colors.controlHover);
        }
        if (hasFocus() && _keyboardFocus) {
            painter.setPen(QPen{colors.accent, 2});
            painter.setBrush(Qt::NoBrush);
            painter.drawRoundedRect(QRectF{rect()}.adjusted(2, 2, -2, -2), 5, 5);
        }
        const bool on = isChecked();
        PaintSvg(
            painter, QRectF{16, (height() - 20) / 2.0, 20, 20}, _icon, "0 0 20 20",
            on ? colors.text : colors.textSecondary, 1.3);
        const qreal textLeft = 50, textRight = width() - 44.0;
        QFont hint = font();
        hint.setPointSizeF(font().pointSizeF() * 0.86);
        const QFontMetricsF titleMetrics{font()}, hintMetrics{hint};
        qreal y = (height() - titleMetrics.height() - hintMetrics.height() - 1) / 2;
        painter.setFont(font());
        painter.setPen(colors.text);
        painter.drawText(
            QRectF{textLeft, y, textRight - textLeft, titleMetrics.height()}, Qt::AlignLeft,
            text());
        y += titleMetrics.height() + 1;
        painter.setFont(hint);
        painter.setPen(colors.textSecondary);
        painter.drawText(
            QRectF{textLeft, y, textRight - textLeft, hintMetrics.height()}, Qt::AlignLeft, _hint);
        if (on) {
            PaintSvg(
                painter, QRectF{width() - 34.0, (height() - 13) / 2.0, 16, 13}, Icons::kCheck,
                "0 0 16 13", colors.accent, 2);
        }
    }

    void focusInEvent(QFocusEvent *event) override
    {
        _keyboardFocus =
            event->reason() == Qt::TabFocusReason || event->reason() == Qt::BacktabFocusReason;
        QAbstractButton::focusInEvent(event);
    }

private:
    const char *_icon;
    QString _hint;
    bool _keyboardFocus{false};
};

//
// Two pages side by side: the home page and the open category, which slides in from the right.
//
class SlideView : public QWidget
{
public:
    SlideView(QWidget *home, QWidget *page, QWidget *parent)
        : QWidget{parent}, _home{home}, _page{page}
    {
        _home->setParent(this);
        _page->setParent(this);
        _page->hide();
    }

    bool ShowsPage() const
    {
        return _showsPage;
    }

    void Slide(bool toPage, bool animated)
    {
        if (_animation != nullptr) {
            _animation->stop();
            delete _animation;
            _animation = nullptr;
        }
        _showsPage = toPage;
        if (!animated || !isVisible()) {
            Place();
            return;
        }
        // The page slides over the home page, which drifts a third of the way out.
        const int w = width();
        _home->resize(size());
        _page->resize(size());
        if (toPage && _page->isHidden()) {
            _page->move(w, 0);
        }
        if (!toPage && _home->isHidden()) {
            _home->move(-w / 3, 0);
        }
        _home->show();
        _page->show();
        _page->raise();
        auto *group = new QParallelAnimationGroup{this};
        for (auto [widget, endX] :
             {std::pair{_home, toPage ? -w / 3 : 0}, std::pair{_page, toPage ? 0 : w}})
        {
            auto *animation = new QPropertyAnimation{widget, "pos", group};
            animation->setDuration(280);
            animation->setEasingCurve(QEasingCurve::OutCubic);
            animation->setStartValue(widget->pos());
            animation->setEndValue(QPoint{endX, 0});
            group->addAnimation(animation);
        }
        connect(group, &QParallelAnimationGroup::finished, this, [this] { Place(); });
        _animation = group;
        group->start();
    }

protected:
    void resizeEvent(QResizeEvent *) override
    {
        if (_animation != nullptr && _animation->state() == QAbstractAnimation::Running) {
            _animation->stop();
        }
        Place();
    }

private:
    void Place()
    {
        const QSize size = this->size();
        _home->setGeometry(QRect{QPoint{_showsPage ? -size.width() : 0, 0}, size});
        _page->setGeometry(QRect{QPoint{_showsPage ? 0 : size.width(), 0}, size});
        _home->setVisible(!_showsPage);
        _page->setVisible(_showsPage);
        if (_showsPage) {
            _page->raise();
        }
    }

    QWidget *_home, *_page;
    bool _showsPage{false};
    QAbstractAnimation *_animation{nullptr};
};

} // namespace SettingsUi

using SettingsUi::CheckRow;
using SettingsUi::NavRow;

SettingsWindow::SettingsWindow(
    std::function<int()> getCurrentLocaleIndex, Core::QuickConnect::Controller &quickConnect,
    QWidget *parent)
    : QDialog{parent}, _getCurrentLocaleIndex{std::move(getCurrentLocaleIndex)},
      _quickConnect{quickConnect}
{
    setObjectName("SettingsWindow");
    setMinimumSize(380, 480);
    resize(400, 600);

    auto *outer = new QVBoxLayout{this};
    outer->setContentsMargins(0, 0, 0, 0);
    outer->setSpacing(0);

    // Home
    auto *homeContent = new QWidget;
    BuildHome(homeContent);
    _homeScroll = MakeScrollArea("homeScrollArea", homeContent, nullptr);

    // A category: back button and breadcrumb above the scrolling pages.
    auto *pageView = new QWidget;
    auto *pageLayout = new QVBoxLayout{pageView};
    pageLayout->setContentsMargins(0, 0, 0, 0);
    pageLayout->setSpacing(0);
    auto *header = new QWidget{pageView};
    auto *headerLayout = new QHBoxLayout{header};
    headerLayout->setContentsMargins(10, 8, 16, 10);
    headerLayout->setSpacing(6);
    _back = new QPushButton{header};
    _back->setObjectName("pbBack");
    _back->setProperty("cssClass", "navBack");
    _back->setFixedSize(32, 32);
    _back->setAutoDefault(false);
    _back->setCursor(Qt::PointingHandCursor);
    _crumbHome = new QPushButton{header};
    _crumbHome->setProperty("cssClass", "crumbLink");
    _crumbHome->setAutoDefault(false);
    _crumbHome->setCursor(Qt::PointingHandCursor);
    _crumbArrow = MakeLabel("crumb", header);
    _crumbTitle = MakeLabel("crumbCurrent", header, "lbPageTitle");
    headerLayout->addWidget(_back);
    headerLayout->addSpacing(2);
    headerLayout->addWidget(_crumbHome);
    headerLayout->addWidget(_crumbArrow);
    headerLayout->addWidget(_crumbTitle, 1);
    pageLayout->addWidget(header);

    _pages = new QStackedWidget;
    _pages->setObjectName("pages");
    for (auto *page :
         {BuildPressAndHold(), BuildListening(), BuildAccessibility(), BuildPlayback(),
          BuildBatteryDisplay(), BuildConnection(), BuildGeneral(), BuildAbout()})
    {
        _pages->addWidget(page);
        // Only the open page counts toward the stack's size (see ShowPage).
        page->setSizePolicy(QSizePolicy::Ignored, QSizePolicy::Ignored);
    }
    _pageScroll = MakeScrollArea("pagesScrollArea", _pages, pageView);
    pageLayout->addWidget(_pageScroll, 1);

    _slide = new SettingsUi::SlideView{_homeScroll, pageView, this};
    outer->addWidget(_slide, 1);

    connect(_back, &QPushButton::clicked, this, [this] { ShowPage(Page::Home, true); });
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

    Retranslate();
    connect(&Theme::Manager::Instance(), &Theme::Manager::Changed, this, [this] {
        UpdateDescriptions();
        update();
    });

    connect(&_quickConnect, &Core::QuickConnect::Controller::DevicesChanged, this, [this] {
        UpdateQuickConnectDevices(GetCurrent());
    });

    Update(GetCurrent(), false);
    ConnectSettings();
    UpdateAirPods();
}

void SettingsWindow::BuildHome(QWidget *home)
{
    auto *layout = new QVBoxLayout{home};
    layout->setContentsMargins(16, 12, 12, 20);
    layout->setSpacing(4);
    home->setProperty("cssClass", "settingsPage");

    _deviceCard = new SettingsUi::DeviceCard{home};
    layout->addWidget(_deviceCard);

    _noiseCard = MakeCard(home);
    _noiseCard->setObjectName("noiseControlCard");
    auto *noiseLayout = static_cast<QVBoxLayout *>(_noiseCard->layout());
    noiseLayout->setContentsMargins(12, 10, 12, 12);
    noiseLayout->setSpacing(8);
    _noiseTitle = MakeLabel("cardTitle", _noiseCard);
    noiseLayout->addWidget(_noiseTitle);
    _noiseControl = new Widget::SegmentedControl{_noiseCard};
    _noiseControl->setObjectName("noiseControl");
    _noiseControl->setMinimumHeight(36);
    noiseLayout->addWidget(_noiseControl);
    layout->addWidget(_noiseCard);
    connect(_noiseControl, &Widget::SegmentedControl::Activated, this, [this](int index) {
        emit ListeningModeRequested(static_cast<Core::Aap::ListeningMode>(index + 1));
    });

    const std::array icons{
        Icons::kPress,   Icons::kListening,  Icons::kAccessibility, Icons::kPlayback,
        Icons::kBattery, Icons::kConnection, Icons::kGeneral,       Icons::kAbout,
    };
    for (size_t i = 0; i < _nav.size(); ++i) {
        _nav[i] = new NavRow{icons[i], home};
    }

    _groupAirPods = MakeLabel("sectionTitle", home);
    layout->addSpacing(10);
    layout->addWidget(_groupAirPods);
    _airPodsNavCard = MakeCard(home);
    for (size_t i = 0; i < 3; ++i) {
        if (i > 0) {
            _airPodsNavSeparators[i - 1] = MakeSeparator(_airPodsNavCard);
            _airPodsNavCard->layout()->addWidget(_airPodsNavSeparators[i - 1]);
        }
        _airPodsNavCard->layout()->addWidget(_nav[i]);
    }
    layout->addWidget(_airPodsNavCard);

    _groupThisPc = MakeLabel("sectionTitle", home);
    layout->addSpacing(10);
    layout->addWidget(_groupThisPc);
    auto *pcCard = MakeCard(home);
    for (size_t i = 3; i < 7; ++i) {
        if (i > 3) {
            pcCard->layout()->addWidget(MakeSeparator(pcCard));
        }
        pcCard->layout()->addWidget(_nav[i]);
    }
    layout->addWidget(pcCard);

    layout->addSpacing(14);
    auto *aboutCard = MakeCard(home);
    aboutCard->layout()->addWidget(_nav[7]);
    layout->addWidget(aboutCard);
    layout->addStretch(1);

    // Rows clip their hover colour to the card's rounded corners.
    for (auto *card : {_airPodsNavCard, pcCard, aboutCard}) {
        card->setProperty("clipRows", true);
    }
}

QWidget *SettingsWindow::BuildPressAndHold()
{
    QVBoxLayout *layout{nullptr};
    auto *page = MakePage(nullptr, layout);

    auto *card = MakeCard(page);
    card->setObjectName("cardPressAndHold");
    auto *head = new QWidget{card};
    auto *headLayout = new QVBoxLayout{head};
    headLayout->setContentsMargins(16, 12, 16, 8);
    headLayout->setSpacing(1);
    _cycleTitle = MakeLabel("cardTitle", head);
    _cycleDescription = MakeLabel("cardDescription", head);
    _cycleDescription->setWordWrap(true);
    headLayout->addWidget(_cycleTitle);
    headLayout->addWidget(_cycleDescription);
    card->layout()->addWidget(head);
    for (size_t i = 0; i < _cycleModes.size(); ++i) {
        const auto mode = static_cast<Core::Aap::ListeningMode>(i + 1);
        card->layout()->addWidget(MakeSeparator(card));
        _cycleModes[i] = new CheckRow{Icons::kModes[i], card};
        _cycleModes[i]->setObjectName(QString{"cbCycleMode%1"}.arg(i + 1));
        card->layout()->addWidget(_cycleModes[i]);
        connect(_cycleModes[i], &QAbstractButton::clicked, this, [this, mode](bool checked) {
            OnCycleModeToggled(mode, checked);
        });
    }
    card->layout()->addWidget(MakeSeparator(card));
    _cycleOrder = MakeLabel("cardFooter", card, "lbCycleOrder");
    _cycleOrder->setWordWrap(true);
    _cycleOrder->setContentsMargins(16, 10, 16, 10);
    card->layout()->addWidget(_cycleOrder);
    layout->addWidget(card);

    _durationBox = MakeComboBox("cbPressAndHoldDuration", page);
    for (int i = 0; i < 3; ++i) {
        _durationBox->addItem({});
    }
    _durationCard = MakeCard(page);
    QLabel *unused{nullptr};
    _durationCard->layout()->addWidget(
        MakeRow(_durationCard, _durationTitle, unused, _durationBox));
    layout->addWidget(_durationCard);
    connect(_durationBox, qOverload<int>(&QComboBox::activated), this, [this](int index) {
        emit PressAndHoldDurationRequested(static_cast<uint8_t>(index));
    });

    layout->addStretch(1);
    return page;
}

QWidget *SettingsWindow::BuildListening()
{
    QVBoxLayout *layout{nullptr};
    auto *page = MakePage(nullptr, layout);
    _listeningCard = MakeCard(page);

    _strengthSlider = new QSlider;
    _strengthSlider->setObjectName("hsAdaptiveStrength");
    _strengthSlider->setRange(0, 100);
    _strengthSlider->setSingleStep(25);
    _strengthSlider->setPageStep(25);
    _strengthRow = MakeSliderRow(
        _listeningCard, _strengthSlider, _strengthTitle, _strengthDescription, _strengthValue,
        _strengthMore, _strengthLess);
    _listeningCard->layout()->addWidget(_strengthRow);

    const auto addToggle = [this](
                               AapRow &row, QLabel *&title, QLabel *&description,
                               Widget::ToggleSwitch *&toggle, const QString &name, auto signal) {
        row.separator = MakeSeparator(_listeningCard);
        _listeningCard->layout()->addWidget(row.separator);
        toggle = new Widget::ToggleSwitch;
        toggle->setObjectName(name);
        row.row = MakeRow(_listeningCard, title, description, toggle, {}, QString{""});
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
    auto *page = MakePage(nullptr, layout);
    _accessCard = MakeCard(page);

    _oneBudSwitch = new Widget::ToggleSwitch;
    _oneBudSwitch->setObjectName("cbOneBudNoiseCancellation");
    _oneBudRow.row =
        MakeRow(_accessCard, _oneBudTitle, _oneBudDescription, _oneBudSwitch, {}, QString{""});
    _accessCard->layout()->addWidget(_oneBudRow.row);
    connect(_oneBudSwitch, &QCheckBox::clicked, this, [this](bool checked) {
        emit OneBudNoiseCancellationRequested(checked);
    });

    _toneRow.separator = MakeSeparator(_accessCard);
    _accessCard->layout()->addWidget(_toneRow.separator);
    _toneSlider = new QSlider;
    _toneSlider->setObjectName("hsToneVolume");
    _toneSlider->setRange(20, 100);
    _toneSlider->setSingleStep(20);
    _toneSlider->setPageStep(20);
    QLabel *lower{nullptr}, *upper{nullptr};
    _toneRow.row = MakeSliderRow(
        _accessCard, _toneSlider, _toneTitle, _toneDescription, _toneValue, lower, upper);
    lower->setText(QStringLiteral("20%"));
    upper->setText(QStringLiteral("100%"));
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
    auto *page = MakePage(nullptr, layout);
    auto *card = MakeCard(page);
    card->setObjectName("cardPlayback");
    _cbAutoEarDetection = new Widget::ToggleSwitch;
    _cbAutoEarDetection->setObjectName("cbAutoEarDetection");
    card->layout()->addWidget(MakeRow(
        card, _lbAutoEarDetection, _lbDescAutoEarDetection, _cbAutoEarDetection,
        "lbAutoEarDetection", "lbDescAutoEarDetection"));
    card->layout()->addWidget(MakeSeparator(card));
    _cbLowAudioLatency = new Widget::ToggleSwitch;
    _cbLowAudioLatency->setObjectName("cbLowAudioLatency");
    card->layout()->addWidget(MakeRow(
        card, _lbLowAudioLatency, _lbDescLowAudioLatency, _cbLowAudioLatency, "lbLowAudioLatency",
        "lbDescLowAudioLatency"));
    layout->addWidget(card);
    layout->addStretch(1);
    return page;
}

QWidget *SettingsWindow::BuildBatteryDisplay()
{
    QVBoxLayout *layout{nullptr};
    auto *page = MakePage(nullptr, layout);
    auto *card = MakeCard(page);
    card->setObjectName("cardBatteryDisplay");
    QLabel *unused{nullptr};
    _cbTaskbarBattery = MakeComboBox("cbTaskbarBattery", card);
    _cbTrayIconBattery = MakeComboBox("cbTrayIconBattery", card);
    for (int i = 0; i < 3; ++i) {
        _cbTaskbarBattery->addItem({});
        _cbTrayIconBattery->addItem({});
    }
    card->layout()->addWidget(MakeRow(card, _lbTaskbar, unused, _cbTaskbarBattery, "lbTaskbar"));
    card->layout()->addWidget(MakeSeparator(card));
    card->layout()->addWidget(MakeRow(card, _lbTrayIcon, unused, _cbTrayIconBattery, "lbTrayIcon"));
    card->layout()->addWidget(MakeSeparator(card));
    _cbLidPopup = new Widget::ToggleSwitch;
    _cbLidPopup->setObjectName("cbLidPopup");
    card->layout()->addWidget(
        MakeRow(card, _lbLidPopup, _lbDescLidPopup, _cbLidPopup, "lbLidPopup", "lbDescLidPopup"));
    layout->addWidget(card);
    layout->addStretch(1);
    return page;
}

QWidget *SettingsWindow::BuildConnection()
{
    QVBoxLayout *layout{nullptr};
    auto *page = MakePage(nullptr, layout);
    auto *card = MakeCard(page);
    card->setObjectName("cardTrayQuickConnect");

    auto *deviceRow = new QWidget{card};
    auto *deviceLayout = new QVBoxLayout{deviceRow};
    deviceLayout->setContentsMargins(16, 12, 16, 12);
    deviceLayout->setSpacing(8);
    _lbQuickConnectDevice = MakeLabel("cardTitle", deviceRow, "lbQuickConnectDevice");
    _cbTrayQuickConnectDevice = MakeComboBox("cbTrayQuickConnectDevice", deviceRow);
    _cbTrayQuickConnectDevice->setSizeAdjustPolicy(
        QComboBox::AdjustToMinimumContentsLengthWithIcon);
    _cbTrayQuickConnectDevice->setMinimumContentsLength(12);
    deviceLayout->addWidget(_lbQuickConnectDevice);
    deviceLayout->addWidget(_cbTrayQuickConnectDevice);
    card->layout()->addWidget(deviceRow);

    card->layout()->addWidget(MakeSeparator(card));
    _cbTrayQuickConnectEnabled = new Widget::ToggleSwitch;
    _cbTrayQuickConnectEnabled->setObjectName("cbTrayQuickConnectEnabled");
    card->layout()->addWidget(MakeRow(
        card, _lbTrayQuickConnect, _lbDescTrayQuickConnect, _cbTrayQuickConnectEnabled,
        "lbTrayQuickConnect", "lbDescTrayQuickConnect"));
    card->layout()->addWidget(MakeSeparator(card));
    _cbAudioAutoConnectEnabled = new Widget::ToggleSwitch;
    _cbAudioAutoConnectEnabled->setObjectName("cbAudioAutoConnectEnabled");
    card->layout()->addWidget(MakeRow(
        card, _lbAudioAutoConnect, _lbDescAudioAutoConnect, _cbAudioAutoConnectEnabled,
        "lbAudioAutoConnect", "lbDescAudioAutoConnect"));
    layout->addWidget(card);

    auto *rangeCard = MakeCard(page);
    _hsMaxReceivingRange = new QSlider;
    _hsMaxReceivingRange->setObjectName("hsMaxReceivingRange");
    _hsMaxReceivingRange->setRange(50, 100);
    rangeCard->layout()->addWidget(MakeSliderRow(
        rangeCard, _hsMaxReceivingRange, _lbRange, _lbDescRange, _lbRangeValue, _lbRangeNear,
        _lbRangeFar));
    layout->addWidget(rangeCard);
    layout->addStretch(1);
    return page;
}

QWidget *SettingsWindow::BuildGeneral()
{
    QVBoxLayout *layout{nullptr};
    auto *page = MakePage(nullptr, layout);
    auto *card = MakeCard(page);
    QLabel *unused{nullptr};
    _cbAppearanceMode = MakeComboBox("cbAppearanceMode", card);
    for (int i = 0; i < 3; ++i) {
        _cbAppearanceMode->addItem({});
    }
    card->layout()->addWidget(
        MakeRow(card, _lbAppearance, unused, _cbAppearanceMode, "lbAppearance"));
    card->layout()->addWidget(MakeSeparator(card));
    _cbLanguages = MakeComboBox("cbLanguages", card);
    card->layout()->addWidget(MakeRow(card, _lbLanguage, unused, _cbLanguages, "lbLanguage"));
    card->layout()->addWidget(MakeSeparator(card));
    _cbAutoRun = new Widget::ToggleSwitch;
    _cbAutoRun->setObjectName("cbAutoRun");
    card->layout()->addWidget(MakeRow(card, _lbAutoRun, unused, _cbAutoRun, "lbAutoRun"));
    layout->addWidget(card);

    _troubleshootingTitle = MakeLabel("sectionTitle", page);
    layout->addSpacing(10);
    layout->addWidget(_troubleshootingTitle);
    auto *trouble = MakeCard(page);
    const auto makeButton = [trouble](const QString &name, const char *cssClass = nullptr) {
        auto *button = new QPushButton{trouble};
        button->setObjectName(name);
        button->setAutoDefault(false);
        if (cssClass != nullptr) {
            button->setProperty("cssClass", cssClass);
        }
        return button;
    };
    _pbOpenLogsDirectory = makeButton("pbOpenLogsDirectory");
    _pbRestoreDefaults = makeButton("pbRestoreDefaults");
    _pbUnbind = makeButton("pbUnbind", "danger");
    trouble->layout()->addWidget(
        MakeRow(trouble, _lbLogs, _lbDescLogs, _pbOpenLogsDirectory, "lbLogs", "lbDescLogs"));
    trouble->layout()->addWidget(MakeSeparator(trouble));
    trouble->layout()->addWidget(MakeRow(
        trouble, _lbRestore, _lbDescRestore, _pbRestoreDefaults, "lbRestore", "lbDescRestore"));
    trouble->layout()->addWidget(MakeSeparator(trouble));
    trouble->layout()->addWidget(
        MakeRow(trouble, _lbUnbind, _lbDescUnbind, _pbUnbind, "lbUnbind", "lbDescUnbind"));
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

QWidget *SettingsWindow::BuildAbout()
{
    QVBoxLayout *layout{nullptr};
    auto *page = MakePage(nullptr, layout);

    auto *card = MakeCard(page);
    auto *head = new QWidget{card};
    auto *headLayout = new QVBoxLayout{head};
    headLayout->setContentsMargins(16, 18, 16, 16);
    headLayout->setSpacing(4);
    auto *icon = new QLabel{head};
    icon->setPixmap(qApp->windowIcon().pixmap(48, 48));
    icon->setAlignment(Qt::AlignHCenter);
    _lbAppName = MakeLabel("appTitle", head, "lbAppName");
    _lbAppName->setText(QStringLiteral("AirPodsDesktop"));
    _lbAppName->setAlignment(Qt::AlignHCenter);
    _lbVersion = MakeLabel("cardDescription", head, "lbVersion");
    _lbVersion->setAlignment(Qt::AlignHCenter);
    _lbVersion->setOpenExternalLinks(true);
    _lbCopyright = MakeLabel("cardDescription", head, "lbCopyright");
    _lbCopyright->setAlignment(Qt::AlignHCenter);
    _lbCopyright->setText(QStringLiteral("Copyright © 2021-2022 SpriteOvO"));
    headLayout->addWidget(icon);
    headLayout->addWidget(_lbAppName);
    headLayout->addWidget(_lbVersion);
    headLayout->addWidget(_lbCopyright);
    card->layout()->addWidget(head);
    layout->addWidget(card);

    auto *links = MakeCard(page);
    for (auto *label : {&_lbSource, &_lbLicense}) {
        if (label == &_lbLicense) {
            links->layout()->addWidget(MakeSeparator(links));
        }
        *label = MakeLabel("cardLink", links);
        (*label)->setOpenExternalLinks(true);
        (*label)->setContentsMargins(16, 14, 16, 14);
        links->layout()->addWidget(*label);
    }
    layout->addWidget(links);

    _lbCreditsTitle = MakeLabel("sectionTitle", page);
    layout->addSpacing(10);
    layout->addWidget(_lbCreditsTitle);
    auto *credits = MakeCard(page);
    _tbCredits = new QTextBrowser{credits};
    _tbCredits->setObjectName("tbCredits");
    _tbCredits->setOpenExternalLinks(true);
    _tbCredits->setFrameShape(QFrame::NoFrame);
    _tbCredits->setMinimumHeight(180);
    _tbCredits->setContentsMargins(12, 8, 12, 8);
    credits->layout()->setContentsMargins(10, 6, 10, 6);
    credits->layout()->addWidget(_tbCredits);
    layout->addWidget(credits);
    layout->addStretch(1);

    auto versionText =
        QString{"<a href=\"%1\">v%2</a>"}.arg(Config::UrlCurrentRelease).arg(CONFIG_VERSION_STRING);
#if defined APD_BUILD_GIT_HASH
    versionText +=
        QString{" (<a href=\"%1\">%2</a>)"}
            .arg(QString{"%1/commit/%2"}.arg(Config::UrlRepository).arg(APD_BUILD_GIT_HASH))
            .arg(QString{APD_BUILD_GIT_HASH}.left(7));
#endif
    _lbVersion->setText(versionText);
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

    connect(_cbLanguages, qOverload<int>(&QComboBox::currentIndexChanged), this, [this](int index) {
        if (_trigger) {
            OnLanguageChanged(index);
        }
    });
    connect(
        _cbAppearanceMode, qOverload<int>(&QComboBox::currentIndexChanged), this,
        [this](int index) {
            if (!_trigger || index < static_cast<int>(AppearanceMode::System) ||
                index > static_cast<int>(AppearanceMode::Dark))
            {
                return;
            }
            ModifiableAccess()->appearance_mode = static_cast<AppearanceMode>(index);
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
        _lbRangeValue->setText(QString{"−%1 dBm"}.arg(value));
        if (_trigger) {
            ModifiableAccess()->rssi_min = -value;
        }
    });
    connect(_pbOpenLogsDirectory, &QPushButton::clicked, this, [] {
        Utils::File::OpenFileLocation(Logger::GetLogFilePath());
    });
    connect(_pbRestoreDefaults, &QPushButton::clicked, this, [this] { RestoreDefaults(); });
    connect(_pbUnbind, &QPushButton::clicked, this, [this] {
        _pbUnbind->setDisabled(true);
        ModifiableAccess()->device_address = 0;
    });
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
        _pages->adjustSize();
        _crumbTitle->setText(PageTitle(page));
        _crumbTitle->setAccessibleName(PageTitle(page));
        _pageScroll->verticalScrollBar()->setValue(0);
    }
    _slide->Slide(page != Page::Home, animated);
    if (page != Page::Home) {
        _back->setFocus();
    }
    else if (isVisible()) {
        _homeScroll->setFocus();
    }
}

QString SettingsWindow::PageTitle(Page page) const
{
    switch (page) {
    case Page::PressAndHold:
        return tr("Press and hold");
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
    default:
        return QStringLiteral("AirPods");
    }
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

void SettingsWindow::UpdateAirPods()
{
    _deviceCard->SetState(_state);
    const Core::Aap::Controls controls =
        _state.has_value() ? _state->controls : Core::Aap::Controls{};

    const auto mode = controls.listeningMode;
    _noiseCard->setVisible(mode.has_value());
    _noiseControl->SetSelected(
        mode.has_value() ? std::optional<int>{static_cast<int>(*mode) - 1} : std::nullopt);

    // Press and hold: offered with noise control even when the AirPods do not report it, since
    // AirPods 5 applies the setting but never reports it (AapAccess.md 8.28). The picks wait here
    // until there are two to send.
    const auto hold = controls.pressAndHoldModes;
    if (hold.has_value()) {
        _pendingPressAndHold = 0;
    }
    const uint8_t shown = hold.value_or(_pendingPressAndHold);
    const bool pressVisible = mode.has_value() || hold.has_value();
    for (size_t i = 0; i < _cycleModes.size(); ++i) {
        const auto bit = Core::Aap::ModeBit(static_cast<Core::Aap::ListeningMode>(i + 1));
        const bool on = (shown & bit) != 0;
        _cycleModes[i]->setChecked(on);
        const bool locked = on && std::popcount(shown) <= 2 && hold.has_value();
        _cycleModes[i]->setToolTip(locked ? tr("At least two modes stay selected.") : QString{});
    }
    UpdateCycleOrder();
    const auto duration = controls.pressAndHoldDuration;
    _durationCard->setVisible(duration.has_value());
    if (duration.has_value() && *duration < 3) {
        _durationBox->setCurrentIndex(*duration);
    }

    // Listening
    const auto previousTrigger = _trigger;
    _trigger = false;
    const auto strength = controls.adaptiveStrength;
    _strengthRow->setVisible(strength.has_value());
    if (strength.has_value() && !_strengthSlider->isSliderDown()) {
        _strengthSlider->setValue(*strength);
        _strengthValue->setText(QString::number(*strength));
    }
    const auto setToggle = [](AapRow &row, Widget::ToggleSwitch *toggle,
                              const std::optional<bool> &value) {
        row.row->setVisible(value.has_value());
        if (value.has_value() && toggle->isChecked() != *value) {
            toggle->setChecked(*value);
        }
    };
    setToggle(_personalizedRow, _personalizedSwitch, controls.personalizedVolume);
    setToggle(_conversationRow, _conversationSwitch, controls.conversationAwareness);
    setToggle(_sleepRow, _sleepSwitch, controls.sleepDetection);
    RelayoutSeparators(
        {{_strengthRow, nullptr},
         {_personalizedRow.row, _personalizedRow.separator},
         {_conversationRow.row, _conversationRow.separator},
         {_sleepRow.row, _sleepRow.separator}});
    const bool listeningVisible = strength.has_value() || controls.personalizedVolume.has_value() ||
                                  controls.conversationAwareness.has_value() ||
                                  controls.sleepDetection.has_value();

    // Accessibility
    setToggle(_oneBudRow, _oneBudSwitch, controls.oneBudNoiseCancellation);
    const auto tone = controls.toneVolume;
    _toneRow.row->setVisible(tone.has_value());
    if (tone.has_value() && !_toneSlider->isSliderDown()) {
        _toneSlider->setValue(std::max<int>(20, *tone));
        _toneValue->setText(QString{"%1%"}.arg(*tone));
    }
    RelayoutSeparators({{_oneBudRow.row, nullptr}, {_toneRow.row, _toneRow.separator}});
    const bool accessVisible = controls.oneBudNoiseCancellation.has_value() || tone.has_value();
    _trigger = previousTrigger;

    // The AirPods' own categories appear once the AirPods reported something for them.
    _nav[0]->setVisible(pressVisible);
    _nav[1]->setVisible(listeningVisible);
    _nav[2]->setVisible(accessVisible);
    const bool anyAirPods = pressVisible || listeningVisible || accessVisible;
    _groupAirPods->setVisible(anyAirPods);
    _airPodsNavCard->setVisible(anyAirPods);
    RelayoutSeparators(
        {{_nav[0], nullptr},
         {_nav[1], _airPodsNavSeparators[0]},
         {_nav[2], _airPodsNavSeparators[1]}});

    const bool onAirPodsPage =
        _page == Page::PressAndHold || _page == Page::Listening || _page == Page::Accessibility;
    if (onAirPodsPage && _nav[static_cast<int>(_page) - 1]->isHidden()) {
        ShowPage(Page::Home, isVisible());
    }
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
    _cycleOrder->setText(
        names.isEmpty() ? QString{}
                        : tr("Press and hold switches: %1").arg(names.join(QStringLiteral(" → "))));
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
        UpdateAirPods();
        return;
    }
    _pendingPressAndHold = 0;
    emit PressAndHoldModesRequested(next);
    // Shown as picked until the AirPods report back.
    UpdateCycleOrder();
    UpdateSummaries();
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
    _nav[0]->SetSummary(cycle.join(QStringLiteral(" → ")));
    _nav[1]->SetSummary(
        controls.adaptiveStrength.has_value()
            ? tr("Adaptive strength %1").arg(*controls.adaptiveStrength)
            : QString{});
    _nav[2]->SetSummary(
        controls.toneVolume.has_value() ? tr("Tone volume %1%").arg(*controls.toneVolume)
                                        : QString{});
    _nav[3]->SetSummary(
        _cbAutoEarDetection->isChecked() ? tr("Ear detection is on") : tr("Ear detection is off"));
    _nav[4]->SetSummary(tr("Taskbar: %1").arg(_cbTaskbarBattery->currentText()));
    _nav[5]->SetSummary(
        _cbTrayQuickConnectEnabled->isChecked() ? tr("Click the tray icon to connect")
                                                : tr("Quick connect is off"));
    _nav[6]->SetSummary(
        QString{"%1 · %2"}.arg(_cbAppearanceMode->currentText(), _cbLanguages->currentText()));
    _nav[7]->SetSummary(tr("Version %1").arg(CONFIG_VERSION_STRING));
}

void SettingsWindow::Retranslate()
{
    setWindowTitle(tr("AirPodsDesktop Settings"));
    _crumbHome->setText(QStringLiteral("AirPods"));
    _crumbArrow->setText(QStringLiteral("›"));
    _back->setToolTip(tr("Back"));
    _back->setAccessibleName(tr("Back"));

    _noiseTitle->setText(tr("Noise control"));
    _noiseControl->SetItems(
        {tr("Off"), tr("Noise cancellation"), tr("Transparency"), tr("Adaptive")});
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

    // Press and hold
    _cycleTitle->setText(tr("Switch between these modes"));
    _cycleDescription->setText(
        tr("Press and hold the stem of either AirPod to go to the next mode you select. Select at "
           "least two."));
    const std::array modeNames{
        tr("Off"), tr("Noise cancellation"), tr("Transparency"), tr("Adaptive")};
    const std::array modeHints{
        tr("No noise processing"), tr("Blocks outside sound"), tr("Lets outside sound in"),
        tr("Adjusts to your surroundings")};
    for (size_t i = 0; i < _cycleModes.size(); ++i) {
        _cycleModes[i]->setText(modeNames[i]);
        _cycleModes[i]->setAccessibleName(modeNames[i]);
        _cycleModes[i]->SetHint(modeHints[i]);
    }
    _durationTitle->setText(tr("Press and hold duration"));
    // iOS names the choices Default, Shorter, Shortest (AapAccess.md 8.30).
    _durationBox->setItemText(0, tr("Default"));
    _durationBox->setItemText(1, tr("Shorter"));
    _durationBox->setItemText(2, tr("Shortest"));
    _durationBox->setAccessibleName(_durationTitle->text());
    UpdateCycleOrder();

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
    for (auto [label, toggle] :
         {std::pair{_personalizedTitle, _personalizedSwitch},
          std::pair{_conversationTitle, _conversationSwitch}, std::pair{_sleepTitle, _sleepSwitch}})
    {
        toggle->setAccessibleName(label->text());
    }

    // Accessibility
    _oneBudTitle->setText(tr("Noise cancellation with one AirPod"));
    _oneBudDescription->setText(tr("Lets noise cancellation work with only one AirPod in."));
    _oneBudSwitch->setAccessibleName(_oneBudTitle->text());
    _toneTitle->setText(tr("Tone volume"));
    _toneDescription->setText(
        tr("The sounds the AirPods play, such as when switching modes or when the battery is "
           "low."));
    _toneSlider->setAccessibleName(_toneTitle->text());

    // Playback
    _lbAutoEarDetection->setText(tr("Automatic ear detection"));
    _lbLowAudioLatency->setText(tr("Low audio latency"));

    // Battery display
    _lbTaskbar->setText(tr("Display battery on taskbar"));
    _cbTaskbarBattery->setItemText(0, tr("Disable"));
    _cbTaskbarBattery->setItemText(1, tr("As text"));
    _cbTaskbarBattery->setItemText(2, tr("As icon"));
    _lbTrayIcon->setText(tr("Display battery on tray icon"));
    _cbTrayIconBattery->setItemText(0, tr("Disable"));
    _cbTrayIconBattery->setItemText(1, tr("When low battery"));
    _cbTrayIconBattery->setItemText(2, tr("Always"));
    _lbLidPopup->setText(tr("Show battery when the case opens"));

    // Connection
    _lbQuickConnectDevice->setText(tr("Device"));
    _lbTrayQuickConnect->setText(tr("Connect the selected device on a tray icon click"));
    _lbAudioAutoConnect->setText(tr("Connect automatically when audio starts playing"));
    _lbRange->setText(tr("Bluetooth maximum receiving range"));
    _lbDescRange->setText(tr("The farther it reaches, the easier it picks up other AirPods."));
    _lbRangeNear->setText(tr("Nearer"));
    _lbRangeFar->setText(tr("Farther"));
    _lbRangeValue->setText(QString{"−%1 dBm"}.arg(_hsMaxReceivingRange->value()));
    _hsMaxReceivingRange->setAccessibleName(_lbRange->text());
    _cbTrayQuickConnectDevice->setAccessibleName(_lbQuickConnectDevice->text());

    // General
    _lbAppearance->setText(tr("Appearance"));
    _cbAppearanceMode->setItemText(0, tr("Use system setting"));
    _cbAppearanceMode->setItemText(1, tr("Light"));
    _cbAppearanceMode->setItemText(2, tr("Dark"));
    _lbLanguage->setText(tr("Language"));
    _lbAutoRun->setText(tr("Launch when system starts"));
    _troubleshootingTitle->setText(tr("Troubleshooting"));
    _lbLogs->setText(tr("Log files"));
    _lbDescLogs->setText(tr("Log files help when reporting an issue."));
    _pbOpenLogsDirectory->setText(tr("Open folder"));
    _lbRestore->setText(tr("Restore defaults"));
    _lbDescRestore->setText(tr("Restores this PC's settings. The AirPods' own stay as they are."));
    _pbRestoreDefaults->setText(tr("Restore"));
    _lbUnbind->setText(tr("Unbind AirPods"));
    _lbDescUnbind->setText(tr("Forget the bound AirPods so that another pair can be bound."));
    _pbUnbind->setText(tr("Unbind"));

    // About
    _lbSource->setText(QString{"<a href=\"%1\">%2</a>"}.arg(
        QString::fromUtf8(Config::UrlRepository), tr("Source code on GitHub")));
    _lbLicense->setText(QString{"<a href=\"%1\">%2</a>"}.arg(
        QString::fromUtf8(Config::UrlLicense), tr("License (GPLv3)")));
    _lbCreditsTitle->setText(tr("Credits"));

    for (auto [label, box] :
         {std::pair{_lbLowAudioLatency, static_cast<QWidget *>(_cbLowAudioLatency)},
          std::pair{_lbAutoEarDetection, static_cast<QWidget *>(_cbAutoEarDetection)},
          std::pair{_lbLidPopup, static_cast<QWidget *>(_cbLidPopup)},
          std::pair{_lbTrayQuickConnect, static_cast<QWidget *>(_cbTrayQuickConnectEnabled)},
          std::pair{_lbAudioAutoConnect, static_cast<QWidget *>(_cbAudioAutoConnectEnabled)},
          std::pair{_lbAppearance, static_cast<QWidget *>(_cbAppearanceMode)},
          std::pair{_lbLanguage, static_cast<QWidget *>(_cbLanguages)},
          std::pair{_lbAutoRun, static_cast<QWidget *>(_cbAutoRun)},
          std::pair{_lbTaskbar, static_cast<QWidget *>(_cbTaskbarBattery)},
          std::pair{_lbTrayIcon, static_cast<QWidget *>(_cbTrayIconBattery)}})
    {
        label->setBuddy(box);
        box->setAccessibleName(label->text());
    }

    if (_page != Page::Home) {
        _crumbTitle->setText(PageTitle(_page));
    }
    InitCreditsText();
    UpdateDescriptions();
    UpdateSummaries();
}

void SettingsWindow::UpdateDescriptions()
{
    // The setting descriptions live in `Core::Settings` (as `Impl::Desc`) and are translated
    // there, so they are re-read on every language change.
    const auto &constMetaFields = GetConstMetaFields();

    _lbDescLowAudioLatency->setText(constMetaFields.low_audio_latency.Description());
    _lbDescAutoEarDetection->setText(constMetaFields.automatic_ear_detection.Description());
    _lbDescLidPopup->setText(constMetaFields.popup_on_lid_open.Description());
    _lbDescTrayQuickConnect->setText(constMetaFields.tray_quick_connect_enabled.Description());
    _lbDescAudioAutoConnect->setText(constMetaFields.audio_auto_connect_enabled.Description());

    const auto &colors = Theme::Manager::Instance().Colors();
    const auto dpr = devicePixelRatioF();
    _back->setIcon(QIcon{SvgPixmap(Icons::kBack, "0 0 16 16", colors.text, 1.3, 16, dpr)});
    _back->setIconSize(QSize{16, 16});
    _noiseControl->SetColors(colors.surfaceSecondary, colors.surface, colors.text);
}

void SettingsWindow::InitCreditsText()
{
    //: To credit translators, you can leave your name here if you wish.
    //: (Sorted by time added, separated by "|" character, only single "|" for empty)
    auto l10nContributorsStr = tr("|");
    if (!l10nContributorsStr.isEmpty()) {
        auto l10nContributors = l10nContributorsStr.split('|', Qt::SkipEmptyParts);
        if (l10nContributors.isEmpty()) {
            l10nContributorsStr.clear();
        }
        else {
            l10nContributorsStr = tr("Translation Contributors:");
            for (const auto &contributor : l10nContributors) {
                l10nContributorsStr += "<br> - " + contributor.trimmed();
            }
            l10nContributorsStr += "<br><br>";
        }
    }

    static QString libs = [] {
        struct LibInfo {
            const char *name, *url, *license, *licenseUrl;
        };
        static std::vector<LibInfo> libs{
            // clang-format off
            { "Qt 6", "https://www.qt.io/download-qt-installer", "LGPLv3", "https://doc.qt.io/qt-6/lgpl.html" },
            { "spdlog", "https://github.com/gabime/spdlog", "MIT", "https://github.com/gabime/spdlog/blob/v1.x/LICENSE" },
            { "cxxopts", "https://github.com/jarro2783/cxxopts", "MIT", "https://github.com/jarro2783/cxxopts/blob/master/LICENSE" },
            { "cpr", "https://github.com/whoshuu/cpr", "MIT", "https://github.com/whoshuu/cpr/blob/master/LICENSE" },
            { "json", "https://github.com/nlohmann/json", "MIT", "https://github.com/nlohmann/json/blob/develop/LICENSE.MIT" },
            { "SingleApplication", "https://github.com/itay-grudev/SingleApplication", "MIT", "https://github.com/itay-grudev/SingleApplication/blob/master/LICENSE" },
            { "pfr", "https://github.com/boostorg/pfr", "BSL-1.0", "https://github.com/boostorg/pfr/blob/develop/LICENSE_1_0.txt" },
            { "magic_enum", "https://github.com/Neargye/magic_enum", "MIT", "https://github.com/Neargye/magic_enum/blob/master/LICENSE" },
            { "stacktrace", "https://github.com/boostorg/stacktrace", "BSL-1.0", "https://www.boost.org/LICENSE_1_0.txt" } // clang-format on
        };

        QString result;
        for (const auto &lib : libs) {
            result += QString{"<br> - <a href=\"%2\">%1</a> (<a href=\"%4\">%3 License</a>)"}
                          .arg(lib.name)
                          .arg(lib.url)
                          .arg(lib.license)
                          .arg(lib.licenseUrl);
        }
        return result;
    }();
    auto libsStr = tr("Third-Party Libraries:") + libs;

    _tbCredits->setHtml(l10nContributorsStr + libsStr);
}

void SettingsWindow::RestoreDefaults()
{
    Save(GetDefault());
    Update(GetCurrent(), false);
}

void SettingsWindow::Update(const Fields &fields, bool trigger)
{
    _trigger = trigger;

    auto currentLangIndex = _getCurrentLocaleIndex();
    _lastLanguageIndex = currentLangIndex;
    _cbLanguages->setCurrentIndex(currentLangIndex);
    _cbAutoRun->setChecked(fields.auto_run);
    _cbAppearanceMode->setCurrentIndex(static_cast<int>(fields.appearance_mode));
    _cbLowAudioLatency->setChecked(fields.low_audio_latency);
    _cbAutoEarDetection->setChecked(fields.automatic_ear_detection);
    _cbLidPopup->setChecked(fields.popup_on_lid_open);
    _hsMaxReceivingRange->setValue(-fields.rssi_min);
    _lbRangeValue->setText(QString{"−%1 dBm"}.arg(-fields.rssi_min));
    _cbTrayIconBattery->setCurrentIndex(static_cast<int>(fields.tray_icon_battery));
    _cbTaskbarBattery->setCurrentIndex(static_cast<int>(fields.battery_on_taskbar));
    _pbUnbind->setDisabled(fields.device_address == 0);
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

void SettingsWindow::showEvent(QShowEvent *event)
{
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
