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

#include <cstdint>
#include <functional>
#include <memory>
#include <span>
#include <vector>

#include "Aap.h"

namespace Core::Aap {

// Connects to the route C bridge's pipe (Aap.h, Pipe) and keeps trying while it is absent, so
// the app picks the bridge up whenever it runs. Without the bridge nothing happens.
//
// The callbacks run on the client's own thread.
class Client
{
public:
    // A Status from the bridge; a default Status (radio Unavailable) when the pipe closes.
    using OnStatus = std::function<void(Pipe::Status status)>;
    using OnPacket = std::function<void(std::vector<uint8_t> sdu)>;

    Client(OnStatus onStatus, OnPacket onPacket);
    ~Client();
    Client(const Client &) = delete;
    Client &operator=(const Client &) = delete;

    // Best effort, from any thread. Dropped while the bridge is not connected.
    void Send(std::span<const uint8_t> sdu);

private:
    struct Impl;
    std::unique_ptr<Impl> _impl;
};

enum class RepairResult {
    Repaired,
    RebootRequired,
    NothingToRepair,
    Declined,     // the UAC prompt was dismissed
    NotInstalled, // no repair script next to the installed bridge
    Failed,
};

// Runs the installed bridge's Repair-Takeover.ps1 elevated (a UAC prompt) and waits for it: it
// puts the takeover package back on the radio after another driver took it (decided in
// Docs/Research/AapAccess.md 8.24). Blocking; call it off the GUI thread.
RepairResult RunRepair();

} // namespace Core::Aap
