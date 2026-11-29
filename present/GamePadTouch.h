// What the GamePad's touch panel says, sample by sample, made into the points a page or a gesture
// takes, with nothing of the console's in it:
//
// - An axis VPAD marks invalid takes the last valid value of that axis in this touch, and a sample
//   with both axes invalid is dropped.
// - The first sample after touch-down is dropped when it's farther than settlePx from both of the
//   next two, which is a resistive panel's contact settling. Down waits for those two samples.
// - Points are clamped to the 854x480 screen.
// - A 3-sample median takes out single-sample spikes, or a spike gate does, then a 1-euro filter
//   takes out the shake of a held stylus while letting a fast one through with little lag.
// - A lift carries the stylus's speed from TouchVelocity: a line through the median's points, and 0
//   when the filtered point sat still before the lift.
//
// Every touched sample also goes in a ring of the last kRingSize, raw and filtered with its time,
// for code that wants every point rather than the events.

#pragma once

#include "TouchVelocity.h"

#include <algorithm>
#include <cmath>
#include <cstdint>
#include <cstdlib>
#include <cstring>
#include <vector>

namespace Present {

constexpr int kTouchWidth = 854;
constexpr int kTouchHeight = 480;

// VPADTouchData's validity bits.
constexpr uint16_t kTouchInvalidX = 1;
constexpr uint16_t kTouchInvalidY = 2;

// One sample as VPAD calibrated it to 854x480, at its own time. stamp goes through untouched, for
// the caller's own clock.
struct TouchRaw {
    double ms { 0 };
    int64_t stamp { 0 };
    bool touched { false };
    uint16_t validity { 0 };
    int x { 0 };
    int y { 0 };
};

// A touched sample in the ring.
struct TouchPoint {
    // Counts up by one for every touched sample, so a reader can tell which it has seen.
    uint32_t serial { 0 };
    double ms { 0 };
    int64_t stamp { 0 };
    int rawX { 0 };
    int rawY { 0 };
    uint16_t validity { 0 };
    // Dropped for both axes invalid, an invalid axis with nothing valid before it, settling, or the
    // spike gate holding it.
    bool dropped { false };
    // Set once the sample has been through the filter, which for the first few of a touch is when
    // the settle check has decided on them.
    bool filtered { false };
    double x { 0 };
    double y { 0 };
};

struct TouchOut {
    enum class Kind {
        Down,
        Move,
        Up,
    };
    Kind kind { Kind::Down };
    double ms { 0 };
    int64_t stamp { 0 };
    double x { 0 };
    double y { 0 };
    // For Up only.
    TouchSpeed speed;
};

// Casiez, Roussel and Vogel's 1-euro filter on one axis: a low-pass whose cutoff rises with speed.
class OneEuroFilter {
public:
    void reset() { m_started = false; }

    double step(double value, double dtMs, double minCutoff, double beta, double dCutoff)
    {
        if (!m_started) {
            m_started = true;
            m_value = value;
            m_speed = 0;
            return value;
        }
        double dt = std::max(dtMs, 0.1) / 1000;
        m_speed += alpha(dCutoff, dt) * ((value - m_value) / dt - m_speed);
        m_value += alpha(minCutoff + beta * std::fabs(m_speed), dt) * (value - m_value);
        return m_value;
    }

private:
    static double alpha(double cutoff, double dt)
    {
        double tau = 1 / (2 * 3.14159265358979323846 * cutoff);
        return 1 / (1 + tau / dt);
    }

    bool m_started { false };
    double m_value { 0 };
    double m_speed { 0 };
};

struct TouchSettings {
    bool settle { true };
    double settlePx { 30 };
    // The median (or the gate) and the 1-euro filter both.
    bool filter { true };
    // GAMEPAD_MEDIAN: the 3-sample median takes out spikes. Off, the spike gate does.
    bool median { true };
    // GAMEPAD_GATE_PX: a sample this far from the last one the gate kept is held for a slot.
    double gatePx { 40 };
    // In Hz, and per GamePad pixel a second.
    double minCutoff { 1.5 };
    double beta { 0.04 };
    double dCutoff { 1 };
    TouchVelocity::Settings velocity;

    // The defaults with env.txt's GAMEPAD_ switches over them.
    static TouchSettings fromEnvironment()
    {
        TouchSettings settings;
        settings.settle = notOff(getenv("GAMEPAD_SETTLE"));
        settings.filter = notOff(getenv("GAMEPAD_FILTER"));
        settings.median = notOff(getenv("GAMEPAD_MEDIAN"));
        settings.gatePx = number(getenv("GAMEPAD_GATE_PX"), settings.gatePx, false);
        settings.minCutoff = number(getenv("GAMEPAD_FILTER_MINCUTOFF"), settings.minCutoff, false);
        settings.beta = number(getenv("GAMEPAD_FILTER_BETA"), settings.beta, true);
        settings.velocity.windowMs = number(getenv("GAMEPAD_VELOCITY_MS"), settings.velocity.windowMs, false);
        return settings;
    }

    // On unless it's 0.
    static bool notOff(const char* value) { return !value || strcmp(value, "0"); }

    // value as a number over 0, or 0 too with zero, else fallback.
    static double number(const char* value, double fallback, bool zero)
    {
        if (!value || !*value)
            return fallback;
        char* end = nullptr;
        double read = strtod(value, &end);
        if (*end || !(read > 0 || (zero && read == 0)))
            return fallback;
        return read;
    }
};

class TouchTrack {
public:
    static constexpr int kRingSize = 32;

    void setSettings(const TouchSettings& settings) { m_settings = settings; }
    const TouchSettings& settings() const { return m_settings; }

    // One sample, oldest first. What it makes goes on the end of out: nothing, a Down, Moves, or an
    // Up with the speed.
    void feed(const TouchRaw& raw, std::vector<TouchOut>& out)
    {
        if (!raw.touched) {
            if (!m_active)
                return;
            for (int i = 0; i < m_pending; ++i)
                filter(m_pendingSerials[i], out);
            if (m_down) {
                TouchOut up { TouchOut::Kind::Up, raw.ms, raw.stamp, m_x, m_y, { } };
                up.speed = m_velocity.release(m_settings.velocity);
                out.push_back(up);
            }
            restart();
            return;
        }

        TouchPoint& point = m_ring[++m_serial % kRingSize];
        point = { };
        point.serial = m_serial;
        point.ms = raw.ms;
        point.stamp = raw.stamp;
        point.rawX = raw.x;
        point.rawY = raw.y;
        point.validity = raw.validity;
        m_active = true;
        bool validX = !(raw.validity & kTouchInvalidX);
        bool validY = !(raw.validity & kTouchInvalidY);
        if ((!validX && !validY) || (!validX && !m_haveX) || (!validY && !m_haveY)) {
            point.dropped = true;
            return;
        }
        if (validX) {
            m_lastX = std::clamp(raw.x, 0, kTouchWidth - 1);
            m_haveX = true;
        }
        if (validY) {
            m_lastY = std::clamp(raw.y, 0, kTouchHeight - 1);
            m_haveY = true;
        }
        point.x = m_lastX;
        point.y = m_lastY;

        if (!m_down && m_settings.settle && !m_settled) {
            m_pendingSerials[m_pending++] = m_serial;
            if (m_pending < 3)
                return;
            m_settled = true;
            TouchPoint& first = pointAt(m_pendingSerials[0]);
            if (distance(first, pointAt(m_pendingSerials[1])) > m_settings.settlePx
                && distance(first, pointAt(m_pendingSerials[2])) > m_settings.settlePx)
                first.dropped = true;
            // The median starts full with the three, so the touch's first point is their median
            // and not the first sample, which the filter would otherwise hold on to for 100 ms.
            for (int i = 0; i < 3; ++i) {
                TouchPoint& kept = pointAt(m_pendingSerials[first.dropped && !i ? 1 : i]);
                m_medianX[i] = kept.x;
                m_medianY[i] = kept.y;
            }
            m_median = first.dropped ? 4 : 3;
            for (int i = 0; i < m_pending; ++i)
                filter(m_pendingSerials[i], out);
            m_pending = 0;
            return;
        }
        filter(m_serial, out);
    }

    // The touch is taken away, by the keyboard: it ends where it is, with no speed.
    void cancel(double ms, int64_t stamp, std::vector<TouchOut>& out)
    {
        if (m_down)
            out.push_back({ TouchOut::Kind::Up, ms, stamp, m_x, m_y, { } });
        restart();
    }

    bool down() const { return m_down; }

    // The last touched sample's serial, 0 before the first.
    uint32_t serial() const { return m_serial; }

    // Up to most of the ring's samples, oldest first, into out. How many it gave.
    int recent(TouchPoint* out, int most) const
    {
        int count = static_cast<int>(std::min<uint32_t>(m_serial, kRingSize));
        count = std::min(count, most);
        for (int i = 0; i < count; ++i)
            out[i] = m_ring[(m_serial - count + 1 + i) % kRingSize];
        return count;
    }

private:
    static double distance(const TouchPoint& a, const TouchPoint& b) { return std::hypot(a.x - b.x, a.y - b.y); }

    TouchPoint& pointAt(uint32_t serial) { return m_ring[serial % kRingSize]; }

    void filter(uint32_t serial, std::vector<TouchOut>& out)
    {
        TouchPoint& point = pointAt(serial);
        if (point.dropped)
            return;
        if (m_settings.filter && !m_settings.median && gateHolds(point.x, point.y)) {
            point.dropped = true;
            return;
        }
        // fitX, fitY is the point the lift speed's line goes through: the median's, whichever of the
        // median and the gate is out in front. medianX, medianY is what the filter takes.
        double fitX = point.x;
        double fitY = point.y;
        double medianX = fitX;
        double medianY = fitY;
        double x = medianX;
        double y = medianY;
        // The fit takes a touch's first two as they came, seeded median or not.
        bool first = !m_count;
        bool early = m_count++ < 2;
        double inX = medianX;
        double inY = medianY;
        if (m_settings.filter) {
            m_medianX[m_median % 3] = fitX;
            m_medianY[m_median % 3] = fitY;
            if (++m_median >= 3) {
                fitX = median(m_medianX);
                fitY = median(m_medianY);
            }
            // The gate starts the filter from the median of the settle's three as well.
            if (m_settings.median || (first && m_median >= 3)) {
                medianX = fitX;
                medianY = fitY;
            }
            double dt = m_down ? point.ms - m_lastMs : 0;
            x = m_filterX.step(medianX, dt, m_settings.minCutoff, m_settings.beta, m_settings.dCutoff);
            y = m_filterY.step(medianY, dt, m_settings.minCutoff, m_settings.beta, m_settings.dCutoff);
        }
        point.filtered = true;
        point.x = x;
        point.y = y;
        m_velocity.add(point.ms, early ? inX : fitX, early ? inY : fitY, x, y, point.validity != 0);
        out.push_back({ m_down ? TouchOut::Kind::Move : TouchOut::Kind::Down, point.ms, point.stamp, x, y, { } });
        m_down = true;
        m_x = x;
        m_y = y;
        m_lastMs = point.ms;
    }

    // A sample farther than gatePx from the last one kept is held: it doesn't go on, and the next
    // sample says whether it was a spike. Near the held one, the stylus really did jump and the
    // sample goes through. Near the kept one, the held one was a spike and is gone. Two holds in a
    // row are the most, so a stylus that really moves that fast is let through. The idea comes
    // from tslib's variance filter: a jump isn't trusted until the next sample agrees.
    bool gateHolds(double x, double y)
    {
        if (m_gateKept) {
            bool agrees = m_gateHeld && std::hypot(x - m_heldX, y - m_heldY) <= m_settings.gatePx;
            bool near = std::hypot(x - m_keptX, y - m_keptY) <= m_settings.gatePx;
            m_gateHeld = false;
            if (!agrees && !near && m_gateRun < 2) {
                m_heldX = x;
                m_heldY = y;
                m_gateHeld = true;
                ++m_gateRun;
                return true;
            }
        }
        m_gateKept = true;
        m_gateRun = 0;
        m_keptX = x;
        m_keptY = y;
        return false;
    }

    static double median(const double* v)
    {
        return std::max(std::min(v[0], v[1]), std::min(std::max(v[0], v[1]), v[2]));
    }

    void restart()
    {
        m_active = m_down = m_settled = m_haveX = m_haveY = false;
        m_pending = m_median = m_count = 0;
        m_gateKept = m_gateHeld = false;
        m_gateRun = 0;
        m_filterX.reset();
        m_filterY.reset();
        m_velocity.reset();
    }

    TouchSettings m_settings;
    TouchPoint m_ring[kRingSize];
    uint32_t m_serial { 0 };
    // A touched sample has come since the last lift.
    bool m_active { false };
    // The Down has gone out.
    bool m_down { false };
    // The settle check is done for this touch.
    bool m_settled { false };
    uint32_t m_pendingSerials[3] { };
    int m_pending { 0 };
    bool m_haveX { false };
    bool m_haveY { false };
    int m_lastX { 0 };
    int m_lastY { 0 };
    double m_medianX[3] { };
    double m_medianY[3] { };
    int m_median { 0 };
    // The spike gate: the last point it kept, and the one it's holding.
    bool m_gateKept { false };
    bool m_gateHeld { false };
    int m_gateRun { 0 };
    double m_keptX { 0 };
    double m_keptY { 0 };
    double m_heldX { 0 };
    double m_heldY { 0 };
    // Samples of this touch through the filter.
    int m_count { 0 };
    OneEuroFilter m_filterX;
    OneEuroFilter m_filterY;
    TouchVelocity m_velocity;
    double m_x { 0 };
    double m_y { 0 };
    double m_lastMs { 0 };
};

} // namespace Present
