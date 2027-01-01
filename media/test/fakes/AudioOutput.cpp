// AudioOutput for the Mac checks, with its voices from audio/Voices.h over the fake AX in ax.cpp.
// Nothing comes out, but a voice plays at real time from when it starts, so the ring fills and
// empties and played() runs the way AX's does, underruns included.

#include "AudioOutput.h"
#include "FakeAudio.h"
#include "FakeAx.h"
#include "audio/Output.h"

#include <algorithm>
#include <atomic>
#include <map>
#include <mutex>
#include <utility>
#include <vector>

#include <coreinit/debug.h>

namespace Media {

namespace {

struct Voice {
    // The next read of the voice's position is this bad, once.
    FakeAudio::Glitch glitch { FakeAudio::Glitch::None };
};

std::mutex lock;
std::map<const AudioOutput*, Voice> voices;
std::atomic<unsigned> ignoredTotal { 0 };
bool keeping = false;
std::vector<int16_t> kept;
std::vector<size_t> keptUnderruns;
std::atomic<float> lastVolume { 1 };

} // namespace

AudioOutput::~AudioOutput()
{
    close();
}

bool AudioOutput::open(uint32_t sampleRate, uint32_t channels)
{
    if (channels < 1 || channels > 2) {
        close();
        m_error = "only one or two channels";
        return false;
    }
    return open(sampleRate, Audio::Layout::standard(channels));
}

bool AudioOutput::open(uint32_t sampleRate, const Audio::Layout& layout)
{
    close();
    if (!layout.supported()) {
        m_error = "a channel layout the rows don't cover: " + layout.names();
        return false;
    }
    uint32_t channels = static_cast<uint32_t>(layout.count());
    Audio::Output::start("the player's audio");
    m_sampleRate = sampleRate;
    const char* ringValue = getenv("AUDIO_RING_FRAMES");
    const char* ringNote = nullptr;
    m_ringFrames = ringFramesFor(ringValue, ringNote);
    if (ringNote)
        OSReport("audio: AUDIO_RING_FRAMES=%s %s\n", ringValue, ringNote);
    m_source = Audio::Voices::shared().take(channels, m_error);
    if (!m_source)
        return false;
    m_layout = layout;
    m_tvMode = Audio::Output::tvMode();
    m_lfeMixed = Audio::lfeMixFromEnvironment();
    bool surround = Audio::tvSurroundFromEnvironment();
    m_discrete = layout.discreteFor(m_tvMode, surround);
    auto rows = layout.rows(m_tvMode, m_lfeMixed, surround);
    for (uint32_t channel = 0; channel < channels; ++channel)
        Audio::Output::loop(m_source->voice(channel), nullptr, m_ringFrames, sampleRate, rows[channel]);
    if (sampleRate == Audio::Output::kRate)
        ++m_unresampledOpens;
    m_rings.assign(channels, nullptr);
    std::lock_guard<std::mutex> locker(lock);
    voices[this] = Voice { };
    return true;
}

void AudioOutput::closeAll(const std::vector<AudioOutput*>& outputs)
{
    for (AudioOutput* output : outputs)
        output->close();
}

void AudioOutput::close()
{
    m_source.reset();
    {
        std::lock_guard<std::mutex> locker(lock);
        voices.erase(this);
    }
    m_rings.clear();
    m_written = 0;
    m_position.restart();
    m_underruns = 0;
    m_playing = false;
}

uint64_t AudioOutput::played()
{
    if (!m_source)
        return 0;
    m_source->follow();
    double seconds = FakeAx::playedSeconds(m_source->voice(0));
    FakeAudio::Glitch glitch;
    {
        std::lock_guard<std::mutex> locker(lock);
        auto voice = voices.find(this);
        if (voice == voices.end())
            return 0;
        glitch = std::exchange(voice->second.glitch, FakeAudio::Glitch::None);
    }
    // What AX would say for that many frames, or the way it could go wrong.
    auto frames = static_cast<uint64_t>(seconds * m_sampleRate);
    auto laps = static_cast<uint32_t>(frames / m_ringFrames);
    auto offset = static_cast<uint32_t>(frames % m_ringFrames);
    if (glitch == FakeAudio::Glitch::OffsetPastEnd)
        offset = m_ringFrames + 7;
    else if (glitch == FakeAudio::Glitch::LapsJump)
        laps += 100000;
    unsigned ignored = m_position.ignored();
    uint64_t played = m_position.take(laps, offset, m_ringFrames);
    if (m_position.ignored() != ignored) {
        ++ignoredTotal;
        if (++m_ignoredLogged <= 5)
            OSReport("audio: left out a position read, %u laps at offset %u of %u\n", laps, offset, m_ringFrames);
    }
    if (played > m_written) {
        ++m_underruns;
        m_written = played;
        std::lock_guard<std::mutex> locker(lock);
        if (keeping && m_rings.size())
            keptUnderruns.push_back(kept.size() / m_rings.size());
    }
    return played;
}

size_t AudioOutput::space()
{
    uint64_t done = played();
    return m_ringFrames - static_cast<size_t>(m_written - done);
}

size_t AudioOutput::queued()
{
    uint64_t done = played();
    return static_cast<size_t>(m_written - done);
}

size_t AudioOutput::write(const int16_t* samples, size_t frames)
{
    size_t count = std::min(frames, space());
    if (m_rings.empty())
        return 0;
    m_written += count;
    std::lock_guard<std::mutex> locker(lock);
    if (keeping)
        kept.insert(kept.end(), samples, samples + count * m_rings.size());
    return count;
}

void AudioOutput::play()
{
    if (m_playing || !m_source)
        return;
    m_source->play();
    m_playing = true;
}

void AudioOutput::pause()
{
    if (!m_playing || !m_source)
        return;
    m_source->stop();
    m_playing = false;
}

void AudioOutput::setVolume(float volume)
{
    lastVolume = volume;
    if (m_source)
        m_source->setGain(volume);
}

void AudioOutput::setBus(const Audio::Bus& bus)
{
    if (!m_source)
        return;
    m_layout = m_layout.withBus(bus);
    auto rows = m_layout.rows(m_tvMode, m_lfeMixed, Audio::tvSurroundFromEnvironment());
    for (size_t channel = 0; channel < m_source->count() && channel < rows.size(); ++channel)
        Audio::Output::mix(m_source->voice(channel), rows[channel]);
}

// Nothing here takes a voice back.
bool AudioOutput::lost()
{
    return false;
}

bool AudioOutput::held()
{
    if (!m_source)
        return false;
    m_source->follow();
    return m_source->wanted() && !m_source->running();
}

std::string AudioOutput::describe()
{
    if (!m_source)
        return "no voice";
    return m_source->running() ? "the fake voice, running" : "the fake voice, stopped";
}

} // namespace Media

void FakeAudio::glitch(Glitch what)
{
    std::lock_guard<std::mutex> locker(Media::lock);
    for (auto& [output, voice] : Media::voices)
        voice.glitch = what;
}

unsigned FakeAudio::ignoredReads()
{
    return Media::ignoredTotal;
}

void FakeAudio::stick()
{
    FakeAx::stick();
}

void FakeAudio::setSpeed(double times)
{
    FakeAx::setSpeed(times);
}

void FakeAudio::keep()
{
    std::lock_guard<std::mutex> locker(Media::lock);
    Media::keeping = true;
    Media::kept.clear();
    Media::keptUnderruns.clear();
}

std::vector<int16_t> FakeAudio::written()
{
    std::lock_guard<std::mutex> locker(Media::lock);
    return Media::kept;
}

std::vector<size_t> FakeAudio::underruns()
{
    std::lock_guard<std::mutex> locker(Media::lock);
    return Media::keptUnderruns;
}

float FakeAudio::volume()
{
    return Media::lastVolume;
}
