// Sound for a native app: PCM streams the app fills, WAV sounds played from memory, and the console
// browser's UI sounds, each on the TV, the GamePad or both, at a volume of its own. It sits over the
// engine's AX mixer (AudioOutput and audio/Voices.h) and has no voice code of its own.
//
//   Biscotti::Audio audio;
//   audio.start();
//   auto tone = audio.openStream(48000, 2, [](int16_t* samples, size_t frames) { ...; return frames; });
//   tone->play();
//   // each frame:
//   audio.update();
//   // in Biscotti::AppHooks:
//   hooks.suspend = [] { audio.suspend(); };
//   hooks.resume = [] { audio.resume(); };
//
// A stream is one AX voice a channel, mono or stereo at any rate, which the voice resamples to AX's
// 48 kHz. A push stream takes write() whenever it has space(); a pull stream's callback is asked
// for up to the frames asked, interleaved, inside update(), until it gives fewer or the ring is full.
// The ring holds about a third of a second at 48 kHz, so update() once a frame keeps it fed. A sound
// plays through a stream of its own that update() feeds and closes at the end. AX adds every voice
// up, so nothing here mixes.
//
// Every call comes from one thread, the one that runs ProcUI's loop, and a pull callback runs on it.
// AX starts on its own thread on core 2 (AUDIO_AX_CORE in env.txt moves it) and quits when the Audio
// goes, after its streams and sounds have let their voices go, so the Audio has to be destroyed in
// AppHooks::exit, not after run() returns.
//
// At ProcUI's release for HOME the engine stops every voice, and the first update() after the
// acquire starts the ones that were playing again. suspend() and resume() stop and start the pulls
// and sounds around that, so nothing is fed while the app is without the foreground.
//
// Provisional.

#pragma once

#include <cstddef>
#include <cstdint>
#include <functional>
#include <memory>
#include <string>
#include <vector>

namespace Biscotti {

// Which screens a stream or a sound plays on. Provisional.
enum class AudioRoute : uint8_t {
    Both,
    TV,
    GamePad,
};

// "both", "tv" or "gamepad", for a log line. Provisional.
inline const char* audioRouteName(AudioRoute route)
{
    switch (route) {
    case AudioRoute::TV:
        return "tv";
    case AudioRoute::GamePad:
        return "gamepad";
    case AudioRoute::Both:
        break;
    }
    return "both";
}

// TV, then GamePad, then both, then TV again. Provisional.
inline AudioRoute nextAudioRoute(AudioRoute route)
{
    switch (route) {
    case AudioRoute::TV:
        return AudioRoute::GamePad;
    case AudioRoute::GamePad:
        return AudioRoute::Both;
    case AudioRoute::Both:
        break;
    }
    return AudioRoute::TV;
}

class Audio;

// A PCM stream of 16-bit samples, from Audio::openStream(). Calls after close(), or after the Audio
// has gone, do nothing and say 0. Provisional.
class AudioStream {
public:
    // Fills samples with up to frames frames, interleaved, and returns how many it gave.
    using Pull = std::function<size_t(int16_t* samples, size_t frames)>;

    ~AudioStream();
    AudioStream(const AudioStream&) = delete;
    AudioStream& operator=(const AudioStream&) = delete;

    uint32_t rate() const;
    unsigned channels() const;
    bool open() const;

    // Frames write() takes now, and frames written that haven't played.
    size_t space();
    size_t queued();
    // Takes up to space() frames of interleaved samples and returns how many it took.
    size_t write(const int16_t* samples, size_t frames);

    // Starts or stops playing what's been written. A new stream starts paused.
    void play();
    void pause();
    bool playing() const;

    // 0 to 1. Takes effect over a few AX frames.
    void setVolume(float);
    float volume() const;
    // Which screens it plays on, from the next AX frame. Both to begin with.
    void setRoute(AudioRoute);
    AudioRoute route() const;

    // Frames played since it opened, and the times playing caught up with what was written.
    uint64_t played();
    unsigned underruns() const;
    // Each voice as AX sees it, one line for the log.
    std::string describe();

    // Stops the voices and gives them back. The destructor does it too.
    void close();

private:
    friend class Audio;
    struct Impl;
    explicit AudioStream(std::unique_ptr<Impl>);
    std::unique_ptr<Impl> m_impl;
};

// A WAV file's samples, from Audio::loadWav(). Provisional.
class Sound {
public:
    uint32_t rate() const { return m_rate; }
    unsigned channels() const { return m_channels; }
    uint32_t frames() const { return m_frames; }
    double seconds() const { return m_rate ? static_cast<double>(m_frames) / m_rate : 0; }

private:
    friend class Audio;
    uint32_t m_rate { 0 };
    unsigned m_channels { 0 };
    uint32_t m_frames { 0 };
    std::vector<int16_t> m_samples;
};

// Provisional.
class Audio {
public:
    // Sounds that play at once at most. One past it cuts off the oldest.
    static constexpr size_t kMostSounds = 8;
    // The biggest WAV loadWav takes, file and all. Its samples are about as big again while it loads.
    static constexpr size_t kMostWavBytes = 16u << 20;

    Audio();
    // Closes every stream and sound, lets the bank's voices go and quits AX if start() started it.
    ~Audio();
    Audio(const Audio&) = delete;
    Audio& operator=(const Audio&) = delete;

    // Starts AX, unless something has already. False when it isn't up after.
    bool start();

    // A stream of channels (1 or 2) at rate, paused, with pull to fill it or none to take write().
    // Null with error() set when AX has too few voices or the shape isn't one it plays.
    std::shared_ptr<AudioStream> openStream(uint32_t rate, unsigned channels, AudioStream::Pull pull = nullptr);

    // A WAV of 16-bit PCM, mono or stereo, from a file or from bytes, kMostWavBytes at most. Null
    // with error() set otherwise, a read that fails included.
    std::shared_ptr<Sound> loadWav(const std::string& path);
    std::shared_ptr<Sound> loadWav(const void* data, size_t size);
    // Plays sound from the start, beside anything else playing. False with error() set when nothing
    // started.
    bool play(const std::shared_ptr<Sound>&, AudioRoute = AudioRoute::Both, float volume = 1);
    // Sounds still playing.
    size_t soundsPlaying() const;

    // The console browser's UI sounds, from its title and then from packedFolder's
    // browser/sounds.bin. False with error() set when neither had them, which is how it is
    // in an emulator without the browser's files.
    bool loadBank(const std::string& packedFolder = "/vol/content/");
    // The sounds loaded, and their names: the short ones ("decide", "back", "select") and the
    // archive's ("SE_SF_DECIDE_TOUCHOFF"). An event two actions share loads once for each.
    int bankCount() const;
    std::vector<std::string> bankNames() const;
    // Plays a bank sound by either name. False when it isn't loaded or nothing started.
    bool playBank(const std::string& name, AudioRoute = AudioRoute::Both, float volume = 1);

    // Once a frame: fills the pull streams, feeds the sounds, closes the ones that ended and starts
    // what a HOME release stopped.
    void update();

    // From AppHooks::suspend and resume.
    void suspend();
    void resume();
    bool suspended() const;

    const std::string& error() const;

private:
    struct State;
    std::unique_ptr<State> m_state;
};

} // namespace Biscotti
