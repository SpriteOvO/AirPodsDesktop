//
// AirPodsDesktop - AirPods Desktop User Experience Enhancement Program.
// Copyright (C) 2021-2022 SpriteOvO
//
// This program is free software: you can redistribute it and/or modify
// it under the terms of the GNU General Public License as published by
// the Free Software Foundation, either version 3 of the License, or
// (at your option) any later version.
//

#include "LowBatteryAlert.h"

#include <algorithm>

namespace Gui {

std::optional<uint32_t> LowBatteryAlert::Update(const Core::AirPods::State &state)
{
    std::optional<uint32_t> lowest;
    bool charging = false;
    for (const auto *pod : {&state.pods.left, &state.pods.right}) {
        if (!pod->battery.Available() || pod->isInCase) {
            continue;
        }
        charging = charging || pod->isCharging;
        const auto level = pod->battery.Value();
        lowest = lowest.has_value() ? std::min(*lowest, level) : level;
    }
    if (!lowest.has_value()) {
        return std::nullopt; // both in the case, or nothing known: keep what was announced
    }
    if (charging || *lowest > kFirstThreshold) {
        _announced.reset();
        return std::nullopt;
    }
    const uint32_t threshold = *lowest <= kLastThreshold ? kLastThreshold : kFirstThreshold;
    if (_announced.has_value() && *_announced <= threshold) {
        return std::nullopt;
    }
    _announced = threshold;
    return *lowest;
}

void LowBatteryAlert::Reset()
{
    _announced.reset();
}

} // namespace Gui
