// How a one-shot sound ends in UiSoundBank: zeroed frames after its last one, a short fade into them, and
// which voice takes the next sound. Plain numbers, so the Mac checks it.
//
// Internal.

#pragma once

#include <algorithm>
#include <cstddef>
#include <cstdint>
#include <cstdio>
#include <string>

namespace Present::SoundTail {

// Frames of zeros after each sound. AX's sample rate conversion reads a few frames past the end offset.
constexpr uint32_t kPadFrames = 64;
// Each sound's samples start on a 64-byte line, so its block is a multiple of 32 frames.
constexpr uint32_t kLineFrames = 32;
// The fade into silence on the last frames, in milliseconds.
constexpr double kFadeMilliseconds = 4;

// The frames a sound takes in the block, its own and the zeros after, to the next line.
constexpr size_t blockFrames(size_t frames, bool pad)
{
    return (frames + (pad ? kPadFrames : 0) + kLineFrames - 1) / kLineFrames * kLineFrames;
}

// How many of the last frames fade. At most half the sound, so a short one keeps its front.
inline uint32_t fadeFrames(uint32_t frames, uint32_t rate)
{
    uint32_t wanted = static_cast<uint32_t>(rate * kFadeMilliseconds / 1000.0 + 0.5);
    return std::min(wanted, frames / 2);
}

// Ramps the last frames down to zero, the final one included.
inline void fadeOut(int16_t* samples, uint32_t frames, uint32_t rate)
{
    uint32_t fade = fadeFrames(frames, rate);
    for (uint32_t i = 0; i < fade; ++i) {
        // frames - fade + i runs from the first faded frame to the last, gain from just under 1 to 0.
        int64_t gain = fade - 1 - i;
        int16_t& sample = samples[frames - fade + i];
        sample = static_cast<int16_t>(sample * gain / fade);
    }
}

// Where a looping sound repeats: from frame start to frame end, both inside the sound's own frames, so
// the zeros after it and a fade on its last frames are never in the loop. A sound that was faded
// (faded) loops to the frame before the fade. tail is the zero frames after the sound in its block.
struct LoopRegion {
    uint32_t start { 0 };
    uint32_t end { 0 };
    uint32_t frames { 0 };
    uint32_t tail { 0 };
};

inline LoopRegion loopRegion(uint32_t frames, uint32_t rate, double fromMs, bool pad, bool faded)
{
    LoopRegion region;
    region.frames = frames;
    region.tail = static_cast<uint32_t>(blockFrames(frames, pad)) - frames;
    uint32_t fade = faded ? fadeFrames(frames, rate) : 0;
    region.end = frames > fade ? frames - 1 - fade : 0;
    region.start = std::min<uint32_t>(region.end, static_cast<uint32_t>(rate * fromMs / 1000 + 0.5));
    return region;
}

// The line logged when a loop starts, so a run shows where the voice repeats.
inline std::string loopLine(const char* name, unsigned voice, const LoopRegion& region)
{
    char line[160];
    snprintf(line, sizeof(line), "sound loop: %s voice %u start %u end %u of %u samples, tail %u", name, voice, region.start, region.end,
        region.frames, region.tail);
    return line;
}

// The voice for the next sound: the first idle one after the one that's next in turn, so a sound still
// playing is only cut off when every voice is busy, and then it's the one that's next in turn.
inline unsigned pickVoice(const bool* running, unsigned count, unsigned next)
{
    for (unsigned step = 0; step < count; ++step) {
        unsigned voice = (next + step) % count;
        if (!running[voice])
            return voice;
    }
    return next % count;
}

} // namespace Present::SoundTail
