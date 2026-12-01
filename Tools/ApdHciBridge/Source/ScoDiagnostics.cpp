#include "ScoDiagnostics.h"

#include <algorithm>

namespace Bridge::Sco {

namespace {

constexpr size_t kHeaderSize = 3;
// Read_Buffer_Size on the Intel radio reports 96-byte SCO packets (8.19); anything longer, or
// empty, is not a header.
constexpr size_t kMaxLength = 96;
constexpr size_t kMaxPartial = 4096;

// The H2 sequence numbers in order (the mSBC H2 header, HFP); nullopt for anything else.
std::optional<uint8_t> SequenceIndex(uint8_t b)
{
    switch (b) {
    case 0x08:
        return uint8_t{0};
    case 0x38:
        return uint8_t{1};
    case 0xC8:
        return uint8_t{2};
    case 0xF8:
        return uint8_t{3};
    default:
        return std::nullopt;
    }
}

uint64_t Fnv1a(std::span<const uint8_t> data)
{
    uint64_t h = 0xCBF29CE484222325ULL;
    for (const uint8_t b : data) {
        h = (h ^ b) * 0x100000001B3ULL;
    }
    return h;
}

} // namespace

void FrameCounter::Feed(std::span<const uint8_t> bytes)
{
    _partial.insert(_partial.end(), bytes.begin(), bytes.end());
    size_t at = 0;
    while (_partial.size() - at >= kHeaderSize) {
        const size_t length = _partial[at + 2];
        if (length == 0 || length > kMaxLength) {
            // Not a header. Searching byte by byte can lock onto audio that looks like one, so
            // drop what is buffered and start again with the next isochronous packet.
            ++_counts.badHeaders;
            _partial.clear();
            return;
        }
        if (_partial.size() - at < kHeaderSize + length) {
            break;
        }
        CountPacket(std::span<const uint8_t>(_partial).subspan(at + kHeaderSize, length));
        at += kHeaderSize + length;
    }
    _partial.erase(_partial.begin(), _partial.begin() + static_cast<ptrdiff_t>(at));
    if (_partial.size() > kMaxPartial) {
        _partial.clear();
        ++_counts.badHeaders;
    }
}

void FrameCounter::CountPacket(std::span<const uint8_t> data)
{
    auto &c = _counts;
    ++c.packets;
    c.minLength = std::min(c.minLength, static_cast<uint32_t>(data.size()));
    c.maxLength = std::max(c.maxLength, static_cast<uint32_t>(data.size()));

    const auto sequence =
        data.size() >= 2 && data[0] == 0x01 ? SequenceIndex(data[1]) : std::nullopt;

    // Only hashes are kept, never the audio itself. An mSBC frame is compared without its H2
    // header, whose sequence number differs even between two frames of the same silence.
    const uint64_t hash = Fnv1a(sequence.has_value() ? data.subspan(2) : data);
    c.sameAsPrevious += _lastHash == hash;
    c.repeatsRecent += std::find(_recent.begin(), _recent.end(), hash) != _recent.end();
    _lastHash = hash;
    _recent[_recentNext] = hash;
    _recentNext = (_recentNext + 1) % _recent.size();

    if (!sequence.has_value()) {
        return;
    }
    ++c.msbc;
    if (_lastSequence.has_value()) {
        if (*sequence == (*_lastSequence + 1) % 4) {
            ++c.inOrder;
        }
        else if (*sequence == *_lastSequence) {
            ++c.repeated;
        }
        else {
            ++c.skipped;
        }
    }
    _lastSequence = sequence;
}

FrameCounter::Counts FrameCounter::Take()
{
    const Counts out = _counts;
    _counts = {};
    return out;
}

void FrameCounter::Reset()
{
    _partial.clear();
    _lastSequence.reset();
    _lastHash.reset();
    _recent.fill(0);
    _recentNext = 0;
    _counts = {};
}

} // namespace Bridge::Sco
