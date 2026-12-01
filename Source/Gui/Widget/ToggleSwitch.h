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

#include <QCheckBox>

class QVariantAnimation;

namespace Gui::Widget {

// A Windows 11 toggle switch: a pill track whose knob slides to the right when on, grows on hover
// and stretches while pressed. It stays a QCheckBox, so `toggled`, `isChecked` and accessibility
// work as before; it has no text of its own (set an accessible name).
class ToggleSwitch : public QCheckBox
{
public:
    explicit ToggleSwitch(QWidget *parent = nullptr);

    QSize sizeHint() const override;
    QSize minimumSizeHint() const override;

protected:
    void paintEvent(QPaintEvent *event) override;
    bool hitButton(const QPoint &pos) const override;
    void enterEvent(QEnterEvent *event) override;
    void leaveEvent(QEvent *event) override;
    void checkStateSet() override;
    void nextCheckState() override;
    void focusInEvent(QFocusEvent *event) override;

private:
    void Animate();

    QVariantAnimation *_animation;
    qreal _position{0}; // 0 off, 1 on
    bool _hovered{false};
    bool _keyboardFocus{false}; // the focus ring shows only for keyboard focus
};

} // namespace Gui::Widget
