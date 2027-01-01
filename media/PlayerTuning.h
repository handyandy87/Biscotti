#pragma once

#include <cstddef>

namespace Media {
namespace PlayerTuning {

// How far ahead of what's playing the stream or the file gets fetched: five of a live stream's 2 s
// segments, or about one of a VOD's 10 s ones. Pushed samples go by Options::pushAhead instead.
constexpr double kMaxAhead = 10;
// Media ahead of the clock that playing needs before it starts, and before it starts again after
// running out.
constexpr double kStartAhead = 1;
// A segment whose earliest sample is this far from where the last one ended gets moved to follow on.
constexpr double kJump = 1;
// Video this far behind the clock skips to its next keyframe.
constexpr double kBehind = 1;
// A picture that comes out of the decoder this far behind the clock, three frames at 60 Hz, has the
// next unit nothing refers to left out, with at least kCatchUpGap units decoded between two left out.
constexpr double kCatchUp = 0.05;
constexpr unsigned kCatchUpGap = 2;
// A picture this far behind the clock, with no free texture to decode into, gets its texture back
// even though the screen never showed it, since the screen may not be drawing video at all.
constexpr double kStale = 0.25;
// How far the clock runs on past the audio thread's last reading of AX.
constexpr double kClockSlack = 0.05;
// Half a frame at 60 Hz, as Picker has it: pictures from before this much ahead of where a session
// starts playing never go up.
constexpr double kPictureLead = 0.008;
// A gap or overlap in the audio's times smaller than this is left alone, and a gap longer than the
// longest plays straight on with no silence.
constexpr double kAudioSlack = 0.002;
constexpr double kAudioLongestGap = 1.5;
// Fail the load after this many audio units give no sound before the clock starts, about 2 s of AAC.
constexpr unsigned kSilentUnits = 100;
// While playing, less audio than this queued in AX with nothing more to give it is running out.
constexpr double kAudioLow = 0.05;
// While playing, audio queued in AX that hasn't moved on for this long has stopped, and the output
// starts again on fresh voices.
constexpr double kAudioStuck = 0.5;
// Restarts in a row with the audio never moving between them, after which it plays on without sound
// till the next seek or load, the clock on the system's time.
constexpr unsigned kAudioStuckRestarts = 3;
// Sessions that start closer than kSeekBurst apart, as a scrub's seeks do, are a burst, and the
// audio output waits for one to last kSeekSettle before it opens again.
constexpr double kSeekBurst = 0.25;
constexpr double kSeekSettle = 0.15;
// The longest the audio feed waits between passes with nobody handing it data, in milliseconds,
// while playing and while not. Data arriving and the ring having room end a wait early.
constexpr unsigned kFeedBackstop = 5;
constexpr unsigned kFeedBackstopIdle = 20;
// How often the stats line is logged, in seconds.
constexpr double kStatsSeconds = 10;

} // namespace PlayerTuning
} // namespace Media
