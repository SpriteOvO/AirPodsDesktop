//
// AirPodsDesktop - AirPods Desktop User Experience Enhancement Program.
// Copyright (C) 2021-2022 SpriteOvO
//
// This program is free software: you can redistribute it and/or modify
// it under the terms of the GNU General Public License as published by
// the Free Software Foundation, either version 3 of the License, or
// (at your option) any later version.
//

#pragma once

#include <cstdint>
#include <optional>

#include "../Core/AirPods.h"

namespace Gui {

// When to tell the user the AirPods are running low, like iOS: once at 20% and once at 10%, for
// the lowest pod that is out of the case and discharging. With the route C bridge the levels are
// exact percentages; from the advertisement they come in steps of ten, which still crosses both.
class LowBatteryAlert
{
public:
    static constexpr uint32_t kFirstThreshold = 20;
    static constexpr uint32_t kLastThreshold = 10;

    // The level to announce, or nothing. Charging, or rising above the first threshold, re-arms
    // both alerts.
    std::optional<uint32_t> Update(const Core::AirPods::State &state);
    // The AirPods are gone: the next state starts without history.
    void Reset();

private:
    std::optional<uint32_t> _announced; // the lowest threshold already announced
};

} // namespace Gui
