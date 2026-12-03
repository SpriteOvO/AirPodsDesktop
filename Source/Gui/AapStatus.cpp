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

#include "AapStatus.h"

namespace Gui {

using Core::Aap::Availability;

QString AapStatus::Reason(Availability availability)
{
    switch (availability) {
    case Availability::NoBridge:
        return tr("Noise control and the AirPods' other settings need the AirPodsDesktop "
                  "Bluetooth helper, which isn't running on this PC. Battery, ear detection and "
                  "quick connect work without it.");
    case Availability::RadioTaken:
        return tr("Another Bluetooth driver, for example from Windows Update, replaced the one "
                  "these settings need. Repair it to get them back.");
    case Availability::WaitingForAirPods:
        return tr("Waiting for your AirPods. Open the case near this PC or put them on.");
    case Availability::Connecting:
        return tr("Connecting to your AirPods…");
    case Availability::Ready:
        break;
    }
    return {};
}

QString AapStatus::Short(Availability availability)
{
    switch (availability) {
    case Availability::NoBridge:
        return tr("Needs the Bluetooth helper");
    case Availability::RadioTaken:
        return tr("Needs a repair");
    case Availability::WaitingForAirPods:
        return tr("Waiting for your AirPods");
    case Availability::Connecting:
        return tr("Connecting…");
    case Availability::Ready:
        break;
    }
    return {};
}

QString AapStatus::NotReported()
{
    return tr("Not reported by these AirPods");
}

QString AapStatus::RepairAction()
{
    return tr("Repair");
}

QString AapStatus::Explanation(Availability availability)
{
    if (availability != Availability::NoBridge) {
        return {};
    }
    return tr("Windows doesn't open the private channel that iPhones use for these settings. The "
              "helper opens it through this PC's Bluetooth adapter. It isn't included in this "
              "version of AirPodsDesktop yet.");
}

QString AapStatus::ExplanationAction()
{
    return tr("What's this?");
}

} // namespace Gui
