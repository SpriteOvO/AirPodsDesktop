//
// Console logging for the prototype. Rule carried over from the design: log metadata only
// (sequence numbers, endpoints, lengths, status). Never log transfer payloads; once the bridge
// carries HCI traffic they contain link keys and other secrets.
//

#pragma once

#include <chrono>
#include <cstdio>
#include <format>
#include <string>

namespace Bridge {

template <class... Args>
void Log(std::format_string<Args...> fmt, Args &&...args)
{
    const auto now = std::chrono::system_clock::now();
    const auto ms = std::chrono::floor<std::chrono::milliseconds>(now);
    std::string line =
        std::format("{:%H:%M:%S} ", std::chrono::zoned_time{std::chrono::current_zone(), ms});
    line += std::format(fmt, std::forward<Args>(args)...);
    line += '\n';
    std::fputs(line.c_str(), stdout);
    std::fflush(stdout);
}

} // namespace Bridge
