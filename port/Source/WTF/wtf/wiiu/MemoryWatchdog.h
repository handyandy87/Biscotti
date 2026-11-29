// The memory watchdog. A thread off the engine's core reads malloc's bytes in use once a second and
// logs a `memory:` line every WEBKIT_MEMORY_LOG_S seconds (default 10 at debug, otherwise 0). With
// WEBKIT_MEMORY_PRESSURE=1 it also asks the engine thread for a release at two lines under a budget:
//   WEBKIT_MEMORY_BUDGET_MIB  the budget, default 600
//   WEBKIT_MEMORY_SOFT_MIB    soft release, default 60 percent of the budget
//   WEBKIT_MEMORY_HARD_MIB    hard release, default 85 percent of the budget
// MEMORY_STATS_WALK=1 adds a `memory: heap` line after each of those, from a walk of malloc's chunks
// (wiiu_malloc_survey, with interrupts off for tens of milliseconds, so it's for diagnosing).
// Each release waits 30 s after the last one at its level or above. After a hard release that leaves
// the app over the hard line, the app's exhausted handler runs.
// The memory guard, on unless WEBKIT_MEMORY_GUARD=0, stops the running script before malloc's heap
// is full, since JavaScriptCore can't get past a failed cell allocation. A thread checks every 100 ms
// and stops it at the guard line or when a request took malloc's reserve:
//   WEBKIT_MEMORY_GUARD_MIB    how far under the end of malloc's heap the line sits, default 48
//   WEBKIT_MEMORY_RESERVE_MIB  the reserve, default 16, 0 for none
// Then the engine thread runs a hard release and the exhausted handler.
// A `gc:` line for each collection that held the script for WEBKIT_GC_LOG_MS or longer (default 20 at debug,
// 0 logs every one, a number past what a page can take, like 99999999, turns it off): the kind, how
// long it took, the JS heap before and after, and malloc in use after. Two clock reads per
// collection and a line only for the slow ones. Off by default below debug.
// A `memory: by kind` line (MemoryBreakdown.cpp) goes out 3 s after the engine starts, when the
// watchdog sees the soft or hard line crossed with WEBKIT_MEMORY_PRESSURE off, and before and after
// releases with it on. WEBKIT_MEMORY_BREAKDOWN=1 adds one every WEBKIT_MEMORY_LOG_S seconds, 0
// turns them all off. Event lines default on only at debug.
// The policies, the configs and the lines have no OS calls, so the Mac can test them.

#pragma once

#include <cstdint>
#include <cstdio>
#include <cstdlib>

namespace Biscotti {

enum class MemoryLevel : uint32_t { None, Soft, Hard };

constexpr uint64_t kMiB = 1024 * 1024;

struct MemoryWatchdogConfig {
    uint32_t budgetMiB { 600 };
    uint32_t softMiB { 360 };
    uint32_t hardMiB { 510 };
    uint32_t logSeconds { 10 };
    bool pressure { false };
    bool survey { false };

    // lookup is getenv on the console. A value that isn't a whole number keeps the default. The hard
    // line never sits under the soft one.
    template<typename Lookup> static MemoryWatchdogConfig read(Lookup lookup, bool debugLogging = true)
    {
        MemoryWatchdogConfig config;
        config.logSeconds = debugLogging ? 10 : 0;
        auto number = [&](const char* name, uint32_t& out) {
            const char* text = lookup(name);
            if (!text || !*text)
                return false;
            char* end = nullptr;
            unsigned long value = strtoul(text, &end, 10);
            if (*end || value > 0xffffffffUL)
                return false;
            out = static_cast<uint32_t>(value);
            return true;
        };
        number("WEBKIT_MEMORY_BUDGET_MIB", config.budgetMiB);
        config.softMiB = config.budgetMiB * 60 / 100;
        config.hardMiB = config.budgetMiB * 85 / 100;
        number("WEBKIT_MEMORY_SOFT_MIB", config.softMiB);
        number("WEBKIT_MEMORY_HARD_MIB", config.hardMiB);
        if (config.hardMiB < config.softMiB)
            config.hardMiB = config.softMiB;
        number("WEBKIT_MEMORY_LOG_S", config.logSeconds);
        const char* pressure = lookup("WEBKIT_MEMORY_PRESSURE");
        config.pressure = pressure && pressure[0] == '1' && !pressure[1];
        const char* survey = lookup("MEMORY_STATS_WALK");
        config.survey = survey && survey[0] == '1' && !survey[1];
        return config;
    }
};

// Which release a reading calls for. A level is entered at its line and left only below the line by
// the margin (2 percent of the budget, at least 1 MiB), so a heap that sits on a line doesn't flap.
// While entered, a level's release runs on entry and again every 30 s; a hard release counts for the
// soft level too. Times are seconds on any steady clock.
class MemoryWatchdogPolicy {
public:
    static constexpr double kSpacingSeconds = 30;

    explicit MemoryWatchdogPolicy(const MemoryWatchdogConfig& config)
        : m_soft(config.softMiB * kMiB)
        , m_hard(config.hardMiB * kMiB)
        , m_margin(config.budgetMiB * kMiB / 50 > kMiB ? config.budgetMiB * kMiB / 50 : kMiB)
        , m_logSeconds(config.logSeconds)
    {
    }

    MemoryLevel check(uint64_t inUse, double now)
    {
        m_level = levelFor(inUse);
        if (m_level == MemoryLevel::Hard && due(m_lastHard, now)) {
            m_lastHard = m_lastSoft = now;
            return MemoryLevel::Hard;
        }
        if (m_level >= MemoryLevel::Soft && due(m_lastSoft, now) && due(m_lastHard, now)) {
            m_lastSoft = now;
            return MemoryLevel::Soft;
        }
        return MemoryLevel::None;
    }

    // True once every logSeconds, the first check included. Never with logSeconds 0.
    bool logDue(double now)
    {
        if (!m_logSeconds || (m_loggedAt >= 0 && now - m_loggedAt < m_logSeconds))
            return false;
        m_loggedAt = now;
        return true;
    }

    MemoryLevel level() const { return m_level; }
    uint64_t hardLine() const { return m_hard; }

private:
    MemoryLevel levelFor(uint64_t inUse) const
    {
        if (inUse >= m_hard || (m_level == MemoryLevel::Hard && inUse + m_margin >= m_hard))
            return MemoryLevel::Hard;
        if (inUse >= m_soft || (m_level >= MemoryLevel::Soft && inUse + m_margin >= m_soft))
            return MemoryLevel::Soft;
        return MemoryLevel::None;
    }

    static bool due(double last, double now) { return last < 0 || now - last >= kSpacingSeconds; }

    uint64_t m_soft;
    uint64_t m_hard;
    uint64_t m_margin;
    uint32_t m_logSeconds;
    MemoryLevel m_level { MemoryLevel::None };
    double m_lastSoft { -1 };
    double m_lastHard { -1 };
    double m_loggedAt { -1 };
};

struct MemoryGuardConfig {
    bool on { true };
    uint32_t headroomMiB { 48 };
    uint32_t reserveMiB { 16 };

    // Same lookup and number rules as the watchdog's config. Anything but 0 leaves the guard on.
    template<typename Lookup> static MemoryGuardConfig read(Lookup lookup)
    {
        MemoryGuardConfig config;
        auto number = [&](const char* name, uint32_t& out) {
            const char* text = lookup(name);
            if (!text || !*text)
                return;
            char* end = nullptr;
            unsigned long value = strtoul(text, &end, 10);
            if (!*end && value <= 0xffffffffUL)
                out = static_cast<uint32_t>(value);
        };
        const char* on = lookup("WEBKIT_MEMORY_GUARD");
        config.on = !(on && on[0] == '0' && !on[1]);
        number("WEBKIT_MEMORY_GUARD_MIB", config.headroomMiB);
        number("WEBKIT_MEMORY_RESERVE_MIB", config.reserveMiB);
        return config;
    }

    // The line for a heap of heapBytes: its end less the headroom, or 0 (never) when that's all of it.
    uint64_t line(uint64_t heapBytes) const
    {
        uint64_t headroom = headroomMiB * kMiB;
        return heapBytes > headroom ? heapBytes - headroom : 0;
    }
};

enum class MemoryStop : uint32_t { None, Line, Reserve };

// When the guard stops the script. At the line, and for every reserve release the guard hasn't seen.
// After a stop it stops again every second while over the line, until the engine thread says it
// handled one. Then it waits for the app to get under the line by the rearm margin before the line
// counts again, so a page that holds its memory after a stop isn't stopped over and over. A reserve
// release stops it in any state.
class MemoryGuardPolicy {
public:
    static constexpr double kRepeatSeconds = 1;
    static constexpr uint64_t kRearmMargin = 16 * kMiB;

    MemoryGuardPolicy(uint64_t line, uint64_t reserveReleases)
        : m_line(line)
        , m_releases(reserveReleases)
    {
    }

    MemoryStop check(uint64_t inUse, uint64_t reserveReleases, double now)
    {
        bool over = m_line && inUse >= m_line;
        if (reserveReleases != m_releases) {
            m_releases = reserveReleases;
            return stop(MemoryStop::Reserve, now);
        }
        if (m_state == State::Handled && (!m_line || inUse + kRearmMargin < m_line))
            m_state = State::Armed;
        if (m_state == State::Armed && over)
            return stop(MemoryStop::Line, now);
        if (m_state == State::Stopping && over && now - m_stoppedAt >= kRepeatSeconds)
            return stop(MemoryStop::Line, now);
        return MemoryStop::None;
    }

    // The engine thread ran its release for a stop.
    void handled()
    {
        if (m_state == State::Stopping)
            m_state = State::Handled;
    }

    bool armed() const { return m_state == State::Armed; }
    uint64_t line() const { return m_line; }

private:
    enum class State { Armed, Stopping, Handled };

    MemoryStop stop(MemoryStop why, double now)
    {
        m_state = State::Stopping;
        m_stoppedAt = now;
        return why;
    }

    uint64_t m_line;
    uint64_t m_releases;
    State m_state { State::Armed };
    double m_stoppedAt { -1 };
};

struct MemoryReading {
    uint32_t inUse;
    // The heap block's size less inUse: every free chunk at any size, and the end of the block malloc
    // hasn't grown into. Not what a request can get.
    uint32_t mem2Free;
    uint32_t jsHeap;
    uint32_t collections;
    uint32_t peak;
    uint32_t softCount;
    uint32_t hardCount;
    uint32_t lastFreed;
    uint32_t slowestCheckUs;
};

// malloc's chunks, from wiiu_malloc_survey: what it has taken from the block (arena), the unused end
// of that (top), the free chunks (count, bytes, bytes in those under 32 KiB, the largest, and those
// from 15 to 17 KiB, the hole a 16 KiB aligned block leaves), and the block pool's slabs and free blocks.
struct HeapReading {
    uint32_t arena;
    uint32_t top;
    uint32_t freeChunks;
    uint32_t freeBytes;
    uint32_t freeUnder32K;
    uint32_t largest;
    uint32_t holes16K;
    uint32_t poolSlabs;
    uint32_t poolFree;
};

// Bytes as MiB with one decimal, in whole-number arithmetic: newlib's float formatting allocates.
struct MiBText {
    unsigned whole;
    unsigned tenth;
};

inline MiBText mib(uint64_t bytes)
{
    uint64_t tenths = (bytes * 10 + kMiB / 2) / kMiB;
    return { static_cast<unsigned>(tenths / 10), static_cast<unsigned>(tenths % 10) };
}

// The trend line, into a caller's buffer.
inline int formatMemoryLine(char* buffer, size_t size, const MemoryReading& r)
{
    MiBText inUse = mib(r.inUse), mem2 = mib(r.mem2Free), js = mib(r.jsHeap), peak = mib(r.peak), freed = mib(r.lastFreed);
    return snprintf(buffer, size,
        "memory: in use %u.%u MiB, MEM2 free %u.%u MiB, JS heap %u.%u MiB, collections %u, peak %u.%u MiB, soft %u, hard %u, last freed %u.%u MiB, check %u us",
        inUse.whole, inUse.tenth, mem2.whole, mem2.tenth, js.whole, js.tenth, static_cast<unsigned>(r.collections),
        peak.whole, peak.tenth, static_cast<unsigned>(r.softCount), static_cast<unsigned>(r.hardCount), freed.whole, freed.tenth,
        static_cast<unsigned>(r.slowestCheckUs));
}

// The heap line, into a caller's buffer.
inline int formatHeapLine(char* buffer, size_t size, const HeapReading& r)
{
    MiBText arena = mib(r.arena), freeBytes = mib(r.freeBytes), under = mib(r.freeUnder32K);
    return snprintf(buffer, size,
        "memory: heap arena %u.%u MiB, top %u KiB, free %u.%u MiB in %u chunks, under 32 KiB %u.%u MiB, 15-17 KiB holes %u, largest %u KiB, pool %u slabs %u blocks free",
        arena.whole, arena.tenth, static_cast<unsigned>(r.top / 1024), freeBytes.whole, freeBytes.tenth, static_cast<unsigned>(r.freeChunks),
        under.whole, under.tenth, static_cast<unsigned>(r.holes16K), static_cast<unsigned>(r.largest / 1024), static_cast<unsigned>(r.poolSlabs),
        static_cast<unsigned>(r.poolFree));
}

// One collection, from the collector's observer: how long it ran and the JS heap's size either side.
struct CollectionReading {
    bool full;
    uint32_t pauseMs;
    uint32_t heapBefore;
    uint32_t heapAfter;
    uint32_t mallocInUse;
    uint32_t number;
    uint32_t totalMs;
};

// Which collections get a `gc:` line.
struct CollectionLogConfig {
    uint32_t minMs { 20 };
    bool enabled { true };

    template<typename Lookup> static CollectionLogConfig read(Lookup lookup, bool debugLogging = true)
    {
        CollectionLogConfig config;
        config.enabled = debugLogging;
        const char* text = lookup("WEBKIT_GC_LOG_MS");
        if (text && *text) {
            char* end = nullptr;
            unsigned long value = strtoul(text, &end, 10);
            if (!*end && value <= 0xffffffffUL) {
                config.minMs = static_cast<uint32_t>(value);
                config.enabled = true;
            }
        }
        return config;
    }

    bool logs(uint32_t pauseMs) const { return enabled && pauseMs >= minMs; }
};

// The `gc:` line, into a caller's buffer.
inline int formatCollectionLine(char* buffer, size_t size, const CollectionReading& r)
{
    MiBText before = mib(r.heapBefore), after = mib(r.heapAfter), malloced = mib(r.mallocInUse);
    return snprintf(buffer, size, "gc: %s collection took %u ms, JS heap %u.%u -> %u.%u MiB, malloc %u.%u MiB, collection %u, %u ms in all",
        r.full ? "full" : "eden", static_cast<unsigned>(r.pauseMs), before.whole, before.tenth, after.whole, after.tenth, malloced.whole,
        malloced.tenth, static_cast<unsigned>(r.number), static_cast<unsigned>(r.totalMs));
}

// Why a `memory: by kind` line is going out.
enum class BreakdownWhy : uint32_t { None, Start, SoftLine, HardLine, BeforeRelease, AfterRelease, Periodic };

inline const char* breakdownWhyName(BreakdownWhy why)
{
    switch (why) {
    case BreakdownWhy::Start:
        return "after start";
    case BreakdownWhy::SoftLine:
        return "soft line crossed";
    case BreakdownWhy::HardLine:
        return "hard line crossed";
    case BreakdownWhy::BeforeRelease:
        return "before a release";
    case BreakdownWhy::AfterRelease:
        return "after a release";
    case BreakdownWhy::Periodic:
        return "periodic";
    case BreakdownWhy::None:
        break;
    }
    return "";
}

struct MemoryBreakdownConfig {
    bool events { true };
    bool periodic { false };

    // 0 turns the lines off, 1 adds the periodic one, anything else leaves the events.
    template<typename Lookup> static MemoryBreakdownConfig read(Lookup lookup, bool debugLogging = true)
    {
        MemoryBreakdownConfig config;
        config.events = debugLogging;
        const char* text = lookup("WEBKIT_MEMORY_BREAKDOWN");
        if (text && text[0] && !text[1]) {
            config.events = text[0] != '0';
            config.periodic = text[0] == '1';
        }
        return config;
    }
};

// When the engine thread logs the by-kind line, asked every frame with whatever the watchdog or a
// release requested since. The start line waits startSeconds from the first ask.
class BreakdownSchedule {
public:
    static constexpr double kStartSeconds = 3;

    BreakdownSchedule(const MemoryBreakdownConfig& config, uint32_t periodSeconds)
        : m_config(config)
        , m_period(periodSeconds)
    {
    }

    BreakdownWhy next(double now, BreakdownWhy requested)
    {
        if (!m_config.events)
            return BreakdownWhy::None;
        if (m_began < 0)
            m_began = now;
        if (requested != BreakdownWhy::None) {
            m_lastAt = now;
            return requested;
        }
        if (!m_started && now - m_began >= kStartSeconds) {
            m_started = true;
            m_lastAt = now;
            return BreakdownWhy::Start;
        }
        if (m_started && m_config.periodic && m_period && now - m_lastAt >= m_period) {
            m_lastAt = now;
            return BreakdownWhy::Periodic;
        }
        return BreakdownWhy::None;
    }

private:
    MemoryBreakdownConfig m_config;
    uint32_t m_period;
    double m_began { -1 };
    double m_lastAt { 0 };
    bool m_started { false };
};

// The running watchdog, in MemoryWatchdogWiiU.cpp.

// What the engine thread runs for a level. It returns with the memory released, since the watchdog
// reads what's in use right after.
using MemoryRelease = void (*)(MemoryLevel);

// Starts the thread once, on the engine thread, after env.txt is in the environment. Logs the config.
void memoryWatchdogStart(MemoryRelease);
// Ends the thread and waits for it. For exit.
void memoryWatchdogStop();
// On the engine thread with no JavaScript running: runs a release the watchdog asked for, if any.
// One load when there's none.
void memoryWatchdogService();
// A collection ended, with the JS heap at heapBytes. From whichever thread finishes collections.
void memoryWatchdogCollected(uint64_t heapBytes);
// A collection's start and end, from whichever thread runs it. Logs the `gc:` line when it took long
// enough. heapBytes is the JS heap's size at the start, and at the end.
void memoryWatchdogCollectionStarted(uint64_t heapBytes);
void memoryWatchdogCollectionEnded(bool full, uint64_t heapBytes);
// What the watchdog wants the by-kind line for since the last call, and None otherwise. Engine thread.
BreakdownWhy memoryWatchdogTakeBreakdownRequest();
// Runs on the engine thread when a hard release leaves the app over the hard line, and after the
// release for a guard stop. Without one the watchdog logs `memory: exhausted` and nothing else happens.
void memoryWatchdogSetExhaustedHandler(void (*)());
// What the guard's thread calls to stop the running script. It has to be safe to call from another
// thread and with no script running. Without one a stop only gets the release and the handler.
void memoryGuardSetStop(void (*)());
// Guard stops so far.
uint32_t memoryGuardStops();
// Releases run so far at each level, and whether the last hard one left the app over the line.
uint32_t memoryWatchdogReleases(MemoryLevel);
bool memoryWatchdogExhausted();

} // namespace Biscotti
