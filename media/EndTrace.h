#pragma once

#include <cstdlib>

namespace Media {

// WEBKIT_MEDIA_END_TRACE=1: for the last kSpan seconds of a clip with a known length, the player
// logs one line every kEvery seconds with the clock, the pictures and the audio ring. Off, it
// reads one bool.
struct EndTrace {
    static constexpr double kSpan = 3;
    static constexpr double kEvery = 0.25;

    bool on { false };
    double lastAt { -1 };

    static bool fromEnvironment()
    {
        const char* value = getenv("WEBKIT_MEDIA_END_TRACE");
        return value && atoi(value) > 0;
    }

    // True when a line is due: the media time is within kSpan of the end and kEvery has passed on
    // the wall clock since the last one.
    bool due(double wall, double mediaTime, double duration)
    {
        if (!on || duration <= 0 || mediaTime < duration - kSpan)
            return false;
        if (lastAt >= 0 && wall - lastAt < kEvery)
            return false;
        lastAt = wall;
        return true;
    }

    // A new load or a seek back out of the window starts the spacing over.
    void rearm() { lastAt = -1; }
};

} // namespace Media
