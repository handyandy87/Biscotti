// What the Mac checks' stand-in for the console's H.264 decoder saw, for the harness to check the
// player against.

#pragma once

#include <gx2/texture.h>

#include <chrono>
#include <cstdint>
#include <vector>

namespace FakeDecoder {

struct Unit {
    std::vector<uint8_t> data;
    double time { 0 };
};

// Which texture a picture's luma is, how many times it has been decoded into, and the time of
// the picture in it.
int index(const GX2Texture* luma);
unsigned generation(int texture);
double time(int texture);
// Times the player broke the decoder's contract, each logged as it happened.
unsigned failures();
unsigned setups();
unsigned flushes();
// Flushes a cleanup ran before it ended the decoder.
unsigned cleanupFlushes();
// Times anything asked for the decoder's block to be set aside, there already or not.
unsigned reserves();
// Whether the app can reach the decoder, as it can't once it gives up the foreground. A setup,
// decode, flush or end then counts as a failure, the way the console stops the app for it.
void setReachable(bool);
// Whether setup turns down every picture, the way the console's decoder does one past what it
// takes. Off to begin with.
void setRefuseSetup(bool);
// Turns down just the next count setups, the way a picture past the block is turned down while a
// smaller one after it sets up.
void setRefuseSetups(unsigned count);
// How long each setup and cleanup takes from now on, 0 to begin with.
void setSetupTime(std::chrono::milliseconds);
std::chrono::milliseconds setupTime();
// How long a unit takes to decode by the type of its picture, 2 ms each to begin with, the way
// the console's decoder takes longer over a keyframe.
void setDecodeTimes(std::chrono::microseconds keyframe, std::chrono::microseconds p, std::chrono::microseconds b);
// How many pictures the decoder holds back to reorder, 2 to begin with. With 0 each one comes out
// as soon as it's decoded, in decode order.
void setReorder(size_t);
// Whether each unit decoded gets kept, off to begin with, and the ones kept so far, which
// takeRecorded() hands over and forgets.
void setRecording(bool);
std::vector<Unit> takeRecorded();
// From now on each call of one kind, a WIIU_DECODER_CALL_ from decode.h, waits inside itself past
// the call hook, the way a call into H264DEC that doesn't come back sits, until letCallsGo(), which
// returns once every held call is on its way.
void holdCalls(int call);
void letCallsGo();
// Waits up to wait for a call to be held, and says whether one is.
bool waitForHeldCall(std::chrono::milliseconds wait);
// Calls inside the fake decoder right now, past the call hook.
int callsInFlight();

} // namespace FakeDecoder
