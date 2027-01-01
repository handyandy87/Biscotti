// The audio in BiscottiAudio.h, over AudioOutput, the shared voices and the UI sound bank.

#include "BiscottiAudio.h"

#include "AudioOutput.h"
#include "CardFile.h"
#include "BiscottiAudioModel.h"
#include "NativeAssets.h"
#include "UiSoundActions.h"
#include "UiSoundBank.h"
#include "audio/Output.h"
#include "audio/Voices.h"
#include "audio/Wav.h"
#ifdef __WIIU__
#include "TitleFiles.h"
#endif

#include <algorithm>
#include <cstdio>
#include <deque>

namespace Biscotti {

namespace {

Media::Audio::Bus busFor(AudioRoute route)
{
    AudioModel::RouteGains gains = AudioModel::routeGains(route);
    return { gains.tv, gains.gamePad };
}

} // namespace

struct AudioStream::Impl {
    Media::AudioOutput output;
    Pull pull;
    std::vector<int16_t> scratch;
    uint32_t rate { 0 };
    unsigned channels { 0 };
    bool open { false };
    bool playing { false };
    // The pull is running. A close from inside it leaves the pull for fill to clear.
    bool filling { false };
    float volume { 1 };
    AudioRoute route { AudioRoute::Both };

    // Asks the pull for frames until it gives fewer than asked, the ring takes fewer than given, or
    // the space the ring had when the fill began is filled. Space the voices free during the fill
    // waits for the next update, so a pull as slow as playback can't hold the update here.
    void fill()
    {
        if (!open || !pull || filling)
            return;
        filling = true;
        pullAll();
        filling = false;
        if (!open)
            pull = nullptr;
    }

    void pullAll()
    {
        size_t budget = output.space();
        while (budget) {
            size_t ask = AudioModel::pullAsk(std::min(budget, output.space()));
            if (!ask)
                return;
            size_t given = AudioModel::pullTaken(ask, pull(scratch.data(), ask));
            if (!open)
                return;
            size_t taken = given ? output.write(scratch.data(), given) : 0;
            if (given < ask || taken < given)
                return;
            budget -= given;
        }
    }
};

AudioStream::AudioStream(std::unique_ptr<Impl> impl)
    : m_impl(std::move(impl))
{
}

AudioStream::~AudioStream()
{
    close();
}

uint32_t AudioStream::rate() const { return m_impl->open ? m_impl->rate : 0; }
unsigned AudioStream::channels() const { return m_impl->open ? m_impl->channels : 0; }
bool AudioStream::open() const { return m_impl->open; }

size_t AudioStream::space() { return m_impl->open ? m_impl->output.space() : 0; }
size_t AudioStream::queued() { return m_impl->open ? m_impl->output.queued() : 0; }

size_t AudioStream::write(const int16_t* samples, size_t frames)
{
    return m_impl->open ? m_impl->output.write(samples, frames) : 0;
}

void AudioStream::play()
{
    if (!m_impl->open)
        return;
    m_impl->output.play();
    m_impl->playing = true;
}

void AudioStream::pause()
{
    if (!m_impl->open)
        return;
    m_impl->output.pause();
    m_impl->playing = false;
}

bool AudioStream::playing() const { return m_impl->open && m_impl->playing; }

void AudioStream::setVolume(float volume)
{
    m_impl->volume = AudioModel::clampVolume(volume);
    if (m_impl->open)
        m_impl->output.setVolume(m_impl->volume);
}

float AudioStream::volume() const { return m_impl->volume; }

void AudioStream::setRoute(AudioRoute route)
{
    m_impl->route = route;
    if (m_impl->open)
        m_impl->output.setBus(busFor(route));
}

AudioRoute AudioStream::route() const { return m_impl->route; }

uint64_t AudioStream::played() { return m_impl->open ? m_impl->output.played() : 0; }
unsigned AudioStream::underruns() const { return m_impl->open ? m_impl->output.underruns() : 0; }
std::string AudioStream::describe() { return m_impl->open ? m_impl->output.describe() : "closed"; }

void AudioStream::close()
{
    if (!m_impl->open)
        return;
    m_impl->output.close();
    m_impl->open = false;
    m_impl->playing = false;
    if (!m_impl->filling)
        m_impl->pull = nullptr;
}

struct Audio::State {
    std::vector<std::weak_ptr<AudioStream>> streams;
    struct Playing {
        std::shared_ptr<AudioStream> stream;
        std::shared_ptr<Sound> sound;
        AudioModel::SoundCursor cursor;
    };
    std::deque<Playing> sounds;
    std::unique_ptr<Present::UiSoundBank> bank;
    // The bank's names in load order, and each one's short name.
    std::vector<std::string> bankEvents;
    std::vector<std::string> bankActions;
    bool started { false };
    bool suspended { false };
    std::string error;

    std::shared_ptr<AudioStream> open(uint32_t rate, unsigned channels, AudioStream::Pull pull)
    {
        if (rate < 1000 || rate > 96000) {
            error = "a rate of " + std::to_string(rate) + " Hz, not 1000 to 96000";
            return nullptr;
        }
        auto impl = std::make_unique<AudioStream::Impl>();
        if (!impl->output.open(rate, channels)) {
            error = impl->output.error();
            return nullptr;
        }
        impl->rate = rate;
        impl->channels = channels;
        impl->open = true;
        impl->pull = std::move(pull);
        if (impl->pull)
            impl->scratch.resize(AudioModel::kPullFrames * channels);
        std::shared_ptr<AudioStream> stream(new AudioStream(std::move(impl)));
        streams.push_back(stream);
        return stream;
    }

    void feed(Playing& playing)
    {
        const Sound& sound = *playing.sound;
        size_t frames = playing.cursor.next(playing.stream->space());
        if (!frames)
            return;
        const int16_t* from = sound.m_samples.data() + static_cast<size_t>(playing.cursor.at) * sound.m_channels;
        playing.cursor.advance(playing.stream->write(from, frames));
    }
};

Audio::Audio()
    : m_state(std::make_unique<State>())
{
}

Audio::~Audio()
{
    m_state->sounds.clear();
    for (auto& weak : m_state->streams) {
        if (auto stream = weak.lock())
            stream->close();
    }
    m_state->streams.clear();
    m_state->bank.reset();
    if (m_state->started)
        Media::Audio::Output::stop();
}

bool Audio::start()
{
    if (Media::Audio::Output::start("the app's audio") >= 0)
        m_state->started = true;
    return Media::Audio::Output::up();
}

std::shared_ptr<AudioStream> Audio::openStream(uint32_t rate, unsigned channels, AudioStream::Pull pull)
{
    return m_state->open(rate, channels, std::move(pull));
}

std::shared_ptr<Sound> Audio::loadWav(const std::string& path)
{
    std::vector<uint8_t> bytes;
    if (!Present::readFile(path, bytes, kMostWavBytes)) {
        if (errno == EFBIG)
            m_state->error = path + ": file is more than 16 MiB";
        else if (errno == EISDIR || errno == EIO)
            m_state->error = "can't read " + path;
        else
            m_state->error = "can't open " + path;
        return nullptr;
    }
    auto sound = loadWav(bytes.data(), bytes.size());
    if (!sound)
        m_state->error = path + ": " + m_state->error;
    return sound;
}

std::shared_ptr<Sound> Audio::loadWav(const void* data, size_t size)
{
    static_assert(kMostWavBytes == 16u << 20, "the errors say 16 MiB");
    if (data && size > kMostWavBytes) {
        m_state->error = "more than 16 MiB";
        return nullptr;
    }
    Media::Audio::Wav wav;
    if (!data || !Media::Audio::parsePcmWav(static_cast<const uint8_t*>(data), size, wav, m_state->error)) {
        if (!data)
            m_state->error = "no bytes";
        return nullptr;
    }
    auto sound = std::make_shared<Sound>();
    sound->m_rate = wav.rate;
    sound->m_channels = wav.channels;
    sound->m_frames = wav.frames;
    sound->m_samples.resize(static_cast<size_t>(wav.frames) * wav.channels);
    Media::Audio::readWav(wav, sound->m_samples.data());
    return sound;
}

bool Audio::play(const std::shared_ptr<Sound>& sound, AudioRoute route, float volume)
{
    if (!sound || !sound->m_frames) {
        m_state->error = "no sound";
        return false;
    }
    if (m_state->suspended) {
        m_state->error = "suspended";
        return false;
    }
    size_t cut = AudioModel::soundToCut(m_state->sounds.size(), kMostSounds);
    if (cut < m_state->sounds.size())
        m_state->sounds.erase(m_state->sounds.begin() + static_cast<long>(cut));
    auto stream = m_state->open(sound->m_rate, sound->m_channels, nullptr);
    if (!stream)
        return false;
    stream->setRoute(route);
    stream->setVolume(volume);
    State::Playing playing { stream, sound, { sound->m_frames, 0 } };
    m_state->feed(playing);
    stream->play();
    m_state->sounds.push_back(std::move(playing));
    return true;
}

size_t Audio::soundsPlaying() const { return m_state->sounds.size(); }

bool Audio::loadBank(const std::string& packedFolder)
{
    // One per action, empty for a silent one. The archive renders each event once.
    std::vector<std::string> events;
    std::vector<std::string> actions;
    std::vector<std::string> wanted;
    for (const Present::UiActionName& action : Present::kUiActions) {
        events.push_back(action.event);
        actions.push_back(action.name);
        if (*action.event && std::find(wanted.begin(), wanted.end(), action.event) == wanted.end())
            wanted.push_back(action.event);
    }
#ifdef __WIIU__
    Present::TitleFiles title;
#else
    Present::StdioAssetFiles title("/nonexistent/biscotti-audio-title/");
#endif
    std::string folder = packedFolder.empty() || packedFolder.back() == '/' ? packedFolder : packedFolder + "/";
    Present::StdioAssetFiles packed(folder);
    Present::NativeAssets assets(title, packed);
    Present::NativeAssetsConfig config;
    config.source = Present::AssetSource::Auto;
    config.families = Present::assetFamilyBit(Present::AssetFamily::Sound);
    config.sounds = wanted;
    config.miiFiles.clear();
    assets.load(config);

    auto bank = std::make_unique<Present::UiSoundBank>();
    std::string why;
    if (!bank->load(events, [&](const std::string& event) { return event.empty() ? nullptr : assets.open("sound/" + event); }, why, true, 2, "the app's UI sounds")) {
        const Present::AssetFamilyReport& report = assets.report(Present::AssetFamily::Sound);
        m_state->error = "no UI sounds, " + why + (report.why.empty() ? "" : " (" + report.why + ")");
        m_state->bank.reset();
        return false;
    }
    m_state->bank = std::move(bank);
    m_state->bankEvents = std::move(events);
    m_state->bankActions = std::move(actions);
    return true;
}

int Audio::bankCount() const { return m_state->bank ? m_state->bank->count() : 0; }

std::vector<std::string> Audio::bankNames() const
{
    std::vector<std::string> names;
    if (!m_state->bank)
        return names;
    for (size_t index = 0; index < m_state->bankEvents.size(); ++index) {
        if (m_state->bank->frames(static_cast<int>(index)))
            names.push_back(m_state->bankActions[index]);
    }
    return names;
}

bool Audio::playBank(const std::string& name, AudioRoute route, float volume)
{
    if (!m_state->bank || m_state->suspended)
        return false;
    for (size_t index = 0; index < m_state->bankEvents.size(); ++index) {
        if (m_state->bankEvents[index].empty() || (name != m_state->bankEvents[index] && name != m_state->bankActions[index]))
            continue;
        AudioModel::RouteGains gains = AudioModel::routeGains(route);
        return m_state->bank->playOn(static_cast<int>(index), AudioModel::clampVolume(volume), gains.tv > 0, gains.gamePad > 0);
    }
    return false;
}

void Audio::update()
{
    if (m_state->suspended)
        return;
    auto& streams = m_state->streams;
    for (size_t index = 0; index < streams.size();) {
        auto stream = streams[index].lock();
        if (!stream || !stream->open()) {
            streams.erase(streams.begin() + static_cast<long>(index));
            continue;
        }
        // Makes an acquire that came since the last call, so voices a release stopped start again.
        stream->m_impl->output.held();
        stream->m_impl->fill();
        ++index;
    }
    // Sounds that finished close together, so their voices share one drain wait.
    auto& sounds = m_state->sounds;
    std::vector<std::shared_ptr<AudioStream>> done;
    for (size_t index = 0; index < sounds.size();) {
        State::Playing& playing = sounds[index];
        m_state->feed(playing);
        if (playing.cursor.done(playing.stream->queued())) {
            done.push_back(std::move(playing.stream));
            sounds.erase(sounds.begin() + static_cast<long>(index));
            continue;
        }
        ++index;
    }
    std::vector<Media::AudioOutput*> outputs;
    for (auto& stream : done) {
        if (stream->m_impl->open)
            outputs.push_back(&stream->m_impl->output);
    }
    Media::AudioOutput::closeAll(outputs);
    for (auto& stream : done)
        stream->close();
}

void Audio::suspend() { m_state->suspended = true; }
void Audio::resume() { m_state->suspended = false; }
bool Audio::suspended() const { return m_state->suspended; }
const std::string& Audio::error() const { return m_state->error; }

} // namespace Biscotti
