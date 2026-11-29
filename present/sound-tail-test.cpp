// Mac checks of SoundTail.h: the room a sound takes with its zeros, how many frames fade and to what,
// and which voice takes the next sound.
#include "SoundTail.h"

#include <cstdio>
#include <vector>

using namespace Present::SoundTail;

static int failures;

#define CHECK(condition)                                                          \
    do {                                                                          \
        if (!(condition)) {                                                       \
            std::printf("%s:%d: failed: %s\n", __FILE__, __LINE__, #condition);   \
            ++failures;                                                           \
        }                                                                         \
    } while (0)

int main()
{
    // The block is a multiple of 32 frames, with at least 64 of zeros after the sound when padded.
    CHECK(blockFrames(64, false) == 64);
    CHECK(blockFrames(65, false) == 96);
    CHECK(blockFrames(64, true) == 128);
    CHECK(blockFrames(14176, true) == 14240);
    for (size_t frames = 1; frames < 200; ++frames) {
        CHECK(blockFrames(frames, true) % kLineFrames == 0);
        CHECK(blockFrames(frames, true) >= frames + kPadFrames);
        CHECK(blockFrames(frames, true) < frames + kPadFrames + kLineFrames);
    }

    // 4 ms is 128 frames at 32 kHz and 192 at 48 kHz, and never more than half the sound.
    CHECK(fadeFrames(4289, 32000) == 128);
    CHECK(fadeFrames(6655, 48000) == 192);
    CHECK(fadeFrames(231, 32000) == 115);
    CHECK(fadeFrames(1, 32000) == 0);
    CHECK(fadeFrames(0, 32000) == 0);

    // A sound that ends on a step: the last frames ramp to 0 and the front is untouched.
    std::vector<int16_t> tail(1000, 1000);
    fadeOut(tail.data(), static_cast<uint32_t>(tail.size()), 32000);
    CHECK(tail[0] == 1000 && tail[871] == 1000);
    CHECK(tail[872] == 1000 * 127 / 128);
    CHECK(tail[999] == 0);
    for (size_t i = 873; i < tail.size(); ++i)
        CHECK(tail[i] <= tail[i - 1]);
    // Negative samples ramp up to 0 the same way.
    std::vector<int16_t> negative(1000, -1000);
    fadeOut(negative.data(), static_cast<uint32_t>(negative.size()), 32000);
    CHECK(negative[999] == 0 && negative[872] == -(1000 * 127 / 128));
    // The extremes don't wrap.
    std::vector<int16_t> loud(100, -32768);
    fadeOut(loud.data(), 100, 48000);
    CHECK(loud[0] == -32768 && loud[50] <= 0 && loud[99] == 0);
    // Nothing to fade leaves it alone.
    int16_t one[1] = { 5 };
    fadeOut(one, 1, 32000);
    CHECK(one[0] == 5);

    // The next voice in turn when all are idle, then the first idle one after it, then it when all are busy.
    bool idle[2] = { false, false };
    CHECK(pickVoice(idle, 2, 0) == 0 && pickVoice(idle, 2, 1) == 1);
    bool first[2] = { true, false };
    CHECK(pickVoice(first, 2, 0) == 1);
    bool second[2] = { false, true };
    CHECK(pickVoice(second, 2, 1) == 0);
    bool busy[2] = { true, true };
    CHECK(pickVoice(busy, 2, 0) == 0 && pickVoice(busy, 2, 1) == 1 && pickVoice(busy, 2, 2) == 0);

    // A loop covers the sound's own frames and stops before the zeros after them. 32000 Hz, 7533 ms
    // is 241042 frames, and the roll repeats from 2678.571 ms, frame 85714.
    LoopRegion roll = loopRegion(241042, 32000, 2678.571, true, false);
    CHECK(roll.start == 85714 && roll.end == 241041 && roll.frames == 241042);
    CHECK(roll.end < roll.frames);
    CHECK(roll.tail == blockFrames(241042, true) - 241042 && roll.tail >= kPadFrames);
    // The same with no tail has no zeros after it, and the loop is unchanged.
    LoopRegion bare = loopRegion(241042, 32000, 2678.571, false, false);
    CHECK(bare.start == roll.start && bare.end == roll.end && bare.tail == blockFrames(241042, false) - 241042);
    // A sound whose last frames fade loops to the frame before the fade: 4 ms at 32 kHz is 128 frames.
    LoopRegion faded = loopRegion(4289, 32000, 1, true, true);
    CHECK(faded.end == 4289 - 1 - 128 && faded.start == 32);
    // A start past the end repeats the last looped frame, and a sound under its own fade loops frame 0.
    CHECK(loopRegion(64, 48000, 100000, false, false).start == 63);
    CHECK(loopRegion(1, 48000, 5, true, true).end == 0 && loopRegion(1, 48000, 5, true, true).start == 0);
    CHECK(loopLine("SE_SF_DRUM_LP", 1, roll) == "sound loop: SE_SF_DRUM_LP voice 1 start 85714 end 241041 of 241042 samples, tail 78");

    if (failures)
        return 1;
    std::printf("sound-tail-test: all passed\n");
    return 0;
}
