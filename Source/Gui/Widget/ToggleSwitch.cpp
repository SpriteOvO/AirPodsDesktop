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

#include "ToggleSwitch.h"

#include <QEnterEvent>
#include <QFocusEvent>
#include <QPainter>
#include <QVariantAnimation>

#include "../Theme.h"

namespace Gui::Widget {

namespace {

constexpr qreal kTrackWidth = 40;
constexpr qreal kTrackHeight = 20;
constexpr qreal kInset = 4; // knob to track edge
constexpr int kMinimumHeight = 32;

} // namespace

ToggleSwitch::ToggleSwitch(QWidget *parent)
    : QCheckBox{parent}, _animation{new QVariantAnimation{this}}
{
    setCursor(Qt::PointingHandCursor);
    setAttribute(Qt::WA_Hover);
    _animation->setDuration(180);
    _animation->setEasingCurve(QEasingCurve::OutCubic);
    connect(_animation, &QVariantAnimation::valueChanged, this, [this](const QVariant &value) {
        _position = value.toReal();
        update();
    });
    setMinimumSize(minimumSizeHint());
}

QSize ToggleSwitch::sizeHint() const
{
    return QSize{static_cast<int>(kTrackWidth) + 4, kMinimumHeight};
}

QSize ToggleSwitch::minimumSizeHint() const
{
    return sizeHint();
}

bool ToggleSwitch::hitButton(const QPoint &pos) const
{
    return rect().contains(pos);
}

void ToggleSwitch::enterEvent(QEnterEvent *event)
{
    _hovered = true;
    update();
    QCheckBox::enterEvent(event);
}

void ToggleSwitch::leaveEvent(QEvent *event)
{
    _hovered = false;
    update();
    QCheckBox::leaveEvent(event);
}

void ToggleSwitch::checkStateSet()
{
    QCheckBox::checkStateSet();
    // Set from code (settings loaded): jump, unless the switch is on screen.
    if (isVisible()) {
        Animate();
    }
    else {
        _animation->stop();
        _position = isChecked() ? 1 : 0;
    }
}

void ToggleSwitch::nextCheckState()
{
    QCheckBox::nextCheckState();
    Animate();
}

void ToggleSwitch::focusInEvent(QFocusEvent *event)
{
    _keyboardFocus =
        event->reason() == Qt::TabFocusReason || event->reason() == Qt::BacktabFocusReason;
    QCheckBox::focusInEvent(event);
}

void ToggleSwitch::Animate()
{
    _animation->stop();
    _animation->setStartValue(_position);
    _animation->setEndValue(isChecked() ? 1.0 : 0.0);
    _animation->start();
}

void ToggleSwitch::paintEvent(QPaintEvent *)
{
    const auto &colors = Theme::Manager::Instance().Colors();
    QPainter painter{this};
    painter.setRenderHint(QPainter::Antialiasing);

    const QRectF track{
        width() - kTrackWidth - 2, (height() - kTrackHeight) / 2.0, kTrackWidth, kTrackHeight};
    const bool on = isChecked();
    const bool enabled = isEnabled();
    const bool pressed = isDown();
    const bool hovered = _hovered && enabled;

    if (hasFocus() && _keyboardFocus && enabled) {
        painter.setPen(QPen{colors.accent, 2});
        painter.setBrush(Qt::NoBrush);
        painter.drawRoundedRect(
            track.adjusted(-3, -3, 3, 3), kTrackHeight / 2 + 3, kTrackHeight / 2 + 3);
    }

    QColor fill, border, knob;
    if (!enabled) {
        fill = on ? colors.accentDisabled : Qt::transparent;
        border = on ? colors.accentDisabled : colors.textDisabled;
        knob = on ? colors.accentText : colors.textDisabled;
    }
    else if (on) {
        fill = pressed ? colors.accentPressed : (hovered ? colors.accentHover : colors.accent);
        border = fill;
        knob = colors.accentText;
    }
    else {
        fill =
            pressed ? colors.controlPressed : (hovered ? colors.controlHover : colors.controlFill);
        border = colors.textSecondary;
        knob = colors.textSecondary;
    }
    painter.setPen(QPen{border, 1});
    painter.setBrush(fill);
    painter.drawRoundedRect(
        track.adjusted(0.5, 0.5, -0.5, -0.5), kTrackHeight / 2 - 0.5, kTrackHeight / 2 - 0.5);

    // The knob grows on hover and stretches toward the far side while pressed (Windows 11).
    const qreal size = hovered || pressed ? 14 : 12;
    const qreal stretch = pressed ? 5 : 0;
    const qreal width = size + stretch;
    const qreal left = track.left() + kInset - (size - 12) / 2;
    const qreal right = track.right() - kInset + (size - 12) / 2 - width;
    const qreal x = left + (right - left) * _position;
    const QRectF knobRect{x, track.center().y() - size / 2, width, size};
    painter.setPen(Qt::NoPen);
    painter.setBrush(knob);
    painter.drawRoundedRect(knobRect, size / 2, size / 2);
}

} // namespace Gui::Widget
