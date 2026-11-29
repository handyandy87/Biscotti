// The heartbeat board, apart from the console so the Mac test drives it on its own clock.
// Heartbeat.h and Heartbeat.cpp have the console's side: the threads and the switches.
//
// An app's threads go on the board by name, count each pass of their loop and say what they're in
// or waiting on (a padscore call, a lock, a sleep). One thread on each core beats every everyMs and
// logs a line for its core: the threads seen there last, each with its loop count and what it's in.
// The same threads are each other's watchdog: each beat looks at the other cores, and a core whose
// beat is late, or a thread whose loop stopped longer than its own limit, gets a line from the first
// core that still runs, again every kRepeatMs while it lasts, and one when it's back. So after a hang
// the last heartbeat names what each core was doing, and the watchdog names what stopped.
//
// A thread on a counted slot only adds one to its count each pass, with no clock read: the watch
// keeps the time it last saw the count move. That's for a loop that runs every frame.
//
// Only atomics, so a stuck thread can't hold up a beat or a watch, and nothing allocates. While the
// app is in the background (HOME), cores 0 and 1 stop with it, so the watch waits and starts over
// at the return. Times are milliseconds on a clock that doesn't go back; they may wrap.

#pragma once

#include <atomic>
#include <cstdarg>
#include <cstdint>
#include <cstdio>
#include <cstdlib>
#include <cstring>

namespace Present {

namespace HeartbeatTuning {

constexpr int kSlots = 16;
constexpr int kCores = 3;
constexpr uint32_t kEveryMs = 1000;
constexpr uint32_t kLateMs = 3000;
constexpr uint32_t kRepeatMs = 15000;
constexpr uint32_t kMainStallMs = 3000;
constexpr uint32_t kEngineStallMs = 10000;

}

// HEARTBEAT (1 or 0), HEARTBEAT_MS, HEARTBEAT_LATE_MS, HEARTBEAT_MAIN_STALL_MS and
// HEARTBEAT_ENGINE_STALL_MS from env.txt.
struct HeartbeatConfig {
    bool enabled { true };
    uint32_t everyMs { HeartbeatTuning::kEveryMs };
    // A core's beat later than this counts as missing.
    uint32_t lateMs { HeartbeatTuning::kLateMs };
    // How long the main and the engine thread may go without a pass of their loop.
    uint32_t mainStallMs { HeartbeatTuning::kMainStallMs };
    uint32_t engineStallMs { HeartbeatTuning::kEngineStallMs };

    // False for a key that isn't one of these or a value it can't take.
    bool set(const char* key, const char* value)
    {
        auto number = [&](uint32_t& out, uint32_t least) {
            char* end = nullptr;
            unsigned long parsed = strtoul(value, &end, 10);
            if (!*value || *end || parsed < least || parsed > 600000)
                return false;
            out = static_cast<uint32_t>(parsed);
            return true;
        };
        if (!strcmp(key, "HEARTBEAT")) {
            if (strcmp(value, "1") && strcmp(value, "0"))
                return false;
            enabled = value[0] == '1';
            return true;
        }
        if (!strcmp(key, "HEARTBEAT_MS"))
            return number(everyMs, 100);
        if (!strcmp(key, "HEARTBEAT_LATE_MS"))
            return number(lateMs, 500);
        if (!strcmp(key, "HEARTBEAT_MAIN_STALL_MS"))
            return number(mainStallMs, 500);
        if (!strcmp(key, "HEARTBEAT_ENGINE_STALL_MS"))
            return number(engineStallMs, 500);
        return false;
    }
};

class HeartbeatBoard {
public:
    explicit HeartbeatBoard(const HeartbeatConfig& config = HeartbeatConfig())
        : m_config(config)
    {
    }

    const HeartbeatConfig& config() const { return m_config; }
    // Before any thread uses the board.
    void setConfig(const HeartbeatConfig& config) { m_config = config; }

    // A thread onto the board. owner is unique to it (its OSThread); stallMs is the longest a pass
    // of its loop may take. The slot, or -1 when the board is full. name has to stay.
    int add(const char* name, const void* owner, uint32_t stallMs, int core, uint32_t now, bool counted = false)
    {
        for (int index = 0; index < HeartbeatTuning::kSlots; ++index) {
            Slot& slot = m_slots[index];
            int free = kFree;
            if (!slot.state.compare_exchange_strong(free, kSetting))
                continue;
            slot.name.store(name);
            slot.owner.store(owner);
            slot.stallMs.store(stallMs);
            slot.loops.store(0);
            slot.seen.store(0);
            slot.counted.store(counted);
            slot.loopAt.store(now);
            slot.what.store("start");
            slot.whatAt.store(now);
            slot.core.store(core);
            slot.reported.store(0);
            slot.state.store(kLive);
            return index;
        }
        return -1;
    }

    void remove(int index)
    {
        if (valid(index))
            m_slots[index].state.store(kFree);
    }

    int find(const void* owner) const
    {
        for (int index = 0; index < HeartbeatTuning::kSlots; ++index) {
            const Slot& slot = m_slots[index];
            if (slot.state.load() == kLive && slot.owner.load() == owner)
                return index;
        }
        return -1;
    }

    // A pass of the slot's loop, on core.
    void loop(int index, int core, uint32_t now)
    {
        if (!valid(index))
            return;
        Slot& slot = m_slots[index];
        slot.loops.fetch_add(1);
        slot.loopAt.store(now);
        slot.what.store("loop");
        slot.whatAt.store(now);
        slot.core.store(core);
    }

    // A counted slot's count, which its thread adds one to each pass. Null for a slot that isn't one.
    std::atomic<uint32_t>* count(int index)
    {
        if (!valid(index) || m_slots[index].state.load() != kLive || !m_slots[index].counted.load())
            return nullptr;
        return &m_slots[index].loops;
    }

    // What the slot's thread starts now: a call, a wait or a sleep. what has to stay.
    void at(int index, int core, const char* what, uint32_t now)
    {
        if (!valid(index))
            return;
        Slot& slot = m_slots[index];
        slot.what.store(what);
        slot.whatAt.store(now);
        slot.core.store(core);
    }

    // What at() replaced, for putting it back after a call.
    void current(int index, const char*& what, uint32_t& since) const
    {
        what = nullptr;
        since = 0;
        if (!valid(index))
            return;
        what = m_slots[index].what.load();
        since = m_slots[index].whatAt.load();
    }

    void putBack(int index, const char* what, uint32_t since)
    {
        if (!valid(index) || !what)
            return;
        m_slots[index].what.store(what);
        m_slots[index].whatAt.store(since);
    }

    // The beat of core's own heartbeat thread.
    void beat(int core, uint32_t now)
    {
        if (core < 0 || core >= HeartbeatTuning::kCores)
            return;
        m_beats[core].fetch_add(1);
        m_beatAt[core].store(now);
        m_beating[core].store(true);
    }

    // A core's heartbeat thread stopped on purpose (the app's exit), so its silence isn't a hang.
    void quiet(int core)
    {
        if (core >= 0 && core < HeartbeatTuning::kCores)
            m_beating[core].store(false);
    }

    // ProcUI's release and acquire. Back in the foreground every clock starts over.
    void setForeground(bool foreground, uint32_t now)
    {
        if (foreground) {
            for (int core = 0; core < HeartbeatTuning::kCores; ++core) {
                m_beatAt[core].store(now);
                m_coreReported[core].store(0);
            }
            for (Slot& slot : m_slots) {
                slot.loopAt.store(now);
                slot.reported.store(0);
            }
        }
        m_foreground.store(foreground);
    }
    bool foreground() const { return m_foreground.load(); }

    // Core's line: "heartbeat core 1, beat 57: Wiimote input 11320 passes, in KPADReadEx 2 ms; ...".
    void line(int core, uint32_t now, char* out, size_t size) const
    {
        if (!size)
            return;
        size_t used = 0;
        append(out, size, used, "heartbeat core %d, beat %u:", core,
            static_cast<unsigned>(core >= 0 && core < HeartbeatTuning::kCores ? m_beats[core].load() : 0));
        bool any = false;
        for (const Slot& slot : m_slots) {
            if (slot.state.load() != kLive || slot.core.load() != core)
                continue;
            append(out, size, used, "%s %s %u passes, in %s %u ms", any ? ";" : "", slot.name.load(),
                static_cast<unsigned>(slot.loops.load()), slot.what.load(), static_cast<unsigned>(age(now, slot.whatAt.load())));
            any = true;
        }
        if (!any)
            append(out, size, used, " none of the app's threads seen here");
    }

    // From fromCore's heartbeat thread: a line through say for each core whose beat is late and each
    // thread that stopped. The first core to see one says it, again every kRepeatMs while it lasts,
    // and once when it's back. How many were new, which is when the console also lists every thread.
    template<typename Say>
    int watch(int fromCore, uint32_t now, Say&& say)
    {
        if (!m_foreground.load())
            return 0;
        int fresh = 0;
        char text[400];
        for (int core = 0; core < HeartbeatTuning::kCores; ++core) {
            if (core == fromCore || !m_beating[core].load())
                continue;
            uint32_t late = age(now, m_beatAt[core].load());
            std::atomic<uint32_t>& reported = m_coreReported[core];
            if (late <= m_config.lateMs) {
                uint32_t was = reported.load();
                if (was && reported.compare_exchange_strong(was, 0)) {
                    snprintf(text, sizeof text, "watchdog from core %d: core %d beats again", fromCore, core);
                    say(text);
                }
                continue;
            }
            bool first = false;
            if (!claim(reported, now, first))
                continue;
            fresh += first;
            size_t used = 0;
            append(text, sizeof text, used, "watchdog from core %d: core %d's heartbeat is %u ms late, after beat %u", fromCore, core,
                static_cast<unsigned>(late), static_cast<unsigned>(m_beats[core].load()));
            bool any = false;
            for (const Slot& slot : m_slots) {
                if (slot.state.load() != kLive || slot.core.load() != core)
                    continue;
                append(text, sizeof text, used, "%s %s in %s for %u ms after %u passes", any ? ";" : ", its threads:", slot.name.load(),
                    slot.what.load(), static_cast<unsigned>(age(now, slot.whatAt.load())), static_cast<unsigned>(slot.loops.load()));
                any = true;
            }
            say(text);
        }
        for (Slot& slot : m_slots) {
            if (slot.state.load() != kLive)
                continue;
            int core = slot.core.load();
            // A thread on a core whose beat is late is in that core's line.
            if (core >= 0 && core < HeartbeatTuning::kCores && m_beating[core].load() && age(now, m_beatAt[core].load()) > m_config.lateMs)
                continue;
            if (slot.counted.load()) {
                uint32_t loops = slot.loops.load();
                if (loops != slot.seen.load()) {
                    slot.seen.store(loops);
                    slot.loopAt.store(now);
                }
            }
            uint32_t still = age(now, slot.loopAt.load());
            if (still <= slot.stallMs.load()) {
                uint32_t was = slot.reported.load();
                if (was && slot.reported.compare_exchange_strong(was, 0)) {
                    snprintf(text, sizeof text, "watchdog from core %d: %s runs again, %u passes", fromCore, slot.name.load(),
                        static_cast<unsigned>(slot.loops.load()));
                    say(text);
                }
                continue;
            }
            bool first = false;
            if (!claim(slot.reported, now, first))
                continue;
            fresh += first;
            if (slot.counted.load())
                snprintf(text, sizeof text, "watchdog from core %d: %s on core %d stopped %u ms ago after %u passes", fromCore,
                    slot.name.load(), core, static_cast<unsigned>(still), static_cast<unsigned>(slot.loops.load()));
            else
                snprintf(text, sizeof text, "watchdog from core %d: %s on core %d stopped %u ms ago after %u passes, in %s for %u ms",
                    fromCore, slot.name.load(), core, static_cast<unsigned>(still), static_cast<unsigned>(slot.loops.load()),
                    slot.what.load(), static_cast<unsigned>(age(now, slot.whatAt.load())));
            say(text);
        }
        return fresh;
    }

private:
    static constexpr int kFree = 0;
    static constexpr int kSetting = 1;
    static constexpr int kLive = 2;

    struct Slot {
        std::atomic<int> state { kFree };
        std::atomic<const char*> name { nullptr };
        std::atomic<const void*> owner { nullptr };
        std::atomic<uint32_t> stallMs { 0 };
        std::atomic<uint32_t> loops { 0 };
        // The count the watch saw last, for a counted slot.
        std::atomic<uint32_t> seen { 0 };
        std::atomic<bool> counted { false };
        std::atomic<uint32_t> loopAt { 0 };
        std::atomic<const char*> what { nullptr };
        std::atomic<uint32_t> whatAt { 0 };
        std::atomic<int> core { -1 };
        // When it was last said to have stopped, 0 when it wasn't.
        std::atomic<uint32_t> reported { 0 };
    };

    static bool valid(int index) { return index >= 0 && index < HeartbeatTuning::kSlots; }

    // Milliseconds from then to now, 0 when then was stored after now was read.
    static uint32_t age(uint32_t now, uint32_t then)
    {
        int32_t difference = static_cast<int32_t>(now - then);
        return difference > 0 ? static_cast<uint32_t>(difference) : 0;
    }

    // Whether this watch says it now: the first time, or kRepeatMs after the last time. A core that
    // loses the race to another leaves it to that one.
    static bool claim(std::atomic<uint32_t>& reported, uint32_t now, bool& first)
    {
        uint32_t stamp = now ? now : 1;
        uint32_t was = reported.load();
        if (was && age(now, was) < HeartbeatTuning::kRepeatMs)
            return false;
        if (!reported.compare_exchange_strong(was, stamp))
            return false;
        first = !was;
        return true;
    }

    static void append(char* out, size_t size, size_t& used, const char* format, ...) __attribute__((format(printf, 4, 5)))
    {
        if (used >= size - 1)
            return;
        va_list args;
        va_start(args, format);
        int wrote = vsnprintf(out + used, size - used, format, args);
        va_end(args);
        if (wrote > 0)
            used = used + static_cast<size_t>(wrote) < size ? used + static_cast<size_t>(wrote) : size - 1;
    }

    HeartbeatConfig m_config;
    Slot m_slots[HeartbeatTuning::kSlots];
    std::atomic<uint32_t> m_beats[HeartbeatTuning::kCores] { };
    std::atomic<uint32_t> m_beatAt[HeartbeatTuning::kCores] { };
    std::atomic<bool> m_beating[HeartbeatTuning::kCores] { };
    std::atomic<uint32_t> m_coreReported[HeartbeatTuning::kCores] { };
    std::atomic<bool> m_foreground { true };
};

}
