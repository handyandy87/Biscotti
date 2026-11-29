#include "UiSoundBank.h"

#include "SoundTail.h"

#include "audio/Layout.h"
#include "audio/Output.h"
#include "audio/Protect.h"
#include "audio/Voices.h"

#include <coreinit/cache.h>
#include <coreinit/debug.h>
#include <sndcore2/device.h>
#include <sndcore2/core.h>
#include <sndcore2/voice.h>
#ifdef __WIIU__
#include <coreinit/alarm.h>
#include <coreinit/core.h>
#include <coreinit/memorymap.h>
#include <coreinit/time.h>
#endif

#include <algorithm>
#include <cmath>
#include <cstdlib>
#include <cstring>
#include <malloc.h>

namespace Present {

namespace {

// A play's end line waits this long past the sound, so a gap that started in it has ended and
// been stamped.
constexpr uint32_t kTraceWaitMicros = 250000;

#ifdef __WIIU__
// The trace's alarm, every 1 ms on the core that loads the sounds. Alarms outrank every app thread,
// so one that comes over 8 ms late was held off with interrupts off, and the code it interrupted
// then is where they came back on.
constexpr uint32_t kHoldMicros = 8000;
OSAlarm holdAlarm;
bool holdAlarmSet = false;
SoundTrace::Holds holds;

bool readable(uint32_t address, uint32_t& word)
{
    if (address < 0x10000000 || address > 0x50000000 - 4)
        return false;
    word = *reinterpret_cast<const volatile uint32_t*>(address);
    return true;
}

void holdTick(OSAlarm*, OSContext* context)
{
    if (!holds.tick(Media::Audio::Output::micros(), kHoldMicros))
        return;
    SoundTrace::Hold& hold = holds.pending();
    uint32_t address = reinterpret_cast<uint32_t>(context);
    if (!(address & 7) && address >= 0x10000000 && address + sizeof(OSContext) <= 0x50000000) {
        hold.where = context->srr0;
        hold.lr = context->lr;
        SoundTrace::walk(context->gpr[1], readable, hold.callers, 4);
    }
    holds.keep(hold);
}
#endif

} // namespace

struct UiSoundBank::Taken {
    // Null after AX took some back and none could be taken again.
    std::unique_ptr<Media::Audio::Voices::Source> source;
    Media::Audio::Row row;
    unsigned voices { 0 };
};

UiSoundBank::UiSoundBank() = default;

UiSoundBank::~UiSoundBank()
{
#ifdef __WIIU__
    if (holdAlarmSet) {
        OSCancelAlarm(&holdAlarm);
        holdAlarmSet = false;
    }
#endif
    // Voices AX took back may be someone else's by now, so they're left alone.
    if (m_taken && m_taken->source && !m_taken->source->takenBack()) {
        for (unsigned index = 0; index < m_taken->source->count(); ++index) {
            AXVoice* voice = m_taken->source->voice(index);
            int32_t held = Media::Audio::Protect::voiceBegin(voice);
            AXSetVoiceState(voice, AX_VOICE_STATE_STOPPED);
            if (held > 0)
                Media::Audio::Protect::voiceEnd(voice);
        }
    }
    m_taken.reset();
    free(m_samples);
}

bool UiSoundBank::load(const std::vector<std::string>& names, const std::function<const Asset*(const std::string&)>& find, std::string& why,
    bool tail, unsigned voices, const char* who, int keepEnd)
{
    // Each sound's samples start on a 64-byte line, in one block the voices read straight from. With
    // tail, zeros follow each one and its last few milliseconds fade out.
    m_tail = tail;
    m_sounds.assign(names.size(), Loaded());
    std::vector<const Asset*> found(names.size(), nullptr);
    size_t frames = 0;
    for (size_t index = 0; index < names.size(); ++index) {
        const Asset* sound = find(names[index]);
        if (!sound || !sound->rate || sound->samples.empty())
            continue;
        found[index] = sound;
        frames += SoundTail::blockFrames(sound->samples.size(), tail);
    }
    if (!frames) {
        why = "no sounds were read";
        return false;
    }
    m_samples = static_cast<int16_t*>(memalign(0x40, frames * 2));
    if (!m_samples) {
        why = "no memory for them";
        return false;
    }
    memset(m_samples, 0, frames * 2);
    size_t at = 0;
    for (size_t index = 0; index < names.size(); ++index) {
        const Asset* sound = found[index];
        if (!sound)
            continue;
        memcpy(m_samples + at, sound->samples.data(), sound->samples.size() * 2);
        m_sounds[index] = { m_samples + at, static_cast<uint32_t>(sound->samples.size()), sound->rate, false };
        // A looping sound repeats over its end, so it keeps it.
        if (tail && static_cast<int>(index) != keepEnd) {
            SoundTail::fadeOut(m_samples + at, m_sounds[index].frames, sound->rate);
            m_sounds[index].faded = true;
        }
        at += SoundTail::blockFrames(sound->samples.size(), tail);
    }
    m_size = frames * 2;
    DCFlushRange(m_samples, m_size);
    Media::Audio::Output::start(who);
    auto source = Media::Audio::Voices::shared().take(std::clamp(voices, 1u, kMaxVoices), why);
    if (!source)
        return false;
    m_taken = std::make_unique<Taken>();
    m_taken->source = std::move(source);
    m_taken->voices = std::clamp(voices, 1u, kMaxVoices);
    m_taken->row = Media::Audio::Layout::standard(1).rows(Media::Audio::Output::tvMode(), false)[0];
    if (SoundTrace::wanted())
        traceLoad();
    return true;
}

int UiSoundBank::count() const
{
    int count = 0;
    for (auto& sound : m_sounds)
        count += sound.frames != 0;
    return count;
}

double UiSoundBank::milliseconds(int which) const
{
    if (which < 0 || which >= static_cast<int>(m_sounds.size()))
        return 0;
    const Loaded& sound = m_sounds[which];
    return sound.rate ? sound.frames * 1000.0 / sound.rate : 0;
}

const int16_t* UiSoundBank::samples(int which) const
{
    return which >= 0 && which < static_cast<int>(m_sounds.size()) ? m_sounds[which].samples : nullptr;
}

uint32_t UiSoundBank::frames(int which) const
{
    return which >= 0 && which < static_cast<int>(m_sounds.size()) ? m_sounds[which].frames : 0;
}

uint32_t UiSoundBank::rate(int which) const
{
    return which >= 0 && which < static_cast<int>(m_sounds.size()) ? m_sounds[which].rate : 0;
}

bool UiSoundBank::play(int which, double rate, bool gamePadOnly, float volume)
{
    return start(which, rate, volume, !gamePadOnly, true, 0, 0);
}

bool UiSoundBank::play(int which, double rate, float volume, bool tv, uint8_t remotes, float remoteVolume)
{
    return start(which, rate, volume, tv, tv, remotes, remoteVolume);
}

bool UiSoundBank::playOn(int which, float volume, bool tv, bool gamePad)
{
    if (!tv && !gamePad)
        return false;
    return start(which, 1, volume, tv, gamePad, 0, 0);
}

bool UiSoundBank::haveVoices()
{
    // A user section an AXUserEnd in an AX frame left open on this thread holds every voice set up
    // on it still, so it's closed first.
    unsigned closed = Media::Audio::Voices::shared().closeLeftOpen();
    if (closed)
        OSReport("sounds: %u AX user sections were left open on this thread, closed\n", closed);
    uint32_t lost = m_taken->source ? m_taken->source->takenBack() : 0;
    if (m_taken->source && !lost)
        return true;
    // Voices AX took back go to whoever took them, never stolen back. The rest go back too and the
    // bank takes a new set, so its sounds play again.
    bool first = m_taken->source != nullptr;
    unsigned had = first ? static_cast<unsigned>(m_taken->source->count()) : m_taken->voices;
    m_taken->source.reset();
    std::string why;
    m_taken->source = Media::Audio::Voices::shared().take(m_taken->voices, why);
    m_loopVoice = -1;
    m_next = 0;
    for (unsigned index = 0; index < kMaxVoices; ++index) {
        m_remoteVoice[index] = false;
        m_onVoice[index] = -1;
    }
    if (first)
        OSReport("sounds: AX took back %u of the bank's %u voices, %s%s\n", static_cast<unsigned>(lost), had,
            m_taken->source ? "so it took new ones" : "and none could be taken again: ", m_taken->source ? "" : why.c_str());
    return m_taken->source != nullptr;
}

bool UiSoundBank::start(int which, double rate, float volume, bool tv, bool drc, uint8_t remotes, float remoteVolume)
{
    if (!m_taken || which < 0 || which >= static_cast<int>(m_sounds.size()))
        return false;
    const Loaded& sound = m_sounds[which];
    if (!sound.frames || !haveVoices())
        return false;
    // With one voice and a loop on it there's nothing to play on.
    if (m_loopVoice >= 0 && m_taken->source->count() < 2)
        return false;
    const unsigned picked = takeVoice();
    AXVoice* voice = m_taken->source->voice(picked);
    int32_t held = Media::Audio::Protect::voiceBegin(voice);
    if (m_trace)
        tracePlay(which, picked, static_cast<uint32_t>(sound.rate * rate + 0.5));
    AXSetVoiceState(voice, AX_VOICE_STATE_STOPPED);
    Media::Audio::Row row = m_taken->row;
    if (!tv)
        row.tv = { };
    if (!drc)
        row.drc = { };
    if (volume < 1) {
        volume = std::max(volume, 0.0f);
        for (float& gain : row.tv)
            gain *= volume;
        for (float& gain : row.drc)
            gain *= volume;
    }
    Media::Audio::Output::once(voice, sound.samples, sound.frames, static_cast<uint32_t>(sound.rate * rate + 0.5), row);
    // One mono channel per remote, on bus 0, 0x8000 for 1. A voice that never went to a remote
    // never gets the calls.
    if (remotes || m_remoteVoice[picked])
        setRemotes(picked, remotes, remoteVolume);
    AXSetVoiceState(voice, AX_VOICE_STATE_PLAYING);
    if (held > 0)
        Media::Audio::Protect::voiceEnd(voice);
    return true;
}

void UiSoundBank::setRemotes(unsigned picked, uint8_t remotes, float remoteVolume)
{
    AXVoice* voice = m_taken->source->voice(picked);
    uint16_t level = static_cast<uint16_t>(std::lrint(std::clamp(remoteVolume, 0.0f, 1.0f) * 0x8000));
    for (uint32_t channel = 0; channel < 4; ++channel) {
        AXVoiceDeviceMixData mix[6] = { };
        if (remotes & (1u << channel))
            mix[0].bus[0].volume = level;
        m_lastRemoteResult = AXSetVoiceDeviceMix(voice, AX_DEVICE_TYPE_CONTROLLER, channel, mix);
    }
    AXSetVoiceRmtOn(voice, remotes ? 1 : 0);
    m_remoteVoice[picked] = remotes != 0;
}

unsigned UiSoundBank::takeVoice()
{
    // An idle voice first, so a long sound isn't cut off while another voice has nothing to play.
    const unsigned count = std::min<unsigned>(m_taken->source->count(), kMaxVoices);
    bool running[kMaxVoices] = { };
    if (m_tail || m_trace || m_loopVoice >= 0) {
        for (unsigned index = 0; index < count; ++index)
            running[index] = AXIsVoiceRunning(m_taken->source->voice(index));
    }
    // The loop's voice stays the loop's for as long as it's looping, so the pick goes round it: with
    // two voices that leaves the other one, idle or not.
    unsigned picked = SoundTail::pickVoice(running, count, m_next % count);
    if (m_loopVoice >= 0 && count > 1 && picked == static_cast<unsigned>(m_loopVoice))
        picked = (picked + 1) % count;
    m_next = picked + 1;
    m_lastVoice = picked;
    m_lastCut = running[picked];
    return picked;
}

bool UiSoundBank::loop(int which, double fromMs, bool gamePadOnly)
{
    if (!m_taken || which < 0 || which >= static_cast<int>(m_sounds.size()))
        return false;
    const Loaded& sound = m_sounds[which];
    if (!sound.frames || !haveVoices())
        return false;
    stopLoop();
    const unsigned picked = takeVoice();
    AXVoice* voice = m_taken->source->voice(picked);
    const SoundTail::LoopRegion region = SoundTail::loopRegion(sound.frames, sound.rate, fromMs, m_tail, sound.faded);
    int32_t held = Media::Audio::Protect::voiceBegin(voice);
    AXSetVoiceState(voice, AX_VOICE_STATE_STOPPED);
    Media::Audio::Row row = m_taken->row;
    if (gamePadOnly)
        row.tv = { };
    Media::Audio::Output::loop(voice, sound.samples, sound.frames, sound.rate, row, region.start, region.end);
    // A loop never goes to a remote, so a voice that did has its remote mix cleared.
    if (m_remoteVoice[picked])
        setRemotes(picked, 0, 0);
    AXSetVoiceState(voice, AX_VOICE_STATE_PLAYING);
    if (held > 0)
        Media::Audio::Protect::voiceEnd(voice);
    m_loopVoice = static_cast<int>(picked);
    m_loopRate = sound.rate;
    OSReport("%s\n", SoundTail::loopLine(soundLabel(which), picked, region).c_str());
    return true;
}

uint32_t UiSoundBank::axFrames()
{
    return Media::Audio::Output::axFrames();
}

int64_t UiSoundBank::loopOffset() const
{
    if (m_loopVoice < 0 || !m_taken || !m_taken->source || m_taken->source->takenBack())
        return -1;
    AXVoiceOffsets offsets { };
    AXGetVoiceOffsets(m_taken->source->voice(static_cast<unsigned>(m_loopVoice)), &offsets);
    return static_cast<int64_t>(offsets.currentOffset);
}

void UiSoundBank::stopLoop()
{
    if (m_loopVoice < 0)
        return;
    // Voices AX took back may be someone else's by now, so they're left alone.
    if (m_taken && m_taken->source && !m_taken->source->takenBack()) {
        AXVoice* voice = m_taken->source->voice(static_cast<unsigned>(m_loopVoice));
        int32_t held = Media::Audio::Protect::voiceBegin(voice);
        AXSetVoiceState(voice, AX_VOICE_STATE_STOPPED);
        if (held > 0)
            Media::Audio::Protect::voiceEnd(voice);
    }
    m_loopVoice = -1;
}

void UiSoundBank::traceLoad()
{
    m_trace = true;
    m_checks.assign(m_sounds.size(), 0);
    m_peaks.assign(m_sounds.size(), 0);
    for (int index = 0; index < static_cast<int>(m_sounds.size()); ++index) {
        const Loaded& sound = m_sounds[index];
        m_checks[index] = sound.frames ? SoundTrace::check(sound.samples, sound.frames) : 0;
        m_peaks[index] = sound.frames ? SoundTrace::peak(sound.samples, sound.frames) : 0;
    }
    char line[256];
    uintptr_t first = reinterpret_cast<uintptr_t>(m_samples);
    uintptr_t last = first + m_size - 1;
#ifdef __WIIU__
    uint32_t physicalFirst = OSEffectiveToPhysical(first);
    uint32_t physicalLast = OSEffectiveToPhysical(last);
    // AX reads a voice's samples from one 512 MiB block.
    bool oneBlock = physicalFirst >> 29 == physicalLast >> 29;
    int core = static_cast<int>(OSGetCoreId());
    OSCreateAlarmEx(&holdAlarm, "sound trace");
    OSTime interval = OSMillisecondsToTicks(1);
    holdAlarmSet = OSSetPeriodicAlarm(&holdAlarm, OSGetTime() + interval, interval, holdTick);
    snprintf(line, sizeof(line), "on, block 0x%08x to 0x%08x, physical 0x%08x to 0x%08x, %s; a 1 ms alarm on core %d%s, holdTick at 0x%08x",
        static_cast<unsigned>(first), static_cast<unsigned>(last), static_cast<unsigned>(physicalFirst), static_cast<unsigned>(physicalLast),
        oneBlock ? "in one 512 MiB block" : "across two 512 MiB blocks", core, holdAlarmSet ? "" : " didn't set",
        static_cast<unsigned>(reinterpret_cast<uintptr_t>(&holdTick)));
#else
    snprintf(line, sizeof(line), "on, block of %u bytes", static_cast<unsigned>(last - first + 1));
#endif
    m_traceStart = line;
}

// Before the voice is set up: what it was doing, how the SRC gets set, whether the clip in memory
// still matches load's, and how loud it can get with the other voice's sound.
void UiSoundBank::tracePlay(int which, unsigned picked, uint32_t sampleRate)
{
    const int index = static_cast<int>(which);
    const Loaded& sound = m_sounds[index];
    AXVoice* voice = m_taken->source->voice(picked);
    char was[96];
    if (m_onVoice[picked] < 0)
        snprintf(was, sizeof(was), "unused till now");
    else if (m_lastCut) {
        AXVoiceOffsets offsets { };
        AXGetVoiceOffsets(voice, &offsets);
        snprintf(was, sizeof(was), "still playing %s at frame %u of %u, cut", soundLabel(m_onVoice[picked]),
            static_cast<unsigned>(offsets.currentOffset), static_cast<unsigned>(m_sounds[m_onVoice[picked]].frames));
    } else
        snprintf(was, sizeof(was), "idle after %s, state %u", soundLabel(m_onVoice[picked]), static_cast<unsigned>(voice->state));
    char src[64];
    if (sampleRate == AXGetInputSamplesPerSec())
        snprintf(src, sizeof(src), "no SRC at %u Hz", static_cast<unsigned>(sampleRate));
    else
        snprintf(src, sizeof(src), "SRC type %u ratio %.4f for %u Hz", static_cast<unsigned>(Media::Audio::Output::srcType(false)),
            static_cast<double>(sampleRate) / AXGetInputSamplesPerSec(), static_cast<unsigned>(sampleRate));
    uint32_t now = SoundTrace::check(sound.samples, sound.frames);
    char clip[64];
    if (now == m_checks[index])
        snprintf(clip, sizeof(clip), "clip ends as loaded");
    else
        snprintf(clip, sizeof(clip), "clip ends CHANGED, 0x%08x at load, 0x%08x now", static_cast<unsigned>(m_checks[index]), static_cast<unsigned>(now));
    char pair[96] = "";
    unsigned other = (picked + 1) % m_taken->source->count();
    if (m_onVoice[other] >= 0 && AXIsVoiceRunning(m_taken->source->voice(other))) {
        float gain = 0;
        for (float channel : m_taken->row.tv)
            gain = std::max(gain, channel);
        for (float channel : m_taken->row.drc)
            gain = std::max(gain, channel);
        snprintf(pair, sizeof(pair), ", with %s on voice %u the two peak at %.0f of 32767 at most", soundLabel(m_onVoice[other]), other,
            (m_peaks[index] + m_peaks[m_onVoice[other]]) * gain);
    }
    char line[400];
    snprintf(line, sizeof(line), "%s on voice %u, %s, %s, %s%s", soundLabel(which), picked, was, src, clip, pair);
    m_traceLine = line;
    m_onVoice[picked] = index;
    uint32_t start = Media::Audio::Output::micros();
    uint32_t length = static_cast<uint32_t>(sound.frames * 1000000.0 / std::max<uint32_t>(1, sampleRate));
    m_plays.push_back({ index, picked, start, start + length });
}

std::vector<std::string> UiSoundBank::traceDue()
{
    std::vector<std::string> lines;
    if (!m_trace)
        return lines;
    char line[256];
#ifdef __WIIU__
    for (const SoundTrace::Hold& hold : holds.take()) {
        const char* during = "";
        for (const SoundTrace::Play& play : m_plays) {
            if (static_cast<int32_t>(hold.at - play.start) > 0 && static_cast<int32_t>(hold.at - hold.micros - play.end) < 0)
                during = soundLabel(play.sound);
        }
        snprintf(line, sizeof(line), "core held %u.%u ms%s%s, ended at 0x%08x, lr 0x%08x, callers 0x%08x 0x%08x 0x%08x 0x%08x",
            static_cast<unsigned>(hold.micros / 1000), static_cast<unsigned>(hold.micros / 100 % 10), *during ? " while playing " : "", during,
            static_cast<unsigned>(hold.where), static_cast<unsigned>(hold.lr), static_cast<unsigned>(hold.callers[0]),
            static_cast<unsigned>(hold.callers[1]), static_cast<unsigned>(hold.callers[2]), static_cast<unsigned>(hold.callers[3]));
        lines.push_back(line);
    }
#endif
    std::vector<SoundTrace::Play> waiting;
    uint32_t now = Media::Audio::Output::micros();
    for (const SoundTrace::Play& play : m_plays) {
        if (static_cast<int32_t>(now - play.end - kTraceWaitMicros) < 0) {
            waiting.push_back(play);
            continue;
        }
        Media::Audio::Output::FrameGaps gaps = Media::Audio::Output::frameGaps(play.start, play.end);
        snprintf(line, sizeof(line), "%s on voice %u over after %u ms, %u AX frame gaps over 6 ms while it played%s",
            soundLabel(play.sound), play.voice, static_cast<unsigned>((play.end - play.start) / 1000),
            static_cast<unsigned>(gaps.count), gaps.count ? "" : ", clean");
        if (gaps.count)
            snprintf(line + strlen(line), sizeof(line) - strlen(line), ", the longest %u.%u ms",
                static_cast<unsigned>(gaps.worstMicros / 1000), static_cast<unsigned>(gaps.worstMicros / 100 % 10));
        lines.push_back(line);
    }
    m_plays.swap(waiting);
    return lines;
}

const char* UiSoundBank::soundLabel(int sound) const
{
    const char* label = m_name ? m_name(sound) : nullptr;
    return label ? label : "sound";
}

void UiSoundBank::nameSounds(std::function<const char*(int)> name)
{
    m_name = std::move(name);
}

} // namespace Present
