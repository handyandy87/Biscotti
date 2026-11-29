// The loop and watch in EndWatch.h.

#include "EndWatch.h"

#include "EndOfRun.h"
#include "Thread.h"

#include <coreinit/thread.h>
#include <coreinit/time.h>
#include <proc_ui/procui.h>
#include <sysapp/launch.h>
#include <vpad/input.h>
#include <whb/proc.h>

#include <atomic>
#include <mutex>

namespace Media {

namespace {

// Above every thread the apps make, so a count stops only when its core can't run a thread at
// all: interrupts off, or the system's own threads holding it.
constexpr int kPriority = 1;
constexpr uint32_t kTickMilliseconds = 100;
// GamePad samples come every few milliseconds, so a gap this long means nothing samples it.
constexpr double kNoSamples = 2;

double seconds()
{
    return static_cast<double>(OSTicksToMicroseconds(OSGetSystemTime())) / 1e6;
}

// Set from ProcUI's callbacks, which stay registered for the process once waitToLeave adds them.
std::atomic<bool> released { false };
std::atomic<uint32_t> acquires { 0 };

uint32_t onRelease(void*)
{
    released = true;
    return 0;
}

uint32_t onAcquire(void*)
{
    acquires = acquires + 1;
    released = false;
    return 0;
}

void watchForeground()
{
    static bool registered = false;
    if (registered)
        return;
    registered = true;
    ProcUIRegisterCallback(PROCUI_CALLBACK_RELEASE, onRelease, nullptr, 100);
    ProcUIRegisterCallback(PROCUI_CALLBACK_ACQUIRE, onAcquire, nullptr, 100);
}

class Watch {
public:
    explicit Watch(const std::function<void(const std::string&)>& log)
        : m_log(log)
        , m_start(seconds())
        , m_look(m_start)
    {
        static const char* const names[EndLook::kCores] = { "End watch core 0", "End watch core 1", "End watch core 2" };
        int started = 0;
        for (int core = 0; core < EndLook::kCores; ++core) {
            // Under the lock, so no look runs before a core that didn't start is left out.
            std::lock_guard<std::mutex> locker(m_lock);
            if (m_threads[core].start(16 * 1024, [this, core] { run(core); }, core, kPriority, names[core])) {
                ++started;
                continue;
            }
            m_look.leaveOut(core);
            m_log("end watch: the thread for core " + std::to_string(core) + " didn't start, so that core isn't watched");
        }
        if (!started)
            m_log("end watch: no thread started, so nothing watches the loop");
    }

    ~Watch()
    {
        m_stop = true;
        for (auto& thread : m_threads)
            thread.join();
    }

    // The loop is about to do where. Only the loop's thread calls it.
    void pass(const char* where)
    {
        m_where = where;
        m_passMs = sinceStartMs();
    }

private:
    uint32_t sinceStartMs() const { return static_cast<uint32_t>((seconds() - m_start) * 1000); }

    void run(int core)
    {
        while (!m_stop) {
            // Each count has one writer, its own core's thread.
            m_counts[core] = m_counts[core] + 1;
            look();
            OSSleepTicks(OSMillisecondsToTicks(kTickMilliseconds));
        }
    }

    // Whichever thread gets the lock looks; one that doesn't leaves it to the one that has it.
    void look()
    {
        std::unique_lock<std::mutex> locker(m_lock, std::try_to_lock);
        if (!locker.owns_lock())
            return;
        uint32_t counts[EndLook::kCores];
        for (int core = 0; core < EndLook::kCores; ++core)
            counts[core] = m_counts[core];
        double lastPass = m_start + m_passMs / 1000.0;
        bool away = released;
        auto result = m_look.look(seconds(), lastPass, m_where, counts, away, acquires);
        locker.unlock();
        if (!result.line.empty())
            m_log(result.line);
        if (result.askForMenu) {
            m_log("end watch: the loop is stuck, asking for the menu");
            SYSLaunchMenu();
        }
    }

    std::function<void(const std::string&)> m_log;
    double m_start;
    EndLook m_look;
    std::mutex m_lock;
    Thread m_threads[EndLook::kCores];
    volatile bool m_stop { false };
    volatile uint32_t m_counts[EndLook::kCores] { };
    volatile uint32_t m_passMs { 0 };
    const char* volatile m_where { "start" };
};

} // namespace

void waitToLeave(const std::function<void()>& draw, const std::function<void(const std::string&)>& log)
{
    EndOfRun end(seconds());
    watchForeground();
    Watch watch(log);
    log("end: black for 0.5 s, then no drawing; B leaves too, and HOME asks for the menu itself when no release comes in 2 s");
    double sampledAt = seconds();
    bool saidNoSamples = false;
    for (;;) {
        watch.pass("call ProcUI");
        if (!WHBProcIsRunning())
            break;
        watch.pass("read the GamePad");
        bool home = false;
        bool leave = false;
        VPADStatus status;
        VPADReadError error = VPAD_READ_SUCCESS;
        if (VPADRead(VPAD_CHAN_0, &status, 1, &error) == 1 && error == VPAD_READ_SUCCESS) {
            home = status.trigger & VPAD_BUTTON_HOME;
            leave = status.trigger & VPAD_BUTTON_B;
            sampledAt = seconds();
            saidNoSamples = false;
        } else if (error == VPAD_READ_NO_SAMPLES && !saidNoSamples && seconds() - sampledAt >= kNoSamples) {
            saidNoSamples = true;
            log("end: no GamePad samples for 2 s");
        }
        switch (end.next(seconds(), home, leave)) {
        case EndOfRun::Step::Draw:
            watch.pass("draw");
            draw();
            break;
        case EndOfRun::Step::Wait:
            watch.pass("sleep");
            OSSleepTicks(OSMillisecondsToTicks(16));
            break;
        case EndOfRun::Step::AskForMenu:
            log(std::string("end: ") + end.reason() + ", asking for the menu");
            watch.pass("ask for the menu");
            SYSLaunchMenu();
            break;
        }
    }
    log("end: ProcUI says the app is going");
}

} // namespace Media
