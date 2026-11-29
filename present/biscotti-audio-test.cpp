// Mac checks for Biscotti::Audio over the media checks' fake AX and AudioOutput: the route, volume, pull
// and sound rules on their own, then streams that pull and take writes, routing on the voices' mix,
// WAVs from bytes, sounds that close themselves, the cap on sounds, a HOME release and acquire, the
// UI sound bank from a packed folder, and AX quitting when the Audio goes.

#include "BiscottiAudio.h"
#include "BiscottiAudioModel.h"
#include "FakeAudio.h"
#include "FakeAx.h"
#include "audio/Voices.h"

#include <sndcore2/voice.h>

#include <algorithm>
#include <chrono>
#include <cmath>
#include <cstdio>
#include <cstring>
#include <memory>
#include <string>
#include <sys/stat.h>
#include <thread>
#include <vector>

using namespace Biscotti;

static int failures = 0;

#define CHECK(condition)                                                    \
    do {                                                                    \
        if (!(condition)) {                                                 \
            fprintf(stderr, "%s:%d: %s\n", __FILE__, __LINE__, #condition); \
            ++failures;                                                     \
        }                                                                   \
    } while (0)

static void put16(std::vector<uint8_t>& bytes, uint16_t value)
{
    bytes.push_back(value & 0xff);
    bytes.push_back(value >> 8);
}

static void put32(std::vector<uint8_t>& bytes, uint32_t value)
{
    put16(bytes, value & 0xffff);
    put16(bytes, value >> 16);
}

// A WAV of frames frames of a ramp, little-endian.
static std::vector<uint8_t> wavBytes(uint32_t rate, uint16_t channels, uint16_t bits, uint32_t frames)
{
    std::vector<uint8_t> bytes;
    uint32_t dataBytes = frames * channels * bits / 8;
    bytes.insert(bytes.end(), { 'R', 'I', 'F', 'F' });
    put32(bytes, 36 + dataBytes);
    bytes.insert(bytes.end(), { 'W', 'A', 'V', 'E', 'f', 'm', 't', ' ' });
    put32(bytes, 16);
    put16(bytes, 1);
    put16(bytes, channels);
    put32(bytes, rate);
    put32(bytes, rate * channels * bits / 8);
    put16(bytes, channels * bits / 8);
    put16(bytes, bits);
    bytes.insert(bytes.end(), { 'd', 'a', 't', 'a' });
    put32(bytes, dataBytes);
    for (uint32_t sample = 0; sample < frames * channels; ++sample) {
        if (bits == 16)
            put16(bytes, static_cast<uint16_t>(sample * 7));
        else
            bytes.push_back(static_cast<uint8_t>(sample));
    }
    return bytes;
}

static void putBig(std::vector<uint8_t>& bytes, size_t at, uint32_t word)
{
    bytes[at] = word >> 24;
    bytes[at + 1] = word >> 16;
    bytes[at + 2] = word >> 8;
    bytes[at + 3] = word;
}

// A sound pack of 64-frame events at 48 kHz, laid out the way sound_pack.py writes one.
static bool writePack(const std::string& path, const std::vector<const char*>& events)
{
    const size_t entry = 48;
    size_t header = 12 + entry * events.size();
    std::vector<uint8_t> pack(header + events.size() * 64 * 2, 0x11);
    memcpy(pack.data(), "BSND", 4);
    putBig(pack, 4, 1);
    putBig(pack, 8, static_cast<uint32_t>(events.size()));
    for (size_t index = 0; index < events.size(); ++index) {
        size_t at = 12 + entry * index;
        memset(&pack[at], 0, 32);
        strcpy(reinterpret_cast<char*>(&pack[at]), events[index]);
        putBig(pack, at + 32, 48000);
        putBig(pack, at + 36, 64);
        putBig(pack, at + 40, static_cast<uint32_t>(header + index * 64 * 2));
        putBig(pack, at + 44, 0);
    }
    FILE* file = fopen(path.c_str(), "wb");
    if (!file)
        return false;
    fwrite(pack.data(), 1, pack.size(), file);
    fclose(file);
    return true;
}

static size_t playingVoices()
{
    size_t count = 0;
    for (size_t index = 0; index < FakeAx::voicesOut(); ++index)
        count += FakeAx::playing(FakeAx::voiceAt(index));
    return count;
}

static void model()
{
    using namespace AudioModel;
    CHECK(nextAudioRoute(AudioRoute::TV) == AudioRoute::GamePad);
    CHECK(nextAudioRoute(AudioRoute::GamePad) == AudioRoute::Both);
    CHECK(nextAudioRoute(AudioRoute::Both) == AudioRoute::TV);
    CHECK(!strcmp(audioRouteName(AudioRoute::TV), "tv"));
    CHECK(!strcmp(audioRouteName(AudioRoute::GamePad), "gamepad"));
    CHECK(!strcmp(audioRouteName(AudioRoute::Both), "both"));
    CHECK(routeGains(AudioRoute::TV).tv == 1 && routeGains(AudioRoute::TV).gamePad == 0);
    CHECK(routeGains(AudioRoute::GamePad).tv == 0 && routeGains(AudioRoute::GamePad).gamePad == 1);
    CHECK(routeGains(AudioRoute::Both).tv == 1 && routeGains(AudioRoute::Both).gamePad == 1);
    CHECK(clampVolume(-1) == 0 && clampVolume(2) == 1 && clampVolume(0.25f) == 0.25f && clampVolume(NAN) == 0);
    CHECK(pullAsk(100) == 100 && pullAsk(100000) == kPullFrames && pullAsk(0) == 0);
    CHECK(pullTaken(10, 50) == 10 && pullTaken(10, 3) == 3);
    SoundCursor cursor { 1000, 0 };
    CHECK(cursor.next(600) == 600);
    cursor.advance(600);
    CHECK(cursor.next(600) == 400 && !cursor.fed());
    cursor.advance(9999);
    CHECK(cursor.at == 1000 && cursor.fed() && !cursor.done(10) && cursor.done(0));
    CHECK(soundToCut(3, 8) == 3 && soundToCut(8, 8) == 0);
}

int main(int argc, char** argv)
{
    std::string folder = argc > 1 ? argv[1] : "biscotti-audio-test";
    model();

    auto& shared = Media::Audio::Voices::shared();
    unsigned quitsBefore = FakeAx::quits();
    std::shared_ptr<AudioStream> tone;
    {
        auto owner = std::make_unique<Audio>();
        Audio& audio = *owner;
        CHECK(audio.start());

        // A pull stream: closed shapes refused, then the ring filled from the pull in chunks.
        CHECK(!audio.openStream(48000, 3));
        CHECK(audio.error().find("one or two") != std::string::npos);
        CHECK(!audio.openStream(0, 2));
        size_t pulls = 0;
        size_t biggestAsk = 0;
        size_t pulledFrames = 0;
        tone = audio.openStream(48000, 2, [&](int16_t* samples, size_t frames) {
            ++pulls;
            biggestAsk = std::max(biggestAsk, frames);
            for (size_t i = 0; i < frames * 2; ++i)
                samples[i] = static_cast<int16_t>(i);
            pulledFrames += frames;
            return frames;
        });
        CHECK(tone && tone->open() && tone->rate() == 48000 && tone->channels() == 2);
        CHECK(FakeAx::voicesOut() == 2);
        CHECK(!tone->playing() && playingVoices() == 0);
        audio.update();
        CHECK(pulls > 1 && biggestAsk == AudioModel::kPullFrames);
        CHECK(pulledFrames == tone->queued() && tone->space() == 0);
        tone->play();
        CHECK(tone->playing() && playingVoices() == 2);

        // Routing sets the voices' mix while they play.
        const AXVoice* left = FakeAx::voiceAt(0);
        CHECK(FakeAx::tvVolume(left, 0) > 0 && FakeAx::drcVolume(left, 0) > 0);
        tone->setRoute(AudioRoute::TV);
        CHECK(tone->route() == AudioRoute::TV);
        CHECK(FakeAx::tvVolume(left, 0) > 0 && FakeAx::drcVolume(left, 0) == 0);
        tone->setRoute(AudioRoute::GamePad);
        CHECK(FakeAx::tvVolume(left, 0) == 0 && FakeAx::drcVolume(left, 0) > 0);
        tone->setRoute(AudioRoute::Both);
        CHECK(FakeAx::tvVolume(left, 0) > 0 && FakeAx::drcVolume(left, 0) > 0);
        CHECK(playingVoices() == 2);
        tone->setVolume(0.5f);
        CHECK(tone->volume() == 0.5f && FakeAudio::volume() == 0.5f);
        tone->setVolume(3);
        CHECK(tone->volume() == 1);

        // A push stream takes what fits.
        auto push = audio.openStream(32000, 1);
        CHECK(push && FakeAx::voicesOut() == 3);
        std::vector<int16_t> block(1000, 5);
        CHECK(push->write(block.data(), block.size()) == 1000);
        CHECK(push->queued() == 1000);
        push->close();
        CHECK(!push->open() && push->write(block.data(), 1) == 0 && FakeAx::voicesOut() == 2);

        // WAVs from bytes: mono and stereo 16-bit, nothing else.
        auto monoBytes = wavBytes(22050, 1, 16, 300);
        auto mono = audio.loadWav(monoBytes.data(), monoBytes.size());
        CHECK(mono && mono->rate() == 22050 && mono->channels() == 1 && mono->frames() == 300);
        auto stereoBytes = wavBytes(48000, 2, 16, 4800);
        auto stereo = audio.loadWav(stereoBytes.data(), stereoBytes.size());
        CHECK(stereo && stereo->channels() == 2 && stereo->frames() == 4800 && std::fabs(stereo->seconds() - 0.1) < 1e-9);
        auto eightBytes = wavBytes(48000, 1, 8, 100);
        CHECK(!audio.loadWav(eightBytes.data(), eightBytes.size()));
        CHECK(audio.error().find("8-bit") != std::string::npos);
        CHECK(!audio.loadWav(folder + "/missing.wav"));
        mkdir(folder.c_str(), 0777);
        std::string wavPath = folder + "/ramp.wav";
        if (FILE* file = fopen(wavPath.c_str(), "wb")) {
            fwrite(stereoBytes.data(), 1, stereoBytes.size(), file);
            fclose(file);
        }
        auto fromFile = audio.loadWav(wavPath);
        CHECK(fromFile && fromFile->frames() == 4800);
        // Past kMostWavBytes, from a file or from bytes, is refused before it's all read, and a
        // read that fails is a read error, not a short WAV.
        std::string bigPath = folder + "/big.wav";
        if (FILE* file = fopen(bigPath.c_str(), "wb")) {
            fwrite(stereoBytes.data(), 1, stereoBytes.size(), file);
            fseek(file, static_cast<long>(Audio::kMostWavBytes), SEEK_SET);
            fputc(0, file);
            fclose(file);
        }
        CHECK(!audio.loadWav(bigPath));
        CHECK(audio.error() == bigPath + ": file is more than 16 MiB");
        remove(bigPath.c_str());
        std::vector<uint8_t> bigBytes(stereoBytes);
        bigBytes.resize(Audio::kMostWavBytes + 1);
        CHECK(!audio.loadWav(bigBytes.data(), bigBytes.size()));
        CHECK(audio.error() == "more than 16 MiB");
        CHECK(!audio.loadWav(folder));
        CHECK(audio.error() == "can't read " + folder);
        CHECK(!audio.loadWav(folder + "/none.wav"));
        CHECK(audio.error() == "can't open " + folder + "/none.wav");

        // A sound plays on its own voices and goes when it has played through.
        FakeAudio::setSpeed(20);
        CHECK(audio.play(stereo, AudioRoute::GamePad, 0.8f));
        CHECK(audio.soundsPlaying() == 1 && FakeAx::voicesOut() == 4 && playingVoices() == 4);
        const AXVoice* soundVoice = FakeAx::voiceAt(2);
        CHECK(FakeAx::tvVolume(soundVoice, 0) == 0 && FakeAx::drcVolume(soundVoice, 0) > 0);
        for (int pass = 0; pass < 200 && audio.soundsPlaying(); ++pass) {
            audio.update();
            std::this_thread::sleep_for(std::chrono::milliseconds(5));
        }
        CHECK(audio.soundsPlaying() == 0 && FakeAx::voicesOut() == 2);
        // At most kMostSounds at once, the oldest cut.
        for (size_t count = 0; count <= Audio::kMostSounds; ++count)
            CHECK(audio.play(mono));
        CHECK(audio.soundsPlaying() == Audio::kMostSounds && FakeAx::voicesOut() == 2 + Audio::kMostSounds);
        for (int pass = 0; pass < 200 && audio.soundsPlaying(); ++pass) {
            audio.update();
            std::this_thread::sleep_for(std::chrono::milliseconds(5));
        }
        CHECK(audio.soundsPlaying() == 0);
        FakeAudio::setSpeed(1);

        // HOME: the release stops every voice and nothing pulls, and the first update after the
        // acquire starts the stream's voices again.
        shared.foregroundReleasedEarly();
        audio.suspend();
        shared.foregroundReleased();
        CHECK(playingVoices() == 0 && audio.suspended());
        size_t pullsBefore = pulls;
        audio.update();
        CHECK(pulls == pullsBefore);
        CHECK(!audio.play(mono) && !audio.playBank("decide"));
        shared.foregroundAcquired();
        audio.resume();
        audio.update();
        CHECK(FakeAx::playing(left) && tone->playing());

        // A pull as slow as playback: one update asks for the ring's space at the start of it and
        // no more, however much the voices free meanwhile.
        size_t slowPulls = 0;
        auto slow = audio.openStream(48000, 1, [&](int16_t* samples, size_t frames) {
            if (++slowPulls > 200)
                return size_t(0);
            std::fill(samples, samples + frames, int16_t(0));
            std::this_thread::sleep_for(std::chrono::milliseconds(1));
            return frames;
        });
        CHECK(slow && slow->open());
        slow->play();
        FakeAudio::setSpeed(100);
        std::this_thread::sleep_for(std::chrono::milliseconds(20));
        size_t ring = slow->space();
        slowPulls = 0;
        audio.update();
        FakeAudio::setSpeed(1);
        CHECK(ring > 0 && slowPulls <= (ring + AudioModel::kPullFrames - 1) / AudioModel::kPullFrames + 1);
        slow->close();

        // The bank from a packed folder, routed per sound.
        mkdir((folder + "/browser").c_str(), 0777);
        CHECK(writePack(folder + "/browser/sounds.bin", { "SE_SF_DECIDE_TOUCHOFF", "SE_SF_CANCEL_TOUCHOFF" }));
        CHECK(!audio.loadBank("/nonexistent/biscotti-audio-test"));
        CHECK(audio.error().find("no UI sounds") != std::string::npos && audio.bankCount() == 0);
        size_t voicesBeforeBank = FakeAx::voicesOut();
        CHECK(audio.loadBank(folder));
        // decide and enter share one event, and the silent touchOn isn't loaded.
        CHECK(audio.bankCount() == 3 && FakeAx::voicesOut() == voicesBeforeBank + 2);
        auto names = audio.bankNames();
        CHECK(names.size() == 3 && names[0] == "decide" && names[1] == "enter" && names[2] == "back");
        CHECK(audio.playBank("enter", AudioRoute::TV));
        const AXVoice* bankVoice = FakeAx::voiceAt(voicesBeforeBank);
        CHECK(FakeAx::tvVolume(bankVoice, 0) > 0 && FakeAx::drcVolume(bankVoice, 0) == 0);
        CHECK(audio.playBank("SE_SF_CANCEL_TOUCHOFF", AudioRoute::GamePad));
        CHECK(!audio.playBank("select"));
        CHECK(!audio.playBank("touchOn") && !audio.playBank(""));

        // AX takes back one of the bank's voices: the bank gives up the other and takes two new ones,
        // so the next sound plays.
        // AX's taker frees the voice it took.
        FakeAx::takeBack(bankVoice);
        std::vector<const AXVoice*> old;
        for (size_t index = 0; index < FakeAx::voicesOut(); ++index)
            old.push_back(FakeAx::voiceAt(index));
        CHECK(audio.playBank("enter", AudioRoute::TV));
        CHECK(FakeAx::voicesOut() == voicesBeforeBank + 3);
        size_t fresh = 0;
        for (size_t index = 0; index < FakeAx::voicesOut(); ++index) {
            const AXVoice* voice = FakeAx::voiceAt(index);
            fresh += std::find(old.begin(), old.end(), voice) == old.end() && FakeAx::playing(voice);
        }
        CHECK(fresh == 1);
        CHECK(audio.playBank("back", AudioRoute::GamePad));
        AXFreeVoice(const_cast<AXVoice*>(bankVoice));

        owner.reset();
    }
    // The stream outlives the Audio, closed, and AX quit.
    CHECK(!tone->open() && tone->space() == 0 && FakeAx::voicesOut() == 0);
    CHECK(FakeAx::quits() == quitsBefore + 1);

    if (failures) {
        fprintf(stderr, "biscotti-audio-test: %d failed\n", failures);
        return 1;
    }
    printf("biscotti-audio-test: passed\n");
    return 0;
}
