// SPDX-License-Identifier: GPL-3.0-or-later
#include "AudioProfiles.h"

#include <algorithm>
#include <array>
#include <cwchar>
#include <map>
#include <windows.h>
#include <cfgmgr32.h>
#include <initguid.h>
#include <devpkey.h>
#include <shellapi.h>

namespace Core::AudioProfiles {
namespace Details {

bool Complete(const std::vector<Profile> &profiles)
{
    constexpr std::array required{
        Service::Stereo, Service::Calls, Service::RemoteControl, Service::RemoteTarget};
    return profiles.size() == required.size() &&
           std::all_of(required.begin(), required.end(), [&](Service service) {
               return std::any_of(profiles.begin(), profiles.end(), [service](const auto &p) {
                   return p.service == service;
               });
           });
}

bool Matches(
    const std::vector<Profile> &before, const std::vector<Profile> &after,
    std::optional<bool> target)
{
    return Complete(before) && Complete(after) &&
           std::all_of(before.begin(), before.end(), [&](const auto &old) {
               return std::any_of(after.begin(), after.end(), [&](const auto &now) {
                   return now.service == old.service && now.instance == old.instance &&
                          now.disabled == target.value_or(old.disabled);
               });
           });
}

Result WaitForHelper(void *process, uint32_t timeoutMs)
{
    const auto wait = WaitForSingleObject(process, timeoutMs);
    if (wait == WAIT_TIMEOUT) {
        // Never kill an elevated process halfway through a persistent PnP change.
        return Result::TimedOut;
    }
    DWORD code{};
    if (wait != WAIT_OBJECT_0 || !GetExitCodeProcess(process, &code) ||
        code > static_cast<DWORD>(Result::Invalid))
    {
        return Result::Failed;
    }
    return static_cast<Result>(code);
}

} // namespace Details

std::optional<size_t> PreferredDevice(const std::vector<Device> &devices, uint64_t boundAddress)
{
    for (size_t i = 0; boundAddress && i < devices.size(); ++i) {
        if (devices[i].address == boundAddress) {
            return i;
        }
    }
    return std::nullopt;
}

namespace {
using Details::Profile;
using Details::Service;

struct Group {
    Device device;
    std::vector<Profile> profiles;
    bool fault{};
};

std::wstring Container(DEVINST node)
{
    GUID guid{};
    ULONG size = sizeof(guid);
    DEVPROPTYPE type{};
    wchar_t text[39]{};
    if (CM_Get_DevNode_PropertyW(
            node, &DEVPKEY_Device_ContainerId, &type, reinterpret_cast<PBYTE>(&guid), &size, 0) !=
            CR_SUCCESS ||
        type != DEVPROP_TYPE_GUID || size != sizeof(guid) || guid == GUID_NULL ||
        !StringFromGUID2(guid, text, 39))
    {
        return {};
    }
    return text;
}

std::wstring Property(DEVINST node, ULONG property)
{
    wchar_t text[512]{};
    ULONG size = sizeof(text);
    ULONG type{};
    if (CM_Get_DevNode_Registry_PropertyW(node, property, &type, text, &size, 0) != CR_SUCCESS ||
        type != REG_SZ)
    {
        return {};
    }
    text[511] = 0;
    return text;
}

std::optional<bool> Disabled(DEVINST node)
{
    ULONG status{}, problem{};
    if (CM_Get_DevNode_Status(&status, &problem, node, 0) != CR_SUCCESS) {
        return {};
    }
    if (problem == CM_PROB_DISABLED) {
        return true;
    }
    if (problem == 0 && (status & DN_STARTED)) {
        return false;
    }
    return {};
}

// Restrict both the unprivileged scan and elevated operation to Apple Classic Bluetooth
// audio services. Never touch the radio, pairing node, HID or unrelated vendor services.
std::optional<Service> Identify(const std::wstring &id, const std::wstring &driver)
{
    if (!id.starts_with(L"BTHENUM\\{0000") ||
        id.find(L"-0000-1000-8000-00805F9B34FB}_VID&0001004C_PID&", 17) != 17)
    {
        return {};
    }
    const auto code = id.substr(13, 4);
    if (code == L"110B" && driver == L"BthA2dp") {
        return Service::Stereo;
    }
    if (code == L"111E" && driver == L"BthHFEnum") {
        return Service::Calls;
    }
    if (driver == L"Microsoft_Bluetooth_AvrcpTransport") {
        if (code == L"110C") {
            return Service::RemoteTarget;
        }
        if (code == L"110E") {
            return Service::RemoteControl;
        }
    }
    return {};
}

std::map<std::wstring, Group> Scan()
{
    std::map<std::wstring, Group> groups;
    constexpr auto flags = CM_GETIDLIST_FILTER_ENUMERATOR | CM_GETIDLIST_FILTER_PRESENT;
    ULONG size{};
    if (CM_Get_Device_ID_List_SizeW(&size, L"BTHENUM", flags) != CR_SUCCESS || size < 2) {
        return {};
    }
    std::vector<wchar_t> ids(size);
    if (CM_Get_Device_ID_ListW(L"BTHENUM", ids.data(), size, flags) != CR_SUCCESS) {
        return {};
    }
    for (auto *p = ids.data(); *p; p += wcslen(p) + 1) {
        DEVINST node{};
        if (CM_Locate_DevNodeW(&node, p, CM_LOCATE_DEVNODE_NORMAL) != CR_SUCCESS) {
            continue;
        }
        const auto key = Container(node);
        if (key.empty()) {
            continue;
        }
        std::wstring instance(p);
        CharUpperBuffW(instance.data(), static_cast<DWORD>(instance.size()));
        auto &group = groups[key];
        auto &device = group.device;
        device.id = key;
        if (instance.starts_with(L"BTHENUM\\DEV_") && instance.size() > 24 && instance[24] == L'\\')
        {
            device.address = std::wcstoull(instance.substr(12, 12).c_str(), nullptr, 16);
            device.name = Property(node, CM_DRP_FRIENDLYNAME);
            continue;
        }
        const auto service = Identify(instance, Property(node, CM_DRP_SERVICE));
        if (!service) {
            continue;
        }
        const auto disabled = Disabled(node);
        if (!disabled.has_value()) {
            group.fault = true;
            continue;
        }
        group.profiles.push_back({instance, *disabled, *service});
        device.paused |= *disabled;
        device.active |= !*disabled;
    }
    for (auto &[id, group] : groups) {
        group.device.complete = !group.fault && Details::Complete(group.profiles);
    }
    std::erase_if(groups, [](const auto &entry) {
        const auto &g = entry.second;
        return !g.device.address || (g.profiles.empty() && !g.fault);
    });
    return groups;
}

bool Change(const Profile &profile, bool disable)
{
    DEVINST node{};
    auto id = profile.instance;
    if (CM_Locate_DevNodeW(&node, id.data(), 0) != CR_SUCCESS) {
        return false;
    }
    if (Disabled(node) == disable) {
        return true;
    }
    return (disable ? CM_Disable_DevNode(node, CM_DISABLE_PERSIST | CM_DISABLE_UI_NOT_OK)
                    : CM_Enable_DevNode(node, 0)) == CR_SUCCESS;
}

bool Verify(
    const std::wstring &id, const std::vector<Profile> &profiles, std::optional<bool> target)
{
    for (int attempt = 0; attempt < 16; ++attempt) {
        const auto groups = Scan();
        const auto it = groups.find(id);
        if (it != groups.end() && it->second.device.complete &&
            Details::Matches(profiles, it->second.profiles, target))
        {
            return true;
        }
        Sleep(150);
    }
    return false;
}

// A timed-out helper may still be inside a driver call, even if the tray app restarts.
// The helper holds this named object until verification and any rollback finish.
constexpr auto kOperation = L"Local\\AirPodsDesktop.AudioProfiles.Switch";

} // namespace

// The named object's lifetime is the reservation. No thread owns a mutex that
// another thread would have to release when the endpoint notification arrives.
struct OperationGuard {
    HANDLE handle = CreateMutexW(nullptr, FALSE, kOperation);
    bool acquired = handle && GetLastError() != ERROR_ALREADY_EXISTS;

    ~OperationGuard()
    {
        if (handle) {
            CloseHandle(handle);
        }
    }
};

std::shared_ptr<OperationGuard> TryBeginOperation()
{
    auto guard = std::make_shared<OperationGuard>();
    return guard->acquired ? guard : nullptr;
}

std::vector<Device> Devices()
{
    std::vector<Device> result;
    for (const auto &[key, group] : Scan()) {
        result.push_back(group.device);
    }
    return result;
}

Result Apply(const std::wstring &id, bool pause)
{
    auto guard = TryBeginOperation();
    if (!guard) {
        return Result::Busy;
    }
    const auto groups = Scan();
    auto it = groups.find(id);
    if (it == groups.end()) {
        return Result::NotFound;
    }
    if (!it->second.device.complete) {
        return Result::MissingProfiles;
    }
    return Transition(
        it->second.profiles, pause, Change,
        [&](const auto &before, std::optional<bool> target) { return Verify(id, before, target); });
}

Result Request(const std::wstring &id, bool pause, const std::wstring &helper)
{
    auto guard = TryBeginOperation();
    if (!guard) {
        return Result::Busy;
    }
    const auto groups = Scan();
    auto it = groups.find(id);
    if (it == groups.end()) {
        return Result::NotFound;
    }
    const auto &device = it->second.device;
    if (!device.complete) {
        return Result::MissingProfiles;
    }
    if (pause ? !device.active : !device.paused) {
        return Result::Ok;
    }

    // Apply acquires its own guard and re-enumerates after UAC. The local controller
    // keeps playback and tray requests suspended throughout the handoff.
    guard.reset();
    const auto args = (pause ? L"pause " : L"resume ") + device.id;
    SHELLEXECUTEINFOW exec{sizeof(exec)};
    exec.fMask = SEE_MASK_NOCLOSEPROCESS | SEE_MASK_NOASYNC | SEE_MASK_FLAG_NO_UI;
    exec.lpVerb = L"runas";
    exec.lpFile = helper.c_str();
    exec.lpParameters = args.c_str();
    exec.nShow = SW_HIDE;
    const auto com = CoInitializeEx(nullptr, COINIT_APARTMENTTHREADED | COINIT_DISABLE_OLE1DDE);
    const auto launched = ShellExecuteExW(&exec);
    const auto error = GetLastError();
    if (SUCCEEDED(com)) {
        CoUninitialize();
    }
    if (!launched) {
        return error == ERROR_CANCELLED ? Result::Cancelled : Result::Failed;
    }
    if (!exec.hProcess) {
        return Result::Failed;
    }
    const auto result = Details::WaitForHelper(exec.hProcess, 30'000);
    CloseHandle(exec.hProcess);
    if (result == Result::Ok && !Verify(id, it->second.profiles, pause)) {
        return Result::Incomplete;
    }
    return result;
}

} // namespace Core::AudioProfiles
