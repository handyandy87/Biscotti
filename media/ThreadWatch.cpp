// The watch in ThreadWatch.h.

#include "ThreadWatch.h"

#include <cstdio>
#include <cstring>

#ifdef __WIIU__
#include <coreinit/mutex.h>
#include <coreinit/thread.h>
#include <coreinit/time.h>
#endif

namespace Media {

#ifdef __WIIU__

namespace {

constexpr uint32_t kSampleMilliseconds = 10;
constexpr uint32_t kYieldMilliseconds = 1;
// Cafe OS's lowest, so a counting thread runs only when nothing else on its core wants to.
constexpr int kLowestPriority = 31;

// Where an app's threads and mutexes can be: its data and heaps with coreinit's, and Aroma's
// plugins. Reading anywhere else could fault.
bool readable(const void* pointer, size_t size)
{
    auto address = reinterpret_cast<uintptr_t>(pointer);
    return (address >= 0x10000000 && address + size <= 0x50000000) || (address >= 0x80000000 && address + size <= 0x90000000);
}

bool isThread(const OSThread* thread)
{
    return readable(thread, sizeof(OSThread)) && thread->tag == OS_THREAD_TAG;
}

std::string nameOf(const OSThread* thread)
{
    if (!isThread(thread))
        return "?";
    const char* name = thread->name;
    if (!name || !readable(name, 32))
        return "thread " + std::to_string(thread->id);
    return std::string(name, strnlen(name, 32));
}

unsigned percent(uint32_t part, uint32_t whole)
{
    return whole ? static_cast<unsigned>((part * 100ull + whole / 2) / whole) : 0;
}

} // namespace

void* ThreadWatch::current()
{
    return OSGetCurrentThread();
}

ThreadWatch::~ThreadWatch()
{
    m_stop = true;
    m_thread.join();
    for (auto& counter : m_counters)
        counter.join();
}

void ThreadWatch::start(bool sample, bool meter)
{
    m_reportedAt = OSGetSystemTime();
    report();
    // Above the player's threads and WebKit's, so a look lands on time whatever else runs on its
    // core. A thread on the same core can't be seen running, since the look has the core then.
    if (sample)
        m_thread.start(64 * 1024, [this] { run(); }, placed("THREAD_WATCH"), "Thread watch");
    if (meter) {
        uint32_t floor = static_cast<uint32_t>(OSMicrosecondsToTicks(1));
        static const char* const names[kCores] = { "CPU meter core 0", "CPU meter core 1", "CPU meter core 2" };
        for (int core = 0; core < kCores; ++core) {
            m_idle[core] = std::make_unique<IdleCount>(floor);
            m_counters[core].start(16 * 1024, [this, core] { count(core); }, core, kLowestPriority, names[core]);
        }
    }
}

void ThreadWatch::watch(const char* label, void* thread)
{
    std::lock_guard<std::mutex> locker(m_lock);
    for (auto& watched : m_watched) {
        if (watched.label == label) {
            watched = Watched { };
            watched.label = label;
            watched.thread = thread;
            return;
        }
    }
    Watched watched;
    watched.label = label;
    watched.thread = thread;
    m_watched.push_back(watched);
}

void ThreadWatch::run()
{
    while (!m_stop) {
        {
            std::lock_guard<std::mutex> locker(m_lock);
            ++m_samples;
            for (auto& watched : m_watched)
                sample(watched);
        }
        OSSleepTicks(OSMillisecondsToTicks(kSampleMilliseconds));
    }
}

// Runs only when nothing else on its core wants to, so it reads the time base as fast as it can
// then. It yields every millisecond, since Cafe OS runs another ready thread at the same priority
// only when the running one yields.
void ThreadWatch::count(int core)
{
    IdleCount& idle = *m_idle[core];
    uint64_t yieldTicks = OSMillisecondsToTicks(kYieldMilliseconds);
    uint64_t yieldAt = OSGetSystemTime() + yieldTicks;
    while (!m_stop) {
        uint64_t now = OSGetSystemTime();
        idle.step(now);
        if (now >= yieldAt) {
            OSYieldThread();
            now = OSGetSystemTime();
            idle.step(now);
            yieldAt = now + yieldTicks;
        }
    }
}

void ThreadWatch::sample(Watched& watched)
{
    auto* thread = static_cast<OSThread*>(watched.thread);
    if (!isThread(thread))
        return;
    OSThreadState state = thread->state;
    if (state & OS_THREAD_STATE_RUNNING)
        ++watched.running;
    else if (state & OS_THREAD_STATE_READY)
        ++watched.ready;
    else if (state & OS_THREAD_STATE_WAITING) {
        OSMutex* mutex = thread->mutex;
        if (!mutex || !readable(mutex, sizeof(OSMutex))) {
            ++watched.waiting;
            return;
        }
        ++watched.mutex;
        void* holder = mutex->owner;
        if (!holder)
            return;
        for (int index = 0; index < kHolders; ++index) {
            if (watched.holders[index] == holder || !watched.holders[index]) {
                watched.holders[index] = holder;
                ++watched.held[index];
                return;
            }
        }
    }
}

std::vector<std::string> ThreadWatch::report()
{
    std::vector<std::string> lines;
    uint64_t now = OSGetSystemTime();
    uint64_t window = OSTicksToNanoseconds(now - m_reportedAt);
    m_reportedAt = now;
    if (m_thread.running()) {
        std::lock_guard<std::mutex> locker(m_lock);
        for (auto& watched : m_watched) {
            char line[256];
            int length = snprintf(line, sizeof(line), "%s: running %u%%, ready %u%%, waiting for a mutex %u%%, waiting %u%%",
                watched.label, percent(watched.running, m_samples), percent(watched.ready, m_samples),
                percent(watched.mutex, m_samples), percent(watched.waiting, m_samples));
            for (int index = 0; index < kHolders && watched.holders[index] && length < static_cast<int>(sizeof(line)); ++index) {
                length += snprintf(line + length, sizeof(line) - length, "%s%s %u%%", index ? ", " : " (held by ",
                    nameOf(static_cast<OSThread*>(watched.holders[index])).c_str(), percent(watched.held[index], m_samples));
            }
            if (watched.holders[0] && length < static_cast<int>(sizeof(line)))
                snprintf(line + length, sizeof(line) - length, ")");
            lines.push_back(line);
            void* thread = watched.thread;
            const char* label = watched.label;
            watched = Watched { };
            watched.label = label;
            watched.thread = thread;
        }
        m_samples = 0;
    }

    if (!m_idle[0])
        return lines;
    // Each core's share from the second report on, and once every count is calibrated, the
    // thresholds. A count counts nothing until then, which is a few hundred microseconds of idle.
    bool calibrated = true;
    for (auto& idle : m_idle)
        calibrated = calibrated && idle->calibrated();
    if (calibrated && !m_calibrationSaid) {
        m_calibrationSaid = true;
        char line[160];
        snprintf(line, sizeof(line), "cpu meter: shortest loop %llu/%llu/%llu ns, busy past a gap of %llu/%llu/%llu ns",
            static_cast<unsigned long long>(OSTicksToNanoseconds(m_idle[0]->shortestStep())),
            static_cast<unsigned long long>(OSTicksToNanoseconds(m_idle[1]->shortestStep())),
            static_cast<unsigned long long>(OSTicksToNanoseconds(m_idle[2]->shortestStep())),
            static_cast<unsigned long long>(OSTicksToNanoseconds(m_idle[0]->threshold())),
            static_cast<unsigned long long>(OSTicksToNanoseconds(m_idle[1]->threshold())),
            static_cast<unsigned long long>(OSTicksToNanoseconds(m_idle[2]->threshold())));
        lines.push_back(line);
    }
    int busy[kCores];
    bool any = false;
    for (int core = 0; core < kCores; ++core) {
        busy[core] = m_shares[core].look(m_idle[core]->idle(), now);
        any = any || busy[core] >= 0;
    }
    if (!any)
        return lines;
    char line[128];
    int length = snprintf(line, sizeof(line), "cpu: over %.1f s, busy", window / 1e9);
    for (int core = 0; core < kCores && length < static_cast<int>(sizeof(line)); ++core) {
        length += busy[core] >= 0 ? snprintf(line + length, sizeof(line) - length, "%s core %d %d%%", core ? "," : "", core, busy[core])
                                  : snprintf(line + length, sizeof(line) - length, "%s core %d ?", core ? "," : "", core);
    }
    lines.push_back(line);
    return lines;
}

std::string ThreadWatch::states()
{
    std::unique_lock<std::mutex> locker(m_lock, std::try_to_lock);
    if (!locker.owns_lock())
        return "the thread watch is busy";
    std::string text;
    for (auto& watched : m_watched) {
        auto* thread = static_cast<OSThread*>(watched.thread);
        char entry[128];
        if (!isThread(thread)) {
            snprintf(entry, sizeof(entry), "%s%s gone", text.empty() ? "" : ", ", watched.label);
            text += entry;
            continue;
        }
        OSThreadState state = thread->state;
        std::string doing = "waiting";
        if (state & OS_THREAD_STATE_RUNNING)
            doing = "running";
        else if (state & OS_THREAD_STATE_READY)
            doing = "ready";
        else if (state & OS_THREAD_STATE_MORIBUND)
            doing = "ending";
        else if (state & OS_THREAD_STATE_WAITING) {
            OSMutex* mutex = thread->mutex;
            if (mutex && readable(mutex, sizeof(OSMutex))) {
                OSThread* holder = mutex->owner;
                doing = "waiting for a mutex held by " + (holder ? nameOf(holder) : std::string("nobody"));
            }
        }
        snprintf(entry, sizeof(entry), "%s%s %s (core %u, suspended %d)", text.empty() ? "" : ", ", watched.label,
            doing.c_str(), static_cast<unsigned>(thread->context.upir), static_cast<int>(thread->suspendCounter));
        text += entry;
    }
    return text;
}

#else

void* ThreadWatch::current()
{
    return nullptr;
}

ThreadWatch::~ThreadWatch() = default;

void ThreadWatch::start(bool, bool)
{
}

void ThreadWatch::watch(const char*, void*)
{
}

std::vector<std::string> ThreadWatch::report()
{
    return { };
}

std::string ThreadWatch::states()
{
    return { };
}

#endif

} // namespace Media
