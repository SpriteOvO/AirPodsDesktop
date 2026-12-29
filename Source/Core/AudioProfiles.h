// SPDX-License-Identifier: GPL-3.0-or-later
#pragma once

#include <cstdint>
#include <memory>
#include <optional>
#include <string>
#include <vector>

namespace Core::AudioProfiles {

struct Device {
    std::wstring id;
    std::wstring name;
    uint64_t address{};
    bool paused{};
    bool active{};
    bool complete{};
};

enum class Result : int {
    Ok,
    NotFound,
    Failed,
    Cancelled,
    Incomplete,
    MissingProfiles,
    Busy,
    TimedOut,
    Invalid
};

namespace Details {
enum class Service { Stereo, Calls, RemoteControl, RemoteTarget };
struct Profile {
    std::wstring instance;
    bool disabled;
    Service service;
};

bool Complete(const std::vector<Profile> &profiles);
bool Matches(
    const std::vector<Profile> &before, const std::vector<Profile> &after,
    std::optional<bool> target);
Result WaitForHelper(void *process, uint32_t timeoutMs);
} // namespace Details

// Only a matching binding can authorize an implicit target for a persistent change.
std::optional<size_t> PreferredDevice(const std::vector<Device> &devices, uint64_t boundAddress);

// All reconnect paths and the elevated helper must exclude each other, even across
// a timeout or an application restart. A null guard means another operation is active.
struct OperationGuard;
std::shared_ptr<OperationGuard> TryBeginOperation();

std::vector<Device> Devices();
Result Apply(const std::wstring &id, bool pause);
Result Request(const std::wstring &id, bool pause, const std::wstring &helper);

// Apply only transitions that are needed. Undo just those transitions on failure,
// including a change that succeeded but whose read-back failed.
template <typename Profile, typename Set, typename Verify>
Result Transition(const std::vector<Profile> &profiles, bool pause, Set set, Verify verify)
{
    if (profiles.empty()) {
        return Result::NotFound;
    }

    std::vector<const Profile *> changed;
    changed.reserve(profiles.size());
    for (const auto &profile : profiles) {
        if (profile.disabled == pause) {
            continue;
        }
        changed.push_back(&profile);
        if (!set(profile, pause)) {
            break;
        }
    }
    if (verify(profiles, pause)) {
        return Result::Ok;
    }
    for (auto it = changed.rbegin(); it != changed.rend(); ++it) {
        set(**it, (*it)->disabled);
    }
    return verify(profiles, std::nullopt) ? Result::Failed : Result::Incomplete;
}

} // namespace Core::AudioProfiles
