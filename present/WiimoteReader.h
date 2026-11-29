// The part of the Wii Remote reader that decides when to call what, with nothing of the console's in
// it: WiimoteHardware is every KPAD, WPAD and VPAD call the reader makes, so the Mac test can put a
// fake behind it. WiimoteInput.cpp has the real one.
//
// Two threads call into a reader. The input thread calls step() every few milliseconds: it takes the
// connect callback's news, reads each channel, feeds the logic, probes once a second and ticks.
// The info thread calls infoStep(), which makes the slow WPADGetInfo call (174 to 419 ms in the
// kpadtest runs) with no lock held, so the input path never waits on it. release() and acquire()
// are ProcUI's callbacks: they set atomics, and release() also stops any motor that runs, since the
// input thread doesn't run again until HOME closes. Everything the app reads goes through the lock.
//
// The motor follows WiimoteRumble: the input thread turns it on and off at each step, the info
// thread turns off one that has run past kMotorStuck in case the input thread stalls, and release(),
// a drop and motorsOff() turn it off at once. Motor calls go through a lock of their own, never
// held with the main one.
//
// MotionPlus goes on for a remote, Nunchuk or Classic that has one built in or plugged in, at a
// connect and at each probe, and off for a Pro Controller, an unknown device, a drop and at
// motionPlusOff(), as the browser does it. The Nunchuk and Classic go through it, so their buttons
// and sticks still read.
//
// Log lines name kinds, channels and counts. Nothing that identifies a device goes in one.

#pragma once

#include "WiimoteCursor.h"
#include "WiimoteLogic.h"

#include <atomic>
#include <cstdarg>
#include <cstdint>
#include <cstdio>
#include <functional>
#include <mutex>
#include <string>
#include <vector>

namespace Present {

namespace WiimoteReaderTuning {

// The most samples one KPADReadEx takes. Run 1 and 2 never saw a batch past 16.
constexpr int kMostSamples = 16;
constexpr int kChannels = WiimoteTuning::kChannels;
constexpr int64_t kProbeEvery = 1000000;
// WPADGetInfo per connected channel, and again right after a connect or extension change.
constexpr int64_t kInfoEvery = 5000000;
constexpr int64_t kLogEvery = 10000000;
// KPADStatus has no time, so a batch is spread back from the read at the rate the runs measured.
constexpr int64_t kSampleStep = 1000000 / WiimoteTuning::kRemoteReportsPerSecond;

// The app's hit test runs at most this often, and only after the pointer moved.
constexpr int64_t kHitTestEvery = 16000;
// Pulses logged after each read of the setting, so the log shows the path without a line per hover.
constexpr int kPulseLogs = 3;
// A motor on this long has missed its off.
constexpr int64_t kMotorStuck = WiimoteRumbleTuning::kMostOn + 100000;

// KPADEnableMpls's modes: MotionPlus alone, and with the Nunchuk or Classic through it. 0 is off.
constexpr int kMplsOnly = 4;
constexpr int kMplsNunchuk = 5;
constexpr int kMplsClassic = 7;

// KPADError values the logic doesn't name.
constexpr int kReadBusy = -4;
constexpr int kReadUninitialized = -5;
constexpr int kReadWpadUninitialized = -3;

}

// One KPADStatus, as the logic takes it, plus the Pro Controller's flags the logic's status call needs.
struct WiimoteReading {
    WiimoteSample sample;
    bool charging { false };
    bool wired { false };
};

class WiimoteHardware {
public:
    virtual ~WiimoteHardware() = default;

    // KPADReadEx: up to most readings, newest first, and how many. error is KPADError's value.
    virtual int read(int channel, WiimoteReading* out, int most, int& error) = 0;
    // WPADProbe: 0 with the extension type, or a WPADError below zero.
    virtual int probe(int channel, uint8_t& extension) = 0;
    // WPADGetInfo, slow: 0 with the battery level 0 to 4, or a WPADError below zero.
    virtual int info(int channel, int8_t& battery) = 0;
    // What KPAD's connect callback has said since the last call. error is the last one it gave, 0
    // for connected and -1 for gone, and dropped says a -1 came in between, so a drop and a
    // reconnect that happened while nobody was looking still count as both.
    virtual bool takeConnect(int channel, int& error, bool& dropped) = 0;
    virtual void enableDpd(int channel) = 0;
    virtual void gamePadSensorBar(bool on) = 0;
    // WPADControlMotor.
    virtual void motor(int channel, bool on) = 0;
    // WPADIsMotorEnabled: the HOME Menu's Rumble setting.
    virtual bool motorEnabled() = 0;
    // WPADControlLed with WPADLed bits, its WPADError.
    virtual int led(int channel, uint8_t bits) = 0;
    // KPADSetPosParam.
    virtual void pointerParams(int channel, float play, float gain) = 0;
    // KPADEnableStickCrossClamp.
    virtual void crossClamp() = 0;
    // WPADIsMplsIntegrated, then WPADIsMplsAttached's last answer: 1 has a MotionPlus, 0 doesn't, -1
    // not known yet. Asks again in the background when it doesn't know.
    virtual int motionPlusPresent(int channel) = 0;
    // KPADEnableMpls with mode and the browser's drift correction, or KPADDisableMpls for 0.
    virtual void motionPlus(int channel, int mode) = 0;
    // Microseconds on a clock that doesn't go back.
    virtual int64_t now() = 0;
    virtual void log(const char* line) = 0;
    // The part of a pass the calling thread starts, for the heartbeat. what has to stay.
    virtual void phase(const char*) { }
};

inline const char* wiimoteKindName(WiimoteKind kind)
{
    switch (kind) {
    case WiimoteKind::Remote: return "remote";
    case WiimoteKind::Nunchuk: return "nunchuk";
    case WiimoteKind::Classic: return "classic";
    case WiimoteKind::Pro: return "pro";
    case WiimoteKind::None: break;
    }
    return "none";
}

inline const char* wiimoteLinkName(WiimoteLink link)
{
    switch (link) {
    case WiimoteLink::Connected: return "connected";
    case WiimoteLink::Away: return "reconnecting";
    case WiimoteLink::Gone: break;
    }
    return "gone";
}

inline const char* wiimoteActionName(WiimoteAction action)
{
    static const char* const names[] = { "None", "Up", "Down", "Left", "Right", "Select", "Back", "PlayPause", "Info",
        "Rewind", "FastForward", "PrevItem", "NextItem", "Red", "Green", "Yellow", "Blue", "PageUp", "PageDown", "Search", "Home", "End" };
    size_t index = static_cast<size_t>(action);
    return index < sizeof names / sizeof names[0] ? names[index] : "?";
}

inline const char* wiimoteClickName(WiimoteEvent::Click click)
{
    switch (click) {
    case WiimoteEvent::Click::Clicked: return "clicked";
    case WiimoteEvent::Click::Scrolled: return "moved past the slop, scrolled, no click";
    case WiimoteEvent::Click::Canceled: return "canceled, pointer lost or taken, no click";
    case WiimoteEvent::Click::Blocked: return "dropped, input blocked";
    case WiimoteEvent::Click::None: break;
    }
    return "none";
}

// The unified buttons set in bits, as names in text, "-" for none.
inline std::string wiimoteButtonNames(uint32_t bits)
{
    static const struct { uint32_t bit; const char* name; } table[] = {
        { WiimoteButton::A, "A" }, { WiimoteButton::B, "B" }, { WiimoteButton::One, "1" }, { WiimoteButton::Two, "2" },
        { WiimoteButton::Plus, "+" }, { WiimoteButton::Minus, "-" }, { WiimoteButton::Home, "HOME" },
        { WiimoteButton::Up, "Up" }, { WiimoteButton::Down, "Down" }, { WiimoteButton::Left, "Left" },
        { WiimoteButton::Right, "Right" }, { WiimoteButton::Z, "Z" }, { WiimoteButton::C, "C" },
        { WiimoteButton::X, "X" }, { WiimoteButton::Y, "Y" }, { WiimoteButton::L, "L" }, { WiimoteButton::R, "R" },
        { WiimoteButton::ZL, "ZL" }, { WiimoteButton::ZR, "ZR" }, { WiimoteButton::StickL, "StickL" },
        { WiimoteButton::StickR, "StickR" }, { WiimoteButton::LUp, "LUp" }, { WiimoteButton::LDown, "LDown" },
        { WiimoteButton::LLeft, "LLeft" }, { WiimoteButton::LRight, "LRight" }, { WiimoteButton::RUp, "RUp" },
        { WiimoteButton::RDown, "RDown" }, { WiimoteButton::RLeft, "RLeft" }, { WiimoteButton::RRight, "RRight" },
    };
    std::string text;
    for (auto& row : table) {
        if (!(bits & row.bit))
            continue;
        if (!text.empty())
            text += ' ';
        text += row.name;
    }
    return text.empty() ? "-" : text;
}

// The env.txt switches from get, which answers like getenv, and a log line for each. A value the
// logic can't take is logged and the switch keeps its default.
inline WiimoteConfig wiimoteConfigFrom(const std::function<const char*(const char*)>& get, WiimoteHardware& hw)
{
    static const char* const keys[] = { "WIIMOTE", "WIIMOTE_GRIP", "WIIMOTE_POINTER", "WIIMOTE_CHORDS",
        "WIIMOTE_SENSOR_BAR", "WIIMOTE_POINTER_MAP", "WIIMOTE_REPEAT", "WIIMOTE_POINTER_PLAY", "WIIMOTE_CROSS_CLAMP",
        "WIIMOTE_BALANCE_BOARD", "WIIMOTE_RUMBLE", "WIIMOTE_RUMBLE_HOVER", "WIIMOTE_RUMBLE_SELECT", "WIIMOTE_RUMBLE_CONNECT", "WIIMOTE_RUMBLE_SETTING",
        "WIIMOTE_LED", "WIIMOTE_LOW_BATTERY", "WIIMOTE_CURSORS", "WIIMOTE_CURSOR_HIDE", "WIIMOTE_MOTIONPLUS", "WIIMOTE_MPLS_HOLD",
        "WIIMOTE_TILT_SCROLL", "WIIMOTE_TILT_CHORD", "WIIMOTE_TILT_HOLD", "WIIMOTE_TILT_GYRO" };
    WiimoteConfig config;
    for (const char* key : keys) {
        const char* value = get(key);
        char line[160];
        if (!value || !*value) {
            std::snprintf(line, sizeof line, "WiimoteInput: %s unset, default", key);
        } else if (config.set(key, value)) {
            std::snprintf(line, sizeof line, "WiimoteInput: %s %s", key, value);
        } else {
            std::snprintf(line, sizeof line, "WiimoteInput: %s has a value I can't use, default", key);
        }
        hw.log(line);
    }
    return config;
}

class WiimoteReader {
public:
    WiimoteReader(WiimoteHardware& hardware, const WiimoteConfig& config)
        : m_hw(hardware)
        , m_logic(config)
    {
        for (int channel = 0; channel < WiimoteReaderTuning::kChannels; ++channel)
            m_infoWanted[channel].store(true);
        m_out.reserve(WiimoteTuning::kQueueMost);
    }

    // On the input thread before the first step: the GamePad's sensor bar, the stick clamp, DPD and
    // the pointer filter on every channel and a probe, so a remote that was connected before the
    // app started is found without a callback.
    void start()
    {
        int64_t now = m_hw.now();
        applySensorBar("start");
        if (config().crossClamp)
            m_hw.crossClamp();
        say("WiimoteInput: pointer play %.2f, stick cross clamp %s, repeat %d/%d ms, rumble %s (hover %d, select %d, "
            "connect %d), LEDs %s", static_cast<double>(config().pointerPlay), config().crossClamp ? "on" : "off",
            static_cast<int>(config().repeatDelay / 1000), static_cast<int>(config().repeatPeriod / 1000),
            config().rumble ? "on" : "off", config().rumbleHover ? 1 : 0, config().rumbleSelect ? 1 : 0,
            config().rumbleConnect ? 1 : 0, config().led ? "set per channel" : "left to the system");
        const WiimoteMotionConfig& motion = config().motion;
        say("WiimoteInput: cursors %s, hide %d ms, MotionPlus %s, gyro hold %d ms, tilt scroll %s (pair 0x%x held %d ms, gyro %s)",
            motion.cursors == WiimoteCursors::All ? "all" : motion.cursors == WiimoteCursors::One ? "one" : "off",
            static_cast<int>(motion.cursorHide / 1000), motion.motionPlus ? "on" : "off", static_cast<int>(motion.mplsHold / 1000),
            motion.tilt ? "on" : "off", static_cast<unsigned>(motion.tiltChord), static_cast<int>(motion.tiltHold / 1000),
            motion.tiltGyro ? "on" : "off");
        readMotorSetting("start");
        for (int channel = 0; channel < WiimoteReaderTuning::kChannels; ++channel)
            prepare(channel);
        m_lastProbe = now;
        m_lastLog = now;
        probeAll(now);
    }

    // ProcUI's callbacks, from any thread. While in the background step() and infoStep() do
    // nothing, and the first step after acquire starts the state over.
    void release()
    {
        std::lock_guard<std::mutex> motors(m_motorLock);
        m_foreground.store(false);
        for (int channel = 0; channel < WiimoteReaderTuning::kChannels; ++channel)
            motorOff(channel);
    }
    void acquire()
    {
        m_acquires.fetch_add(1);
        m_foreground.store(true);
    }
    bool foreground() const { return m_foreground.load(); }

    // The keyboard is up, or isn't.
    void setBlocked(bool blocked)
    {
        std::lock_guard<std::mutex> locker(m_lock);
        m_logic.setBlocked(blocked, m_hw.now());
        drain();
    }

    void setMap(WiimoteKind kind, const std::vector<WiimoteBinding>& rows)
    {
        std::lock_guard<std::mutex> locker(m_lock);
        m_logic.setMap(kind, rows);
    }

    // One pass of the input thread's loop.
    void step()
    {
        if (!m_foreground.load())
            return;
        int64_t now = m_hw.now();
        uint32_t acquires = m_acquires.load();
        if (acquires != m_seenAcquires) {
            m_seenAcquires = acquires;
            afterAcquire(now);
        }
        m_hw.phase("read channels");
        for (int channel = 0; channel < WiimoteReaderTuning::kChannels; ++channel) {
            takeConnect(channel, now);
            readChannel(channel, now);
        }
        if (now - m_lastProbe >= WiimoteReaderTuning::kProbeEvery) {
            m_hw.phase("probe");
            m_lastProbe = now;
            probeAll(now);
        }
        m_hw.phase("logic");
        {
            std::lock_guard<std::mutex> locker(m_lock);
            m_logic.tick(now);
            drain();
        }
        m_hw.phase("hit test");
        hitTest(now);
        m_hw.phase("outputs");
        outputs(now);
        if (now - m_lastLog >= WiimoteReaderTuning::kLogEvery) {
            m_hw.phase("count lines");
            logCounts(now);
        }
    }

    // One pass of the info thread's loop: WPADGetInfo for each connected channel that is due.
    void infoStep()
    {
        if (!m_foreground.load())
            return;
        m_hw.phase("motor watchdog");
        motorWatchdog();
        m_hw.phase("battery");
        for (int channel = 0; channel < WiimoteReaderTuning::kChannels; ++channel) {
            int64_t now = m_hw.now();
            bool wanted = m_infoWanted[channel].exchange(false);
            if (!wanted && now < m_nextInfo[channel])
                continue;
            {
                std::lock_guard<std::mutex> locker(m_lock);
                if (m_logic.info(channel).link != WiimoteLink::Connected)
                    continue;
            }
            int8_t battery = -1;
            int result = m_hw.info(channel, battery);
            int64_t after = m_hw.now();
            m_nextInfo[channel] = after + WiimoteReaderTuning::kInfoEvery;
            std::lock_guard<std::mutex> locker(m_lock);
            ++m_counts[channel].infoCalls;
            int64_t took = after - now;
            if (took > m_counts[channel].infoWorst)
                m_counts[channel].infoWorst = took;
            if (result != 0) {
                ++m_counts[channel].infoFailed;
                continue;
            }
            m_battery[channel] = battery;
            publishStatus(channel, after);
            drain();
        }
    }

    // Everything since the last call, oldest first, onto the end of events.
    void take(std::vector<WiimoteEvent>& events)
    {
        std::lock_guard<std::mutex> locker(m_lock);
        events.insert(events.end(), m_out.begin(), m_out.end());
        m_out.clear();
    }

    WiimoteInfo info(int channel)
    {
        std::lock_guard<std::mutex> locker(m_lock);
        return m_logic.info(channel);
    }

    WiimoteAnalog analog(int channel)
    {
        std::lock_guard<std::mutex> locker(m_lock);
        return m_logic.analog(channel);
    }

    // The unified buttons held in the last sample read, stick directions included, for a screen that shows them.
    uint32_t buttons(int channel)
    {
        std::lock_guard<std::mutex> locker(m_lock);
        return channel >= 0 && channel < WiimoteReaderTuning::kChannels ? m_buttons[channel] : 0;
    }

    int pointerOwner()
    {
        std::lock_guard<std::mutex> locker(m_lock);
        return m_logic.pointerOwner();
    }

    // The pointer's last place, 0 to 1 across the picture, and whether it is shown.
    bool pointer(float& x, float& y)
    {
        std::lock_guard<std::mutex> locker(m_lock);
        x = m_pointerX;
        y = m_pointerY;
        return m_logic.pointerShown();
    }

    bool pointerMode()
    {
        std::lock_guard<std::mutex> locker(m_lock);
        return m_logic.pointerMode();
    }

    bool rawPos(int channel, float& posX, float& posY, int64_t& time)
    {
        std::lock_guard<std::mutex> locker(m_lock);
        return m_logic.rawPos(channel, posX, posY, time);
    }

    bool setCalibration(const WiimoteCalibration& calibration)
    {
        std::lock_guard<std::mutex> locker(m_lock);
        return m_logic.setCalibration(calibration);
    }

    WiimoteCalibration calibration()
    {
        std::lock_guard<std::mutex> locker(m_lock);
        return m_logic.config().calibration;
    }

    int64_t now() { return m_hw.now(); }

    // What channel's hand cursor shows now.
    WiimotePointerState pointerState(int channel)
    {
        std::lock_guard<std::mutex> locker(m_lock);
        const WiimoteMotionConfig& motion = config().motion;
        return wiimotePointerLook(m_logic.pointerRaw(channel), m_hw.now(), motion.cursors, motion.cursorHide, WiimoteTuning::kPointerHide);
    }

    bool tiltOn(int channel)
    {
        std::lock_guard<std::mutex> locker(m_lock);
        return m_logic.tiltOn(channel);
    }

    // The MotionPlus mode channel was given, 0 for off.
    int motionPlusMode(int channel)
    {
        std::lock_guard<std::mutex> locker(m_lock);
        return channel >= 0 && channel < WiimoteReaderTuning::kChannels ? m_mpls[channel] : 0;
    }

    // Every MotionPlus off, on the input thread or after it stopped. For an app's exit.
    void motionPlusOff()
    {
        for (int channel = 0; channel < WiimoteReaderTuning::kChannels; ++channel)
            setMotionPlus(channel, 0, "stop");
    }

    const WiimoteConfig& config() const { return m_logic.config(); }

    // kind's pulse on channel, -1 for the pointer's owner, through the gate. False when it didn't
    // start: rumble off, a video playing, too soon after another, or no remote there.
    bool rumble(int channel, WiimoteRumbleKind kind)
    {
        return rumble(channel, kind, wiimotePulse(kind));
    }

    // The same with the app's own pulse, held to WiimoteRumble's limits.
    bool rumble(int channel, WiimoteRumbleKind kind, const WiimotePulse& pulse)
    {
        std::lock_guard<std::mutex> locker(m_lock);
        return startPulse(channel < 0 ? m_logic.pointerOwner() : channel, kind, pulse, m_hw.now());
    }

    // A video's audio is playing: no pulse starts, and one that runs stops.
    void setMediaPlaying(bool playing)
    {
        std::lock_guard<std::mutex> locker(m_lock);
        m_mediaPlaying = playing;
        if (playing)
            m_rumble.stopAll();
    }

    // What the pointer is over at x, y (0 to 1 across the picture): 0 for nothing that takes a
    // click, any other number for the thing it is. Called on the input thread at most every
    // kHitTestEvery while the pointer moves, so it must be quick and safe there. Before start.
    void setHitTest(std::function<uint32_t(float x, float y)> hitTest) { m_hitTest = std::move(hitTest); }

    // The app's own answer for what the pointer is over, for an app that knows it without a hit
    // test (the engine's cursor kind). Ignored while the pointer is hidden.
    void hover(uint32_t target)
    {
        std::lock_guard<std::mutex> locker(m_lock);
        if (m_logic.pointerShown())
            hoverChanged(m_logic.pointerOwner(), target, m_hw.now());
    }

    uint32_t hoverTarget()
    {
        std::lock_guard<std::mutex> locker(m_lock);
        return m_hover.target();
    }

    // Every motor off and every pulse dropped, at once, from any thread. For an app's exit.
    void motorsOff()
    {
        {
            std::lock_guard<std::mutex> locker(m_lock);
            m_rumble.stopAll();
        }
        std::lock_guard<std::mutex> motors(m_motorLock);
        for (int channel = 0; channel < WiimoteReaderTuning::kChannels; ++channel)
            motorOff(channel);
    }

    bool motorOn(int channel)
    {
        std::lock_guard<std::mutex> motors(m_motorLock);
        return channel >= 0 && channel < WiimoteReaderTuning::kChannels && m_motorOn[channel];
    }

    // For the tests.
    uint32_t samplesFed(int channel)
    {
        std::lock_guard<std::mutex> locker(m_lock);
        return m_counts[channel].samples;
    }
    uint32_t infoCalls(int channel)
    {
        std::lock_guard<std::mutex> locker(m_lock);
        return m_counts[channel].infoCalls;
    }

private:
    struct Counts {
        uint32_t reads { 0 };
        uint32_t samples { 0 };
        uint32_t biggest { 0 };
        uint32_t noSamples { 0 };
        uint32_t noController { 0 };
        uint32_t otherErrors { 0 };
        int lastOther { 0 };
        uint32_t noMotor { 0 };
        uint32_t settingOff { 0 };
        uint32_t infoCalls { 0 };
        uint32_t infoFailed { 0 };
        int64_t infoWorst { 0 };
        uint32_t pulses { 0 };
        uint32_t gated { 0 };
        uint32_t hovers { 0 };
    };

    void say(const char* fmt, ...) __attribute__((format(printf, 2, 3)))
    {
        char line[200];
        va_list args;
        va_start(args, fmt);
        std::vsnprintf(line, sizeof line, fmt, args);
        va_end(args);
        m_hw.log(line);
    }

    void applySensorBar(const char* when)
    {
        if (config().gamePadSensorBar) {
            m_hw.gamePadSensorBar(true);
            say("WiimoteInput: GamePad sensor bar on, %s", when);
        } else
            say("WiimoteInput: GamePad sensor bar left alone, %s", when);
    }

    // On the input thread, after ProcUI gave the foreground back: nothing held stays held, the
    // grip and pointer start over, DPD goes back on and every channel is probed again. The
    // connect callback's news from the time away is read right after, in the same step.
    void afterAcquire(int64_t now)
    {
        {
            std::lock_guard<std::mutex> locker(m_lock);
            m_logic.reset(now);
            m_rumble.stopAll();
            for (int channel = 0; channel < WiimoteReaderTuning::kChannels; ++channel) {
                m_buttons[channel] = 0;
                m_mpls[channel] = 0;
            }
            drain();
        }
        readMotorSetting("after HOME");
        for (int channel = 0; channel < WiimoteReaderTuning::kChannels; ++channel) {
            prepare(channel);
            m_infoWanted[channel].store(true);
        }
        applySensorBar("after HOME");
        m_lastProbe = 0;
        say("WiimoteInput: foreground again, state reset, no KPAD re-init");
    }

    void takeConnect(int channel, int64_t now)
    {
        int error = 0;
        bool dropped = false;
        if (!m_hw.takeConnect(channel, error, dropped))
            return;
        uint8_t extension = WiimoteExtension::Unknown;
        if (error == 0 && m_hw.probe(channel, extension) != 0)
            extension = WiimoteExtension::Unknown;
        {
            std::lock_guard<std::mutex> locker(m_lock);
            if (dropped || error != 0)
                m_logic.disconnected(channel, now);
            if (error == 0)
                m_logic.connected(channel, extension, now);
            drain();
        }
        if (error == 0) {
            prepare(channel);
            m_infoWanted[channel].store(true);
        }
        motionPlusCheck(channel);
    }

    // DPD on and the pointer filter, at start, at each connect and after HOME.
    void prepare(int channel)
    {
        m_hw.enableDpd(channel);
        m_hw.pointerParams(channel, config().pointerPlay, WiimoteTuning::kPointerGain);
    }

    void readChannel(int channel, int64_t now)
    {
        WiimoteReading readings[WiimoteReaderTuning::kMostSamples];
        int error = 0;
        int count = m_hw.read(channel, readings, WiimoteReaderTuning::kMostSamples, error);
        if (count > WiimoteReaderTuning::kMostSamples)
            count = WiimoteReaderTuning::kMostSamples;
        std::lock_guard<std::mutex> locker(m_lock);
        Counts& counts = m_counts[channel];
        ++counts.reads;
        if (count <= 0) {
            if (error == WiimoteTuning::kReadNoSamples)
                ++counts.noSamples;
            else if (error == WiimoteTuning::kReadNoController) {
                ++counts.noController;
                m_logic.readFailed(channel, error, now);
                drain();
            } else if (error != 0) {
                ++counts.otherErrors;
                counts.lastOther = error;
            }
            return;
        }
        counts.samples += static_cast<uint32_t>(count);
        if (static_cast<uint32_t>(count) > counts.biggest)
            counts.biggest = static_cast<uint32_t>(count);
        // Newest first from KPAD. Oldest first into the logic, each a step back from the read,
        // and never at or before the one before it.
        for (int i = count - 1; i >= 0; --i) {
            WiimoteSample sample = readings[i].sample;
            int64_t time = now - static_cast<int64_t>(i) * WiimoteReaderTuning::kSampleStep;
            if (time <= m_lastTime[channel])
                time = m_lastTime[channel] + 1;
            m_lastTime[channel] = time;
            sample.time = time;
            m_logic.feed(channel, sample);
            WiimoteKind kind = m_logic.info(channel).kind;
            m_buttons[channel] = wiimoteUnify(kind, sample.coreHold, sample.extensionHold) | m_logic.stickButtons(channel);
            if (sample.coreHold != m_rawCore[channel] || sample.extensionHold != m_rawExtension[channel]) {
                m_rawCore[channel] = sample.coreHold;
                m_rawExtension[channel] = sample.extensionHold;
                say("WiimoteInput: ch%d raw hold core 0x%04x extension 0x%08x", channel,
                    static_cast<unsigned>(sample.coreHold), static_cast<unsigned>(sample.extensionHold));
            }
        }
        m_charging[channel] = readings[0].charging;
        m_wired[channel] = readings[0].wired;
        publishStatus(channel, now);
        drain();
    }

    void probeAll(int64_t now)
    {
        for (int channel = 0; channel < WiimoteReaderTuning::kChannels; ++channel) {
            uint8_t extension = WiimoteExtension::Unknown;
            if (m_hw.probe(channel, extension) != 0)
                continue;
            WiimoteKind probed = wiimoteKindOf(extension);
            if (probed == WiimoteKind::None)
                continue;
            bool found = false;
            {
                std::lock_guard<std::mutex> locker(m_lock);
                WiimoteInfo current = m_logic.info(channel);
                // A remote that answers a probe but the logic hasn't heard of, because the callback came
                // before KPAD started or was lost. And a different kind of device on a connected channel.
                // The probe's extension number can differ from the sample's for the same kind, so only
                // a different kind counts.
                if (current.link != WiimoteLink::Connected || (current.kind != WiimoteKind::None && current.kind != probed)) {
                    m_logic.connected(channel, extension, now);
                    drain();
                    found = true;
                }
            }
            if (found) {
                prepare(channel);
                m_infoWanted[channel].store(true);
            }
        }
        for (int channel = 0; channel < WiimoteReaderTuning::kChannels; ++channel)
            motionPlusCheck(channel);
    }

    // On the input thread: MotionPlus on or off for what's on channel now.
    void motionPlusCheck(int channel)
    {
        WiimoteInfo info;
        int mode;
        {
            std::lock_guard<std::mutex> locker(m_lock);
            info = m_logic.info(channel);
            mode = m_mpls[channel];
        }
        int wanted = 0;
        if (config().motion.motionPlus && info.connected) {
            if (info.kind == WiimoteKind::Remote)
                wanted = WiimoteReaderTuning::kMplsOnly;
            else if (info.kind == WiimoteKind::Nunchuk)
                wanted = WiimoteReaderTuning::kMplsNunchuk;
            else if (info.kind == WiimoteKind::Classic)
                wanted = WiimoteReaderTuning::kMplsClassic;
        }
        const char* why = !info.connected ? "gone" : wanted ? wiimoteKindName(info.kind) : "no MotionPlus mode for it";
        bool reported = info.extension == WiimoteExtension::MotionPlus || info.extension == WiimoteExtension::MotionPlusNunchuk
            || info.extension == WiimoteExtension::MotionPlusClassic;
        if (wanted && wanted != mode && !reported) {
            int present = m_hw.motionPlusPresent(channel);
            if (present < 0)
                return;
            if (!present) {
                wanted = 0;
                why = "none on it";
            }
        }
        if (wanted != mode)
            setMotionPlus(channel, wanted, why);
    }

    void setMotionPlus(int channel, int mode, const char* why)
    {
        {
            std::lock_guard<std::mutex> locker(m_lock);
            if (m_mpls[channel] == mode)
                return;
            m_mpls[channel] = mode;
        }
        m_hw.motionPlus(channel, mode);
        if (mode)
            say("WiimoteInput: ch%d MotionPlus on, mode %d, %s", channel, mode, why);
        else
            say("WiimoteInput: ch%d MotionPlus off, %s", channel, why);
    }

    // Under the lock. Battery from the info thread, charging and wired from the Pro Controller's
    // samples; the logic sends an event only when one changed.
    void publishStatus(int channel, int64_t now)
    {
        WiimoteStatus status;
        status.battery = m_battery[channel];
        status.charging = m_charging[channel];
        status.wired = m_wired[channel];
        m_logic.status(channel, status, now);
    }

    // Under the lock: the logic's events go to the app's queue, and the ones that say something
    // about a connection go to the log too.
    void drain()
    {
        m_scratch.clear();
        m_logic.take(m_scratch);
        for (const WiimoteEvent& event : m_scratch) {
            logEvent(event);
            pushOut(event);
            switch (event.kind) {
            case WiimoteEvent::Kind::Connect:
            case WiimoteEvent::Kind::Back:
                if (config().led)
                    m_ledWanted |= 1u << event.channel;
                if (config().rumbleConnect)
                    startPulse(event.channel, WiimoteRumbleKind::Connect, wiimotePulse(WiimoteRumbleKind::Connect), event.time);
                break;
            case WiimoteEvent::Kind::Away:
            case WiimoteEvent::Kind::Disconnect:
                m_rumble.stop(event.channel);
                if (m_hover.channel() == event.channel)
                    hoverChanged(-1, 0, event.time);
                break;
            case WiimoteEvent::Kind::PointerHide:
                hoverChanged(-1, 0, event.time);
                break;
            case WiimoteEvent::Kind::PointerMove:
                ++m_pointerMoves;
                break;
            case WiimoteEvent::Kind::PointerDown:
                if (config().rumbleSelect && m_hover.target() && m_hover.channel() == event.channel)
                    startPulse(event.channel, WiimoteRumbleKind::Select, wiimotePulse(WiimoteRumbleKind::Select), event.time);
                break;
            default:
                break;
            }
            if (event.kind == WiimoteEvent::Kind::Disconnect) {
                m_battery[event.channel] = -1;
                m_charging[event.channel] = m_wired[event.channel] = false;
                m_buttons[event.channel] = 0;
                m_lastTime[event.channel] = 0;
            }
            if (event.kind == WiimoteEvent::Kind::Away)
                m_buttons[event.channel] = 0;
            if (event.kind == WiimoteEvent::Kind::PointerMove || event.kind == WiimoteEvent::Kind::PointerDown
                || event.kind == WiimoteEvent::Kind::PointerUp) {
                m_pointerX = event.x;
                m_pointerY = event.y;
            }
        }
    }

    // Under the lock: one event to the app's queue, the oldest dropped when it's full.
    void pushOut(const WiimoteEvent& event)
    {
        if (m_out.size() >= WiimoteTuning::kQueueMost) {
            m_out.erase(m_out.begin());
            ++m_lost;
        }
        m_out.push_back(event);
    }

    // The system's Rumble setting, from WPADIsMotorEnabled. The HOME Menu holds it and calls
    // WPADEnableMotor, so it is read at start and after each return from HOME.
    void readMotorSetting(const char* when)
    {
        bool on = m_hw.motorEnabled();
        std::lock_guard<std::mutex> locker(m_lock);
        m_motorSetting = on;
        m_pulseLogs = 0;
        say("WiimoteInput: system Rumble setting %s (WPADIsMotorEnabled, %s)", on ? "on" : "off", when);
    }

    // Under the lock. A pulse through the gate, counted. A device with no motor (the Pro Controller)
    // and a system setting that is off stop it here, and the log says which.
    bool startPulse(int channel, WiimoteRumbleKind kind, const WiimotePulse& pulse, int64_t now)
    {
        if (channel < 0 || channel >= WiimoteReaderTuning::kChannels || !m_logic.info(channel).connected)
            return false;
        Counts& counts = m_counts[channel];
        bool motor = m_logic.info(channel).kind != WiimoteKind::Pro;
        if (!motor) {
            ++counts.noMotor;
            return false;
        }
        if (!m_motorSetting && config().rumbleSetting && config().rumble && !m_mediaPlaying) {
            ++counts.settingOff;
            if (m_pulseLogs < WiimoteReaderTuning::kPulseLogs) {
                ++m_pulseLogs;
                say("WiimoteInput: ch%d %s pulse skipped by the framework, the system Rumble setting is off", channel,
                    wiimoteRumbleName(kind));
            }
            return false;
        }
        bool started = m_rumble.start(channel, kind, pulse, now, config().rumble, m_mediaPlaying);
        ++(started ? counts.pulses : counts.gated);
        if (started && m_pulseLogs < WiimoteReaderTuning::kPulseLogs) {
            ++m_pulseLogs;
            say("WiimoteInput: ch%d %s pulse sent, setting %s; if the remote stays quiet padscore dropped it", channel,
                wiimoteRumbleName(kind), m_motorSetting ? "on" : "off");
        }
        return started;
    }

    // Under the lock: the pointer on channel is over target now, -1 for no pointer at all. A
    // change goes out as Hover, and one onto something that takes a click pulses that remote.
    void hoverChanged(int channel, uint32_t target, int64_t now)
    {
        WiimoteEvent e;
        e.kind = WiimoteEvent::Kind::Hover;
        e.time = now;
        if (channel < 0) {
            int was = m_hover.channel();
            if (!m_hover.clear() || was < 0)
                return;
            e.channel = static_cast<uint8_t>(was);
        } else {
            bool entered = false;
            if (!m_hover.update(channel, target, entered))
                return;
            e.channel = static_cast<uint8_t>(channel);
            e.target = target;
            ++m_counts[channel].hovers;
            if (entered && config().rumbleHover)
                startPulse(channel, WiimoteRumbleKind::Hover, wiimotePulse(WiimoteRumbleKind::Hover), now);
        }
        e.device = m_logic.info(e.channel).kind;
        pushOut(e);
    }

    // On the input thread: the app's hit test for where the pointer moved to, with no lock held.
    void hitTest(int64_t now)
    {
        if (!m_hitTest || now - m_lastHitTest < WiimoteReaderTuning::kHitTestEvery)
            return;
        int owner;
        float x, y;
        {
            std::lock_guard<std::mutex> locker(m_lock);
            if (m_pointerMoves == m_testedMoves || !m_logic.pointerShown())
                return;
            m_testedMoves = m_pointerMoves;
            owner = m_logic.pointerOwner();
            x = m_pointerX;
            y = m_pointerY;
        }
        m_lastHitTest = now;
        uint32_t target = m_hitTest(x, y);
        std::lock_guard<std::mutex> locker(m_lock);
        if (m_logic.pointerShown() && m_logic.pointerOwner() == owner)
            hoverChanged(owner, target, now);
    }

    // On the input thread: each motor as its pulse says, and the LEDs that are due.
    void outputs(int64_t now)
    {
        bool wanted[WiimoteReaderTuning::kChannels];
        uint32_t leds;
        {
            std::lock_guard<std::mutex> locker(m_lock);
            for (int channel = 0; channel < WiimoteReaderTuning::kChannels; ++channel)
                wanted[channel] = m_logic.info(channel).connected && m_rumble.motor(channel, now);
            leds = m_ledWanted;
            m_ledWanted = 0;
        }
        {
            std::lock_guard<std::mutex> motors(m_motorLock);
            if (m_foreground.load()) {
                for (int channel = 0; channel < WiimoteReaderTuning::kChannels; ++channel) {
                    if (wanted[channel] && !m_motorOn[channel]) {
                        m_hw.motor(channel, true);
                        m_motorOn[channel] = true;
                        m_motorSince[channel] = now;
                    } else if (!wanted[channel])
                        motorOff(channel);
                }
            }
        }
        for (int channel = 0; channel < WiimoteReaderTuning::kChannels; ++channel) {
            if (!(leds & (1u << channel)))
                continue;
            int result = m_hw.led(channel, static_cast<uint8_t>(1u << channel));
            say("WiimoteInput: ch%d LED %d lit, result %d", channel, channel + 1, result);
        }
    }

    // Under the motor lock.
    void motorOff(int channel)
    {
        if (!m_motorOn[channel])
            return;
        m_hw.motor(channel, false);
        m_motorOn[channel] = false;
    }

    // On the info thread: a motor that has been on past kMotorStuck goes off.
    void motorWatchdog()
    {
        std::lock_guard<std::mutex> motors(m_motorLock);
        int64_t now = m_hw.now();
        for (int channel = 0; channel < WiimoteReaderTuning::kChannels; ++channel) {
            if (m_motorOn[channel] && now - m_motorSince[channel] >= WiimoteReaderTuning::kMotorStuck) {
                motorOff(channel);
                say("WiimoteInput: ch%d motor on for %d ms, turned off by the info thread", channel,
                    static_cast<int>((now - m_motorSince[channel]) / 1000));
            }
        }
    }

    void logEvent(const WiimoteEvent& event)
    {
        using Kind = WiimoteEvent::Kind;
        WiimoteInfo info = m_logic.info(event.channel);
        switch (event.kind) {
        case Kind::Connect:
            say("WiimoteInput: ch%d connected, %s", event.channel, wiimoteKindName(info.kind));
            break;
        case Kind::Back:
            say("WiimoteInput: ch%d back, %s", event.channel, wiimoteKindName(info.kind));
            break;
        case Kind::Away:
            say("WiimoteInput: ch%d dropped, reconnecting for up to 5.5 s", event.channel);
            break;
        case Kind::Disconnect:
            say("WiimoteInput: ch%d gone", event.channel);
            break;
        case Kind::Extension:
            say("WiimoteInput: ch%d is now %s, extension 0x%02x", event.channel, wiimoteKindName(info.kind),
                static_cast<unsigned>(info.extension));
            break;
        case Kind::Battery:
            say("WiimoteInput: ch%d battery %d, charging %d, wired %d", event.channel, static_cast<int>(info.battery),
                info.charging ? 1 : 0, info.wired ? 1 : 0);
            break;
        case Kind::Grip:
            say("WiimoteInput: ch%d grip %s", event.channel, info.sideways ? "sideways" : "upright");
            break;
        case Kind::LowBattery:
            say("WiimoteInput: ch%d battery low, level %d", event.channel, static_cast<int>(info.battery));
            break;
        case Kind::Mode:
            say("WiimoteInput: %s mode", event.pointer ? "pointer" : "focus");
            break;
        case Kind::Tilt:
            say("WiimoteInput: ch%d tilt scroll %s", event.channel, event.pointer ? "on" : "off");
            break;
        case Kind::ClickEnd:
            say("WiimoteInput: ch%d A or 2 %s at %.3f,%.3f", event.channel, wiimoteClickName(event.click),
                static_cast<double>(event.x), static_cast<double>(event.y));
            break;
        default:
            break;
        }
    }

    void logCounts(int64_t now)
    {
        std::lock_guard<std::mutex> locker(m_lock);
        int64_t seconds = (now - m_lastLog + 500000) / 1000000;
        m_lastLog = now;
        for (int channel = 0; channel < WiimoteReaderTuning::kChannels; ++channel) {
            Counts& c = m_counts[channel];
            WiimoteInfo info = m_logic.info(channel);
            if (!c.reads && !c.infoCalls)
                continue;
            if (info.link != WiimoteLink::Gone || c.samples)
                say("WiimoteInput: ch%d %s %s, %d s: %u reads, %u samples, biggest batch %u, %u empty, %u no controller, "
                    "%u other errors (last %d), info %u calls %u failed, slowest %u ms",
                    channel, wiimoteKindName(info.kind), wiimoteLinkName(info.link), static_cast<int>(seconds), c.reads,
                    c.samples, c.biggest, c.noSamples, c.noController, c.otherErrors, c.lastOther, c.infoCalls,
                    c.infoFailed, static_cast<unsigned>(c.infoWorst / 1000));
            if (c.pulses || c.gated || c.hovers || c.noMotor || c.settingOff)
                say("WiimoteInput: ch%d rumble %u pulses, %u held back by the gate, %u skipped for the setting, %u for no "
                    "motor, %u hover changes", channel, c.pulses, c.gated, c.settingOff, c.noMotor, c.hovers);
            c = Counts();
        }
        if (m_logic.dropped() != m_loggedDropped || m_logic.lost() != m_loggedLost || m_lost) {
            say("WiimoteInput: samples the logic dropped %u, events it lost %u, events the app's queue lost %u",
                m_logic.dropped() - m_loggedDropped, m_logic.lost() - m_loggedLost, m_lost);
            m_loggedDropped = m_logic.dropped();
            m_loggedLost = m_logic.lost();
            m_lost = 0;
        }
    }

    WiimoteHardware& m_hw;
    std::mutex m_lock;
    WiimoteLogic m_logic;
    std::vector<WiimoteEvent> m_scratch;
    std::vector<WiimoteEvent> m_out;
    std::atomic<bool> m_foreground { true };
    std::atomic<uint32_t> m_acquires { 0 };
    std::atomic<bool> m_infoWanted[WiimoteReaderTuning::kChannels];
    // Under the motor lock.
    std::mutex m_motorLock;
    bool m_motorOn[WiimoteReaderTuning::kChannels] { };
    int64_t m_motorSince[WiimoteReaderTuning::kChannels] { };
    // The input thread's alone.
    uint32_t m_seenAcquires { 0 };
    std::function<uint32_t(float, float)> m_hitTest;
    int64_t m_lastHitTest { 0 };
    uint32_t m_testedMoves { 0 };
    int64_t m_lastProbe { 0 };
    int64_t m_lastLog { 0 };
    // The info thread's alone.
    int64_t m_nextInfo[WiimoteReaderTuning::kChannels] { };
    // Under the lock.
    Counts m_counts[WiimoteReaderTuning::kChannels];
    int64_t m_lastTime[WiimoteReaderTuning::kChannels] { };
    uint32_t m_buttons[WiimoteReaderTuning::kChannels] { };
    int m_mpls[WiimoteReaderTuning::kChannels] { };
    uint32_t m_rawCore[WiimoteReaderTuning::kChannels] { };
    uint32_t m_rawExtension[WiimoteReaderTuning::kChannels] { };
    int8_t m_battery[WiimoteReaderTuning::kChannels] { -1, -1, -1, -1 };
    bool m_charging[WiimoteReaderTuning::kChannels] { };
    bool m_wired[WiimoteReaderTuning::kChannels] { };
    float m_pointerX { 0 };
    float m_pointerY { 0 };
    uint32_t m_lost { 0 };
    WiimoteRumble m_rumble;
    // Under the lock.
    bool m_motorSetting { true };
    int m_pulseLogs { 0 };
    WiimoteHover m_hover;
    bool m_mediaPlaying { false };
    uint32_t m_ledWanted { 0 };
    uint32_t m_pointerMoves { 0 };
    uint32_t m_loggedDropped { 0 };
    uint32_t m_loggedLost { 0 };
};

} // namespace Present
