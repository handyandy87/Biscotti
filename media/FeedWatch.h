// How late the player's audio feed gets around to the output, for one log line a second at most and
// only when something happened. The feed wakes every 5 ms while it plays, so a pass that comes much
// later than that is time the thread didn't get, and the audio queued in AX is what carried the
// voices over it. Plain numbers, so the Mac checks it.

#pragma once

#include <cstdint>
#include <cstdio>
#include <string>

namespace Media {

class FeedWatch {
public:
    // A pass this long after the last one counts as late.
    static constexpr double kLate = 0.020;
    static constexpr double kReport = 1.0;

    // Each pass while the audio plays: the time now in seconds, the seconds queued in AX and the
    // output's underruns so far.
    void pass(double now, double queued, unsigned underruns)
    {
        if (m_last > 0) {
            double gap = now - m_last;
            if (gap > kLate) {
                ++m_late;
                if (gap > m_worst)
                    m_worst = gap;
                if (queued < m_lowest)
                    m_lowest = queued;
            }
        }
        if (m_reportAt <= 0)
            m_reportAt = now;
        m_last = now;
        // A new output counts from 0 again.
        if (underruns < m_underrunsSaid)
            m_underrunsSaid = 0;
        m_underruns = underruns;
    }

    // Not playing, so the next pass doesn't count the time since this one.
    void pause() { m_last = 0; }

    // The line for the last second, empty when nothing came late and no underrun happened.
    std::string take(double now)
    {
        if (m_reportAt <= 0 || now - m_reportAt < kReport)
            return std::string();
        unsigned underruns = m_underruns - m_underrunsSaid;
        std::string line;
        if (m_late || underruns) {
            char text[160];
            snprintf(text, sizeof(text), "feed late by %.0f ms at the worst, %u passes over %.0f ms in %.1f s, %.0f ms queued at the lowest, %u underruns",
                m_worst * 1000, m_late, kLate * 1000, now - m_reportAt, m_late ? m_lowest * 1000 : 0.0, underruns);
            line = text;
        }
        m_reportAt = now;
        m_underrunsSaid = m_underruns;
        m_late = 0;
        m_worst = 0;
        m_lowest = 1e9;
        return line;
    }

    // Since the last take(), for checks.
    unsigned late() const { return m_late; }
    double worst() const { return m_worst; }

private:
    double m_last { 0 };
    double m_reportAt { 0 };
    unsigned m_late { 0 };
    double m_worst { 0 };
    double m_lowest { 1e9 };
    unsigned m_underruns { 0 };
    unsigned m_underrunsSaid { 0 };
};

} // namespace Media
