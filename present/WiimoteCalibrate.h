// The on-screen pointer calibration: a target near each corner of the TV picture in turn, the remote
// pointed at it and A pressed, and the four pos readings make a WiimoteCalibration. Holding - and +
// together on a Wii Remote for kComboHold opens it, B cancels it, and the result is saved as one
// line in the app's data folder and read back at the next start. Nothing of the console's in it, so
// the Mac runs it on a fake clock.
//
// Switches from env.txt:
//   WIIMOTE_CALIBRATION=1   0 neither reads the saved file nor opens the screen
//   WIIMOTE_POINTER_MAP     when set, it wins over the saved file (WiimoteLogic.h)

#pragma once

#include "WiimoteLogic.h"

#include <cmath>
#include <cstdint>
#include <cstdio>
#include <string>

namespace Present {

namespace WiimoteCalibrateTuning {
// Each target sits this far in from the picture's edges, as a part of its width and height.
constexpr float kInset = 0.1f;
constexpr int kPoints = 4;
constexpr int64_t kComboHold = 3000000;
// A pos older than this when A goes down doesn't count: the camera lost the bar.
constexpr int64_t kFreshPos = 150000;
// Left and right (or top and bottom) readings closer than this are a mistake, not a tiny TV. Run 1's
// span was 3.9 across and 2.8 down.
constexpr float kLeastSpan = 0.3f;
}

// Target i's place, 0 to 1 across the picture: top left, top right, bottom right, bottom left.
inline void wiimoteCalibrationTarget(int i, float& x, float& y)
{
    using namespace WiimoteCalibrateTuning;
    x = (i == 1 || i == 2) ? 1 - kInset : kInset;
    y = (i == 2 || i == 3) ? 1 - kInset : kInset;
}

// The calibration that puts the four readings on their targets, averaging each side's two. False
// when the sides are too close or the wrong way round.
inline bool wiimoteCalibrationFrom(const float posX[4], const float posY[4], WiimoteCalibration& out)
{
    using namespace WiimoteCalibrateTuning;
    for (int i = 0; i < kPoints; ++i) {
        if (!std::isfinite(posX[i]) || !std::isfinite(posY[i]) || std::fabs(posX[i]) > WiimoteTuning::kPosLimit
            || std::fabs(posY[i]) > WiimoteTuning::kPosLimit)
            return false;
    }
    float left = (posX[0] + posX[3]) / 2, right = (posX[1] + posX[2]) / 2;
    float top = (posY[0] + posY[1]) / 2, bottom = (posY[2] + posY[3]) / 2;
    if (right - left < kLeastSpan || bottom - top < kLeastSpan)
        return false;
    // The targets are 1 - 2 * kInset of the picture apart.
    float share = 1 - 2 * kInset;
    out.xCenter = (left + right) / 2;
    out.xHalfSpan = (right - left) / share / 2;
    out.yCenter = (top + bottom) / 2;
    out.yHalfSpan = (bottom - top) / share / 2;
    return true;
}

// The pos range that spans the picture, as WIIMOTE_POINTER_MAP writes it: x0,x1,y0,y1.
inline std::string wiimoteCalibrationText(const WiimoteCalibration& c)
{
    char text[96];
    std::snprintf(text, sizeof text, "%.4f,%.4f,%.4f,%.4f", c.xCenter - c.xHalfSpan, c.xCenter + c.xHalfSpan, c.yCenter - c.yHalfSpan,
        c.yCenter + c.yHalfSpan);
    return text;
}

// The saved file's text back: the first line that isn't empty or a # comment. False for anything
// else, and for a range WiimoteLogic would refuse.
inline bool wiimoteCalibrationParse(const std::string& file, WiimoteCalibration& out)
{
    size_t start = 0;
    while (start < file.size()) {
        size_t end = file.find('\n', start);
        if (end == std::string::npos)
            end = file.size();
        std::string line = file.substr(start, end - start);
        start = end + 1;
        while (!line.empty() && (line.back() == '\r' || line.back() == ' '))
            line.pop_back();
        if (line.empty() || line[0] == '#')
            continue;
        WiimoteConfig config;
        if (!config.set("WIIMOTE_POINTER_MAP", line) || !(config.calibration.xHalfSpan > 0) || !(config.calibration.yHalfSpan > 0))
            return false;
        out = config.calibration;
        return true;
    }
    return false;
}

// - and + held together on any Wii Remote for kComboHold, once per hold.
class WiimoteCalibrationCombo {
public:
    // held is a channel's buttons now (WiimoteButton bits). True once when the hold gets long enough.
    bool feed(int channel, uint32_t held, int64_t now)
    {
        if (channel < 0 || channel >= WiimoteTuning::kChannels)
            return false;
        const uint32_t combo = WiimoteButton::Minus | WiimoteButton::Plus;
        Hold& h = m_holds[channel];
        if ((held & combo) != combo) {
            h.since = 0;
            h.fired = false;
            return false;
        }
        if (!h.since)
            h.since = now ? now : 1;
        if (h.fired || now - h.since < WiimoteCalibrateTuning::kComboHold)
            return false;
        h.fired = true;
        return true;
    }

private:
    struct Hold {
        int64_t since { 0 };
        bool fired { false };
    };
    Hold m_holds[WiimoteTuning::kChannels];
};

// One run of the screen: which target is up, and the readings so far.
class WiimoteCalibrator {
public:
    enum class State : uint8_t { Off, Pointing, Done, Canceled, Failed };

    // channel is the remote that opened it, the only one it listens to.
    void open(int channel)
    {
        m_state = State::Pointing;
        m_channel = channel;
        m_step = 0;
        m_held = ~0u;
    }
    void close() { m_state = State::Off; }

    State state() const { return m_state; }
    bool active() const { return m_state == State::Pointing; }
    int channel() const { return m_channel; }
    int step() const { return m_step; }
    const WiimoteCalibration& result() const { return m_result; }

    // The remote's buttons and its newest pos, age microseconds old (negative for none). A on a fresh
    // pos takes the target's reading; B cancels. Buttons held from before open() count only once let go.
    // True when the state changed or a reading was taken.
    bool feed(uint32_t held, float posX, float posY, int64_t age)
    {
        if (m_state != State::Pointing)
            return false;
        uint32_t pressed = held & ~m_held;
        m_held = held;
        if (pressed & WiimoteButton::B) {
            m_state = State::Canceled;
            return true;
        }
        if (!(pressed & WiimoteButton::A))
            return false;
        if (age < 0 || age > WiimoteCalibrateTuning::kFreshPos) {
            ++m_missed;
            return false;
        }
        m_posX[m_step] = posX;
        m_posY[m_step] = posY;
        if (++m_step < WiimoteCalibrateTuning::kPoints)
            return true;
        m_state = wiimoteCalibrationFrom(m_posX, m_posY, m_result) ? State::Done : State::Failed;
        return true;
    }

    // A presses that found no fresh pos, for the log.
    int missed() const { return m_missed; }

private:
    State m_state { State::Off };
    int m_channel { 0 };
    int m_step { 0 };
    int m_missed { 0 };
    uint32_t m_held { 0 };
    float m_posX[WiimoteCalibrateTuning::kPoints] { };
    float m_posY[WiimoteCalibrateTuning::kPoints] { };
    WiimoteCalibration m_result;
};

// A solid rect of the screen, 0xRRGGBBAA, for the screen's quads.
struct WiimoteCalibrationRect {
    float x { 0 }, y { 0 }, width { 0 }, height { 0 };
    uint32_t color { 0 };
};

// What the screen shows on a width x height picture: the page dimmed, a cross on the target with a
// dot in its middle, and a row of four marks in the middle, lit for each reading taken. A finished
// run shows a green frame round the picture, a failed one a red frame. Fewer than most rects goes out.
inline int wiimoteCalibrationRects(const WiimoteCalibrator& run, float width, float height, WiimoteCalibrationRect* out, int most)
{
    int count = 0;
    auto add = [&](float x, float y, float w, float h, uint32_t color) {
        if (count < most)
            out[count++] = { x, y, w, h, color };
    };
    float unit = height / 720;
    add(0, 0, width, height, 0x000000a0);
    using State = WiimoteCalibrator::State;
    if (run.state() == State::Done || run.state() == State::Failed) {
        uint32_t color = run.state() == State::Done ? 0x40d040ff : 0xe04040ff;
        float t = 12 * unit;
        add(0, 0, width, t, color);
        add(0, height - t, width, t, color);
        add(0, t, t, height - 2 * t, color);
        add(width - t, t, t, height - 2 * t, color);
        return count;
    }
    if (run.state() != State::Pointing)
        return count;
    float tx, ty;
    wiimoteCalibrationTarget(run.step(), tx, ty);
    float cx = tx * width, cy = ty * height;
    float arm = 40 * unit, bar = 4 * unit, dot = 12 * unit;
    add(cx - arm, cy - bar / 2, 2 * arm, bar, 0xffffffff);
    add(cx - bar / 2, cy - arm, bar, 2 * arm, 0xffffffff);
    add(cx - dot / 2, cy - dot / 2, dot, dot, 0x30a0f0ff);
    float mark = 16 * unit, gap = 12 * unit;
    float rowWidth = WiimoteCalibrateTuning::kPoints * mark + (WiimoteCalibrateTuning::kPoints - 1) * gap;
    float left = (width - rowWidth) / 2, top = height / 2 - mark / 2;
    for (int i = 0; i < WiimoteCalibrateTuning::kPoints; ++i)
        add(left + i * (mark + gap), top, mark, mark, i < run.step() ? 0xffffffff : i == run.step() ? 0x30a0f0ff : 0x606060ff);
    return count;
}

} // namespace Present
