#include "IsoPacing.h"

#include <algorithm>

namespace Bridge::Iso {

int64_t PacketPeriodUs(UsbIp::Speed speed, uint8_t bInterval)
{
    const int exponent = std::clamp<int>(bInterval, 1, 16) - 1;
    const bool microframes = speed == UsbIp::Speed::High || speed == UsbIp::Speed::Super ||
                             speed == UsbIp::Speed::SuperPlus;
    return (microframes ? 125LL : 1000LL) << exponent;
}

uint32_t MaxBytesPerInterval(UsbIp::Speed speed, uint16_t wMaxPacketSize)
{
    const uint32_t size = wMaxPacketSize & 0x07FF;
    if (speed != UsbIp::Speed::High) {
        return size;
    }
    const uint32_t extra = (wMaxPacketSize >> 11) & 0x03; // 3 is reserved; treat it as 2
    return size * (1 + std::min<uint32_t>(extra, 2));
}

size_t IntervalsWinUsbUses(size_t bytes, uint32_t maxPerInterval)
{
    if (maxPerInterval == 0) {
        return 0;
    }
    return (bytes + maxPerInterval - 1) / maxPerInterval;
}

std::optional<int64_t> FrameDelayUs(uint32_t startFrame, size_t frames, int64_t busTimeUs)
{
    const auto nowFrame = static_cast<uint32_t>(busTimeUs / 1000);
    // Signed 32-bit difference: the frame number wraps.
    const auto startDelta = static_cast<int32_t>(startFrame - nowFrame);
    if (startDelta < -kFrameBehindMs || startDelta > kFrameAheadMs) {
        return std::nullopt;
    }
    const int64_t endFrameUs =
        (static_cast<int64_t>(startDelta) + static_cast<int64_t>(frames)) * 1000;
    return endFrameUs - busTimeUs % 1000;
}

int64_t OutPacer::Schedule(int64_t nowUs, size_t packets, int64_t periodUs)
{
    const bool stopped = !_end.has_value() || nowUs - *_end > kRestartGapUs;
    const int64_t start = stopped ? nowUs : *_end;
    _end = start + static_cast<int64_t>(packets) * periodUs;
    return *_end;
}

void OutPacer::Reset()
{
    _end.reset();
}

} // namespace Bridge::Iso
