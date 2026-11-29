// How an app's engine thread paces a pass: whether it paints and how long it sleeps. With
// BISCOTTI_IDLE_SKIP=1 a pass with no input, nothing from the page and nothing the app is waiting
// on skips the paint and sleeps up to 100 ms, and any input ends that sleep within 8 ms. Off, every
// pass paints and sleeps to its floor, as before. Plain C++ with no wut or engine includes, so the
// Mac can test it.
//
// Provisional.

#pragma once

#include <algorithm>
#include <cstdio>
#include <string>

namespace Present {

constexpr int kIdleSleepMs = 100;
constexpr int kInputSliceMs = 8;
// Passes in a row with nothing to do before the loop goes idle, so a frame the last change asked
// for has been drawn.
constexpr int kQuietPasses = 3;
// The shortest gap between two mode lines in the log; flips in between are counted in the next.
constexpr double kModeLogGapMs = 2000;

// What one pass found, after it ran its input and the engine's iterate.
struct LoopPass {
    // The pass handled GamePad or remote events.
    bool input { false };
    // Biscotti::View::wantsFrame().
    bool pageWantsFrame { false };
    // The app has something that needs the pass to keep running: a focused text field, a finger
    // or glide moving the page, a video, chat arriving.
    bool appBusy { false };
    // Milliseconds until the engine's next timer, or -1 when the engine can't say.
    int timerMs { -1 };
    // How long the pass takes at least.
    int floorMs { 33 };
};

struct LoopPlan {
    bool paint { true };
    int sleepMs { 33 };
};

// What keeps the loop at its floor, or an empty string when nothing does.
inline const char* wakeReason(const LoopPass& pass)
{
    if (pass.input)
        return "input";
    if (pass.pageWantsFrame)
        return "page";
    if (pass.appBusy)
        return "app";
    if (pass.timerMs >= 0 && pass.timerMs <= pass.floorMs)
        return "timer";
    return "";
}

// Whether to paint and how long to sleep, given quiet, the passes before this one that had nothing
// to do. An idle pass sleeps until the engine's next timer when that's sooner than 100 ms, never
// less than the floor.
inline LoopPlan planPass(const LoopPass& pass, int quiet)
{
    if (*wakeReason(pass) || quiet < kQuietPasses)
        return { true, pass.floorMs };
    int sleep = kIdleSleepMs;
    if (pass.timerMs >= 0)
        sleep = std::min(sleep, pass.timerMs);
    return { false, std::max(sleep, pass.floorMs) };
}

// What is left of a pass's sleep after the pass took spent ms: at least 1.
inline int sleepLeft(int sleepMs, double spentMs)
{
    return spentMs < sleepMs - 1 ? sleepMs - static_cast<int>(spentMs) : 1;
}

// Sleeps ms in slices of kInputSliceMs, and stops at the first slice boundary where pending() is
// true. sleepFor(n) sleeps n ms.
template <class Pending, class Sleep>
inline void sleepUntilInput(int ms, Pending pending, Sleep sleepFor)
{
    while (ms > 0 && !pending()) {
        int slice = std::min(ms, kInputSliceMs);
        sleepFor(slice);
        ms -= slice;
    }
}

// planPass with the quiet count kept, off unless enabled, and a log line each time the mode flips.
class LoopPacer {
public:
    explicit LoopPacer(bool enabled)
        : m_enabled(enabled)
    {
    }

    bool enabled() const { return m_enabled; }

    // Call once a pass at nowMs. When the mode flipped, takeLine() has the line for the log.
    LoopPlan next(const LoopPass& pass, double nowMs)
    {
        if (!m_enabled)
            return { true, pass.floorMs };
        LoopPlan plan = planPass(pass, m_quiet);
        const char* reason = wakeReason(pass);
        if (*reason || m_quiet < kQuietPasses)
            m_quiet = *reason ? 0 : m_quiet + 1;
        if (!plan.paint && !m_idle) {
            m_idle = true;
            m_skipped = 0;
            flip(nowMs, "idle: no paint, sleeping up to " + std::to_string(kIdleSleepMs) + " ms");
        } else if (plan.paint && m_idle) {
            m_idle = false;
            flip(nowMs, "awake after " + std::to_string(m_skipped) + " idle passes, " + reason);
        }
        if (m_idle)
            ++m_skipped;
        return plan;
    }

    // The line for the log if the last next() flipped the mode and the log gap allows one, else
    // an empty string.
    std::string takeLine()
    {
        std::string line;
        line.swap(m_line);
        return line;
    }

private:
    void flip(double nowMs, const std::string& what)
    {
        if (m_logged && nowMs - m_loggedAt < kModeLogGapMs) {
            ++m_unlogged;
            return;
        }
        m_line = "loop: " + what;
        if (m_unlogged) {
            m_line += " (" + std::to_string(m_unlogged) + " flips since the last line)";
            m_unlogged = 0;
        }
        m_logged = true;
        m_loggedAt = nowMs;
    }

    bool m_enabled;
    bool m_idle { false };
    bool m_logged { false };
    int m_quiet { 0 };
    int m_skipped { 0 };
    int m_unlogged { 0 };
    double m_loggedAt { 0 };
    std::string m_line;
};

} // namespace Present
