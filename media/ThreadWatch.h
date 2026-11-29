// Where a few threads spend their time, for tracing on the console. When it samples, a thread of
// its own on core 2 looks at each watched thread every 10 ms: running, ready and waiting for its
// core, waiting for a mutex and which thread holds it, or waiting on anything else, which is where
// socket calls and sleeps wait. A report gives the shares since the last one. A watched thread on
// the sampler's core can't be seen running, since the sampler has the core while it looks. With
// the CPU meter, a counting thread at priority 31 on each core (CoreLoad.h) gives each core's busy
// percent over the report too. On the Mac it does nothing.

#pragma once

#include "CoreLoad.h"
#include "Thread.h"

#include <cstdint>
#include <memory>
#include <mutex>
#include <string>
#include <vector>

namespace Media {

class ThreadWatch {
public:
    ThreadWatch() = default;
    ~ThreadWatch();

    ThreadWatch(const ThreadWatch&) = delete;
    ThreadWatch& operator=(const ThreadWatch&) = delete;

    // The calling thread, as watch() takes it.
    static void* current();

    // With sample, the sampling thread starts too, and with meter the counting threads.
    void start(bool sample, bool meter = false);
    // thread is an OSThread, label a name that lasts as long as the watch. Watching a label again
    // moves it to that thread.
    void watch(const char* label, void* thread);
    // A line to a watched thread when it samples, then each core's busy percent when the meter
    // runs, all since the last report.
    std::vector<std::string> report();
    // What each watched thread is doing right now, in one look that needs no sampling: running,
    // ready, waiting for a mutex and who holds it, or waiting, with its core and suspend count.
    // Never waits for the watch's lock, so it's safe on ProcUI's thread; when the sampler has the
    // lock it says so instead.
    std::string states();

private:
    static constexpr int kHolders = 4;

    struct Watched {
        const char* label { nullptr };
        void* thread { nullptr };
        uint32_t running { 0 };
        uint32_t ready { 0 };
        uint32_t mutex { 0 };
        uint32_t waiting { 0 };
        // The threads holding the mutex it waited for, and how often.
        void* holders[kHolders] { };
        uint32_t held[kHolders] { };
    };

    static constexpr int kCores = 3;

    void run();
    void sample(Watched&);
    void count(int core);

    Thread m_thread;
    volatile bool m_stop { false };
    std::mutex m_lock;
    // Under m_lock.
    std::vector<Watched> m_watched;
    uint32_t m_samples { 0 };
    // The counting threads and their counts, which only they write. The shares are report's.
    Thread m_counters[kCores];
    std::unique_ptr<IdleCount> m_idle[kCores];
    bool m_calibrationSaid { false };
    CoreShare m_shares[kCores];
    uint64_t m_reportedAt { 0 };
};

} // namespace Media
