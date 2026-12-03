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

#include <optional>

#include <QColor>
#include <QStringList>
#include <QWidget>

namespace Gui::Widget {

// An iOS-style segmented control: a rounded track with a raised thumb under the selected item.
// Labels shrink, and wrap onto a second line, to fit their segment. Clicking an item selects it
// at once and emits Activated; the owner sets the real selection back when it is confirmed.
class SegmentedControl : public QWidget
{
    Q_OBJECT

public:
    explicit SegmentedControl(QWidget *parent = nullptr);

    void SetItems(const QStringList &items);
    void SetSelected(std::optional<int> index);
    std::optional<int> Selected() const
    {
        return _selected;
    }
    void SetColors(QColor track, QColor thumb, QColor text);
    // Shown across the track instead of the segments while the control is disabled: why the
    // modes cannot be used, readable without hovering (critique F2).
    void SetPlaceholder(const QString &text);
    // Every label fits its segment at the common size, wrapping allowed (for tests).
    bool LabelsFit() const;

Q_SIGNALS:
    void Activated(int index);

protected:
    void paintEvent(QPaintEvent *event) override;
    void mousePressEvent(QMouseEvent *event) override;
    void mouseReleaseEvent(QMouseEvent *event) override;
    void mouseMoveEvent(QMouseEvent *event) override;
    void keyPressEvent(QKeyEvent *event) override;
    void leaveEvent(QEvent *event) override;

private:
    QRectF SegmentRect(int index) const;
    QRectF TextRect(int index) const;
    qreal LabelPointSize() const;
    int IndexAt(const QPointF &pos) const;

    QStringList _items;
    QString _placeholder;
    std::optional<int> _selected;
    int _pressed{-1};
    int _hovered{-1};
    QColor _track{"#EEEEEF"}, _thumb{"#FFFFFF"}, _text{"#1B1B1B"};
};

} // namespace Gui::Widget
