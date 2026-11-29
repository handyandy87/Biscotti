// The output in AudioOutput.h.

#include "AudioOutput.h"

#include "audio/Output.h"
#include "audio/Protect.h"
#include "audio/RingBlock.h"

#include <coreinit/cache.h>
#include <coreinit/core.h>
#include <coreinit/debug.h>
#include <coreinit/memorymap.h>
#include <sndcore2/core.h>
#include <sndcore2/voice.h>
#ifdef __WIIU__
#include <coreinit/thread.h>
#include <coreinit/time.h>
#endif

#include <algorithm>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <malloc.h>
#ifndef __WIIU__
#include <chrono>
#include <thread>
#endif

namespace Media {

namespace {

// What write() zeroes past the end of what it wrote, so a voice that catches up plays silence
// instead of samples from a lap ago.
constexpr uint32_t kSilenceFrames = 1024;

// Position reads played() logs when it leaves them out, so a run of bad ones doesn't fill the log.
constexpr unsigned kIgnoredLogged = 5;

// How long close() waits between stopping the voices and freeing their rings: a stop takes effect at
// the next AX frame (3 ms), and the DSP may still be reading the frame before it.
constexpr unsigned kDrainMs = 10;

void sleepMs(unsigned ms)
{
#ifdef __WIIU__
    OSSleepTicks(OSMillisecondsToTicks(ms));
#else
    std::this_thread::sleep_for(std::chrono::milliseconds(ms));
#endif
}

void* ringAllocate(size_t align, size_t bytes)
{
    return memalign(align, bytes);
}

uint32_t ringPhysical(uintptr_t effective)
{
    return OSEffectiveToPhysical(static_cast<uint32_t>(effective));
}

// The rings' addresses for the log, "0x... 0x...".
std::string ringList(const std::vector<int16_t*>& rings)
{
    std::string text;
    char part[24];
    for (auto* ring : rings) {
        snprintf(part, sizeof(part), "%s%p", text.empty() ? "" : " ", static_cast<void*>(ring));
        text += part;
    }
    return text;
}

} // namespace

AudioOutput::~AudioOutput()
{
    close();
}

bool AudioOutput::open(uint32_t sampleRate, uint32_t channels)
{
    if (channels < 1 || channels > 2) {
        close();
        std::lock_guard<std::mutex> locker(m_lock);
        m_error = "only one or two channels";
        return false;
    }
    return open(sampleRate, Audio::Layout::standard(channels));
}

bool AudioOutput::open(uint32_t sampleRate, const Audio::Layout& layout)
{
    std::lock_guard<std::mutex> locker(m_lock);
    closeLocked();
    if (!layout.supported()) {
        m_error = "a channel layout the rows don't cover: " + layout.names();
        return false;
    }
    uint32_t channels = static_cast<uint32_t>(layout.count());
    // Which core started AX matters: its calls are meant to all come from one.
    int initCore = Audio::Output::start("the player's audio");
    bool axWasUp = initCore < 0;
    m_acquireCore = m_setupCore = m_startCore = m_stopCore = -1;
    char voiceCalls[192] = "";
    size_t voiceCallsLength = 0;
    m_sampleRate = sampleRate;
    const char* ringValue = getenv("AUDIO_RING_FRAMES");
    const char* ringNote = nullptr;
    m_ringFrames = ringFramesFor(ringValue, ringNote);
    if (ringNote)
        OSReport("audio: AUDIO_RING_FRAMES=%s %s\n", ringValue, ringNote);
    m_source = Audio::Voices::shared().take(channels, m_error);
    if (!m_source) {
        closeLocked();
        return false;
    }
    m_layout = layout;
    m_tvMode = Audio::Output::tvMode();
    m_lfeMixed = Audio::lfeMixFromEnvironment();
    bool surround = Audio::tvSurroundFromEnvironment();
    m_discrete = layout.discreteFor(m_tvMode, surround);
    auto rows = layout.rows(m_tvMode, m_lfeMixed, surround);
    m_acquireCore = static_cast<int>(OSGetCoreId());
    // Every ring in one allocation, so they all sit in the same 512 MiB block.
    size_t ringBytes = m_ringFrames * sizeof(int16_t);
    auto taken = Audio::RingBlock::take(ringBytes * channels, ringBytes, ringAllocate, free, ringPhysical);
    if (!taken.block) {
        m_error = taken.crossed ? "the ring buffers crossed a 512 MiB block line on every try" : "no memory for the ring buffers";
        closeLocked();
        return false;
    }
    m_block = taken.block;
    memset(m_block, 0, ringBytes * channels);
    DCFlushRange(m_block, ringBytes * channels);
    for (uint32_t channel = 0; channel < channels; ++channel) {
        auto* ring = static_cast<int16_t*>(m_block) + static_cast<size_t>(channel) * m_ringFrames;
        m_rings.push_back(ring);

        AXVoice* voice = m_source->voice(channel);
        int32_t began = Audio::Protect::voiceBegin(voice);
        if (m_setupCore < 0)
            m_setupCore = static_cast<int>(OSGetCoreId());
        Audio::Output::loop(voice, ring, m_ringFrames, sampleRate, rows[channel]);
        int32_t ended = began > 0 ? Audio::Protect::voiceEnd(voice) : began;
        if (voiceCallsLength < sizeof(voiceCalls)) {
            voiceCallsLength += snprintf(voiceCalls + voiceCallsLength, sizeof(voiceCalls) - voiceCallsLength,
                "%svoice %u priority %u renderer %u begin %d end %d", voiceCallsLength ? ", " : "",
                static_cast<unsigned>(voice->index), static_cast<unsigned>(voice->priority),
                static_cast<unsigned>(voice->renderer), static_cast<int>(began), static_cast<int>(ended));
        }
    }
    if (sampleRate == AXGetInputSamplesPerSec())
        ++m_unresampledOpens;
    const char* zero = getenv("AUDIO_RING_ZERO");
    m_zeroPlayed = !zero || atoi(zero) != 0;
    m_guard.start(m_ringFrames);

    char axStart[48];
    if (axWasUp)
        snprintf(axStart, sizeof(axStart), "AX was up already");
    else
        snprintf(axStart, sizeof(axStart), "AX started here on core %d", initCore);
    OSReport("audio: %s, %u Hz on %u, src type %u, %s; cores: acquire %d setup %d\n", axStart, static_cast<unsigned>(sampleRate),
        static_cast<unsigned>(AXGetInputSamplesPerSec()), static_cast<unsigned>(sampleRate == AXGetInputSamplesPerSec() ? 0 : Audio::Output::srcType(true)),
        voiceCalls, m_acquireCore, m_setupCore);
    logRows(rows);

    OSReport("audio: %u rings of %u frames, %u ms, from physical 0x%08x, %s\n", static_cast<unsigned>(m_rings.size()),
        static_cast<unsigned>(m_ringFrames), static_cast<unsigned>(m_ringFrames * 1000ull / sampleRate), static_cast<unsigned>(taken.physical),
        taken.oneBlock ? "in one 512 MiB block" : "across a 512 MiB block line");
    OSReport("audio: open, rings %s, %u bytes each\n", ringList(m_rings).c_str(), static_cast<unsigned>(ringBytes));
    if (taken.oneBlock && taken.tries > 1)
        OSReport("audio: the rings crossed a 512 MiB block line, so they were allocated again, %u tries\n", taken.tries);
    if (!taken.oneBlock)
        OSReport("audio: the rings cross a 512 MiB block line between two rings after %u tries\n", taken.tries);
    return true;
}

void AudioOutput::logRows(const std::vector<Audio::Row>& rows)
{
    const auto& levels = m_layout.levels();
    const char* how = "";
    if (m_tvMode == Audio::TvSurround)
        how = m_discrete ? " to its own channels" : Audio::tvSurroundFromEnvironment() ? " as stereo, the stream has no more" : " as stereo, AUDIO_TV_SURROUND=0";
    // snprintf does the floats, since OSReport's own formatting is the console's.
    char line[256];
    snprintf(line, sizeof(line), "TV mode %u (%s)%s, %u voices for %s, center %.3f surround %.3f from the %s, LFE %s",
        static_cast<unsigned>(m_tvMode), Audio::tvModeName(m_tvMode), how,
        static_cast<unsigned>(rows.size()), m_layout.names().c_str(), levels.center, levels.surround,
        levels.fromStream ? "stream" : "standard", m_discrete ? "on Sub" : m_lfeMixed ? "in" : "out");
    OSReport("audio: %s\n", line);
    if (m_discrete) {
        Audio::TvOrder order = Audio::Output::tvOrder();
        OSReport("audio: TV order %s for L R Ls Rs C Sub%s%s\n", Audio::tvOrderName(order).c_str(), order.note ? ", AUDIO_TV_ORDER " : "",
            order.note ? order.note : "");
    }
    static const char* const slots[] = { "L", "R", "Ls", "Rs", "C", "Sub" };
    std::string text;
    char part[96];
    for (size_t index = 0; index < rows.size(); ++index) {
        if (!m_discrete) {
            snprintf(part, sizeof(part), "%s%s TV %.3f %.3f GamePad %.3f %.3f", index ? ", " : "",
                Audio::channelName(m_layout.channel(index)), rows[index].tv[0], rows[index].tv[1], rows[index].drc[0], rows[index].drc[1]);
            text += part;
            continue;
        }
        snprintf(part, sizeof(part), "%s%s TV", index ? ", " : "", Audio::channelName(m_layout.channel(index)));
        text += part;
        for (size_t slot = 0; slot < rows[index].tv.size(); ++slot) {
            if (!rows[index].tv[slot])
                continue;
            snprintf(part, sizeof(part), " %s %.3f", slots[slot], rows[index].tv[slot]);
            text += part;
        }
        snprintf(part, sizeof(part), " GamePad %.3f %.3f", rows[index].drc[0], rows[index].drc[1]);
        text += part;
    }
    OSReport("audio: rows %s\n", text.c_str());
}

void AudioOutput::close()
{
    std::lock_guard<std::mutex> locker(m_lock);
    closeLocked();
}

void AudioOutput::closeAll(const std::vector<AudioOutput*>& outputs)
{
    bool hadVoices = false;
    for (AudioOutput* output : outputs) {
        std::lock_guard<std::mutex> locker(output->m_lock);
        hadVoices = (output->m_source && output->m_source->count() && !output->m_rings.empty()) || hadVoices;
        output->m_source.reset();
    }
    if (hadVoices && AXIsInit())
        sleepMs(kDrainMs);
    // Voices started again since the wait get closeLocked()'s own.
    for (AudioOutput* output : outputs)
        output->close();
}

void AudioOutput::closeLocked()
{
    bool hadVoices = m_source && m_source->count();
    // Stops the voices and gives them back to AX before their rings go.
    m_source.reset();
    if (!m_rings.empty()) {
        std::vector<int16_t*> rings;
        rings.swap(m_rings);
        bool drained = hadVoices && AXIsInit();
        if (drained)
            sleepMs(kDrainMs);
        OSReport("audio: close, voices stopped%s, freeing rings %s, %u bytes each\n", drained ? ", drained" : "",
            ringList(rings).c_str(), static_cast<unsigned>(m_ringFrames * sizeof(int16_t)));
        free(m_block);
        m_block = nullptr;
    }
    m_written = 0;
    m_position.restart();
    m_underruns = 0;
    m_lastPlayed = 0;
    m_lossLogged = false;
    m_playing = false;
}

uint64_t AudioOutput::played()
{
    std::lock_guard<std::mutex> locker(m_lock);
    return playedLocked();
}

uint64_t AudioOutput::playedLocked()
{
    if (!m_source || !m_source->count())
        return 0;
    // A release or acquire since the last call stops or starts the voices here.
    m_source->follow();
    // A voice AX took back plays for its new owner, so the clock stays where it was, and the
    // player's stuck watch opens the output again with voices of its own.
    if (uint32_t taken = m_source->takenBack()) {
        if (!m_lossLogged) {
            m_lossLogged = true;
            OSReport("audio: AX took back %u of %u voices, the clock holds at %llu frames\n", static_cast<unsigned>(taken),
                static_cast<unsigned>(m_source->count()), static_cast<unsigned long long>(m_lastPlayed));
        }
        return m_lastPlayed;
    }
    // The loop count and the offset are two reads, so a lap can end between them.
    AXVoice* voice = m_source->voice(0);
    AXVoiceOffsets offsets;
    uint32_t loops = AXGetVoiceLoopCount(voice);
    AXGetVoiceOffsets(voice, &offsets);
    if (AXGetVoiceLoopCount(voice) != loops) {
        loops = AXGetVoiceLoopCount(voice);
        AXGetVoiceOffsets(voice, &offsets);
    }
    unsigned ignored = m_position.ignored();
    uint64_t played = m_position.take(loops, offsets.currentOffset, m_ringFrames);
    if (m_position.ignored() != ignored && ++m_ignoredLogged <= kIgnoredLogged) {
        OSReport("audio: left out a position read, %u laps at offset %u of %u, after %llu frames\n",
            static_cast<unsigned>(m_position.lastIgnoredLaps()), static_cast<unsigned>(m_position.lastIgnoredOffset()),
            static_cast<unsigned>(m_ringFrames), static_cast<unsigned long long>(played));
    }
    if (played > m_written) {
        ++m_underruns;
        m_written = played;
    }
    if (m_zeroPlayed)
        m_guard.zero(m_rings.data(), m_rings.size(), played, m_written);
    m_lastPlayed = played;
    return played;
}

size_t AudioOutput::space()
{
    std::lock_guard<std::mutex> locker(m_lock);
    return spaceLocked();
}

size_t AudioOutput::spaceLocked()
{
    uint64_t done = playedLocked();
    return m_ringFrames - static_cast<size_t>(m_written - done);
}

size_t AudioOutput::queued()
{
    std::lock_guard<std::mutex> locker(m_lock);
    uint64_t done = playedLocked();
    return static_cast<size_t>(m_written - done);
}

size_t AudioOutput::write(const int16_t* samples, size_t frames)
{
    std::lock_guard<std::mutex> locker(m_lock);
    size_t channels = m_rings.size();
    if (!channels)
        return 0;
    size_t room = spaceLocked();
    size_t count = std::min(frames, room);
    if (!count)
        return 0;
    // Room past the new samples, up to what the voice hasn't played yet.
    size_t silence = std::min<size_t>(kSilenceFrames, room - count);
    // One 64-bit modulus a call: the CPU does it in software.
    uint32_t start = static_cast<uint32_t>(m_written % m_ringFrames);
    uint32_t length = static_cast<uint32_t>(count + silence);
    uint32_t first = std::min(length, m_ringFrames - start);
    for (size_t channel = 0; channel < channels; ++channel) {
        int16_t* ring = m_rings[channel];
        uint32_t at = start;
        for (size_t frame = 0; frame < count; ++frame) {
            ring[at] = samples[frame * channels + channel];
            if (++at == m_ringFrames)
                at = 0;
        }
        for (size_t frame = count; frame < length; ++frame) {
            ring[at] = 0;
            if (++at == m_ringFrames)
                at = 0;
        }
        DCFlushRange(ring + start, first * sizeof(int16_t));
        if (length > first)
            DCFlushRange(ring, (length - first) * sizeof(int16_t));
    }
    m_written += count;
    return count;
}

void AudioOutput::play()
{
    std::lock_guard<std::mutex> locker(m_lock);
    if (m_playing || !m_source)
        return;
    m_source->play();
    if (m_startCore < 0) {
        m_startCore = static_cast<int>(OSGetCoreId());
        OSReport("audio: first start on core %d\n", m_startCore);
    }
    m_playing = true;
}

void AudioOutput::setVolume(float volume)
{
    std::lock_guard<std::mutex> locker(m_lock);
    if (m_source)
        m_source->setGain(volume);
}

void AudioOutput::setBus(const Audio::Bus& bus)
{
    std::lock_guard<std::mutex> locker(m_lock);
    if (!m_source)
        return;
    m_layout = m_layout.withBus(bus);
    auto rows = m_layout.rows(m_tvMode, m_lfeMixed, Audio::tvSurroundFromEnvironment());
    for (size_t channel = 0; channel < m_source->count() && channel < rows.size(); ++channel) {
        if (m_source->taken(channel))
            continue;
        AXVoice* voice = m_source->voice(channel);
        bool held = Audio::Protect::voiceBegin(voice) > 0;
        Audio::Output::mix(voice, rows[channel]);
        if (held)
            Audio::Protect::voiceEnd(voice);
    }
    char line[64];
    snprintf(line, sizeof(line), "TV %.3f GamePad %.3f", bus.tv, bus.gamepad);
    OSReport("audio: bus %s on %u voices\n", line, static_cast<unsigned>(m_source->count()));
}

bool AudioOutput::lost()
{
    std::lock_guard<std::mutex> locker(m_lock);
    if (!m_source || !m_source->count())
        return false;
    m_source->follow();
    return m_source->takenBack() != 0;
}

bool AudioOutput::held()
{
    std::lock_guard<std::mutex> locker(m_lock);
    if (!m_source)
        return false;
    m_source->follow();
    return m_source->wanted() && !m_source->running();
}

std::string AudioOutput::describe()
{
    std::lock_guard<std::mutex> locker(m_lock);
    std::string text;
    char part[128];
    size_t count = m_source ? m_source->count() : 0;
    for (size_t index = 0; index < count; ++index) {
        AXVoice* voice = m_source->voice(index);
        if (m_source->taken(index)) {
            snprintf(part, sizeof(part), "%svoice %u taken back", index ? ", " : "", static_cast<unsigned>(voice->index));
            text += part;
            continue;
        }
        AXVoiceOffsets offsets;
        AXGetVoiceOffsets(voice, &offsets);
        snprintf(part, sizeof(part), "%svoice %u state %u running %d at %u laps %u sync %x", index ? ", " : "",
            static_cast<unsigned>(voice->index), static_cast<unsigned>(voice->state), static_cast<int>(AXIsVoiceRunning(voice)),
            static_cast<unsigned>(offsets.currentOffset), static_cast<unsigned>(AXGetVoiceLoopCount(voice)),
            static_cast<unsigned>(voice->syncBits));
        text += part;
    }
    snprintf(part, sizeof(part), ", %u taken back by AX, %s, first calls on cores acquire %d setup %d start %d stop %d",
        static_cast<unsigned>(m_source ? m_source->takenBack() : 0), m_source && m_source->running() ? "running" : "stopped",
        m_acquireCore, m_setupCore, m_startCore, m_stopCore);
    text += part;
    auto& protect = Audio::Protect::counts();
    snprintf(part, sizeof(part), ", AX user section %s, protection calls tried again %u and never through %u",
        AXUserIsProtected() ? "open" : "closed", protect.retried.load(), protect.failed.load());
    return text + part;
}

void AudioOutput::pause()
{
    std::lock_guard<std::mutex> locker(m_lock);
    if (!m_playing || !m_source)
        return;
    m_source->stop();
    if (m_stopCore < 0) {
        m_stopCore = static_cast<int>(OSGetCoreId());
        OSReport("audio: first stop on core %d\n", m_stopCore);
    }
    m_playing = false;
}

} // namespace Media
