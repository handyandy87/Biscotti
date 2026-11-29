// The stand-in for AX in FakeAx.h. Nothing comes out.

#include "FakeAx.h"
#include "audio/Imports.h"

#include <sndcore2/core.h>
#include <sndcore2/device.h>

#include <algorithm>
#include <chrono>
#include <map>
#include <mutex>

namespace {

struct Voice {
    AXVoiceCallbackFn taken { nullptr };
    void* context { nullptr };
    bool playing { false };
    bool stuck { false };
    // Set while an AXUserBegin section is open, the way AX holds a changed voice till the section
    // ends, so it doesn't move.
    bool held { false };
    uint16_t volume { 0 };
    int16_t delta { 0 };
    uint32_t srcType { 0 };
    uint16_t drc[2] { };
    uint16_t tvRest[4] { };
    unsigned section { 0 };
    std::vector<uint16_t> history;
    float ratio { 1 };
    bool resampled { false };
    uint16_t tv[2] { };
    uint16_t remote[4] { };
    bool remoteOn { false };
    uint32_t frames { 0 };
    // The samples AXSetVoiceOffsets gave it, which readPlaying() reads the way the DSP does.
    const int16_t* data { nullptr };
    bool looping { false };
    uint32_t loopOffset { 0 };
    // Seconds played before the last stop, and when playing last started.
    double before { 0 };
    std::chrono::steady_clock::time_point since;
};

std::mutex lock;
std::map<const AXVoice*, Voice> voices;
bool up = false;
unsigned started = 0;
unsigned quit = 0;
uint32_t lastStartCore = 0;
unsigned most = 96;
uint32_t nextIndex = 0;
std::set<uint32_t> cores;
thread_local uint32_t core = 0;
std::vector<AXFrameCallback> frameCallbacks;
// The AXUserBegin section open now, 0 outside one, and the last one handed out.
unsigned openSection = 0;
unsigned lastSection = 0;
// Sections open, which an End that answered -2 leaves as they were, and protection calls still to
// answer -2 the way AX does in a frame.
int userDepth = 0;
unsigned inFrameCalls = 0;
unsigned userEndsInFrame = 0;
unsigned acquiredInAll = 0;
bool stickNew = false;
uint32_t tvMode = 1;
bool tvModeFails = false;

double speed = 1;

double secondsLocked(const Voice& voice)
{
    double seconds = voice.before;
    if (voice.playing && !voice.stuck && !voice.held)
        seconds += speed * std::chrono::duration<double>(std::chrono::steady_clock::now() - voice.since).count();
    return seconds;
}

Voice* find(const AXVoice* voice)
{
    auto found = voices.find(voice);
    return found == voices.end() ? nullptr : &found->second;
}

} // namespace

uint32_t OSGetCoreId(void)
{
    return core;
}

void AXInitWithParams(AXInitParams*)
{
    std::lock_guard<std::mutex> locker(lock);
    up = true;
    ++started;
    lastStartCore = core;
}

void AXQuit(void)
{
    std::lock_guard<std::mutex> locker(lock);
    up = false;
    ++quit;
}

BOOL AXIsInit(void)
{
    std::lock_guard<std::mutex> locker(lock);
    return up;
}

uint32_t AXGetInputSamplesPerSec(void)
{
    return 48000;
}

uint32_t AXGetInputSamplesPerFrame(void)
{
    return 144;
}

int32_t AXRegisterAppFrameCallback(AXFrameCallback callback)
{
    std::lock_guard<std::mutex> locker(lock);
    frameCallbacks.push_back(callback);
    return AX_RESULT_SUCCESS;
}

int32_t AXDeregisterAppFrameCallback(AXFrameCallback callback)
{
    std::lock_guard<std::mutex> locker(lock);
    frameCallbacks.erase(std::remove(frameCallbacks.begin(), frameCallbacks.end(), callback), frameCallbacks.end());
    return AX_RESULT_SUCCESS;
}

// A protection call that lands in a frame: -2 and nothing taken or dropped.
static bool inFrameLocked()
{
    if (!inFrameCalls)
        return false;
    --inFrameCalls;
    return true;
}

extern "C" int32_t AXUserBegin(void)
{
    std::lock_guard<std::mutex> locker(lock);
    if (inFrameLocked())
        return -2;
    if (!userDepth)
        openSection = ++lastSection;
    return ++userDepth;
}

extern "C" int32_t AXUserEnd(void)
{
    std::lock_guard<std::mutex> locker(lock);
    if (inFrameLocked())
        return -2;
    if (userEndsInFrame) {
        --userEndsInFrame;
        return -2;
    }
    if (!userDepth)
        return -3;
    if (--userDepth)
        return userDepth;
    openSection = 0;
    for (auto& [voice, entry] : voices) {
        if (!entry.held)
            continue;
        entry.held = false;
        entry.since = std::chrono::steady_clock::now();
    }
    return 0;
}

extern "C" int32_t AXUserIsProtected(void)
{
    std::lock_guard<std::mutex> locker(lock);
    return userDepth > 0;
}

extern "C" int32_t AVMGetTVAudioMode(uint32_t* mode)
{
    std::lock_guard<std::mutex> locker(lock);
    if (tvModeFails)
        return 0;
    *mode = tvMode;
    return 1;
}

int32_t AXVoiceBegin(AXVoice*)
{
    std::lock_guard<std::mutex> locker(lock);
    return inFrameLocked() ? -2 : 1;
}

int32_t AXVoiceEnd(AXVoice*)
{
    std::lock_guard<std::mutex> locker(lock);
    return inFrameLocked() ? -2 : 0;
}

AXVoice* AXAcquireVoice(uint32_t priority, AXVoiceCallbackFn taken, void* context)
{
    std::lock_guard<std::mutex> locker(lock);
    if (voices.size() >= most)
        return nullptr;
    auto* voice = new AXVoice { nextIndex++, AX_VOICE_STATE_STOPPED, priority, 0, 0 };
    ++acquiredInAll;
    auto& entry = voices[voice];
    entry.taken = taken;
    entry.context = context;
    entry.stuck = stickNew;
    return voice;
}

void AXFreeVoice(AXVoice* voice)
{
    std::lock_guard<std::mutex> locker(lock);
    cores.insert(core);
    voices.erase(voice);
    delete voice;
}

// Frames a voice has gone through at AX's rate times its ratio, 0 for one with no samples.
static uint64_t framesThrough(const Voice& voice)
{
    return static_cast<uint64_t>(secondsLocked(voice) * 48000 * voice.ratio);
}

uint32_t AXGetVoiceLoopCount(AXVoice* voice)
{
    std::lock_guard<std::mutex> locker(lock);
    auto* entry = find(voice);
    if (!entry || !entry->frames || !entry->looping)
        return 0;
    return static_cast<uint32_t>(framesThrough(*entry) / entry->frames);
}

void AXGetVoiceOffsets(AXVoice* voice, AXVoiceOffsets* offsets)
{
    std::lock_guard<std::mutex> locker(lock);
    *offsets = AXVoiceOffsets { };
    auto* entry = find(voice);
    if (!entry || !entry->frames || !entry->looping)
        return;
    offsets->currentOffset = static_cast<uint32_t>(framesThrough(*entry) % entry->frames);
    offsets->endOffset = entry->frames - 1;
    offsets->data = entry->data;
}

BOOL AXIsVoiceRunning(AXVoice* voice)
{
    return FakeAx::playing(voice);
}

void AXSetVoiceOffsets(AXVoice* voice, AXVoiceOffsets* offsets)
{
    std::lock_guard<std::mutex> locker(lock);
    if (auto* entry = find(voice)) {
        entry->frames = offsets->endOffset + 1;
        entry->data = static_cast<const int16_t*>(offsets->data);
        entry->looping = offsets->loopingEnabled == AX_VOICE_LOOP_ENABLED;
        entry->loopOffset = offsets->loopOffset;
    }
}

int32_t AXSetVoiceSrcRatio(AXVoice* voice, float ratio)
{
    std::lock_guard<std::mutex> locker(lock);
    if (auto* entry = find(voice))
        entry->ratio = ratio;
    return 0;
}

void AXSetVoiceSrcType(AXVoice* voice, AXVoiceSrcType type)
{
    std::lock_guard<std::mutex> locker(lock);
    if (auto* entry = find(voice)) {
        entry->resampled = type != AX_VOICE_SRC_TYPE_NONE;
        entry->srcType = type;
    }
}

void AXSetVoiceState(AXVoice* voice, AXVoiceState state)
{
    std::lock_guard<std::mutex> locker(lock);
    cores.insert(core);
    auto* entry = find(voice);
    if (!entry)
        return;
    bool playing = state == AX_VOICE_STATE_PLAYING;
    voice->state = state;
    entry->section = openSection;
    if (playing == entry->playing)
        return;
    if (playing)
        entry->since = std::chrono::steady_clock::now();
    else
        entry->before = secondsLocked(*entry);
    entry->playing = playing;
    entry->held = playing && userDepth > 0;
}

void AXSetVoiceType(AXVoice*, AXVoiceType)
{
}

void AXSetVoiceVe(AXVoice* voice, AXVoiceVeData* data)
{
    std::lock_guard<std::mutex> locker(lock);
    cores.insert(core);
    if (auto* entry = find(voice)) {
        entry->volume = data->volume;
        entry->delta = data->delta;
    }
}

int32_t AXSetVoiceDeviceMix(AXVoice* voice, AXDeviceType type, uint32_t id, AXVoiceDeviceMixData* mix)
{
    std::lock_guard<std::mutex> locker(lock);
    auto* entry = find(voice);
    if (entry && type == AX_DEVICE_TYPE_TV) {
        entry->tv[0] = mix[0].bus[0].volume;
        entry->tv[1] = mix[1].bus[0].volume;
        for (unsigned channel = 0; channel < 4; ++channel)
            entry->tvRest[channel] = mix[2 + channel].bus[0].volume;
    }
    if (entry && type == AX_DEVICE_TYPE_DRC) {
        entry->drc[0] = mix[0].bus[0].volume;
        entry->drc[1] = mix[1].bus[0].volume;
    }
    if (type == AX_DEVICE_TYPE_CONTROLLER) {
        if (id >= 4)
            return -1;
        if (entry)
            entry->remote[id] = mix[0].bus[0].volume;
    }
    return 0;
}

void AXSetVoiceRmtOn(AXVoice* voice, uint16_t on)
{
    std::lock_guard<std::mutex> locker(lock);
    if (auto* entry = find(voice))
        entry->remoteOn = on != 0;
}

uint16_t FakeAx::remoteVolume(const AXVoice* voice, unsigned channel)
{
    std::lock_guard<std::mutex> locker(lock);
    auto* entry = find(voice);
    return entry && channel < 4 ? entry->remote[channel] : 0;
}

bool FakeAx::remoteOn(const AXVoice* voice)
{
    std::lock_guard<std::mutex> locker(lock);
    auto* entry = find(voice);
    return entry && entry->remoteOn;
}

unsigned FakeAx::starts()
{
    std::lock_guard<std::mutex> locker(lock);
    return started;
}

size_t FakeAx::frameCallbacksIn()
{
    std::lock_guard<std::mutex> locker(lock);
    return frameCallbacks.size();
}

unsigned FakeAx::quits()
{
    std::lock_guard<std::mutex> locker(lock);
    return quit;
}

uint32_t FakeAx::startCore()
{
    std::lock_guard<std::mutex> locker(lock);
    return lastStartCore;
}

void FakeAx::setCore(uint32_t which)
{
    core = which;
}

std::set<uint32_t> FakeAx::voiceCallCores()
{
    std::lock_guard<std::mutex> locker(lock);
    return cores;
}

void FakeAx::clearVoiceCallCores()
{
    std::lock_guard<std::mutex> locker(lock);
    cores.clear();
}

void FakeAx::setMostVoices(unsigned count)
{
    std::lock_guard<std::mutex> locker(lock);
    most = count;
}

size_t FakeAx::voicesOut()
{
    std::lock_guard<std::mutex> locker(lock);
    return voices.size();
}

void FakeAx::takeBackAll()
{
    std::map<const AXVoice*, Voice> taken;
    {
        std::lock_guard<std::mutex> locker(lock);
        taken = voices;
    }
    for (auto& [voice, entry] : taken) {
        if (entry.taken)
            entry.taken(entry.context);
    }
}

void FakeAx::takeBack(const AXVoice* voice)
{
    AXVoiceCallbackFn callback = nullptr;
    void* context = nullptr;
    {
        std::lock_guard<std::mutex> locker(lock);
        auto* entry = find(voice);
        if (entry) {
            callback = entry->taken;
            context = entry->context;
        }
    }
    if (callback)
        callback(context);
}

bool FakeAx::playing(const AXVoice* voice)
{
    std::lock_guard<std::mutex> locker(lock);
    auto* entry = find(voice);
    return entry && entry->playing;
}

uint16_t FakeAx::volume(const AXVoice* voice)
{
    std::lock_guard<std::mutex> locker(lock);
    auto* entry = find(voice);
    return entry ? entry->volume : 0;
}

float FakeAx::srcRatio(const AXVoice* voice)
{
    std::lock_guard<std::mutex> locker(lock);
    auto* entry = find(voice);
    return entry ? entry->ratio : 0;
}

bool FakeAx::resampled(const AXVoice* voice)
{
    std::lock_guard<std::mutex> locker(lock);
    auto* entry = find(voice);
    return entry && entry->resampled;
}

uint16_t FakeAx::tvVolume(const AXVoice* voice, unsigned side)
{
    std::lock_guard<std::mutex> locker(lock);
    auto* entry = find(voice);
    return entry && side < 2 ? entry->tv[side] : 0;
}

uint32_t FakeAx::ringFrames(const AXVoice* voice)
{
    std::lock_guard<std::mutex> locker(lock);
    auto* entry = find(voice);
    return entry ? entry->frames : 0;
}

bool FakeAx::looping(const AXVoice* voice)
{
    std::lock_guard<std::mutex> locker(lock);
    auto* entry = find(voice);
    return entry && entry->looping;
}

uint32_t FakeAx::loopOffset(const AXVoice* voice)
{
    std::lock_guard<std::mutex> locker(lock);
    auto* entry = find(voice);
    return entry ? entry->loopOffset : 0;
}

double FakeAx::playedSeconds(const AXVoice* voice)
{
    std::lock_guard<std::mutex> locker(lock);
    auto* entry = find(voice);
    return entry ? secondsLocked(*entry) : 0;
}

void FakeAx::inFrame(unsigned calls)
{
    std::lock_guard<std::mutex> locker(lock);
    inFrameCalls = calls;
}

void FakeAx::userEndInFrame(unsigned calls)
{
    std::lock_guard<std::mutex> locker(lock);
    userEndsInFrame = calls;
}

int FakeAx::sectionsOpen()
{
    std::lock_guard<std::mutex> locker(lock);
    return userDepth;
}

unsigned FakeAx::acquired()
{
    std::lock_guard<std::mutex> locker(lock);
    return acquiredInAll;
}

void FakeAx::stick()
{
    std::lock_guard<std::mutex> locker(lock);
    for (auto& [voice, entry] : voices) {
        entry.before = secondsLocked(entry);
        entry.since = std::chrono::steady_clock::now();
        entry.stuck = true;
    }
}

void FakeAx::stickFromNowOn(bool on)
{
    std::lock_guard<std::mutex> locker(lock);
    stickNew = on;
    for (auto& [voice, entry] : voices) {
        entry.before = secondsLocked(entry);
        entry.since = std::chrono::steady_clock::now();
        entry.stuck = on;
    }
}

void FakeAx::setSpeed(double times)
{
    std::lock_guard<std::mutex> locker(lock);
    for (auto& [voice, entry] : voices) {
        entry.before = secondsLocked(entry);
        entry.since = std::chrono::steady_clock::now();
    }
    speed = times;
}

int16_t FakeAx::volumeDelta(const AXVoice* voice)
{
    std::lock_guard<std::mutex> locker(lock);
    auto* entry = find(voice);
    return entry ? entry->delta : 0;
}

uint32_t FakeAx::srcType(const AXVoice* voice)
{
    std::lock_guard<std::mutex> locker(lock);
    auto* entry = find(voice);
    return entry ? entry->srcType : 0;
}

uint16_t FakeAx::drcVolume(const AXVoice* voice, unsigned side)
{
    std::lock_guard<std::mutex> locker(lock);
    auto* entry = find(voice);
    return entry && side < 2 ? entry->drc[side] : 0;
}

uint16_t FakeAx::tvChannelVolume(const AXVoice* voice, unsigned channel)
{
    std::lock_guard<std::mutex> locker(lock);
    auto* entry = find(voice);
    if (!entry || channel >= 6)
        return 0;
    return channel < 2 ? entry->tv[channel] : entry->tvRest[channel - 2];
}

unsigned FakeAx::stateSection(const AXVoice* voice)
{
    std::lock_guard<std::mutex> locker(lock);
    auto* entry = find(voice);
    return entry ? entry->section : 0;
}

void FakeAx::setTvMode(uint32_t mode, bool fails)
{
    std::lock_guard<std::mutex> locker(lock);
    tvMode = mode;
    tvModeFails = fails;
}

void FakeAx::frames(unsigned count)
{
    for (unsigned frame = 0; frame < count; ++frame) {
        std::vector<AXFrameCallback> callbacks;
        {
            std::lock_guard<std::mutex> locker(lock);
            for (auto& [voice, entry] : voices) {
                if (entry.playing)
                    entry.volume = static_cast<uint16_t>(entry.volume + entry.delta * 144);
                entry.history.push_back(entry.volume);
            }
            callbacks = frameCallbacks;
        }
        for (auto callback : callbacks)
            callback();
    }
}

std::vector<uint16_t> FakeAx::volumes(const AXVoice* voice)
{
    std::lock_guard<std::mutex> locker(lock);
    auto* entry = find(voice);
    return entry ? entry->history : std::vector<uint16_t>();
}

void FakeAx::clearVolumes()
{
    std::lock_guard<std::mutex> locker(lock);
    for (auto& [voice, entry] : voices)
        entry.history.clear();
}

const AXVoice* FakeAx::voiceAt(size_t index)
{
    std::lock_guard<std::mutex> locker(lock);
    std::vector<const AXVoice*> out;
    for (auto& [voice, entry] : voices)
        out.push_back(voice);
    std::sort(out.begin(), out.end(), [](const AXVoice* a, const AXVoice* b) { return a->index < b->index; });
    return index < out.size() ? out[index] : nullptr;
}

#if defined(__SANITIZE_THREAD__)
#define FAKE_AX_THREAD_SANITIZER 1
#elif defined(__has_feature)
#if __has_feature(thread_sanitizer)
#define FAKE_AX_THREAD_SANITIZER 1
#endif
#endif

uint64_t FakeAx::readPlaying()
{
    std::lock_guard<std::mutex> locker(lock);
    uint64_t sum = 0;
#ifdef FAKE_AX_THREAD_SANITIZER
    // The DSP reads frames the writer has moved past, which the thread sanitizer can't tell from a
    // race, so its build leaves the samples alone and the address sanitizer's build reads them.
    return sum;
#endif
    for (auto& [voice, entry] : voices) {
        if (!entry.playing || !entry.data)
            continue;
        for (uint32_t frame = 0; frame < entry.frames; ++frame)
            sum += static_cast<uint16_t>(entry.data[frame]);
    }
    return sum;
}
