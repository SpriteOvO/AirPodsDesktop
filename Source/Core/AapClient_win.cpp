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

#include "AapClient.h"

#if !defined APD_OS_WIN
    #error "This file shouldn't be compiled."
#endif

#include <Windows.h>
#include <AclAPI.h>
#include <ShlObj.h>
#include <shellapi.h>

#include <mutex>
#include <thread>

#include "Aap.h"
#include "../Logger.h"

namespace Core::Aap {

namespace {

constexpr DWORD kRetryMs = 3000;
constexpr DWORD kWriteTimeoutMs = 1000;
constexpr DWORD kBusyWaitMs = 500;
constexpr int kMaxBusyRetries = 20;

// Only the bridge, which runs as SYSTEM, may own the pipe. Anyone else could create a pipe with
// the same name while the bridge is not running; such a pipe is not trusted.
bool OwnedBySystemOrAdministrators(HANDLE pipe)
{
    PSID owner = nullptr;
    PSECURITY_DESCRIPTOR sd = nullptr;
    if (GetSecurityInfo(
            pipe, SE_KERNEL_OBJECT, OWNER_SECURITY_INFORMATION, &owner, nullptr, nullptr, nullptr,
            &sd) != ERROR_SUCCESS)
    {
        return false;
    }
    const bool trusted = IsWellKnownSid(owner, WinLocalSystemSid) ||
                         IsWellKnownSid(owner, WinBuiltinAdministratorsSid);
    LocalFree(sd);
    return trusted;
}

} // namespace

struct Client::Impl {
    OnStatus onStatus;
    OnPacket onPacket;
    HANDLE stop{CreateEventW(nullptr, TRUE, FALSE, nullptr)};
    std::mutex writeMutex;
    HANDLE pipe{INVALID_HANDLE_VALUE}; // under writeMutex
    std::jthread thread;

    ~Impl()
    {
        SetEvent(stop);
        if (thread.joinable()) {
            thread.join();
        }
        CloseHandle(stop);
    }

    void Run()
    {
        bool reportedAbsent = false;
        int busyRetries = 0;
        while (WaitForSingleObject(stop, 0) != WAIT_OBJECT_0) {
            // Identification only: the server may not act as this user.
            HANDLE h = CreateFileW(
                Pipe::kName, GENERIC_READ | GENERIC_WRITE, 0, nullptr, OPEN_EXISTING,
                FILE_FLAG_OVERLAPPED | SECURITY_SQOS_PRESENT | SECURITY_IDENTIFICATION, nullptr);
            if (h == INVALID_HANDLE_VALUE) {
                const DWORD error = GetLastError();
                // The bridge serves one pipe instance. Busy means the bridge is there but the
                // instance is taken for a moment, possibly by a client it is about to refuse.
                // Wait for the instance rather than a whole retry period, so a client that
                // reconnects in a loop cannot keep this one out. Bounded, so a bridge that
                // stays busy does not turn this into a spin.
                if (error == ERROR_PIPE_BUSY && busyRetries < kMaxBusyRetries &&
                    WaitNamedPipeW(Pipe::kName, kBusyWaitMs))
                {
                    ++busyRetries;
                    continue;
                }
                busyRetries = 0;
                if (!reportedAbsent) {
                    LOG(Trace, "AAP: the bridge is not available ({}).", error);
                    reportedAbsent = true;
                }
                WaitForSingleObject(stop, kRetryMs);
                continue;
            }
            busyRetries = 0;
            if (!OwnedBySystemOrAdministrators(h)) {
                LOG(Warn, "AAP: a pipe with the bridge's name is not owned by the system; "
                          "ignoring it.");
                CloseHandle(h);
                WaitForSingleObject(stop, kRetryMs);
                continue;
            }
            reportedAbsent = false;
            {
                std::lock_guard lock{writeMutex};
                pipe = h;
            }
            LOG(Info, "AAP: connected to the bridge.");
            Serve(h);
            {
                std::lock_guard lock{writeMutex};
                pipe = INVALID_HANDLE_VALUE;
            }
            CloseHandle(h);
            onStatus(Pipe::Status{});
            LOG(Info, "AAP: disconnected from the bridge.");
        }
    }

    void Serve(HANDLE h)
    {
        OVERLAPPED ov{};
        ov.hEvent = CreateEventW(nullptr, TRUE, FALSE, nullptr);
        Pipe::FrameReader reader;
        uint8_t chunk[4096];
        for (;;) {
            ResetEvent(ov.hEvent);
            if (!ReadFile(h, chunk, sizeof(chunk), nullptr, &ov) &&
                GetLastError() != ERROR_IO_PENDING)
            {
                break;
            }
            const HANDLE waits[] = {ov.hEvent, stop};
            if (WaitForMultipleObjects(2, waits, FALSE, INFINITE) != WAIT_OBJECT_0) {
                CancelIoEx(h, &ov);
                DWORD ignored = 0;
                GetOverlappedResult(h, &ov, &ignored, TRUE);
                break;
            }
            DWORD got = 0;
            if (!GetOverlappedResult(h, &ov, &got, FALSE) || got == 0) {
                break;
            }
            for (auto &frame : reader.Push({chunk, got})) {
                switch (frame.type) {
                case Pipe::Type::Status:
                    if (const auto status = Pipe::ParseStatus(frame.payload)) {
                        onStatus(*status);
                    }
                    break;
                case Pipe::Type::AapPacket:
                    onPacket(std::move(frame.payload));
                    break;
                case Pipe::Type::SendResult:
                    if (frame.payload.empty() || frame.payload[0] == 0) {
                        LOG(Warn, "AAP: the bridge refused a command.");
                    }
                    break;
                default:
                    break;
                }
            }
            if (reader.Broken()) {
                LOG(Warn, "AAP: malformed data from the bridge; reconnecting.");
                break;
            }
        }
        CloseHandle(ov.hEvent);
    }
};

Client::Client(OnStatus onStatus, OnPacket onPacket) : _impl{std::make_unique<Impl>()}
{
    _impl->onStatus = std::move(onStatus);
    _impl->onPacket = std::move(onPacket);
    _impl->thread = std::jthread{[impl = _impl.get()] { impl->Run(); }};
}

Client::~Client() = default;

RepairResult RunRepair()
{
    // Only administrators can write the bridge's folder (Install-BridgeTask.ps1), so the script
    // that runs elevated is the one the install put there.
    PWSTR programFiles = nullptr;
    if (FAILED(SHGetKnownFolderPath(FOLDERID_ProgramFiles, 0, nullptr, &programFiles))) {
        return RepairResult::NotInstalled;
    }
    const std::wstring script = std::wstring{programFiles} + L"\\ApdHciBridge\\Repair-Takeover.ps1";
    CoTaskMemFree(programFiles);
    if (GetFileAttributesW(script.c_str()) == INVALID_FILE_ATTRIBUTES) {
        LOG(Warn, "AAP: no repair script next to the installed bridge.");
        return RepairResult::NotInstalled;
    }

    wchar_t system[MAX_PATH]{};
    if (GetSystemDirectoryW(system, MAX_PATH) == 0) {
        return RepairResult::Failed;
    }
    const std::wstring powershell =
        std::wstring{system} + L"\\WindowsPowerShell\\v1.0\\powershell.exe";
    const std::wstring parameters =
        L"-NoProfile -NonInteractive -ExecutionPolicy Bypass -File \"" + script + L"\"";

    SHELLEXECUTEINFOW info{sizeof(info)};
    info.fMask = SEE_MASK_NOCLOSEPROCESS | SEE_MASK_NOASYNC | SEE_MASK_FLAG_NO_UI;
    info.lpVerb = L"runas";
    info.lpFile = powershell.c_str();
    info.lpParameters = parameters.c_str();
    info.nShow = SW_HIDE;
    if (!ShellExecuteExW(&info)) {
        const DWORD error = GetLastError();
        if (error == ERROR_CANCELLED) {
            LOG(Info, "AAP: the repair was not allowed to run elevated.");
            return RepairResult::Declined;
        }
        LOG(Warn, "AAP: cannot start the repair ({}).", error);
        return RepairResult::Failed;
    }
    WaitForSingleObject(info.hProcess, INFINITE);
    DWORD code = 1;
    GetExitCodeProcess(info.hProcess, &code);
    CloseHandle(info.hProcess);
    LOG(Info, "AAP: the repair exited with {}.", code);
    // Repair-Takeover.ps1's exit codes.
    switch (code) {
    case 0:
        return RepairResult::Repaired;
    case 2:
        return RepairResult::NothingToRepair;
    case 3:
        return RepairResult::RebootRequired;
    default:
        return RepairResult::Failed;
    }
}

void Client::Send(std::span<const uint8_t> sdu)
{
    const auto message = Pipe::Encode(Pipe::Type::SendAap, sdu);
    std::lock_guard lock{_impl->writeMutex};
    if (_impl->pipe == INVALID_HANDLE_VALUE) {
        LOG(Warn, "AAP: not connected to the bridge; dropping a command.");
        return;
    }
    OVERLAPPED ov{};
    ov.hEvent = CreateEventW(nullptr, TRUE, FALSE, nullptr);
    if (WriteFile(_impl->pipe, message.data(), static_cast<DWORD>(message.size()), nullptr, &ov) ||
        GetLastError() == ERROR_IO_PENDING)
    {
        if (WaitForSingleObject(ov.hEvent, kWriteTimeoutMs) != WAIT_OBJECT_0) {
            CancelIoEx(_impl->pipe, &ov);
        }
        DWORD written = 0;
        GetOverlappedResult(_impl->pipe, &ov, &written, TRUE);
    }
    CloseHandle(ov.hEvent);
}

} // namespace Core::Aap
