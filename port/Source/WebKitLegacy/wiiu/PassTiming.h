// How long the engine thread's passes run and how long it's away between them, over a window.
// A pass is one Biscotti::iterate(): the timers due, the tasks queued, so the scripts, layout and
// the network's callbacks all run inside it, and a load waits for the pass it needs. The gap is
// the app's own loop between two passes. Plain C++ with the clock handed in, so the Mac can test
// it.
//
// Provisional.

#pragma once

#include <algorithm>

namespace Biscotti {

class PassTiming {
public:
    struct Report {
        double spanMs { 0 };
        unsigned passes { 0 };
        double busyMs { 0 };
        double longestPassMs { 0 };
        double longestGapMs { 0 };
        unsigned over250 { 0 };
        unsigned overSecond { 0 };
    };

    // The engine thread, just before and just after a pass. Times are in milliseconds from any
    // fixed point.
    void begin(double nowMs)
    {
        if (!m_started) {
            m_started = true;
            m_windowStart = nowMs;
        } else if (m_lastEnd >= 0)
            m_report.longestGapMs = std::max(m_report.longestGapMs, nowMs - m_lastEnd);
        m_passStart = nowMs;
    }

    void end(double nowMs)
    {
        double length = nowMs - m_passStart;
        ++m_report.passes;
        m_report.busyMs += length;
        m_report.longestPassMs = std::max(m_report.longestPassMs, length);
        if (length >= 250)
            ++m_report.over250;
        if (length >= 1000)
            ++m_report.overSecond;
        m_lastEnd = nowMs;
    }

    // True with the window's numbers once periodMs has gone by since it began, and a new window
    // starts. The gap across the window's edge counts in the next one.
    bool take(double nowMs, double periodMs, Report& out)
    {
        if (!m_started || nowMs - m_windowStart < periodMs)
            return false;
        out = m_report;
        out.spanMs = nowMs - m_windowStart;
        m_report = Report();
        m_windowStart = nowMs;
        return true;
    }

private:
    bool m_started { false };
    double m_windowStart { 0 };
    double m_passStart { 0 };
    double m_lastEnd { -1 };
    Report m_report;
};

} // namespace Biscotti
