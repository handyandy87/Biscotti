// How far a looping voice has played, from reads of its loop count and offset. It keeps the
// furthest good read and throws out one that can't be right, so a single bad read doesn't hold
// the clock for good.

#pragma once

#include <algorithm>
#include <cstdint>

namespace Media {

class AudioPosition {
public:
    // Most laps a read may be past the last good one. A lap is a third of a second, so this is
    // about 20 s between two reads.
    static constexpr uint32_t kMostLaps = 64;

    // Frames played per a read of the loop count and offset, on a ring of ringFrames. A read with
    // an offset off the end of the ring, or a loop count that went back or jumped, is counted and
    // left out, and the furthest good position stays.
    uint64_t take(uint32_t loops, uint32_t offset, uint32_t ringFrames)
    {
        if (offset >= ringFrames || loops < m_loops || loops - m_loops > kMostLaps) {
            ++m_ignored;
            m_lastIgnored = { loops, offset };
            return m_played;
        }
        m_loops = loops;
        m_played = std::max(m_played, static_cast<uint64_t>(loops) * ringFrames + offset);
        return m_played;
    }

    uint64_t played() const { return m_played; }
    // Reads left out in all, and the most recent one's loop count and offset.
    unsigned ignored() const { return m_ignored; }
    uint32_t lastIgnoredLaps() const { return m_lastIgnored.laps; }
    uint32_t lastIgnoredOffset() const { return m_lastIgnored.offset; }

    // For a new output, whose voices start at the top of their rings. The count of reads left out
    // stays.
    void restart()
    {
        m_loops = 0;
        m_played = 0;
    }

private:
    struct Read {
        uint32_t laps { 0 };
        uint32_t offset { 0 };
    };

    uint32_t m_loops { 0 };
    uint64_t m_played { 0 };
    unsigned m_ignored { 0 };
    Read m_lastIgnored;
};

} // namespace Media
