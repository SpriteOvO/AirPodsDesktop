//
// Console logging for the prototype. Rule carried over from the design: log metadata only
// (sequence numbers, endpoints, lengths, status). Never log transfer payloads; once the bridge
// carries HCI traffic they contain link keys and other secrets.
//

#pragma once

#include <windows.h>

#include <cstdio>
#include <format>
#include <string>

namespace Bridge {

// Where Log writes: stdout unless --log set a file.
inline FILE *&LogTarget()
{
    static FILE *target = stdout;
    return target;
}

template <class... Args>
void Log(std::format_string<Args...> fmt, Args &&...args)
{
    // Local time from Win32, not std::chrono::current_zone(): its first call loads the time zone
    // database, which took 82 s right after a boot (2026-11-30) and held up the whole bridge.
    SYSTEMTIME t{};
    GetLocalTime(&t);
    std::string line = std::format(
        "{:02}:{:02}:{:02}.{:03} ", t.wHour, t.wMinute, t.wSecond, t.wMilliseconds);
    line += std::format(fmt, std::forward<Args>(args)...);
    line += '\n';
    std::fputs(line.c_str(), LogTarget());
    std::fflush(LogTarget());
}

} // namespace Bridge
