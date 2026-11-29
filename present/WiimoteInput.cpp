#include "WiimoteInput.h"

#include "BoundedWait.h"
#include "Heartbeat.h"
#include "ParkGate.h"
#include "WiimoteKeyboardSamples.h"
#include "WiimoteSpeaker.h"
#include "wiiucompat.h"

#include <coreinit/debug.h>
#include <coreinit/thread.h>
#include <coreinit/time.h>
#include <cstdlib>
#include <malloc.h>
#include <memory>
#include <padscore/kpad.h>
#include <padscore/wpad.h>
#include <proc_ui/procui.h>
#include <sndcore2/core.h>
#include <sndcore2/rmt.h>
#include <vpad/input.h>

// Exported by padscore, not declared by wut's headers (wut declares the last as WPADIsEnableWBC,
// which isn't an export).
extern "C" void KPADSetPosParam(KPADChan channel, float playRadius, float sensitivity);
extern "C" void KPADEnableStickCrossClamp(void);
extern "C" void KPADDisableMplsZeroPlay(KPADChan channel);
extern "C" void KPADEnableMplsAccRevise(KPADChan channel);
extern "C" void KPADSetMplsAccReviseParam(KPADChan channel, float revisePower, float reviseRange);
extern "C" BOOL WPADIsEnabledWBC(void);

namespace Present {

namespace {

constexpr uint32_t kInputMs = 5;
constexpr uint32_t kInfoPollMs = 100;
constexpr uint32_t kInputStack = 64 * 1024;
constexpr uint32_t kInfoStack = 32 * 1024;
constexpr uint32_t kSpeakerStack = 16 * 1024;
// The longest a pass of each thread's loop takes before the heartbeat's watchdog calls it stuck. The
// info thread's WPADGetInfo takes up to 420 ms a channel.
constexpr uint32_t kInputStallMs = 2000;
constexpr uint32_t kInfoStallMs = 3000;
constexpr uint32_t kSpeakerStallMs = 1000;
// How long stop() waits for each thread. The info thread's pass is the longest, four channels of
// WPADGetInfo.
constexpr uint32_t kStopWaitMs = 3000;

// From KPAD's connect callback, on a system thread: only atomics. WPAD's own connect callback is
// never set, since the two would replace each other.
std::atomic<uint32_t> connectCount[WiimoteReaderTuning::kChannels];
std::atomic<int> connectError[WiimoteReaderTuning::kChannels];
std::atomic<bool> connectDropped[WiimoteReaderTuning::kChannels];

void onConnect(WPADChan channel, WPADError error)
{
    if (channel < 0 || channel >= WiimoteReaderTuning::kChannels)
        return;
    connectError[channel].store(error);
    if (error != 0)
        connectDropped[channel].store(true);
    connectCount[channel].fetch_add(1);
}

// ProcUI's callbacks run on the main thread and only tell the reader. The registration can't be
// undone, so it happens once and the callbacks find the reader that's running.
std::atomic<WiimoteReader*> active { nullptr };
std::atomic<WiimoteSpeaker*> activeSpeaker { nullptr };
// The three threads wait on this while HOME has the foreground.
std::atomic<ParkGate*> activeGate { nullptr };
bool callbacksRegistered;

uint32_t released(void*)
{
    if (ParkGate* gate = activeGate.load())
        gate->close();
    if (WiimoteReader* reader = active.load())
        reader->release();
    if (WiimoteSpeaker* speaker = activeSpeaker.load())
        speaker->release();
    return 0;
}

uint32_t acquired(void*)
{
    if (WiimoteReader* reader = active.load())
        reader->acquire();
    if (WiimoteSpeaker* speaker = activeSpeaker.load())
        speaker->acquire();
    // Last, so a thread that wakes finds the reader and the speaker in the foreground.
    if (ParkGate* gate = activeGate.load()) {
        ParkGate::Away away = gate->open();
        if (away.was)
            OSReport("present: Wii Remote threads, HOME had the foreground %lld ms, %llu passes made in it, parking %s\n",
                static_cast<long long>(away.ms), static_cast<unsigned long long>(away.passes), gate->parking() ? "on" : "off");
    }
    return 0;
}

// WPADControlSpeaker's callback, on padscore's thread.
void speakerDone(WPADChan channel, WPADError error)
{
    if (WiimoteSpeaker* speaker = activeSpeaker.load())
        speaker->done(static_cast<int>(channel), static_cast<int>(error));
}

bool hasNunchuk(uint8_t extension) { return extension == WPAD_EXT_NUNCHUK || extension == WPAD_EXT_MPLUS_NUNCHUK; }
bool hasClassic(uint8_t extension) { return extension == WPAD_EXT_CLASSIC || extension == WPAD_EXT_MPLUS_CLASSIC; }
bool hasPro(uint8_t extension) { return extension == WPAD_EXT_PRO_CONTROLLER; }

// The browser's MotionPlus drift correction from the accelerometer.
constexpr float kMplsRevisePower = 0.03f;
constexpr float kMplsReviseRange = 0.4f;

// WPADIsMplsAttached's answers, from its callback on a system thread. outAttached has to stay put
// until the callback, so it lives here.
BOOL mplsAttached[WiimoteReaderTuning::kChannels];
std::atomic<int> mplsAnswer[WiimoteReaderTuning::kChannels];
std::atomic<bool> mplsAsking[WiimoteReaderTuning::kChannels];

void onMplsAttached(WPADChan channel, WPADError error)
{
    if (channel < 0 || channel >= WiimoteReaderTuning::kChannels)
        return;
    mplsAnswer[channel].store(error == 0 ? (mplsAttached[channel] ? 1 : 0) : -1);
    mplsAsking[channel].store(false);
}

class ConsoleHardware : public WiimoteHardware {
public:
    explicit ConsoleHardware(std::function<void(const char*)> sink)
        : m_sink(std::move(sink))
    {
        for (int channel = 0; channel < WiimoteReaderTuning::kChannels; ++channel)
            m_seen[channel] = connectCount[channel].load();
    }

    // Only the input thread reads.
    int read(int channel, WiimoteReading* out, int most, int& error) override
    {
        Heartbeat::Mark mark("KPADReadEx");
        KPADError kpadError = KPAD_ERROR_OK;
        if (most > WiimoteReaderTuning::kMostSamples)
            most = WiimoteReaderTuning::kMostSamples;
        uint32_t count = KPADReadEx(static_cast<KPADChan>(channel), m_buffer, static_cast<uint32_t>(most), &kpadError);
        error = static_cast<int>(kpadError);
        if (count > static_cast<uint32_t>(most))
            count = static_cast<uint32_t>(most);
        bool mpls = count && KPADGetMplsStatus(static_cast<KPADChan>(channel)) != WPAD_MPLS_MODE_DISABLE;
        for (uint32_t i = 0; i < count; ++i)
            convert(m_buffer[i], out[i], mpls);
        if (count)
            keyboard.feed(channel, m_buffer, static_cast<int>(count));
        return static_cast<int>(count);
    }

    int probe(int channel, uint8_t& extension) override
    {
        Heartbeat::Mark mark("WPADProbe");
        WPADExtensionType type = WPAD_EXT_UNKNOWN;
        int result = WPADProbe(static_cast<WPADChan>(channel), &type);
        extension = static_cast<uint8_t>(type);
        return result;
    }

    // Takes 174 to 419 ms, so only the info thread calls it.
    int info(int channel, int8_t& battery) override
    {
        Heartbeat::Mark mark("WPADGetInfo");
        WPADInfo info = { };
        WPADError error = WPADGetInfo(static_cast<WPADChan>(channel), &info);
        battery = info.batteryLevel <= 4 ? static_cast<int8_t>(info.batteryLevel) : -1;
        return static_cast<int>(error);
    }

    bool takeConnect(int channel, int& error, bool& dropped) override
    {
        uint32_t count = connectCount[channel].load();
        if (count == m_seen[channel])
            return false;
        m_seen[channel] = count;
        error = connectError[channel].load();
        dropped = connectDropped[channel].exchange(false);
        return true;
    }

    void enableDpd(int channel) override
    {
        Heartbeat::Mark mark("KPADEnableDPD");
        KPADEnableDPD(static_cast<KPADChan>(channel));
    }
    void gamePadSensorBar(bool on) override
    {
        Heartbeat::Mark mark("VPADSetSensorBar");
        VPADSetSensorBar(VPAD_CHAN_0, on ? TRUE : FALSE);
    }
    void motor(int channel, bool on) override
    {
        Heartbeat::Mark mark("WPADControlMotor");
        WPADControlMotor(static_cast<WPADChan>(channel), on ? TRUE : FALSE);
    }

    bool motorEnabled() override
    {
        Heartbeat::Mark mark("WPADIsMotorEnabled");
        return WPADIsMotorEnabled() != 0;
    }

    int led(int channel, uint8_t bits) override
    {
        Heartbeat::Mark mark("WPADControlLed");
        return static_cast<int>(WPADControlLed(static_cast<WPADChan>(channel), static_cast<WPADLed>(bits), nullptr));
    }

    void pointerParams(int channel, float play, float gain) override
    {
        Heartbeat::Mark mark("KPADSetPosParam");
        KPADSetPosParam(static_cast<KPADChan>(channel), play, gain);
    }

    void crossClamp() override { KPADEnableStickCrossClamp(); }

    int motionPlusPresent(int channel) override
    {
        Heartbeat::Mark mark("WPADIsMplsAttached");
        if (WPADIsMplsIntegrated(static_cast<WPADChan>(channel)) == 1)
            return 1;
        int answer = mplsAnswer[channel].load();
        if (!mplsAsking[channel].exchange(true)
            && WPADIsMplsAttached(static_cast<WPADChan>(channel), &mplsAttached[channel], onMplsAttached) != 0)
            mplsAsking[channel].store(false);
        return answer;
    }

    void motionPlus(int channel, int mode) override
    {
        Heartbeat::Mark mark("KPADEnableMpls");
        KPADChan chan = static_cast<KPADChan>(channel);
        if (!mode) {
            KPADDisableMpls(chan);
            return;
        }
        KPADDisableMplsZeroPlay(chan);
        KPADEnableMplsAccRevise(chan);
        KPADSetMplsAccReviseParam(chan, kMplsRevisePower, kMplsReviseRange);
        KPADEnableMpls(chan, static_cast<KPADMplsMode>(mode));
    }
    int64_t now() override { return OSTicksToMicroseconds(OSGetSystemTime()); }

    void log(const char* line) override
    {
        Heartbeat::Mark mark("log");
        OSReport("%s\n", line);
        if (m_sink)
            m_sink(line);
    }
    void phase(const char* what) override { Heartbeat::at(what); }

private:
    static void convert(const KPADStatus& s, WiimoteReading& r, bool mpls)
    {
        WiimoteSample& out = r.sample;
        out = WiimoteSample();
        r.charging = r.wired = false;
        out.extension = static_cast<uint8_t>(s.extensionType);
        out.coreHold = s.hold;
        out.posX = s.pos.x;
        out.posY = s.pos.y;
        out.posValid = s.posValid;
        out.accX = s.acc.x;
        out.accY = s.acc.y;
        out.accZ = s.acc.z;
        // KPAD's MotionPlus rates, in turns a second, which wut calls acc.
        if (mpls && s.extensionType >= WPAD_EXT_MPLUS && s.extensionType <= WPAD_EXT_MPLUS_CLASSIC) {
            out.mplsValid = true;
            out.gyroX = s.mplus.acc.x;
            out.gyroY = s.mplus.acc.y;
            out.gyroZ = s.mplus.acc.z;
        }
        if (hasNunchuk(s.extensionType)) {
            out.extensionHold = s.nunchuk.hold;
            out.leftX = s.nunchuk.stick.x;
            out.leftY = s.nunchuk.stick.y;
        } else if (hasClassic(s.extensionType)) {
            out.extensionHold = s.classic.hold;
            out.leftX = s.classic.leftStick.x;
            out.leftY = s.classic.leftStick.y;
            out.rightX = s.classic.rightStick.x;
            out.rightY = s.classic.rightStick.y;
            out.leftTrigger = s.classic.leftTrigger;
            out.rightTrigger = s.classic.rightTrigger;
        } else if (hasPro(s.extensionType)) {
            out.extensionHold = s.pro.hold;
            out.leftX = s.pro.leftStick.x;
            out.leftY = s.pro.leftStick.y;
            out.rightX = s.pro.rightStick.x;
            out.rightY = s.pro.rightStick.y;
            r.charging = s.pro.charging != 0;
            r.wired = s.pro.wired != 0;
        }
    }

    std::function<void(const char*)> m_sink;
    uint32_t m_seen[WiimoteReaderTuning::kChannels] { };
    KPADStatus m_buffer[WiimoteReaderTuning::kMostSamples];

public:
    // Every batch the input thread reads, for the keyboard.
    WiimoteKeyboardSamples<KPADStatus, WiimoteReaderTuning::kChannels> keyboard;
};

// The speaker calls. Only the pump thread encodes and sends, so each channel's WENCParams needs no
// lock.
class ConsoleSpeakerHardware : public WiimoteSpeakerHardware {
public:
    explicit ConsoleSpeakerHardware(WiimoteHardware& reader)
        : m_reader(reader)
    {
    }

    int32_t samplesLeft() override
    {
        Heartbeat::Mark mark("AXRmtGetSamplesLeft");
        return static_cast<int32_t>(AXRmtGetSamplesLeft());
    }
    bool axUp() override { return AXIsInit(); }
    uint32_t samples(int channel, int16_t* out, uint32_t count) override
    {
        Heartbeat::Mark mark("AXRmtGetSamples");
        return AXRmtGetSamples(static_cast<uint32_t>(channel), out, count);
    }
    uint32_t advance(uint32_t count) override
    {
        Heartbeat::Mark mark("AXRmtAdvancePtr");
        return AXRmtAdvancePtr(count);
    }

    void encode(int channel, bool continuing, const int16_t* samples, uint32_t count, uint8_t* out) override
    {
        Heartbeat::Mark mark("WENCGetEncodeData");
        m_before[channel] = m_wenc[channel];
        WENCGetEncodeData(&m_wenc[channel], continuing ? TRUE : FALSE, samples, count, out);
    }
    void undo(int channel) override { m_wenc[channel] = m_before[channel]; }

    bool canSend(int channel) override
    {
        Heartbeat::Mark mark("WPADCanSendStreamData");
        return WPADCanSendStreamData(static_cast<WPADChan>(channel)) != 0;
    }
    int send(int channel, const uint8_t* data, uint32_t size) override
    {
        Heartbeat::Mark mark("WPADSendStreamData");
        return static_cast<int>(WPADSendStreamData(static_cast<WPADChan>(channel), data, size));
    }
    int control(int channel, int command) override
    {
        Heartbeat::Mark mark("WPADControlSpeaker");
        return static_cast<int>(WPADControlSpeaker(static_cast<WPADChan>(channel), static_cast<WPADSpeakerCmd>(command), speakerDone));
    }
    int volume() override
    {
        Heartbeat::Mark mark("WPADGetSpeakerVolume");
        return WPADGetSpeakerVolume();
    }
    int64_t now() override { return OSTicksToMicroseconds(OSGetSystemTime()); }
    void log(const char* line) override { m_reader.log(line); }

private:
    WiimoteHardware& m_reader;
    WENCParams m_wenc[WiimoteSpeakerTuning::kChannels] { };
    WENCParams m_before[WiimoteSpeakerTuning::kChannels] { };
};

// WIIMOTE_SPEAKER, WIIMOTE_SPEAKER_CONNECT, WIIMOTE_SPEAKER_SOURCE and WIIMOTE_SPEAKER_LEAD from env.txt.
WiimoteSpeakerConfig speakerConfigFromEnv(WiimoteHardware& hardware)
{
    WiimoteSpeakerConfig config;
    for (const char* key : { "WIIMOTE_SPEAKER", "WIIMOTE_SPEAKER_CONNECT", "WIIMOTE_SPEAKER_SOURCE", "WIIMOTE_SPEAKER_LEAD" }) {
        const char* value = getenv(key);
        if (!value || !*value || config.set(key, value))
            continue;
        char line[120];
        snprintf(line, sizeof line, "WiimoteSpeaker: %s=%s isn't a value it takes, so left at its default", key, value);
        hardware.log(line);
    }
    return config;
}

struct Worker {
    OSThread thread;
    void* stack { nullptr };
    bool started { false };
};

// The thread table's row, or core 1 priority 16 when the row isn't there.
void place(const char* row, int& core, int& priority)
{
    core = WIIU_CORE_ANY;
    priority = 16;
    wiiu_thread_place(row, &core, &priority);
}

} // namespace

struct WiimoteInput::Impl {
    std::unique_ptr<ConsoleHardware> hardware;
    std::unique_ptr<WiimoteReader> reader;
    std::unique_ptr<ConsoleSpeakerHardware> speakerHardware;
    std::unique_ptr<WiimoteSpeaker> speaker;
    // WIIMOTE_SPEAKER=1. Off, speakers() answers nullptr and the pump never starts.
    bool speakerOn { false };
    // Closed while HOME has the foreground, and PRESENT_PARK=0 leaves the threads polling through it.
    ParkGate gate;
    Worker input;
    Worker info;
    Worker pump;
};

WiimoteInput::WiimoteInput() = default;

WiimoteInput::~WiimoteInput()
{
    stop();
}

void WiimoteInput::setLogSink(std::function<void(const char*)> sink)
{
    m_sink = std::move(sink);
}

static int inputMain(int, const char** argv)
{
    auto* impl = reinterpret_cast<WiimoteInput::Impl*>(const_cast<char**>(argv));
    Heartbeat::add("Wiimote input", kInputStallMs);
    impl->reader->start();
    while (impl->gate.wait()) {
        Heartbeat::loop();
        impl->reader->step();
        Heartbeat::at("sleep");
        OSSleepTicks(OSMillisecondsToTicks(kInputMs));
    }
    Heartbeat::remove();
    return 0;
}

// Wii Remotes with a speaker: connected, not Away, not a Pro Controller.
static uint8_t speakersPresent(WiimoteReader& reader)
{
    uint8_t present = 0;
    for (int channel = 0; channel < WiimoteReaderTuning::kChannels; ++channel) {
        WiimoteInfo info = reader.info(channel);
        if (info.connected && info.link == WiimoteLink::Connected && info.kind != WiimoteKind::Pro && info.kind != WiimoteKind::None)
            present |= static_cast<uint8_t>(1u << channel);
    }
    return present;
}

static int speakerMain(int, const char** argv)
{
    auto* impl = reinterpret_cast<WiimoteInput::Impl*>(const_cast<char**>(argv));
    Heartbeat::add("Wiimote speaker", kSpeakerStallMs);
    while (impl->gate.wait()) {
        Heartbeat::loop();
        int64_t next = impl->speaker->step(speakersPresent(*impl->reader));
        Heartbeat::at("sleep");
        OSSleepTicks(OSMicrosecondsToTicks(next));
    }
    Heartbeat::remove();
    return 0;
}

static int infoMain(int, const char** argv)
{
    auto* impl = reinterpret_cast<WiimoteInput::Impl*>(const_cast<char**>(argv));
    Heartbeat::add("Wiimote info", kInfoStallMs);
    while (impl->gate.wait()) {
        Heartbeat::loop();
        impl->reader->infoStep();
        Heartbeat::at("sleep");
        OSSleepTicks(OSMillisecondsToTicks(kInfoPollMs));
    }
    Heartbeat::remove();
    return 0;
}

bool WiimoteInput::start()
{
    if (m_impl)
        return true;
    auto impl = std::make_unique<Impl>();
    impl->hardware = std::make_unique<ConsoleHardware>(m_sink);
    WiimoteConfig config = wiimoteConfigFrom([](const char* key) { return getenv(key); }, *impl->hardware);
    if (!config.enabled) {
        impl->hardware->log("WiimoteInput: WIIMOTE=0, KPAD left alone");
        return false;
    }
    impl->reader = std::make_unique<WiimoteReader>(*impl->hardware, config);
    impl->reader->setHitTest(m_hitTest);
    impl->speakerHardware = std::make_unique<ConsoleSpeakerHardware>(*impl->hardware);
    WiimoteSpeakerConfig speakerConfig = speakerConfigFromEnv(*impl->hardware);
    impl->speaker = std::make_unique<WiimoteSpeaker>(*impl->speakerHardware, speakerConfig);
    impl->speakerOn = speakerConfig.enabled;
    WiimoteReader* reader = impl->reader.get();
    impl->speaker->setPointerOwner([reader] { return reader->pointerOwner(); });

    if (!callbacksRegistered) {
        ProcUIRegisterCallback(PROCUI_CALLBACK_RELEASE, released, nullptr, 100);
        ProcUIRegisterCallback(PROCUI_CALLBACK_ACQUIRE, acquired, nullptr, 100);
        callbacksRegistered = true;
    }
    // Pro Controller support and the Balance Board first, then KPAD, then the callback on each channel.
    WPADEnableURCC(TRUE);
    if (config.balanceBoard)
        WPADEnableWBC();
    char line[120];
    KPADInit();
    int32_t most = KPADSetMaxControllers(WiimoteReaderTuning::kChannels);
    // MotionPlus's work area, once for the app's life: KPAD keeps using it after a stop.
    static void* mplsWork;
    if (config.motion.motionPlus && !mplsWork) {
        uint32_t size = KPADGetMplsWorkSize();
        mplsWork = size ? memalign(64, size) : nullptr;
        if (mplsWork)
            KPADSetMplsWorkarea(mplsWork);
        snprintf(line, sizeof line, "WiimoteInput: MotionPlus work area %u bytes%s", static_cast<unsigned>(size),
            mplsWork ? "" : ", couldn't get it");
        impl->hardware->log(line);
    }
    for (int channel = 0; channel < WiimoteReaderTuning::kChannels; ++channel)
        KPADSetConnectCallback(static_cast<KPADChan>(channel), onConnect);
    snprintf(line, sizeof line, "WiimoteInput: KPADInit, KPADSetMaxControllers(4) = %d, max %u, URC %d, WBC %d, motors %d",
        static_cast<int>(most), static_cast<unsigned>(KPADGetMaxControllers()), static_cast<int>(WPADIsEnabledURC()),
        static_cast<int>(WPADIsEnabledWBC()), static_cast<int>(WPADIsMotorEnabled()));
    impl->hardware->log(line);

    struct Row {
        const char* key;
        Worker* worker;
        OSThreadEntryPointFn entry;
        uint32_t stackSize;
        const char* name;
    };
    Row rows[] = {
        { "WIIMOTE_INPUT", &impl->input, inputMain, kInputStack, "Wiimote input" },
        { "WIIMOTE_INFO", &impl->info, infoMain, kInfoStack, "Wiimote info" },
        { "WIIMOTE_SPEAKER", &impl->pump, speakerMain, kSpeakerStack, "Wiimote speaker" },
    };
    impl->gate.reset(true, parkWantedFromEnv());
    active.store(impl->reader.get());
    activeGate.store(&impl->gate);
    activeSpeaker.store(impl->speaker.get());
    snprintf(line, sizeof line, "WiimoteSpeaker: WIIMOTE_SPEAKER=%d%s, WIIMOTE_SPEAKER_CONNECT=%d, source %s, lead %d, system volume %d",
        speakerConfig.enabled ? 1 : 0, speakerConfig.enabled ? "" : " (the default, WIIMOTE_SPEAKER=1 turns the speakers on)", speakerConfig.connectSound ? 1 : 0,
        speakerConfig.source == WiimoteSpeakerSource::Ax ? "ax" : "pcm", speakerConfig.lead, static_cast<int>(WPADGetSpeakerVolume()));
    impl->hardware->log(line);
    for (Row& row : rows) {
        // Unless WIIMOTE_SPEAKER=1 the pump never runs.
        if (row.worker == &impl->pump && !speakerConfig.enabled)
            continue;
        int core, priority;
        place(row.key, core, priority);
        Worker& worker = *row.worker;
        worker.stack = memalign(16, row.stackSize);
        if (!worker.stack
            || !OSCreateThread(&worker.thread, row.entry, 0, reinterpret_cast<char*>(impl.get()),
                static_cast<uint8_t*>(worker.stack) + row.stackSize, row.stackSize, priority,
                static_cast<OSThreadAttributes>(wiiu_thread_affinity(core)))) {
            impl->hardware->log("WiimoteInput: couldn't start a thread, Wii Remotes stay off");
            impl->gate.quit();
            for (Row& started : rows) {
                if (started.worker->started)
                    OSJoinThread(&started.worker->thread, nullptr);
                free(started.worker->stack);
            }
            active.store(nullptr);
            activeSpeaker.store(nullptr);
            activeGate.store(nullptr);
            return false;
        }
        worker.started = true;
        OSSetThreadName(&worker.thread, row.name);
        snprintf(line, sizeof line, "WiimoteInput: %s thread, row %s, core %d priority %d (-1 is any core)", row.name,
            row.key, core, priority);
        impl->hardware->log(line);
        OSResumeThread(&worker.thread);
    }
    m_impl = impl.release();
    return true;
}

void WiimoteInput::stop()
{
    if (!m_impl)
        return;
    active.store(nullptr);
    activeSpeaker.store(nullptr);
    activeGate.store(nullptr);
    m_impl->gate.quit();
    struct Joined {
        Worker* worker;
        const char* name;
    };
    bool stuck = false;
    for (const Joined& joined : { Joined { &m_impl->input, "Wii Remote input thread" }, Joined { &m_impl->info, "Wii Remote info thread" },
             Joined { &m_impl->pump, "Wii Remote speaker thread" } }) {
        if (joined.worker->started && !joinWithin(joined.worker->thread, kStopWaitMs, joined.name)) {
            stuck = true;
            continue;
        }
        free(joined.worker->stack);
    }
    if (stuck) {
        // The thread still uses the reader, the speaker and its own stack, so they stay.
        OSReport("WiimoteInput: a thread is still running, its state stays for the rest of the process and the motors are left\n");
        m_impl = nullptr;
        return;
    }
    m_impl->reader->motorsOff();
    m_impl->speaker->stop();
    m_impl->reader->motionPlusOff();
    delete m_impl;
    m_impl = nullptr;
}

void WiimoteInput::take(std::vector<WiimoteEvent>& events)
{
    if (m_impl)
        m_impl->reader->take(events);
}

bool WiimoteInput::keyboardStatus(int channel, KPADStatus& status)
{
    if (!m_impl)
        return false;
    if (m_impl->reader->info(channel).link != WiimoteLink::Connected) {
        m_impl->hardware->keyboard.reset(channel);
        return false;
    }
    return m_impl->hardware->keyboard.take(channel, status);
}

WiimoteInfo WiimoteInput::info(int channel)
{
    return m_impl ? m_impl->reader->info(channel) : WiimoteInfo();
}

WiimoteAnalog WiimoteInput::analog(int channel)
{
    return m_impl ? m_impl->reader->analog(channel) : WiimoteAnalog();
}

uint32_t WiimoteInput::buttons(int channel)
{
    return m_impl ? m_impl->reader->buttons(channel) : 0;
}

bool WiimoteInput::pointer(float& x, float& y)
{
    x = y = 0;
    return m_impl && m_impl->reader->pointer(x, y);
}

WiimotePointerState WiimoteInput::pointerState(int channel)
{
    return m_impl ? m_impl->reader->pointerState(channel) : WiimotePointerState();
}

bool WiimoteInput::tiltOn(int channel)
{
    return m_impl && m_impl->reader->tiltOn(channel);
}

int WiimoteInput::motionPlusMode(int channel)
{
    return m_impl ? m_impl->reader->motionPlusMode(channel) : 0;
}

int WiimoteInput::pointerOwner()
{
    return m_impl ? m_impl->reader->pointerOwner() : -1;
}

bool WiimoteInput::pointerMode()
{
    return m_impl && m_impl->reader->pointerMode();
}

bool WiimoteInput::rawPos(int channel, float& posX, float& posY, int64_t& age)
{
    int64_t time;
    if (!m_impl || !m_impl->reader->rawPos(channel, posX, posY, time))
        return false;
    age = m_impl->reader->now() - time;
    return true;
}

bool WiimoteInput::setCalibration(const WiimoteCalibration& calibration)
{
    return m_impl && m_impl->reader->setCalibration(calibration);
}

WiimoteCalibration WiimoteInput::calibration()
{
    return m_impl ? m_impl->reader->calibration() : WiimoteCalibration { };
}

void WiimoteInput::setBlocked(bool blocked)
{
    if (m_impl)
        m_impl->reader->setBlocked(blocked);
}

void WiimoteInput::setMap(WiimoteKind kind, const std::vector<WiimoteBinding>& rows)
{
    if (m_impl)
        m_impl->reader->setMap(kind, rows);
}

bool WiimoteInput::rumble(int channel, WiimoteRumbleKind kind)
{
    return m_impl && m_impl->reader->rumble(channel, kind);
}

bool WiimoteInput::rumble(int channel, WiimoteRumbleKind kind, const WiimotePulse& pulse)
{
    return m_impl && m_impl->reader->rumble(channel, kind, pulse);
}

void WiimoteInput::setMediaPlaying(bool playing)
{
    if (!m_impl)
        return;
    m_impl->reader->setMediaPlaying(playing);
    m_impl->speaker->mediaSession(playing);
}

RemoteSpeakers* WiimoteInput::speakers()
{
    return m_impl && m_impl->speakerOn ? m_impl->speaker.get() : nullptr;
}

void WiimoteInput::setSpeakerGain(float gain)
{
    if (m_impl)
        m_impl->speaker->setGain(gain);
}

void WiimoteInput::setSpeakerMuted(bool muted)
{
    if (m_impl)
        m_impl->speaker->setMuted(muted);
}

void WiimoteInput::setSpeakerMuteForMedia(bool on)
{
    if (m_impl)
        m_impl->speaker->setMuteForMedia(on);
}

WiimoteSpeaker* WiimoteInput::speaker()
{
    return m_impl ? m_impl->speaker.get() : nullptr;
}

void WiimoteInput::hover(uint32_t target)
{
    if (m_impl)
        m_impl->reader->hover(target);
}

uint32_t WiimoteInput::hoverTarget()
{
    return m_impl ? m_impl->reader->hoverTarget() : 0;
}

void WiimoteInput::setHitTest(std::function<uint32_t(float x, float y)> hitTest)
{
    m_hitTest = std::move(hitTest);
}

} // namespace Present
