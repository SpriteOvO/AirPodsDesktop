// SPDX-License-Identifier: GPL-3.0-or-later
#include "Core/AudioProfiles.h"
#include <windows.h>
#include <shellapi.h>

// Minimal process for the UAC boundary. Do not load Qt, application settings, or scripts.
// Apply re-enumerates the allowlisted services and accepts only an exact container GUID.
int WINAPI wWinMain(HINSTANCE, HINSTANCE, PWSTR, int)
{
    using namespace Core::AudioProfiles;
    int count{};
    auto **args = CommandLineToArgvW(GetCommandLineW(), &count);
    Result result = Result::Invalid;
    if (args && count == 3) {
        const std::wstring action(args[1]);
        if (action == L"pause" || action == L"resume") {
            result = Apply(args[2], action == L"pause");
        }
    }
    LocalFree(args);
    return static_cast<int>(result);
}
