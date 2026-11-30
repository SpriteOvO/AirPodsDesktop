#include "ScoPacer.h"

#include <algorithm>

namespace Sco {

bool OutPacer::Paced(int64_t nowMs) const
{
    return _lastInMs && nowMs - *_lastInMs <= kStaleMs;
}

OutPacer::Decision OutPacer::Submit(size_t bytes, int64_t nowMs)
{
    if (!Paced(nowMs)) {
        Decision d{_held.size(), 0, true};
        _stats.unpaced += 1 + _held.size();
        _held.clear();
        _credit = 0;
        return d;
    }
    if (_held.empty() && _credit >= bytes) {
        _credit -= bytes;
        return {0, 0, true};
    }
    _held.push_back(bytes);
    ++_stats.held;
    if (_held.size() > kMaxHeld) {
        _held.pop_front();
        ++_stats.dropped;
        return {0, 1, false};
    }
    return {0, 0, false};
}

size_t OutPacer::OnIn(size_t bytes, int64_t nowMs)
{
    // Empty IN frames say nothing about the air rate; without data, IN counts as stopped.
    if (bytes == 0) {
        return 0;
    }
    if (!Paced(nowMs)) {
        // IN starts (again): pacing starts from a full burst, as the controller's SCO buffers
        // have drained while nothing was paced.
        _credit = kBurstBytes;
    }
    _lastInMs = nowMs;
    _credit = std::min(_credit + bytes, kBurstBytes);
    size_t released = 0;
    while (!_held.empty() && _credit >= _held.front()) {
        _credit -= _held.front();
        _held.pop_front();
        ++released;
    }
    return released;
}

void OutPacer::Remove(size_t index)
{
    if (index < _held.size()) {
        _held.erase(_held.begin() + static_cast<std::ptrdiff_t>(index));
    }
}

void OutPacer::Reset()
{
    _held.clear();
    _credit = 0;
    _lastInMs.reset();
}

OutPacer::Stats OutPacer::TakeStats()
{
    const auto s = _stats;
    _stats = {};
    return s;
}

} // namespace Sco
