// What a test app's last loop does once its run is over and it waits for HOME, and what the watch
// on that loop looks at. Only the decisions are here, on seconds the caller passes in, so the Mac
// checks run them; EndWatch.cpp runs them on the console.
//
// The loop draws black for kDrawSeconds so the last picture goes, then stops drawing and only
// sleeps between passes, so the wait makes no GX2 calls at all. HOME that the system doesn't
// answer with a release in kReleaseWait, or B, asks for the menu from the app itself, once.

#pragma once

#include <cstdint>
#include <cstdio>
#include <string>

namespace Media {

class EndOfRun {
public:
    enum class Step { Draw, Wait, AskForMenu };

    static constexpr double kDrawSeconds = 0.5;
    static constexpr double kReleaseWait = 2;
    // A pass this long after the last one means the loop was held in ProcUI, a release and an
    // acquire, so a HOME before it got its answer.
    static constexpr double kAway = 0.5;

    explicit EndOfRun(double now)
        : m_start(now)
        , m_last(now)
    {
    }

    // One pass at now. home and leave are VPAD's HOME and B, pressed since the last read.
    Step next(double now, bool home, bool leave)
    {
        if (now - m_last >= kAway)
            m_homeAt = -1;
        m_last = now;
        if (!m_asked) {
            if (leave) {
                m_asked = true;
                m_reason = "B pressed";
                return Step::AskForMenu;
            }
            if (home && m_homeAt < 0)
                m_homeAt = now;
            if (m_homeAt >= 0 && now - m_homeAt >= kReleaseWait) {
                m_asked = true;
                m_reason = "HOME pressed and no release from the system";
                return Step::AskForMenu;
            }
        }
        return now - m_start < kDrawSeconds ? Step::Draw : Step::Wait;
    }

    // Why the AskForMenu came, for its log line.
    const char* reason() const { return m_reason; }
    bool asked() const { return m_asked; }

private:
    double m_start;
    double m_last;
    double m_homeAt { -1 };
    bool m_asked { false };
    const char* m_reason { "" };
};

// The watch's side: each core's thread counts, and every look gets the loop's last pass and the
// counts. A loop or a core quiet for kQuiet gets a line, again every kRepeat while it lasts, and
// one more when everything moves again. A loop quiet for kAskAfter asks for the menu once, which
// gets the foreground back if the loop reaches ProcUI again.
//
// While the app is released to the HOME menu the loop sits in ProcUI on purpose, so a look then
// says nothing and never asks. The loop's and the cores' clocks start again at the first look
// after an acquire.
class EndLook {
public:
    static constexpr int kCores = 3;
    static constexpr double kQuiet = 2;
    static constexpr double kRepeat = 10;
    static constexpr double kAskAfter = 5;

    struct Result {
        // Empty when there's nothing to say.
        std::string line;
        bool askForMenu { false };
    };

    explicit EndLook(double now)
    {
        for (int core = 0; core < kCores; ++core)
            m_movedAt[core] = now;
    }

    // A core whose watch thread didn't start. Its count never moves, so it isn't read as quiet.
    void leaveOut(int core) { m_watched[core] = false; }

    // now; when the loop last came round and what it was about to do; each core's count; whether
    // the app is released now, and how many acquires it has had.
    Result look(double now, double lastPass, const char* where, const uint32_t counts[kCores], bool released = false,
        uint32_t acquires = 0)
    {
        Result result;
        if (released) {
            if (!m_released)
                result.line = "end watch: released, not watching till the app's back";
            m_released = true;
            m_stuckSince = -1;
            return result;
        }
        if (m_released || acquires != m_acquires) {
            m_released = false;
            m_acquires = acquires;
            m_backAt = now;
            for (int core = 0; core < kCores; ++core) {
                m_counts[core] = counts[core];
                m_movedAt[core] = now;
            }
            result.line = "end watch: acquired, watching from now";
        }
        double quietCore[kCores];
        bool coreQuiet = false;
        for (int core = 0; core < kCores; ++core) {
            if (counts[core] != m_counts[core] || !m_watched[core]) {
                m_counts[core] = counts[core];
                m_movedAt[core] = now;
            }
            quietCore[core] = now - m_movedAt[core];
            coreQuiet = coreQuiet || quietCore[core] >= kQuiet;
        }
        double loopQuiet = now - (lastPass > m_backAt ? lastPass : m_backAt);
        bool stuck = coreQuiet || loopQuiet >= kQuiet;
        if (stuck && (m_stuckSince < 0 || now - m_saidAt >= kRepeat)) {
            if (m_stuckSince < 0)
                m_stuckSince = now;
            m_saidAt = now;
            char text[192];
            snprintf(text, sizeof(text),
                "end watch: the loop last came round %.1f s ago, about to %s; cores quiet for %.1f, %.1f and %.1f s",
                loopQuiet, where, quietCore[0], quietCore[1], quietCore[2]);
            result.line = text;
        } else if (!stuck && m_stuckSince >= 0) {
            char text[96];
            snprintf(text, sizeof(text), "end watch: the loop and every core moving again after %.1f s", now - m_stuckSince);
            result.line = text;
            m_stuckSince = -1;
        }
        if (loopQuiet >= kAskAfter && !m_asked) {
            m_asked = true;
            result.askForMenu = true;
        }
        return result;
    }

private:
    uint32_t m_counts[kCores] { };
    double m_movedAt[kCores];
    bool m_watched[kCores] { true, true, true };
    bool m_released { false };
    uint32_t m_acquires { 0 };
    double m_backAt { -1 };
    double m_stuckSince { -1 };
    double m_saidAt { 0 };
    bool m_asked { false };
};

} // namespace Media
