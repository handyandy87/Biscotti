#include "Heartbeat.h"

#include "BoundedWait.h"
#include "HeartbeatBoard.h"
#include "wiiucompat.h"

#include <coreinit/core.h>
#include <coreinit/debug.h>
#include <coreinit/event.h>
#include <coreinit/memorymap.h>
#include <coreinit/mutex.h>
#include <coreinit/thread.h>
#include <coreinit/time.h>
#include <proc_ui/procui.h>

#include <atomic>
#include <cstdio>
#include <cstdlib>
#include <cstring>

namespace Present::Heartbeat {

namespace {

constexpr uint32_t kStack = 16 * 1024;
constexpr int kMostThreads = 48;
constexpr size_t kRecordBytes = 8 * 1024;

HeartbeatBoard theBoard;
std::atomic<HeartbeatBoard*> board { nullptr };
std::atomic<bool> quitting { false };
// Set by stop(), so a beat thread's wait ends at once.
OSEvent quitEvent;
void (*sayTo)(const char*);
bool callbacksRegistered;
bool lines = true;
bool recording;

// A watch's lines on one core, for wiiu_diag_now.
struct Record {
    char text[kRecordBytes];
    size_t length;
};
Record records[HeartbeatTuning::kCores];

// A beat stays live from its OSCreateThread until a join sees it end, so a start never reuses the
// OSThread or stack of one a stop left running.
struct alignas(16) Beat {
    OSThread thread;
    alignas(16) uint8_t stack[kStack];
    bool live;
};
Beat beats[HeartbeatTuning::kCores];
const char* const kNames[HeartbeatTuning::kCores] = { "Heartbeat 0", "Heartbeat 1", "Heartbeat 2" };

uint32_t nowMs() { return static_cast<uint32_t>(OSTicksToMilliseconds(OSGetSystemTime())); }
int coreNow() { return static_cast<int>(OSGetCoreId()); }

void flushRecord(int core)
{
    Record& record = records[core];
    if (record.length)
        wiiu_diag_now(WIIU_LOG_WARN, record.text, record.length);
    record.length = 0;
}

void say(int core, const char* line)
{
    OSReport("%s\n", line);
    if (sayTo)
        sayTo(line);
    if (!recording || core < 0 || core >= HeartbeatTuning::kCores)
        return;
    Record& record = records[core];
    size_t length = strlen(line);
    if (record.length + length + 1 > kRecordBytes)
        flushRecord(core);
    if (length + 1 > kRecordBytes)
        length = kRecordBytes - 1;
    memcpy(record.text + record.length, line, length);
    record.length += length;
    record.text[record.length++] = '\n';
}

// ProcUI's callbacks, on the main thread.
uint32_t released(void*)
{
    if (HeartbeatBoard* b = board.load())
        b->setForeground(false, nowMs());
    return 0;
}

uint32_t acquired(void*)
{
    if (HeartbeatBoard* b = board.load())
        b->setForeground(true, nowMs());
    return 0;
}

bool mapped(const void* pointer, size_t size)
{
    auto address = reinterpret_cast<uintptr_t>(pointer);
    return address && !(address & 3) && OSIsAddressValid(address) && OSIsAddressValid(address + size - 1);
}

// A thread Cafe OS made, and not a stale link: aligned, mapped and tagged.
bool realThread(const OSThread* thread)
{
    return mapped(thread, sizeof(OSThread)) && thread->tag == OS_THREAD_TAG;
}

const char* nameOf(const OSThread* thread)
{
    return thread->name && OSIsAddressValid(reinterpret_cast<uintptr_t>(thread->name)) ? thread->name : "(no name)";
}

// Up to kStackFrames return addresses from a waiting thread's saved stack, by the back chain each
// frame keeps at its stack pointer, as " a b c". Only mapped words are read.
constexpr int kStackFrames = 6;

void stackOf(const OSThread* thread, char* text, size_t size)
{
    size_t used = 0;
    text[0] = 0;
    uintptr_t frame = static_cast<uintptr_t>(thread->context.gpr[1]);
    for (int i = 0; i < kStackFrames && mapped(reinterpret_cast<const void*>(frame), 8); ++i) {
        uintptr_t caller = *reinterpret_cast<const uint32_t*>(frame);
        if (caller <= frame || !mapped(reinterpret_cast<const void*>(caller), 8))
            break;
        int wrote = snprintf(text + used, size - used, " %08x", static_cast<unsigned>(*reinterpret_cast<const uint32_t*>(caller + 4)));
        if (wrote < 0 || static_cast<size_t>(wrote) >= size - used)
            break;
        used += static_cast<size_t>(wrote);
        frame = caller;
    }
}

// Every thread but Cafe OS's own, read without locks while they run, so a field can be stale.
// The stack addresses are where the rpx sits on this run; the first line gives listThreads's own
// address there, to line them up with the elf.
void listThreads(int fromCore)
{
    char text[320];
    char stack[kStackFrames * 9 + 1];
    snprintf(text, sizeof text, "watchdog from core %d: listThreads at %08x", fromCore,
        static_cast<unsigned>(reinterpret_cast<uintptr_t>(&listThreads)));
    say(fromCore, text);
    OSThread* thread = OSGetCurrentThread();
    for (int guard = 0; realThread(thread->activeLink.prev) && guard < kMostThreads; ++guard)
        thread = thread->activeLink.prev;
    for (int count = 0; realThread(thread) && count < kMostThreads; ++count, thread = thread->activeLink.next) {
        const char* name = nameOf(thread);
        if (name[0] == '{' || !strcmp(name, "Alarm Thread") || !strcmp(name, "Callback Thread"))
            continue;
        const OSMutex* mutex = thread->mutex;
        const char* holder = "-";
        if (mapped(mutex, sizeof(OSMutex)) && realThread(mutex->owner))
            holder = nameOf(mutex->owner);
        stackOf(thread, stack, sizeof stack);
        snprintf(text, sizeof text,
            "watchdog from core %d: thread %s: state %d, cores 0x%x, priority %d, pc %08x, lr %08x, queue %08x, mutex %08x held by %s, stack%s",
            fromCore, name, static_cast<int>(thread->state), static_cast<unsigned>(thread->attr & 7), static_cast<int>(thread->priority),
            static_cast<unsigned>(thread->context.srr0), static_cast<unsigned>(thread->context.lr),
            static_cast<unsigned>(reinterpret_cast<uintptr_t>(thread->queue)), static_cast<unsigned>(reinterpret_cast<uintptr_t>(mutex)), holder,
            stack[0] ? stack : " -");
        say(fromCore, text);
    }
}

int beatMain(int core, const char**)
{
    // newlib sets up a thread's state the first time it formats anything, and that allocates. A
    // stuck thread may hold the heap by the time a watch says something, so it happens now.
    char text[400];
    snprintf(text, sizeof text, "%d", core);
    HeartbeatBoard& b = theBoard;
    uint32_t every = b.config().everyMs;
    b.beat(core, nowMs());
    while (!quitting.load()) {
        OSWaitEventWithTimeout(&quitEvent, static_cast<OSTime>(every) * 1000000);
        if (quitting.load())
            break;
        uint32_t now = nowMs();
        b.beat(core, now);
        if (!b.foreground())
            continue;
        if (lines) {
            b.line(core, now, text, sizeof text);
            OSReport("%s\n", text);
        }
        if (b.watch(core, now, [core](const char* line) { say(core, line); }))
            listThreads(core);
        if (recording)
            flushRecord(core);
    }
    b.quiet(core);
    return 0;
}

}

namespace {

bool begin(void (*sayLine)(const char*), bool withLines)
{
    if (board.load())
        return true;
    auto ended = [](Beat& beat) { return OSIsThreadTerminated(&beat.thread) != 0; };
    auto join = [](Beat& beat) { OSJoinThread(&beat.thread, nullptr); };
    if (!Present::slotsFree(beats, ended, join)) {
        if (withLines)
            OSReport("heartbeat: a beat thread from the last stop is still running, no heartbeat this time\n");
        else
            wiiu_diag_line(WIIU_LOG_WARN, "heartbeat: a beat thread from the last stop is still running, no stall watch this time");
        return false;
    }
    HeartbeatConfig config;
    // Each name in a getenv of its own, so the env docs check and the env reader's names see it.
    const struct {
        const char* key;
        const char* value;
    } kSwitches[] = {
        { "HEARTBEAT", getenv("HEARTBEAT") },
        { "HEARTBEAT_MS", getenv("HEARTBEAT_MS") },
        { "HEARTBEAT_LATE_MS", getenv("HEARTBEAT_LATE_MS") },
        { "HEARTBEAT_MAIN_STALL_MS", getenv("HEARTBEAT_MAIN_STALL_MS") },
        { "HEARTBEAT_ENGINE_STALL_MS", getenv("HEARTBEAT_ENGINE_STALL_MS") },
    };
    for (const auto& entry : kSwitches) {
        if (entry.value && *entry.value && !config.set(entry.key, entry.value))
            wiiu_diag_line(WIIU_LOG_WARN, "heartbeat: %s=%s isn't a value it takes, so left at its default", entry.key, entry.value);
    }
    if (!config.enabled) {
        if (withLines)
            OSReport("heartbeat: HEARTBEAT=0, no heartbeat\n");
        else
            wiiu_diag_line(WIIU_LOG_INFO, "heartbeat: HEARTBEAT=0, no stall watch");
        return false;
    }
    theBoard.setConfig(config);
    theBoard.setForeground(true, nowMs());
    sayTo = sayLine;
    lines = withLines;
    recording = !withLines;
    quitting.store(false);
    OSInitEvent(&quitEvent, FALSE, OS_EVENT_MODE_MANUAL);
    if (!callbacksRegistered) {
        ProcUIRegisterCallback(PROCUI_CALLBACK_RELEASE, released, nullptr, 100);
        ProcUIRegisterCallback(PROCUI_CALLBACK_ACQUIRE, acquired, nullptr, 100);
        callbacksRegistered = true;
    }
    int core = WIIU_CORE_ANY;
    int priority = 1;
    wiiu_thread_place("HEARTBEAT", &core, &priority);
    // On before the threads, so a thread that adds itself from now on is watched.
    board.store(&theBoard);
    bool all = true;
    int count = 0;
    for (int index = 0; index < HeartbeatTuning::kCores; ++index) {
        if (core >= 0 && index != core)
            continue;
        ++count;
        Beat& beat = beats[index];
        beat.live = OSCreateThread(&beat.thread, beatMain, index, nullptr, beat.stack + kStack, kStack, priority,
            static_cast<OSThreadAttributes>(wiiu_thread_affinity(index)));
        if (!beat.live) {
            all = false;
            continue;
        }
        OSSetThreadName(&beat.thread, kNames[index]);
        OSResumeThread(&beat.thread);
    }
    if (withLines)
        OSReport("heartbeat: a line from each core every %u ms, priority %d, a core %u ms late or a stuck thread gets a watchdog line%s\n",
            static_cast<unsigned>(config.everyMs), priority, static_cast<unsigned>(config.lateMs), all ? "" : ", a thread didn't start");
    else
        wiiu_diag_line(all ? WIIU_LOG_INFO : WIIU_LOG_WARN,
            "heartbeat: stall watch on %d core%s every %u ms, priority %d; main stuck after %u ms, engine after %u ms, a core after %u ms%s",
            count, count == 1 ? "" : "s", static_cast<unsigned>(config.everyMs), priority, static_cast<unsigned>(config.mainStallMs),
            static_cast<unsigned>(config.engineStallMs), static_cast<unsigned>(config.lateMs), all ? "" : ", a thread didn't start");
    return all;
}

}

bool start(void (*sayLine)(const char*))
{
    return begin(sayLine, true);
}

bool startStallOnly()
{
    return begin(nullptr, false);
}

void stop()
{
    if (!board.load())
        return;
    quitting.store(true);
    OSSignalEvent(&quitEvent);
    // Each gets 500 ms, and one still running is left live: its stack and OSThread are static, and
    // the next start joins it or doesn't start.
    for (unsigned core = 0; core < HeartbeatTuning::kCores; ++core) {
        Beat& beat = beats[core];
        char name[32];
        snprintf(name, sizeof(name), "heartbeat on core %u", core);
        if (beat.live && Present::joinWithin(beat.thread, 500, name))
            beat.live = false;
    }
    board.store(nullptr);
}

void add(const char* name, uint32_t stallMs)
{
    HeartbeatBoard* b = board.load();
    if (!b)
        return;
    if (b->add(name, OSGetCurrentThread(), stallMs, coreNow(), nowMs()) < 0)
        OSReport("heartbeat: the board is full, %s isn't watched\n", name);
}

Pulse watch(const char* name, uint32_t stallMs)
{
    Pulse pulse;
    HeartbeatBoard* b = board.load();
    if (!b)
        return pulse;
    int slot = b->add(name, OSGetCurrentThread(), stallMs, coreNow(), nowMs(), true);
    if (slot < 0)
        OSReport("heartbeat: the board is full, %s isn't watched\n", name);
    pulse.m_count = b->count(slot);
    return pulse;
}

uint32_t mainStallMs()
{
    return theBoard.config().mainStallMs;
}

uint32_t engineStallMs()
{
    return theBoard.config().engineStallMs;
}

void remove()
{
    if (HeartbeatBoard* b = board.load())
        b->remove(b->find(OSGetCurrentThread()));
}

void loop()
{
    if (HeartbeatBoard* b = board.load())
        b->loop(b->find(OSGetCurrentThread()), coreNow(), nowMs());
}

void at(const char* what)
{
    if (HeartbeatBoard* b = board.load())
        b->at(b->find(OSGetCurrentThread()), coreNow(), what, nowMs());
}

Mark::Mark(const char* what)
{
    HeartbeatBoard* b = board.load();
    if (!b)
        return;
    m_slot = b->find(OSGetCurrentThread());
    if (m_slot < 0)
        return;
    b->current(m_slot, m_was, m_since);
    b->at(m_slot, coreNow(), what, nowMs());
}

Mark::~Mark()
{
    if (m_slot < 0)
        return;
    if (HeartbeatBoard* b = board.load())
        b->putBack(m_slot, m_was, m_since);
}

}
