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

#include "SettingsUi.h"

#include <algorithm>
#include <cmath>

#include <QAbstractItemView>
#include <QApplication>
#include <QAbstractScrollArea>
#include <QComboBox>
#include <QCursor>
#include <QContextMenuEvent>
#include <QEnterEvent>
#include <QFocusEvent>
#include <QGraphicsOpacityEffect>
#include <QHBoxLayout>
#include <QKeyEvent>
#include <QLabel>
#include <QMouseEvent>
#include <QPainter>
#include <QPainterPath>
#include <QParallelAnimationGroup>
#include <QPropertyAnimation>
#include <QStyledItemDelegate>
#include <QSvgRenderer>
#include <QTextLayout>
#include <QVBoxLayout>
#include <QTimer>
#include <QVariantAnimation>

#include "Theme.h"

#if defined APD_OS_WIN
    #include <Windows.h>
    #include <dwmapi.h>
#endif

namespace Gui::SettingsUi {

namespace {

QColor Mix(const QColor &a, const QColor &b, qreal t)
{
    return QColor::fromRgbF(
        a.redF() + (b.redF() - a.redF()) * t, a.greenF() + (b.greenF() - a.greenF()) * t,
        a.blueF() + (b.blueF() - a.blueF()) * t, a.alphaF() + (b.alphaF() - a.alphaF()) * t);
}

QString Css(const QColor &color)
{
    return color.alpha() == 255 ? color.name(QColor::HexRgb)
                                : QString{"rgba(%1, %2, %3, %4)"}
                                      .arg(color.red())
                                      .arg(color.green())
                                      .arg(color.blue())
                                      .arg(color.alphaF(), 0, 'f', 3);
}

QFont SizedFont(const QFont &base, qreal pixels, int weight = -1)
{
    QFont font = base;
    font.setPixelSize(qRound(pixels));
    if (weight > 0) {
        font.setWeight(static_cast<QFont::Weight>(weight));
    }
    return font;
}

// The height of a line of text in `font`, fallback fonts included: Chinese and Japanese glyphs
// come from a font taller than the primary Latin one, which QFontMetrics alone does not show.
qreal LineHeight(const QFont &font)
{
    QTextLayout layout{QStringLiteral("Ag國あ"), font};
    layout.beginLayout();
    QTextLine line = layout.createLine();
    layout.endLayout();
    return std::max(QFontMetricsF{font}.height(), line.isValid() ? line.height() : 0.0);
}

QPainterPath EdgePath(const QRectF &rect, RowEdge edge, qreal radius)
{
    const bool top = (static_cast<int>(edge) & static_cast<int>(RowEdge::Top)) != 0;
    const bool bottom = (static_cast<int>(edge) & static_cast<int>(RowEdge::Bottom)) != 0;
    QPainterPath path;
    const qreal tr = top ? radius : 0, br = bottom ? radius : 0;
    path.moveTo(rect.left() + tr, rect.top());
    path.lineTo(rect.right() - tr, rect.top());
    if (top) {
        path.quadTo(rect.right(), rect.top(), rect.right(), rect.top() + tr);
    }
    path.lineTo(rect.right(), rect.bottom() - br);
    if (bottom) {
        path.quadTo(rect.right(), rect.bottom(), rect.right() - br, rect.bottom());
    }
    path.lineTo(rect.left() + br, rect.bottom());
    if (bottom) {
        path.quadTo(rect.left(), rect.bottom(), rect.left(), rect.bottom() - br);
    }
    path.lineTo(rect.left(), rect.top() + tr);
    if (top) {
        path.quadTo(rect.left(), rect.top(), rect.left() + tr, rect.top());
    }
    path.closeSubpath();
    return path;
}

// A soft drop shadow for a rounded surface, drawn in rings within `spread` pixels around it.
void PaintShadow(QPainter &painter, const QRectF &surface, qreal radius, int spread, int alpha)
{
    painter.save();
    painter.setPen(Qt::NoPen);
    for (int ring = spread; ring >= 1; --ring) {
        const qreal grow = ring * 0.8;
        painter.setBrush(QColor{0, 0, 0, std::max(1, alpha / (ring + 1))});
        painter.drawRoundedRect(
            surface.adjusted(-grow, -ring * 0.5 + 1, grow, ring), radius + ring * 1.5,
            radius + ring * 1.5);
    }
    painter.restore();
}

} // namespace

//////////////////////////////////////////////////
// Tokens
//

Fluent Fluent::Current()
{
    const auto &colors = Theme::Manager::Instance().Colors();
    Fluent f;
    f.dark = colors.dark;
    f.accent = colors.accent;
    f.onAccent = colors.accentText;

    if (!f.dark) {
        f.window = QColor{"#F3F3F3"};
        f.card = QColor{"#FDFDFD"};
        f.cardBorder = QColor{"#E5E5E5"};
        f.divider = QColor{"#EAEAEA"};
        f.text = QColor{"#1A1A1A"};
        f.textSecondary = QColor{"#5F5F5F"};
        f.textTertiary = QColor{"#8A8A8A"};
        f.rowHover = QColor{"#F6F6F6"};
        f.rowPressed = QColor{"#EDEDED"};
        f.footer = QColor{"#F9F9F9"};
        f.chip = QColor{"#FFFFFF"};
        f.chipBorder = QColor{"#E5E5E5"};
        f.accentHover = Mix(f.accent, Qt::white, 0.10);
        f.accentPressed = Mix(f.accent, Qt::white, 0.20);
        f.accentBorderBottom = Mix(f.accent, Qt::black, 0.35);
        f.buttonFill = QColor{"#FBFBFB"};
        f.buttonHover = QColor{"#F6F6F6"};
        f.buttonPressed = QColor{"#F2F2F2"};
        f.buttonBorder = QColor{"#E5E5E5"};
        f.buttonBorderBottom = QColor{"#CCCCCC"};
        f.buttonPressedText = QColor{"#5F5F5F"};
        f.buttonBusy = QColor{"#F5F5F5"};
        f.danger = QColor{"#C42B1C"};
        f.dangerHoverFill = QColor{"#FDF1F2"};
        f.dangerPressedFill = QColor{"#FBE3E5"};
        f.dangerHoverBorder = QColor{"#F3C6CA"};
        f.dangerHoverBorderBottom = QColor{"#E8A7AE"};
        f.switchOffBorder = QColor{"#9A9A9A"};
        f.switchOffBorderHover = QColor{"#6E6E6E"};
        f.switchOffFill = QColor{"#FFFFFF"};
        f.switchOffFillHover = QColor{"#F3F3F3"};
        f.switchOffKnob = QColor{"#5C5C5C"};
        f.switchOnKnob = QColor{"#FFFFFF"};
        f.sliderRail = QColor{"#D6D6D6"};
        f.sliderTick = QColor{"#B8B8B8"};
        f.sliderTickOnFill = QColor{255, 255, 255, 230};
        f.sliderThumb = QColor{"#FFFFFF"};
        f.comboFill = QColor{"#FBFBFB"};
        f.comboHover = QColor{"#F6F6F6"};
        f.comboPressed = QColor{"#F5F5F5"};
        f.flyout = QColor{"#FCFCFC"};
        f.flyoutBorder = QColor{"#E0E0E0"};
        f.flyoutSelected = QColor{"#EDEDED"};
        f.flyoutHover = QColor{"#F0F0F0"};
        f.flyoutSelectedHover = QColor{"#E6E6E6"};
        f.segmentTrack = QColor{"#F3F3F3"};
        f.segmentThumb = QColor{"#FFFFFF"};
        f.segmentDotHover = QColor{"#E4E4E4"};
        f.batteryTrack = QColor{"#E0E0E0"};
        f.success = QColor{"#0F7B0F"};
        f.cautionFill = QColor{"#FFF4CE"};
        f.cautionBorder = QColor{"#F0DFA6"};
        f.critical = QColor{"#C42B1C"};
        f.captionHover = QColor{0, 0, 0, 15};
        f.windowBorder = QColor{"#CFCFCF"};
    }
    else {
        f.window = QColor{"#202020"};
        f.card = QColor{"#2B2B2B"};
        f.cardBorder = QColor{"#1D1D1D"};
        f.divider = QColor{"#1D1D1D"};
        f.text = QColor{"#FFFFFF"};
        f.textSecondary = QColor{"#C5C5C5"};
        f.textTertiary = QColor{"#9D9D9D"};
        f.rowHover = QColor{"#323232"};
        f.rowPressed = QColor{"#2E2E2E"};
        f.footer = QColor{"#272727"};
        f.chip = QColor{"#333333"};
        f.chipBorder = QColor{"#3B3B3B"};
        f.accentHover = Mix(f.accent, QColor{"#202020"}, 0.10);
        f.accentPressed = Mix(f.accent, QColor{"#202020"}, 0.20);
        f.accentBorderBottom = Mix(f.accent, Qt::black, 0.25);
        f.buttonFill = QColor{"#373737"};
        f.buttonHover = QColor{"#3C3C3C"};
        f.buttonPressed = QColor{"#303030"};
        f.buttonBorder = QColor{"#424242"};
        f.buttonBorderBottom = QColor{"#353535"};
        f.buttonPressedText = QColor{"#C5C5C5"};
        f.buttonBusy = QColor{"#323232"};
        f.danger = QColor{"#FF99A4"};
        f.dangerHoverFill = QColor{"#442726"};
        f.dangerPressedFill = QColor{"#3B2423"};
        f.dangerHoverBorder = QColor{"#6B3A3A"};
        f.dangerHoverBorderBottom = QColor{"#5A3232"};
        f.switchOffBorder = QColor{"#A7A7A7"};
        f.switchOffBorderHover = QColor{"#C5C5C5"};
        f.switchOffFill = QColor{"#272727"};
        f.switchOffFillHover = QColor{"#2F2F2F"};
        f.switchOffKnob = QColor{"#CFCFCF"};
        f.switchOnKnob = QColor{"#000000"};
        f.sliderRail = QColor{"#6E6E6E"};
        f.sliderTick = QColor{"#9A9A9A"};
        f.sliderTickOnFill = QColor{0, 0, 0, 150};
        f.sliderThumb = QColor{"#454545"};
        f.comboFill = QColor{"#373737"};
        f.comboHover = QColor{"#3C3C3C"};
        f.comboPressed = QColor{"#303030"};
        f.flyout = QColor{"#2C2C2C"};
        f.flyoutBorder = QColor{"#1F1F1F"};
        f.flyoutSelected = QColor{"#383838"};
        f.flyoutHover = QColor{"#333333"};
        f.flyoutSelectedHover = QColor{"#3D3D3D"};
        f.segmentTrack = QColor{"#232323"};
        f.segmentThumb = QColor{"#3A3A3A"};
        f.segmentDotHover = QColor{"#3A3A3A"};
        f.batteryTrack = QColor{"#3A3A3A"};
        f.success = QColor{"#6CCB5F"};
        f.cautionFill = QColor{"#433519"};
        f.cautionBorder = QColor{"#5C4A22"};
        f.critical = QColor{"#FF99A4"};
        f.captionHover = QColor{255, 255, 255, 15};
        f.windowBorder = QColor{"#3A3A3A"};
    }
    f.closeHover = QColor{"#C42B1C"};
    return f;
}

QString StyleSheet(const Fluent &f)
{
    QString sheet = QStringLiteral(R"(
QDialog#SettingsWindow { background: @window; }
QWidget { font-family: @uiFonts; font-size: 14px; font-weight: 400; }
QAbstractButton, QComboBox, QAbstractSlider { outline: none; } /* no focus frames */
QWidget#settingsHome, QWidget#settingsPage, QWidget#pageContent, QStackedWidget#pages {
    background: transparent;
}
QWidget#pageView { background: @window; }
QScrollArea[cssClass="settingsScroll"] { background: transparent; border: none; }
QScrollArea[cssClass="settingsScroll"] > QWidget > QWidget { background: transparent; }

QFrame[cssClass="fluentCard"] {
    background: @card; border: 1px solid @cardBorder; border-radius: 6px;
}
QFrame[cssClass="fluentDivider"] {
    background: @divider; border: none; min-height: 1px; max-height: 1px;
}
QLabel { background: transparent; color: @text; }
QLabel[cssClass="rowHint"], QLabel[cssClass="secondary"] { font-size: 12px; color: @textSecondary; }
QFrame[cssClass="aapNotice"] { background: @cautionFill; border: 1px solid @cautionBorder; border-radius: 6px; }
QFrame[cssClass="aapNotice"] QLabel { font-size: 13px; color: @text; background: transparent; border: none; }
QLabel[cssClass="sectionTitle"] { font-size: 13px; font-weight: 600; padding: 0 2px; }
QLabel[cssClass="sectionTitleDim"] {
    font-size: 13px; font-weight: 600; padding: 0 2px; color: @textTertiary;
}
QLabel[cssClass="cardCaption"] { font-size: 12px; font-weight: 600; padding: 0 2px; }
QLabel[cssClass="crumbCurrent"] { font-size: 20px; font-weight: 600; }
QLabel[cssClass="appName"] { font-size: 16px; font-weight: 600; }
QLabel[cssClass="accentValue"] { color: @accent; }
QLabel[cssClass="copyright"] { font-size: 12px; color: @textSecondary; }
QPushButton[cssClass="crumbRoot"] {
    font-size: 20px; font-weight: 600; color: @textSecondary; background: transparent;
    border: none; padding: 0; margin: 0; text-align: left;
}
QPushButton[cssClass="crumbRoot"]:hover { color: @text; }
QPushButton[cssClass="linkRow"] {
    background: transparent; border: none; padding: 0 16px; text-align: left; color: @text;
    min-height: 48px; max-height: 48px;
}
QPushButton[cssClass="linkRow"]:hover { background: @rowHover; }
QPushButton[cssClass="linkRow"]:pressed { background: @rowPressed; }

QComboBox {
    min-height: 30px; max-height: 30px;
    padding: 0 0 0 11px; /* the 34px arrow (::drop-down) ends the padding box */
    border-radius: 4px;
    border: 1px solid @buttonBorder;
    border-bottom-color: @buttonBorderBottom;
    background: @comboFill;
    color: @text;
    combobox-popup: 0;
}
QComboBox:hover, QComboBox:on { background: @comboHover; }
QComboBox:pressed { background: @comboPressed; color: @textSecondary; }
QComboBox:disabled { color: @textTertiary; }
QComboBox::drop-down {
    subcontrol-origin: padding; subcontrol-position: center right; width: 34px; border: none;
}
QComboBox QAbstractItemView, QWidget#apdComboPopup QAbstractItemView {
    background: transparent; border: 11px solid transparent; padding: 0; outline: 0;
    color: @text;
}

)");
    const std::pair<const char *, QColor> tokens[] = {
        {"@window", f.window},
        {"@cardBorder", f.cardBorder},
        {"@card", f.card},
        {"@divider", f.divider},
        {"@textSecondary", f.textSecondary},
        {"@textTertiary", f.textTertiary},
        {"@text", f.text},
        {"@accent", f.accent},
        {"@rowHover", f.rowHover},
        {"@rowPressed", f.rowPressed},
        {"@buttonBorderBottom", f.buttonBorderBottom},
        {"@buttonBorder", f.buttonBorder},
        {"@comboFill", f.comboFill},
        {"@comboHover", f.comboHover},
        {"@comboPressed", f.comboPressed},
        {"@cautionFill", f.cautionFill},
        {"@cautionBorder", f.cautionBorder},
    };
    for (const auto &[token, color] : tokens) {
        sheet.replace(QString::fromLatin1(token), Css(color));
    }
    sheet.replace(QStringLiteral("@uiFonts"), Theme::SystemUiFontCss());
    return sheet;
}

//////////////////////////////////////////////////
// Icons
//

namespace Icons {
// clang-format off
const char *const kPress = R"(<rect x="6" y="1.5" width="4" height="13" rx="2"/><path d="M12.6 5.5a4 4 0 0 1 0 5M3.4 5.5a4 4 0 0 0 0 5"/>)";
const char *const kListening = R"(<path d="M2 7v2M5 5v6M8 2.5v11M11 5v6M14 7v2"/>)";
const char *const kAccessibility = R"(<circle cx="8" cy="3" r="1.3" fill="currentColor" stroke="none"/><path d="M3 6.2h10M8 6.2v4M8 10.2l-2.6 4.3M8 10.2l2.6 4.3"/>)";
const char *const kPlayback = R"(<path d="M3.5 3v10l7-5z"/><path d="M12.5 4v8"/>)";
const char *const kBattery = R"(<rect x="1.5" y="4.5" width="11" height="7" rx="2"/><path d="M14.5 7v2"/><rect x="3.5" y="6.5" width="5" height="3" rx="0.6" fill="currentColor" stroke="none"/>)";
const char *const kConnection = R"(<path d="M4.5 5l7 6-3.5 3V2l3.5 3-7 6"/>)";
const char *const kGeneral = R"(<circle cx="8" cy="8" r="2.3"/><path d="M8 1.5v2M8 12.5v2M1.5 8h2M12.5 8h2M3.4 3.4l1.4 1.4M11.2 11.2l1.4 1.4M3.4 12.6l1.4-1.4M11.2 4.8l1.4-1.4"/>)";
const char *const kAbout = R"(<circle cx="8" cy="8" r="6.5"/><path d="M8 7.2v4"/><circle cx="8" cy="4.8" r="0.9" fill="currentColor" stroke="none"/>)";
const char *const kChevron = R"(<path d="M4.5 2l4 4-4 4"/>)";
const char *const kBack = R"(<path d="M13 7H1.5M6 2.5L1.5 7 6 11.5"/>)";
const char *const kCheck = R"(<path d="M1.5 7l4.5 4.5L14.5 1.5"/>)";
const char *const kAirPods = R"(<rect x="11" y="12" width="18" height="18" rx="6.5" fill="@fill"/><path d="M11.5 17.5h17"/><circle cx="5" cy="10" r="3.6" fill="@fill"/><rect x="2.8" y="11.5" width="2.8" height="11" rx="1.4" fill="@fill"/><circle cx="35" cy="10" r="3.6" fill="@fill"/><rect x="34.4" y="11.5" width="2.8" height="11" rx="1.4" fill="@fill"/>)";
const char *const kBolt = R"(<path d="M6 0.8L1 8h3.4L3.6 13.2 9 5.8H5.5z" fill="currentColor" stroke="none"/>)";
const char *const kFolder = R"(<path d="M1.5 4.5a1 1 0 0 1 1-1h3.6l1.4 1.5h5.9a1 1 0 0 1 1 1v6.5a1 1 0 0 1-1 1H2.5a1 1 0 0 1-1-1z"/>)";
const char *const kRestore = R"(<path d="M2.5 8a5.5 5.5 0 1 0 1.7-4"/><path d="M2.3 1.8v2.6h2.6"/>)";
const char *const kUnlink = R"(<path d="M5 7.2L3.6 8.6a2.5 2.5 0 0 0 3.5 3.5L8.5 10.7"/><path d="M11 8.8l1.4-1.4a2.5 2.5 0 0 0-3.5-3.5L7.5 5.3"/><path d="M2 2l2 2M14 14l-2-2"/>)";
const char *const kUpdate = R"(<path d="M13.5 6.5A5.5 5.5 0 0 0 3.3 4.6"/><path d="M3 2v2.8h2.8"/><path d="M2.5 9.5a5.5 5.5 0 0 0 10.2 1.9"/><path d="M13 14v-2.8h-2.8"/>)";
const char *const kDone = R"(<path d="M3 8.5l3.2 3.2L13 4.8"/>)";
const char *const kArrow = R"(<path d="M1 4h9.5M7.5 1L10.5 4 7.5 7"/>)";
const char *const kLoop = R"(<path d="M2.8 8a5.2 5.2 0 1 0 1.6-3.8"/><path d="M2.5 1.8v2.8h2.8"/>)";
const char *const kSpeaker = R"(<path d="M2 6h2.5L8 3v10L4.5 10H2z"/>)";
const char *const kEarbuds = R"(<circle cx="4.8" cy="4.6" r="2.6"/><path d="M4.8 7.2v6.3"/><circle cx="11.2" cy="4.6" r="2.6"/><path d="M11.2 7.2v6.3"/>)";
const char *const kSpeakerLoud = R"(<path d="M2 6h2.5L8 3v10L4.5 10H2z"/><path d="M11 5.5a3.5 3.5 0 0 1 0 5M13.5 3.5a6.5 6.5 0 0 1 0 9"/>)";
// Listening modes after Control Center on iOS: a person, alone (off), inside a solid ring that
// keeps sound out (noise cancellation), a dotted one that lets it in (transparency), or a ring
// that is half of each (adaptive).
const std::array<const char *, 4> kModes{
    R"svg(<g transform="translate(10 10) scale(1.32) translate(-10 -10.8)"><circle cx="10" cy="7.3" r="2.75" fill="currentColor" stroke="none"/><path d="M4.9 15.4c0-3 2.3-5 5.1-5s5.1 2 5.1 5c0 .6-.4 1-1 1H5.9c-.6 0-1-.4-1-1z" fill="currentColor" stroke="none"/></g>)svg",
    R"svg(<g transform="translate(10 10.2) scale(0.94) translate(-10 -10.4)"><circle cx="10" cy="7.3" r="2.75" fill="currentColor" stroke="none"/><path d="M4.9 15.4c0-3 2.3-5 5.1-5s5.1 2 5.1 5c0 .6-.4 1-1 1H5.9c-.6 0-1-.4-1-1z" fill="currentColor" stroke="none"/></g><circle cx="10" cy="10" r="8.9" stroke-width="1.8"/>)svg",
    R"svg(<g transform="translate(10 10.2) scale(0.94) translate(-10 -10.4)"><circle cx="10" cy="7.3" r="2.75" fill="currentColor" stroke="none"/><path d="M4.9 15.4c0-3 2.3-5 5.1-5s5.1 2 5.1 5c0 .6-.4 1-1 1H5.9c-.6 0-1-.4-1-1z" fill="currentColor" stroke="none"/></g><circle cx="10" cy="10" r="9" stroke-width="2.1" stroke-dasharray="0.1 3.4"/>)svg",
    R"svg(<g transform="translate(10 10.2) scale(0.94) translate(-10 -10.4)"><circle cx="10" cy="7.3" r="2.75" fill="currentColor" stroke="none"/><path d="M4.9 15.4c0-3 2.3-5 5.1-5s5.1 2 5.1 5c0 .6-.4 1-1 1H5.9c-.6 0-1-.4-1-1z" fill="currentColor" stroke="none"/></g><path d="M10 .9a9.1 9.1 0 0 0 0 18.2" stroke-width="1.3"/><path d="M10 .9a9.1 9.1 0 0 1 0 18.2" stroke-width="1.5" stroke-dasharray="0.1 2.85"/>)svg",
};
const std::array<const char *, 3> kParts{
    R"(<rect x="31" y="30" width="6" height="21" rx="3" fill="@fill"/><circle cx="38.5" cy="27.5" r="8" fill="@fill"/>)",
    R"(<rect x="35" y="30" width="6" height="21" rx="3" fill="@fill"/><circle cx="33.5" cy="27.5" r="8" fill="@fill"/>)",
    R"(<rect x="21" y="24" width="30" height="25" rx="9.5" fill="@fill"/><path d="M21.8 32.5h28.4"/>)",
};
// clang-format on
} // namespace Icons

void PaintSvg(
    QPainter &painter, const QRectF &rect, const QString &body, const QString &viewBox,
    const QColor &color, qreal strokeWidth, const QColor &fill)
{
    QString svg =
        QStringLiteral(
            "<svg xmlns='http://www.w3.org/2000/svg' viewBox='%1' fill='none' stroke='%2' "
            "stroke-opacity='%5' stroke-width='%3' stroke-linecap='round' "
            "stroke-linejoin='round'>%4</svg>")
            .arg(viewBox, color.name(QColor::HexRgb), QString::number(strokeWidth), body)
            .arg(color.alphaF());
    svg.replace(QStringLiteral("currentColor"), color.name(QColor::HexRgb));
    svg.replace(
        QStringLiteral("@fill"),
        fill.alpha() == 0 ? QStringLiteral("none") : fill.name(QColor::HexRgb));
    QSvgRenderer renderer{svg.toUtf8()};
    renderer.render(&painter, rect);
}

QPixmap SvgPixmap(
    const QString &body, const QString &viewBox, const QColor &color, qreal strokeWidth,
    const QSize &size, qreal dpr)
{
    QPixmap pixmap{size * dpr};
    pixmap.fill(Qt::transparent);
    pixmap.setDevicePixelRatio(dpr);
    QPainter painter{&pixmap};
    painter.setRenderHint(QPainter::Antialiasing);
    PaintSvg(painter, QRectF{QPointF{}, QSizeF{size}}, body, viewBox, color, strokeWidth);
    return pixmap;
}

QFrame *MakeCard(QWidget *parent)
{
    auto *card = new QFrame{parent};
    card->setProperty("cssClass", "fluentCard");
    auto *layout = new QVBoxLayout{card};
    layout->setContentsMargins(0, 0, 0, 0);
    layout->setSpacing(0);
    return card;
}

QFrame *MakeDivider(QWidget *parent)
{
    auto *line = new QFrame{parent};
    line->setProperty("cssClass", "fluentDivider");
    line->setFixedHeight(1);
    return line;
}

QLabel *MakeLabel(const char *cssClass, QWidget *parent, const QString &objectName)
{
    auto *label = new QLabel{parent};
    if (cssClass != nullptr) {
        label->setProperty("cssClass", cssClass);
    }
    if (!objectName.isEmpty()) {
        label->setObjectName(objectName);
    }
    return label;
}

void PaintRowFill(QPainter &painter, const QRect &rect, RowEdge edge, const QColor &color)
{
    painter.save();
    painter.setPen(Qt::NoPen);
    painter.setBrush(color);
    painter.drawPath(EdgePath(QRectF{rect}, edge, 5));
    painter.restore();
}

//////////////////////////////////////////////////
// Dropdown
//

namespace {

constexpr int kFlyoutMargin = 6; // the shadow around the flyout's surface

class FlyoutDelegate final : public QStyledItemDelegate
{
public:
    FlyoutDelegate(QComboBox *comboBox) : QStyledItemDelegate{comboBox}, _comboBox{comboBox} {}

    void paint(QPainter *painter, const QStyleOptionViewItem &option, const QModelIndex &index)
        const override
    {
        const auto f = Fluent::Current();
        painter->save();
        painter->setRenderHint(QPainter::Antialiasing);
        const QRectF item = QRectF{option.rect}.adjusted(0, 1, 0, -1);
        const bool chosen = index.row() == _comboBox->currentIndex();
        const bool hovered = (option.state & (QStyle::State_MouseOver | QStyle::State_Selected)) !=
                             QStyle::State_None;
        const QColor fill = hovered ? (chosen ? f.flyoutSelectedHover : f.flyoutHover)
                                    : (chosen ? f.flyoutSelected : QColor{Qt::transparent});
        painter->setPen(Qt::NoPen);
        painter->setBrush(fill);
        painter->drawRoundedRect(item, 4, 4);
        if (chosen) {
            painter->setBrush(f.accent);
            painter->drawRoundedRect(QRectF{item.left(), item.center().y() - 8, 3, 16}, 1.5, 1.5);
        }
        painter->setPen(f.text);
        painter->setFont(option.font);
        painter->drawText(
            item.adjusted(14, 0, -12, 0), Qt::AlignVCenter | Qt::AlignLeft | Qt::TextDontClip,
            index.data(Qt::DisplayRole).toString());
        painter->restore();
    }

    QSize sizeHint(const QStyleOptionViewItem &option, const QModelIndex &index) const override
    {
        const QFontMetrics metrics{option.font};
        return QSize{metrics.horizontalAdvance(index.data(Qt::DisplayRole).toString()) + 30, 36};
    }

private:
    QComboBox *_comboBox;
};

class FlyoutFilter final : public QObject
{
public:
    FlyoutFilter(QComboBox *comboBox, QObject *parent) : QObject{parent}, _comboBox{comboBox} {}

protected:
    bool eventFilter(QObject *watched, QEvent *event) override
    {
        auto *popup = qobject_cast<QWidget *>(watched);
        if (event->type() == QEvent::Show) {
            // Qt hangs the list right under the box at its width. The prototype's flyout opens
            // 4px below it (or above, when there is no room), 4px wider on each side; the window
            // adds the shadow margin around that.
            const QRect box{_comboBox->mapToGlobal(QPoint{}), _comboBox->size()};
            QRect geometry = popup->geometry();
            const int width = std::max(box.width() + 8, geometry.width() - 2 * kFlyoutMargin + 8) +
                              2 * kFlyoutMargin;
            const bool above = geometry.bottom() <= box.top();
            const int top = above ? box.top() - 4 + kFlyoutMargin - geometry.height()
                                  : box.bottom() + 1 + 4 - kFlyoutMargin;
            const QRect target{box.left() - 4 - kFlyoutMargin, top, width, geometry.height()};
            popup->setGeometry(target);
            // The flyout fades in while it settles 6px towards its place, as Windows 11's do.
            popup->setWindowOpacity(0);
            auto *reveal = new QVariantAnimation{popup};
            reveal->setStartValue(0.0);
            reveal->setEndValue(1.0);
            reveal->setDuration(170);
            reveal->setEasingCurve(QEasingCurve::OutCubic);
            const int offset = above ? 6 : -6;
            QObject::connect(
                reveal, &QVariantAnimation::valueChanged, popup,
                [popup, target, offset](const QVariant &value) {
                    const qreal t = value.toReal();
                    popup->setWindowOpacity(t);
                    popup->move(target.left(), target.top() + qRound(offset * (1 - t)));
                });
            reveal->start(QAbstractAnimation::DeleteWhenStopped);
        }
        if (event->type() == QEvent::Paint) {
            const auto f = Fluent::Current();
            QPainter painter{popup};
            painter.setCompositionMode(QPainter::CompositionMode_Source);
            painter.fillRect(popup->rect(), Qt::transparent);
            painter.setCompositionMode(QPainter::CompositionMode_SourceOver);
            painter.setRenderHint(QPainter::Antialiasing);
            const QRectF surface = QRectF{popup->rect()}.adjusted(
                kFlyoutMargin, kFlyoutMargin, -kFlyoutMargin, -kFlyoutMargin);
            PaintShadow(painter, surface, 8, kFlyoutMargin, f.dark ? 110 : 60);
            painter.setPen(QPen{f.flyoutBorder, 1});
            painter.setBrush(f.flyout);
            painter.drawRoundedRect(surface.adjusted(0.5, 0.5, -0.5, -0.5), 8, 8);
            // Consume the private QFrame paint event to avoid a second, native rectangular border.
            return true;
        }
        return QObject::eventFilter(watched, event);
    }

private:
    QComboBox *_comboBox;
};

} // namespace

void FitDropdown(QComboBox *comboBox)
{
    // Qt's own size hint can come out a pixel short of the longest item; size from the items.
    const QFontMetrics metrics{comboBox->font()};
    int widest = 0;
    for (int i = 0; i < comboBox->count(); ++i) {
        widest = std::max(widest, metrics.horizontalAdvance(comboBox->itemText(i)));
    }
    comboBox->setMinimumWidth(
        std::max(comboBox->property("apdMinimumWidth").toInt(), widest + 11 + 34 + 2 + 4));
}

void MakeDropdown(QComboBox *comboBox, int minimumWidth)
{
    // Qt's roll effect draws the flyout into an opaque window, which paints the transparent
    // shadow margin black while it runs. The flyout animates itself instead (FlyoutFilter).
    QApplication::setEffectEnabled(Qt::UI_AnimateCombo, false);
    comboBox->setSizeAdjustPolicy(QComboBox::AdjustToContents);
    comboBox->setProperty("apdMinimumWidth", minimumWidth);
    comboBox->setMinimumWidth(minimumWidth);
    comboBox->setFixedHeight(32);
    comboBox->setCursor(Qt::PointingHandCursor);
    comboBox->setItemDelegate(new FlyoutDelegate{comboBox});
    auto *view = comboBox->view();
    view->setFrameShape(QFrame::NoFrame);
    view->setMouseTracking(true);
    auto *popup = view->window();
    popup->setObjectName("apdComboPopup");
    Theme::ConfigurePopupSurface(popup);
    popup->installEventFilter(new FlyoutFilter{comboBox, popup});
    view->viewport()->setAutoFillBackground(false);
    ScrollBar::Attach(view);
}

//////////////////////////////////////////////////
// Title bar
//

class TitleBar::CaptionButton final : public QPushButton
{
public:
    enum class Kind { Back, Minimize, Close };

    CaptionButton(Kind kind, QWidget *parent) : QPushButton{parent}, _kind{kind}
    {
        setAttribute(Qt::WA_Hover);
        setFocusPolicy(kind == Kind::Back ? Qt::StrongFocus : Qt::NoFocus);
        setAutoDefault(false);
        setFixedSize(kind == Kind::Back ? QSize{36, 28} : QSize{46, 36});
    }

protected:
    void paintEvent(QPaintEvent *) override
    {
        const auto f = Fluent::Current();
        QPainter painter{this};
        painter.setRenderHint(QPainter::Antialiasing);
        // Minimizing takes the window away under the pointer without a Leave event, so check
        // where the pointer really is.
        const bool hovered =
            isDown() || (underMouse() && rect().contains(mapFromGlobal(QCursor::pos())));
        QColor glyph = f.text;
        if (hovered) {
            painter.setPen(Qt::NoPen);
            if (_kind == Kind::Close) {
                painter.setBrush(f.closeHover);
                painter.drawRect(rect());
                glyph = Qt::white;
            }
            else {
                QColor fill = f.captionHover;
                if (isDown()) {
                    fill.setAlpha(fill.alpha() / 2);
                }
                painter.setBrush(fill);
                painter.drawRoundedRect(
                    QRectF{rect()}, _kind == Kind::Back ? 4 : 0, _kind == Kind::Back ? 4 : 0);
            }
        }
        switch (_kind) {
        case Kind::Back:
            PaintSvg(
                painter, QRectF{(width() - 14) / 2.0, (height() - 14) / 2.0, 14, 14}, Icons::kBack,
                "0 0 14 14", glyph, 1.1);
            break;
        case Kind::Minimize:
            PaintSvg(
                painter, QRectF{(width() - 10) / 2.0, (height() - 10) / 2.0, 10, 10},
                R"(<path d="M0 5h10"/>)", "0 0 10 10", glyph, 1);
            break;
        case Kind::Close:
            PaintSvg(
                painter, QRectF{(width() - 10) / 2.0, (height() - 10) / 2.0, 10, 10},
                R"(<path d="M0.5 0.5l9 9M9.5 0.5l-9 9"/>)", "0 0 10 10", glyph, 1);
            break;
        }
    }

private:
    Kind _kind;
};

TitleBar::TitleBar(QWidget *parent)
    : QWidget{parent}, _back{new CaptionButton{CaptionButton::Kind::Back, this}},
      _minimize{new CaptionButton{CaptionButton::Kind::Minimize, this}},
      _close{new CaptionButton{CaptionButton::Kind::Close, this}}
{
    setFixedHeight(36);
    _back->setObjectName("pbBack");
    _back->hide();
    auto *layout = new QHBoxLayout{this};
    layout->setContentsMargins(4, 0, 0, 0);
    layout->setSpacing(0);
    layout->addWidget(_back, 0, Qt::AlignVCenter);
    layout->addStretch(1);
    layout->addWidget(_minimize);
    layout->addWidget(_close);
    connect(_back, &QPushButton::clicked, this, &TitleBar::BackClicked);
    connect(_minimize, &QPushButton::clicked, this, &TitleBar::MinimizeClicked);
    connect(_close, &QPushButton::clicked, this, &TitleBar::CloseClicked);
}

void TitleBar::SetBackVisible(bool visible)
{
    _back->setVisible(visible);
    update();
}

void TitleBar::SetMinimizeVisible(bool visible)
{
    _minimize->setVisible(visible);
    update();
}

void TitleBar::SetIconVisible(bool visible)
{
    _iconVisible = visible;
    update();
}

void TitleBar::SetTexts(
    const QString &title, const QString &back, const QString &minimize, const QString &close)
{
    _title = title;
    for (auto [button, text] :
         {std::pair{static_cast<QPushButton *>(_back), back},
          std::pair{static_cast<QPushButton *>(_minimize), minimize},
          std::pair{static_cast<QPushButton *>(_close), close}})
    {
        button->setToolTip(text);
        button->setAccessibleName(text);
    }
    update();
}

bool TitleBar::IsDragArea(const QPoint &pos) const
{
    if (!rect().contains(pos)) {
        return false;
    }
    for (auto *button :
         {static_cast<QWidget *>(_back), static_cast<QWidget *>(_minimize),
          static_cast<QWidget *>(_close)})
    {
        if (button->isVisible() && button->geometry().contains(pos)) {
            return false;
        }
    }
    return true;
}

QPushButton *TitleBar::BackButton() const
{
    return _back;
}

void TitleBar::paintEvent(QPaintEvent *)
{
    const auto f = Fluent::Current();
    QPainter painter{this};
    painter.setRenderHint(QPainter::Antialiasing);
    painter.setRenderHint(QPainter::SmoothPixmapTransform);
    qreal left = _back->isVisible() ? 4 + 36 + 10 : 10;
    if (_iconVisible) {
        const QPixmap icon = qApp->windowIcon().pixmap(QSize{16, 16}, devicePixelRatioF());
        painter.drawPixmap(QRectF{left, (height() - 16) / 2.0, 16, 16}, icon, QRectF{icon.rect()});
        left += 26;
    }
    else {
        left += 2;
    }
    painter.setPen(_iconVisible ? f.text : f.textSecondary);
    painter.setFont(SizedFont(font(), 12));
    painter.drawText(
        QRectF{left, 0, width() - left - 92, qreal(height())},
        Qt::AlignVCenter | Qt::AlignLeft | Qt::TextDontClip, _title);
}

//////////////////////////////////////////////////
// Rows
//

NavRow::NavRow(const char *icon, QWidget *parent) : QAbstractButton{parent}, _icon{icon}
{
    setCursor(Qt::PointingHandCursor);
    setAttribute(Qt::WA_Hover);
    setFocusPolicy(Qt::StrongFocus);
    setMinimumHeight(52);
    setSizePolicy(QSizePolicy::Expanding, QSizePolicy::Fixed);
}

void NavRow::SetSummary(const QString &summary)
{
    _summary = summary;
    setAccessibleDescription(summary);
    update();
}

void NavRow::SetEdge(RowEdge edge)
{
    _edge = edge;
    update();
}

QSize NavRow::sizeHint() const
{
    return QSize{200, 52};
}

void NavRow::paintEvent(QPaintEvent *)
{
    const auto f = Fluent::Current();
    QPainter painter{this};
    painter.setRenderHint(QPainter::Antialiasing);
    if (!isEnabled()) {
        painter.setOpacity(0.5);
    }
    const bool down = isDown() && isEnabled();
    const bool hovered = underMouse() && isEnabled();
    if (down || hovered) {
        PaintRowFill(painter, rect(), _edge, down ? f.rowPressed : f.rowHover);
    }
    if (down) {
        painter.translate(width() / 2.0, height() / 2.0);
        painter.scale(0.985, 0.985);
        painter.translate(-width() / 2.0, -height() / 2.0);
    }

    PaintSvg(painter, QRectF{14, (height() - 20) / 2.0, 20, 20}, _icon, "0 0 16 16", f.text, 1.1);
    const qreal textLeft = 48, textRight = width() - 34.0;
    const QFont title = SizedFont(font(), 14);
    const QFont summary = SizedFont(font(), 12);
    const QFontMetricsF titleMetrics{title}, summaryMetrics{summary};
    const bool hasSummary = !_summary.isEmpty();
    const qreal titleHeight = LineHeight(title), summaryHeight = LineHeight(summary);
    const qreal blockHeight = titleHeight + (hasSummary ? summaryHeight + 1 : 0);
    qreal y = (height() - blockHeight) / 2;
    painter.setFont(title);
    painter.setPen(f.text);
    painter.drawText(
        QRectF{textLeft, y, textRight - textLeft, titleHeight},
        Qt::AlignLeft | Qt::AlignVCenter | Qt::TextDontClip,
        titleMetrics.elidedText(text(), Qt::ElideRight, textRight - textLeft));
    if (hasSummary) {
        y += titleHeight + 1;
        painter.setFont(summary);
        painter.setPen(f.textSecondary);
        painter.drawText(
            QRectF{textLeft, y, textRight - textLeft, summaryHeight},
            Qt::AlignLeft | Qt::AlignVCenter | Qt::TextDontClip,
            summaryMetrics.elidedText(_summary, Qt::ElideRight, textRight - textLeft));
    }
    const qreal nudge = hovered ? 3 : 0;
    PaintSvg(
        painter, QRectF{width() - 24.0 + nudge, (height() - 12) / 2.0, 12, 12}, Icons::kChevron,
        "0 0 12 12", f.text, 1.1);
}

CheckRow::CheckRow(const char *icon, QWidget *parent)
    : QAbstractButton{parent}, _icon{icon}, _animation{new QVariantAnimation{this}}
{
    setCheckable(true);
    setCursor(Qt::PointingHandCursor);
    setAttribute(Qt::WA_Hover);
    setFocusPolicy(Qt::StrongFocus);
    setMinimumHeight(52);
    setSizePolicy(QSizePolicy::Expanding, QSizePolicy::Fixed);
    _animation->setDuration(220);
    _animation->setEasingCurve(QEasingCurve::OutCubic);
    connect(_animation, &QVariantAnimation::valueChanged, this, [this](const QVariant &value) {
        _tick = value.toReal();
        update();
    });
}

void CheckRow::SetHint(const QString &hint)
{
    _hint = hint;
    update();
}

void CheckRow::SetLocked(bool locked)
{
    _locked = locked;
    setCursor(locked ? Qt::ForbiddenCursor : Qt::PointingHandCursor);
}

void CheckRow::SetEdge(RowEdge edge)
{
    _edge = edge;
    update();
}

QSize CheckRow::sizeHint() const
{
    return QSize{200, 52};
}

void CheckRow::checkStateSet()
{
    QAbstractButton::checkStateSet();
    if (isVisible()) {
        Animate();
    }
    else {
        _animation->stop();
        _tick = isChecked() ? 1 : 0;
    }
}

void CheckRow::nextCheckState()
{
    QAbstractButton::nextCheckState();
    Animate();
}

void CheckRow::Animate()
{
    _animation->stop();
    _animation->setStartValue(_tick);
    _animation->setEndValue(isChecked() ? 1.0 : 0.0);
    _animation->start();
}

void CheckRow::paintEvent(QPaintEvent *)
{
    const auto f = Fluent::Current();
    QPainter painter{this};
    painter.setRenderHint(QPainter::Antialiasing);
    if (underMouse() || isDown()) {
        PaintRowFill(painter, rect(), _edge, f.rowHover);
    }
    const bool on = isChecked();
    PaintSvg(
        painter, QRectF{16, (height() - 20) / 2.0, 20, 20}, _icon, "0 0 20 20",
        on ? f.text : f.textTertiary, 1.3);
    const qreal textLeft = 50, textRight = width() - 52.0;
    const QFont title = SizedFont(font(), 14), hint = SizedFont(font(), 12);
    const QFontMetricsF titleMetrics{title}, hintMetrics{hint};
    const qreal titleHeight = LineHeight(title), hintHeight = LineHeight(hint);
    qreal y = (height() - titleHeight - hintHeight - 1) / 2;
    painter.setFont(title);
    painter.setPen(f.text);
    painter.drawText(
        QRectF{textLeft, y, textRight - textLeft, titleHeight},
        Qt::AlignLeft | Qt::AlignVCenter | Qt::TextDontClip, text());
    y += titleHeight + 1;
    painter.setFont(hint);
    painter.setPen(f.textSecondary);
    painter.drawText(
        QRectF{textLeft, y, textRight - textLeft, hintHeight},
        Qt::AlignLeft | Qt::AlignVCenter | Qt::TextDontClip, _hint);

    // The check draws itself in along its two strokes, as the prototype's dash does.
    if (_tick > 0) {
        const QPointF origin{width() - 16.0 - 22 + 3, (height() - 13) / 2.0};
        const QPointF a = origin + QPointF{1.5, 7}, b = origin + QPointF{6, 11.5},
                      c = origin + QPointF{14.5, 1.5};
        const qreal first = QLineF{a, b}.length(), second = QLineF{b, c}.length();
        const qreal drawn = (first + second) * _tick;
        QPainterPath path{a};
        if (drawn <= first) {
            path.lineTo(a + (b - a) * (drawn / first));
        }
        else {
            path.lineTo(b);
            path.lineTo(b + (c - b) * ((drawn - first) / second));
        }
        painter.setPen(QPen{f.accent, 2, Qt::SolidLine, Qt::RoundCap, Qt::RoundJoin});
        painter.setBrush(Qt::NoBrush);
        painter.drawPath(path);
    }
}

//////////////////////////////////////////////////
// Cycle footer
//

CycleFooter::CycleFooter(QWidget *parent) : QWidget{parent}
{
    setSizePolicy(QSizePolicy::Expanding, QSizePolicy::Preferred);
}

void CycleFooter::SetContent(
    const QString &prefix, const QStringList &modes, const QString &note, bool warning)
{
    _prefix = prefix;
    _modes = modes;
    _warning = note;
    _noteIsWarning = warning;
    QStringList spoken{prefix};
    spoken.push_back(modes.join(QStringLiteral(", ")));
    setAccessibleName(spoken.join(QLatin1Char(' ')));
    HoldWrappedHeight();
    updateGeometry();
    update();
}

void CycleFooter::resizeEvent(QResizeEvent *event)
{
    QWidget::resizeEvent(event);
    HoldWrappedHeight();
}

void CycleFooter::HoldWrappedHeight()
{
    if (width() <= 0) {
        return;
    }
    const int needed = heightForWidth(width());
    if (minimumHeight() != needed) {
        setMinimumHeight(needed);
    }
}

std::vector<CycleFooter::Item> CycleFooter::Layout(int width) const
{
    const QFontMetricsF metrics{SizedFont(font(), 12)};
    constexpr qreal kPadX = 16, kPadY = 10, kGap = 6, kLine = 22;
    const qreal right = width - kPadX;
    std::vector<Item> items;
    qreal x = kPadX, y = kPadY;
    const auto place = [&](qreal w, int kind, const QString &text) {
        if (x > kPadX && x + w > right) {
            x = kPadX;
            y += kLine + kGap;
        }
        items.push_back({QRectF{x, y, w, kLine}, kind, text});
        x += w + kGap;
    };
    place(metrics.horizontalAdvance(_prefix), 0, _prefix);
    for (int i = 0; i < _modes.size(); ++i) {
        place(metrics.horizontalAdvance(_modes[i]) + 18 + 2, 1, _modes[i]);
        if (i + 1 < _modes.size()) {
            place(12, 2, {});
        }
    }
    if (!_modes.isEmpty()) {
        place(13, 3, {});
    }
    if (!_warning.isEmpty()) {
        place(metrics.horizontalAdvance(_warning), 4, _warning);
    }
    return items;
}

bool CycleFooter::hasHeightForWidth() const
{
    return true;
}

int CycleFooter::heightForWidth(int width) const
{
    const auto items = Layout(width);
    const qreal bottom = items.empty() ? 22 : items.back().rect.bottom();
    return static_cast<int>(std::ceil(bottom + 10));
}

QSize CycleFooter::sizeHint() const
{
    return QSize{300, heightForWidth(width() > 0 ? width() : 366)};
}

void CycleFooter::paintEvent(QPaintEvent *)
{
    const auto f = Fluent::Current();
    QPainter painter{this};
    painter.setRenderHint(QPainter::Antialiasing);
    PaintRowFill(painter, rect(), RowEdge::Bottom, f.footer);
    const QFont font12 = SizedFont(font(), 12);
    painter.setFont(font12);
    for (const auto &item : Layout(width())) {
        switch (item.kind) {
        case 0:
            painter.setPen(f.textSecondary);
            painter.drawText(
                item.rect, Qt::AlignVCenter | Qt::AlignLeft | Qt::TextDontClip, item.text);
            break;
        case 1:
            painter.setPen(QPen{f.chipBorder, 1});
            painter.setBrush(f.chip);
            painter.drawRoundedRect(item.rect.adjusted(0.5, 0.5, -0.5, -0.5), 10.5, 10.5);
            painter.setPen(f.text);
            painter.drawText(item.rect, Qt::AlignCenter | Qt::TextDontClip, item.text);
            break;
        case 2:
            PaintSvg(
                painter, QRectF{item.rect.left(), item.rect.center().y() - 4, 12, 8}, Icons::kArrow,
                "0 0 12 8", f.textTertiary, 1.2);
            break;
        case 3:
            PaintSvg(
                painter, QRectF{item.rect.left(), item.rect.center().y() - 6.5, 13, 13},
                Icons::kLoop, "0 0 16 16", f.textTertiary, 1.4);
            break;
        case 4:
            painter.setPen(_noteIsWarning ? f.critical : f.textSecondary);
            painter.drawText(
                item.rect, Qt::AlignVCenter | Qt::AlignLeft | Qt::TextDontClip, item.text);
            break;
        }
    }
}

//////////////////////////////////////////////////
// Device card
//

DeviceCard::DeviceCard(QWidget *parent) : QFrame{parent}
{
    setProperty("cssClass", "fluentCard");
    setObjectName("deviceCard");
    Relayout();
}

void DeviceCard::SetState(const std::optional<Core::AirPods::State> &state)
{
    _state = state;
    Relayout();
    update();
}

void DeviceCard::SetBoundName(QString name)
{
    _boundName = std::move(name);
    update();
}

void DeviceCard::SetLowText(QString low)
{
    _low = std::move(low);
    update();
}

void DeviceCard::SetTexts(QString left, QString right, QString caseName, QString disconnected)
{
    _names = {std::move(left), std::move(right), std::move(caseName)};
    _disconnected = std::move(disconnected);
    Relayout();
    update();
}

namespace {

constexpr qreal kDeviceHintTop = 55, kDeviceHintBottom = 18, kDeviceHintInset = 16;

QFont DeviceHintFont(const QFont &base)
{
    return SizedFont(base, 12.5);
}

} // namespace

void DeviceCard::Relayout()
{
    if (_state.has_value()) {
        setFixedHeight(118);
        return;
    }
    // The hint wraps on a narrow window; measure it the way paintEvent draws it.
    const QFont font = DeviceHintFont(this->font());
    const qreal available = std::max(100.0, width() - 2 * kDeviceHintInset);
    const QRectF bounds = QFontMetricsF{font}.boundingRect(
        QRectF{0, 0, available, 10000}, Qt::AlignHCenter | Qt::TextWordWrap, _disconnected);
    const qreal lineHeight = LineHeight(font);
    const qreal lines =
        std::max(1.0, std::round(bounds.height() / QFontMetricsF{font}.lineSpacing()));
    setFixedHeight(
        static_cast<int>(std::ceil(kDeviceHintTop + lines * lineHeight + kDeviceHintBottom)));
}

void DeviceCard::resizeEvent(QResizeEvent *event)
{
    QFrame::resizeEvent(event);
    Relayout();
}

void DeviceCard::paintEvent(QPaintEvent *event)
{
    QFrame::paintEvent(event);
    const auto f = Fluent::Current();
    QPainter painter{this};
    painter.setRenderHint(QPainter::Antialiasing);

    // Header: the AirPods and their name, centred.
    const QFont nameFont = SizedFont(font(), 16, QFont::DemiBold);
    // The AirPods' own name, else the bound one, else at least the model, as the popup shows.
    QString name = _state.has_value() ? _state->displayName : QString{};
    if (name.isEmpty()) {
        name = _boundName;
    }
    if (name.isEmpty() && _state.has_value() && _state->model != Core::AirPods::Model::Unknown) {
        name = Helper::ToString(_state->model);
    }
    if (name.isEmpty()) {
        name = QStringLiteral("AirPods");
    }
    const QFontMetricsF nameMetrics{nameFont};
    const qreal nameWidth = std::min<qreal>(nameMetrics.horizontalAdvance(name), width() - 80);
    const qreal headerLeft = (width() - (34 + 10 + nameWidth)) / 2;
    PaintSvg(
        painter, QRectF{headerLeft, 14, 34, 29}, Icons::kAirPods, "0 0 40 34", f.textTertiary, 1.3,
        f.card);
    painter.setFont(nameFont);
    painter.setPen(f.text);
    painter.drawText(
        QRectF{headerLeft + 44, 14, nameWidth + 1, 29},
        Qt::AlignVCenter | Qt::AlignLeft | Qt::TextDontClip,
        nameMetrics.elidedText(name, Qt::ElideRight, nameWidth + 1));

    if (!_state.has_value()) {
        painter.setFont(DeviceHintFont(font()));
        painter.setPen(f.textSecondary);
        painter.drawText(
            QRectF{
                kDeviceHintInset, kDeviceHintTop, width() - 2 * kDeviceHintInset,
                height() - kDeviceHintTop - kDeviceHintBottom},
            Qt::AlignHCenter | Qt::AlignTop | Qt::TextWordWrap | Qt::TextDontClip, _disconnected);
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

    constexpr qreal kItemWidth = 72, kGap = 16, kTop = 55;
    const qreal total = items.size() * kItemWidth + (items.size() - 1) * kGap;
    qreal x = (width() - total) / 2;
    const QFont percent = SizedFont(font(), 16, QFont::DemiBold);
    const QFontMetricsF percentMetrics{percent};
    const QColor partStroke = f.dark ? QColor{"#A0A0A0"} : QColor{"#6E6E6E"};
    for (const auto &item : items) {
        const auto &battery = item.state->battery;
        const bool available = battery.Available();
        const int value = available ? static_cast<int>(battery.Value()) : 0;
        const bool charging = available && item.state->isCharging;
        const bool low = available && !charging && value <= 20;
        const QString text = available ? QString{"%1%"}.arg(value) : QStringLiteral("—");
        const qreal textWidth = percentMetrics.horizontalAdvance(text);
        const qreal lineWidth = 18 + 6 + textWidth + (charging ? 6 + 7 : 0);
        qreal cx = x + (kItemWidth - lineWidth) / 2;
        PaintSvg(
            painter, QRectF{cx, kTop, 18, 20}, Icons::kParts[item.part], "18 16 36 38", partStroke,
            2.2, f.card);
        cx += 24;
        painter.setFont(percent);
        painter.setPen(low ? f.critical : f.text);
        painter.drawText(
            QRectF{cx, kTop, textWidth + 1, 20}, Qt::AlignVCenter | Qt::TextDontClip, text);
        cx += textWidth + 6;
        if (charging) {
            PaintSvg(
                painter, QRectF{cx, kTop + 4.5, 7, 11}, Icons::kBolt, "0 0 10 14", f.success, 1);
        }

        const QRectF bar{x, kTop + 25, kItemWidth, 3};
        painter.setPen(Qt::NoPen);
        painter.setBrush(f.batteryTrack);
        painter.drawRoundedRect(bar, 1.5, 1.5);
        if (available) {
            // One rule with the popup and the Control Center: green, red when low.
            painter.setBrush(low ? f.critical : f.success);
            painter.drawRoundedRect(
                QRectF{bar.left(), bar.top(), bar.width() * value / 100.0, bar.height()}, 1.5, 1.5);
        }

        painter.setFont(SizedFont(font(), 11.5));
        painter.setPen(low ? f.critical : f.textSecondary);
        const QString label = low && !_low.isEmpty()
                                  ? _names[item.part] + QStringLiteral(" · ") + _low
                                  : _names[item.part];
        painter.drawText(
            QRectF{x - 8, kTop + 33, kItemWidth + 16, 17},
            Qt::AlignHCenter | Qt::AlignTop | Qt::TextDontClip, label);
        x += kItemWidth + kGap;
    }
}

//////////////////////////////////////////////////
// Noise control
//

NoiseControl::NoiseControl(QWidget *parent)
    : QWidget{parent}, _animation{new QVariantAnimation{this}}
{
    setAttribute(Qt::WA_Hover);
    setMouseTracking(true);
    setFocusPolicy(Qt::StrongFocus);
    setCursor(Qt::PointingHandCursor);
    setFixedHeight(52);
    _animation->setDuration(450);
    QEasingCurve spring{QEasingCurve::OutBack};
    spring.setOvershoot(1.2);
    _animation->setEasingCurve(spring);
    connect(_animation, &QVariantAnimation::valueChanged, this, [this](const QVariant &value) {
        _thumb = value.toReal();
        update();
    });
}

void NoiseControl::SetItems(const QStringList &items)
{
    _items = items;
    updateGeometry(); // a longer label may need a second line
    update();
}

void NoiseControl::SetSelected(std::optional<int> index)
{
    if (index == _selected) {
        return;
    }
    const bool wasNone = !_selected.has_value();
    _selected = index;
    if (!index.has_value()) {
        update();
        return;
    }
    if (wasNone || !isVisible()) {
        _animation->stop();
        _thumb = *index;
    }
    else {
        _animation->stop();
        _animation->setStartValue(_thumb);
        _animation->setEndValue(qreal(*index));
        _animation->start();
    }
    update();
}

QSize NoiseControl::sizeHint() const
{
    return QSize{300, heightForWidth(300)};
}

QFont NoiseControl::LabelFont(bool active) const
{
    return SizedFont(font(), 11.5, active ? QFont::DemiBold : QFont::Normal);
}

int NoiseControl::LabelLines(qreal segmentWidth) const
{
    // Measured in the bold face: the selected label is the widest a label gets.
    const QFontMetricsF metrics{LabelFont(true)};
    for (const auto &item : _items) {
        if (metrics.horizontalAdvance(item) > segmentWidth - 6) {
            return 2;
        }
    }
    return 1;
}

int NoiseControl::heightForWidth(int width) const
{
    const qreal segment = (width - 4.0) / std::max<qsizetype>(1, _items.size());
    const int extra =
        LabelLines(segment) > 1 ? static_cast<int>(std::ceil(LineHeight(LabelFont(true)))) : 0;
    return 52 + extra;
}

QRectF NoiseControl::SegmentRect(int index) const
{
    const qreal w = (width() - 4.0) / std::max<qsizetype>(1, _items.size());
    return QRectF{2 + index * w, 2, w, height() - 4.0};
}

int NoiseControl::IndexAt(const QPoint &pos) const
{
    for (int i = 0; i < _items.size(); ++i) {
        if (SegmentRect(i).contains(pos)) {
            return i;
        }
    }
    return -1;
}

void NoiseControl::paintEvent(QPaintEvent *)
{
    const auto f = Fluent::Current();
    QPainter painter{this};
    painter.setRenderHint(QPainter::Antialiasing);
    if (!isEnabled()) {
        painter.setOpacity(0.45); // unavailable: the notice above says why
    }
    painter.setPen(Qt::NoPen);
    painter.setBrush(f.segmentTrack);
    painter.drawRoundedRect(QRectF{rect()}, 7, 7);

    if (_selected.has_value() && !_items.isEmpty()) {
        const QRectF segment = SegmentRect(0);
        // The spring overshoots its target; at either end the track's edge stops the thumb,
        // which squashes against it instead of leaving the track.
        const qreal last = _items.size() - 1;
        const qreal position = std::clamp(_thumb, 0.0, last);
        const qreal squash = std::min(std::abs(_thumb - position), 0.5) * 0.6;
        const qreal thumbWidth = segment.width() * (1 - squash);
        const qreal left =
            2 + position * segment.width() + (_thumb > last ? segment.width() - thumbWidth : 0);
        const QRectF thumb{left, 2, thumbWidth, segment.height()};
        PaintShadow(painter, thumb, 5, 2, f.dark ? 70 : 30);
        painter.setPen(QPen{QColor{0, 0, 0, 13}, 1});
        painter.setBrush(f.segmentThumb);
        painter.drawRoundedRect(thumb.adjusted(0.5, 0.5, -0.5, -0.5), 5, 5);
    }

    for (int i = 0; i < _items.size(); ++i) {
        const QRectF segment = SegmentRect(i);
        const bool active = _selected == i;
        const bool hovered = _hovered == i && !active;
        const qreal scale = active ? 1 : (hovered ? 1.04 : 0.92);
        const QFont label = LabelFont(active);
        const qreal lineHeight = LineHeight(label);
        const qreal labelHeight = lineHeight * LabelLines(segment.width());
        const qreal block = 24 + 3 + labelHeight;
        const qreal top = segment.top() + (segment.height() - block) / 2;
        const QPointF center{segment.center().x(), top + 12};

        painter.save();
        painter.translate(center);
        painter.scale(scale, scale);
        if (active || hovered) {
            if (active) {
                PaintShadow(painter, QRectF{-12, -12, 24, 24}, 12, 2, 40);
            }
            painter.setPen(Qt::NoPen);
            painter.setBrush(active ? f.accent : f.segmentDotHover);
            painter.drawEllipse(QRectF{-12, -12, 24, 24});
        }
        PaintSvg(
            painter, QRectF{-9, -9, 18, 18}, Icons::kModes[std::min(i, 3)], "0 0 20 20",
            active ? f.onAccent : f.textSecondary, 1.4);
        painter.restore();

        painter.setFont(label);
        painter.setPen(active ? f.text : f.textSecondary);
        painter.drawText(
            QRectF{segment.left() + 3, top + 27, segment.width() - 6, labelHeight},
            Qt::AlignHCenter | Qt::AlignTop | Qt::TextWordWrap, _items[i]);
    }
}

void NoiseControl::mouseMoveEvent(QMouseEvent *event)
{
    const int index = IndexAt(event->position().toPoint());
    if (index != _hovered) {
        _hovered = index;
        update();
    }
    QWidget::mouseMoveEvent(event);
}

void NoiseControl::mousePressEvent(QMouseEvent *event)
{
    const int index = IndexAt(event->position().toPoint());
    if (event->button() == Qt::LeftButton && index >= 0 && index != _selected) {
        SetSelected(index);
        emit Activated(index);
    }
    QWidget::mousePressEvent(event);
}

void NoiseControl::leaveEvent(QEvent *event)
{
    _hovered = -1;
    update();
    QWidget::leaveEvent(event);
}

void NoiseControl::keyPressEvent(QKeyEvent *event)
{
    const int step = event->key() == Qt::Key_Left ? -1 : (event->key() == Qt::Key_Right ? 1 : 0);
    if (step == 0 || _items.isEmpty()) {
        QWidget::keyPressEvent(event);
        return;
    }
    const int index = std::clamp(
        _selected.value_or(step > 0 ? -1 : int(_items.size())) + step, 0, int(_items.size()) - 1);
    if (index != _selected) {
        SetSelected(index);
        emit Activated(index);
    }
}

//////////////////////////////////////////////////
// Toggle
//

namespace {
constexpr qreal kSwitchWidth = 44, kSwitchHeight = 24, kStateGap = 10;
} // namespace

Toggle::Toggle(QWidget *parent) : QCheckBox{parent}, _animation{new QVariantAnimation{this}}
{
    setCursor(Qt::PointingHandCursor);
    setAttribute(Qt::WA_Hover);
    _animation->setDuration(300);
    QEasingCurve spring{QEasingCurve::OutBack};
    spring.setOvershoot(1.0);
    _animation->setEasingCurve(spring);
    connect(_animation, &QVariantAnimation::valueChanged, this, [this](const QVariant &value) {
        _position = value.toReal();
        update();
    });
    setMinimumSize(minimumSizeHint());
}

void Toggle::SetStateTexts(const QString &on, const QString &off)
{
    _on = on;
    _off = off;
    setMinimumSize(minimumSizeHint());
    updateGeometry();
    update();
}

QSize Toggle::sizeHint() const
{
    const QFontMetrics metrics{font()};
    const int text = std::max(metrics.horizontalAdvance(_on), metrics.horizontalAdvance(_off));
    return QSize{
        (text > 0 ? text + static_cast<int>(kStateGap) : 0) + static_cast<int>(kSwitchWidth) + 2,
        32};
}

QSize Toggle::minimumSizeHint() const
{
    return sizeHint();
}

QRectF Toggle::TrackRect() const
{
    return QRectF{
        width() - kSwitchWidth - 1, (height() - kSwitchHeight) / 2.0, kSwitchWidth, kSwitchHeight};
}

bool Toggle::hitButton(const QPoint &pos) const
{
    return rect().contains(pos);
}

void Toggle::enterEvent(QEnterEvent *event)
{
    _hovered = true;
    update();
    QCheckBox::enterEvent(event);
}

void Toggle::leaveEvent(QEvent *event)
{
    _hovered = false;
    update();
    QCheckBox::leaveEvent(event);
}

void Toggle::checkStateSet()
{
    QCheckBox::checkStateSet();
    if (isVisible()) {
        Animate();
    }
    else {
        _animation->stop();
        _position = isChecked() ? 1 : 0;
    }
}

void Toggle::nextCheckState()
{
    QCheckBox::nextCheckState();
    Animate();
}

void Toggle::Animate()
{
    _animation->stop();
    _animation->setStartValue(_position);
    _animation->setEndValue(isChecked() ? 1.0 : 0.0);
    _animation->start();
}

void Toggle::paintEvent(QPaintEvent *)
{
    const auto f = Fluent::Current();
    QPainter painter{this};
    painter.setRenderHint(QPainter::Antialiasing);
    if (!isEnabled()) {
        painter.setOpacity(0.4);
    }
    const bool on = isChecked();
    const bool pressed = isDown();
    const bool hovered = _hovered && isEnabled();
    const QRectF track = TrackRect();

    const QString state = on ? _on : _off;
    if (!state.isEmpty()) {
        painter.setPen(f.text);
        painter.setFont(font());
        painter.drawText(
            QRectF{0, 0, track.left() - kStateGap, qreal(height())},
            Qt::AlignVCenter | Qt::AlignRight | Qt::TextDontClip, state);
    }

    const QColor fill = on ? (hovered ? f.accentHover : f.accent)
                           : (hovered ? f.switchOffFillHover : f.switchOffFill);
    const QColor border = on ? fill : (hovered ? f.switchOffBorderHover : f.switchOffBorder);
    painter.setPen(QPen{border, 1});
    painter.setBrush(fill);
    painter.drawRoundedRect(track.adjusted(0.5, 0.5, -0.5, -0.5), 11.5, 11.5);

    // The prototype's knob: 14px off, 16px on, 2px larger on hover, 6px wider while pressed.
    const qreal base = on ? 16 : 14;
    const qreal kh = hovered || pressed ? base + 2 : base;
    const qreal kw = pressed ? kh + 6 : kh;
    const qreal inner = track.left() + 1;
    const qreal offX = inner + 4, onX = inner + 42 - 3 - kw;
    const qreal x = offX + (onX - offX) * _position;
    const QRectF knob{x, track.center().y() - kh / 2, kw, kh};
    if (on) {
        PaintShadow(painter, knob, kh / 2, 1, 70);
    }
    painter.setPen(Qt::NoPen);
    painter.setBrush(on ? f.switchOnKnob : f.switchOffKnob);
    painter.drawRoundedRect(knob, kh / 2, kh / 2);
}

//////////////////////////////////////////////////
// Slider
//

namespace {

class SliderBubble final : public QWidget
{
public:
    explicit SliderBubble(QWidget *parent) : QWidget{parent}
    {
        setAttribute(Qt::WA_TransparentForMouseEvents);
        hide();
    }

    void SetText(const QString &text)
    {
        _text = text;
        const QFontMetrics metrics{SizedFont(font(), 12)};
        resize(metrics.horizontalAdvance(text) + 16 + 8, 22 + 8);
        update();
    }

protected:
    void paintEvent(QPaintEvent *) override
    {
        const auto f = Fluent::Current();
        QPainter painter{this};
        painter.setRenderHint(QPainter::Antialiasing);
        const QRectF surface = QRectF{rect()}.adjusted(4, 3, -4, -5);
        PaintShadow(painter, surface, 6, 3, f.dark ? 90 : 50);
        painter.setPen(QPen{f.flyoutBorder, 1});
        painter.setBrush(f.dark ? f.flyout : QColor{Qt::white});
        painter.drawRoundedRect(surface.adjusted(0.5, 0.5, -0.5, -0.5), 6, 6);
        painter.setPen(f.text);
        painter.setFont(SizedFont(font(), 12));
        painter.drawText(surface, Qt::AlignCenter | Qt::TextDontClip, _text);
    }

private:
    QString _text;
};

} // namespace

Slider::Slider(QWidget *parent) : QSlider{Qt::Horizontal, parent}
{
    setAttribute(Qt::WA_Hover);
    setCursor(Qt::PointingHandCursor);
    setFocusPolicy(Qt::StrongFocus);
    setFixedHeight(32);
    connect(this, &QSlider::valueChanged, this, [this] { UpdateBubble(); });
}

void Slider::SetStep(int step)
{
    _step = step;
    update();
}

void Slider::SetFormatter(std::function<QString(int)> formatter)
{
    _formatter = std::move(formatter);
}

QSize Slider::sizeHint() const
{
    return QSize{200, 32};
}

QSize Slider::minimumSizeHint() const
{
    return QSize{80, 32};
}

namespace {
constexpr qreal kSliderEdge = 3; // room for the thumb's shadow at either end
} // namespace

qreal Slider::Fraction() const
{
    return maximum() == minimum() ? 0 : qreal(value() - minimum()) / (maximum() - minimum());
}

int Slider::ValueAt(qreal x) const
{
    const qreal fraction = std::clamp(
        (x - kSliderEdge - 10) / std::max<qreal>(1, width() - 20 - 2 * kSliderEdge), 0.0, 1.0);
    int result = minimum() + static_cast<int>(std::lround(fraction * (maximum() - minimum())));
    if (_step > 0) {
        result =
            minimum() + static_cast<int>(std::lround(double(result - minimum()) / _step)) * _step;
    }
    return std::clamp(result, minimum(), maximum());
}

void Slider::paintEvent(QPaintEvent *)
{
    const auto f = Fluent::Current();
    QPainter painter{this};
    painter.setRenderHint(QPainter::Antialiasing);
    if (!isEnabled()) {
        painter.setOpacity(0.4);
    }
    // The thumb stops kSliderEdge inside the widget at either end, so neither it nor its
    // shadow is cut off by the row.
    const qreal span = width() - 20.0 - 2 * kSliderEdge;
    const qreal fraction = Fraction();
    painter.setPen(Qt::NoPen);
    painter.setBrush(f.sliderRail);
    painter.drawRoundedRect(QRectF{kSliderEdge + 10, 14, span, 4}, 2, 2);
    painter.setBrush(f.accent);
    painter.drawRoundedRect(QRectF{kSliderEdge + 10, 14, span * fraction, 4}, 2, 2);
    if (_step > 0 && maximum() > minimum()) {
        const int count = (maximum() - minimum()) / _step;
        for (int i = 1; i < count; ++i) {
            const qreal tick = qreal(i) / count;
            painter.setBrush(tick <= fraction + 1e-9 ? f.sliderTickOnFill : f.sliderTick);
            painter.drawEllipse(QRectF{kSliderEdge + 7 + span * tick, 13, 6, 6});
        }
    }
    const QRectF thumb{kSliderEdge + span * fraction, 6, 20, 20};
    PaintShadow(painter, thumb, 10, 2, f.dark ? 90 : 60);
    painter.setPen(QPen{QColor{0, 0, 0, 15}, 1});
    painter.setBrush(f.sliderThumb);
    painter.drawEllipse(thumb.adjusted(0.5, 0.5, -0.5, -0.5));
    const qreal dot = _pressed ? 10 : (_hovered || hasFocus() ? 15 : 12);
    painter.setPen(Qt::NoPen);
    painter.setBrush(f.accent);
    painter.drawEllipse(
        QRectF{thumb.center().x() - dot / 2, thumb.center().y() - dot / 2, dot, dot});
}

void Slider::mousePressEvent(QMouseEvent *event)
{
    if (event->button() != Qt::LeftButton) {
        QSlider::mousePressEvent(event);
        return;
    }
    _pressed = true;
    setSliderDown(true);
    setValue(ValueAt(event->position().x()));
    UpdateBubble();
    update();
    event->accept();
}

void Slider::mouseMoveEvent(QMouseEvent *event)
{
    if (_pressed) {
        setValue(ValueAt(event->position().x()));
        event->accept();
        return;
    }
    QSlider::mouseMoveEvent(event);
}

void Slider::mouseReleaseEvent(QMouseEvent *event)
{
    if (_pressed && event->button() == Qt::LeftButton) {
        _pressed = false;
        setSliderDown(false);
        UpdateBubble();
        update();
        event->accept();
        return;
    }
    QSlider::mouseReleaseEvent(event);
}

void Slider::enterEvent(QEnterEvent *event)
{
    _hovered = true;
    UpdateBubble();
    update();
    QSlider::enterEvent(event);
}

void Slider::leaveEvent(QEvent *event)
{
    _hovered = false;
    UpdateBubble();
    update();
    QSlider::leaveEvent(event);
}

void Slider::focusInEvent(QFocusEvent *event)
{
    QSlider::focusInEvent(event);
    UpdateBubble();
}

void Slider::focusOutEvent(QFocusEvent *event)
{
    QSlider::focusOutEvent(event);
    UpdateBubble();
}

void Slider::hideEvent(QHideEvent *event)
{
    if (_bubble != nullptr) {
        _bubble->hide();
    }
    QSlider::hideEvent(event);
}

void Slider::UpdateBubble()
{
    const bool show = isVisible() && isEnabled() && (_hovered || _pressed || hasFocus());
    if (!show) {
        if (_bubble != nullptr) {
            _bubble->hide();
        }
        return;
    }
    // A child of the window, so it can rise above the card the slider sits in.
    auto *host = window();
    if (_bubble == nullptr || _bubble->parentWidget() != host) {
        delete _bubble;
        _bubble = new SliderBubble{host};
    }
    auto *bubble = static_cast<SliderBubble *>(_bubble);
    bubble->setFont(font());
    bubble->SetText(_formatter ? _formatter(value()) : QString::number(value()));
    const QPoint thumbTop = mapTo(
        host,
        QPoint{
            static_cast<int>((width() - 20.0 - 2 * kSliderEdge) * Fraction() + 10 + kSliderEdge),
            6});
    bubble->move(thumbTop.x() - bubble->width() / 2, thumbTop.y() - bubble->height() - 2);
    bubble->show();
    bubble->raise();
}

//////////////////////////////////////////////////
// Button
//

Button::Button(QWidget *parent) : QPushButton{parent}
{
    setAttribute(Qt::WA_Hover);
    setCursor(Qt::PointingHandCursor);
    setAutoDefault(false);
    setFixedHeight(32);
}

void Button::SetKind(Kind kind)
{
    _kind = kind;
    setCursor(kind == Kind::Busy ? Qt::BusyCursor : Qt::PointingHandCursor);
    update();
}

void Button::SetIcon(const char *body, qreal rotation)
{
    _icon = body;
    _rotation = rotation;
    updateGeometry();
    update();
}

void Button::SetIconRotation(qreal rotation)
{
    _rotation = rotation;
    update();
}

void Button::SetIconColor(std::optional<QColor> color)
{
    _iconColor = std::move(color);
    update();
}

QSize Button::sizeHint() const
{
    const QFontMetrics metrics{SizedFont(font(), 14)};
    const int icon = _icon != nullptr ? 16 + 8 : 0;
    return QSize{12 + icon + metrics.horizontalAdvance(text()) + 14, 32};
}

QSize Button::minimumSizeHint() const
{
    return sizeHint();
}

void Button::enterEvent(QEnterEvent *event)
{
    _hovered = true;
    update();
    QPushButton::enterEvent(event);
}

void Button::leaveEvent(QEvent *event)
{
    _hovered = false;
    update();
    QPushButton::leaveEvent(event);
}

void Button::paintEvent(QPaintEvent *)
{
    const auto f = Fluent::Current();
    QPainter painter{this};
    painter.setRenderHint(QPainter::Antialiasing);
    if (!isEnabled()) {
        painter.setOpacity(0.5);
    }
    const bool busy = _kind == Kind::Busy;
    const bool pressed = isDown() && !busy && isEnabled();
    const bool hovered = _hovered && !busy && isEnabled();
    if (pressed) {
        painter.translate(width() / 2.0, height() / 2.0);
        painter.scale(0.97, 0.97);
        painter.translate(-width() / 2.0, -height() / 2.0);
    }

    QColor border = f.buttonBorder, bottom = f.buttonBorderBottom, fill, text = f.text;
    switch (_kind) {
    case Kind::Standard:
        fill = pressed ? f.buttonPressed : (hovered ? f.buttonHover : f.buttonFill);
        text = pressed ? f.buttonPressedText : f.text;
        break;
    case Kind::Danger:
        border = hovered ? f.dangerHoverBorder : f.buttonBorder;
        bottom = hovered ? f.dangerHoverBorderBottom : f.buttonBorderBottom;
        fill = pressed ? f.dangerPressedFill : (hovered ? f.dangerHoverFill : f.buttonFill);
        text = f.danger;
        break;
    case Kind::Accent:
        border = f.accent;
        bottom = f.accentBorderBottom;
        fill = pressed ? f.accentPressed : (hovered ? f.accentHover : f.accent);
        text = f.onAccent;
        if (pressed) {
            text.setAlphaF(0.8);
        }
        break;
    case Kind::Busy:
        bottom = border;
        fill = f.buttonBusy;
        text = f.textSecondary;
        break;
    }

    const QRectF box = QRectF{rect()}.adjusted(0.5, 0.5, -0.5, -0.5);
    painter.setPen(QPen{border, 1});
    painter.setBrush(fill);
    painter.drawRoundedRect(box, 6, 6);
    // The darker bottom edge of a Windows 11 button.
    painter.save();
    painter.setClipRect(QRectF{0, height() - 3.0, qreal(width()), 3});
    painter.setPen(QPen{bottom, 1});
    painter.setBrush(Qt::NoBrush);
    painter.drawRoundedRect(box, 6, 6);
    painter.restore();

    const QFont label = SizedFont(font(), 14);
    const QFontMetricsF metrics{label};
    const qreal textWidth = metrics.horizontalAdvance(this->text());
    const qreal content = (_icon != nullptr ? 16 + 8 : 0) + textWidth;
    qreal x = (width() - content) / 2;
    if (_icon != nullptr) {
        painter.save();
        painter.translate(x + 8, height() / 2.0);
        painter.rotate(_rotation);
        PaintSvg(
            painter, QRectF{-8, -8, 16, 16}, _icon, "0 0 16 16", _iconColor.value_or(text),
            _iconColor.has_value() ? 1.6 : 1.3);
        painter.restore();
        x += 16 + 8;
    }
    painter.setFont(label);
    painter.setPen(text);
    painter.drawText(
        QRectF{x, 0, textWidth + 1, qreal(height())},
        Qt::AlignVCenter | Qt::AlignLeft | Qt::TextDontClip, this->text());
}

//////////////////////////////////////////////////
// Scroll bar
//

namespace {

constexpr qreal kArrowZone = 14; // each end, where the step arrows sit
constexpr qreal kMinimumThumb = 24;
constexpr qreal kThinWidth = 2; // the line shown while not under the pointer
constexpr qreal kWideWidth = 6; // the thumb under the pointer

} // namespace

ScrollBar::ScrollBar(QWidget *parent)
    : QScrollBar{Qt::Vertical, parent}, _opacity{new QVariantAnimation{this}},
      _expand{new QVariantAnimation{this}}, _idle{new QTimer{this}}, _collapse{new QTimer{this}}
{
    setAttribute(Qt::WA_OpaquePaintEvent, false);
    setMouseTracking(true);
    for (auto *animation : {_opacity, _expand}) {
        animation->setStartValue(0.0);
        animation->setEndValue(0.0);
        animation->setEasingCurve(QEasingCurve::OutCubic);
        connect(animation, &QVariantAnimation::valueChanged, this, [this] { update(); });
    }
    _idle->setSingleShot(true);
    _idle->setInterval(1200);
    connect(_idle, &QTimer::timeout, this, &ScrollBar::Refresh);
    // Windows keeps the wide bar a moment after the pointer leaves, so it does not flicker.
    _collapse->setSingleShot(true);
    _collapse->setInterval(450);
    connect(_collapse, &QTimer::timeout, this, &ScrollBar::Refresh);
    connect(this, &QAbstractSlider::actionTriggered, this, [this] {
        // A wheel or keyboard scroll flashes the bar; a page growing or shrinking does not.
        if (!_areaHovered) {
            _idle->start();
        }
        // A page click repeats until the thumb reaches the pointer, as Windows' does.
        if ((_pressPart == Part::SubPage || _pressPart == Part::AddPage) &&
            Thumb().adjusted(0, -1, 0, 1).contains(_pressPoint))
        {
            setRepeatAction(SliderNoAction);
        }
    });
}

ScrollBar *ScrollBar::Attach(QAbstractScrollArea *area)
{
    auto *bar = new ScrollBar;
    area->setVerticalScrollBar(bar);
    area->installEventFilter(bar);
    return bar;
}

QSize ScrollBar::sizeHint() const
{
    return QSize{kWidth, 64};
}

QSize ScrollBar::minimumSizeHint() const
{
    return QSize{kWidth, int(2 * kArrowZone + kMinimumThumb)};
}

bool ScrollBar::eventFilter(QObject *watched, QEvent *event)
{
    if (event->type() == QEvent::Enter || event->type() == QEvent::Leave ||
        event->type() == QEvent::Hide)
    {
        _areaHovered = event->type() == QEvent::Enter;
        Refresh();
    }
    return QScrollBar::eventFilter(watched, event);
}

QRectF ScrollBar::Groove() const
{
    return QRectF{0, kArrowZone, qreal(width()), std::max(0.0, height() - 2 * kArrowZone)};
}

QRectF ScrollBar::Thumb() const
{
    const QRectF groove = Groove();
    const qreal range = maximum() - minimum();
    const qreal length = range <= 0
                             ? groove.height()
                             : std::clamp(
                                   groove.height() * pageStep() / (range + pageStep()),
                                   std::min(kMinimumThumb, groove.height()), groove.height());
    const qreal fraction = range <= 0 ? 0 : (sliderPosition() - minimum()) / range;
    return QRectF{0, groove.top() + (groove.height() - length) * fraction, groove.width(), length};
}

ScrollBar::Part ScrollBar::PartAt(const QPointF &point) const
{
    if (point.y() < kArrowZone) {
        return Part::SubLine;
    }
    if (point.y() >= height() - kArrowZone) {
        return Part::AddLine;
    }
    const QRectF thumb = Thumb();
    if (thumb.contains(point)) {
        return Part::Thumb;
    }
    return point.y() < thumb.top() ? Part::SubPage : Part::AddPage;
}

void ScrollBar::Refresh()
{
    const bool scrolls = maximum() > minimum() && isEnabled();
    const bool wide = scrolls && (_hovered || isSliderDown() || _collapse->isActive());
    const bool shown = scrolls && (wide || _areaHovered || _idle->isActive());

    const auto retarget = [](QVariantAnimation *animation, qreal to, int duration) {
        const qreal now = animation->currentValue().toReal();
        if (qFuzzyCompare(animation->endValue().toReal() + 1, to + 1) &&
            (animation->state() == QAbstractAnimation::Running || qFuzzyCompare(now + 1, to + 1)))
        {
            return;
        }
        animation->stop();
        animation->setStartValue(now);
        animation->setEndValue(to);
        animation->setDuration(duration);
        animation->start();
    };
    retarget(_opacity, shown ? 1.0 : 0.0, shown ? 120 : 360);
    retarget(_expand, wide ? 1.0 : 0.0, wide ? 160 : 220);
}

void ScrollBar::paintEvent(QPaintEvent *)
{
    const qreal opacity = _opacity->currentValue().toReal();
    if (opacity <= 0.001 || maximum() <= minimum()) {
        return;
    }
    const auto f = Fluent::Current();
    const qreal expand = _expand->currentValue().toReal();
    QPainter painter{this};
    painter.setRenderHint(QPainter::Antialiasing);
    painter.setOpacity(opacity);
    painter.setPen(Qt::NoPen);

    // The rail: a pill the bar's width, faded in as the bar widens.
    if (expand > 0.001) {
        const QRectF rail = QRectF{rect()}.adjusted(1.5, 1.5, -1.5, -1.5);
        QColor fill = f.dark ? QColor{"#2C2C2C"} : QColor{"#F9F9F9"};
        QColor border = f.dark ? QColor{255, 255, 255, 18} : QColor{0, 0, 0, 15};
        fill.setAlphaF(fill.alphaF() * 0.96 * expand);
        border.setAlphaF(border.alphaF() * expand);
        painter.setPen(QPen{border, 1});
        painter.setBrush(fill);
        painter.drawRoundedRect(rail, rail.width() / 2, rail.width() / 2);
        painter.setPen(Qt::NoPen);

        // Step arrows: small filled triangles, darker under the pointer.
        const qreal size = 2.5 + 0.5 * expand; // half width
        for (const bool up : {true, false}) {
            const Part part = up ? Part::SubLine : Part::AddLine;
            const bool active =
                _pressPart == part || (_pressPart == Part::None && _hoverPart == part);
            QColor color = active ? f.textSecondary : f.textTertiary;
            color.setAlphaF(expand);
            const qreal scale = _pressPart == part ? 0.85 : 1.0;
            const QPointF centre{
                width() / 2.0, up ? kArrowZone / 2 + 1 : height() - kArrowZone / 2 - 1};
            const qreal w = size * scale, h = size * scale;
            QPainterPath arrow;
            if (up) {
                arrow.moveTo(centre.x(), centre.y() - h / 2);
                arrow.lineTo(centre.x() + w, centre.y() + h / 2);
                arrow.lineTo(centre.x() - w, centre.y() + h / 2);
            }
            else {
                arrow.moveTo(centre.x(), centre.y() + h / 2);
                arrow.lineTo(centre.x() + w, centre.y() - h / 2);
                arrow.lineTo(centre.x() - w, centre.y() - h / 2);
            }
            arrow.closeSubpath();
            painter.setPen(QPen{color, 1, Qt::SolidLine, Qt::RoundCap, Qt::RoundJoin});
            painter.setBrush(color);
            painter.drawPath(arrow);
        }
        painter.setPen(Qt::NoPen);
    }

    // The thumb: a thin line near the edge that grows into the centred, wider thumb.
    const qreal thumbWidth = kThinWidth + (kWideWidth - kThinWidth) * expand;
    const qreal thinCentre = width() - 3.0;
    const qreal centre = thinCentre + (width() / 2.0 - thinCentre) * expand;
    QRectF thumb = Thumb();
    const qreal inset = 2 * expand; // the wide thumb keeps clear of the arrows
    thumb = QRectF{
        centre - thumbWidth / 2, thumb.top() + inset, thumbWidth,
        std::max(thumbWidth, thumb.height() - 2 * inset)};
    const bool active = isSliderDown() || (_pressPart == Part::None && _hoverPart == Part::Thumb);
    painter.setBrush(active && expand > 0.5 ? f.textSecondary : f.textTertiary);
    painter.drawRoundedRect(thumb, thumbWidth / 2, thumbWidth / 2);
}

void ScrollBar::mousePressEvent(QMouseEvent *event)
{
    if (event->button() != Qt::LeftButton || maximum() <= minimum()) {
        event->ignore();
        return;
    }
    event->accept();
    _pressPoint = event->position();
    _pressPart = PartAt(_pressPoint);
    switch (_pressPart) {
    case Part::Thumb:
        _dragOffset = _pressPoint.y() - Thumb().top();
        setSliderDown(true);
        break;
    case Part::SubLine:
        triggerAction(SliderSingleStepSub);
        setRepeatAction(SliderSingleStepSub);
        break;
    case Part::AddLine:
        triggerAction(SliderSingleStepAdd);
        setRepeatAction(SliderSingleStepAdd);
        break;
    case Part::SubPage:
        triggerAction(SliderPageStepSub);
        setRepeatAction(SliderPageStepSub);
        break;
    case Part::AddPage:
        triggerAction(SliderPageStepAdd);
        setRepeatAction(SliderPageStepAdd);
        break;
    case Part::None:
        break;
    }
    Refresh();
    update();
}

void ScrollBar::mouseMoveEvent(QMouseEvent *event)
{
    if (isSliderDown()) {
        const QRectF groove = Groove();
        const qreal travel = groove.height() - Thumb().height();
        const qreal fraction =
            travel <= 0 ? 0 : (event->position().y() - _dragOffset - groove.top()) / travel;
        setSliderPosition(
            minimum() + qRound(std::clamp(fraction, 0.0, 1.0) * (maximum() - minimum())));
        return;
    }
    if (_pressPart == Part::SubPage || _pressPart == Part::AddPage) {
        _pressPoint = event->position(); // the repeat follows the pointer
    }
    const Part part = PartAt(event->position());
    if (part != _hoverPart) {
        _hoverPart = part;
        update();
    }
}

void ScrollBar::mouseReleaseEvent(QMouseEvent *event)
{
    if (event->button() != Qt::LeftButton) {
        return;
    }
    setRepeatAction(SliderNoAction);
    if (isSliderDown()) {
        setSliderDown(false);
    }
    _pressPart = Part::None;
    _hoverPart =
        rect().contains(event->position().toPoint()) ? PartAt(event->position()) : Part::None;
    Refresh();
    update();
}

void ScrollBar::enterEvent(QEnterEvent *event)
{
    _hovered = true;
    _collapse->stop();
    _hoverPart = PartAt(event->position());
    Refresh();
    QScrollBar::enterEvent(event);
}

void ScrollBar::leaveEvent(QEvent *event)
{
    _hovered = false;
    _hoverPart = Part::None;
    _collapse->start();
    Refresh();
    QScrollBar::leaveEvent(event);
}

void ScrollBar::contextMenuEvent(QContextMenuEvent *event)
{
    // Qt's "Scroll here / Top / Bottom" menu does not belong to this bar.
    event->accept();
}

void ScrollBar::sliderChange(SliderChange change)
{
    QScrollBar::sliderChange(change);
    Refresh();
    update();
}

//////////////////////////////////////////////////
// Frameless frame
//

FramelessFrame::FramelessFrame(QWidget *window, TitleBar *titleBar, bool resizable)
    : _window{window}, _titleBar{titleBar}, _resizable{resizable}
{
}

bool FramelessFrame::IsTakenOver() const
{
    return _framed;
}

void FramelessFrame::TakeOver()
{
#if defined APD_OS_WIN
    if (_framed) {
        return;
    }
    _framed = true;
    // Qt creates a frameless window as a popup. Give it back a caption and a sizing frame so that
    // Windows draws its shadow and rounded corners and offers snapping, then let NativeEvent()
    // hand the whole window to the client area.
    const auto hwnd = reinterpret_cast<HWND>(_window->winId());
    const auto style = GetWindowLongPtrW(hwnd, GWL_STYLE);
    SetWindowLongPtrW(
        hwnd, GWL_STYLE,
        (style & ~WS_POPUP) | WS_CAPTION | WS_THICKFRAME | WS_SYSMENU |
            (_resizable ? WS_MINIMIZEBOX : 0));
    const DWORD round = 2; // DWMWCP_ROUND
    DwmSetWindowAttribute(hwnd, 33, &round, sizeof(round));
    const MARGINS shadow{0, 0, 0, 1};
    DwmExtendFrameIntoClientArea(hwnd, &shadow);
    SetWindowPos(
        hwnd, nullptr, 0, 0, 0, 0,
        SWP_FRAMECHANGED | SWP_NOMOVE | SWP_NOSIZE | SWP_NOZORDER | SWP_NOACTIVATE);
    if (_border.isValid()) {
        SetBorderColor(_border);
    }
#endif
}

void FramelessFrame::SetBorderColor(const QColor &color)
{
    _border = color;
#if defined APD_OS_WIN
    if (_framed) {
        // DWMWA_BORDER_COLOR (Windows 11).
        const COLORREF border = RGB(color.red(), color.green(), color.blue());
        DwmSetWindowAttribute(
            reinterpret_cast<HWND>(_window->winId()), 34, &border, sizeof(border));
    }
#endif
}

bool FramelessFrame::NativeEvent(const QByteArray &eventType, void *message, qintptr *result)
{
#if defined APD_OS_WIN
    if (!_framed || (eventType != "windows_generic_MSG" && eventType != "windows_dispatcher_MSG")) {
        return false;
    }
    const auto *msg = static_cast<MSG *>(message);
    if (msg->message == WM_NCCALCSIZE && msg->wParam == TRUE) {
        // No non-client area: the title bar is ours.
        *result = 0;
        return true;
    }
    if (msg->message != WM_NCHITTEST) {
        return false;
    }
    const QPoint pos = _window->mapFromGlobal(QCursor::pos());
    const bool onCaption = _titleBar->IsDragArea(_titleBar->mapFrom(_window, pos));
    if (_resizable) {
        constexpr int kBorder = 6;
        const bool left = pos.x() < kBorder, right = pos.x() >= _window->width() - kBorder;
        const bool top = pos.y() < kBorder, bottom = pos.y() >= _window->height() - kBorder;
        if (top && (left || right)) {
            *result = left ? HTTOPLEFT : HTTOPRIGHT;
            return true;
        }
        if (bottom && (left || right)) {
            *result = left ? HTBOTTOMLEFT : HTBOTTOMRIGHT;
            return true;
        }
        if (left || right || bottom) {
            *result = left ? HTLEFT : (right ? HTRIGHT : HTBOTTOM);
            return true;
        }
        if (top) {
            *result = onCaption ? HTTOP : HTCLIENT;
            return true;
        }
    }
    *result = onCaption ? HTCAPTION : HTCLIENT;
    return true;
#else
    Q_UNUSED(eventType);
    Q_UNUSED(message);
    Q_UNUSED(result);
    return false;
#endif
}

//////////////////////////////////////////////////
// Slide view
//

// While the pages slide, a stage on top of them shows a snapshot of each, so a frame costs
// two pixmap draws instead of a repaint of every row (and an opacity effect's offscreen pass).
class SlideView::Stage final : public QWidget
{
public:
    explicit Stage(QWidget *parent) : QWidget{parent}
    {
        setAttribute(Qt::WA_OpaquePaintEvent);
        hide();
    }

    void Begin(QPixmap leaving, QPixmap arriving, bool forward)
    {
        _leaving = std::move(leaving);
        _arriving = std::move(arriving);
        _forward = forward;
        _progress = 0;
        setGeometry(parentWidget()->rect());
        raise();
        show();
    }

    void SetProgress(qreal progress)
    {
        _progress = progress;
        update();
    }

    void End()
    {
        hide();
        _leaving = {};
        _arriving = {};
    }

protected:
    void paintEvent(QPaintEvent *) override
    {
        QPainter painter{this};
        painter.fillRect(rect(), Fluent::Current().window);
        // The prototype's timing: the track travels 320ms on cubic-bezier(0.1, 0.9, 0.2, 1); the
        // arriving page fades in over 250ms from 80ms on (_progress spans 370ms).
        static const QEasingCurve kTrack = [] {
            QEasingCurve curve{QEasingCurve::BezierSpline};
            curve.addCubicBezierSegment(QPointF{0.1, 0.9}, QPointF{0.2, 1}, QPointF{1, 1});
            return curve;
        }();
        const qreal ms = _progress * 370;
        const qreal travel = kTrack.valueForProgress(std::min(1.0, ms / 320));
        const qreal fade = std::clamp((ms - 80) / 250, 0.0, 1.0);
        const qreal w = width();
        const qreal leavingX = (_forward ? -w : w) * travel;
        const qreal arrivingX = (_forward ? w : -w) * (1 - travel);
        painter.drawPixmap(QPointF{std::round(leavingX), 0}, _leaving);
        painter.setOpacity(QEasingCurve{QEasingCurve::InOutQuad}.valueForProgress(fade));
        painter.drawPixmap(QPointF{std::round(arrivingX), 0}, _arriving);
    }

private:
    QPixmap _leaving, _arriving;
    bool _forward{true};
    qreal _progress{0};
};

SlideView::SlideView(QWidget *home, QWidget *page, QWidget *parent)
    : QWidget{parent}, _home{home}, _page{page}, _stage{new Stage{this}}, _ticker{new QTimer{this}}
{
    _home->setParent(this);
    _page->setParent(this);
    _page->hide();
    // Qt's animation timer steps every 16ms on Windows' ~15.6ms clock, so frames land 10 and
    // 21ms apart and the slide stutters. A precise, faster tick that places each frame by the
    // time actually elapsed keeps the motion even, whenever a frame arrives.
    _ticker->setTimerType(Qt::PreciseTimer);
    _ticker->setInterval(7);
    connect(_ticker, &QTimer::timeout, this, [this] {
        const qreal progress = std::min(1.0, _clock.nsecsElapsed() / (kDuration * 1e6));
        _stage->SetProgress(progress);
        if (progress >= 1.0) {
            _ticker->stop();
            Finish();
        }
    });
}

bool SlideView::ShowsPage() const
{
    return _showsPage;
}

void SlideView::Slide(bool toPage, bool animated)
{
    const bool wasRunning = _ticker->isActive();
    _ticker->stop();
    _stage->End();
    QWidget *leaving = _showsPage ? _page : _home;
    _showsPage = toPage;
    if (!animated || !isVisible() || (leaving == (toPage ? _page : _home) && !wasRunning)) {
        Place();
        return;
    }
    // Snapshot what is on screen, put the real pages in their final places under the stage, and
    // snapshot the arriving one there.
    const QPixmap leavingShot = leaving->grab();
    Place();
    QWidget *arriving = toPage ? _page : _home;
    const QPixmap arrivingShot = arriving->grab();
    _stage->Begin(leavingShot, arrivingShot, toPage);
    _clock.start();
    _ticker->start();
}

void SlideView::Finish()
{
    _stage->End();
}

void SlideView::resizeEvent(QResizeEvent *)
{
    if (_ticker->isActive()) {
        _ticker->stop();
        _stage->End();
    }
    Place();
}

void SlideView::Place()
{
    const QSize size = this->size();
    _home->setGeometry(QRect{QPoint{_showsPage ? -size.width() : 0, 0}, size});
    _page->setGeometry(QRect{QPoint{_showsPage ? 0 : size.width(), 0}, size});
    _home->setVisible(!_showsPage);
    _page->setVisible(_showsPage);
}

//////////////////////////////////////////////////
// Keyboard focus frame
//

KeyboardFocusFrame *KeyboardFocusFrame::Attach(QWidget *window)
{
    return new KeyboardFocusFrame{window};
}

KeyboardFocusFrame::KeyboardFocusFrame(QWidget *window) : QWidget{window}, _window{window}
{
    setAttribute(Qt::WA_TransparentForMouseEvents);
    setAttribute(Qt::WA_NoSystemBackground);
    setFocusPolicy(Qt::NoFocus);
    hide();
    qApp->installEventFilter(this);
    connect(qApp, &QApplication::focusChanged, this, [this](QWidget *, QWidget *now) {
        if (_keyboard && now != nullptr && now != _window && now->window() == _window) {
            Follow(now);
        }
        else if (now == nullptr || now->window() == _window) {
            Follow(nullptr);
        }
    });
}

bool KeyboardFocusFrame::eventFilter(QObject *watched, QEvent *event)
{
    switch (event->type()) {
    case QEvent::KeyPress: {
        const auto key = static_cast<QKeyEvent *>(event)->key();
        const bool moves = key == Qt::Key_Tab || key == Qt::Key_Backtab || key == Qt::Key_Left ||
                           key == Qt::Key_Right || key == Qt::Key_Up || key == Qt::Key_Down;
        if (moves && QApplication::activeWindow() == _window) {
            _keyboard = true;
            // The first Tab after a click may not move focus; show where it already is.
            if (auto *focus = QApplication::focusWidget();
                focus != nullptr && focus != _window && focus->window() == _window)
            {
                Follow(focus);
            }
        }
        break;
    }
    case QEvent::MouseButtonPress:
        _keyboard = false;
        Follow(nullptr);
        break;
    case QEvent::Move:
    case QEvent::Resize:
    case QEvent::Show:
    case QEvent::Hide:
        for (const auto &each : _watched) {
            if (each == watched) {
                Reposition();
                break;
            }
        }
        break;
    default:
        break;
    }
    return QWidget::eventFilter(watched, event);
}

void KeyboardFocusFrame::Follow(QWidget *target)
{
    _target = target;
    _watched.clear();
    for (QWidget *each = target; each != nullptr && each != _window; each = each->parentWidget()) {
        _watched.emplace_back(each); // an ancestor scrolling moves the target with it
    }
    Reposition();
}

void KeyboardFocusFrame::Reposition()
{
    if (_target == nullptr || !_target->isVisible()) {
        hide();
        return;
    }
    const QPoint origin = _target->mapTo(_window, QPoint{0, 0});
    setGeometry(QRect{origin, _target->size()}.adjusted(-3, -3, 3, 3));
    raise();
    show();
    update();
}

void KeyboardFocusFrame::paintEvent(QPaintEvent *)
{
    const auto f = Fluent::Current();
    QPainter painter{this};
    painter.setRenderHint(QPainter::Antialiasing);
    // Windows 11: a 2px stroke in the text colour, just outside the control.
    painter.setPen(QPen{f.text, 2});
    painter.setBrush(Qt::NoBrush);
    painter.drawRoundedRect(QRectF{rect()}.adjusted(1, 1, -1, -1), 7, 7);
}

} // namespace Gui::SettingsUi
