/*
 * The `launch:` lines: where an engine app's start went. Each step of the engine's start adds its
 * time, and the engine start's end and the first page's finish say what came after. Plain C++ with
 * the clock passed in, so the Mac test checks the text.
 */

#pragma once

#include <cstddef>
#include <cstdio>
#include <cstring>

namespace Biscotti {

class LaunchBreakdown {
public:
    static constexpr size_t kMaxSteps = 24;
    // Steps under this aren't listed, but they still count toward the total.
    static constexpr double kListedMs = 5;

    void add(const char* name, double ms)
    {
        m_totalMs += ms;
        if (m_count < kMaxSteps) {
            snprintf(m_steps[m_count].name, sizeof m_steps[m_count].name, "%s", name);
            m_steps[m_count].ms = ms;
            ++m_count;
        } else
            m_otherMs += ms;
    }

    double totalMs() const { return m_totalMs; }

    // "launch: engine start took 2680 ms: ICU data 341, font file 2070, WebKit 120", the steps in order and
    // those under 5 ms left out. Whole numbers only.
    int format(char* buffer, size_t size) const
    {
        int used = snprintf(buffer, size, "launch: engine start took %u ms", static_cast<unsigned>(m_totalMs + 0.5));
        const char* separator = ": ";
        for (size_t index = 0; index < m_count && used > 0 && static_cast<size_t>(used) < size; ++index) {
            if (m_steps[index].ms < kListedMs)
                continue;
            used += snprintf(buffer + used, size - used, "%s%s %u", separator, m_steps[index].name, static_cast<unsigned>(m_steps[index].ms + 0.5));
            separator = ", ";
        }
        if (m_otherMs >= kListedMs && used > 0 && static_cast<size_t>(used) < size)
            used += snprintf(buffer + used, size - used, "%sother %u", separator, static_cast<unsigned>(m_otherMs + 0.5));
        return used;
    }

private:
    struct Step {
        char name[32];
        double ms;
    };

    Step m_steps[kMaxSteps];
    size_t m_count { 0 };
    double m_totalMs { 0 };
    double m_otherMs { 0 };
};

// The first page's line, from the clock reads at the start of the engine's start, its end and the
// page's finish: "launch: first page finished loading 1450 ms after the engine start, 4130 ms in".
inline int formatFirstPageLine(char* buffer, size_t size, double initializeBeganMs, double initializeEndedMs, double pageFinishedMs)
{
    return snprintf(buffer, size, "launch: first page finished loading %u ms after the engine start, %u ms after it began",
        static_cast<unsigned>(pageFinishedMs - initializeEndedMs + 0.5), static_cast<unsigned>(pageFinishedMs - initializeBeganMs + 0.5));
}

// Called once from the engine thread when the main frame's first load ends.
void launchFirstPageLoaded();

} // namespace Biscotti
