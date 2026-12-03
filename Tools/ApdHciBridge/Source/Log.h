//
// Console logging for the prototype. Rule carried over from the design: log metadata only
// (sequence numbers, endpoints, lengths, status). Never log transfer payloads; once the bridge
// carries HCI traffic they contain link keys and other secrets.
//

#pragma once

#include <windows.h>

#include <io.h>
#include <share.h>

#include <cstdio>
#include <format>
#include <mutex>
#include <string>

namespace Bridge {

// Where Log writes: stdout unless --log set a file.
inline FILE *&LogTarget()
{
    static FILE *target = stdout;
    return target;
}

// The log file's size limit. The bridge runs for weeks as SYSTEM and some of its lines are
// caused by whoever is in radio range or can open a local connection; without a limit they
// could fill the system volume. At the limit the file becomes <name>.1 (replacing the previous
// one) and a new file starts, so at most twice the limit is kept.
inline constexpr long long kMaxLogBytes = 8LL * 1024 * 1024;

struct LogFileState {
    std::mutex mutex;
    std::wstring path; // empty: not a file (stdout)
    long long bytes{0};
};

inline LogFileState &LogFile()
{
    static LogFileState state;
    return state;
}

// Appends the log to a file: a scheduled task has no console to redirect. Opened with read
// sharing so the log can be read while the bridge runs (freopen denies it).
inline bool OpenLogFile(const std::wstring &path)
{
    FILE *f = _wfsopen(path.c_str(), L"a", _SH_DENYWR);
    if (f == nullptr) {
        return false;
    }
    auto &state = LogFile();
    std::lock_guard lock(state.mutex);
    state.path = path;
    state.bytes = _filelengthi64(_fileno(f));
    LogTarget() = f;
    return true;
}

// Under LogFile().mutex.
inline void RotateLogFileLocked(LogFileState &state)
{
    std::fclose(LogTarget());
    MoveFileExW(state.path.c_str(), (state.path + L".1").c_str(), MOVEFILE_REPLACE_EXISTING);
    FILE *f = _wfsopen(state.path.c_str(), L"a", _SH_DENYWR);
    // If the file cannot be reopened the bridge keeps running and logs to stdout, which a
    // scheduled task discards.
    LogTarget() = f != nullptr ? f : stdout;
    if (f == nullptr) {
        state.path.clear();
    }
    state.bytes = f != nullptr ? _filelengthi64(_fileno(f)) : 0;
}

template <class... Args>
void Log(std::format_string<Args...> fmt, Args &&...args)
{
    // Local time from Win32, not std::chrono::current_zone(): its first call loads the time zone
    // database, which took 82 s right after a boot (2026-11-30) and held up the whole bridge.
    SYSTEMTIME t{};
    GetLocalTime(&t);
    std::string line =
        std::format("{:02}:{:02}:{:02}.{:03} ", t.wHour, t.wMinute, t.wSecond, t.wMilliseconds);
    line += std::format(fmt, std::forward<Args>(args)...);
    line += '\n';
    auto &state = LogFile();
    std::lock_guard lock(state.mutex);
    if (!state.path.empty() && state.bytes + static_cast<long long>(line.size()) > kMaxLogBytes) {
        RotateLogFileLocked(state);
    }
    std::fputs(line.c_str(), LogTarget());
    std::fflush(LogTarget());
    state.bytes += static_cast<long long>(line.size());
}

} // namespace Bridge
