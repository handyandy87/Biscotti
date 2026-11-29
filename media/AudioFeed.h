#pragma once

#include "PlayerTuning.h"

#include <algorithm>
#include <cmath>
#include <cstddef>
#include <cstdint>
#include <cstdio>
#include <cstdlib>

namespace Media {
namespace AudioFeed {

// A voice that stops moving while it plays holds the clock and the pictures still, with audio
// queued, which no stall catches. look() is called every pass with what the output has played to,
// and says Restart once it has sat still for kAudioStuck while watching was on, and GiveUp instead
// after kAudioStuckRestarts restarts in a row with no move between them, after which it says Wait
// till rearm().
struct StuckWatch {
    enum class Act { Wait, Restart, GiveUp };

    uint64_t last { 0 };
    double movedAt { 0 };
    unsigned restarts { 0 };
    bool gaveUp { false };

    Act look(bool watching, uint64_t played, double time)
    {
        if (gaveUp)
            return Act::Wait;
        if (!watching || played != last) {
            if (watching)
                restarts = 0;
            last = played;
            movedAt = time;
            return Act::Wait;
        }
        if (time - movedAt < PlayerTuning::kAudioStuck)
            return Act::Wait;
        if (restarts >= PlayerTuning::kAudioStuckRestarts) {
            gaveUp = true;
            return Act::GiveUp;
        }
        ++restarts;
        return Act::Restart;
    }

    // After the output started again, from 0, the wait starts over.
    void restart(double time)
    {
        movedAt = time;
        last = 0;
    }

    // A new session, a seek or a load, gets restarts again.
    void rearm(double time)
    {
        restarts = 0;
        gaveUp = false;
        last = 0;
        movedAt = time;
    }
};

// Each seek starts a session, and each session opened the voices again, so a scrub's burst of
// seeks took and freed them every few milliseconds. changed() is told when a session starts, and
// mayOpen() holds the output shut while sessions come closer than kSeekBurst apart, till the
// latest has lasted kSeekSettle. A lone seek opens at once.
struct OpenSettle {
    double changedAt { -1 };
    bool burst { false };

    void changed(double time)
    {
        burst = changedAt >= 0 && time - changedAt < PlayerTuning::kSeekBurst;
        changedAt = time;
    }

    bool mayOpen(double time) const { return !burst || time - changedAt >= PlayerTuning::kSeekSettle; }
};

// How long the feed waits before its next pass, in milliseconds, and whether that was for room in the
// ring. Playing with frames in hand that the ring has no room for yet, it waits till the voices will
// have played that many, at least a millisecond. Otherwise, or when that would be longer, it waits
// the backstop. Whoever hands the feed data notifies it, which ends any wait.
struct Wait {
    unsigned ms { 0 };
    bool forRoom { false };
};

inline Wait waitFor(bool playing, size_t pending, size_t space, uint32_t rate, unsigned backstop, unsigned idleBackstop)
{
    if (!playing)
        return { idleBackstop, false };
    if (!pending || pending <= space || !rate)
        return { backstop, false };
    auto room = static_cast<unsigned>(std::min<uint64_t>(((pending - space) * 1000ull + rate - 1) / rate, backstop));
    return { std::max(room, 1u), room < backstop };
}

// AUDIO_FEED_BACKSTOP=<ms>, the playing backstop, for trying another on the console without a build.
inline unsigned backstopFromEnvironment()
{
    const char* value = getenv("AUDIO_FEED_BACKSTOP");
    int ms = value ? atoi(value) : 0;
    return ms >= 1 ? static_cast<unsigned>(ms) : PlayerTuning::kFeedBackstop;
}

// What each wait ended on, for one line every stats pass: how many waits, how many ended early by a
// notify, how many were for room in the ring.
struct WaitCount {
    unsigned waits { 0 };
    unsigned notified { 0 };
    unsigned forRoom { 0 };

    void ended(const Wait& wait, bool timedOut)
    {
        ++waits;
        notified += !timedOut;
        forRoom += wait.forRoom;
    }

    bool take(char* line, size_t size)
    {
        if (!waits)
            return false;
        snprintf(line, size, "feed passes: %u waits, %u ended by data or a state change, %u for room in the ring", waits, notified, forRoom);
        *this = WaitCount();
        return true;
    }
};

// Where a frame's first sample falls against where the next one written goes, in frames: a gap
// past kAudioSlack and up to kAudioLongestGap gets that many frames of silence, and an overlap
// past kAudioSlack has its first frames cut.
inline bool fillsGap(int64_t gap, uint32_t rate)
{
    return gap > std::llround(PlayerTuning::kAudioSlack * rate) && gap <= std::llround(PlayerTuning::kAudioLongestGap * rate);
}

inline size_t cutFrames(int64_t gap, uint32_t rate, size_t frames)
{
    return gap < -std::llround(PlayerTuning::kAudioSlack * rate) ? static_cast<size_t>(std::min<int64_t>(-gap, static_cast<int64_t>(frames))) : 0;
}

// The same in seconds, for a player that places frames by time.
inline bool fillsGap(double early)
{
    return early > PlayerTuning::kAudioSlack && early <= PlayerTuning::kAudioLongestGap;
}

inline size_t cutFrames(double early, uint32_t rate, size_t frames)
{
    return early < -PlayerTuning::kAudioSlack ? static_cast<size_t>(std::min<int64_t>(std::llround(-early * rate), static_cast<int64_t>(frames))) : 0;
}

} // namespace AudioFeed
} // namespace Media
