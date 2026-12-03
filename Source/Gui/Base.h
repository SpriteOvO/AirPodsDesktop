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

#include <QObject>
#include <QString>

#include "../Assert.h"

namespace Gui {

enum class Status { Updating, Available, Unavailable, Disconnected, Bind, Unbind };

inline QString DisplayableStatus(const Gui::Status &value)
{
    switch (value) {
    case Gui::Status::Updating:
    case Gui::Status::Available:
    case Gui::Status::Bind:
        APD_ASSERT(false);
    // The popup shows these in place of the AirPods' name: each says what is wrong and what to
    // do, not only a state.
    case Gui::Status::Unavailable:
        return QObject::tr("Bluetooth is off. Turn it on to see your AirPods.");
    case Gui::Status::Disconnected:
        return QObject::tr("AirPods not nearby. Open the case near this PC.");
    case Gui::Status::Unbind:
        return QObject::tr("Choose your AirPods to get started.");
    default:
        return "Unknown";
    }
}

} // namespace Gui
