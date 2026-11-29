// The rules under Biscotti::Audio that need no AX: what a route does to the mix, how much a pull is
// asked for, how far a sound has been fed and when it's done. Pure logic, so the Mac checks run it.
//
// Internal.

#pragma once

#include "BiscottiAudio.h"

#include <algorithm>
#include <cstddef>
#include <cstdint>

namespace Biscotti::AudioModel {

// A pull gets asked for this many frames at most a call, so its buffer stays small.
constexpr size_t kPullFrames = 2048;

// The TV's and the GamePad's gain for a route, 0 leaving that screen out.
struct RouteGains {
    float tv { 1 };
    float gamePad { 1 };
};

inline RouteGains routeGains(AudioRoute route)
{
    switch (route) {
    case AudioRoute::TV:
        return { 1, 0 };
    case AudioRoute::GamePad:
        return { 0, 1 };
    case AudioRoute::Both:
        break;
    }
    return { 1, 1 };
}

inline float clampVolume(float volume)
{
    // NaN goes to 0 too.
    return volume >= 0 ? std::min(volume, 1.0f) : 0.0f;
}

// What one call to a pull is asked for with space frames free.
inline size_t pullAsk(size_t space)
{
    return std::min(space, kPullFrames);
}

// What a pull's answer counts as: never more than it was asked for.
inline size_t pullTaken(size_t asked, size_t answered)
{
    return std::min(asked, answered);
}

// How far a sound has been written to its stream.
struct SoundCursor {
    uint32_t frames { 0 };
    uint32_t at { 0 };

    // Frames to write next with space free.
    size_t next(size_t space) const { return std::min<size_t>(space, frames - at); }
    void advance(size_t written) { at = static_cast<uint32_t>(std::min<size_t>(frames, at + written)); }
    bool fed() const { return at >= frames; }
    // Every frame written and none left to play, so the stream can close.
    bool done(size_t queued) const { return fed() && queued == 0; }
};

// Which of count sounds playing goes when one more starts: none (count) under the most, and the
// oldest, the first, at it.
inline size_t soundToCut(size_t count, size_t most)
{
    return count >= most ? 0 : count;
}

} // namespace Biscotti::AudioModel
