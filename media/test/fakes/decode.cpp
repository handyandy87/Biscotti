// The console's H.264 decoder faked for the Mac checks, behind decode.h's calls. Nothing gets
// decoded, but each unit takes a couple of milliseconds, or what setDecodeTimes() gives its type,
// and its picture comes out in time order, two units late or setReorder()'s count, the way a real
// decoder reorders B-frames. It checks what the player does with it:
// every unit has to start with a start code, the first unit after a setup has to be a keyframe, no
// texture the decoder still holds may be handed back to decode into, memory gets set aside at most
// once until it's let go, no setup asks for more than was set aside, nothing touches the decoder
// while the app can't reach it, nothing decodes after a flush until the next setup, and no unit
// brings an SPS other than the one the decoder started on. Each call into what stands for H264DEC
// goes through decode.h's call hook the way decode.c's do, and a check can hold calls of one kind
// inside themselves, the way one that doesn't come back would sit.

#include "DecoderFit.h"
#include "FakeDecoder.h"
#include "H264.h"
#include "moonlight/decode.h"

#include <algorithm>
#include <chrono>
#include <condition_variable>
#include <cstdio>
#include <cstdlib>
#include <mutex>
#include <thread>
#include <vector>

namespace {

constexpr int kMaxTextures = 16;

struct Held {
    int index;
    double time;
};

std::mutex lock;
std::condition_variable changed;
yuv_texture_t textures[kMaxTextures];
unsigned generations[kMaxTextures];
double times[kMaxTextures];
int textureCount;
bool begun;
bool opened;
bool wantKeyframe;
bool flushed;
std::vector<uint8_t> setupSps;
std::vector<Held> held;
std::vector<Held> out;
unsigned failureCount;
unsigned setupCount;
unsigned flushCount;
unsigned cleanupFlushCount;
unsigned reserveCount;
bool reserved;
bool unreachable;
bool refuseSetup;
unsigned refuseSetups;
// How long setup and cleanup take, the way H264DEC's open and end take a while.
std::chrono::milliseconds slowCalls { 0 };
std::chrono::microseconds keyframeTime { 2000 };
std::chrono::microseconds pTime { 2000 };
std::chrono::microseconds bTime { 2000 };
size_t reorder { 2 };
int reservedWidth;
int reservedHeight;
int reservedBuffers;
bool recording;
std::vector<FakeDecoder::Unit> recorded;
int (*callHook)(int call);
// The kind of call held inside itself, and how many are held and inside a call now.
int holding = WIIU_DECODER_CALL_NONE;
int heldCalls;
int inFlight;

void fail(const char* message, int index)
{
    ++failureCount;
    fprintf(stderr, "FAIL: fake decoder: %s (texture %d)\n", message, index);
}

bool holds(const std::vector<Held>& pictures, int index)
{
    return std::any_of(pictures.begin(), pictures.end(), [&](const Held& picture) { return picture.index == index; });
}

// The start of a call, past the hook: false when the hook turned it down. A call made while the app
// can't reach the decoder fails with unreached. A held call waits here.
bool enter(int call, const char* unreached)
{
    if (callHook && !callHook(call))
        return false;
    std::unique_lock<std::mutex> locker(lock);
    if (unreachable)
        fail(unreached, -1);
    ++inFlight;
    if (holding == call) {
        ++heldCalls;
        changed.notify_all();
        changed.wait(locker, [call] { return holding != call; });
        --heldCalls;
    }
    return true;
}

void leave()
{
    {
        std::lock_guard<std::mutex> locker(lock);
        --inFlight;
        changed.notify_all();
    }
    if (callHook)
        callHook(WIIU_DECODER_CALL_NONE);
}

// decode.c's stop(): forgets the pictures, then ends and closes, either of which the hook can turn
// down.
void stop()
{
    {
        std::lock_guard<std::mutex> locker(lock);
        for (int index = 0; index < textureCount; ++index) {
            free(textures[index].yTex.surface.image);
            free(textures[index].uvTex.surface.image);
            textures[index] = { };
        }
        textureCount = 0;
        held.clear();
        out.clear();
        if (!begun && !opened)
            return;
    }
    bool ending;
    {
        std::lock_guard<std::mutex> locker(lock);
        ending = begun;
    }
    if (ending) {
        if (!enter(WIIU_DECODER_CALL_END, "ended while the app can't reach the decoder"))
            return;
        std::this_thread::sleep_for(FakeDecoder::setupTime());
        {
            std::lock_guard<std::mutex> locker(lock);
            begun = false;
        }
        leave();
    }
    if (!enter(WIIU_DECODER_CALL_CLOSE, "closed while the app can't reach the decoder"))
        return;
    {
        std::lock_guard<std::mutex> locker(lock);
        opened = false;
    }
    leave();
}

} // namespace

namespace FakeDecoder {

int index(const GX2Texture* luma)
{
    std::lock_guard<std::mutex> locker(lock);
    for (int texture = 0; texture < textureCount; ++texture) {
        if (&textures[texture].yTex == luma)
            return texture;
    }
    return -1;
}

unsigned generation(int texture)
{
    std::lock_guard<std::mutex> locker(lock);
    return texture >= 0 && texture < kMaxTextures ? generations[texture] : 0;
}

double time(int texture)
{
    std::lock_guard<std::mutex> locker(lock);
    return texture >= 0 && texture < kMaxTextures ? times[texture] : 0;
}

unsigned failures()
{
    std::lock_guard<std::mutex> locker(lock);
    return failureCount;
}

unsigned setups()
{
    std::lock_guard<std::mutex> locker(lock);
    return setupCount;
}

unsigned flushes()
{
    std::lock_guard<std::mutex> locker(lock);
    return flushCount;
}

unsigned cleanupFlushes()
{
    std::lock_guard<std::mutex> locker(lock);
    return cleanupFlushCount;
}

unsigned reserves()
{
    std::lock_guard<std::mutex> locker(lock);
    return reserveCount;
}

void setReachable(bool reachable)
{
    std::lock_guard<std::mutex> locker(lock);
    unreachable = !reachable;
}

void setRefuseSetup(bool refuse)
{
    std::lock_guard<std::mutex> locker(lock);
    refuseSetup = refuse;
}

void setRefuseSetups(unsigned count)
{
    std::lock_guard<std::mutex> locker(lock);
    refuseSetups = count;
}

void setSetupTime(std::chrono::milliseconds time)
{
    std::lock_guard<std::mutex> locker(lock);
    slowCalls = time;
}

std::chrono::milliseconds setupTime()
{
    std::lock_guard<std::mutex> locker(lock);
    return slowCalls;
}

void setDecodeTimes(std::chrono::microseconds keyframe, std::chrono::microseconds p, std::chrono::microseconds b)
{
    std::lock_guard<std::mutex> locker(lock);
    keyframeTime = keyframe;
    pTime = p;
    bTime = b;
}

void setReorder(size_t count)
{
    std::lock_guard<std::mutex> locker(lock);
    reorder = count;
}

void setRecording(bool on)
{
    std::lock_guard<std::mutex> locker(lock);
    recording = on;
}

std::vector<Unit> takeRecorded()
{
    std::lock_guard<std::mutex> locker(lock);
    std::vector<Unit> taken;
    taken.swap(recorded);
    return taken;
}

void holdCalls(int call)
{
    std::lock_guard<std::mutex> locker(lock);
    holding = call;
    changed.notify_all();
}

void letCallsGo()
{
    std::unique_lock<std::mutex> locker(lock);
    holding = WIIU_DECODER_CALL_NONE;
    changed.notify_all();
    changed.wait(locker, [] { return heldCalls == 0; });
}

bool waitForHeldCall(std::chrono::milliseconds wait)
{
    std::unique_lock<std::mutex> locker(lock);
    return changed.wait_for(locker, wait, [] { return heldCalls > 0; });
}

int callsInFlight()
{
    std::lock_guard<std::mutex> locker(lock);
    return inFlight;
}

} // namespace FakeDecoder

extern "C" int wiiu_decoder_reserve(int maxWidth, int maxHeight, int buffers, size_t)
{
    std::lock_guard<std::mutex> locker(lock);
    ++reserveCount;
    if (reserved)
        return 0;
    reserved = true;
    reservedWidth = maxWidth;
    reservedHeight = maxHeight;
    reservedBuffers = buffers;
    return 0;
}

extern "C" void wiiu_decoder_release(void)
{
    std::lock_guard<std::mutex> locker(lock);
    if (begun || opened)
        fail("memory let go with the decoder still set up", -1);
    reserved = false;
}

extern "C" void wiiu_decoder_set_call_hook(int (*hook)(int call))
{
    callHook = hook;
}

extern "C" int wiiu_decoder_active(void)
{
    std::lock_guard<std::mutex> locker(lock);
    return begun || opened;
}

extern "C" void wiiu_decoder_keep_all_nals(int)
{
}

extern "C" int wiiu_decoder_setup(int width, int height, int buffers, size_t)
{
    {
        std::lock_guard<std::mutex> locker(lock);
        if (buffers < 1 || buffers > kMaxTextures || refuseSetup)
            return -1;
        if (refuseSetups) {
            --refuseSetups;
            return -1;
        }
        if (reserved
            && (Media::decoderPictureBytes(width, height) > Media::decoderPictureBytes(reservedWidth, reservedHeight)
                || buffers > reservedBuffers))
            fail("set up for more than was set aside", -1);
    }
    stop();
    if (wiiu_decoder_active())
        return -1;
    if (!enter(WIIU_DECODER_CALL_SETUP, "set up while the app can't reach the decoder"))
        return -1;
    std::this_thread::sleep_for(FakeDecoder::setupTime());
    std::unique_lock<std::mutex> locker(lock);
    for (int index = 0; index < buffers; ++index) {
        textures[index].yTex.surface.image = malloc(1);
        textures[index].yTex.surface.width = static_cast<uint32_t>(width);
        textures[index].yTex.surface.height = static_cast<uint32_t>((height + 15) & ~15);
        textures[index].uvTex.surface.image = malloc(1);
        textures[index].uvTex.surface.width = static_cast<uint32_t>(width / 2);
        textures[index].uvTex.surface.height = textures[index].yTex.surface.height / 2;
    }
    textureCount = buffers;
    begun = opened = true;
    wantKeyframe = true;
    flushed = false;
    setupSps.clear();
    held.clear();
    out.clear();
    ++setupCount;
    locker.unlock();
    leave();
    return 0;
}

// Like decode.c's, a flush first while begun, then the end.
extern "C" void wiiu_decoder_cleanup(void)
{
    bool flushing;
    {
        std::lock_guard<std::mutex> locker(lock);
        flushing = begun;
    }
    if (flushing && enter(WIIU_DECODER_CALL_FLUSH, "flush while the app can't reach the decoder")) {
        {
            std::lock_guard<std::mutex> locker(lock);
            ++cleanupFlushCount;
        }
        leave();
    }
    stop();
}

extern "C" void wiiu_decoder_end(void)
{
    stop();
}

extern "C" yuv_texture_t* wiiu_decoder_texture(int index)
{
    std::lock_guard<std::mutex> locker(lock);
    return index >= 0 && index < textureCount ? &textures[index] : nullptr;
}

static int decodeInto(const uint8_t* unit, size_t length, int index, double timestamp, bool keyframe,
    const std::vector<uint8_t>& sps);

extern "C" int wiiu_decoder_decode(const uint8_t* unit, size_t length, int index, double timestamp)
{
    bool keyframe = false;
    Media::H264::eachNal(unit, length, [&](uint8_t type, const uint8_t*, size_t) { keyframe = keyframe || type == 5; });
    std::vector<uint8_t> sps = Media::H264::spsIn(unit, length);
    if (!enter(WIIU_DECODER_CALL_SET_BITSTREAM, "decode while the app can't reach the decoder"))
        return WIIU_DECODER_NOT_NOW;
    leave();
    if (!enter(WIIU_DECODER_CALL_EXECUTE, "decode while the app can't reach the decoder"))
        return WIIU_DECODER_NOT_NOW;
    Media::H264::PictureKind kind = Media::H264::pictureKind(unit, length);
    std::chrono::microseconds took;
    {
        std::lock_guard<std::mutex> locker(lock);
        took = keyframe || kind.type == 'I' ? keyframeTime : kind.type == 'B' ? bTime : pTime;
    }
    // sleep_for runs over by a third on a busy Mac, so the last stretch yields instead.
    auto deadline = std::chrono::steady_clock::now() + took;
    for (auto left = took; left > std::chrono::microseconds::zero();
         left = std::chrono::duration_cast<std::chrono::microseconds>(deadline - std::chrono::steady_clock::now())) {
        if (left > std::chrono::microseconds(1500))
            std::this_thread::sleep_for(left / 3);
        else
            std::this_thread::yield();
    }
    int result = decodeInto(unit, length, index, timestamp, keyframe, sps);
    leave();
    return result;
}

static int decodeInto(const uint8_t* unit, size_t length, int index, double timestamp, bool keyframe,
    const std::vector<uint8_t>& sps)
{
    std::lock_guard<std::mutex> locker(lock);
    if (!begun || index < 0 || index >= textureCount) {
        fail("decode with no decoder or a texture out of range", index);
        return -1;
    }
    if (flushed)
        fail("decode after a flush with no setup since", index);
    if (!sps.empty()) {
        if (setupSps.empty())
            setupSps = sps;
        else if (sps != setupSps)
            fail("an SPS other than the one the decoder started on", index);
    }
    // One that doesn't holds the end of the unit before it.
    bool startCode = (length >= 3 && !unit[0] && !unit[1] && unit[2] == 1)
        || (length >= 4 && !unit[0] && !unit[1] && !unit[2] && unit[3] == 1);
    if (!startCode)
        fail("a unit that doesn't start with a start code", index);
    if (wantKeyframe && !keyframe)
        fail("the first unit after a setup isn't a keyframe", index);
    wantKeyframe = false;
    if (holds(held, index) || holds(out, index))
        fail("decode into a texture the decoder still holds", index);
    if (recording)
        recorded.push_back({ std::vector<uint8_t>(unit, unit + length), timestamp });
    ++generations[index];
    times[index] = timestamp;
    held.push_back({ index, timestamp });
    if (held.size() > reorder) {
        auto first = std::min_element(held.begin(), held.end(), [](const Held& a, const Held& b) { return a.time < b.time; });
        out.push_back(*first);
        held.erase(first);
    }
    return 0;
}

extern "C" int wiiu_decoder_take_output(int* index, double* timestamp)
{
    std::lock_guard<std::mutex> locker(lock);
    if (out.empty())
        return 0;
    *index = out.front().index;
    *timestamp = out.front().time;
    out.erase(out.begin());
    return 1;
}

extern "C" void wiiu_decoder_last_output(wiiu_decoder_output_info_t* info)
{
    *info = { };
}

extern "C" void wiiu_decoder_flush(void)
{
    if (!enter(WIIU_DECODER_CALL_FLUSH, "flush while the app can't reach the decoder"))
        return;
    {
        std::lock_guard<std::mutex> locker(lock);
        ++flushCount;
        flushed = true;
        std::sort(held.begin(), held.end(), [](const Held& a, const Held& b) { return a.time < b.time; });
        out.insert(out.end(), held.begin(), held.end());
        held.clear();
    }
    leave();
}
