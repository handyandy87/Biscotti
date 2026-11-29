#include "GamePadInput.h"

#include "ParkGate.h"
#include "Screen.h"

#include <coreinit/debug.h>
#include <coreinit/thread.h>
#include <coreinit/time.h>
#include <cmath>
#include <cstdlib>
#include <cstring>
#include <malloc.h>
#include <proc_ui/procui.h>
#include <vpad/input.h>

// libwut exports it, but its header doesn't declare it. 1 is tight, 0 loose.
extern "C" void setVPADButtonProcMode(VPADChan, uint8_t) asm("VPADSetButtonProcMode");

namespace Present {

namespace {

// Far more than a page thread falls behind by in practice. Past it the oldest go, so a page thread
// that has stopped for good doesn't take the heap with it.
constexpr size_t kMostEvents = 512;

// The tight mode reader: every 8 ms, so a read finds the one or two samples the panel sent since the
// last, well inside the 16 VPAD keeps, a step above the main and engine threads on core 1, the core
// every other VPAD reader in the process uses.
constexpr uint32_t kReadMs = 8;
// The panel sends 180 samples a second. A read gives each sample this much before the next newer
// one, GAMEPAD_SAMPLE_MS over it.
constexpr double kSampleMs = 1000.0 / 180;
constexpr int kReaderPriority = 15;
constexpr uint32_t kReaderStack = 64 * 1024;
constexpr uint32_t kLogMs = 10000;
constexpr uint32_t kTouchLogMs = 1000;

// From ProcUI's callbacks on the main thread. The reader leaves VPAD alone while HOME has the
// foreground and sets tight mode again when it comes back.
std::atomic<bool> foreground { true };
std::atomic<uint32_t> acquires { 0 };
// The reader thread waits on this while HOME has the foreground. PRESENT_PARK=0 leaves it polling.
ParkGate gate;
bool callbacksRegistered;

uint32_t released(void*)
{
    foreground.store(false);
    gate.close();
    return 0;
}

uint32_t acquired(void*)
{
    acquires.store(acquires.load() + 1);
    foreground.store(true);
    ParkGate::Away away = gate.open();
    if (away.was)
        OSReport("present: GamePad reader, HOME had the foreground %lld ms, %llu passes made in it, parking %s\n",
            static_cast<long long>(away.ms), static_cast<unsigned long long>(away.passes), gate.parking() ? "on" : "off");
    return 0;
}

void setTight(bool tight, const char* why)
{
    setVPADButtonProcMode(VPAD_CHAN_0, tight ? 1 : 0);
    OSReport("GamePadInput: %s mode %s, VPAD says %d\n", tight ? "tight" : "loose", why,
        static_cast<int>(VPADGetButtonProcMode(VPAD_CHAN_0)));
}

// A raw calibrated coordinate as a signed number. A raw value in the panel's border can come out
// below 0, which VPAD's u16 wraps.
int signedPoint(uint16_t value)
{
    return value > 0x7fff ? static_cast<int>(value) - 0x10000 : value;
}

GamePadSample sampleFrom(const VPADStatus& status, bool blocked)
{
    VPADTouchData touch;
    VPADTouchData raw = status.tpNormal;
    VPADGetTPCalibratedPointEx(VPAD_CHAN_0, VPAD_TP_854X480, &touch, &raw);
    GamePadSample sample;
    sample.hold = status.hold;
    sample.trigger = status.trigger;
    sample.release = status.release;
    sample.touched = status.tpNormal.touched;
    sample.x = signedPoint(touch.x);
    sample.y = signedPoint(touch.y);
    sample.validity = touch.validity;
    sample.blocked = blocked;
    return sample;
}

} // namespace

struct GamePadInput::Latest {
    VPADStatus status;
    bool read { false };
    // Every trigger and release since status() last handed them out.
    uint32_t trigger { 0 };
    uint32_t release { 0 };
};

struct GamePadInput::Reader {
    OSThread thread;
    void* stack { nullptr };
    uint32_t acquires { 0 };
    bool gone { false };
    // The last sample's buttons as the keyboard saw them.
    uint32_t keyboardHold { 0 };
    VPADStatus buffer[GamePadCounts::kMostSamples];
    GamePadSample samples[GamePadCounts::kMostSamples];
};

GamePadInput::GamePadInput(Screen* screen)
    : m_screen(screen)
    , m_latest(new Latest)
{
    m_feed.ticksPerMs = OSTimerClockSpeed / 1000.0;
    m_feed.spacing = static_cast<int64_t>(std::lround(kSampleMs * m_feed.ticksPerMs));
}

GamePadInput::~GamePadInput()
{
    if (m_reader) {
        m_quitting.store(true);
        gate.quit();
        OSJoinThread(&m_reader->thread, nullptr);
        free(m_reader->stack);
        delete m_reader;
    }
    delete m_latest;
}

void GamePadInput::setRepeat(uint32_t buttons, int64_t delay, int64_t period)
{
    std::lock_guard<std::mutex> locker(m_lock);
    m_feed.edges.setRepeat(buttons, delay, period);
}

void GamePadInput::useSwitches()
{
    // VPAD_TIGHT is GAMEPAD_TIGHT's old name.
    const char* name = "GAMEPAD_TIGHT";
    const char* value = getenv("GAMEPAD_TIGHT");
    if (!value && getenv("VPAD_TIGHT")) {
        name = "VPAD_TIGHT";
        value = getenv("VPAD_TIGHT");
    }
    bool tight = TouchSettings::notOff(value);
    OSReport("GamePadInput: %s=%s, %s\n", name, value ? value : "(unset)",
        tight ? "tight mode from the next frame" : "loose mode, read once a frame");
    if (tight && m_mode.load() == Mode::Loose)
        m_mode.store(Mode::TightAsked);

    double sampleMs = TouchSettings::number(getenv("GAMEPAD_SAMPLE_MS"), kSampleMs, false);
    auto touch = TouchSettings::fromEnvironment();
    char spikes[32];
    snprintf(spikes, sizeof(spikes), touch.median ? "median" : "gate %.0f px", touch.gatePx);
    OSReport("GamePadInput: samples %.2f ms apart, settle %s, filter %s (%s, mincutoff %.3f Hz, beta %.4f), velocity over %.0f ms\n",
        sampleMs, touch.settle ? "on" : "off", touch.filter ? "on" : "off", spikes, touch.minCutoff, touch.beta,
        touch.velocity.windowMs);
    std::lock_guard<std::mutex> locker(m_lock);
    m_feed.spacing = static_cast<int64_t>(std::lround(sampleMs * m_feed.ticksPerMs));
    m_feed.track.setSettings(touch);
}

void GamePadInput::poll()
{
    if (m_mode.load() != Mode::Loose) {
        if (m_mode.load() == Mode::TightAsked)
            startReader();
        return;
    }
    VPADStatus status;
    VPADReadError error;
    int32_t count = VPADRead(VPAD_CHAN_0, &status, 1, &error);
    int64_t now = OSGetSystemTime();
    m_counts.read(count, error, now);
    if (!m_lineStart)
        m_lineStart = now;
    else if (now - m_lineStart >= static_cast<int64_t>(OSMillisecondsToTicks(kLogMs)))
        logCounts("loose", now);
    if (error == VPAD_READ_INVALID_CONTROLLER) {
        std::lock_guard<std::mutex> locker(m_lock);
        if (m_latest->read) {
            // Whatever was held goes up, so a button with repeat on doesn't run on with nobody holding it.
            GamePadSample up;
            up.release = m_feed.edges.hold();
            feedNewestFirst(m_feed, &up, 1, now, m_queue, m_counts);
        }
        m_latest->read = false;
    }
    if (count <= 0 || error != VPAD_READ_SUCCESS)
        return;
    bool blocked = m_screen && m_screen->keyboardInput(status);
    GamePadSample sample = sampleFrom(status, blocked);
    countTouches(sample.touched, now, "loose");
    std::lock_guard<std::mutex> locker(m_lock);
    keepStatus(status);
    feedNewestFirst(m_feed, &sample, 1, now, m_queue, m_counts);
    trimEvents(m_queue, kMostEvents);
}

void GamePadInput::take(std::vector<GamePadEvent>& events)
{
    std::lock_guard<std::mutex> locker(m_lock);
    events.insert(events.end(), m_queue.begin(), m_queue.end());
    m_queue.clear();
}

bool GamePadInput::pending()
{
    std::lock_guard<std::mutex> locker(m_lock);
    return !m_queue.empty();
}

bool GamePadInput::status(VPADStatus& status)
{
    std::lock_guard<std::mutex> locker(m_lock);
    if (!m_latest->read)
        return false;
    status = m_latest->status;
    status.trigger = m_latest->trigger;
    status.release = m_latest->release;
    m_latest->trigger = m_latest->release = 0;
    return true;
}

bool GamePadInput::connected()
{
    std::lock_guard<std::mutex> locker(m_lock);
    return m_latest->read;
}

int GamePadInput::recentTouches(TouchPoint* out, int most)
{
    std::lock_guard<std::mutex> locker(m_lock);
    return m_feed.track.recent(out, most);
}

// Under m_lock, with one sample, oldest first.
void GamePadInput::keepStatus(const VPADStatus& status)
{
    m_latest->status = status;
    m_latest->read = true;
    m_latest->trigger |= status.trigger;
    m_latest->release |= status.release;
}

// A read with touched of its samples touched. A line a second while touched, and one as a touch
// lifts if there wasn't one in the last second, so the system log shows the rate the samples really
// come at. A lift soon after a line drops its counts.
void GamePadInput::countTouches(int touched, int64_t now, const char* mode)
{
    if (touched) {
        if (!m_touchReads)
            m_touchLineStart = now;
        ++m_touchReads;
        m_touchSamples += touched;
    }
    if (!m_touchReads)
        return;
    int64_t second = OSMillisecondsToTicks(kTouchLogMs);
    int64_t span = now - m_touchLineStart;
    bool due = touched ? span >= second : !m_touchLineAt || now - m_touchLineAt >= second;
    if (due) {
        OSReport("GamePadInput: %s %u reads, %u samples in %u ms while touched\n", mode, m_touchReads, m_touchSamples,
            static_cast<unsigned>(OSTicksToMilliseconds(span)));
        m_touchLineAt = now;
    }
    if (due || !touched)
        m_touchReads = m_touchSamples = 0;
}

// On the main thread, from poll, so the loose reads have stopped before the reader's start.
void GamePadInput::startReader()
{
    if (!callbacksRegistered) {
        ProcUIRegisterCallback(PROCUI_CALLBACK_RELEASE, released, nullptr, 100);
        ProcUIRegisterCallback(PROCUI_CALLBACK_ACQUIRE, acquired, nullptr, 100);
        callbacksRegistered = true;
    }
    gate.reset(foreground.load(), parkWantedFromEnv());
    auto* reader = new Reader;
    reader->stack = memalign(16, kReaderStack);
    reader->acquires = acquires.load();
    if (!reader->stack
        || !OSCreateThread(&reader->thread, readerMain, 0, reinterpret_cast<char*>(this),
            static_cast<uint8_t*>(reader->stack) + kReaderStack, kReaderStack, kReaderPriority, OS_THREAD_ATTRIB_AFFINITY_CPU1)) {
        OSReport("GamePadInput: couldn't start the tight mode reader, loose mode it is\n");
        free(reader->stack);
        delete reader;
        m_mode.store(Mode::Loose);
        return;
    }
    m_reader = reader;
    m_mode.store(Mode::Tight);
    OSSetThreadName(&reader->thread, "GamePad");
    OSReport("GamePadInput: tight mode reader on core 1 at priority %d, every %u ms\n", kReaderPriority,
        static_cast<unsigned>(kReadMs));
    OSResumeThread(&reader->thread);
}

// argv is the GamePadInput that startReader handed OSCreateThread.
int GamePadInput::readerMain(int, const char** argv)
{
    auto* input = reinterpret_cast<GamePadInput*>(const_cast<char**>(argv));
    setTight(true, "on");
    input->m_counts.restart();
    input->m_counts.lastRead = 0;
    input->m_lineStart = OSGetSystemTime();
    while (gate.wait() && !input->m_quitting.load()) {
        if (foreground.load())
            input->readTight();
        OSSleepTicks(OSMillisecondsToTicks(kReadMs));
    }
    setTight(false, "back at exit");
    return 0;
}

void GamePadInput::readTight()
{
    auto& reader = *m_reader;
    if (acquires.load() != reader.acquires) {
        reader.acquires = acquires.load();
        setTight(true, "again after HOME");
        // The time away isn't a gap between reads.
        m_counts.lastRead = 0;
    }

    VPADReadError error;
    int32_t count = VPADRead(VPAD_CHAN_0, reader.buffer, GamePadCounts::kMostSamples, &error);
    int64_t now = OSGetSystemTime();
    m_counts.read(count, error, now);
    if (now - m_lineStart >= static_cast<int64_t>(OSMillisecondsToTicks(kLogMs)))
        logCounts("tight", now);

    if (error == VPAD_READ_INVALID_CONTROLLER) {
        if (!reader.gone) {
            OSReport("GamePadInput: the GamePad is gone, whatever was held goes up\n");
            reader.gone = true;
            if (m_screen && reader.keyboardHold) {
                VPADStatus up {};
                up.release = reader.keyboardHold;
                reader.keyboardHold = 0;
                m_screen->keyboardInput(up);
            }
            std::lock_guard<std::mutex> locker(m_lock);
            m_latest->read = false;
            GamePadSample up;
            up.release = m_feed.edges.hold();
            feedNewestFirst(m_feed, &up, 1, now, m_queue, m_counts);
        }
        return;
    }
    if (count <= 0 || error != VPAD_READ_SUCCESS)
        return;
    if (reader.gone) {
        reader.gone = false;
        setTight(true, "again after the GamePad came back");
    }

    // Oldest first, so the keyboard's presses come in the order they happened.
    int touched = 0;
    for (int i = count - 1; i >= 0; --i) {
        auto& status = reader.buffer[i];
        auto& sample = reader.samples[i];
        sample = sampleFrom(status, false);
        touched += sample.touched;
        status.trigger |= status.hold & ~reader.keyboardHold;
        status.release |= reader.keyboardHold & ~status.hold;
        reader.keyboardHold = status.hold;
        sample.blocked = m_screen && m_screen->keyboardInput(status);
    }
    countTouches(touched, now, "tight");
    std::lock_guard<std::mutex> locker(m_lock);
    for (int i = count - 1; i >= 0; --i)
        keepStatus(reader.buffer[i]);
    feedNewestFirst(m_feed, reader.samples, count, now, m_queue, m_counts);
    trimEvents(m_queue, kMostEvents);
}

void GamePadInput::logCounts(const char* mode, int64_t now)
{
    auto& counts = m_counts;
    OSReport("GamePadInput: %s, %u s: %u reads, %u samples, %u touched, %u full, %u empty, %u presses, %u releases, "
             "%u mismatches, %u errors (last %d), worst gap %u ms\n",
        mode, static_cast<unsigned>(OSTicksToMilliseconds(now - m_lineStart) / 1000), counts.reads, counts.samples,
        counts.touched, counts.full, counts.empty, counts.presses, counts.releases, counts.mismatches, counts.errors, counts.lastError,
        static_cast<unsigned>(OSTicksToMilliseconds(counts.worstGap)));
    counts.restart();
    m_lineStart = now;
}

} // namespace Present
