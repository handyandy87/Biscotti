// When a screen comes on, one of these for the TV and one for the GamePad. A launch leaves the
// system's boot screen on each while it's off, so it stays off through frames with nothing on it
// but the clear, and comes on once a frame has something there, after that frame's swap has
// flipped. After the HOME menu the app has drawn before, so the first frame brings it back. A
// launch that draws nothing there for kMostMs gets it anyway. An app with a boot picture shows it
// at the start (picture()), which brings the screen on at once, and the frames draw the picture in
// place of the clear until one has something there. Plain C++, so the Mac tests run it.
//
// Internal.

#pragma once

#include <cstddef>
#include <cstdio>

namespace Present {

class BootHold {
public:
    static constexpr double kMostMs = 60000;

    enum class Step {
        // Still off, or already on.
        None,
        // The first frame with something on this screen.
        Content,
        // The app has drawn before, so any frame.
        Back,
        // Nothing came in kMostMs.
        TimedOut,
    };

    // A frame drew and swapped. content: anything on this screen past the clear. now in
    // milliseconds. draws is the frame's draw count, kept for the log line. Anything but None means
    // the screen comes on once this frame has flipped.
    Step drawn(bool content, double now, unsigned draws = 0)
    {
        if (m_on && m_shown)
            return Step::None;
        m_draws = draws;
        if (m_heldFrames == 0)
            m_heldFrom = now;
        ++m_heldFrames;
        Step step = Step::None;
        if (m_shown)
            step = Step::Back;
        else if (content)
            step = Step::Content;
        else if (now - m_heldFrom >= kMostMs)
            step = Step::TimedOut;
        if (step == Step::None)
            return step;
        m_on = true;
        m_shown = true;
        return step;
    }

    // The boot picture went on this screen at the start, so the screen is on before any step.
    void picture()
    {
        m_on = true;
        m_picture = true;
    }

    // The display's buffers came back, at the start or from HOME: off until the next step.
    void reset()
    {
        m_on = false;
        m_picture = false;
        m_heldFrames = 0;
    }

    bool on() const { return m_on; }
    // The boot picture is on this screen and no frame has had content yet, so frames draw it under
    // anything else.
    bool drawsPicture() const { return m_picture && !m_shown; }
    // The screen came on with the picture, so a step has no GX2 enable left to do.
    bool pictured() const { return m_picture; }
    // The frames drawn since the reset, the one that brought the screen on included.
    unsigned heldFrames() const { return m_heldFrames; }
    // How long it was held, at the frame that brought it on.
    double heldMs(double now) const { return m_heldFrames ? now - m_heldFrom : 0; }
    // The draws in the frame drawn last.
    unsigned lastDraws() const { return m_draws; }

private:
    bool m_on { false };
    bool m_picture { false };
    bool m_shown { false };
    unsigned m_heldFrames { 0 };
    double m_heldFrom { 0 };
    unsigned m_draws { 0 };
};

// The log line for a step that brought a screen on, or nothing for None. screen is "TV" or
// "GamePad". Returns the length written.
inline int releaseLine(char* out, size_t size, const char* screen, BootHold::Step step, const BootHold& hold, double now)
{
    switch (step) {
    case BootHold::Step::Content:
        return std::snprintf(out, size, "boot hold: released after %.0f ms by a frame of %u draws with content, on the %s, %u frames held",
            hold.heldMs(now), hold.lastDraws(), screen, hold.heldFrames());
    case BootHold::Step::Back:
        return std::snprintf(out, size, "boot hold: released at once on the %s, the app has drawn before", screen);
    case BootHold::Step::TimedOut:
        return std::snprintf(out, size, "boot hold: released after %.0f ms with nothing drawn, on the %s, %u frames held",
            hold.heldMs(now), screen, hold.heldFrames());
    case BootHold::Step::None:
        break;
    }
    if (size)
        out[0] = 0;
    return 0;
}

} // namespace Present
