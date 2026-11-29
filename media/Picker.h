// Which decoded picture a player shows at each vsync: the latest one whose time has come, by a
// clock that follows the audio clock smoothly, with a lockout after each drop and each repeat.
//
// The audio clock moves in AX's steps and gets read a few milliseconds late at times. Where the
// TV's rate and the stream's part, 60 fps on a 59.94 Hz TV, a picture's time drifts across a
// vsync about once every 17 s, and a clock that jitters puts it on one vsync and then the next,
// dropping and repeating for seconds. The smoothing takes most of the jitter out. The lockout
// takes the rest: for two seconds after a drop, the next picture goes up in place of a repeat when
// it's within 4 ms of due, and for two seconds after a repeat, only one picture goes up in place of
// a drop. The drift carries the pictures clear of the vsync by then.

#pragma once

#include <cmath>
#include <cstddef>

namespace Media {

class Picker {
public:
    // At a vsync. timeAt(i) is the time of the i-th of count pictures decoded and waiting, earliest
    // first. clock is the audio clock's reading and running whether it's moving, shown whether a
    // picture is up already, and now the wall clock, all in seconds. rate is the playbackRate the
    // clock moves at, which the half frame of lead and the smoothing go by. Returns how many of the
    // waiting pictures to take: the last one taken goes up and any before it get dropped, and none
    // leaves the picture that's up where it is.
    template<typename TimeAt>
    size_t pick(size_t count, const TimeAt& timeAt, double clock, bool running, bool shown, double now, double rate = 1)
    {
        double smooth = follow(clock, running, now, rate);
        double lead = kLead * rate;
        size_t due = 0;
        while (due < count && timeAt(due) <= smooth + lead)
            ++due;
        if (!shown)
            return due ? due : (count ? 1 : 0);
        if (!running)
            return due;
        if (!due && count && now - m_lastDrop < kLockout && timeAt(0) <= smooth + lead + kSlack * rate)
            due = 1;
        else if (due > 1 && now - m_lastRepeat < kLockout)
            due = 1;
        if (due > 1)
            m_lastDrop = now;
        else if (!due && count)
            m_lastRepeat = now;
        return due;
    }

private:
    // Half a frame at 60 Hz: a picture this close to its time goes up now, since this vsync is
    // nearer to it than the next.
    static constexpr double kLead = 0.008;
    // The smoothed clock takes this much of its difference from the audio clock at each vsync, and
    // a difference bigger than kSnap, a seek or a stall, all at once.
    static constexpr double kFollow = 0.05;
    static constexpr double kSnap = 0.1;
    static constexpr double kLockout = 2;
    static constexpr double kSlack = 0.004;

    double follow(double clock, bool running, double now, double rate)
    {
        if (!m_valid || !running) {
            m_clock = clock;
            m_stamp = now;
            m_valid = running;
            return clock;
        }
        double predicted = m_clock + (now - m_stamp) * rate;
        double error = clock - predicted;
        m_clock = std::fabs(error) > kSnap ? clock : predicted + error * kFollow;
        m_stamp = now;
        return m_clock;
    }

    double m_clock { 0 };
    double m_stamp { 0 };
    bool m_valid { false };
    double m_lastDrop { -1e9 };
    double m_lastRepeat { -1e9 };
};

} // namespace Media
