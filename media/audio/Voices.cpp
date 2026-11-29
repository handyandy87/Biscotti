// The allocator in Voices.h.

#include "Voices.h"

#include "Imports.h"
#include "Layout.h"
#include "Output.h"
#include "Protect.h"

#include <coreinit/debug.h>
#include <sndcore2/core.h>
#include <sndcore2/voice.h>
#ifdef __WIIU__
#include <proc_ui/procui.h>
#endif

#include <algorithm>
#include <atomic>
#include <chrono>
#include <cstdlib>
#include <thread>

namespace Media::Audio {

// A source's voices, the level it wants and where a ramp to it has got. The source's thread fills
// it and sets target, and the frame callback does the rest.
struct VoiceRamp {
    enum : uint32_t { Free, Taken, Idle, Busy };
    // Free, Taken while the source's thread fills it or empties it, Idle for the callback to use,
    // Busy while the callback is in it.
    std::atomic<uint32_t> state { Free };
    std::atomic<uint32_t> target { 0x8000 };
    // Set when AX takes one of the voices back for someone else, and the callback leaves them be.
    std::atomic<bool> lost { false };
    AXVoice* voices[Layout::kMaxVoices] { };
    unsigned count { 0 };
    // The callback's own: the level the voices had at the start of this frame, the ramp's ends,
    // the frames it has left, and whether the last frame's delta still has to go back to 0.
    uint16_t level { 0x8000 };
    uint16_t from { 0x8000 };
    uint16_t to { 0x8000 };
    unsigned left { 0 };
    bool settle { false };
};

// One voice's context for AX's callback: set when AX takes that voice back, and the ramp told so the
// frame callback leaves its voices be.
struct VoiceLoss {
    std::atomic<bool> taken { false };
    VoiceRamp* ramp { nullptr };
};

namespace {

// Below AX's own top priority, so a system sound can still take one.
constexpr uint32_t kPriority = 31;

// How long a release waits for the playing sources' threads to stop their voices.
constexpr auto kReleaseWait = std::chrono::milliseconds(100);

#ifdef __WIIU__
// ProcUI runs release callbacks highest priority first. The early one goes ahead of the hardware
// decoder's (110), which can wait seconds for a call that's stuck, and the paint workers' (105).
constexpr uint32_t kEarlyReleasePriority = 115;
constexpr uint32_t kReleasePriority = 100;
#endif

// AUDIO_RELEASE_STOP=0 leaves the stop at a release to each source's thread. Read at each release.
bool releaseStops()
{
    const char* value = getenv("AUDIO_RELEASE_STOP");
    return !value || atoi(value) != 0;
}

void voiceTaken(void* context)
{
    auto* loss = static_cast<VoiceLoss*>(context);
    if (!loss)
        return;
    loss->taken = true;
    if (loss->ramp)
        loss->ramp->lost = true;
}

// One for each source that can play at once; a source past them sets its level itself.
constexpr size_t kRamps = 32;
VoiceRamp ramps[kRamps];

void setVe(VoiceRamp& ramp, uint16_t volume, int16_t delta)
{
    AXVoiceVeData data { volume, delta };
    for (unsigned index = 0; index < ramp.count; ++index)
        AXSetVoiceVe(ramp.voices[index], &data);
}

// AX's frame callback. AX adds a voice's Ve delta to its volume every sample and keeps the result,
// so a ramp sets the level and delta afresh each frame and puts the delta back to 0 the frame
// after it arrives. Stopped voices get the level at once. Nothing here blocks.
void rampFrame()
{
    uint32_t samples = std::max<uint32_t>(1, AXGetInputSamplesPerFrame());
    for (auto& ramp : ramps) {
        uint32_t idle = VoiceRamp::Idle;
        if (!ramp.state.compare_exchange_strong(idle, VoiceRamp::Busy))
            continue;
        if (ramp.lost) {
            ramp.state = VoiceRamp::Idle;
            continue;
        }
        auto target = static_cast<uint16_t>(ramp.target.load());
        bool playing = ramp.voices[0]->state == AX_VOICE_STATE_PLAYING;
        if (target != ramp.to) {
            ramp.from = ramp.level;
            ramp.to = target;
            ramp.left = Voices::Source::kRampFrames;
        }
        if (ramp.left && !playing) {
            ramp.left = 0;
            ramp.level = ramp.to;
            ramp.settle = true;
        }
        if (ramp.left) {
            --ramp.left;
            unsigned done = Voices::Source::kRampFrames - ramp.left;
            int next = ramp.from + (static_cast<int>(ramp.to) - ramp.from) * static_cast<int>(done)
                / static_cast<int>(Voices::Source::kRampFrames);
            // Rounded toward 0, so a frame never goes past where it's headed.
            int delta = (next - static_cast<int>(ramp.level)) / static_cast<int>(samples);
            setVe(ramp, ramp.level, static_cast<int16_t>(delta));
            ramp.level = static_cast<uint16_t>(next);
            ramp.settle = true;
        } else if (ramp.settle) {
            setVe(ramp, ramp.level, 0);
            ramp.settle = false;
        }
        ramp.state = VoiceRamp::Idle;
    }
}

// AUDIO_GAIN_RAMP=0 turns the ramps off, and every gain change steps and AX has no callback of
// ours. On when unset. Read at each take, so a check can switch it between sources.
bool rampsOn()
{
    const char* value = getenv("AUDIO_GAIN_RAMP");
    return !value || !*value || atoi(value) != 0;
}

// Ramps claimed, and whether the callback is registered. Both under Voices' lock. The callback is
// in AX only while a ramp is claimed, so with every source gone AX runs nothing of ours.
unsigned rampsClaimed = 0;
bool callbackRegistered = false;

VoiceRamp* claimRamp()
{
    if (!rampsOn())
        return nullptr;
    if (!callbackRegistered) {
        if (AXRegisterAppFrameCallback(rampFrame) != AX_RESULT_SUCCESS) {
            OSReport("audio: no frame callback, gain changes step\n");
            return nullptr;
        }
        callbackRegistered = true;
        OSReport("audio: gain ramps on, frame callback registered\n");
    }
    for (auto& ramp : ramps) {
        uint32_t free = VoiceRamp::Free;
        if (ramp.state.compare_exchange_strong(free, VoiceRamp::Taken)) {
            ramp.count = 0;
            ramp.target = 0x8000;
            ramp.level = ramp.from = ramp.to = 0x8000;
            ramp.left = 0;
            ramp.settle = false;
            ramp.lost = false;
            ++rampsClaimed;
            return &ramp;
        }
    }
    return nullptr;
}

// Takes the ramp back from the callback, waiting out a frame that's in it. One the callback never
// had is Taken already. The last one out takes the callback out of AX.
void releaseRamp(VoiceRamp& ramp)
{
    while (true) {
        uint32_t idle = VoiceRamp::Idle;
        if (ramp.state.compare_exchange_strong(idle, VoiceRamp::Taken) || idle == VoiceRamp::Taken)
            break;
        std::this_thread::yield();
    }
    ramp.count = 0;
    ramp.state = VoiceRamp::Free;
    if (rampsClaimed && !--rampsClaimed && callbackRegistered) {
        AXDeregisterAppFrameCallback(rampFrame);
        callbackRegistered = false;
        OSReport("audio: no source left, frame callback deregistered\n");
    }
}

#ifdef __WIIU__
uint32_t releasedEarly(void*)
{
    Voices::shared().foregroundReleasedEarly();
    return 0;
}

uint32_t released(void*)
{
    Voices::shared().foregroundReleased();
    return 0;
}

uint32_t acquired(void*)
{
    Voices::shared().foregroundAcquired();
    return 0;
}
#endif

// Every voice in the same AX frame. A Begin that never got through has no End.
void setStates(const std::vector<AXVoice*>& voices, bool playing)
{
    bool section = Protect::userBegin() > 0;
    for (auto* voice : voices) {
        bool held = Protect::voiceBegin(voice) > 0;
        AXSetVoiceState(voice, playing ? AX_VOICE_STATE_PLAYING : AX_VOICE_STATE_STOPPED);
        if (held)
            Protect::voiceEnd(voice);
    }
    if (section)
        Protect::userEnd();
}

} // namespace

Voices& Voices::shared()
{
    static Voices voices;
    return voices;
}

Voices::Voices()
{
#ifdef __WIIU__
    // ProcUI can't give a callback back, so they stay for the process, like the allocator.
    ProcUIRegisterCallback(PROCUI_CALLBACK_RELEASE, releasedEarly, nullptr, kEarlyReleasePriority);
    ProcUIRegisterCallback(PROCUI_CALLBACK_RELEASE, released, nullptr, kReleasePriority);
    ProcUIRegisterCallback(PROCUI_CALLBACK_ACQUIRE, acquired, nullptr, kReleasePriority);
#endif
}

std::unique_ptr<Voices::Source> Voices::take(unsigned count, std::string& error)
{
    Output::start("a voice source");
    std::lock_guard<std::mutex> locker(m_lock);
    VoiceRamp* ramp = count && count <= Layout::kMaxVoices ? claimRamp() : nullptr;
    std::vector<AXVoice*> voices;
    std::vector<std::unique_ptr<VoiceLoss>> losses;
    for (unsigned index = 0; index < count; ++index) {
        losses.push_back(std::make_unique<VoiceLoss>());
        losses.back()->ramp = ramp;
        AXVoice* voice = AXAcquireVoice(kPriority, voiceTaken, losses.back().get());
        if (!voice) {
            for (auto* taken : voices)
                AXFreeVoice(taken);
            if (ramp)
                releaseRamp(*ramp);
            error = "no free voice";
            return nullptr;
        }
        voices.push_back(voice);
    }
    if (ramp) {
        for (auto* voice : voices)
            ramp->voices[ramp->count++] = voice;
        ramp->state = VoiceRamp::Idle;
    }
    std::unique_ptr<Source> source(new Source(*this, std::move(voices), std::move(losses), ramp));
    m_sources.push_back(source.get());
    return source;
}

void Voices::giveBack(Source& source)
{
    std::lock_guard<std::mutex> locker(m_lock);
    // A voice AX took back may be someone else's by now.
    if (source.m_ramp)
        releaseRamp(*source.m_ramp);
    source.m_ramp = nullptr;
    std::vector<AXVoice*> mine;
    for (size_t index = 0; index < source.m_voices.size(); ++index) {
        if (!source.m_losses[index]->taken)
            mine.push_back(source.m_voices[index]);
    }
    if (!mine.empty()) {
        setStates(mine, false);
        for (auto* voice : mine)
            AXFreeVoice(voice);
    }
    source.m_voices.clear();
    source.m_running = false;
    m_sources.erase(std::remove(m_sources.begin(), m_sources.end(), &source), m_sources.end());
    m_changed.notify_all();
}

void Voices::foregroundReleasedEarly()
{
    if (!releaseStops())
        return;
    std::lock_guard<std::mutex> locker(m_lock);
    m_foreground = false;
    unsigned sources = 0;
    unsigned voices = 0;
    for (auto* source : m_sources) {
        if (!source->m_running)
            continue;
        setStates(source->keptVoices(), false);
        source->m_running = false;
        source->m_held = source->m_wanted;
        ++sources;
        voices += static_cast<unsigned>(source->m_voices.size());
    }
    if (sources)
        OSReport("audio: the release stopped %u voices of %u sources at once\n", voices, sources);
    m_changed.notify_all();
}

void Voices::foregroundReleased()
{
    std::unique_lock<std::mutex> locker(m_lock);
    m_foreground = false;
    auto stopped = [this] {
        return std::none_of(m_sources.begin(), m_sources.end(), [](Source* source) { return source->m_running; });
    };
    if (!m_changed.wait_for(locker, kReleaseWait, stopped)) {
        size_t playing = std::count_if(m_sources.begin(), m_sources.end(), [](Source* source) { return source->m_running; });
        OSReport("audio: %u sources still playing 100 ms after the release\n", static_cast<unsigned>(playing));
    }
}

void Voices::foregroundAcquired()
{
    std::lock_guard<std::mutex> locker(m_lock);
    m_foreground = true;
    m_changed.notify_all();
}

unsigned Voices::closeLeftOpen()
{
    std::lock_guard<std::mutex> locker(m_lock);
    return Protect::closeLeftOpen();
}

bool Voices::foreground() const
{
    std::lock_guard<std::mutex> locker(m_lock);
    return m_foreground;
}

size_t Voices::sources() const
{
    std::lock_guard<std::mutex> locker(m_lock);
    return m_sources.size();
}

size_t Voices::voices() const
{
    std::lock_guard<std::mutex> locker(m_lock);
    size_t count = 0;
    for (auto* source : m_sources)
        count += source->m_voices.size();
    return count;
}

Voices::Source::Source(Voices& owner, std::vector<AXVoice*> voices, std::vector<std::unique_ptr<VoiceLoss>> losses, VoiceRamp* ramp)
    : m_owner(owner)
    , m_voices(std::move(voices))
    , m_ramp(ramp)
    , m_losses(std::move(losses))
{
}

Voices::Source::~Source()
{
    m_owner.giveBack(*this);
}

void Voices::Source::setGain(float gain)
{
    std::lock_guard<std::mutex> locker(m_owner.m_lock);
    m_gain = std::clamp(gain, 0.0f, 1.0f);
    applyLocked();
}

void Voices::Source::setMuted(bool muted)
{
    std::lock_guard<std::mutex> locker(m_owner.m_lock);
    m_muted = muted;
    applyLocked();
}

void Voices::Source::play()
{
    std::lock_guard<std::mutex> locker(m_owner.m_lock);
    m_wanted = true;
    applyLocked();
}

void Voices::Source::stop()
{
    std::lock_guard<std::mutex> locker(m_owner.m_lock);
    m_wanted = false;
    m_held = false;
    applyLocked();
}

void Voices::Source::follow()
{
    std::lock_guard<std::mutex> locker(m_owner.m_lock);
    applyLocked();
}

bool Voices::Source::running() const
{
    std::lock_guard<std::mutex> locker(m_owner.m_lock);
    return m_running;
}

bool Voices::Source::wanted() const
{
    std::lock_guard<std::mutex> locker(m_owner.m_lock);
    return m_wanted;
}

std::vector<AXVoice*> Voices::Source::keptVoices() const
{
    std::vector<AXVoice*> kept;
    for (size_t index = 0; index < m_voices.size(); ++index) {
        if (!m_losses[index]->taken)
            kept.push_back(m_voices[index]);
    }
    return kept;
}

uint32_t Voices::Source::takenBack() const
{
    uint32_t count = 0;
    for (auto& loss : m_losses)
        count += loss->taken ? 1 : 0;
    return count;
}

bool Voices::Source::taken(size_t index) const
{
    return index < m_losses.size() && m_losses[index]->taken;
}

void Voices::Source::applyLocked()
{
    auto level = static_cast<uint16_t>(m_muted ? 0 : m_gain * 0x8000);
    if (level != m_level) {
        if (m_ramp) {
            m_ramp->target = level;
        } else {
            AXVoiceVeData volume { level, 0 };
            for (auto* voice : keptVoices()) {
                bool held = Protect::voiceBegin(voice) > 0;
                AXSetVoiceVe(voice, &volume);
                if (held)
                    Protect::voiceEnd(voice);
            }
        }
        m_level = level;
    }
    bool running = m_wanted && m_owner.m_foreground;
    if (running == m_running)
        return;
    setStates(keptVoices(), running);
    m_running = running;
    if (!running && m_wanted) {
        m_held = true;
        OSReport("audio: stopped %u voices for the release\n", static_cast<unsigned>(m_voices.size()));
    } else if (running && m_held) {
        m_held = false;
        OSReport("audio: started %u voices again after the acquire\n", static_cast<unsigned>(m_voices.size()));
    }
    m_owner.m_changed.notify_all();
}

} // namespace Media::Audio
