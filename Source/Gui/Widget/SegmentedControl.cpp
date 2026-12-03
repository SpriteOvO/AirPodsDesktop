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

#include "SegmentedControl.h"

#include <QKeyEvent>
#include <QMouseEvent>
#include <QPainter>
#include <QPainterPath>

#include <algorithm>
#include <vector>

namespace Gui::Widget {

namespace {

constexpr qreal kTrackInset = 2.0;
constexpr qreal kTextPadding = 3.0;
constexpr qreal kMaxPointSize = 9.0;
constexpr qreal kMinPointSize = 6.5;

// The largest font, from kMaxPointSize down, at which `text` fits `rect` (wrapping allowed).
QFont FittingFont(QFont font, const QString &text, const QRectF &rect)
{
    for (qreal size = kMaxPointSize; size >= kMinPointSize; size -= 0.5) {
        font.setPointSizeF(size);
        const QFontMetricsF metrics{font};
        const QRectF needed = metrics.boundingRect(rect, Qt::AlignCenter | Qt::TextWordWrap, text);
        if (needed.width() <= rect.width() && needed.height() <= rect.height()) {
            return font;
        }
    }
    font.setPointSizeF(kMinPointSize);
    return font;
}

// How wide a segment wants to be for `text`: its widest unbreakable piece (words split at spaces,
// hyphens and soft hyphens; CJK characters break anywhere), and at least half the whole label,
// since a label may take two lines.
qreal NaturalWidth(const QFontMetricsF &metrics, const QString &text)
{
    qreal widest = 0;
    QString piece;
    const auto flush = [&] {
        widest = std::max(widest, metrics.horizontalAdvance(piece));
        piece.clear();
    };
    for (const QChar c : text) {
        if (c == u' ') {
            flush();
            continue;
        }
        if (c == u'-' || c == QChar{0x00AD}) {
            piece += u'-'; // the hyphen stays at the end of the line
            flush();
            continue;
        }
        piece += c;
        if (c.unicode() >= 0x2E80) {
            flush();
        }
    }
    flush();
    QString whole = text;
    whole.remove(QChar{0x00AD});
    return std::max(widest, metrics.horizontalAdvance(whole) / 2.0) + 2 * kTextPadding;
}

} // namespace

SegmentedControl::SegmentedControl(QWidget *parent) : QWidget{parent}
{
    setMouseTracking(true);
    setCursor(Qt::PointingHandCursor);
    // Reachable by Tab; the arrow keys pick the neighbouring mode (critique F18).
    setFocusPolicy(Qt::StrongFocus);
}

void SegmentedControl::SetItems(const QStringList &items)
{
    // A label breaks only between words: soft hyphens in a translation would split a mode's
    // name across lines with a hyphen ("Adap-tiven", critique F10).
    _items = items;
    for (auto &item : _items) {
        item.remove(QChar{0x00AD});
    }
    if (_selected.has_value() && *_selected >= _items.size()) {
        _selected.reset();
    }
    update();
}

void SegmentedControl::SetSelected(std::optional<int> index)
{
    if (index.has_value() && (*index < 0 || *index >= _items.size())) {
        index.reset();
    }
    if (_selected != index) {
        _selected = index;
        update();
    }
}

void SegmentedControl::SetColors(QColor track, QColor thumb, QColor text)
{
    _track = track;
    _thumb = thumb;
    _text = text;
    update();
}

QRectF SegmentedControl::SegmentRect(int index) const
{
    const QRectF inner =
        QRectF{rect()}.adjusted(kTrackInset, kTrackInset, -kTrackInset, -kTrackInset);
    if (_items.isEmpty()) {
        return inner;
    }
    // Widths in proportion to what each label needs, so a short "Off" leaves room for a long
    // "Noise cancellation" in languages with long words.
    QFont bold = font();
    bold.setWeight(QFont::DemiBold);
    bold.setPointSizeF(kMaxPointSize);
    const QFontMetricsF metrics{bold};
    std::vector<qreal> natural;
    qreal total = 0;
    for (const auto &item : _items) {
        natural.push_back(NaturalWidth(metrics, item));
        total += natural.back();
    }
    // But never a sliver: each segment keeps at least 70% of an equal share (critique F9).
    const qreal floor = total / static_cast<qreal>(_items.size()) * 0.7;
    total = 0;
    for (auto &each : natural) {
        each = std::max(each, floor);
        total += each;
    }
    qreal left = inner.left();
    for (int i = 0; i < index; ++i) {
        left += inner.width() * natural[static_cast<size_t>(i)] / total;
    }
    const qreal width = inner.width() * natural[static_cast<size_t>(index)] / total;
    return QRectF{left, inner.top(), width, inner.height()};
}

int SegmentedControl::IndexAt(const QPointF &pos) const
{
    for (int i = 0; i < _items.size(); ++i) {
        if (SegmentRect(i).contains(pos)) {
            return i;
        }
    }
    return -1;
}

QRectF SegmentedControl::TextRect(int index) const
{
    return SegmentRect(index).adjusted(kTextPadding, 1.0, -kTextPadding, -1.0);
}

qreal SegmentedControl::LabelPointSize() const
{
    // One size for every label, the largest at which all of them fit, so they read as a set.
    // Measured in the bold weight the selected label uses, so selecting one never overflows.
    qreal pointSize = kMaxPointSize;
    for (int i = 0; i < _items.size(); ++i) {
        QFont bold = font();
        bold.setWeight(QFont::DemiBold);
        pointSize = std::min(pointSize, FittingFont(bold, _items[i], TextRect(i)).pointSizeF());
    }
    return pointSize;
}

bool SegmentedControl::LabelsFit() const
{
    QFont bold = font();
    bold.setWeight(QFont::DemiBold);
    bold.setPointSizeF(LabelPointSize());
    const QFontMetricsF metrics{bold};
    for (int i = 0; i < _items.size(); ++i) {
        const QRectF rect = TextRect(i);
        const QRectF needed =
            metrics.boundingRect(rect, Qt::AlignCenter | Qt::TextWordWrap, _items[i]);
        if (needed.width() > rect.width() || needed.height() > rect.height()) {
            return false;
        }
    }
    return true;
}

void SegmentedControl::paintEvent(QPaintEvent *event)
{
    Q_UNUSED(event);

    QPainter painter{this};
    painter.setRenderHint(QPainter::Antialiasing);
    painter.setRenderHint(QPainter::TextAntialiasing);
    if (!isEnabled()) {
        painter.setOpacity(0.45); // unavailable: the tooltip says why
    }

    const QRectF track = QRectF{rect()}.adjusted(0.5, 0.5, -0.5, -0.5);
    const qreal trackRadius = std::min<qreal>(track.height() / 2.0, 10.0);
    painter.setPen(Qt::NoPen);
    painter.setBrush(_track);
    painter.drawRoundedRect(track, trackRadius, trackRadius);

    if (_selected.has_value()) {
        const QRectF thumb = SegmentRect(*_selected);
        const qreal radius = std::max<qreal>(trackRadius - kTrackInset, 2.0);
        // A faint shadow under the thumb, as on iOS.
        painter.setBrush(QColor{0, 0, 0, 28});
        painter.drawRoundedRect(thumb.translated(0, 0.75), radius, radius);
        painter.setBrush(_thumb);
        painter.drawRoundedRect(thumb, radius, radius);
    }

    const qreal pointSize = LabelPointSize();

    for (int i = 0; i < _items.size(); ++i) {
        const QRectF segment = SegmentRect(i);
        if (i != _selected && (i == _hovered || i == _pressed)) {
            QColor hover = _thumb;
            hover.setAlpha(i == _pressed ? 110 : 60);
            const qreal radius = std::max<qreal>(trackRadius - kTrackInset, 2.0);
            painter.setBrush(hover);
            painter.drawRoundedRect(segment, radius, radius);
        }
        const QRectF textRect = TextRect(i);
        QFont font = this->font();
        font.setPointSizeF(pointSize);
        font.setWeight(i == _selected ? QFont::DemiBold : QFont::Normal);
        painter.setFont(font);
        painter.setPen(_text);
        painter.drawText(textRect, Qt::AlignCenter | Qt::TextWordWrap, _items[i]);
    }
}

void SegmentedControl::mousePressEvent(QMouseEvent *event)
{
    if (event->button() == Qt::LeftButton) {
        _pressed = IndexAt(event->position());
        update();
    }
}

void SegmentedControl::mouseReleaseEvent(QMouseEvent *event)
{
    if (event->button() != Qt::LeftButton) {
        return;
    }
    const int index = IndexAt(event->position());
    const bool activate = index >= 0 && index == _pressed;
    _pressed = -1;
    if (activate) {
        SetSelected(index);
        emit Activated(index);
    }
    update();
}

void SegmentedControl::keyPressEvent(QKeyEvent *event)
{
    const int step = event->key() == Qt::Key_Right || event->key() == Qt::Key_Down ? 1
                     : event->key() == Qt::Key_Left || event->key() == Qt::Key_Up  ? -1
                                                                                   : 0;
    if (step == 0 || _items.isEmpty()) {
        QWidget::keyPressEvent(event);
        return;
    }
    const int count = static_cast<int>(_items.size());
    const int index = ((_selected.value_or(step > 0 ? -1 : 0) + step) % count + count) % count;
    SetSelected(index);
    emit Activated(index);
}

void SegmentedControl::mouseMoveEvent(QMouseEvent *event)
{
    const int index = IndexAt(event->position());
    if (index != _hovered) {
        _hovered = index;
        update();
    }
}

void SegmentedControl::leaveEvent(QEvent *event)
{
    Q_UNUSED(event);
    _hovered = -1;
    _pressed = -1;
    update();
}

} // namespace Gui::Widget
