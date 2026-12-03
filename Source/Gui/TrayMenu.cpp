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

#include "TrayMenu.h"

#include <algorithm>
#include <QActionGroup>
#include <QEvent>
#include <QPainter>
#include <QShowEvent>
#include <QWidgetAction>

#include "SettingsUi.h"
#include "Theme.h"

namespace Gui {

using namespace SettingsUi;

namespace {

constexpr int kMargin = 3; // transparent room around the surface
constexpr int kIconColumn = 40;
constexpr int kSubmenuGap = 4; // between a menu's surface and its submenu's

QFont Sized(const QFont &base, qreal pixels, int weight = -1)
{
    QFont font = base;
    font.setPixelSize(qRound(pixels));
    if (weight >= 0) {
        font.setWeight(static_cast<QFont::Weight>(weight));
    }
    return font;
}

bool HasIcon(const QAction *action)
{
    return !action->property("apdIcon").toString().isEmpty();
}

} // namespace

//////////////////////////////////////////////////
// Menu
//

TrayMenu::TrayMenu(QWidget *parent) : QMenu{parent}
{
    Theme::ConfigurePopupSurface(this);
    ApplyStyle();
    connect(&Theme::Manager::Instance(), &Theme::Manager::Changed, this, &TrayMenu::ApplyStyle);
}

void TrayMenu::SetIcon(QAction *action, const char *body, const char *viewBox)
{
    action->setProperty("apdIcon", QString::fromUtf8(body));
    action->setProperty("apdIconViewBox", QString::fromLatin1(viewBox));
}

void TrayMenu::SetAccent(QAction *action, bool accent)
{
    action->setProperty("apdAccent", accent);
}

void TrayMenu::ApplyStyle()
{
    // Only the items' sizes come from here; paintEvent() draws them.
    setStyleSheet(QStringLiteral(R"(
QMenu {
    background: transparent; border: none; padding: %1px;
    font-family: %2; font-size: 14px; font-weight: 400;
}
QMenu::item { height: 32px; padding: 0 48px 0 %3px; border-radius: 4px; background: transparent; }
QMenu::separator { height: 9px; margin: 0; background: transparent; }
QMenu::indicator { width: 0; height: 0; }
)")
                      .arg(kMargin + 4)
                      .arg(Theme::SystemUiFontCss())
                      .arg(kIconColumn));
    update();
}

void TrayMenu::changeEvent(QEvent *event)
{
    if (event->type() == QEvent::LanguageChange) {
        ApplyStyle(); // the CJK UI font follows the language
    }
    QMenu::changeEvent(event);
}

void TrayMenu::showEvent(QShowEvent *event)
{
    QMenu::showEvent(event);
    PlaceBesideParent();
    // QMenu sets its position again after showing; place it once more after that.
    QMetaObject::invokeMethod(this, [this] { PlaceBesideParent(); }, Qt::QueuedConnection);
}

void TrayMenu::PlaceBesideParent()
{
    // Qt places a submenu against its parent's widget, padding and all, so the two surfaces
    // touched. Find the open menu this one hangs off and leave a gap between the surfaces, on
    // whichever side Qt opened it.
    if (!isVisible()) {
        return;
    }
    // The menu this one was added to: an open one first, else any (its geometry still holds).
    QMenu *parentMenu = nullptr;
    for (QObject *object : menuAction()->associatedObjects()) {
        auto *menu = qobject_cast<QMenu *>(object);
        if (menu != nullptr && menu != this && (parentMenu == nullptr || menu->isVisible())) {
            parentMenu = menu;
        }
    }
    if (parentMenu == nullptr) {
        return; // the top-level menu
    }
    const QRect outer = parentMenu->geometry();
    const int parentLeft = outer.left() + kMargin, parentRight = outer.right() - kMargin;
    const bool toTheRight = geometry().center().x() > outer.center().x();
    const int target = toTheRight ? parentRight + 1 + kSubmenuGap - kMargin
                                  : parentLeft - kSubmenuGap - (width() - kMargin);
    if (target != x()) {
        move(target, y());
    }
}

void TrayMenu::paintEvent(QPaintEvent *)
{
    const auto f = Fluent::Current();
    QPainter painter{this};
    painter.setCompositionMode(QPainter::CompositionMode_Source);
    painter.fillRect(rect(), Qt::transparent);
    painter.setCompositionMode(QPainter::CompositionMode_SourceOver);
    painter.setRenderHint(QPainter::Antialiasing);

    const QRectF surface = QRectF{rect()}.adjusted(kMargin, kMargin, -kMargin, -kMargin);
    painter.setPen(QPen{f.flyoutBorder, 1});
    painter.setBrush(f.flyout);
    painter.drawRoundedRect(surface.adjusted(0.5, 0.5, -0.5, -0.5), 8, 8);

    const auto items = actions();
    const bool iconColumn = std::any_of(items.cbegin(), items.cend(), HasIcon);
    const QFont regular = Sized(font(), 14), strong = Sized(font(), 14, QFont::DemiBold);
    const QFont hintFont = Sized(font(), 12);
    const QFontMetricsF hintMetrics{hintFont};

    for (QAction *action : items) {
        if (!action->isVisible()) {
            continue;
        }
        const QRectF item = actionGeometry(action);
        if (item.isEmpty()) {
            continue;
        }
        if (auto *widgetAction = qobject_cast<QWidgetAction *>(action);
            widgetAction != nullptr && widgetAction->defaultWidget() != nullptr)
        {
            continue; // the header draws itself
        }
        if (action->isSeparator()) {
            painter.fillRect(
                QRectF{surface.left() + 1, std::floor(item.center().y()), surface.width() - 2, 1},
                f.divider);
            continue;
        }

        const bool enabled = action->isEnabled();
        const bool active = action == activeAction() && enabled;
        const bool exclusive = action->actionGroup() != nullptr &&
                               action->actionGroup()->isExclusive() && action->isCheckable();
        const bool chosen = exclusive && action->isChecked();
        const bool accent = action->property("apdAccent").toBool();

        QColor fill = Qt::transparent;
        if (chosen) {
            fill = active ? f.flyoutSelectedHover : f.flyoutSelected;
        }
        else if (active) {
            fill = f.flyoutHover;
        }
        painter.setPen(Qt::NoPen);
        painter.setBrush(fill);
        // A 2px seam between rows, so neighbouring highlights never touch.
        painter.drawRoundedRect(item.adjusted(0, 1, 0, -1), 4, 4);
        if (chosen) {
            painter.setBrush(f.accent);
            painter.drawRoundedRect(QRectF{item.left(), item.center().y() - 8, 3, 16}, 1.5, 1.5);
        }

        const QColor text = !enabled ? f.textTertiary : (accent ? f.accent : f.text);
        if (HasIcon(action)) {
            const QColor iconColor =
                !enabled ? f.textTertiary
                         : (accent ? f.accent : (exclusive && !chosen ? f.textSecondary : f.text));
            const auto viewBox = action->property("apdIconViewBox").toString();
            PaintSvg(
                painter, QRectF{item.left() + 12, item.center().y() - 8, 16, 16},
                action->property("apdIcon").toString(), viewBox, iconColor,
                viewBox == QStringLiteral("0 0 20 20") ? 1.4 : 1.3);
        }

        qreal right = item.right() - 12;
        if (accent) {
            // The update entry's dot, as on the tray icon.
            painter.setPen(Qt::NoPen);
            painter.setBrush(f.accent);
            painter.drawEllipse(QPointF{right - 3, item.center().y()}, 3, 3);
            right -= 14;
        }
        if (action->menu() != nullptr) {
            PaintSvg(
                painter, QRectF{right - 10, item.center().y() - 5, 10, 10}, Icons::kChevron,
                QStringLiteral("0 0 12 12"), f.textSecondary, 1.3);
            right -= 18;
        }
        else if (action->isCheckable() && !exclusive && action->isChecked()) {
            PaintSvg(
                painter, QRectF{right - 14, item.center().y() - 7, 14, 14}, Icons::kDone,
                QStringLiteral("0 0 16 16"), enabled ? f.accent : f.textTertiary, 1.6);
            right -= 22;
        }

        const QString full = action->text();
        const auto tab = full.indexOf(QLatin1Char('\t'));
        QString label = (tab >= 0 ? full.left(tab) : full);
        label.remove(QLatin1Char('&'));
        if (tab >= 0) {
            const QString hint = full.mid(tab + 1);
            const qreal width = std::min(hintMetrics.horizontalAdvance(hint), item.width() / 2);
            painter.setFont(hintFont);
            painter.setPen(enabled ? f.textSecondary : f.textTertiary);
            painter.drawText(
                QRectF{right - width, item.top(), width, item.height()},
                Qt::AlignVCenter | Qt::AlignRight | Qt::TextDontClip,
                hintMetrics.elidedText(hint, Qt::ElideRight, width));
            right -= width + 12;
        }

        const QFont &labelFont = chosen || accent ? strong : regular;
        const qreal left = item.left() + (iconColumn ? kIconColumn : 12);
        painter.setFont(labelFont);
        painter.setPen(text);
        painter.drawText(
            QRectF{left, item.top(), std::max(0.0, right - left), item.height()},
            Qt::AlignVCenter | Qt::AlignLeft | Qt::TextDontClip,
            QFontMetricsF{labelFont}.elidedText(label, Qt::ElideRight, right - left));
    }
}

//////////////////////////////////////////////////
// Header
//

TrayMenuHeader::TrayMenuHeader(QWidget *parent) : QWidget{parent}
{
    setAttribute(Qt::WA_TransparentForMouseEvents);
    setFixedHeight(60);
}

QWidgetAction *TrayMenuHeader::AddTo(QMenu *menu, TrayMenuHeader *header)
{
    auto *action = new QWidgetAction{menu};
    action->setDefaultWidget(header);
    action->setEnabled(false);
    menu->addAction(action);
    return action;
}

void TrayMenuHeader::SetTexts(const QString &name, const QString &detail, bool connected)
{
    _name = name;
    _detail = detail;
    _connected = connected;
    updateGeometry();
    update();
}

QSize TrayMenuHeader::sizeHint() const
{
    const QFont base = parentWidget() != nullptr ? parentWidget()->font() : font();
    const qreal name = QFontMetricsF{Sized(base, 14, QFont::DemiBold)}.horizontalAdvance(_name);
    const qreal detail = QFontMetricsF{Sized(base, 12)}.horizontalAdvance(_detail);
    return QSize{static_cast<int>(std::ceil(12 + 28 + 12 + std::max(name, detail) + 16)), 60};
}

void TrayMenuHeader::paintEvent(QPaintEvent *)
{
    const auto f = Fluent::Current();
    QPainter painter{this};
    painter.setRenderHint(QPainter::Antialiasing);
    const QFont base = parentWidget() != nullptr ? parentWidget()->font() : font();
    PaintSvg(
        painter, QRectF{12, (height() - 24) / 2.0, 28, 24}, Icons::kAirPods,
        QStringLiteral("0 0 40 34"), _connected ? f.textTertiary : f.textTertiary.lighter(125), 1.5,
        f.flyout);
    const qreal left = 12 + 28 + 12, width = this->width() - left - 12;
    const QFont nameFont = Sized(base, 14, QFont::DemiBold), detailFont = Sized(base, 12);
    painter.setFont(nameFont);
    painter.setPen(f.text);
    painter.drawText(
        QRectF{left, 10, width, 20}, Qt::AlignLeft | Qt::AlignVCenter | Qt::TextDontClip,
        QFontMetricsF{nameFont}.elidedText(_name, Qt::ElideRight, width));
    painter.setFont(detailFont);
    painter.setPen(f.textSecondary);
    painter.drawText(
        QRectF{left, 31, width, 18}, Qt::AlignLeft | Qt::AlignVCenter | Qt::TextDontClip,
        QFontMetricsF{detailFont}.elidedText(_detail, Qt::ElideRight, width));
}

} // namespace Gui
