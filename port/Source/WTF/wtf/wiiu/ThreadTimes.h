// Where the console's threads spend their time. With WEBKIT_THREAD_TIMES=<seconds> the memory
// watchdog's thread reads each thread's consumed core time from coreinit's active thread list every
// that many seconds and logs a `threads:` line: each core's busy share, and the threads that took
// the most with the core they're tied to. The tracker is plain C++ with fixed storage and no
// allocation, so the Mac can test it and the watchdog's thread can run it.

#pragma once

#include <cstddef>
#include <cstdint>
#include <cstdio>
#include <cstdlib>
#include <cstring>

namespace Biscotti {

struct ThreadTimesConfig {
    // 0 is off.
    uint32_t seconds { 0 };

    // A value that isn't a whole number leaves it off.
    template<typename Lookup> static ThreadTimesConfig read(Lookup lookup)
    {
        ThreadTimesConfig config;
        const char* text = lookup("WEBKIT_THREAD_TIMES");
        if (text && *text) {
            char* end = nullptr;
            unsigned long value = strtoul(text, &end, 10);
            if (!*end && value <= 3600)
                config.seconds = static_cast<uint32_t>(value);
        }
        return config;
    }
};

struct ThreadSample {
    // Anything that stays the same for the thread's life: its OSThread's address.
    uint32_t key;
    const char* name;
    // The one core its affinity allows, or -1 for more than one.
    int core;
    // coreTimeConsumedNs, which counts what the thread used before it last stopped running.
    uint64_t consumedNs;
};

struct ThreadShare {
    char name[28];
    int core;
    // Thousandths of the period, so 1000 is the whole core.
    uint32_t permille;
};

struct ThreadTimesReport {
    static constexpr size_t kTop = 6;
    uint32_t elapsedMs;
    uint32_t threads;
    // Busy thousandths of each core's period from the threads tied to it, and from the ones that
    // can run on any.
    uint32_t corePermille[3];
    uint32_t anyPermille;
    ThreadShare top[kTop];
    size_t topCount;
};

class ThreadTimes {
public:
    static constexpr size_t kMaxThreads = 96;
    // Under this share a thread isn't named.
    static constexpr uint32_t kNamedFloorPermille = 20;

    // A pass reads every thread: begin, one add each, then finish with the time. The first pass only
    // sets the baseline and returns false.
    void begin()
    {
        for (auto& slot : m_slots)
            slot.seen = false;
        m_threads = 0;
    }

    void add(const ThreadSample& sample)
    {
        ++m_threads;
        Slot* found = nullptr;
        Slot* free = nullptr;
        for (auto& slot : m_slots) {
            if (slot.used && slot.key == sample.key) {
                found = &slot;
                break;
            }
            if (!slot.used && !free)
                free = &slot;
        }
        if (!found) {
            if (!free)
                return;
            // A thread that started since the last pass has used everything it shows in this one.
            found = free;
            found->used = true;
            found->key = sample.key;
            found->lastNs = 0;
        }
        copyName(found->name, sizeof found->name, sample.name);
        found->core = sample.core;
        found->nowNs = sample.consumedNs;
        found->seen = true;
    }

    bool finish(uint64_t nowNs, ThreadTimesReport& out)
    {
        bool primed = m_primed;
        uint64_t elapsed = nowNs > m_lastNs ? nowNs - m_lastNs : 0;
        memset(&out, 0, sizeof out);
        out.threads = m_threads;
        out.elapsedMs = static_cast<uint32_t>(elapsed / 1000000);
        for (auto& slot : m_slots) {
            if (!slot.used)
                continue;
            if (!slot.seen) {
                slot.used = false;
                continue;
            }
            uint64_t delta = slot.nowNs >= slot.lastNs ? slot.nowNs - slot.lastNs : 0;
            slot.lastNs = slot.nowNs;
            if (!primed || !elapsed)
                continue;
            uint32_t permille = static_cast<uint32_t>(delta * 1000 / elapsed);
            if (slot.core >= 0 && slot.core < 3)
                out.corePermille[slot.core] += permille;
            else
                out.anyPermille += permille;
            if (permille >= kNamedFloorPermille)
                insertTop(out, slot, permille);
        }
        m_lastNs = nowNs;
        m_primed = true;
        return primed && elapsed;
    }

private:
    struct Slot {
        bool used { false };
        bool seen { false };
        uint32_t key { 0 };
        char name[28] { };
        int core { -1 };
        uint64_t lastNs { 0 };
        uint64_t nowNs { 0 };
    };

    static void copyName(char* to, size_t size, const char* from)
    {
        if (!from || !*from) {
            snprintf(to, size, "unnamed");
            return;
        }
        snprintf(to, size, "%s", from);
    }

    static void insertTop(ThreadTimesReport& out, const Slot& slot, uint32_t permille)
    {
        size_t at = out.topCount;
        while (at > 0 && out.top[at - 1].permille < permille)
            --at;
        if (at >= ThreadTimesReport::kTop)
            return;
        size_t last = out.topCount < ThreadTimesReport::kTop ? out.topCount : ThreadTimesReport::kTop - 1;
        for (size_t index = last; index > at; --index)
            out.top[index] = out.top[index - 1];
        snprintf(out.top[at].name, sizeof out.top[at].name, "%s", slot.name);
        out.top[at].core = slot.core;
        out.top[at].permille = permille;
        if (out.topCount < ThreadTimesReport::kTop)
            ++out.topCount;
    }

    Slot m_slots[kMaxThreads];
    uint64_t m_lastNs { 0 };
    uint32_t m_threads { 0 };
    bool m_primed { false };
};

// The `threads:` line, into a caller's buffer, in whole-number arithmetic.
inline int formatThreadTimesLine(char* buffer, size_t size, const ThreadTimesReport& r)
{
    int used = snprintf(buffer, size, "threads: busy over %u ms: core 0 %u.%u%%, core 1 %u.%u%%, core 2 %u.%u%%, any core %u.%u%%; %u threads",
        static_cast<unsigned>(r.elapsedMs), r.corePermille[0] / 10, r.corePermille[0] % 10, r.corePermille[1] / 10, r.corePermille[1] % 10,
        r.corePermille[2] / 10, r.corePermille[2] % 10, r.anyPermille / 10, r.anyPermille % 10, static_cast<unsigned>(r.threads));
    for (size_t index = 0; index < r.topCount && used > 0 && static_cast<size_t>(used) < size; ++index) {
        auto& share = r.top[index];
        char core[8];
        if (share.core >= 0)
            snprintf(core, sizeof core, "core %d", share.core);
        else
            snprintf(core, sizeof core, "any");
        used += snprintf(buffer + used, size - used, "%s \"%s\" %s %u.%u%%", index ? "," : "; most:", share.name, core, share.permille / 10, share.permille % 10);
    }
    return used;
}

}
