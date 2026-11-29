// Wii Remotes, Nunchuks, Classic Controllers and Pro Controllers on up to four channels, turned
// into actions, one pointer and connection changes. Nothing of the console's in it: the reader
// copies what it needs out of each KPADStatus into a WiimoteSample, tells it about connects and
// disconnects, and hands battery and charging over as WiimoteStatus whenever WPADGetInfo answers,
// which is never on the sample path. Every time is in microseconds and comes in as a parameter.
//
// Switches, all from env.txt through WiimoteConfig::set:
//   WIIMOTE=0                  the reader never starts KPAD
//   WIIMOTE_GRIP=auto          upright or sideways fixes the grip
//   WIIMOTE_POINTER=1          0 sends no pointer events, buttons only
//   WIIMOTE_CHORDS=0           1 turns on the B chords (C on a Nunchuk)
//   WIIMOTE_SENSOR_BAR=auto    0 leaves the GamePad's sensor bar alone
//   WIIMOTE_POINTER_MAP=x0,x1,y0,y1   the pos range that spans the TV picture
//   WIIMOTE_REPEAT=750,250     a held direction's first repeat and the period after, in ms
//   WIIMOTE_POINTER_PLAY=0.05  KPADSetPosParam's play radius, 0 for KPAD's unfiltered pointer, or "menu"
//                              for the Wii U Menu's 0.06
//   WIIMOTE_CROSS_CLAMP=1      0 leaves the sticks unclamped
//   WIIMOTE_BALANCE_BOARD=0    1 lets a Balance Board connect
//   WIIMOTE_RUMBLE=1           0 never runs a motor
//   WIIMOTE_RUMBLE_HOVER=1     0 leaves the hover pulse to the app
//   WIIMOTE_RUMBLE_SELECT=0    1 pulses on a click on something that takes one, which the Menu never does
//   WIIMOTE_RUMBLE_CONNECT=1   0 leaves the connect pulse out
//   WIIMOTE_RUMBLE_SETTING=1   0 sends pulses even when the system's Rumble setting is off
//   WIIMOTE_LED=0              1 lights each remote's player LED for its channel at connect
//   WIIMOTE_LOW_BATTERY=1      the battery level, 0 to 3, at or under which LowBattery goes out once, off for never
//   WIIMOTE_CURSORS, WIIMOTE_MOTIONPLUS, WIIMOTE_TILT_SCROLL and the rest in WiimoteMotion.h

#pragma once

#include "WiimoteMaps.h"
#include "WiimoteMotion.h"
#include "WiimoteRumble.h"

#include <cmath>
#include <cstddef>
#include <cstdint>
#include <cstdlib>
#include <string>
#include <vector>

namespace Present {

namespace WiimoteTuning {

// Reports a second, measured: the remote 116 to 196 with a median about 181 (run 1), the Pro
// Controller about 169 (run 2), 1 or 2 per 60 Hz read. Nothing here is timed by the read rate.
constexpr int kRemoteReportsPerSecond = 181;
constexpr int kProReportsPerSecond = 169;
constexpr int kMostReportsPerSecond = 196;

constexpr int kChannels = 4;

// posValid 1 and 2 mean the camera sees the bar. 0 is none, and -1 came up three times in run 1.
constexpr int kPosValidLow = 1;
constexpr int kPosValidHigh = 2;
// Anything past this is garbage, not a far point. Run 1's farthest valid x was 2.4.
constexpr float kPosLimit = 4.0f;

// The pos range seen with posValid 1 or 2 in run 1, bar above the TV. It is the default span of the
// TV picture, so every edge is reachable. The corners step didn't run, so it isn't the picture's
// real edge.
constexpr float kRunPosXMin = -1.495f;
constexpr float kRunPosXMax = 2.380f;
constexpr float kRunPosYMin = -1.883f;
constexpr float kRunPosYMax = 0.922f;

// HOME on either device: the remote drops (callback -1, reads -2) and comes back 4.1 to 4.5 s later
// with no KPAD re-init (runs 1 and 2). A channel stays away this long before it counts as gone.
constexpr int64_t kHomeGapMeasured = 4500000;
constexpr int64_t kAwayGrace = 5500000;

// KPADReadEx's errors: nothing new, and no controller (every read while a remote is away).
constexpr int kReadNoSamples = -1;
constexpr int kReadNoController = -2;

// WPADGetInfo took 346 to 419 ms in run 2, so battery and charging come in on their own.
constexpr int64_t kInfoCallMeasured = 419000;

// Stick directions as buttons, per axis. Run 2's direction bits stayed off up to 0.430 just before a
// press and stayed on down to 0.423 while held, so on at 0.50 and off under 0.40.
constexpr float kStickPress = 0.50f;
constexpr float kStickRelease = 0.40f;
// Run 2's left stick x went -0.089 to +0.116 while only y was pushed. The analog values read 0
// inside this radius.
constexpr float kStickRestNoise = 0.116f;
constexpr float kStickDeadZone = 0.15f;
// The Pro Controller's sticks spanned -1.000 to +1.000 on both axes in run 2. KPAD scales the
// Nunchuk and Classic sticks to the same range (not measured).
constexpr float kStickRange = 1.0f;

// Move actions go again after this, then every period, as the browser's KPADSetBtnRepeat(0.75, 0.25).
constexpr int64_t kRepeatDelay = 750000;
constexpr int64_t kRepeatPeriod = 250000;
// The browser's KPADSetPosParam: moves under the play radius are damped, sensitivity 1.
constexpr float kPointerPlay = 0.05f;
// The Wii U Menu's and the HOME Menu's KPADSetPosParam play radius.
constexpr float kMenuPointerPlay = 0.06f;
constexpr float kPointerGain = 1.0f;
// WPADGetInfo's level, 0 to 4, at or under which a remote counts as low.
constexpr int kLowBattery = 1;

// Pointer distances are in parts of the TV picture's width and height. A pointer wakes when it
// moves this far within one window, and another remote takes it over by moving this far, and more
// than the owner, within one window.
constexpr float kPointerWake = 0.02f;
constexpr float kPointerSteal = 0.10f;
constexpr int64_t kTravelWindow = 250000;
// A press that moves less than this before its release is a click, more is a scroll. Pressing A or 2
// moves the pointer by up to 0.04 of the picture.
constexpr float kClickSlop = 0.05f;
// The cursor hides after this long without a valid pos, since run 1 shows short posValid 0 runs
// while pointing at the TV. The owner lets go after kPointerLetGo.
constexpr int64_t kPointerHide = 500000;
constexpr int64_t kPointerLetGo = 3000000;

// Grip, from the remote's acc in g: sideways once |x| beats |y| by kGripMargin for kGripHold,
// upright once |y| beats |x| by as much, or at once while the remote sees the bar. Design numbers,
// no run has measured the sideways grip.
constexpr float kGripMargin = 0.3f;
constexpr int64_t kGripHold = 300000;
// Anything past this is garbage.
constexpr float kAccLimit = 8.0f;

// With chords on, B (or C) only sends its own action when let go within this, chord unused.
constexpr int64_t kChordTap = 300000;

// Events past this many waiting are dropped, so a page that stops taking can't grow the queue.
constexpr size_t kQueueMost = 1024;

static_assert(kStickRelease < kStickPress, "stick hysteresis");
static_assert(kStickDeadZone > kStickRestNoise, "dead zone covers the rest noise");
static_assert(kStickPress > kStickDeadZone, "stick press outside the dead zone");
static_assert(kAwayGrace > kHomeGapMeasured, "HOME gap fits in the grace");

}

// What the reader copies out of one KPADStatus.
struct WiimoteSample {
    // The sample's own time.
    int64_t time { 0 };
    // WPADExtensionType, as KPADStatus::extensionType.
    uint8_t extension { WiimoteExtension::Core };
    // KPADStatus::hold, and the extension's own hold (nunchuk, classic or pro), 0 with none.
    uint32_t coreHold { 0 };
    uint32_t extensionHold { 0 };
    float posX { 0 };
    float posY { 0 };
    int8_t posValid { 0 };
    float accX { 0 };
    float accY { 0 };
    float accZ { 0 };
    // The Nunchuk's stick is the left one.
    float leftX { 0 };
    float leftY { 0 };
    float rightX { 0 };
    float rightY { 0 };
    // The Classic Controller's analog L and R, 0 to 1.
    float leftTrigger { 0 };
    float rightTrigger { 0 };
    // A MotionPlus is on and its rates are in, in turns a second about the remote's x, y and z.
    bool mplsValid { false };
    float gyroX { 0 };
    float gyroY { 0 };
    float gyroZ { 0 };
};

// What WPADGetInfo and the Pro Controller's own fields say, whenever they answer.
struct WiimoteStatus {
    // 0 to 4, -1 unknown.
    int8_t battery { -1 };
    bool charging { false };
    bool wired { false };
};

enum class WiimoteLink : uint8_t {
    Gone,
    Connected,
    // Dropped within kAwayGrace, as HOME does. Shown as reconnecting.
    Away,
};

struct WiimoteInfo {
    WiimoteLink link { WiimoteLink::Gone };
    bool connected { false };
    WiimoteKind kind { WiimoteKind::None };
    uint8_t extension { WiimoteExtension::NotFound };
    int8_t battery { -1 };
    bool charging { false };
    bool wired { false };
    bool sideways { false };
    bool pointing { false };
};

// The sticks after the dead zone, -1 to 1 with y up, and the Classic's triggers, 0 to 1.
struct WiimoteAnalog {
    float leftX { 0 };
    float leftY { 0 };
    float rightX { 0 };
    float rightY { 0 };
    float leftTrigger { 0 };
    float rightTrigger { 0 };
};

struct WiimoteEvent {
    enum class Kind : uint8_t {
        // Read info() for what changed.
        Connect, Disconnect, Away, Back, Extension, Battery, Grip,
        // action, from channel's device.
        Press, Release, Repeat,
        // x and y from 0 to 1 across the TV picture, y down.
        PointerMove, PointerDown, PointerUp, PointerHide,
        // How far the page scrolls in page pixels, positive right and down, from A held while
        // pointing. Dragging the pointer up scrolls down.
        Scroll,
        // pointer is true once the pointer drives, false for focus mode.
        Mode,
        // The pointer's target from the app's hit test changed to target, 0 for nothing.
        Hover,
        // The battery went to or under WIIMOTE_LOW_BATTERY, not charging. Once until it's back over.
        LowBattery,
        // Tilt scrolling went on (pointer true) or off on channel.
        Tilt,
        // How a press of A or 2 ended, in click. x and y are where it went down.
        ClickEnd,
    };
    // Clicked is a PointerDown and PointerUp, Scrolled moved past the slop, Canceled lost the pointer
    // or its owner first, Blocked went down while the keyboard was up.
    enum class Click : uint8_t { None, Clicked, Scrolled, Canceled, Blocked };
    Kind kind { Kind::Press };
    uint8_t channel { 0 };
    WiimoteKind device { WiimoteKind::None };
    WiimoteAction action { WiimoteAction::None };
    float x { 0 };
    float y { 0 };
    float dx { 0 };
    float dy { 0 };
    bool pointer { false };
    uint32_t target { 0 };
    Click click { Click::None };
    int64_t time { 0 };
};

// Where the pos range lands: center and half span on each axis.
struct WiimoteCalibration {
    float xCenter { (WiimoteTuning::kRunPosXMin + WiimoteTuning::kRunPosXMax) / 2 };
    float xHalfSpan { (WiimoteTuning::kRunPosXMax - WiimoteTuning::kRunPosXMin) / 2 };
    float yCenter { (WiimoteTuning::kRunPosYMin + WiimoteTuning::kRunPosYMax) / 2 };
    float yHalfSpan { (WiimoteTuning::kRunPosYMax - WiimoteTuning::kRunPosYMin) / 2 };

    // pos as 0 to 1 across the picture, clamped.
    void map(float posX, float posY, float& x, float& y) const
    {
        x = clamp01(0.5f + (posX - xCenter) / (2 * xHalfSpan));
        y = clamp01(0.5f + (posY - yCenter) / (2 * yHalfSpan));
    }

    static float clamp01(float v) { return v < 0 ? 0 : v > 1 ? 1 : v; }
};

struct WiimoteConfig {
    enum class Grip : uint8_t { Auto, Upright, Sideways };

    bool enabled { true };
    Grip grip { Grip::Auto };
    bool pointer { true };
    bool chords { false };
    bool gamePadSensorBar { true };
    WiimoteCalibration calibration;
    int64_t repeatDelay { WiimoteTuning::kRepeatDelay };
    int64_t repeatPeriod { WiimoteTuning::kRepeatPeriod };
    float pointerPlay { WiimoteTuning::kPointerPlay };
    bool crossClamp { true };
    bool balanceBoard { false };
    bool rumble { true };
    bool rumbleHover { true };
    bool rumbleSelect { false };
    bool rumbleConnect { true };
    bool rumbleSetting { true };
    bool led { false };
    // -1 for never.
    int lowBattery { WiimoteTuning::kLowBattery };
    // The page's size in pixels, for Scroll.
    float pageWidth { 1280 };
    float pageHeight { 720 };
    WiimoteMotionConfig motion;

    // One env.txt line. False for a key that isn't one of these, or a value it can't take, which
    // leaves the setting as it was.
    bool set(const std::string& key, const std::string& value)
    {
        if (WiimoteMotionConfig::owns(key))
            return motion.set(key, value);
        if (key == "WIIMOTE")
            return flag(value, enabled);
        if (key == "WIIMOTE_POINTER")
            return flag(value, pointer);
        if (key == "WIIMOTE_CHORDS")
            return flag(value, chords);
        if (key == "WIIMOTE_SENSOR_BAR") {
            if (value == "auto") {
                gamePadSensorBar = true;
                return true;
            }
            return flag(value, gamePadSensorBar);
        }
        if (key == "WIIMOTE_GRIP") {
            if (value == "auto")
                grip = Grip::Auto;
            else if (value == "upright")
                grip = Grip::Upright;
            else if (value == "sideways")
                grip = Grip::Sideways;
            else
                return false;
            return true;
        }
        if (key == "WIIMOTE_POINTER_MAP")
            return pointerMap(value);
        if (key == "WIIMOTE_REPEAT")
            return repeat(value);
        if (key == "WIIMOTE_POINTER_PLAY") {
            float play;
            if (value == "menu") {
                pointerPlay = WiimoteTuning::kMenuPointerPlay;
                return true;
            }
            if (value == "browser") {
                pointerPlay = WiimoteTuning::kPointerPlay;
                return true;
            }
            if (!number(value, play) || play < 0 || play > 1)
                return false;
            pointerPlay = play;
            return true;
        }
        if (key == "WIIMOTE_CROSS_CLAMP")
            return flag(value, crossClamp);
        if (key == "WIIMOTE_BALANCE_BOARD")
            return flag(value, balanceBoard);
        if (key == "WIIMOTE_RUMBLE")
            return flag(value, rumble);
        if (key == "WIIMOTE_RUMBLE_HOVER")
            return flag(value, rumbleHover);
        if (key == "WIIMOTE_RUMBLE_SELECT")
            return flag(value, rumbleSelect);
        if (key == "WIIMOTE_RUMBLE_CONNECT")
            return flag(value, rumbleConnect);
        if (key == "WIIMOTE_RUMBLE_SETTING")
            return flag(value, rumbleSetting);
        if (key == "WIIMOTE_LED")
            return flag(value, led);
        if (key == "WIIMOTE_LOW_BATTERY") {
            if (value == "off") {
                lowBattery = -1;
                return true;
            }
            if (value.size() != 1 || value[0] < '0' || value[0] > '3')
                return false;
            lowBattery = value[0] - '0';
            return true;
        }
        return false;
    }

private:
    static bool flag(const std::string& value, bool& out)
    {
        if (value == "1")
            out = true;
        else if (value == "0")
            out = false;
        else
            return false;
        return true;
    }

    static bool number(const std::string& value, float& out)
    {
        char* end = nullptr;
        out = std::strtof(value.c_str(), &end);
        return end != value.c_str() && !*end && std::isfinite(out);
    }

    // "delay,period" in ms, each 10 to 5000.
    bool repeat(const std::string& value)
    {
        size_t comma = value.find(',');
        float delay, period;
        if (comma == std::string::npos || !number(value.substr(0, comma), delay) || !number(value.substr(comma + 1), period)
            || delay < 10 || delay > 5000 || period < 10 || period > 5000)
            return false;
        repeatDelay = static_cast<int64_t>(delay * 1000);
        repeatPeriod = static_cast<int64_t>(period * 1000);
        return true;
    }

    // "x0,x1,y0,y1": the pos at the picture's left, right, top and bottom edges.
    bool pointerMap(const std::string& value)
    {
        float v[4];
        const char* p = value.c_str();
        for (int i = 0; i < 4; ++i) {
            char* end = nullptr;
            v[i] = std::strtof(p, &end);
            if (end == p || !std::isfinite(v[i]) || (i < 3 && *end != ','))
                return false;
            p = end + (i < 3 ? 1 : 0);
        }
        if (*p || v[0] == v[1] || v[2] == v[3])
            return false;
        calibration.xCenter = (v[0] + v[1]) / 2;
        calibration.xHalfSpan = (v[1] - v[0]) / 2;
        calibration.yCenter = (v[2] + v[3]) / 2;
        calibration.yHalfSpan = (v[3] - v[2]) / 2;
        return true;
    }
};

// A pointer position in a rect of pixels, for the TV page or the GamePad's part of the screen.
inline void wiimoteMapTo(float x, float y, int left, int top, int width, int height, int& px, int& py)
{
    px = left + static_cast<int>(std::lround(x * static_cast<float>(width - 1)));
    py = top + static_cast<int>(std::lround(y * static_cast<float>(height - 1)));
}

class WiimoteLogic {
public:
    explicit WiimoteLogic(const WiimoteConfig& config = { })
        : m_config(config)
    {
        for (int kind = 0; kind < kKinds; ++kind) {
            m_maps[kind] = wiimoteDefaultMap(static_cast<WiimoteKind>(kind));
            m_chords[kind] = wiimoteDefaultChords(static_cast<WiimoteKind>(kind));
        }
        m_queue.reserve(WiimoteTuning::kQueueMost);
    }

    const WiimoteConfig& config() const { return m_config; }

    // An app's own rows for a kind, over the defaults. See wiimoteOverride.
    void setMap(WiimoteKind kind, const std::vector<WiimoteBinding>& rows)
    {
        m_maps[index(kind)] = wiimoteOverride(wiimoteDefaultMap(kind), rows);
    }

    // The connect callback with error 0, or a probe that answers 0, with the extension it gives.
    void connected(int channel, uint8_t extension, int64_t now)
    {
        if (!valid(channel))
            return;
        Channel& c = m_channels[channel];
        WiimoteKind kind = wiimoteKindOf(extension);
        if (c.link == WiimoteLink::Connected) {
            if (kind != WiimoteKind::None && kind != c.kind)
                changeExtension(channel, extension, now);
            else if (kind != WiimoteKind::None)
                c.extension = extension;
            return;
        }
        bool back = c.link == WiimoteLink::Away;
        c.link = WiimoteLink::Connected;
        c.fresh = true;
        if (kind != WiimoteKind::None && (!back || extension != c.extension)) {
            c.extension = extension;
            c.kind = kind;
        } else if (!back) {
            c.extension = extension;
            c.kind = WiimoteKind::None;
        }
        push(channel, back ? WiimoteEvent::Kind::Back : WiimoteEvent::Kind::Connect, now);
    }

    // The connect callback with error -1, a probe that stops answering 0, or a read that says no
    // controller. Every drop is away first, since HOME looks the same as a remote switched off.
    void disconnected(int channel, int64_t now)
    {
        if (!valid(channel) || m_channels[channel].link != WiimoteLink::Connected)
            return;
        Channel& c = m_channels[channel];
        letGo(channel, now);
        c.link = WiimoteLink::Away;
        c.awaySince = now;
        push(channel, WiimoteEvent::Kind::Away, now);
    }

    // A KPADReadEx that came back with error instead of samples.
    void readFailed(int channel, int error, int64_t now)
    {
        if (error == WiimoteTuning::kReadNoController)
            disconnected(channel, now);
    }

    // Battery, charging and wired, whenever the reader has them.
    void status(int channel, const WiimoteStatus& status, int64_t now)
    {
        if (!valid(channel))
            return;
        Channel& c = m_channels[channel];
        int8_t battery = status.battery < -1 || status.battery > 4 ? -1 : status.battery;
        if (battery == c.battery && status.charging == c.charging && status.wired == c.wired)
            return;
        c.battery = battery;
        c.charging = status.charging;
        c.wired = status.wired;
        push(channel, WiimoteEvent::Kind::Battery, now);
        bool low = battery >= 0 && battery <= m_config.lowBattery && !c.charging && !c.wired;
        if (low && !c.lowSaid)
            push(channel, WiimoteEvent::Kind::LowBattery, now);
        c.lowSaid = low;
    }

    // One sample, oldest first within a channel. Samples on a channel that isn't connected, with a
    // time that doesn't move forward, or of no known kind are dropped, as is the first one after a
    // connect or an extension change. Buttons held in the first one kept wait for their release.
    void feed(int channel, const WiimoteSample& raw)
    {
        if (!valid(channel))
            return;
        Channel& c = m_channels[channel];
        if (c.link != WiimoteLink::Connected) {
            ++m_dropped;
            return;
        }
        if (c.haveTime && raw.time <= c.lastTime) {
            ++m_dropped;
            return;
        }
        c.haveTime = true;
        c.lastTime = raw.time;
        WiimoteSample s = clean(raw);
        WiimoteKind kind = wiimoteKindOf(s.extension);
        if (kind == WiimoteKind::None) {
            ++m_dropped;
            return;
        }
        if (s.extension != c.extension) {
            if (c.kind == WiimoteKind::None) {
                c.extension = s.extension;
                c.kind = kind;
                c.fresh = true;
            } else if (kind == c.kind)
                // MotionPlus going on or off changes the number, not the device.
                c.extension = s.extension;
            else
                changeExtension(channel, s.extension, s.time);
        }
        if (c.fresh) {
            c.fresh = false;
            c.latchNext = true;
            ++m_dropped;
            return;
        }

        sticks(c, s);
        grip(channel, s);
        pointer(channel, s);
        buttons(channel, s);
    }

    // Once a frame, with or without samples: away channels that run out of time, the cursor's
    // timeouts, and repeats on a channel that sent nothing.
    void tick(int64_t now)
    {
        for (int channel = 0; channel < WiimoteTuning::kChannels; ++channel) {
            Channel& c = m_channels[channel];
            if (c.link == WiimoteLink::Away && now - c.awaySince >= WiimoteTuning::kAwayGrace) {
                c.link = WiimoteLink::Gone;
                c.kind = WiimoteKind::None;
                c.extension = WiimoteExtension::NotFound;
                c.battery = -1;
                c.charging = c.wired = false;
                c.lowSaid = false;
                c.haveTime = false;
                push(channel, WiimoteEvent::Kind::Disconnect, now);
            }
            if (c.link == WiimoteLink::Connected)
                repeat(channel, now);
        }
        pointerTimeouts(now);
    }

    // The keyboard is up: presses and pointer events stop, releases of what went out still go.
    void setBlocked(bool blocked, int64_t now)
    {
        if (blocked && !m_blocked) {
            for (int channel = 0; channel < WiimoteTuning::kChannels; ++channel) {
                cancelClick(channel, now);
                stopTilt(channel, now);
            }
            hidePointer(now);
        }
        m_blocked = blocked;
    }

    // After ProcUI's acquire: everything held goes up, grip and pointer start over, and buttons
    // still held wait for their release.
    void reset(int64_t now)
    {
        for (int channel = 0; channel < WiimoteTuning::kChannels; ++channel) {
            Channel& c = m_channels[channel];
            letGo(channel, now);
            c.sideways = false;
            c.gripPending = false;
            c.latchNext = true;
        }
        m_owner = -1;
        setMode(false, now);
    }

    WiimoteInfo info(int channel) const
    {
        WiimoteInfo info;
        if (!valid(channel))
            return info;
        const Channel& c = m_channels[channel];
        info.link = c.link;
        info.connected = c.link == WiimoteLink::Connected;
        info.kind = c.kind;
        info.extension = c.extension;
        info.battery = c.battery;
        info.charging = c.charging;
        info.wired = c.wired;
        info.sideways = c.sideways;
        info.pointing = c.posOk;
        return info;
    }

    WiimoteAnalog analog(int channel) const
    {
        WiimoteAnalog out;
        if (!valid(channel) || m_channels[channel].link != WiimoteLink::Connected)
            return out;
        const Channel& c = m_channels[channel];
        deadZone(c.lx, c.ly, out.leftX, out.leftY);
        deadZone(c.rx, c.ry, out.rightX, out.rightY);
        out.leftTrigger = c.lt;
        out.rightTrigger = c.rt;
        return out;
    }

    // The stick directions held in the last sample, in WiimoteButton's L and R direction bits.
    uint32_t stickButtons(int channel) const
    {
        return valid(channel) && m_channels[channel].link == WiimoteLink::Connected ? m_channels[channel].stickBits : 0;
    }

    // What the channel's hand cursor is drawn from.
    WiimotePointerRaw pointerRaw(int channel) const
    {
        WiimotePointerRaw raw;
        if (!valid(channel))
            return raw;
        const Channel& c = m_channels[channel];
        raw.connected = c.link == WiimoteLink::Connected;
        raw.havePos = c.havePos;
        raw.x = c.px;
        raw.y = c.py;
        raw.lastValid = c.lastValid;
        raw.lastMove = c.lastMove;
        raw.grabbing = c.grabbing;
        raw.owner = m_owner == channel;
        raw.ownerShown = m_shown;
        raw.blocked = m_blocked;
        return raw;
    }
    bool tiltOn(int channel) const { return valid(channel) && m_channels[channel].tilt.on(); }

    // The channel whose pointer drives, -1 for none.
    int pointerOwner() const { return m_owner; }
    bool pointerMode() const { return m_pointerMode; }
    bool pointerShown() const { return m_shown; }

    // channel's last pos the camera saw, before the calibration, and its sample's time. False before any.
    bool rawPos(int channel, float& posX, float& posY, int64_t& time) const
    {
        if (!valid(channel) || !m_channels[channel].rawTime)
            return false;
        const Channel& c = m_channels[channel];
        posX = c.rawX;
        posY = c.rawY;
        time = c.rawTime;
        return true;
    }

    // Where pos lands from the next sample on. A span under 0.01 is refused.
    bool setCalibration(const WiimoteCalibration& calibration)
    {
        if (!(calibration.xHalfSpan >= 0.005f) || !(calibration.yHalfSpan >= 0.005f) || !std::isfinite(calibration.xCenter)
            || !std::isfinite(calibration.yCenter) || calibration.xHalfSpan > WiimoteTuning::kPosLimit
            || calibration.yHalfSpan > WiimoteTuning::kPosLimit)
            return false;
        m_config.calibration = calibration;
        return true;
    }

    // Everything since the last call, oldest first, onto the end of events.
    void take(std::vector<WiimoteEvent>& events)
    {
        events.insert(events.end(), m_queue.begin(), m_queue.end());
        m_queue.clear();
    }

    // Samples dropped and events lost to a full queue, for the reader's log line.
    uint32_t dropped() const { return m_dropped; }
    uint32_t lost() const { return m_lost; }

private:
    static constexpr int kKinds = 5;
    static constexpr int kActions = static_cast<int>(WiimoteAction::End) + 1;
    static constexpr uint32_t kMoveActions = (1u << static_cast<int>(WiimoteAction::Up))
        | (1u << static_cast<int>(WiimoteAction::Down)) | (1u << static_cast<int>(WiimoteAction::Left))
        | (1u << static_cast<int>(WiimoteAction::Right));

    struct Channel {
        WiimoteLink link { WiimoteLink::Gone };
        WiimoteKind kind { WiimoteKind::None };
        uint8_t extension { WiimoteExtension::NotFound };
        int8_t battery { -1 };
        bool charging { false };
        bool wired { false };
        // LowBattery went out and the level hasn't been back over.
        bool lowSaid { false };
        int64_t awaySince { 0 };
        bool haveTime { false };
        int64_t lastTime { 0 };
        // Drop the next sample, and latch what the one after holds.
        bool fresh { false };
        bool latchNext { false };
        uint32_t latched { 0 };
        // Unified buttons after grip and latch, as last seen.
        uint32_t buttons { 0 };
        uint32_t stickBits { 0 };
        float lx { 0 }, ly { 0 }, rx { 0 }, ry { 0 }, lt { 0 }, rt { 0 };
        bool sideways { false };
        bool gripPending { false };
        int64_t gripSince { 0 };
        bool posOk { false };
        bool havePos { false };
        float px { 0 }, py { 0 };
        // The last pos the camera saw, before the calibration maps it.
        float rawX { 0 }, rawY { 0 };
        int64_t rawTime { 0 };
        int64_t lastValid { 0 };
        float travel { 0 };
        int64_t travelStart { 0 };
        // A or 2 down while pointing: where it went down, and whether it has turned into a scroll.
        uint32_t clickButton { 0 };
        float clickX { 0 }, clickY { 0 };
        bool scrolling { false };
        // Chords: when the modifier went down, whether a chord used it, which buttons are chords.
        int64_t modifierDown { 0 };
        bool chordUsed { false };
        uint32_t chordButtons { 0 };
        uint32_t held { 0 };
        uint32_t announced { 0 };
        int64_t down[kActions] { };
        int64_t repeated[kActions] { };
        // The hand cursor: where the pointer last moved past kCursorStill, when, and A held.
        float stillX { 0 }, stillY { 0 };
        int64_t lastMove { 0 };
        bool grabbing { false };
        int64_t pointerTime { 0 };
        WiimoteTilt tilt;
    };

    static bool valid(int channel) { return channel >= 0 && channel < WiimoteTuning::kChannels; }
    static int index(WiimoteKind kind) { return static_cast<int>(kind); }
    static uint32_t bit(WiimoteAction action) { return 1u << static_cast<int>(action); }

    static float finiteOr(float v, float otherwise) { return std::isfinite(v) ? v : otherwise; }
    static float clampStick(float v)
    {
        v = finiteOr(v, 0);
        return v < -WiimoteTuning::kStickRange ? -WiimoteTuning::kStickRange
            : v > WiimoteTuning::kStickRange ? WiimoteTuning::kStickRange : v;
    }

    // NaN sticks read as rest, out of range ones clamp, a pos that's NaN or far out reads as no pos.
    static WiimoteSample clean(const WiimoteSample& raw)
    {
        WiimoteSample s = raw;
        s.leftX = clampStick(s.leftX);
        s.leftY = clampStick(s.leftY);
        s.rightX = clampStick(s.rightX);
        s.rightY = clampStick(s.rightY);
        s.leftTrigger = WiimoteCalibration::clamp01(finiteOr(s.leftTrigger, 0));
        s.rightTrigger = WiimoteCalibration::clamp01(finiteOr(s.rightTrigger, 0));
        if (!std::isfinite(s.posX) || !std::isfinite(s.posY) || std::fabs(s.posX) > WiimoteTuning::kPosLimit
            || std::fabs(s.posY) > WiimoteTuning::kPosLimit)
            s.posValid = 0;
        return s;
    }

    static void deadZone(float x, float y, float& outX, float& outY)
    {
        float length = std::sqrt(x * x + y * y);
        if (length <= WiimoteTuning::kStickDeadZone) {
            outX = outY = 0;
            return;
        }
        float scaled = (std::fmin(length, 1.0f) - WiimoteTuning::kStickDeadZone) / (1 - WiimoteTuning::kStickDeadZone);
        outX = x / length * scaled;
        outY = y / length * scaled;
    }

    // One axis's two direction bits with hysteresis.
    static uint32_t axisBits(float v, uint32_t current, uint32_t positive, uint32_t negative)
    {
        uint32_t out = 0;
        if (current & positive ? v >= WiimoteTuning::kStickRelease : v >= WiimoteTuning::kStickPress)
            out |= positive;
        if (current & negative ? v <= -WiimoteTuning::kStickRelease : v <= -WiimoteTuning::kStickPress)
            out |= negative;
        return out;
    }

    void sticks(Channel& c, const WiimoteSample& s)
    {
        using namespace WiimoteButton;
        bool left = c.kind != WiimoteKind::Remote;
        bool right = c.kind == WiimoteKind::Classic || c.kind == WiimoteKind::Pro;
        c.lx = left ? s.leftX : 0;
        c.ly = left ? s.leftY : 0;
        c.rx = right ? s.rightX : 0;
        c.ry = right ? s.rightY : 0;
        c.lt = c.kind == WiimoteKind::Classic ? s.leftTrigger : 0;
        c.rt = c.kind == WiimoteKind::Classic ? s.rightTrigger : 0;
        uint32_t bits = axisBits(c.lx, c.stickBits, LRight, LLeft) | axisBits(c.ly, c.stickBits, LUp, LDown)
            | axisBits(c.rx, c.stickBits, RRight, RLeft) | axisBits(c.ry, c.stickBits, RUp, RDown);
        c.stickBits = bits;
    }

    void grip(int channel, const WiimoteSample& s)
    {
        Channel& c = m_channels[channel];
        bool sideways = c.sideways;
        if (c.kind != WiimoteKind::Remote || m_config.grip == WiimoteConfig::Grip::Upright)
            sideways = false;
        else if (m_config.grip == WiimoteConfig::Grip::Sideways)
            sideways = true;
        else {
            bool pointing = s.posValid >= WiimoteTuning::kPosValidLow && s.posValid <= WiimoteTuning::kPosValidHigh;
            bool accOk = std::isfinite(s.accX) && std::isfinite(s.accY) && std::fabs(s.accX) < WiimoteTuning::kAccLimit
                && std::fabs(s.accY) < WiimoteTuning::kAccLimit;
            float x = accOk ? std::fabs(s.accX) : 0;
            float y = accOk ? std::fabs(s.accY) : 0;
            bool want = c.sideways;
            if (pointing)
                want = false;
            else if (accOk && x > y + WiimoteTuning::kGripMargin)
                want = true;
            else if (accOk && y > x + WiimoteTuning::kGripMargin)
                want = false;
            if (want == c.sideways)
                c.gripPending = false;
            else if (pointing)
                sideways = false;
            else if (!c.gripPending) {
                c.gripPending = true;
                c.gripSince = s.time;
            } else if (s.time - c.gripSince >= WiimoteTuning::kGripHold)
                sideways = want;
        }
        if (sideways != c.sideways) {
            c.sideways = sideways;
            c.gripPending = false;
            push(channel, WiimoteEvent::Kind::Grip, s.time);
        }
    }

    void pointer(int channel, const WiimoteSample& s)
    {
        Channel& c = m_channels[channel];
        bool hasPointer = m_config.pointer && (c.kind == WiimoteKind::Remote || c.kind == WiimoteKind::Nunchuk);
        c.posOk = hasPointer && s.posValid >= WiimoteTuning::kPosValidLow && s.posValid <= WiimoteTuning::kPosValidHigh;
        int64_t step = c.pointerTime ? s.time - c.pointerTime : 0;
        c.pointerTime = s.time;
        if (!c.posOk) {
            if (hasPointer)
                gyroHold(channel, s, step);
            return;
        }
        c.rawX = s.posX;
        c.rawY = s.posY;
        c.rawTime = s.time;
        float x, y;
        m_config.calibration.map(s.posX, s.posY, x, y);
        float lastX = c.px, lastY = c.py;
        bool moved = c.havePos && (x != lastX || y != lastY);
        if (s.time - c.travelStart > WiimoteTuning::kTravelWindow) {
            c.travelStart = s.time;
            c.travel = 0;
        }
        if (c.havePos)
            c.travel += std::fabs(x - lastX) + std::fabs(y - lastY);
        stillCheck(c, x, y, s.time);
        c.havePos = true;
        c.px = x;
        c.py = y;
        c.lastValid = s.time;
        if (m_blocked)
            return;

        if (m_owner < 0 && c.travel >= WiimoteTuning::kPointerWake)
            m_owner = channel;
        else if (m_owner >= 0 && m_owner != channel && c.travel >= WiimoteTuning::kPointerSteal
            && c.travel > travelOf(m_owner, s.time)) {
            cancelClick(m_owner, s.time);
            m_owner = channel;
            moved = true;
        }
        if (m_owner != channel)
            return;
        if (!m_pointerMode) {
            if (c.travel < WiimoteTuning::kPointerWake)
                return;
            setMode(true, s.time);
            moved = true;
        }
        if (!m_shown || moved) {
            m_shown = true;
            pushPointer(channel, WiimoteEvent::Kind::PointerMove, x, y, s.time);
        }
        if (c.clickButton && moved) {
            if (!c.scrolling && (std::fabs(x - c.clickX) >= WiimoteTuning::kClickSlop
                || std::fabs(y - c.clickY) >= WiimoteTuning::kClickSlop)) {
                c.scrolling = true;
                lastX = c.clickX;
                lastY = c.clickY;
            }
            if (c.scrolling) {
                WiimoteEvent e = make(channel, WiimoteEvent::Kind::Scroll, s.time);
                e.dx = -(x - lastX) * m_config.pageWidth;
                e.dy = -(y - lastY) * m_config.pageHeight;
                pushMerged(e);
            }
        }
    }

    // A live MotionPlus carries the owner's pointer on its rates for a moment after the IR drops.
    void gyroHold(int channel, const WiimoteSample& s, int64_t step)
    {
        Channel& c = m_channels[channel];
        if (m_config.motion.mplsHold <= 0 || !s.mplsValid || !c.havePos || m_blocked || m_owner != channel || !m_shown
            || s.time - c.lastValid > m_config.motion.mplsHold || step <= 0 || step > WiimoteTuning::kTravelWindow)
            return;
        float dx, dy;
        const WiimoteCalibration& map = m_config.calibration;
        wiimoteGyroPointer(s.gyroY, s.gyroX, step, 2 * map.xHalfSpan, 2 * map.yHalfSpan, dx, dy);
        float x = WiimoteCalibration::clamp01(c.px + dx);
        float y = WiimoteCalibration::clamp01(c.py + dy);
        if (x == c.px && y == c.py)
            return;
        stillCheck(c, x, y, s.time);
        c.px = x;
        c.py = y;
        pushPointer(channel, WiimoteEvent::Kind::PointerMove, x, y, s.time);
    }

    // The hand cursor counts as moved once the pointer goes past kCursorStill from where it last did.
    static void stillCheck(Channel& c, float x, float y, int64_t now)
    {
        if (c.havePos && std::fabs(x - c.stillX) + std::fabs(y - c.stillY) < WiimoteMotionTuning::kCursorStill)
            return;
        c.stillX = x;
        c.stillY = y;
        c.lastMove = now;
    }

    float travelOf(int channel, int64_t now) const
    {
        const Channel& c = m_channels[channel];
        return now - c.travelStart > WiimoteTuning::kTravelWindow ? 0 : c.travel;
    }

    void buttons(int channel, const WiimoteSample& s)
    {
        using namespace WiimoteButton;
        Channel& c = m_channels[channel];
        uint32_t unified = (wiimoteUnify(c.kind, s.coreHold, s.extensionHold) | c.stickBits) & ~Home;
        if (c.sideways)
            unified = wiimoteRotateSideways(unified);
        if (c.latchNext) {
            c.latchNext = false;
            c.latched = unified;
        }
        c.latched &= unified;
        uint32_t down = unified & ~c.latched;
        if ((c.kind == WiimoteKind::Remote || c.kind == WiimoteKind::Nunchuk) && !m_blocked) {
            WiimoteTilt::Out tilt;
            down = c.tilt.step(m_config.motion, s, down, tilt);
            tiltOut(channel, tilt, s.time);
        }
        uint32_t pressed = down & ~c.buttons;
        uint32_t released = c.buttons & ~down;
        c.buttons = down;
        c.grabbing = (down & A) != 0;
        if (pressed)
            c.lastMove = s.time;

        // A or 2 (A or Z with a Nunchuk) while the pointer drives: a click or a scroll, not Select.
        uint32_t clickButtons = c.kind == WiimoteKind::Nunchuk ? (A | Z) : c.kind == WiimoteKind::Remote ? (A | Two) : 0;
        if (c.clickButton && (released & c.clickButton)) {
            WiimoteEvent::Click how = WiimoteEvent::Click::Scrolled;
            if (!c.scrolling) {
                how = WiimoteEvent::Click::Canceled;
                if (m_owner == channel && m_pointerMode && m_shown && !m_blocked) {
                    how = WiimoteEvent::Click::Clicked;
                    pushPointer(channel, WiimoteEvent::Kind::PointerDown, c.clickX, c.clickY, s.time);
                    pushPointer(channel, WiimoteEvent::Kind::PointerUp, c.clickX, c.clickY, s.time);
                }
            }
            pushClickEnd(channel, how, c.clickX, c.clickY, s.time);
            c.clickButton = 0;
            c.scrolling = false;
        }
        if (m_blocked && (pressed & clickButtons))
            pushClickEnd(channel, WiimoteEvent::Click::Blocked, c.px, c.py, s.time);
        if (!c.clickButton && (pressed & clickButtons) && m_owner == channel && m_pointerMode && m_shown && !m_blocked) {
            uint32_t clicks = pressed & clickButtons;
            c.clickButton = clicks & (~clicks + 1);
            c.clickX = c.px;
            c.clickY = c.py;
            c.scrolling = false;
        }
        uint32_t live = down & ~c.clickButton;

        uint32_t held = 0;
        uint32_t modifier = 0;
        if (m_config.chords) {
            for (auto& chord : m_chords[index(c.kind)])
                modifier |= chord.modifier;
        }
        if (modifier) {
            if (pressed & modifier) {
                c.modifierDown = s.time;
                c.chordUsed = false;
            }
            for (auto& chord : m_chords[index(c.kind)]) {
                if ((live & chord.modifier) && (pressed & chord.button)) {
                    c.chordButtons |= chord.button;
                    c.chordUsed = true;
                    focusMode(s.time);
                }
            }
            c.chordButtons &= live;
            for (auto& chord : m_chords[index(c.kind)]) {
                if (c.chordButtons & chord.button)
                    held |= bit(chord.action);
            }
            live &= ~(modifier | c.chordButtons);
        }
        for (auto& row : m_maps[index(c.kind)]) {
            if ((live & row.button) && row.action != WiimoteAction::None)
                held |= bit(row.action);
        }
        edges(channel, held, s.time);

        if (modifier && (released & modifier) && !c.chordUsed && s.time - c.modifierDown < WiimoteTuning::kChordTap) {
            for (auto& row : m_maps[index(c.kind)]) {
                if ((released & modifier & row.button) && row.action != WiimoteAction::None
                    && !(c.announced & bit(row.action)) && !m_blocked) {
                    WiimoteEvent e = make(channel, WiimoteEvent::Kind::Press, s.time);
                    e.action = row.action;
                    push(e);
                    e.kind = WiimoteEvent::Kind::Release;
                    push(e);
                }
            }
        }
        repeat(channel, s.time);
    }

    // Tilt going on or off, and its scroll.
    void tiltOut(int channel, const WiimoteTilt::Out& out, int64_t now)
    {
        if (out.changed) {
            WiimoteEvent e = make(channel, WiimoteEvent::Kind::Tilt, now);
            e.pointer = out.on;
            push(e);
        }
        if ((out.dx != 0 || out.dy != 0) && !m_blocked) {
            WiimoteEvent e = make(channel, WiimoteEvent::Kind::Scroll, now);
            e.dx = out.dx;
            e.dy = out.dy;
            pushMerged(e);
        }
    }

    void stopTilt(int channel, int64_t now)
    {
        WiimoteTilt::Out out;
        m_channels[channel].tilt.stop(out);
        tiltOut(channel, out, now);
    }

    // Press and Release for actions that start and stop being held.
    void edges(int channel, uint32_t held, int64_t now)
    {
        Channel& c = m_channels[channel];
        uint32_t released = c.announced & ~held;
        uint32_t pressed = held & ~c.held;
        for (int action = 0; action < kActions; ++action) {
            uint32_t mask = 1u << action;
            WiimoteEvent e = make(channel, WiimoteEvent::Kind::Release, now);
            e.action = static_cast<WiimoteAction>(action);
            if (released & mask) {
                push(e);
                c.announced &= ~mask;
            }
            if ((pressed & mask) && !m_blocked) {
                e.kind = WiimoteEvent::Kind::Press;
                push(e);
                c.announced |= mask;
                c.down[action] = c.repeated[action] = now;
                if (mask & kMoveActions)
                    focusMode(now);
            }
        }
        c.held = held;
    }

    void repeat(int channel, int64_t now)
    {
        Channel& c = m_channels[channel];
        uint32_t going = c.announced & c.held & kMoveActions;
        if (!going || m_blocked)
            return;
        for (int action = 0; action < kActions; ++action) {
            uint32_t mask = 1u << action;
            if (!(going & mask) || now - c.down[action] < m_config.repeatDelay
                || now - c.repeated[action] < m_config.repeatPeriod || waiting(channel, action))
                continue;
            WiimoteEvent e = make(channel, WiimoteEvent::Kind::Repeat, now);
            e.action = static_cast<WiimoteAction>(action);
            push(e);
            c.repeated[action] = now;
        }
    }

    bool waiting(int channel, int action) const
    {
        for (auto& e : m_queue) {
            if (e.channel == channel && static_cast<int>(e.action) == action
                && (e.kind == WiimoteEvent::Kind::Press || e.kind == WiimoteEvent::Kind::Repeat))
                return true;
        }
        return false;
    }

    void focusMode(int64_t now)
    {
        if (m_pointerMode)
            setMode(false, now);
    }

    void setMode(bool pointer, int64_t now)
    {
        if (!pointer) {
            hidePointer(now);
            for (auto& c : m_channels)
                c.travel = 0;
        }
        if (pointer == m_pointerMode)
            return;
        m_pointerMode = pointer;
        WiimoteEvent e = make(m_owner < 0 ? 0 : m_owner, WiimoteEvent::Kind::Mode, now);
        e.pointer = pointer;
        push(e);
    }

    void hidePointer(int64_t now)
    {
        if (!m_shown)
            return;
        m_shown = false;
        if (m_owner >= 0)
            cancelClick(m_owner, now);
        push(m_owner < 0 ? 0 : m_owner, WiimoteEvent::Kind::PointerHide, now);
    }

    void pointerTimeouts(int64_t now)
    {
        if (m_owner < 0)
            return;
        const Channel& c = m_channels[m_owner];
        int64_t since = now - c.lastValid;
        if (m_shown && since >= WiimoteTuning::kPointerHide)
            hidePointer(now);
        if (since >= WiimoteTuning::kPointerLetGo) {
            m_owner = -1;
            setMode(false, now);
        }
    }

    // A click that won't happen. Its button waits for its release instead of turning into Select.
    void cancelClick(int channel, int64_t now)
    {
        Channel& c = m_channels[channel];
        if (c.clickButton)
            pushClickEnd(channel, WiimoteEvent::Click::Canceled, c.clickX, c.clickY, now);
        c.latched |= c.clickButton;
        c.buttons &= ~c.clickButton;
        c.clickButton = 0;
        c.scrolling = false;
    }

    // Everything the channel held goes up, and its pointer goes away.
    void letGo(int channel, int64_t now)
    {
        Channel& c = m_channels[channel];
        edges(channel, 0, now);
        cancelClick(channel, now);
        stopTilt(channel, now);
        c.grabbing = false;
        c.buttons = 0;
        c.stickBits = 0;
        c.chordButtons = 0;
        c.posOk = false;
        c.havePos = false;
        c.travel = 0;
        if (m_owner == channel) {
            hidePointer(now);
            m_owner = -1;
            setMode(false, now);
        }
    }

    void changeExtension(int channel, uint8_t extension, int64_t now)
    {
        Channel& c = m_channels[channel];
        letGo(channel, now);
        c.extension = extension;
        c.kind = wiimoteKindOf(extension);
        c.fresh = true;
        if (c.kind == WiimoteKind::Nunchuk && c.sideways) {
            c.sideways = false;
            push(channel, WiimoteEvent::Kind::Grip, now);
        }
        push(channel, WiimoteEvent::Kind::Extension, now);
    }

    WiimoteEvent make(int channel, WiimoteEvent::Kind kind, int64_t now) const
    {
        WiimoteEvent e;
        e.kind = kind;
        e.channel = static_cast<uint8_t>(channel);
        e.device = m_channels[channel].kind;
        e.time = now;
        return e;
    }

    void push(int channel, WiimoteEvent::Kind kind, int64_t now) { push(make(channel, kind, now)); }

    void push(const WiimoteEvent& e)
    {
        if (m_queue.size() >= WiimoteTuning::kQueueMost) {
            ++m_lost;
            return;
        }
        m_queue.push_back(e);
    }

    void pushPointer(int channel, WiimoteEvent::Kind kind, float x, float y, int64_t now)
    {
        WiimoteEvent e = make(channel, kind, now);
        e.x = x;
        e.y = y;
        if (kind == WiimoteEvent::Kind::PointerMove)
            pushMerged(e);
        else
            push(e);
    }

    void pushClickEnd(int channel, WiimoteEvent::Click how, float x, float y, int64_t now)
    {
        WiimoteEvent e = make(channel, WiimoteEvent::Kind::ClickEnd, now);
        e.click = how;
        e.x = x;
        e.y = y;
        push(e);
    }

    // A move or scroll right after another of its kind joins it.
    void pushMerged(const WiimoteEvent& e)
    {
        if (!m_queue.empty() && m_queue.back().kind == e.kind && m_queue.back().channel == e.channel) {
            WiimoteEvent& last = m_queue.back();
            last.x = e.x;
            last.y = e.y;
            last.dx += e.dx;
            last.dy += e.dy;
            last.time = e.time;
            return;
        }
        push(e);
    }

    WiimoteConfig m_config;
    std::vector<WiimoteBinding> m_maps[kKinds];
    std::vector<WiimoteChord> m_chords[kKinds];
    Channel m_channels[WiimoteTuning::kChannels];
    std::vector<WiimoteEvent> m_queue;
    int m_owner { -1 };
    bool m_pointerMode { false };
    bool m_shown { false };
    bool m_blocked { false };
    uint32_t m_dropped { 0 };
    uint32_t m_lost { 0 };
};

} // namespace Present
