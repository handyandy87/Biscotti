// Zeroes what looping voices have played in their rings, from the thread that writes them, so a voice
// that runs past what was written plays silence instead of the lap before. Without it a feed that
// stops with the ring full has the voice play the same ring over and over. Only frames behind the
// voice get zeroed, and never one that holds a frame still to play, so the writer and AX never want
// the same frame. A feed that stops for longer than a ring still hears what played last once a lap,
// since nothing zeroes it. Plain numbers and memory, so the Mac checks it.

#pragma once

#include <algorithm>
#include <cstddef>
#include <cstdint>
#include <cstring>

#ifdef __WIIU__
#include <coreinit/cache.h>
#endif

namespace Media::Audio {

class RingGuard {
public:
    // Frames left alone behind the voice, so a frame the resampler may still look back at keeps its
    // sample.
    static constexpr uint32_t kLagFrames = 64;

    // Rings of frames each, with nothing played or written yet.
    void start(uint32_t frames)
    {
        m_frames = frames;
        m_zeroed = 0;
        m_total = 0;
    }

    // With the frames played and written since start(): zeroes, on every ring, what played since the
    // last call, less the lag, and returns how many frames. A frame whose place in the ring holds one
    // written and not played yet stays.
    uint32_t zero(int16_t* const* rings, size_t count, uint64_t played, uint64_t written)
    {
        if (!m_frames || played <= kLagFrames)
            return 0;
        uint64_t to = played - kLagFrames;
        uint64_t from = std::max(m_zeroed, written > m_frames ? written - m_frames : 0);
        if (to <= from) {
            m_zeroed = std::max(m_zeroed, to);
            return 0;
        }
        auto frames = static_cast<uint32_t>(to - from);
        auto at = static_cast<uint32_t>(from % m_frames);
        uint32_t first = std::min(frames, m_frames - at);
        for (size_t index = 0; index < count; ++index) {
            clear(rings[index], at, first);
            if (frames > first)
                clear(rings[index], 0, frames - first);
        }
        m_zeroed = to;
        m_total += frames;
        return frames;
    }

    // Frames zeroed since start(), for the checks.
    uint64_t total() const { return m_total; }

private:
    static void clear(int16_t* ring, uint32_t from, uint32_t count)
    {
        memset(ring + from, 0, count * sizeof(int16_t));
#ifdef __WIIU__
        DCFlushRange(ring + from, count * sizeof(int16_t));
#endif
    }

    uint32_t m_frames { 0 };
    uint64_t m_zeroed { 0 };
    uint64_t m_total { 0 };
};

} // namespace Media::Audio
