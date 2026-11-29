// How busy a core is, from a thread at the lowest priority on it that does nothing but read the
// time base. While nothing else wants the core that thread has it, so its reads come a loop's
// length apart. A gap longer than the threshold is time something else had the core: another
// thread, an interrupt, or the system. Busy is the interval less the time between close reads.
// The threshold comes from the loop's own shortest step, measured when the thread starts. Only the
// arithmetic is here; ThreadWatch runs the threads on the console.

#pragma once

#include <cstdint>

namespace Media {

// One counting thread's side. Ticks are the time base's, whatever its rate. The thread stores to it
// all the time its core is idle, so it gets 64 bytes of its own, away from other cores' atomics.
class alignas(64) IdleCount {
public:
    // The steps the calibration looks at before it counts anything.
    static constexpr uint32_t kCalibrationSteps = 4096;
    // A gap is busy past this many of the loop's shortest steps.
    static constexpr uint32_t kStepsPerGap = 16;

    // floorTicks is the shortest threshold, about 1 us, so a loop that reads the time base in a
    // tick or two doesn't make every cache miss look busy.
    explicit IdleCount(uint32_t floorTicks)
        : m_floor(floorTicks)
    {
    }

    // One read of the time base.
    void step(uint64_t now)
    {
        if (!m_started) {
            m_started = true;
            m_last = now;
            return;
        }
        uint64_t gap = now > m_last ? now - m_last : 0;
        m_last = now;
        if (m_calibrating) {
            if (gap && (!m_shortest || gap < m_shortest))
                m_shortest = gap;
            if (++m_steps >= kCalibrationSteps) {
                uint64_t threshold = m_shortest * kStepsPerGap;
                m_threshold = static_cast<uint32_t>(threshold > m_floor ? (threshold > 0xffffffffu ? 0xffffffffu : threshold) : m_floor);
                m_calibrating = false;
            }
            return;
        }
        if (gap <= m_threshold)
            m_idle += static_cast<uint32_t>(gap);
    }

    bool calibrated() const { return !m_calibrating; }
    uint64_t shortestStep() const { return m_shortest; }
    uint32_t threshold() const { return m_threshold; }
    // Idle ticks so far, wrapping at 2^32. One aligned 32-bit word, so a reader on another core
    // always sees a whole value.
    uint32_t idle() const { return m_idle; }

private:
    uint32_t m_floor;
    bool m_started { false };
    bool m_calibrating { true };
    uint32_t m_steps { 0 };
    uint64_t m_shortest { 0 };
    uint32_t m_threshold { 0 };
    uint64_t m_last { 0 };
    volatile uint32_t m_idle { 0 };
};
static_assert(sizeof(IdleCount) == 64, "IdleCount has to fill its 64 bytes alone");

// The reporter's side: busy percent over the interval between two looks at a core's idle count.
class CoreShare {
public:
    // idle is IdleCount::idle() and now the time base, both read at the look. Below 0 when there's
    // nothing to say: the first look, an interval of 0, or one of 2^32 ticks or more, where the
    // idle count may have wrapped past the last look.
    int look(uint32_t idle, uint64_t now)
    {
        bool had = m_looked;
        uint32_t lastIdle = m_idle;
        uint64_t lastAt = m_at;
        m_looked = true;
        m_idle = idle;
        m_at = now;
        if (!had || now <= lastAt || now - lastAt >= (1ull << 32))
            return -1;
        return busyPercent(idle - lastIdle, now - lastAt);
    }

    // Rounded to the nearest percent. Idle over the interval, from a late look, counts as 0 busy.
    static int busyPercent(uint32_t idle, uint64_t interval)
    {
        if (!interval)
            return -1;
        if (idle >= interval)
            return 0;
        return static_cast<int>(((interval - idle) * 100 + interval / 2) / interval);
    }

private:
    bool m_looked { false };
    uint32_t m_idle { 0 };
    uint64_t m_at { 0 };
};

} // namespace Media
