// The remote's hand cursors, MotionPlus and tilt scrolling: their env.txt switches, the pointer
// state the cursor is drawn from, and the tilt scroll. Plain C++ like WiimoteLogic.h, which owns
// one of each per channel; every time is in microseconds and comes in as a parameter.
//
// Switches, through WiimoteConfig::set:
//   WIIMOTE_CURSORS=all         one draws only the pointer owner's hand, off draws none
//   WIIMOTE_CURSOR_HIDE=4       seconds a still hand stays, 0 for always; it fades at half that
//   WIIMOTE_MOTIONPLUS=1        0 never turns a MotionPlus on
//   WIIMOTE_MPLS_HOLD=300       ms the gyro carries the pointer after the IR drops, 0 for never
//   WIIMOTE_TILT_SCROLL=1       0 never starts tilt scrolling
//   WIIMOTE_TILT_CHORD=1+2      the two buttons held together that turn tilt scrolling on and off
//   WIIMOTE_TILT_HOLD=500       ms the pair has to be held
//   WIIMOTE_TILT_GYRO=1         0 tilts from the accelerometer alone, MotionPlus or not

#pragma once

#include "WiimoteMaps.h"

#include <cmath>
#include <cstdint>
#include <cstdlib>
#include <string>

namespace Present {

namespace WiimoteMotionTuning {

constexpr int64_t kCursorHide = 4000000;
// A hand fades and goes away over this, and comes back at once.
constexpr int64_t kCursorRamp = 150000;
// CursorState frame 1: the hand at 64 of 255.
constexpr float kFadedAlpha = 64.0f / 255;
// Pointer moves under this, in parts of the picture, leave a hand still, since KPAD's filter
// still lets a held remote creep.
constexpr float kCursorStill = 0.004f;

constexpr int64_t kMplsHold = 300000;
// One pos unit is half the IR camera's view, about 33 degrees across.
constexpr float kPosUnitDegrees = 16.5f;
// Axis signs, guesses until a console run: MotionPlus's x rate with the nose going up, its y rate
// with the nose turning left, its z rate rolling right, and gravity's z and x as the nose goes up
// and the remote rolls right, with the remote reading (0, -1, 0) face up.
constexpr float kNoseUpRate = 1;
constexpr float kNoseLeftRate = 1;
constexpr float kRollRightRate = 1;
constexpr float kNoseUpAccZ = -1;
constexpr float kRollRightAccX = 1;

constexpr int64_t kTiltHold = 500000;
// A pair button waits this long for the other one before it goes out on its own.
constexpr int64_t kTiltPairWindow = 80000;
// Degrees of tilt from where it started: nothing under the dead zone, full speed past kTiltFull.
constexpr float kTiltDeadZone = 6;
constexpr float kTiltFull = 35;
// Page pixels a second at full tilt.
constexpr float kTiltMost = 1500;
// Each accelerometer sample pulls the angle this much of the way, alone or under the gyro.
constexpr float kTiltAccBlend = 0.25f;
constexpr float kTiltGyroBlend = 0.02f;
// Readings off 1 g by more than this are a shake, not gravity.
constexpr float kGravitySlop = 0.35f;

}

enum class WiimoteCursors : uint8_t { Off, One, All };

struct WiimoteMotionConfig {
    WiimoteCursors cursors { WiimoteCursors::All };
    int64_t cursorHide { WiimoteMotionTuning::kCursorHide };
    bool motionPlus { true };
    int64_t mplsHold { WiimoteMotionTuning::kMplsHold };
    bool tilt { true };
    uint32_t tiltChord { WiimoteButton::One | WiimoteButton::Two };
    int64_t tiltHold { WiimoteMotionTuning::kTiltHold };
    bool tiltGyro { true };

    static bool owns(const std::string& key)
    {
        return key == "WIIMOTE_CURSORS" || key == "WIIMOTE_CURSOR_HIDE" || key == "WIIMOTE_MOTIONPLUS" || key == "WIIMOTE_MPLS_HOLD"
            || key == "WIIMOTE_TILT_SCROLL" || key == "WIIMOTE_TILT_CHORD" || key == "WIIMOTE_TILT_HOLD" || key == "WIIMOTE_TILT_GYRO";
    }

    // False for a value it can't take, which leaves the setting as it was.
    bool set(const std::string& key, const std::string& value)
    {
        if (key == "WIIMOTE_CURSORS") {
            if (value == "all")
                cursors = WiimoteCursors::All;
            else if (value == "one")
                cursors = WiimoteCursors::One;
            else if (value == "off")
                cursors = WiimoteCursors::Off;
            else
                return false;
            return true;
        }
        if (key == "WIIMOTE_CURSOR_HIDE")
            return micros(value, 1000000, 0, 600, cursorHide);
        if (key == "WIIMOTE_MOTIONPLUS")
            return flag(value, motionPlus);
        if (key == "WIIMOTE_MPLS_HOLD")
            return micros(value, 1000, 0, 2000, mplsHold);
        if (key == "WIIMOTE_TILT_SCROLL")
            return flag(value, tilt);
        if (key == "WIIMOTE_TILT_CHORD")
            return chord(value);
        if (key == "WIIMOTE_TILT_HOLD")
            return micros(value, 1000, 0, 5000, tiltHold);
        if (key == "WIIMOTE_TILT_GYRO")
            return flag(value, tiltGyro);
        return false;
    }

private:
    static bool flag(const std::string& value, bool& out)
    {
        if (value != "0" && value != "1")
            return false;
        out = value == "1";
        return true;
    }

    // value in units of unit microseconds, from least to most.
    static bool micros(const std::string& value, int64_t unit, float least, float most, int64_t& out)
    {
        char* end = nullptr;
        float v = std::strtof(value.c_str(), &end);
        if (end == value.c_str() || *end || !std::isfinite(v) || v < least || v > most)
            return false;
        out = static_cast<int64_t>(v * static_cast<float>(unit));
        return true;
    }

    static uint32_t button(const std::string& name)
    {
        using namespace WiimoteButton;
        static const struct { const char* name; uint32_t bit; } names[] = {
            { "a", A }, { "b", B }, { "1", One }, { "2", Two }, { "plus", Plus }, { "minus", Minus }, { "z", Z }, { "c", C },
        };
        for (auto& n : names) {
            if (name == n.name)
                return n.bit;
        }
        return 0;
    }

    // "1+2": two different buttons a remote or a Nunchuk has.
    bool chord(const std::string& value)
    {
        size_t plus = value.find('+', 1);
        if (plus == std::string::npos)
            return false;
        uint32_t first = button(value.substr(0, plus));
        uint32_t second = button(value.substr(plus + 1));
        if (!first || !second || first == second)
            return false;
        tiltChord = first | second;
        return true;
    }
};

// One channel's pointer as the logic has it, for the cursor.
struct WiimotePointerRaw {
    bool connected { false };
    // A pos was seen since the last connect or let go, and where it put the pointer.
    bool havePos { false };
    float x { 0 };
    float y { 0 };
    int64_t lastValid { 0 };
    // The last time the pointer moved past kCursorStill or a button went down.
    int64_t lastMove { 0 };
    // A held on this channel.
    bool grabbing { false };
    bool owner { false };
    // The logic shows the owner's pointer.
    bool ownerShown { false };
    bool blocked { false };
};

// Scroll speed in page pixels a second for a tilt in degrees, signed. Nothing inside the dead zone,
// then up with the square of the tilt past it, to most at full.
inline float wiimoteTiltSpeed(float degrees, float deadZone, float full, float most)
{
    float past = std::fabs(degrees) - deadZone;
    if (past <= 0 || !std::isfinite(past))
        return 0;
    float part = past / (full - deadZone);
    if (part > 1)
        part = 1;
    return std::copysign(most * part * part, degrees);
}

// How far the gyro moves the pointer, in parts of the picture, over dt microseconds. Rates are
// MotionPlus's, in turns a second: yaw for x and pitch for y.
inline void wiimoteGyroPointer(float yawRate, float pitchRate, int64_t dt, float xSpan, float ySpan, float& dx, float& dy)
{
    using namespace WiimoteMotionTuning;
    float seconds = static_cast<float>(dt) / 1e6f;
    dx = -kNoseLeftRate * yawRate * 360 * seconds / kPosUnitDegrees / xSpan;
    dy = -kNoseUpRate * pitchRate * 360 * seconds / kPosUnitDegrees / ySpan;
}

// Tilt scrolling on one channel. The pair held for tiltHold turns it on and again turns it off. A
// pair button that goes down alone waits kTiltPairWindow for the other before the map sees it, and
// both stay away from the map until they're let go. While it's on, the remote's tilt from where it
// was when it went on scrolls: nose down scrolls down, rolled right scrolls right. The angle comes
// from the accelerometer, and with a live MotionPlus from its rates, pulled back to the
// accelerometer's slowly so it doesn't drift.
class WiimoteTilt {
public:
    struct Out {
        bool changed { false };
        bool on { false };
        float dx { 0 };
        float dy { 0 };
    };

    // One sample's unified buttons, grip applied. Returns the ones the map gets. Sample fields are
    // WiimoteSample's: time, acc and, when mplsValid, the rates.
    template<typename Sample> uint32_t step(const WiimoteMotionConfig& config, const Sample& s, uint32_t buttons, Out& out)
    {
        out = Out();
        if (!config.tilt) {
            stopQuietly();
            return buttons;
        }
        uint32_t pair = config.tiltChord;
        uint32_t down = buttons & pair;
        int64_t now = s.time;

        // Pair buttons wait for each other, then either go out or turn into the pair. One that goes
        // down while another button is held goes out at once.
        uint32_t fresh = down & ~m_seen;
        m_seen = down;
        m_kept &= down;
        uint32_t tap = 0;
        if (fresh && !m_waiting && !m_paired) {
            if (buttons & ~pair)
                m_kept |= fresh;
            else {
                m_waiting = true;
                m_waitSince = now;
                m_waited = 0;
            }
        }
        if (m_waiting)
            m_waited |= down;
        if (down == pair && !m_paired && !m_kept) {
            m_paired = true;
            m_pairSince = now;
            m_waiting = false;
            m_toggled = false;
        }
        if (m_paired) {
            if (!down)
                m_paired = false;
            else if (down == pair && !m_toggled && now - m_pairSince >= config.tiltHold) {
                m_toggled = true;
                setOn(!m_on, out);
            }
        } else if (m_waiting && (!down || now - m_waitSince >= WiimoteMotionTuning::kTiltPairWindow)) {
            // Out on its own, and one let go while it waited goes out for this sample.
            m_waiting = false;
            m_kept |= down;
            tap = m_waited & ~down;
        }
        uint32_t withheld = (m_paired || m_waiting) ? down & ~m_kept : 0;

        if (m_on)
            scroll(config, s, out);
        else
            m_haveTime = false;
        return (buttons & ~withheld) | tap;
    }

    bool on() const { return m_on; }

    // Off, as on a drop, HOME or the keyboard. Out says whether it was on.
    void stop(Out& out)
    {
        out = Out();
        if (m_on)
            setOn(false, out);
        stopQuietly();
    }

private:
    void stopQuietly()
    {
        m_on = false;
        m_haveNeutral = m_haveTime = false;
        m_waiting = m_paired = m_toggled = false;
        m_seen = m_kept = m_waited = 0;
    }

    void setOn(bool on, Out& out)
    {
        m_on = on;
        m_haveNeutral = m_haveTime = false;
        m_pitch = m_roll = 0;
        out.changed = true;
        out.on = on;
    }

    // Gravity's direction from one reading, false when it's a shake.
    template<typename Sample> static bool gravity(const Sample& s, float& x, float& z)
    {
        float length = std::sqrt(s.accX * s.accX + s.accY * s.accY + s.accZ * s.accZ);
        if (!std::isfinite(length) || std::fabs(length - 1) > WiimoteMotionTuning::kGravitySlop)
            return false;
        x = s.accX / length;
        z = s.accZ / length;
        return true;
    }

    static float degrees(float sine) { return std::asin(sine < -1 ? -1 : sine > 1 ? 1 : sine) * 57.29578f; }
    static float noseUp(float gz) { return degrees(WiimoteMotionTuning::kNoseUpAccZ * gz); }
    static float rollRight(float gx) { return degrees(WiimoteMotionTuning::kRollRightAccX * gx); }

    template<typename Sample> void scroll(const WiimoteMotionConfig& config, const Sample& s, Out& out)
    {
        using namespace WiimoteMotionTuning;
        float gx, gz;
        bool still = gravity(s, gx, gz);
        if (!m_haveNeutral) {
            if (!still)
                return;
            m_haveNeutral = true;
            m_neutralPitch = noseUp(gz);
            m_neutralRoll = rollRight(gx);
        }
        float seconds = m_haveTime ? static_cast<float>(s.time - m_lastTime) / 1e6f : 0;
        m_haveTime = true;
        m_lastTime = s.time;
        if (seconds <= 0 || seconds > 0.1f)
            seconds = 0;
        bool gyro = config.tiltGyro && s.mplsValid;
        if (gyro) {
            m_pitch += kNoseUpRate * s.gyroX * 360 * seconds;
            m_roll += kRollRightRate * s.gyroZ * 360 * seconds;
        }
        if (still) {
            float blend = gyro ? kTiltGyroBlend : kTiltAccBlend;
            m_pitch += (noseUp(gz) - m_neutralPitch - m_pitch) * blend;
            m_roll += (rollRight(gx) - m_neutralRoll - m_roll) * blend;
        }
        // m_pitch is nose up and m_roll rolled right, in degrees from where it went on.
        out.dy = -wiimoteTiltSpeed(m_pitch, kTiltDeadZone, kTiltFull, kTiltMost) * seconds;
        out.dx = wiimoteTiltSpeed(m_roll, kTiltDeadZone, kTiltFull, kTiltMost) * seconds;
    }

    bool m_on { false };
    uint32_t m_seen { 0 };
    // Pair buttons that went out on their own, kept out of the pair until let go.
    uint32_t m_kept { 0 };
    bool m_waiting { false };
    int64_t m_waitSince { 0 };
    uint32_t m_waited { 0 };
    bool m_paired { false };
    bool m_toggled { false };
    int64_t m_pairSince { 0 };
    bool m_haveNeutral { false };
    float m_neutralPitch { 0 };
    float m_neutralRoll { 0 };
    float m_pitch { 0 };
    float m_roll { 0 };
    bool m_haveTime { false };
    int64_t m_lastTime { 0 };
};

} // namespace Present
