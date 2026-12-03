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

#include <QCoreApplication>
#include <QString>

#include "../Core/Aap.h"

namespace Gui {

//
// What every surface says when the AirPods' own settings cannot be used, so the reason and the
// way out read the same in the settings window, the device popup and the tray (PRODUCT.md,
// principle 3: never hide a missing capability).
//
class AapStatus
{
    Q_DECLARE_TR_FUNCTIONS(Gui::AapStatus)

public:
    // A sentence for a banner: why, and what to do. Empty when Ready.
    static QString Reason(Core::Aap::Availability availability);
    // A few words for a summary line or a disabled menu item. Empty when Ready.
    static QString Short(Core::Aap::Availability availability);
    // For one setting the AirPods did not report while the channel is up.
    static QString NotReported();
    // Whether the surface offers the repair (another driver took the radio).
    static bool CanRepair(Core::Aap::Availability availability)
    {
        return availability == Core::Aap::Availability::RadioTaken;
    }
    static QString RepairAction();
    // The longer answer behind "What's this?", for a reason that has no repair (no helper).
    // Empty when there is nothing more to say.
    static QString Explanation(Core::Aap::Availability availability);
    static QString ExplanationAction();
};

} // namespace Gui
