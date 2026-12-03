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

#include <QMenu>
#include <QWidget>

class QWidgetAction;

namespace Gui {

//
// The tray's menus, drawn like the settings window's flyouts: an icon column, the current value
// of a submenu in grey after a tab in its title ("Noise control\tNoise cancellation"), a check
// at the right of a toggle, and the chosen item of a group on a grey pill with an accent mark.
//
class TrayMenu : public QMenu
{
public:
    explicit TrayMenu(QWidget *parent = nullptr);

    // An SVG body (stroked with the text colour) drawn in the icon column for this action.
    static void SetIcon(QAction *action, const char *body, const char *viewBox = "0 0 16 16");
    // Draws the action in the accent colour (the update entry).
    static void SetAccent(QAction *action, bool accent);

protected:
    void paintEvent(QPaintEvent *event) override;
    void changeEvent(QEvent *event) override;
    void showEvent(QShowEvent *event) override;

private:
    void ApplyStyle();
    void PlaceBesideParent();
};

//
// The AirPods at the top of the tray menu: their name and their battery, or why there is none.
//
class TrayMenuHeader : public QWidget
{
public:
    explicit TrayMenuHeader(QWidget *parent = nullptr);

    // Adds a header as the menu's first item and returns its action.
    static QWidgetAction *AddTo(QMenu *menu, TrayMenuHeader *header);

    void SetTexts(const QString &name, const QString &detail, bool connected);
    QSize sizeHint() const override;

protected:
    void paintEvent(QPaintEvent *event) override;

private:
    QString _name, _detail;
    bool _connected{false};
};

} // namespace Gui
