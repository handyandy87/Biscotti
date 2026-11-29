#include "config.h"
#include "PaintWorkersWiiU.h"

#include "CairoUtilities.h"
#include "PaintPolicyWiiU.h"
#include <coreinit/debug.h>
#include <coreinit/mutex.h>
#include <coreinit/condition.h>
#include <coreinit/thread.h>
#include <coreinit/time.h>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <malloc.h>
#include <proc_ui/procui.h>
#include <wiiucompat.h>
#include <wtf/Lock.h>
#include <wtf/MonotonicTime.h>

namespace WebCore {

namespace {

constexpr unsigned workerCount = 2;
constexpr unsigned stackSize = 256 * 1024;
// The placement table's PAINT_1 and PAINT_2 rows: priority 26 on core 0 and 27 on core 2, under
// audio 14, decode 15, main 16, the engine 17, the player's trace 20 and webtest's log 25. While a
// player plays, a pass gets one worker, the first one off core 0, where the stream thread and the
// audio feed run, unless a software decoder has core 2, when it gets the one on core 0.
constexpr const char* workerRow[workerCount] = { "PAINT_1", "PAINT_2" };
// A pass under this many pixels stays on the engine thread, the same as a piece this small.
constexpr uint64_t smallestPass = 16384;
// The player's pictures ahead that count as low.
constexpr uint32_t fewestPictures = 2;
constexpr double lineSeconds = 10;

PaintWorkers::HealthReader healthReader;

PaintWorkers::Health readHealth()
{
    return healthReader ? healthReader() : PaintWorkers::Health { };
}

double secondsNow()
{
    return MonotonicTime::now().secondsSinceEpoch().value();
}

struct CafePlatform {
    OSMutex mutex;
    OSCondition work;
    OSCondition done;

    CafePlatform()
    {
        OSInitMutex(&mutex);
        OSInitCond(&work);
        OSInitCond(&done);
    }
    void lock() { OSLockMutex(&mutex); }
    void unlock() { OSUnlockMutex(&mutex); }
    void waitWork() { OSWaitCond(&work, &mutex); }
    void waitDone() { OSWaitCond(&done, &mutex); }
    // OSSignalCond wakes every thread waiting.
    void signalWork() { OSSignalCond(&work); }
    void signalDone() { OSSignalCond(&done); }
    void sleepMilliseconds(unsigned milliseconds) { OSSleepTicks(OSMillisecondsToTicks(milliseconds)); }
    double now() { return secondsNow(); }
    bool healthLow()
    {
        auto health = readHealth();
        if (!health.playing)
            return false;
        return (health.hasAudio && health.audioQueued < health.audioLow) || (health.hasVideo && health.picturesReady < fewestPictures);
    }
};

struct PathStats {
    unsigned passes { 0 };
    uint64_t pixels { 0 };
    Seconds time;
};

struct Stats {
    PathStats paths[2];
    unsigned jobs { 0 };
    unsigned onWorkers { 0 };
    Seconds joinWait;
    unsigned heldOffMilliseconds { 0 };
    unsigned breakerHeld { 0 };
    unsigned playingPasses { 0 };
    unsigned softwareVideoPasses { 0 };
    Seconds playingJoinWait;
    PaintWorkers::PassTimes times;
    double since { 0 };
};

struct State {
    CafePlatform platform;
    PaintPolicy::JobQueue<CafePlatform> queue { platform };
    PaintPolicy::Tuner tuner;
    PaintPolicy::Breaker breaker;
    alignas(16) OSThread threads[workerCount];
    int core[workerCount] { };
    int priority[workerCount] { };
    unsigned threadCount { 0 };
    // The first worker the pass choose() picked may use.
    unsigned first { 0 };
    bool playing { false };
    bool softwareVideo { false };
    unsigned piecesOnWorkers { 0 };
    bool made { false };
    bool running { false };
    bool parked { false };
    PaintWorkers::Mode mode { PaintWorkers::Mode::Auto };
    bool breakerOn { true };
    bool scaled { true };
    bool verify { false };
    Lock statsLock;
    Stats stats;
};

State& state()
{
    static State* state = [] {
        auto* state = new State;
        const char* threads = getenv("WEBKIT_PAINT_THREADS");
        if (threads && !strcmp(threads, "0"))
            state->mode = PaintWorkers::Mode::Off;
        else if (threads && !strcmp(threads, "1"))
            state->mode = PaintWorkers::Mode::One;
        else if (threads && !strcmp(threads, "2"))
            state->mode = PaintWorkers::Mode::Two;
        const char* breaker = getenv("WEBKIT_PAINT_BREAKER");
        state->breakerOn = !breaker || strcmp(breaker, "0");
        const char* scaled = getenv("WEBKIT_PAINT_SCALED");
        state->scaled = !scaled || strcmp(scaled, "0");
        const char* verify = getenv("WEBKIT_PAINT_VERIFY");
        state->verify = verify && !strcmp(verify, "1");
        return state;
    }();
    return *state;
}

int workerMain(int index, const char**)
{
    state().queue.run(static_cast<unsigned>(index));
    return 0;
}

// Only core 2 runs while HOME has the foreground, so the workers finish the piece they're on and
// wait until the app has it back. The engine thread replays whatever they left.
uint32_t released(void*)
{
    auto& workers = state();
    workers.parked = true;
    auto start = secondsNow();
    bool all = workers.queue.park(workers.threadCount, 50);
    OSReport("paint: workers parked for the background in %.1f ms%s\n", (secondsNow() - start) * 1000, all ? "" : ", not all of them");
    return 0;
}

uint32_t acquired(void*)
{
    auto& workers = state();
    workers.queue.unpark();
    workers.parked = false;
    OSReport("paint: workers back\n");
    return 0;
}

unsigned pathIndex(unsigned workers)
{
    return workers ? 1 : 0;
}

} // namespace

void PaintWorkers::setHealthReader(HealthReader reader)
{
    healthReader = reader;
}

PaintWorkers::Mode PaintWorkers::mode()
{
    return state().mode;
}

void PaintWorkers::setMode(Mode mode)
{
    state().mode = mode;
}

bool PaintWorkers::breakerOn()
{
    return state().breakerOn;
}

bool PaintWorkers::scaledTiles()
{
    return state().scaled;
}

bool PaintWorkers::verify()
{
    return state().verify;
}

void PaintWorkers::setVerify(bool verify)
{
    state().verify = verify;
}

unsigned PaintWorkers::piecesOnWorkers()
{
    return state().piecesOnWorkers;
}

const char* PaintWorkers::describe()
{
    switch (state().mode) {
    case Mode::Auto:
        return "auto";
    case Mode::Off:
        return "off (WEBKIT_PAINT_THREADS=0)";
    case Mode::One:
        return "on every pass, 1 worker (WEBKIT_PAINT_THREADS=1)";
    case Mode::Two:
        return "on every pass, 2 workers (WEBKIT_PAINT_THREADS=2)";
    }
    return "";
}

void PaintWorkers::start()
{
    auto& workers = state();
    if (!workers.made && workers.mode != Mode::Off) {
        workers.made = true;
        for (unsigned i = 0; i < workerCount; ++i) {
            int core = i ? 2 : 0;
            int priority = i ? 27 : 26;
            wiiu_thread_place(workerRow[i], &core, &priority);
            workers.core[i] = core;
            workers.priority[i] = priority;
            auto* stack = static_cast<uint8_t*>(memalign(16, stackSize));
            if (!stack || !OSCreateThread(&workers.threads[i], workerMain, static_cast<int>(i), nullptr, stack + stackSize, stackSize,
                priority, static_cast<OSThreadAttributes>(wiiu_thread_affinity(core) | OS_THREAD_ATTRIB_DETACHED))) {
                free(stack);
                break;
            }
            OSSetThreadName(&workers.threads[i], i ? "Paint worker 2" : "Paint worker 1");
            OSResumeThread(&workers.threads[i]);
            ++workers.threadCount;
        }
        // ProcUI can't give a callback back, so they stay for the process, like the threads.
        ProcUIRegisterCallback(PROCUI_CALLBACK_RELEASE, released, nullptr, 105);
        ProcUIRegisterCallback(PROCUI_CALLBACK_ACQUIRE, acquired, nullptr, 105);
    }
    workers.running = true;
    workers.stats.since = secondsNow();
    OSReport("engine: paint threads %s, %u workers at priority %d on core %d and %d on core %d, breaker %s, scaled tiles %s, verify %s\n", describe(),
        workers.threadCount, workers.priority[0], workers.core[0], workers.priority[1], workers.core[1], workers.breakerOn ? "on" : "off (WEBKIT_PAINT_BREAKER=0)",
        workers.scaled ? "on workers" : "on the engine thread (WEBKIT_PAINT_SCALED=0)", workers.verify ? "on (WEBKIT_PAINT_VERIFY=1)" : "off");
}

void PaintWorkers::stop()
{
    state().running = false;
}

void PaintWorkers::poll()
{
    auto& workers = state();
    if (!workers.breakerOn || !workers.running || !healthReader)
        return;
    auto health = readHealth();
    if (auto trip = workers.breaker.observe(secondsNow(), health.playing, health.underruns, health.drops))
        OSReport("paint: workers off for %.0f s (underruns +%u, drops +%u)\n", trip->seconds, trip->underruns, trip->drops);
}

unsigned PaintWorkers::choose(uint64_t pixels)
{
    auto& workers = state();
    if (!workers.running || !workers.threadCount || workers.mode == Mode::Off || workers.parked || pixels < smallestPass)
        return 0;
    if (workers.breakerOn && !workers.breaker.allowed(secondsNow())) {
        Locker locker { workers.statsLock };
        ++workers.stats.breakerHeld;
        return 0;
    }
    auto health = readHealth();
    bool playing = health.playing;
    bool softwareVideo = playing && health.softwareVideo;
    unsigned width = 0;
    if (workers.mode == Mode::One)
        width = 1;
    else if (workers.mode == Mode::Two)
        width = 2;
    else if (workers.tuner.choose(pixels) == PaintPolicy::Path::Threaded)
        width = playing ? 1 : 2;
    if (softwareVideo)
        width = std::min(width, 1u);
    width = std::min(width, workers.threadCount);
    workers.first = 0;
    workers.playing = playing;
    workers.softwareVideo = softwareVideo;
    if (width == 1 && playing) {
        for (unsigned i = 0; i < workers.threadCount; ++i) {
            if (softwareVideo ? !workers.core[i] : workers.core[i]) {
                workers.first = i;
                break;
            }
        }
    }
    return width;
}

void PaintWorkers::painted(unsigned width, uint64_t pixels, Seconds time)
{
    auto& workers = state();
    if (pixels >= smallestPass)
        workers.tuner.record(width ? PaintPolicy::Path::Threaded : PaintPolicy::Path::Inline, pixels, time.value());
    Locker locker { workers.statsLock };
    auto& path = workers.stats.paths[pathIndex(width)];
    ++path.passes;
    path.pixels += pixels;
    path.time += time;
}

Seconds PaintWorkers::estimate(uint64_t pixels)
{
    // With nothing known yet, 100 ns a pixel, about what the engine thread alone takes.
    return Seconds(state().tuner.estimateSeconds(pixels, 100));
}

void PaintWorkers::begin(unsigned width)
{
    auto& workers = state();
    workers.queue.begin(width, workers.first);
}

bool PaintWorkers::post(Run run, void* context)
{
    return state().queue.post({ run, context });
}

PaintWorkers::Joined PaintWorkers::join()
{
    auto& workers = state();
    auto joined = workers.queue.join();
    if (joined.onWorkers)
        workers.breaker.usedWorkers(secondsNow());
    workers.piecesOnWorkers += joined.onWorkers;
    Locker locker { workers.statsLock };
    if (workers.playing) {
        ++workers.stats.playingPasses;
        workers.stats.softwareVideoPasses += workers.softwareVideo;
        workers.stats.playingJoinWait += Seconds(joined.joinWait);
    }
    workers.stats.jobs += joined.jobs;
    workers.stats.onWorkers += joined.onWorkers;
    workers.stats.joinWait += Seconds(joined.joinWait);
    workers.stats.heldOffMilliseconds += joined.heldOffMilliseconds;
    return { joined.jobs, joined.onWorkers, Seconds(joined.joinWait), joined.heldOffMilliseconds };
}

void PaintWorkers::addPassTimes(const PassTimes& times)
{
    auto& workers = state();
    Locker locker { workers.statsLock };
    auto& total = workers.stats.times;
    total.record += times.record;
    total.replay += times.replay;
    total.glyphs += times.glyphs;
    total.fontLockWait += times.fontLockWait;
    total.pieces += times.pieces;
    total.verified += times.verified;
    total.verifiedOnWorkers += times.verifiedOnWorkers;
    total.mismatches += times.mismatches;
    total.directMismatches += times.directMismatches;
}

std::string PaintWorkers::takeLine()
{
    auto& workers = state();
    Stats stats;
    double now = secondsNow();
    {
        Locker locker { workers.statsLock };
        if (now - workers.stats.since < lineSeconds && !workers.stats.paths[0].passes && !workers.stats.paths[1].passes)
            return { };
        stats = std::exchange(workers.stats, { });
        workers.stats.since = now;
    }
    if (!stats.paths[0].passes && !stats.paths[1].passes)
        return { };
    auto nsPerPixel = [](const PathStats& path) {
        return path.pixels ? path.time.value() * 1e9 / static_cast<double>(path.pixels) : 0.0;
    };
    auto& times = stats.times;
    double replay = times.replay.milliseconds();
    auto engineWaits = takeCairoFontLockWaits();
    char line[896];
    int length = snprintf(line, sizeof(line),
        "paint threads: engine alone %u passes %.1f Mpx %.0f ns/px, workers %u passes %.1f Mpx %.0f ns/px; %u pieces, %u on workers; "
        "record %.0f ms, replay %.0f ms, glyphs %.0f ms, font lock wait %.1f ms (%.1f%% of replay), join wait %.1f ms, "
        "%u passes while playing, %u of them off core 2 for software video, with join wait %.1f ms, held off %u ms for the player; "
        "engine font lock waits %u, %.1f ms, longest %.1f ms; breaker %s, %u trips, held %u passes; "
        "verify %u pieces, %u on workers, %u differ from their replay, %u from a direct paint; ns/px by size engine/workers",
        stats.paths[0].passes, stats.paths[0].pixels / 1e6, nsPerPixel(stats.paths[0]),
        stats.paths[1].passes, stats.paths[1].pixels / 1e6, nsPerPixel(stats.paths[1]),
        stats.jobs, stats.onWorkers, times.record.milliseconds(), replay, times.glyphs.milliseconds(),
        times.fontLockWait.milliseconds(), replay > 0 ? times.fontLockWait.milliseconds() * 100 / replay : 0.0, stats.joinWait.milliseconds(),
        stats.playingPasses, stats.softwareVideoPasses, stats.playingJoinWait.milliseconds(), stats.heldOffMilliseconds,
        engineWaits.count, engineWaits.total.milliseconds(), engineWaits.longest.milliseconds(),
        !workers.breakerOn ? "off" : workers.breaker.allowed(now) ? "on" : "tripped", workers.breaker.trips(), stats.breakerHeld,
        times.verified, times.verifiedOnWorkers, times.mismatches, times.directMismatches);
    std::string result(line, std::min<size_t>(length, sizeof(line) - 1));
    static const char* const names[PaintPolicy::Tuner::classes] = { "<64k", "<256k", "<1M", "1M+" };
    for (unsigned i = 0; i < PaintPolicy::Tuner::classes; ++i) {
        snprintf(line, sizeof(line), " %s %.0f/%.0f", names[i], workers.tuner.nsPerPixel(i, PaintPolicy::Path::Inline),
            workers.tuner.nsPerPixel(i, PaintPolicy::Path::Threaded));
        result += line;
    }
    return result;
}

} // namespace WebCore
