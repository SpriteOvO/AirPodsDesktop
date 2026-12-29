// SPDX-License-Identifier: GPL-3.0-or-later
#include "Source/Core/AudioProfiles.h"
#include <algorithm>
#include <iostream>
#include <windows.h>

using namespace Core::AudioProfiles;

struct FakeNode {
    bool disabled;
    size_t index;
};

int main()
{
    const auto devices = Devices();
    std::cout << "Recognized Apple audio containers: " << devices.size() << '\n';
    for (const auto &device : devices) {
        std::cout << "Profile states: disabled=" << device.paused << " enabled=" << device.active
                  << " complete=" << device.complete << '\n';
    }
    if (Apply(L"invalid", true) != Result::NotFound) {
        return 1;
    }
    using namespace Core::AudioProfiles::Details;
    // Our process cannot have exited while this test is running.
    if (WaitForHelper(GetCurrentProcess(), 5) != Result::TimedOut) {
        return 12;
    }
    const auto busy = CreateMutexW(nullptr, FALSE, L"Local\\AirPodsDesktop.AudioProfiles.Switch");
    if (!busy) {
        return 13;
    }
    const auto result = Apply(L"invalid", false);
    CloseHandle(busy);
    if (result != Result::Busy || Apply(L"invalid", false) != Result::NotFound) {
        return 14;
    }
    std::cout << "Passed timeout and overlapping helper protection.\n";
    const std::vector<Profile> full{
        {L"a", false, Service::Stereo},
        {L"b", true, Service::Calls},
        {L"c", false, Service::RemoteTarget},
        {L"d", false, Service::RemoteControl}};
    if (!Complete(full) || Matches(full, full, true) || !Matches(full, full, std::nullopt)) {
        return 6;
    }
    auto pausedProfiles = full;
    std::reverse(pausedProfiles.begin(), pausedProfiles.end());
    for (auto &p : pausedProfiles) {
        p.disabled = true;
    }
    if (!Matches(full, pausedProfiles, true)) {
        return 7;
    }
    for (size_t i = 0; i < full.size(); ++i) {
        auto partial = pausedProfiles;
        partial.erase(partial.begin() + i);
        if (Complete(partial) || Matches(full, partial, true)) {
            return 8;
        }
        partial.push_back(partial.front());
        if (Complete(partial)) {
            return 9;
        }
    }
    pausedProfiles.front().instance = L"changed";
    if (Matches(full, pausedProfiles, true)) {
        return 10;
    }
    const std::vector<Device> one{{L"{A}", L"AirPods", 1}};
    const std::vector<Device> two{one.front(), {L"{B}", L"AirPods 2", 2}};
    // Losing a binding clears the address. A single AirPods name is not consent
    // to modify a different device, even if it is the only one left.
    if (PreferredDevice(one, 0) || PreferredDevice(one, 3) || PreferredDevice(two, 0) ||
        PreferredDevice(two, 2) != 1 || PreferredDevice(one, 1) != 0)
    {
        return 11;
    }
    std::cout << "Passed service verification and explicit selection after binding loss.\n";
    const std::vector<FakeNode> initial{{true, 0}, {false, 1}, {false, 2}};
    auto nodes = initial;
    int calls = 0;
    auto set = [&](const auto &node, bool disabled) {
        ++calls;
        nodes[node.index].disabled = disabled;
        return true;
    };
    auto verify = [&](const auto &before, std::optional<bool> target) {
        return std::all_of(before.begin(), before.end(), [&](const auto &node) {
            return nodes[node.index].disabled == target.value_or(node.disabled);
        });
    };
    if (Transition(initial, true, set, verify) != Result::Ok || calls != 2 ||
        Transition(nodes, true, set, verify) != Result::Ok || calls != 2)
    {
        return 2;
    }
    const auto paused = nodes;
    if (Transition(paused, false, set, verify) != Result::Ok || calls != 5) {
        return 3;
    }
    nodes = initial;
    auto failLast = [&](const auto &node, bool value) {
        return node.index != 2 && set(node, value);
    };
    if (Transition(initial, true, failLast, verify) != Result::Failed ||
        !verify(initial, std::nullopt))
    {
        return 4;
    }
    auto cannotRestore = [&](const auto &node, bool value) {
        return value && failLast(node, value);
    };
    if (Transition(initial, true, cannotRestore, verify) != Result::Incomplete) {
        return 5;
    }
    std::cout << "Passed idempotence, resume, rollback and incomplete rollback.\n";
}
