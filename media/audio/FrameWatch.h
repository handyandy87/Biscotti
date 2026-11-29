// How regularly AX's frames come, from a frame callback that stamps each one. AX makes a frame
// every 3 ms on the core it started on, and every voice, a sound played straight from memory too,
// goes out through those frames, so a frame that comes late is a gap or a slip in everything
// playing. The callback is the only writer and a reader on another thread takes a report now and
// then. Plain numbers, so the Mac checks it.

#pragma once

#include <cstdint>

namespace Media::Audio {

class FrameWatch {
public:
    // A gap between frames longer than this many frame times counts as late.
    static constexpr uint32_t kLateFrames = 2;

    struct Report {
        uint32_t frames { 0 };
        uint32_t late { 0 };
        uint32_t worstMicros { 0 };
        int core { -1 };
    };

    // From the frame callback: the time now in microseconds, the frame time and the core.
    void frame(uint32_t now, uint32_t frameMicros, int core)
    {
        if (m_ack != m_seenAck) {
            m_seenAck = m_ack;
            m_worst = 0;
        }
        if (m_frames) {
            uint32_t gap = now - m_last;
            if (gap > frameMicros * kLateFrames) {
                m_late = m_late + 1;
                m_gaps[m_gapCount % kGaps] = { now, gap };
                m_gapCount = m_gapCount + 1;
            }
            if (gap > m_worst)
                m_worst = gap;
        }
        m_last = now;
        m_core = core;
        m_frames = m_frames + 1;
    }

    // From anyone: every frame stamped so far.
    uint32_t total() const { return m_frames; }

    // From anyone: frames, late frames and the worst gap since the last call. The worst gap can
    // miss a frame that lands while this runs.
    Report take()
    {
        Report report;
        uint32_t frames = m_frames;
        uint32_t late = m_late;
        report.frames = frames - m_takenFrames;
        report.late = late - m_takenLate;
        report.worstMicros = m_worst;
        report.core = m_core;
        m_takenFrames = frames;
        m_takenLate = late;
        m_ack = m_ack + 1;
        return report;
    }

    // The late gaps that overlap from to to, in the same microseconds, out of the last kGaps. A
    // gap the callback writes while this reads can come out torn.
    struct Gaps {
        uint32_t count { 0 };
        uint32_t worstMicros { 0 };
    };
    Gaps during(uint32_t from, uint32_t to) const
    {
        Gaps gaps;
        uint32_t written = m_gapCount;
        for (uint32_t index = written > kGaps ? written - kGaps : 0; index < written; ++index) {
            const Gap& gap = m_gaps[index % kGaps];
            // Differences, so the overlap test holds across the 32-bit wrap.
            if (static_cast<int32_t>(gap.end - from) <= 0 || static_cast<int32_t>(gap.end - gap.micros - to) >= 0)
                continue;
            gaps.count = gaps.count + 1;
            gaps.worstMicros = gap.micros > gaps.worstMicros ? gap.micros : gaps.worstMicros;
        }
        return gaps;
    }

    // How many late gaps during() keeps.
    static constexpr uint32_t kGaps = 32;

private:
    struct Gap {
        uint32_t end { 0 };
        uint32_t micros { 0 };
    };
    Gap m_gaps[kGaps];
    volatile uint32_t m_gapCount { 0 };
    // The callback's.
    volatile uint32_t m_frames { 0 };
    volatile uint32_t m_late { 0 };
    volatile uint32_t m_worst { 0 };
    volatile int m_core { -1 };
    volatile uint32_t m_seenAck { 0 };
    uint32_t m_last { 0 };
    // The reader's.
    volatile uint32_t m_ack { 0 };
    uint32_t m_takenFrames { 0 };
    uint32_t m_takenLate { 0 };
};

} // namespace Media::Audio
