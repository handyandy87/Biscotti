// A stylus's speed as it lifts, from the points it went through and when, with nothing of the
// console's in it. A least-squares line through the points of the last window gives it, so one
// noisy point moves it a little rather than all the way, the way a single last delta does.
//
// Each point has two positions: the one the line goes through, and the one the still test looks at.
// GamePadTouch.h gives the line its median-only points, since the 1-euro filter's lag at the start of
// a quick flick takes a quarter off its speed, and the still test the filtered ones, since a held
// stylus's raw points never stay within stillPx.

#pragma once

#include <cmath>
#include <cstddef>

namespace Present {

// A 60 Hz frame in ms. Speeds come out per frame, the unit the stock glide's 0.94 a frame and its
// stop under 3 px a frame are in.
constexpr double kFrameMs = 1000.0 / 60;
// The stock browser's glide: speed times kGlideSlowing each frame, stopped under kGlideStop.
constexpr double kGlideSlowing = 0.94;
constexpr double kGlideStop = 3;

struct TouchSpeed {
    // GamePad pixels per 60 Hz frame, positive right and down.
    double x { 0 };
    double y { 0 };
    // How many points the fit took. Under 2 means there was nothing to fit and the speed is 0.
    int points { 0 };
    // The stylus sat still for stillMs before it lifted, so the speed is 0 whatever the fit says.
    bool still { false };
};

class TouchVelocity {
public:
    // More than a 300 ms window holds at 180 points a second.
    static constexpr int kMostPoints = 64;

    struct Settings {
        // Points older than this before the last one don't count.
        double windowMs { 30 };
        // Held within stillPx of where it lifted for this long, the speed is 0.
        double stillMs { 40 };
        double stillPx { 2 };
    };

    void reset() { m_start = m_count = 0; }

    // A point at ms, oldest first: x, y for the line and stillX, stillY for the still test. flicker
    // is when VPAD said one axis wasn't valid in it.
    void add(double ms, double x, double y, double stillX, double stillY, bool flicker)
    {
        m_points[(m_start + m_count) % kMostPoints] = { ms, x, y, stillX, stillY, flicker };
        if (m_count < kMostPoints)
            ++m_count;
        else
            m_start = (m_start + 1) % kMostPoints;
    }

    int size() const { return m_count; }

    // The speed at the last point added. A last point that flickered is left out, since the axis
    // VPAD lost was carried from the one before.
    TouchSpeed release(const Settings& settings) const
    {
        TouchSpeed speed;
        int count = m_count;
        if (count && at(count - 1).flicker)
            --count;
        if (count < 2)
            return speed;
        const Point& last = at(count - 1);

        if (last.ms - at(0).ms >= settings.stillMs) {
            bool still = true;
            for (int i = count - 1; i >= 0 && last.ms - at(i).ms <= settings.stillMs; --i) {
                if (std::hypot(at(i).stillX - last.stillX, at(i).stillY - last.stillY) > settings.stillPx) {
                    still = false;
                    break;
                }
            }
            if (still) {
                speed.still = true;
                return speed;
            }
        }

        int first = count - 1;
        while (first > 0 && last.ms - at(first - 1).ms <= settings.windowMs)
            --first;
        int n = count - first;
        if (n < 2)
            return speed;
        double meanT = 0, meanX = 0, meanY = 0;
        for (int i = first; i < count; ++i) {
            meanT += at(i).ms - last.ms;
            meanX += at(i).x;
            meanY += at(i).y;
        }
        meanT /= n;
        meanX /= n;
        meanY /= n;
        double tt = 0, tx = 0, ty = 0;
        for (int i = first; i < count; ++i) {
            double t = at(i).ms - last.ms - meanT;
            tt += t * t;
            tx += t * (at(i).x - meanX);
            ty += t * (at(i).y - meanY);
        }
        if (tt <= 0)
            return speed;
        speed.x = tx / tt * kFrameMs;
        speed.y = ty / tt * kFrameMs;
        speed.points = n;
        return speed;
    }

private:
    struct Point {
        double ms;
        double x;
        double y;
        double stillX;
        double stillY;
        bool flicker;
    };

    // The i-th oldest point held.
    const Point& at(int i) const { return m_points[(m_start + i) % kMostPoints]; }

    Point m_points[kMostPoints] { };
    int m_start { 0 };
    int m_count { 0 };
};

} // namespace Present
