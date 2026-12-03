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
#include <vector>

#include <QAbstractButton>
#include <QCheckBox>
#include <QColor>
#include <QElapsedTimer>
#include <QFrame>
#include <QPointer>
#include <QPushButton>
#include <QScrollBar>
#include <QSlider>
#include <QStringList>

#include "../Core/AirPods.h"

class QAbstractScrollArea;
class QComboBox;
class QTimer;
class QLabel;
class QVariantAnimation;
class QAbstractAnimation;

//
// The building blocks of the settings window, drawn after the Windows 11 Settings prototype
// (the "AirPodsDesktop 設定重構" design canvas): its colours, 14px type, 6px cards, switches with
// their state beside them, sliders with ticks and a value bubble, and flyout dropdowns.
//
namespace Gui::SettingsUi {

// The prototype's colour tokens. Light mode is the prototype's own; dark mode follows Windows 11
// dark Settings. The accent is the system's (AccentDark1 in light mode, as Windows uses).
struct Fluent {
    bool dark{false};

    QColor window, card, cardBorder, divider;
    QColor text, textSecondary, textTertiary;
    QColor rowHover, rowPressed, footer, chip, chipBorder;

    QColor accent, accentHover, accentPressed, accentBorderBottom, onAccent;

    QColor buttonFill, buttonHover, buttonPressed, buttonBorder, buttonBorderBottom;
    QColor buttonPressedText, buttonBusy;
    QColor danger, dangerHoverFill, dangerPressedFill, dangerHoverBorder, dangerHoverBorderBottom;

    QColor switchOffBorder, switchOffBorderHover, switchOffFill, switchOffFillHover;
    QColor switchOffKnob, switchOnKnob;

    QColor sliderRail, sliderTick, sliderTickOnFill, sliderThumb;

    QColor comboFill, comboHover, comboPressed;
    QColor flyout, flyoutBorder, flyoutSelected, flyoutHover, flyoutSelectedHover;

    QColor segmentTrack, segmentThumb, segmentDotHover;
    QColor batteryTrack, success, critical;
    // An InfoBar of severity "caution": why the AirPods' own settings are unavailable.
    QColor cautionFill, cautionBorder;

    QColor captionHover, closeHover, windowBorder;

    static Fluent Current();
};

// The window's own stylesheet: labels, cards, dropdowns and scroll bars in the tokens above.
QString StyleSheet(const Fluent &fluent);

namespace Icons {
extern const char *const kPress, *const kListening, *const kAccessibility, *const kPlayback;
extern const char *const kBattery, *const kConnection, *const kGeneral, *const kAbout;
extern const char *const kChevron, *const kBack, *const kCheck, *const kAirPods, *const kBolt;
extern const char *const kFolder, *const kRestore, *const kUnlink, *const kUpdate, *const kDone;
extern const char *const kArrow, *const kLoop, *const kSpeaker, *const kSpeakerLoud;
extern const char *const kEarbuds;
extern const std::array<const char *, 4> kModes; // Core::Aap::ListeningMode order, 20 x 20
extern const std::array<const char *, 3> kParts; // left pod, right pod, case
} // namespace Icons

void PaintSvg(
    QPainter &painter, const QRectF &rect, const QString &body, const QString &viewBox,
    const QColor &color, qreal strokeWidth, const QColor &fill = Qt::transparent);
QPixmap SvgPixmap(
    const QString &body, const QString &viewBox, const QColor &color, qreal strokeWidth,
    const QSize &size, qreal dpr);

// A rounded card: the prototype's #FDFDFD surface with a 1px border and 6px corners.
QFrame *MakeCard(QWidget *parent);
// The 1px rule between two rows of a card.
QFrame *MakeDivider(QWidget *parent);
QLabel *MakeLabel(const char *cssClass, QWidget *parent, const QString &objectName = {});

// Gives a combo box the prototype's flyout: below the box, a little wider, with a soft shadow
// and an accent pill beside the chosen option.
void MakeDropdown(QComboBox *comboBox, int minimumWidth);
// Widens a dropdown to its longest item, after its texts change.
void FitDropdown(QComboBox *comboBox);

// Rows clip their hover colour to their card's corners; the first and last rows say so.
enum class RowEdge { None = 0, Top = 1, Bottom = 2, Both = 3 };
void PaintRowFill(QPainter &painter, const QRect &rect, RowEdge edge, const QColor &color);

//
// The custom title bar: back (on a category), the app's icon and name, minimize and close.
//
class TitleBar : public QWidget
{
    Q_OBJECT

public:
    explicit TitleBar(QWidget *parent);

    void SetBackVisible(bool visible);
    void SetMinimizeVisible(bool visible);
    // Without the app's icon the title is a quieter grey (the update dialog).
    void SetIconVisible(bool visible);
    void SetTexts(
        const QString &title, const QString &back, const QString &minimize, const QString &close);
    // Whether a window-relative point should drag the window (it is not on a button).
    bool IsDragArea(const QPoint &pos) const;

    QPushButton *BackButton() const;

Q_SIGNALS:
    void BackClicked();
    void MinimizeClicked();
    void CloseClicked();

protected:
    void paintEvent(QPaintEvent *event) override;

private:
    class CaptionButton;

    CaptionButton *_back, *_minimize, *_close;
    QString _title;
    bool _iconVisible{true};
};

//
// Hands a frameless window back to Windows' own frame, so Windows draws its shadow and rounded
// corners and offers snapping, while the TitleBar stays its caption. Call TakeOver() from
// showEvent() and pass nativeEvent() to NativeEvent().
//
class FramelessFrame
{
public:
    FramelessFrame(QWidget *window, TitleBar *titleBar, bool resizable);

    void TakeOver();
    bool IsTakenOver() const;
    // Windows 11 draws the window's 1px border in this colour.
    void SetBorderColor(const QColor &color);
    bool NativeEvent(const QByteArray &eventType, void *message, qintptr *result);

private:
    QWidget *_window;
    TitleBar *_titleBar;
    bool _resizable;
    bool _framed{false};
    QColor _border;
};

//
// A home-page entry: icon, title, a summary of its settings and a chevron that nudges on hover.
//
class NavRow : public QAbstractButton
{
public:
    NavRow(const char *icon, QWidget *parent);

    void SetSummary(const QString &summary);
    void SetEdge(RowEdge edge);
    QSize sizeHint() const override;

protected:
    void paintEvent(QPaintEvent *event) override;

private:
    const char *_icon;
    QString _summary;
    RowEdge _edge{RowEdge::None};
};

//
// A listening mode to cycle through: icon, name and hint, and a check mark that draws itself in.
//
class CheckRow : public QAbstractButton
{
public:
    CheckRow(const char *icon, QWidget *parent);

    void SetHint(const QString &hint);
    void SetLocked(bool locked); // the last two picks: shown with a "not allowed" cursor
    void SetEdge(RowEdge edge);
    QSize sizeHint() const override;

protected:
    void paintEvent(QPaintEvent *event) override;
    void checkStateSet() override;
    void nextCheckState() override;

private:
    void Animate();

    const char *_icon;
    QString _hint;
    RowEdge _edge{RowEdge::None};
    bool _locked{false};
    qreal _tick{0};
    QVariantAnimation *_animation;
};

//
// The cycle under the press-and-hold modes: "When held:" and the picks as chips joined by
// arrows, a loop mark, and a warning when the user tried to drop below two.
//
class CycleFooter : public QWidget
{
public:
    explicit CycleFooter(QWidget *parent);

    // `note` ends the chain in red when `warning`, in grey otherwise ("Sending…").
    void SetContent(
        const QString &prefix, const QStringList &modes, const QString &note, bool warning = true);
    bool hasHeightForWidth() const override;
    int heightForWidth(int width) const override;
    QSize sizeHint() const override;

protected:
    void paintEvent(QPaintEvent *event) override;
    void resizeEvent(QResizeEvent *event) override;

private:
    // The card's layout above the scroll page does not ask for height-for-width, so the footer
    // holds the height its wrapped chips need itself; otherwise the last line was clipped.
    void HoldWrappedHeight();

    struct Item {
        QRectF rect;
        int kind; // 0 text, 1 chip, 2 arrow, 3 loop, 4 warning
        QString text;
    };
    std::vector<Item> Layout(int width) const;

    QString _prefix, _warning;
    QStringList _modes;
    bool _noteIsWarning{true};
};

//
// The AirPods and their batteries at the top of the home page.
//
class DeviceCard : public QFrame
{
public:
    explicit DeviceCard(QWidget *parent);

    void SetState(const std::optional<Core::AirPods::State> &state);
    void SetBoundName(QString name);
    void SetTexts(QString left, QString right, QString caseName, QString disconnected);
    // Added to a low battery's label, so low is not told by colour alone.
    void SetLowText(QString low);

protected:
    void paintEvent(QPaintEvent *event) override;
    void resizeEvent(QResizeEvent *event) override;

private:
    void Relayout();

    std::optional<Core::AirPods::State> _state;
    std::array<QString, 3> _names;
    QString _disconnected, _boundName, _low;
};

//
// Noise control: four equal segments, each an icon in a circle over its name, under a white
// thumb that springs to the chosen one.
//
class NoiseControl : public QWidget
{
    Q_OBJECT

public:
    explicit NoiseControl(QWidget *parent);

    void SetItems(const QStringList &items);
    void SetSelected(std::optional<int> index);
    QSize sizeHint() const override;
    // A label that does not fit its segment wraps to a second line at a word boundary instead
    // of being cut ("Noise cancel…"); the control grows by that line.
    bool hasHeightForWidth() const override
    {
        return true;
    }
    int heightForWidth(int width) const override;

Q_SIGNALS:
    void Activated(int index);

protected:
    void paintEvent(QPaintEvent *event) override;
    void mouseMoveEvent(QMouseEvent *event) override;
    void mousePressEvent(QMouseEvent *event) override;
    void leaveEvent(QEvent *event) override;
    void keyPressEvent(QKeyEvent *event) override;

private:
    int IndexAt(const QPoint &pos) const;
    QRectF SegmentRect(int index) const;
    QFont LabelFont(bool active) const;
    int LabelLines(qreal segmentWidth) const; // 1 or 2

    QStringList _items;
    std::optional<int> _selected;
    int _hovered{-1};
    qreal _thumb{0}; // segment position of the thumb
    QVariantAnimation *_animation;
};

//
// A Windows 11 toggle switch with its state ("On"/"Off") written to its left. It stays a
// QCheckBox, so `toggled`, `isChecked` and accessibility work as for any check box.
//
class Toggle : public QCheckBox
{
public:
    explicit Toggle(QWidget *parent = nullptr);

    void SetStateTexts(const QString &on, const QString &off);
    QSize sizeHint() const override;
    QSize minimumSizeHint() const override;

protected:
    void paintEvent(QPaintEvent *event) override;
    bool hitButton(const QPoint &pos) const override;
    void enterEvent(QEnterEvent *event) override;
    void leaveEvent(QEvent *event) override;
    void checkStateSet() override;
    void nextCheckState() override;

private:
    void Animate();
    QRectF TrackRect() const;

    QString _on, _off;
    QVariantAnimation *_animation;
    qreal _position{0};
    bool _hovered{false};
};

//
// A Windows 11 slider: rail, accent fill, a dot for every step, and a white thumb whose accent
// centre grows on hover; a bubble shows the value while it is hovered, dragged or focused.
//
class Slider : public QSlider
{
public:
    explicit Slider(QWidget *parent = nullptr);

    // Steps drawn as ticks and snapped to; 0 for a continuous slider.
    void SetStep(int step);
    void SetFormatter(std::function<QString(int)> formatter);
    QSize sizeHint() const override;
    QSize minimumSizeHint() const override;

protected:
    void paintEvent(QPaintEvent *event) override;
    void mousePressEvent(QMouseEvent *event) override;
    void mouseMoveEvent(QMouseEvent *event) override;
    void mouseReleaseEvent(QMouseEvent *event) override;
    void enterEvent(QEnterEvent *event) override;
    void leaveEvent(QEvent *event) override;
    void focusInEvent(QFocusEvent *event) override;
    void focusOutEvent(QFocusEvent *event) override;
    void hideEvent(QHideEvent *event) override;

private:
    int ValueAt(qreal x) const;
    qreal Fraction() const;
    void UpdateBubble();

    int _step{0};
    std::function<QString(int)> _formatter;
    bool _hovered{false}, _pressed{false};
    QWidget *_bubble{nullptr};
};

//
// A Windows 11 button: standard, danger (red text), accent (filled) or busy, with an optional
// icon before its text. It shrinks a little while pressed.
//
class Button : public QPushButton
{
public:
    enum class Kind { Standard, Danger, Accent, Busy };

    explicit Button(QWidget *parent = nullptr);

    void SetKind(Kind kind);
    void SetIcon(const char *body, qreal rotation = 0);
    void SetIconRotation(qreal rotation);
    void SetIconColor(std::optional<QColor> color);
    QSize sizeHint() const override;
    QSize minimumSizeHint() const override;

protected:
    void paintEvent(QPaintEvent *event) override;
    void enterEvent(QEnterEvent *event) override;
    void leaveEvent(QEvent *event) override;

private:
    Kind _kind{Kind::Standard};
    const char *_icon{nullptr};
    qreal _rotation{0};
    std::optional<QColor> _iconColor;
    bool _hovered{false};
};

//
// A Windows 11 scroll bar. While the pointer is over its area, or for a moment after the area
// scrolls, it shows as a thin line; under the pointer it widens into a thumb on a rail with step
// arrows. A page that fits shows nothing.
//
class ScrollBar : public QScrollBar
{
public:
    static constexpr int kWidth = 12;

    explicit ScrollBar(QWidget *parent = nullptr);

    // Makes a bar the area's vertical one, revealed while the pointer is over the area.
    static ScrollBar *Attach(QAbstractScrollArea *area);

    QSize sizeHint() const override;
    QSize minimumSizeHint() const override;

protected:
    bool eventFilter(QObject *watched, QEvent *event) override;
    void paintEvent(QPaintEvent *event) override;
    void mousePressEvent(QMouseEvent *event) override;
    void mouseMoveEvent(QMouseEvent *event) override;
    void mouseReleaseEvent(QMouseEvent *event) override;
    void enterEvent(QEnterEvent *event) override;
    void leaveEvent(QEvent *event) override;
    void contextMenuEvent(QContextMenuEvent *event) override;
    void sliderChange(SliderChange change) override;

private:
    enum class Part { None, SubLine, AddLine, SubPage, AddPage, Thumb };

    QRectF Groove() const;
    QRectF Thumb() const; // full width; the painter narrows it
    Part PartAt(const QPointF &point) const;
    void Refresh();

    QVariantAnimation *_opacity, *_expand;
    QTimer *_idle, *_collapse;
    bool _areaHovered{false}, _hovered{false};
    Part _hoverPart{Part::None}, _pressPart{Part::None};
    QPointF _pressPoint;
    qreal _dragOffset{0};
};

//
// The home page and the open category side by side; a category slides in from the right while
// the home page slides out, and the content arriving fades up into place.
//
class SlideView : public QWidget
{
public:
    SlideView(QWidget *home, QWidget *page, QWidget *parent);

    bool ShowsPage() const;
    void Slide(bool toPage, bool animated);

protected:
    void resizeEvent(QResizeEvent *event) override;

private:
    class Stage;

    void Place();
    void Finish();

    static constexpr qreal kDuration = 370; // ms

    QWidget *_home, *_page;
    Stage *_stage;
    bool _showsPage{false};
    QTimer *_ticker;
    QElapsedTimer _clock;
};

//
// The Fluent focus stroke, drawn only when focus moved by keyboard: a mouse click shows no
// frame (the window looks as it did), Tab and the arrow keys show where focus is (critique F17).
// One per window; it follows the focused widget through scrolling and resizing.
//
class KeyboardFocusFrame : public QWidget
{
public:
    static KeyboardFocusFrame *Attach(QWidget *window);

protected:
    void paintEvent(QPaintEvent *event) override;
    bool eventFilter(QObject *watched, QEvent *event) override;

private:
    explicit KeyboardFocusFrame(QWidget *window);
    void Follow(QWidget *target);
    void Reposition();

    QWidget *_window;
    QPointer<QWidget> _target;
    std::vector<QPointer<QWidget>> _watched;
    bool _keyboard{false};
};

} // namespace Gui::SettingsUi
