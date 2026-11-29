// What AUDIO_SOUND_TRACE=1 keeps for the UI sound bank: a check of each sound's first and last samples, its
// peak, a play still waiting for its end, and the holds a 1 ms alarm saw on its core. Plain
// numbers, so the Mac checks it.
//
// Internal.

#pragma once

#include <atomic>
#include <cstddef>
#include <cstdint>
#include <cstdlib>
#include <vector>

namespace Present::SoundTrace {

// AUDIO_SOUND_TRACE=1 turns the trace on. Off otherwise.
inline bool wanted()
{
    const char* value = getenv("AUDIO_SOUND_TRACE");
    return value && atoi(value) > 0;
}

// Samples checked at each end of a sound.
constexpr uint32_t kCheckFrames = 64;

// FNV-1a over the first and the last kCheckFrames samples, so a write over either end changes it.
inline uint32_t check(const int16_t* samples, uint32_t frames)
{
    uint32_t hash = 2166136261u;
    auto add = [&](uint32_t from, uint32_t to) {
        for (uint32_t index = from; index < to; ++index) {
            uint16_t sample = static_cast<uint16_t>(samples[index]);
            hash = (hash ^ (sample & 0xff)) * 16777619u;
            hash = (hash ^ (sample >> 8)) * 16777619u;
        }
    };
    uint32_t head = frames < kCheckFrames ? frames : kCheckFrames;
    add(0, head);
    add(frames > kCheckFrames ? frames - kCheckFrames : head, frames);
    return hash;
}

inline uint32_t peak(const int16_t* samples, uint32_t frames)
{
    uint32_t most = 0;
    for (uint32_t index = 0; index < frames; ++index) {
        uint32_t size = static_cast<uint32_t>(std::abs(static_cast<int>(samples[index])));
        most = size > most ? size : most;
    }
    return most;
}

// A play waiting for its end, on the frame watch's microsecond clock.
struct Play {
    int sound { 0 };
    unsigned voice { 0 };
    uint32_t start { 0 };
    uint32_t end { 0 };
};

// What the alarm saw when it came late: how long since the one before, where the code it interrupted
// was, and the return addresses on that code's stack.
struct Hold {
    uint32_t micros { 0 };
    uint32_t at { 0 };
    uint32_t where { 0 };
    uint32_t lr { 0 };
    uint32_t callers[4] { };
};

// Written from the alarm's callback, read now and then from another thread: one writer, one reader.
// A slot is the writer's until m_written passes it and the reader's until m_read does, so neither
// touches one the other holds. When the reader hasn't taken kKept, a new hold is dropped and
// counted, and the callback never waits.
class Holds {
public:
    static constexpr size_t kKept = 16;

    // From the callback: the time now in microseconds, and the interrupted code when it's late.
    // Returns true when the gap since the last call counts as a hold, so the caller fills where.
    bool tick(uint32_t now, uint32_t lateMicros)
    {
        bool late = m_started && now - m_last > lateMicros;
        if (late)
            m_pending = { now - m_last, now, 0, 0, { } };
        m_last = now;
        m_started = true;
        return late;
    }
    void keep(const Hold& hold)
    {
        uint32_t written = m_written.load(std::memory_order_relaxed);
        if (written - m_read.load(std::memory_order_acquire) >= kKept) {
            m_dropped.fetch_add(1, std::memory_order_relaxed);
            return;
        }
        m_kept[written % kKept] = hold;
        m_written.store(written + 1, std::memory_order_release);
    }
    Hold& pending() { return m_pending; }

    // From the reader: the holds written since the last call, at most kKept.
    std::vector<Hold> take()
    {
        std::vector<Hold> holds;
        uint32_t written = m_written.load(std::memory_order_acquire);
        uint32_t read = m_read.load(std::memory_order_relaxed);
        for (uint32_t index = read; index != written; ++index)
            holds.push_back(m_kept[index % kKept]);
        m_read.store(written, std::memory_order_release);
        return holds;
    }
    // Holds the writer dropped since the start, the reader being kKept behind.
    uint32_t dropped() const { return m_dropped.load(std::memory_order_relaxed); }

private:
    Hold m_kept[kKept];
    Hold m_pending;
    std::atomic<uint32_t> m_written { 0 };
    std::atomic<uint32_t> m_read { 0 };
    std::atomic<uint32_t> m_dropped { 0 };
    uint32_t m_last { 0 };
    bool m_started { false };
};

// The return addresses on a PowerPC stack from sp, following the back chain: each frame's first
// word is the caller's sp, and the word after the caller's frame start is the return address
// saved there. read gives a word or false for an address it won't touch.
template<typename Read>
unsigned walk(uint32_t sp, Read read, uint32_t* callers, unsigned most)
{
    unsigned count = 0;
    while (count < most) {
        uint32_t next = 0;
        uint32_t lr = 0;
        if (sp & 7 || !read(sp, next) || next <= sp || next - sp > 0x10000 || !read(next + 4, lr))
            break;
        callers[count++] = lr;
        sp = next;
    }
    return count;
}

} // namespace Present::SoundTrace
