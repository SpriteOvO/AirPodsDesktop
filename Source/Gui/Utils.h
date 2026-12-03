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

#include <functional>

#include <QApplication>
#include <QDialog>
#include <QKeyEvent>
#include <QTextDocument>
#include <QTimer>
#include <QWidget>

#include "../Utils.h"

namespace Utils::Qt {

#define UTILS_QT_DISABLE_ESC_QUIT(base_name)                                                       \
    inline void keyPressEvent(QKeyEvent *event) override                                           \
    {                                                                                              \
        if (event->key() == Qt::Key_Escape) {                                                      \
            event->accept();                                                                       \
        }                                                                                          \
        else {                                                                                     \
            base_name::keyPressEvent(event);                                                       \
        }                                                                                          \
    }

#define UTILS_QT_REGISTER_LANGUAGECHANGE(base_name, callback)                                      \
    inline void changeEvent(QEvent *event) override                                                \
    {                                                                                              \
        if (event->type() == QEvent::LanguageChange) {                                             \
            callback();                                                                            \
        }                                                                                          \
        base_name::changeEvent(event);                                                             \
    }

inline void SetPaletteColor(QWidget *widget, QPalette::ColorRole colorRole, const QColor &color)
{
    auto palette = widget->palette();
    palette.setColor(colorRole, color);
    widget->setPalette(palette);
}

inline QColor InvertColor(const QColor &color)
{
    QColor result;
    result.setRgb(255 - color.red(), 255 - color.green(), 255 - color.blue());
    return result;
}

inline void Dispatch(std::function<void()> callback)
{
    QTimer *timer = new QTimer;
    timer->moveToThread(qApp->thread());
    timer->setSingleShot(true);
    QObject::connect(timer, &QTimer::timeout, [timer, callback = std::move(callback)]() {
        callback();
        timer->deleteLater();
    });
    QMetaObject::invokeMethod(timer, "start", ::Qt::QueuedConnection, Q_ARG(int, 0));
}

// Qt 6's `QGuiApplication::quit()` first sends a close event to every visible top-level window and
// cancels the quit if any of them ignores it. `MainWindow::closeEvent` always ignores it (closing
// only hides the popup), so `quit()` did nothing while the popup was shown. `exit()` leaves the
// event loop unconditionally; `aboutToQuit` is still emitted.
inline void QuitApplicationSafely()
{
    QMetaObject::invokeMethod(qApp, [] { QCoreApplication::exit(0); }, ::Qt::QueuedConnection);
}

// Tooltip text for a string the app does not control (a device's name, for example). Qt shows a
// tooltip as rich text whenever the string looks like markup, so a name such as `<img src=...>`
// would be laid out and its resources loaded. Markup-looking text is escaped and wrapped so it
// is still rich text, but renders as the literal characters.
inline QString PlainToolTip(const QString &text)
{
    return ::Qt::mightBeRichText(text) ? "<qt>" + text.toHtmlEscaped() + "</qt>" : text;
}

} // namespace Utils::Qt
