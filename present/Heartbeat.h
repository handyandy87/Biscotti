// The heartbeat on the console: HeartbeatBoard.h's board, a heartbeat thread pinned to each core,
// and the calls an app's threads make to be on it. Every call does nothing before start() and after
// stop(), so a thread that marks itself costs one load in an app that never starts it, and a thread
// that adds itself before start() isn't on the board.
//
// Switches from the environment (env.txt): HEARTBEAT=0 starts nothing, HEARTBEAT_MS (1000),
// HEARTBEAT_LATE_MS (3000), HEARTBEAT_MAIN_STALL_MS (3000) and HEARTBEAT_ENGINE_STALL_MS (10000).
// The heartbeat threads take row HEARTBEAT's priority and core: any core puts one on each, and a
// core number puts one on that core only.
//
// When a watch finds something new, the line comes with a list of every thread but Cafe OS's own:
// its state, cores, priority, pc and lr, and the queue or mutex it waits on with the mutex's holder.
//
// Internal.

#pragma once

#include <atomic>
#include <cstdint>

namespace Present::Heartbeat {

// Heartbeat and watchdog lines go to OSReport. The watchdog lines and the thread list also go to
// say, from any core: it must never wait (try locks only). False when HEARTBEAT=0 or a heartbeat
// thread couldn't start.
bool start(void (*say)(const char* line) = nullptr);
// For an app: no heartbeat lines, only the watchdog's. Each watch that finds something writes its
// lines and the thread list to log.txt at once, through wiiu_diag_now, so they're on the card even
// when the SD writer's thread is the one that stopped.
bool startStallOnly();
void stop();

// A loop watched by its pass count: beat() adds one to a count only the loop's thread writes, and
// the heartbeat threads read the clock. Does nothing when the heartbeat isn't running.
class Pulse {
public:
    void beat()
    {
        if (m_count)
            m_count->store(m_count->load(std::memory_order_relaxed) + 1, std::memory_order_relaxed);
    }

private:
    friend Pulse watch(const char*, uint32_t);
    std::atomic<uint32_t>* m_count { nullptr };
};

// The calling thread onto the board as name, counted, stuck once stallMs passes without a beat().
// remove() takes it off. name has to stay.
Pulse watch(const char* name, uint32_t stallMs);
// HEARTBEAT_MAIN_STALL_MS and HEARTBEAT_ENGINE_STALL_MS, for watch().
uint32_t mainStallMs();
uint32_t engineStallMs();

// The calling thread onto the board as name, stuck once a pass of its loop takes over stallMs. name
// has to stay.
void add(const char* name, uint32_t stallMs);
void remove();
// A pass of the calling thread's loop.
void loop();
// What the calling thread starts now: a call, a wait or a sleep. what has to stay.
void at(const char* what);

// at(what) for as long as it's in scope, then back to what the thread was in before.
class Mark {
public:
    explicit Mark(const char* what);
    ~Mark();
    Mark(const Mark&) = delete;
    Mark& operator=(const Mark&) = delete;

private:
    int m_slot { -1 };
    const char* m_was { nullptr };
    uint32_t m_since { 0 };
};

}
