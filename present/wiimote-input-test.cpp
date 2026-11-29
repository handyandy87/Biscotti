// WiimoteReader on the Mac with a fake KPAD behind WiimoteHardware: the env.txt switches, a remote
// that was connected before start, batches that come newest first with one read's time, a drop and
// reconnect, HOME and the acquire that follows, probes that find extension changes, battery and
// charging, the slow info call with no lock held, and a long run with the log kept short. Then the
// outputs: the pointer filter and stick clamp, LEDs, the hover and select pulses from a fake hit test,
// and the motor off at HOME, on a drop, from the watchdog, during a video and at exit.
// make wiimote-input-test runs it.

#include "WiimoteReader.h"

#include <cstdio>
#include <cstring>
#include <map>
#include <string>
#include <vector>

using namespace Present;
using Kind = WiimoteEvent::Kind;
using Action = WiimoteAction;

static int failures = 0;

#define CHECK(condition)                                                          \
    do {                                                                          \
        if (!(condition)) {                                                       \
            std::printf("%s:%d: failed: %s\n", __FILE__, __LINE__, #condition);   \
            ++failures;                                                           \
        }                                                                         \
    } while (0)

constexpr int64_t kMs = 1000;
constexpr uint32_t kCoreA = 0x0800, kCoreB = 0x0400;
constexpr uint32_t kProA = 0x10;

struct Fake : WiimoteHardware {
    struct Channel {
        // What the next reads give, newest first, one entry per call.
        std::vector<std::vector<WiimoteReading>> reads;
        int readError { WiimoteTuning::kReadNoSamples };
        int probeResult { -1 };
        uint8_t probeExtension { WiimoteExtension::NotFound };
        int infoResult { 0 };
        int8_t battery { 4 };
        bool callback { false };
        int callbackError { 0 };
        bool dropped { false };
        int dpd { 0 };
        bool motor { false };
        int motorCalls { 0 };
        // On and off times of the motor, in order.
        std::vector<int64_t> motorEdges;
        int ledBits { -1 };
        int ledCalls { 0 };
        float play { -1 };
        float gain { -1 };
        int pointerParamCalls { 0 };
        int mplsPresent { 0 };
        int mplsAsked { 0 };
        // Every mode motionPlus() set, in order.
        std::vector<int> mplsModes;
    };
    Channel channels[4];
    int64_t clock { 1000000 };
    int sensorBar { -1 };
    int sensorBarCalls { 0 };
    int readCalls { 0 };
    int infoCalls { 0 };
    int crossClamps { 0 };
    std::vector<std::string> lines;
    std::function<void()> inInfo;

    int read(int channel, WiimoteReading* out, int most, int& error) override
    {
        ++readCalls;
        Channel& c = channels[channel];
        if (c.reads.empty()) {
            error = c.readError;
            return 0;
        }
        auto batch = c.reads.front();
        c.reads.erase(c.reads.begin());
        int count = 0;
        for (auto& reading : batch) {
            if (count < most)
                out[count++] = reading;
        }
        error = 0;
        return count;
    }
    int probe(int channel, uint8_t& extension) override
    {
        extension = channels[channel].probeExtension;
        return channels[channel].probeResult;
    }
    int info(int channel, int8_t& battery) override
    {
        ++infoCalls;
        if (inInfo)
            inInfo();
        battery = channels[channel].battery;
        return channels[channel].infoResult;
    }
    bool takeConnect(int channel, int& error, bool& dropped) override
    {
        Channel& c = channels[channel];
        if (!c.callback)
            return false;
        c.callback = false;
        error = c.callbackError;
        dropped = c.dropped;
        c.dropped = false;
        return true;
    }
    void enableDpd(int channel) override { ++channels[channel].dpd; }
    void gamePadSensorBar(bool on) override
    {
        sensorBar = on ? 1 : 0;
        ++sensorBarCalls;
    }
    bool motorSetting { true };
    int settingReads { 0 };
    bool motorEnabled() override
    {
        ++settingReads;
        return motorSetting;
    }
    void motor(int channel, bool on) override
    {
        Channel& c = channels[channel];
        ++c.motorCalls;
        if (on != c.motor)
            c.motorEdges.push_back(clock);
        c.motor = on;
    }
    int led(int channel, uint8_t bits) override
    {
        ++channels[channel].ledCalls;
        channels[channel].ledBits = bits;
        return 0;
    }
    void pointerParams(int channel, float play, float gain) override
    {
        Channel& c = channels[channel];
        ++c.pointerParamCalls;
        c.play = play;
        c.gain = gain;
    }
    void crossClamp() override { ++crossClamps; }
    int motionPlusPresent(int channel) override
    {
        ++channels[channel].mplsAsked;
        return channels[channel].mplsPresent;
    }
    void motionPlus(int channel, int mode) override { channels[channel].mplsModes.push_back(mode); }
    int64_t now() override { return clock; }
    void log(const char* line) override { lines.push_back(line); }

    bool logged(const char* text) const
    {
        for (auto& line : lines) {
            if (line.find(text) != std::string::npos)
                return true;
        }
        return false;
    }
};

static WiimoteReading remote(uint32_t hold = 0, int8_t posValid = 0)
{
    WiimoteReading r;
    r.sample.extension = WiimoteExtension::Core;
    r.sample.coreHold = hold;
    r.sample.posValid = posValid;
    r.sample.accY = -1;
    return r;
}

static WiimoteReading pro(uint32_t hold, bool charging = false, bool wired = false)
{
    WiimoteReading r;
    r.sample.extension = WiimoteExtension::Pro;
    r.sample.extensionHold = hold;
    r.charging = charging;
    r.wired = wired;
    return r;
}

struct Rig {
    Fake hw;
    WiimoteReader reader;
    std::vector<WiimoteEvent> events;

    // The connect pulse is off unless a test asks for it, so it doesn't run under the others.
    explicit Rig(const WiimoteConfig& config = { }, bool connectPulse = false)
        : reader(hw, withConnect(config, connectPulse))
    {
    }

    static WiimoteConfig withConnect(WiimoteConfig config, bool on)
    {
        config.rumbleConnect = on;
        return config;
    }

    int count(Kind kind, Action action = Action::None, int channel = -1) const
    {
        int n = 0;
        for (auto& e : events) {
            if (e.kind == kind && (action == Action::None || e.action == action) && (channel < 0 || e.channel == channel))
                ++n;
        }
        return n;
    }

    void step(int64_t ms = 5)
    {
        hw.clock += ms * kMs;
        reader.step();
        reader.take(events);
    }

    // The remote on channel is connected and its first reading is thrown away.
    void connectRemote(int channel)
    {
        Fake::Channel& c = hw.channels[channel];
        c.probeResult = 0;
        c.probeExtension = WiimoteExtension::Core;
        c.callback = true;
        c.callbackError = 0;
        step();
        c.reads.push_back({ remote() });
        step();
    }
};

static void testConfig()
{
    Fake hw;
    std::map<std::string, std::string> env = { { "WIIMOTE_GRIP", "sideways" }, { "WIIMOTE_CHORDS", "1" },
        { "WIIMOTE_SENSOR_BAR", "0" }, { "WIIMOTE_POINTER", "maybe" }, { "WIIMOTE_POINTER_MAP", "-1,2,-2,1" } };
    WiimoteConfig config = wiimoteConfigFrom([&](const char* key) -> const char* {
        auto it = env.find(key);
        return it == env.end() ? nullptr : it->second.c_str();
    }, hw);
    CHECK(config.enabled);
    CHECK(config.grip == WiimoteConfig::Grip::Sideways);
    CHECK(config.chords);
    CHECK(!config.gamePadSensorBar);
    CHECK(config.pointer);
    CHECK(hw.lines.size() == 25);
    CHECK(hw.logged("WIIMOTE_GRIP sideways"));
    CHECK(hw.logged("WIIMOTE_POINTER has a value I can't use"));
    CHECK(hw.logged("WIIMOTE unset, default"));
    CHECK(hw.logged("WIIMOTE_POINTER_MAP -1,2,-2,1"));

    env["WIIMOTE_SENSOR_BAR"] = "auto";
    WiimoteConfig again = wiimoteConfigFrom([&](const char* key) -> const char* {
        auto it = env.find(key);
        return it == env.end() ? nullptr : it->second.c_str();
    }, hw);
    CHECK(again.gamePadSensorBar);
}

static void testStart()
{
    Rig rig;
    rig.hw.channels[0].probeResult = 0;
    rig.hw.channels[0].probeExtension = WiimoteExtension::Core;
    rig.reader.start();
    rig.reader.take(rig.events);
    CHECK(rig.hw.sensorBar == 1);
    CHECK(rig.hw.logged("GamePad sensor bar on, start"));
    for (auto& c : rig.hw.channels)
        CHECK(c.dpd >= 1);
    CHECK(rig.count(Kind::Connect, Action::None, 0) == 1);
    CHECK(rig.reader.info(0).connected && rig.reader.info(0).kind == WiimoteKind::Remote);
    CHECK(!rig.reader.info(1).connected);

    WiimoteConfig off;
    off.gamePadSensorBar = false;
    Rig quiet(off);
    quiet.reader.start();
    CHECK(quiet.hw.sensorBarCalls == 0);
    CHECK(quiet.hw.logged("GamePad sensor bar left alone, start"));
}

// Two samples in one read have one time, and still come out as two, oldest first.
static void testBatch()
{
    Rig rig;
    rig.reader.start();
    rig.connectRemote(0);
    CHECK(rig.count(Kind::Connect) == 1);
    // The reading after the connect's was thrown away. Newest first: A held now, up one sample
    // ago, so A goes down.
    rig.hw.channels[0].reads.push_back({ remote(kCoreA), remote(0) });
    rig.step();
    CHECK(rig.count(Kind::Press, Action::Select) == 1);
    CHECK(rig.hw.logged("ch0 raw hold core 0x0800 extension 0x00000000"));
    rig.hw.channels[0].reads.push_back({ remote(kCoreA), remote(kCoreA) });
    rig.step();
    CHECK(rig.count(Kind::Press, Action::Select) == 1);
    CHECK(rig.count(Kind::Release, Action::Select) == 0);
    CHECK(rig.reader.buttons(0) == WiimoteButton::A);
    rig.hw.channels[0].reads.push_back({ remote(0) });
    rig.step();
    CHECK(rig.count(Kind::Release, Action::Select) == 1);
    CHECK(rig.reader.buttons(0) == 0);
    // Every sample in a long batch is fed, none dropped for sharing a read.
    uint32_t before = rig.reader.samplesFed(0);
    std::vector<WiimoteReading> batch(WiimoteReaderTuning::kMostSamples, remote(0));
    rig.hw.channels[0].reads.push_back(batch);
    rig.step();
    CHECK(rig.reader.samplesFed(0) == before + WiimoteReaderTuning::kMostSamples);
    for (int i = 0; i < 3; ++i)
        rig.step();
}

static void testDropAndBack()
{
    Rig rig;
    rig.reader.start();
    rig.connectRemote(0);
    rig.hw.channels[0].reads.push_back({ remote(0) });
    rig.step();
    rig.hw.channels[0].reads.push_back({ remote(kCoreB) });
    rig.step();
    rig.hw.channels[0].reads.push_back({ remote(kCoreB) });
    rig.step();
    CHECK(rig.count(Kind::Press, Action::Back) == 1);

    // The callback says gone while B is held.
    rig.hw.channels[0].callback = true;
    rig.hw.channels[0].callbackError = -1;
    rig.hw.channels[0].dropped = true;
    rig.step();
    CHECK(rig.count(Kind::Away) == 1);
    CHECK(rig.count(Kind::Release, Action::Back) == 1);
    CHECK(rig.reader.info(0).link == WiimoteLink::Away);
    CHECK(rig.hw.logged("ch0 dropped, reconnecting"));
    // Reads say no controller for a while.
    rig.hw.channels[0].readError = WiimoteTuning::kReadNoController;
    rig.hw.channels[0].probeResult = -2;
    for (int i = 0; i < 10; ++i)
        rig.step(100);
    CHECK(rig.reader.info(0).link == WiimoteLink::Away);
    // Back inside the grace.
    rig.hw.channels[0].readError = WiimoteTuning::kReadNoSamples;
    rig.hw.channels[0].callback = true;
    rig.hw.channels[0].callbackError = 0;
    rig.step(2000);
    CHECK(rig.count(Kind::Back) == 1);
    CHECK(rig.count(Kind::Disconnect) == 0);
    CHECK(rig.reader.info(0).connected);

    // Gone for longer than the grace.
    rig.hw.channels[0].callback = true;
    rig.hw.channels[0].callbackError = -1;
    rig.hw.channels[0].dropped = true;
    rig.step();
    rig.hw.channels[0].probeResult = -1;
    for (int i = 0; i < 70; ++i)
        rig.step(100);
    CHECK(rig.count(Kind::Disconnect) == 1);
    CHECK(rig.reader.info(0).link == WiimoteLink::Gone);
    CHECK(rig.hw.logged("ch0 gone"));
}

static void testHome()
{
    Rig rig;
    rig.reader.start();
    rig.connectRemote(0);
    rig.hw.channels[0].reads.push_back({ remote(0) });
    rig.step();
    rig.hw.channels[0].reads.push_back({ remote(kCoreA) });
    rig.step();
    CHECK(rig.count(Kind::Press, Action::Select) == 1);

    // HOME: ProcUI releases, nothing reads, nothing probes.
    rig.reader.release();
    int reads = rig.hw.readCalls;
    int bars = rig.hw.sensorBarCalls;
    rig.hw.channels[0].callback = true;
    rig.hw.channels[0].callbackError = -1;
    rig.hw.channels[0].dropped = true;
    for (int i = 0; i < 100; ++i)
        rig.step(50);
    CHECK(rig.hw.readCalls == reads);
    CHECK(rig.count(Kind::Away) == 0);
    rig.reader.infoStep();
    CHECK(rig.hw.infoCalls <= 1);

    // The drop and the reconnect both happened while away, the second 4.5 s after the first.
    rig.hw.channels[0].callback = true;
    rig.hw.channels[0].callbackError = 0;
    int dpd = rig.hw.channels[0].dpd;
    rig.reader.acquire();
    rig.hw.channels[0].reads.push_back({ remote(kCoreA) });
    rig.step();
    CHECK(rig.count(Kind::Release, Action::Select) == 1);
    CHECK(rig.count(Kind::Away) == 1);
    CHECK(rig.count(Kind::Back) == 1);
    CHECK(rig.hw.sensorBarCalls == bars + 1);
    CHECK(rig.hw.channels[0].dpd > dpd);
    CHECK(rig.hw.logged("foreground again, state reset, no KPAD re-init"));
    // Held across HOME: the stale sample doesn't press again.
    rig.hw.channels[0].reads.push_back({ remote(kCoreA) });
    rig.step();
    rig.hw.channels[0].reads.push_back({ remote(kCoreA) });
    rig.step();
    CHECK(rig.count(Kind::Press, Action::Select) == 1);
    rig.hw.channels[0].reads.push_back({ remote(0) });
    rig.step();
    rig.hw.channels[0].reads.push_back({ remote(kCoreA) });
    rig.step();
    CHECK(rig.count(Kind::Press, Action::Select) == 2);
}

static void testProbe()
{
    Rig rig;
    rig.reader.start();
    rig.connectRemote(0);
    CHECK(rig.reader.info(0).kind == WiimoteKind::Remote);

    // MotionPlus on the probe is still a remote: no event, however often it's seen.
    rig.hw.channels[0].probeExtension = WiimoteExtension::MotionPlus;
    for (int i = 0; i < 5; ++i)
        rig.step(1000);
    CHECK(rig.count(Kind::Extension) == 0);

    // A Nunchuk goes in.
    rig.hw.channels[0].probeExtension = WiimoteExtension::Nunchuk;
    rig.step(1000);
    CHECK(rig.count(Kind::Extension) == 1);
    CHECK(rig.reader.info(0).kind == WiimoteKind::Nunchuk);
    CHECK(rig.hw.logged("ch0 is now nunchuk"));
    for (int i = 0; i < 3; ++i)
        rig.step(1000);
    CHECK(rig.count(Kind::Extension) == 1);

    // A second remote appears with no callback.
    rig.hw.channels[2].probeResult = 0;
    rig.hw.channels[2].probeExtension = WiimoteExtension::Pro;
    rig.step(1000);
    CHECK(rig.count(Kind::Connect, Action::None, 2) == 1);
    CHECK(rig.reader.info(2).kind == WiimoteKind::Pro);

    // A probe that fails doesn't drop anything: reads and the callback do that.
    rig.hw.channels[2].probeResult = -2;
    for (int i = 0; i < 3; ++i)
        rig.step(1000);
    CHECK(rig.reader.info(2).connected);
}

static void testInfoAndBattery()
{
    Rig rig;
    rig.reader.start();
    // Nothing connected: no call.
    rig.reader.infoStep();
    CHECK(rig.hw.infoCalls == 0);

    rig.hw.channels[0].battery = 3;
    rig.connectRemote(0);
    // The slow call runs with no lock held: the fake reads the reader from inside it.
    bool reentered = false;
    rig.hw.inInfo = [&] {
        rig.reader.info(0);
        rig.step(1);
        reentered = true;
    };
    rig.reader.infoStep();
    rig.hw.inInfo = nullptr;
    CHECK(reentered);
    CHECK(rig.hw.infoCalls == 1);
    rig.reader.take(rig.events);
    CHECK(rig.count(Kind::Battery) == 1);
    CHECK(rig.reader.info(0).battery == 3);
    CHECK(rig.hw.logged("ch0 battery 3, charging 0, wired 0"));

    // Again only after 5 s.
    rig.reader.infoStep();
    CHECK(rig.hw.infoCalls == 1);
    rig.hw.clock += 5 * 1000 * kMs;
    rig.hw.channels[0].battery = 2;
    rig.reader.infoStep();
    CHECK(rig.hw.infoCalls == 2);
    rig.reader.take(rig.events);
    CHECK(rig.reader.info(0).battery == 2);

    // A failed call keeps the old level.
    rig.hw.clock += 6 * 1000 * kMs;
    rig.hw.channels[0].infoResult = -3;
    rig.hw.channels[0].battery = 0;
    rig.reader.infoStep();
    CHECK(rig.reader.info(0).battery == 2);

    // A Pro Controller's charging and wired flags come in the samples.
    rig.hw.channels[1].probeResult = 0;
    rig.hw.channels[1].probeExtension = WiimoteExtension::Pro;
    rig.hw.channels[1].callback = true;
    rig.step();
    rig.hw.channels[1].reads.push_back({ pro(0) });
    rig.step();
    rig.hw.channels[1].reads.push_back({ pro(0, true, true) });
    rig.step();
    CHECK(rig.reader.info(1).charging && rig.reader.info(1).wired);
    CHECK(rig.hw.logged("ch1 battery -1, charging 1, wired 1"));
    // Pro samples press the same actions the GamePad's buttons do.
    rig.hw.channels[1].reads.push_back({ pro(kProA, true, true) });
    rig.step();
    CHECK(rig.count(Kind::Press, Action::Select, 1) == 1);

    // The left stick pushed left shows as the L direction bit and presses Left.
    WiimoteReading pushed = pro(0, true, true);
    pushed.sample.leftX = -1;
    rig.hw.channels[1].reads.push_back({ pushed });
    rig.step();
    CHECK(rig.reader.buttons(1) & WiimoteButton::LLeft);
    CHECK(rig.count(Kind::Press, Action::Left, 1) == 1);
    CHECK(rig.reader.analog(1).leftX < -0.9f);
    rig.hw.channels[1].reads.push_back({ pro(0, true, true) });
    rig.step();
    CHECK(!(rig.reader.buttons(1) & WiimoteButton::LLeft));

    // Gone clears the level.
    rig.hw.channels[1].callback = true;
    rig.hw.channels[1].callbackError = -1;
    rig.hw.channels[1].dropped = true;
    rig.hw.channels[1].probeResult = -1;
    rig.step();
    for (int i = 0; i < 60; ++i)
        rig.step(100);
    CHECK(rig.reader.info(1).link == WiimoteLink::Gone);
    CHECK(rig.reader.info(1).battery == -1);
}

static void testQueueAndLog()
{
    Rig rig;
    rig.reader.start();
    rig.connectRemote(0);
    rig.hw.channels[0].reads.push_back({ remote(0) });
    rig.step();
    // A page that never takes: A goes down and up far more often than the queue holds.
    for (int i = 0; i < 3000; ++i) {
        rig.hw.channels[0].reads.push_back({ remote(i % 2 ? kCoreA : 0) });
        rig.hw.clock += 5 * kMs;
        rig.reader.step();
    }
    std::vector<WiimoteEvent> taken;
    rig.reader.take(taken);
    CHECK(taken.size() <= WiimoteTuning::kQueueMost);
    CHECK(!taken.empty());

    // Ten minutes of 5 ms steps with nothing to read: the log grows by about a line per channel
    // per 10 s and every line is the reader's.
    size_t before = rig.hw.lines.size();
    for (int i = 0; i < 600 * 200; ++i) {
        rig.hw.clock += 5 * kMs;
        rig.reader.step();
    }
    size_t grown = rig.hw.lines.size() - before;
    CHECK(grown <= 60 * 4 + 8);
    for (auto& line : rig.hw.lines)
        CHECK(line.rfind("WiimoteInput: ", 0) == 0);
    CHECK(rig.hw.logged("10 s:"));
}

// A remote pointing at x, y across the picture, with WIIMOTE_POINTER_MAP=-1,1,-1,1.
static WiimoteReading pointing(float x, float y, uint32_t hold = 0)
{
    WiimoteReading r = remote(hold, 2);
    r.sample.posX = 2 * x - 1;
    r.sample.posY = 2 * y - 1;
    return r;
}

static WiimoteConfig plainMap()
{
    WiimoteConfig config;
    config.set("WIIMOTE_POINTER_MAP", "-1,1,-1,1");
    return config;
}

// The pointer on channel moved to x, y over one step.
static void point(Rig& rig, int channel, float x, float y, uint32_t hold = 0, int64_t ms = 5)
{
    rig.hw.channels[channel].reads.push_back({ pointing(x, y, hold) });
    rig.step(ms);
}

static int countTarget(const Rig& rig, uint32_t target)
{
    int n = 0;
    for (auto& e : rig.events) {
        if (e.kind == Kind::Hover && e.target == target)
            ++n;
    }
    return n;
}

static void testOutputSettings()
{
    Rig rig;
    rig.reader.start();
    CHECK(rig.hw.crossClamps == 1);
    for (auto& c : rig.hw.channels)
        CHECK(c.pointerParamCalls == 1 && c.play == 0.05f && c.gain == 1.0f);
    CHECK(rig.hw.logged("pointer play 0.05, stick cross clamp on, repeat 750/250 ms, rumble on"));
    rig.connectRemote(0);
    CHECK(rig.hw.channels[0].pointerParamCalls == 2);
    // LEDs are the system's by default.
    CHECK(rig.hw.channels[0].ledCalls == 0);
    rig.reader.release();
    rig.reader.acquire();
    rig.step();
    CHECK(rig.hw.channels[0].pointerParamCalls == 3 && rig.hw.channels[1].pointerParamCalls == 2);

    WiimoteConfig config;
    config.set("WIIMOTE_LED", "1");
    config.set("WIIMOTE_CROSS_CLAMP", "0");
    config.set("WIIMOTE_POINTER_PLAY", "0");
    Rig lit(config);
    lit.reader.start();
    CHECK(lit.hw.crossClamps == 0 && lit.hw.channels[2].play == 0);
    lit.connectRemote(2);
    CHECK(lit.hw.channels[2].ledCalls == 1 && lit.hw.channels[2].ledBits == 4);
    CHECK(lit.hw.logged("ch2 LED 3 lit, result 0"));
    // HOME: back, lit again.
    lit.hw.channels[2].callback = true;
    lit.hw.channels[2].callbackError = -1;
    lit.hw.channels[2].dropped = true;
    lit.step();
    lit.hw.channels[2].callback = true;
    lit.hw.channels[2].callbackError = 0;
    lit.step();
    CHECK(lit.count(Kind::Back) == 1 && lit.hw.channels[2].ledCalls == 2);
}

static void testHoverAndSelect()
{
    Rig rig(plainMap());
    // The left half of the picture is one button, the right half nothing.
    int tests = 0;
    rig.reader.setHitTest([&](float x, float) -> uint32_t {
        ++tests;
        return x < 0.5f ? 1 : 0;
    });
    rig.reader.start();
    rig.connectRemote(0);
    auto& motor = rig.hw.channels[0].motorEdges;
    // On the right: the pointer wakes, nothing under it.
    point(rig, 0, 0.70f, 0.5f);
    point(rig, 0, 0.75f, 0.5f);
    point(rig, 0, 0.80f, 0.5f);
    CHECK(rig.reader.pointerMode());
    CHECK(tests >= 1 && rig.count(Kind::Hover) == 0 && motor.empty());
    // Onto the button: one Hover and the Menu's pattern, on 33 ms, off 17 ms, on 17 ms, over 200 ms.
    point(rig, 0, 0.40f, 0.5f, 0, 20);
    CHECK(countTarget(rig, 1) == 1 && rig.reader.hoverTarget() == 1);
    CHECK(motor.size() == 1 && rig.hw.channels[0].motor);
    int64_t on = motor[0];
    for (int i = 0; i < 45; ++i)
        point(rig, 0, 0.40f, 0.5f);
    CHECK(motor.size() == 4 && !rig.hw.channels[0].motor);
    // The reader steps every 5 ms, so each edge lands on the first step at or after the pattern's.
    CHECK(motor.size() == 4 && motor[1] - on >= 33 * kMs && motor[1] - on <= 38 * kMs);
    CHECK(motor.size() == 4 && motor[2] - on >= 50 * kMs && motor[2] - on <= 55 * kMs);
    CHECK(motor.size() == 4 && motor[3] - on >= 67 * kMs && motor[3] - on <= 72 * kMs);
    // Moving about on it is no new hover.
    point(rig, 0, 0.30f, 0.5f, 0, 20);
    CHECK(countTarget(rig, 1) == 1 && motor.size() == 4);

    // A click on it: no pulse, the Menu doesn't buzz on A.
    point(rig, 0, 0.30f, 0.5f, kCoreA, 200);
    point(rig, 0, 0.30f, 0.5f, kCoreA);
    point(rig, 0, 0.30f, 0.5f);
    CHECK(rig.count(Kind::PointerDown) == 1);
    for (int i = 0; i < 12; ++i)
        point(rig, 0, 0.30f, 0.5f);
    CHECK(motor.size() == 4);

    // Off it: Hover to 0 and no pulse. A click there: no pulse either.
    point(rig, 0, 0.70f, 0.5f, 0, 200);
    CHECK(countTarget(rig, 0) == 1 && motor.size() == 4);
    point(rig, 0, 0.70f, 0.5f, kCoreA, 20);
    point(rig, 0, 0.70f, 0.5f);
    CHECK(rig.count(Kind::PointerDown) == 2 && motor.size() == 4);
    // Back on it: a pulse again.
    point(rig, 0, 0.40f, 0.5f, 0, 200);
    CHECK(countTarget(rig, 1) == 2 && motor.size() == 5);

    // The pointer hides when the remote stops seeing the bar: Hover to 0.
    for (int i = 0; i < 120; ++i)
        rig.step();
    CHECK(rig.count(Kind::PointerHide) == 1 && countTarget(rig, 0) == 2 && rig.reader.hoverTarget() == 0);
    CHECK(!rig.hw.channels[0].motor);

    // Switched off: the Hover still goes out, the motor doesn't run.
    WiimoteConfig quiet = plainMap();
    quiet.set("WIIMOTE_RUMBLE", "0");
    Rig off(quiet);
    off.reader.setHitTest([](float, float) -> uint32_t { return 5; });
    off.reader.start();
    off.connectRemote(0);
    point(off, 0, 0.2f, 0.5f);
    point(off, 0, 0.3f, 0.5f, 0, 20);
    CHECK(countTarget(off, 5) == 1 && off.hw.channels[0].motorCalls == 0);
    CHECK(!off.reader.rumble(0, WiimoteRumbleKind::Error));

    // An app with no hit test says what's under the pointer itself.
    Rig told(plainMap());
    told.reader.start();
    told.connectRemote(0);
    told.reader.hover(9);
    told.step();
    CHECK(countTarget(told, 9) == 0);
    point(told, 0, 0.2f, 0.5f);
    point(told, 0, 0.3f, 0.5f);
    told.reader.hover(9);
    told.step();
    CHECK(countTarget(told, 9) == 1 && told.hw.channels[0].motorEdges.size() == 1);
}

// The Menu's rules through the reader: a quick sweep over a row of buttons, the same button again only
// after leaving it, a click that asks for the select pulse, and a Pro Controller.
static void testMenuRules()
{
    // Three buttons side by side, each a third of the picture.
    auto row = [](float x, float) -> uint32_t { return x < 0.33f ? 1 : x < 0.66f ? 2 : 3; };
    Rig rig(plainMap());
    rig.reader.setHitTest(row);
    rig.reader.start();
    rig.connectRemote(0);
    auto& motor = rig.hw.channels[0].motorEdges;
    point(rig, 0, 0.10f, 0.5f);
    point(rig, 0, 0.15f, 0.5f, 0, 20);
    CHECK(countTarget(rig, 1) == 1 && motor.size() == 1);
    // Across the next two within 40 ms: both hovers go out, the pulse runs once.
    point(rig, 0, 0.50f, 0.5f, 0, 20);
    point(rig, 0, 0.80f, 0.5f, 0, 20);
    CHECK(countTarget(rig, 2) == 1 && countTarget(rig, 3) == 1);
    for (int i = 0; i < 60; ++i)
        point(rig, 0, 0.80f, 0.5f);
    CHECK(motor.size() == 4);
    // Still on button 3: it doesn't buzz again. Leave and come back after the pattern: it does.
    for (int i = 0; i < 20; ++i)
        point(rig, 0, 0.85f, 0.5f);
    CHECK(motor.size() == 4);
    point(rig, 0, 0.50f, 0.5f, 0, 20);
    CHECK(motor.size() == 5);
    for (int i = 0; i < 50; ++i)
        point(rig, 0, 0.55f, 0.5f);
    point(rig, 0, 0.80f, 0.5f, 0, 20);
    CHECK(motor.size() == 9);

    // WIIMOTE_RUMBLE_SELECT=1: a click on a button pulses, as an app that asks for it would.
    WiimoteConfig asks = plainMap();
    asks.set("WIIMOTE_RUMBLE_SELECT", "1");
    Rig select(asks);
    select.reader.setHitTest(row);
    select.reader.start();
    select.connectRemote(0);
    point(select, 0, 0.10f, 0.5f);
    point(select, 0, 0.15f, 0.5f, 0, 20);
    for (int i = 0; i < 45; ++i)
        point(select, 0, 0.15f, 0.5f);
    auto& edges = select.hw.channels[0].motorEdges;
    CHECK(edges.size() == 4);
    point(select, 0, 0.15f, 0.5f, kCoreA, 20);
    point(select, 0, 0.15f, 0.5f);
    CHECK(edges.size() == 5);

    // A Pro Controller never gets a pulse: counted, no motor call.
    Rig pro(plainMap());
    pro.reader.start();
    pro.hw.channels[1].probeResult = 0;
    pro.hw.channels[1].probeExtension = WiimoteExtension::Pro;
    pro.hw.channels[1].callback = true;
    pro.step();
    pro.hw.channels[1].reads.push_back({ ::pro(kProA) });
    pro.step();
    CHECK(!pro.reader.rumble(1, WiimoteRumbleKind::Error) && pro.hw.channels[1].motorCalls == 0);
}

// A remote that connects buzzes for 10 frames at 0.8 duty, unless WIIMOTE_RUMBLE_CONNECT is 0.
static void testConnectPulse()
{
    Rig rig(plainMap(), true);
    rig.reader.start();
    rig.connectRemote(2);
    auto& motor = rig.hw.channels[2].motorEdges;
    for (int i = 0; i < 60; ++i)
        rig.step();
    CHECK(rig.count(Kind::Connect, Action::None, 2) == 1);
    // Off first, then four frames on and one off, twice: edges on, off, on, off.
    CHECK(motor.size() == 4);
    CHECK(motor.size() == 4 && motor[1] - motor[0] >= 65 * kMs && motor[1] - motor[0] <= 70 * kMs);
    CHECK(motor.size() == 4 && motor[3] - motor[0] >= 150 * kMs && motor[3] - motor[0] <= 175 * kMs);
    CHECK(!rig.hw.channels[2].motor);
    CHECK(rig.hw.logged("ch2 connect pulse sent, setting on"));

    WiimoteConfig quiet = plainMap();
    quiet.set("WIIMOTE_RUMBLE_CONNECT", "0");
    Rig off(quiet, true);
    off.reader.start();
    off.connectRemote(2);
    CHECK(off.hw.channels[2].motorCalls == 0);
}

// The system's Rumble setting: read at start and after each HOME return, and a pulse skipped while it's off.
static void testMotorSetting()
{
    WiimoteConfig config = plainMap();
    Rig rig(config, true);
    rig.hw.motorSetting = false;
    rig.reader.start();
    CHECK(rig.hw.settingReads == 1 && rig.hw.logged("system Rumble setting off (WPADIsMotorEnabled, start)"));
    rig.connectRemote(0);
    CHECK(rig.hw.channels[0].motorCalls == 0);
    CHECK(!rig.reader.rumble(0, WiimoteRumbleKind::Error) && rig.hw.channels[0].motorCalls == 0);
    CHECK(rig.hw.logged("ch0 connect pulse skipped by the framework, the system Rumble setting is off"));
    // HOME turns it on: not read until the return, then pulses go.
    rig.hw.motorSetting = true;
    CHECK(!rig.reader.rumble(0, WiimoteRumbleKind::Error));
    rig.reader.release();
    rig.reader.acquire();
    rig.step();
    CHECK(rig.hw.settingReads == 2 && rig.hw.logged("system Rumble setting on (WPADIsMotorEnabled, after HOME)"));
    CHECK(rig.reader.rumble(0, WiimoteRumbleKind::Error));
    CHECK(rig.hw.logged("pulse sent, setting on"));
    // And off again after another return.
    rig.hw.motorSetting = false;
    rig.reader.release();
    rig.reader.acquire();
    rig.step();
    CHECK(rig.hw.settingReads == 3 && !rig.reader.rumble(0, WiimoteRumbleKind::Error));

    // WIIMOTE_RUMBLE_SETTING=0 sends the pulse anyway, for seeing whether padscore drops it.
    WiimoteConfig ignore = plainMap();
    ignore.set("WIIMOTE_RUMBLE_SETTING", "0");
    Rig sent(ignore);
    sent.hw.motorSetting = false;
    sent.reader.start();
    sent.connectRemote(0);
    CHECK(sent.reader.rumble(0, WiimoteRumbleKind::Error));
    CHECK(sent.hw.logged("ch0 error pulse sent, setting off"));
}

static void testMotorStops()
{
    // HOME while a pulse runs: off in release(), not on again after.
    Rig rig;
    rig.reader.start();
    rig.connectRemote(0);
    CHECK(rig.reader.rumble(0, WiimoteRumbleKind::Error));
    rig.step();
    CHECK(rig.hw.channels[0].motor && rig.reader.motorOn(0));
    rig.reader.release();
    CHECK(!rig.hw.channels[0].motor && !rig.reader.motorOn(0));
    rig.step();
    CHECK(!rig.hw.channels[0].motor);
    rig.reader.acquire();
    rig.step();
    rig.step();
    CHECK(!rig.hw.channels[0].motor && rig.hw.channels[0].motorEdges.size() == 2);

    // A drop while a pulse runs.
    rig.step(200);
    CHECK(rig.reader.rumble(0, WiimoteRumbleKind::Select));
    rig.step();
    CHECK(rig.hw.channels[0].motor);
    rig.hw.channels[0].readError = WiimoteTuning::kReadNoController;
    rig.step();
    CHECK(rig.count(Kind::Away) == 1 && !rig.hw.channels[0].motor);
    // No pulse for a remote that isn't there, -1 with no pointer, or a channel out of range.
    CHECK(!rig.reader.rumble(0, WiimoteRumbleKind::Error));
    CHECK(!rig.reader.rumble(-1, WiimoteRumbleKind::Error));
    CHECK(!rig.reader.rumble(7, WiimoteRumbleKind::Error));

    // The input thread stalls with the motor on: the info thread turns it off.
    Rig stall;
    stall.reader.start();
    stall.connectRemote(1);
    CHECK(stall.reader.rumble(1, WiimoteRumbleKind::Select, { 200 * kMs, 0, 1 }));
    stall.step();
    CHECK(stall.hw.channels[1].motor);
    stall.hw.clock += 250 * kMs;
    stall.reader.infoStep();
    CHECK(stall.hw.channels[1].motor);
    stall.hw.clock += 100 * kMs;
    stall.reader.infoStep();
    CHECK(!stall.hw.channels[1].motor && stall.hw.logged("ch1 motor on for 350 ms, turned off by the info thread"));

    // A video starts: no new pulse, and the one running stops.
    Rig video;
    video.reader.start();
    video.connectRemote(0);
    CHECK(video.reader.rumble(0, WiimoteRumbleKind::Error));
    video.step();
    video.reader.setMediaPlaying(true);
    video.step();
    CHECK(!video.hw.channels[0].motor);
    CHECK(!video.reader.rumble(0, WiimoteRumbleKind::Error));
    video.reader.setMediaPlaying(false);
    video.step(200);
    CHECK(video.reader.rumble(0, WiimoteRumbleKind::Error));

    // Exit with a pulse running.
    video.step();
    CHECK(video.hw.channels[0].motor);
    video.reader.motorsOff();
    CHECK(!video.hw.channels[0].motor);
    video.step();
    CHECK(!video.hw.channels[0].motor);

    // No pulse runs past kMostOn however long a step takes.
    Rig slow;
    slow.reader.start();
    slow.connectRemote(0);
    slow.reader.rumble(0, WiimoteRumbleKind::Select, { 5000 * kMs, 0, 1 });
    slow.step();
    slow.step(190);
    CHECK(slow.hw.channels[0].motor);
    slow.step(5);
    CHECK(!slow.hw.channels[0].motor);
}

static void testLowBattery()
{
    Rig rig;
    rig.reader.start();
    rig.connectRemote(0);
    rig.hw.channels[0].battery = 1;
    rig.reader.infoStep();
    rig.step();
    CHECK(rig.count(Kind::LowBattery, Action::None, 0) == 1);
    CHECK(rig.hw.logged("ch0 battery low, level 1"));
    rig.hw.clock += WiimoteReaderTuning::kInfoEvery;
    rig.reader.infoStep();
    rig.step();
    CHECK(rig.count(Kind::LowBattery) == 1);
}

static void testMotionPlus()
{
    Rig rig;
    rig.reader.start();
    rig.connectRemote(0);
    Fake::Channel& c = rig.hw.channels[0];
    CHECK(c.mplsAsked > 0 && c.mplsModes.empty());

    // Found on a later probe: MotionPlus alone for a bare remote.
    c.mplsPresent = 1;
    rig.step(1000);
    CHECK(c.mplsModes == std::vector<int>({ 4 }));
    CHECK(rig.reader.motionPlusMode(0) == 4);
    CHECK(rig.hw.logged("ch0 MotionPlus on, mode 4, remote"));
    // The probe then says MotionPlus: no new call and no extension change.
    c.probeExtension = WiimoteExtension::MotionPlus;
    int asked = c.mplsAsked;
    for (int i = 0; i < 3; ++i)
        rig.step(1000);
    CHECK(c.mplsModes.size() == 1 && c.mplsAsked == asked);
    CHECK(rig.count(Kind::Extension) == 0);

    // A Nunchuk through it: the Nunchuk mode, so its stick still reads.
    c.probeExtension = WiimoteExtension::MotionPlusNunchuk;
    rig.step(1000);
    CHECK(c.mplsModes == std::vector<int>({ 4, 5 }));

    // A Pro Controller never gets one.
    Fake::Channel& pro = rig.hw.channels[1];
    pro.probeResult = 0;
    pro.probeExtension = WiimoteExtension::Pro;
    pro.mplsPresent = 1;
    rig.step(1000);
    CHECK(rig.reader.info(1).kind == WiimoteKind::Pro && pro.mplsModes.empty());

    // A drop turns it off.
    c.callback = true;
    c.callbackError = -1;
    rig.step();
    CHECK(c.mplsModes.back() == 0 && rig.reader.motionPlusMode(0) == 0);
    CHECK(rig.hw.logged("ch0 MotionPlus off, gone"));

    // Not known yet: nothing until it answers.
    Fake::Channel& late = rig.hw.channels[2];
    late.mplsPresent = -1;
    rig.connectRemote(2);
    rig.step(1000);
    CHECK(late.mplsModes.empty());
    late.mplsPresent = 1;
    rig.step(1000);
    CHECK(late.mplsModes == std::vector<int>({ 4 }));
    rig.reader.motionPlusOff();
    CHECK(late.mplsModes.back() == 0);

    // WIIMOTE_MOTIONPLUS=0 never asks.
    WiimoteConfig off;
    CHECK(off.set("WIIMOTE_MOTIONPLUS", "0"));
    Rig none(off);
    none.reader.start();
    none.hw.channels[0].mplsPresent = 1;
    none.connectRemote(0);
    none.step(1000);
    CHECK(none.hw.channels[0].mplsModes.empty() && none.hw.channels[0].mplsAsked == 0);
}

// Moves channel's pointer in small steps for ms, so the logic sees it moving.
static void sweep(Rig& rig, int channel, float x, float y, int64_t ms, uint32_t hold = 0)
{
    for (int64_t t = 0; t < ms; t += 5) {
        float wobble = (t / 5) % 2 ? 0.03f : 0;
        point(rig, channel, x + wobble, y, hold);
    }
}

static void testPointerState()
{
    WiimoteConfig config = plainMap();
    Rig rig(config);
    rig.reader.start();
    rig.connectRemote(0);
    rig.connectRemote(1);
    CHECK(!rig.reader.pointerState(0).shown);

    sweep(rig, 0, 0.5f, 0.5f, 100);
    WiimotePointerState first = rig.reader.pointerState(0);
    CHECK(first.shown && !first.faded && !first.grabbing && first.alpha == 1);
    CHECK(rig.reader.pointerOwner() == 0);
    // A second remote shows its own hand without taking the pointer.
    sweep(rig, 1, 0.2f, 0.2f, 60);
    WiimotePointerState second = rig.reader.pointerState(1);
    CHECK(second.shown && second.x < 0.3f && rig.reader.pointerOwner() == 0);
    // A held: the grab pose.
    point(rig, 0, 0.5f, 0.5f, kCoreA);
    CHECK(rig.reader.pointerState(0).grabbing);
    point(rig, 0, 0.5f, 0.5f);
    CHECK(!rig.reader.pointerState(0).grabbing);

    // Still: faded at 2 s, gone at 4 s, back with a move.
    for (int i = 0; i < 440; ++i)
        point(rig, 0, 0.5f, 0.5f);
    WiimotePointerState still = rig.reader.pointerState(0);
    CHECK(still.shown && still.faded && still.alpha < 0.3f);
    for (int i = 0; i < 400; ++i)
        point(rig, 0, 0.5f, 0.5f);
    CHECK(!rig.reader.pointerState(0).shown);
    // The other one stopped sending, so its pos is old and it's gone too.
    CHECK(!rig.reader.pointerState(1).shown);
    sweep(rig, 0, 0.6f, 0.5f, 30);
    CHECK(rig.reader.pointerState(0).shown && rig.reader.pointerState(0).alpha == 1);

    // WIIMOTE_CURSORS=one draws the owner alone.
    WiimoteConfig one = plainMap();
    CHECK(one.set("WIIMOTE_CURSORS", "one"));
    Rig solo(one);
    solo.reader.start();
    solo.connectRemote(0);
    solo.connectRemote(1);
    sweep(solo, 0, 0.5f, 0.5f, 100);
    sweep(solo, 1, 0.2f, 0.2f, 40);
    CHECK(solo.reader.pointerState(0).shown && !solo.reader.pointerState(1).shown);
}

int main()
{
    testConfig();
    testStart();
    testBatch();
    testDropAndBack();
    testHome();
    testProbe();
    testInfoAndBattery();
    testQueueAndLog();
    testOutputSettings();
    testHoverAndSelect();
    testMotorStops();
    testMenuRules();
    testConnectPulse();
    testMotorSetting();
    testLowBattery();
    testMotionPlus();
    testPointerState();
    if (failures) {
        std::printf("%d failed\n", failures);
        return 1;
    }
    std::printf("wiimote-input-test: all passed\n");
    return 0;
}
