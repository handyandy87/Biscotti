// The owner in Output.h.

#include "Output.h"

#include "FrameWatch.h"
#include "HoldTrace.h"
#include "Imports.h"

#include <coreinit/core.h>
#include <coreinit/debug.h>
#include <coreinit/time.h>
#include <sndcore2/core.h>
#include <sndcore2/device.h>
#include <sndcore2/voice.h>
#ifdef __WIIU__
#include <coreinit/thread.h>
#include <malloc.h>
#endif

#include <algorithm>
#include <cmath>
#include <cstdio>
#include <cstdlib>
#include <mutex>

namespace Media::Audio {

namespace {

// The TV takes six channels and the GamePad four, left and right first on both.
constexpr unsigned kTvChannels = 6;
constexpr unsigned kDrcChannels = 4;

std::mutex lock;
// Whether start() started AX, so stop() quits only what it started, and the core it ran AXInit on,
// which AX takes its AXQuit from too.
bool started = false;
int startCore = -1;

FrameWatch frameWatch;
uint32_t frameMicros = 3000;
OSTime frameLogged = 0;

// Stamps every AX frame, from AX's frame callback on AX's core.
void watchFrame()
{
    frameWatch.frame(static_cast<uint32_t>(OSTicksToMicroseconds(OSGetSystemTime())), frameMicros,
        static_cast<int>(OSGetCoreId()));
}

// AUDIO_FRAME_WATCH=0 leaves AX without the watch's callback.
bool watchFrames()
{
    const char* value = getenv("AUDIO_FRAME_WATCH");
    return !value || atoi(value) != 0;
}

void initialize()
{
    AXInitParams params { };
    params.renderer = AX_INIT_RENDERER_48KHZ;
    params.pipeline = AX_INIT_PIPELINE_SINGLE;
    AXInitWithParams(&params);
}

void quit()
{
    AXDeregisterAppFrameCallback(watchFrame);
    AXQuit();
}

#ifdef __WIIU__
int initializeOn(int, const char**)
{
    initialize();
    return static_cast<int>(OSGetCoreId());
}

int quitOn(int, const char**)
{
    quit();
    return static_cast<int>(OSGetCoreId());
}

// Runs work on a thread pinned to core and waits for it. The core it ran on, or -1 with no thread.
int runOn(int core, int (*work)(int, const char**))
{
    static const OSThreadAttributes affinity[] = { OS_THREAD_ATTRIB_AFFINITY_CPU0, OS_THREAD_ATTRIB_AFFINITY_CPU1,
        OS_THREAD_ATTRIB_AFFINITY_CPU2 };
    if (core < 0 || core > 2)
        return -1;
    constexpr uint32_t kStack = 16 * 1024;
    auto* stack = static_cast<uint8_t*>(memalign(16, kStack));
    OSThread* thread = static_cast<OSThread*>(memalign(16, sizeof(OSThread)));
    int ran = -1;
    if (stack && thread && OSCreateThread(thread, work, 0, nullptr, stack + kStack, kStack, 16, affinity[core])) {
        OSResumeThread(thread);
        OSJoinThread(thread, &ran);
    }
    free(thread);
    free(stack);
    return ran;
}

// AUDIO_AX_CORE: AX starts from a thread on that core, 2 when unset, -1 for the caller's own core or
// when the caller is on it already.
int wantedCore()
{
    const char* value = getenv("AUDIO_AX_CORE");
    Output::AxCore wanted = Output::axCoreFor(value);
    if (wanted.note)
        OSReport("audio: AUDIO_AX_CORE=%s %s\n", value, wanted.note);
    bool chosen = value && *value && !wanted.note;
    char name[8];
    if (wanted.core < 0)
        snprintf(name, sizeof name, "caller");
    else
        snprintf(name, sizeof name, "%d", wanted.core);
    OSReport("audio: AX core %s%s\n", name, chosen ? ", AUDIO_AX_CORE says so" : ", the default (AUDIO_AX_CORE=0, 1, 2 or caller picks another)");
    return wanted.core == static_cast<int>(OSGetCoreId()) ? -1 : wanted.core;
}
#endif

} // namespace

int Output::start(const char* who)
{
    std::lock_guard<std::mutex> locker(lock);
    if (AXIsInit())
        return -1;
    int core = static_cast<int>(OSGetCoreId());
#ifdef __WIIU__
    if (int wanted = wantedCore(); wanted >= 0) {
        int ran = runOn(wanted, initializeOn);
        if (ran >= 0)
            core = ran;
        else {
            OSReport("audio: no thread for AUDIO_AX_CORE=%d, AX starts on the caller's core\n", wanted);
            initialize();
        }
    } else
        initialize();
#else
    initialize();
#endif
    started = true;
    startCore = core;
    OSReport("audio: AX started on core %d for %s\n", core, who);
    frameMicros = std::max<uint32_t>(1, AXGetInputSamplesPerFrame() * 1000 / (kRate / 1000));
    if (watchFrames() && AXRegisterAppFrameCallback(watchFrame) == AX_RESULT_SUCCESS)
        OSReport("audio: AX frame watch on, a line every 5 s at most when frames come late\n");
    HoldTrace::start();
    return core;
}

void Output::logFrames()
{
    OSTime now = OSGetSystemTime();
    if (OSTicksToMilliseconds(now - frameLogged) < 5000)
        return;
    frameLogged = now;
    FrameWatch::Report report = frameWatch.take();
    if (!report.late)
        return;
    OSReport("audio: AX frames late: %u of %u over %u ms apart, the longest gap %u.%u ms, on core %d\n",
        static_cast<unsigned>(report.late), static_cast<unsigned>(report.frames), static_cast<unsigned>(frameMicros * FrameWatch::kLateFrames / 1000),
        static_cast<unsigned>(report.worstMicros / 1000), static_cast<unsigned>(report.worstMicros / 100 % 10), report.core);
}

uint32_t Output::micros()
{
    return static_cast<uint32_t>(OSTicksToMicroseconds(OSGetSystemTime()));
}

Output::FrameGaps Output::frameGaps(uint32_t from, uint32_t to)
{
    FrameWatch::Gaps gaps = frameWatch.during(from, to);
    return { gaps.count, gaps.worstMicros };
}

uint32_t Output::axFrames()
{
    return frameWatch.total();
}

void Output::stop()
{
    std::lock_guard<std::mutex> locker(lock);
    if (!started)
        return;
    HoldTrace::stop();
    int here = static_cast<int>(OSGetCoreId());
    int core = here;
#ifdef __WIIU__
    if (startCore != here) {
        core = runOn(startCore, quitOn);
        if (core < 0) {
            OSReport("audio: no thread on core %d for AXQuit, quitting from core %d\n", startCore, here);
            core = here;
            quit();
        }
    } else
        quit();
#else
    quit();
#endif
    OSReport("audio: AX quit on core %d, started on core %d, asked from core %d\n", core, startCore, here);
    started = false;
    startCore = -1;
}

bool Output::up()
{
    std::lock_guard<std::mutex> locker(lock);
    return AXIsInit();
}

uint32_t Output::tvMode()
{
    uint32_t mode = TvStereo;
    if (!AVMGetTVAudioMode(&mode))
        return TvStereo;
    return mode;
}

uint32_t Output::srcTypeFor(const char* value, bool looping)
{
    int wanted = value ? atoi(value) : 0;
    if (wanted >= AX_VOICE_SRC_TYPE_LINEAR && wanted <= AX_VOICE_SRC_TYPE_UNK2)
        return static_cast<uint32_t>(wanted);
    return looping ? AX_VOICE_SRC_TYPE_UNK2 : AX_VOICE_SRC_TYPE_LINEAR;
}

uint32_t Output::srcType(bool looping)
{
    return srcTypeFor(getenv("AUDIO_SRC_TYPE"), looping);
}

TvOrder Output::tvOrder()
{
    return tvOrderFor(getenv("AUDIO_TV_ORDER"));
}

namespace {

// A gain as an AX volume, 0x8000 for 1.
uint16_t volumeOf(float gain)
{
    return static_cast<uint16_t>(std::lrint(std::clamp(gain, 0.0f, 1.99997f) * 0x8000));
}

void setUp(AXVoice* voice, int16_t* samples, uint32_t frames, uint32_t sampleRate, const Row& row, bool looping, uint32_t loopFrom, uint32_t loopTo)
{
    AXSetVoiceType(voice, AX_VOICE_TYPE_UNKNOWN);
    AXVoiceVeData volume { 0x8000, 0 };
    AXSetVoiceVe(voice, &volume);
    Output::mix(voice, row);
    // A stream at AX's own rate plays as it is.
    if (sampleRate == AXGetInputSamplesPerSec()) {
        AXSetVoiceSrcType(voice, AX_VOICE_SRC_TYPE_NONE);
    } else {
        AXSetVoiceSrcType(voice, static_cast<AXVoiceSrcType>(Output::srcType(looping)));
        AXSetVoiceSrcRatio(voice, static_cast<float>(sampleRate) / static_cast<float>(AXGetInputSamplesPerSec()));
    }
    AXVoiceOffsets offsets { };
    offsets.dataType = AX_VOICE_FORMAT_LPCM16;
    offsets.loopingEnabled = looping ? AX_VOICE_LOOP_ENABLED : AX_VOICE_LOOP_DISABLED;
    offsets.loopOffset = loopFrom;
    offsets.endOffset = std::min(frames - 1, loopTo);
    offsets.currentOffset = 0;
    offsets.data = samples;
    AXSetVoiceOffsets(voice, &offsets);
}

} // namespace

void Output::mix(AXVoice* voice, const Row& row)
{
    AXVoiceDeviceMixData tv[kTvChannels] = { };
    AXVoiceDeviceMixData drc[kDrcChannels] = { };
    TvOrder order = Output::tvOrder();
    for (unsigned slot = 0; slot < kTvChannels; ++slot)
        tv[order.channel[slot]].bus[0].volume = volumeOf(row.tv[slot]);
    for (unsigned channel = 0; channel < row.drc.size(); ++channel)
        drc[channel].bus[0].volume = volumeOf(row.drc[channel]);
    AXSetVoiceDeviceMix(voice, AX_DEVICE_TYPE_TV, 0, tv);
    AXSetVoiceDeviceMix(voice, AX_DEVICE_TYPE_DRC, 0, drc);
}

void Output::loop(AXVoice* voice, int16_t* ring, uint32_t frames, uint32_t sampleRate, const Row& row, uint32_t loopFrom, uint32_t loopTo)
{
    setUp(voice, ring, frames, sampleRate, row, true, loopFrom, loopTo);
}

void Output::once(AXVoice* voice, int16_t* data, uint32_t frames, uint32_t sampleRate, const Row& row)
{
    setUp(voice, data, frames, sampleRate, row, false, 0, UINT32_MAX);
}

} // namespace Media::Audio
