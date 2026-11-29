#include "config.h"
#include "ImageDecodeThreadWiiU.h"

#include "ImageDecodeQueueWiiU.h"
#include <coreinit/condition.h>
#include <coreinit/debug.h>
#include <coreinit/mutex.h>
#include <coreinit/thread.h>
#include <coreinit/time.h>
#include <cstdlib>
#include <cstring>
#include <malloc.h>
#include <wtf/MonotonicTime.h>

namespace WebCore::ImageDecodeThread {

namespace {

constexpr unsigned stackSize = 256 * 1024;
// Core 0 at 28: under audio 14, decode 15, main 16, the engine 17, the player's trace 20, webtest's
// log 25 and the paint workers 26 and 27, since a paint worker's piece holds up the frame being
// drawn and a decode only a picture that isn't up yet.
constexpr int priority = 28;
// How long shutdown waits for the decode that's running.
constexpr double stopSeconds = 0.5;

struct CafePlatform {
    OSMutex mutex;
    OSCondition work;

    CafePlatform()
    {
        OSInitMutex(&mutex);
        OSInitCond(&work);
    }
    void lock() { OSLockMutex(&mutex); }
    void unlock() { OSUnlockMutex(&mutex); }
    void waitWork() { OSWaitCond(&work, &mutex); }
    // OSSignalCond wakes every thread waiting, and there's only the one.
    void signalWork() { OSSignalCond(&work); }
    void sleepMilliseconds(unsigned milliseconds) { OSSleepTicks(OSMillisecondsToTicks(milliseconds)); }
    double now() { return MonotonicTime::now().secondsSinceEpoch().value(); }
};

// The queue counts its wait in seconds as a double.
struct QueuedJob {
    Job job;
    void operator()(double waited) const { job(Seconds(waited)); }
};

struct State {
    CafePlatform platform;
    ImageDecodePolicy::Queue<CafePlatform, QueuedJob> queue { platform };
    alignas(16) OSThread thread;
    bool on { true };
    bool made { false };
    bool failed { false };
};

State& state()
{
    static State* state = [] {
        auto* state = new State;
        const char* value = getenv("WEBKIT_IMAGE_DECODE_THREAD");
        state->on = !value || strcmp(value, "0");
        return state;
    }();
    return *state;
}

int threadMain(int, const char**)
{
    state().queue.run();
    return 0;
}

bool make(State& decoder)
{
    decoder.made = true;
    auto* stack = static_cast<uint8_t*>(memalign(16, stackSize));
    if (!stack || !OSCreateThread(&decoder.thread, threadMain, 0, nullptr, stack + stackSize, stackSize, priority,
        static_cast<OSThreadAttributes>(OS_THREAD_ATTRIB_AFFINITY_CPU0 | OS_THREAD_ATTRIB_DETACHED))) {
        free(stack);
        decoder.failed = true;
        OSReport("engine: image decode thread couldn't be made, frames decode where they're drawn\n");
        return false;
    }
    OSSetThreadName(&decoder.thread, "Image decoder");
    OSResumeThread(&decoder.thread);
    return true;
}

} // namespace

bool isOn()
{
    auto& decoder = state();
    return decoder.on && !decoder.failed;
}

const char* describe()
{
    return state().on ? "on, frames of 100000 px or more on core 0 at priority 28" : "off (WEBKIT_IMAGE_DECODE_THREAD=0)";
}

bool decodesOnThread(unsigned width, unsigned height)
{
    return ImageDecodePolicy::decodesOnThread(static_cast<uint64_t>(width) * height);
}

bool post(Job& job, const std::atomic<bool>* dropped)
{
    auto& decoder = state();
    if (!isOn())
        return false;
    if (!decoder.made && !make(decoder))
        return false;
    QueuedJob queued { WTFMove(job) };
    if (decoder.queue.post(queued, dropped))
        return true;
    job = WTFMove(queued.job);
    return false;
}

size_t waiting()
{
    auto& decoder = state();
    return decoder.made ? decoder.queue.waiting() : 0;
}

void stop()
{
    auto& decoder = state();
    if (!decoder.made || decoder.failed)
        return;
    auto stopped = decoder.queue.stop(stopSeconds);
    OSReport("engine: image decode thread stopped, %u decodes dropped%s\n", static_cast<unsigned>(stopped.dropped.size()),
        stopped.idle ? "" : ", one still running");
}

} // namespace WebCore::ImageDecodeThread
