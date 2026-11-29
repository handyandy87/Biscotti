// Mac checks for the audio layer on the fake AX: the one owner that starts and quits AX, the voice
// allocator with its gains, mutes, ramps, release and acquire, a source's voices starting in one AX
// frame, the mix rows each voice gets for the TV setting, and AudioOutput as a source on it. A
// source plays on a thread of its own the way the player's audio thread does, and the ProcUI
// calls come from another core.
//   audio-layers-test

#include "AudioOutput.h"
#include "FakeAx.h"
#include "audio/Output.h"
#include "audio/Voices.h"

#include <atomic>
#include <chrono>
#include <cmath>
#include <cstdio>
#include <cstdlib>
#include <string>
#include <thread>
#include <vector>

using namespace Media;
using namespace std::chrono_literals;
using Clock = std::chrono::steady_clock;

namespace {

int failures = 0;

void check(bool ok, const char* what)
{
    printf("%s %s\n", ok ? "  ok  " : "  FAIL", what);
    if (!ok)
        ++failures;
}

long msSince(Clock::time_point start)
{
    return static_cast<long>(std::chrono::duration_cast<std::chrono::milliseconds>(Clock::now() - start).count());
}

auto& voices = Audio::Voices::shared();

// AX frames a gain change takes to land and its delta to go back to 0.
constexpr unsigned kSettled = Audio::Voices::Source::kRampFrames + 2;

// A source's thread, on core 0, calling in every 5 ms until it's told to stop.
class Feeder {
public:
    explicit Feeder(Audio::Voices::Source& source)
        : m_thread([this, &source] {
            FakeAx::setCore(0);
            source.play();
            m_started = true;
            while (!m_done) {
                source.follow();
                std::this_thread::sleep_for(5ms);
            }
        })
    {
        while (!m_started)
            std::this_thread::sleep_for(1ms);
    }
    ~Feeder()
    {
        m_done = true;
        m_thread.join();
    }

private:
    std::atomic<bool> m_started { false };
    std::atomic<bool> m_done { false };
    std::thread m_thread;
};

void axCore()
{
    printf("AUDIO_AX_CORE\n");
    using Audio::Output;
    check(Output::axCoreFor(nullptr).core == 2 && !Output::axCoreFor(nullptr).note, "unset starts AX on core 2");
    check(Output::axCoreFor("").core == 2 && !Output::axCoreFor("").note, "empty is unset");
    check(Output::axCoreFor("0").core == 0 && Output::axCoreFor("1").core == 1 && Output::axCoreFor("2").core == 2, "0, 1 and 2 pick the core");
    check(Output::axCoreFor("caller").core == -1 && Output::axCoreFor("-1").core == -1, "caller and -1 keep the old behavior");
    check(!Output::axCoreFor("caller").note && !Output::axCoreFor("1").note, "and are not a mistake");
    for (const char* odd : { "3", "12", "x", "Caller", "-2", "1 " }) {
        Output::AxCore bad = Output::axCoreFor(odd);
        check(bad.core == 2 && bad.note, "anything else is core 2 with a note");
    }
}

void owner()
{
    printf("AX's owner\n");
    FakeAx::setCore(1);
    check(!Audio::Output::up(), "AX is down to begin with");
    check(Audio::Output::start("the engine") == 1, "the first caller starts it, on its own core");
    check(FakeAx::starts() == 1 && FakeAx::startCore() == 1, "once");
    check(FakeAx::frameCallbacksIn() == 1, "with the frame watch's callback in AX");
    int again = -2;
    std::thread other([&again] {
        FakeAx::setCore(0);
        again = Audio::Output::start("the player's audio");
    });
    other.join();
    check(again == -1, "a caller on another core finds it up");
    check(FakeAx::starts() == 1 && FakeAx::startCore() == 1, "and it stays started from the first core");
    Audio::Output::stop();
    check(FakeAx::quits() == 1 && !Audio::Output::up(), "stop quits it");
    check(FakeAx::frameCallbacksIn() == 0, "and takes the callback out");
    Audio::Output::stop();
    check(FakeAx::quits() == 1, "and a second stop does nothing");
    // What the engine does at startup, so the rest runs with AX up, without the watch so the ramp
    // checks count only their own callback.
    setenv("AUDIO_FRAME_WATCH", "0", 1);
    Audio::Output::start("the engine");
    check(FakeAx::frameCallbacksIn() == 0, "AUDIO_FRAME_WATCH=0 leaves the watch out");
}

void allocator()
{
    printf("voices\n");
    FakeAx::setCore(0);
    std::string error;
    auto first = voices.take(2, error);
    check(first && first->count() == 2, "a source gets two voices");
    check(voices.sources() == 1 && voices.voices() == 2 && FakeAx::voicesOut() == 2, "out of AX");
    check(first && !FakeAx::playing(first->voice(0)) && !FakeAx::playing(first->voice(1)), "stopped until asked");
    if (!first)
        return;
    first->play();
    check(FakeAx::playing(first->voice(0)) && FakeAx::playing(first->voice(1)), "play starts both");
    check(FakeAx::stateSection(first->voice(0)) && FakeAx::stateSection(first->voice(0)) == FakeAx::stateSection(first->voice(1)),
        "in one AXUserBegin section");
    check(first->running() && first->wanted(), "and says so");

    auto second = voices.take(1, error);
    check(second && voices.sources() == 2 && FakeAx::voicesOut() == 3, "another source gets its own");
    if (!second)
        return;
    first->setGain(0.5f);
    second->setGain(0.25f);
    FakeAx::frames(kSettled);
    check(FakeAx::volume(first->voice(0)) == 0x4000 && FakeAx::volume(first->voice(1)) == 0x4000, "each has its gain");
    check(FakeAx::volume(second->voice(0)) == 0x2000, "on its own voices");
    first->setMuted(true);
    FakeAx::frames(kSettled);
    check(FakeAx::volume(first->voice(0)) == 0 && FakeAx::volume(second->voice(0)) == 0x2000, "a mute is the source's");
    first->setMuted(false);
    FakeAx::frames(kSettled);
    check(FakeAx::volume(first->voice(0)) == 0x4000, "and gives back the gain");
    first->setGain(3);
    FakeAx::frames(kSettled);
    check(FakeAx::volume(first->voice(0)) == 0x8000, "a gain past 1 is 1");
    first->stop();
    check(!FakeAx::playing(first->voice(0)) && !first->running() && !first->wanted(), "stop stops them");

    second.reset();
    check(voices.sources() == 1 && FakeAx::voicesOut() == 2, "a source that goes gives its voices back");
    first.reset();
    check(voices.sources() == 0 && FakeAx::voicesOut() == 0, "all of them");

    FakeAx::setMostVoices(3);
    auto two = voices.take(2, error);
    error.clear();
    auto more = voices.take(2, error);
    check(two && !more && error == "no free voice", "too few free is refused");
    check(FakeAx::voicesOut() == 2, "without keeping the one it got");
    FakeAx::setMostVoices(96);
}

void releaseAndAcquire()
{
    printf("release and acquire\n");
    std::string error;
    auto source = voices.take(2, error);
    if (!source) {
        check(false, "a source");
        return;
    }
    FakeAx::clearVoiceCallCores();
    {
        Feeder feeder(*source);
        std::this_thread::sleep_for(30ms);
        FakeAx::setCore(1);
        auto start = Clock::now();
        voices.foregroundReleased();
        long waited = msSince(start);
        check(!FakeAx::playing(source->voice(0)) && !FakeAx::playing(source->voice(1)), "the release stops the voices");
        check(waited < 100, "once the source's thread got to it");
        check(source->wanted() && !source->running(), "which still want to play");
        double at = FakeAx::playedSeconds(source->voice(0));
        std::this_thread::sleep_for(50ms);
        check(FakeAx::playedSeconds(source->voice(0)) == at, "and don't move while away");
        voices.foregroundAcquired();
        std::this_thread::sleep_for(30ms);
        check(FakeAx::playing(source->voice(0)) && FakeAx::playing(source->voice(1)), "the acquire starts them again");
        check(FakeAx::playedSeconds(source->voice(0)) > at, "from where they were");
    }
    auto cores = FakeAx::voiceCallCores();
    check(cores.size() == 1 && *cores.begin() == 0, "every voice call came from the source's core");

    // A source whose thread doesn't call in holds the release 100 ms, and stops when it does.
    FakeAx::setCore(0);
    source->play();
    auto start = Clock::now();
    voices.foregroundReleased();
    long waited = msSince(start);
    check(waited >= 90 && waited < 400, "a source that doesn't answer holds the release no more than 100 ms");
    check(FakeAx::playing(source->voice(0)), "and plays on until it calls in");
    source->follow();
    check(!FakeAx::playing(source->voice(0)), "which stops it");
    source->stop();
    source->play();
    check(!FakeAx::playing(source->voice(0)) && source->wanted(), "play while away waits for the acquire");
    voices.foregroundAcquired();
    source->follow();
    check(FakeAx::playing(source->voice(0)), "and plays after it");

    source->stop();
    start = Clock::now();
    voices.foregroundReleased();
    check(msSince(start) < 20, "a stopped source doesn't hold the release");
    voices.foregroundAcquired();
    source->follow();
    check(!FakeAx::playing(source->voice(0)), "and stays stopped after the acquire");

    // The early release stops a playing source from ProcUI's thread, without its own thread.
    source->play();
    FakeAx::setCore(1);
    start = Clock::now();
    voices.foregroundReleasedEarly();
    check(!FakeAx::playing(source->voice(0)) && !FakeAx::playing(source->voice(1)), "the early release stops the voices at once");
    check(source->wanted() && !source->running(), "which still want to play");
    voices.foregroundReleased();
    check(msSince(start) < 20, "and the release after it has nothing to wait for");
    voices.foregroundAcquired();
    FakeAx::setCore(0);
    source->follow();
    check(FakeAx::playing(source->voice(0)) && FakeAx::playing(source->voice(1)), "the acquire starts them again on the source's call");

    setenv("AUDIO_RELEASE_STOP", "0", 1);
    voices.foregroundReleasedEarly();
    check(FakeAx::playing(source->voice(0)), "AUDIO_RELEASE_STOP=0 leaves the stop to the source's thread");
    voices.foregroundReleased();
    voices.foregroundAcquired();
    source->follow();
    unsetenv("AUDIO_RELEASE_STOP");
    source->stop();
}

void output()
{
    printf("AudioOutput on it\n");
    FakeAx::setCore(0);
    AudioOutput stereo;
    check(stereo.open(44100, 2), "a stereo output opens");
    check(voices.voices() == 2, "as a source of two voices");
    AudioOutput mono;
    check(mono.open(48000, 1), "a mono one next to it");
    check(voices.sources() == 2 && voices.voices() == 3, "as another source");

    stereo.setVolume(0.5f);
    stereo.play();
    mono.play();
    std::this_thread::sleep_for(50ms);
    uint64_t played = stereo.played();
    check(played > 0 && mono.played() > 0, "both play");
    check(!stereo.held() && !mono.held(), "and nothing holds them");

    FakeAx::setCore(1);
    std::thread feeder([&] {
        FakeAx::setCore(0);
        for (int turn = 0; turn < 40; ++turn) {
            stereo.played();
            mono.played();
            std::this_thread::sleep_for(5ms);
        }
    });
    voices.foregroundReleased();
    feeder.join();
    FakeAx::setCore(0);
    check(stereo.held() && mono.held(), "a release holds both");
    played = stereo.played();
    std::this_thread::sleep_for(30ms);
    check(stereo.played() == played, "and the clock with them");
    voices.foregroundAcquired();
    check(!stereo.held() && !mono.held(), "the acquire lets them go");
    std::this_thread::sleep_for(30ms);
    check(stereo.played() > played, "and the clock runs again");
    stereo.pause();
    voices.foregroundReleased();
    voices.foregroundAcquired();
    check(!stereo.held(), "a paused output isn't held");
    stereo.close();
    mono.close();
    check(voices.sources() == 0 && FakeAx::voicesOut() == 0, "closing gives the voices back");
}

// Web Audio's contexts, four by default, each a stereo output at 48 kHz that AX mixes.
void contexts()
{
    printf("four contexts' outputs\n");
    FakeAx::setCore(0);
    AudioOutput outputs[4];
    bool opened = true;
    for (auto& output : outputs)
        opened &= output.open(48000, 2);
    check(opened && voices.sources() == 4 && voices.voices() == 8, "four stereo outputs open side by side, two voices each");
    std::vector<int16_t> quiet(512 * 2, 0);
    for (auto& output : outputs) {
        output.write(quiet.data(), 512);
        output.play();
    }
    std::this_thread::sleep_for(50ms);
    bool allPlayed = true;
    for (auto& output : outputs)
        allPlayed &= output.played() > 0;
    check(allPlayed, "and every one plays");
    for (auto& output : outputs)
        output.close();
    check(voices.sources() == 0 && FakeAx::voicesOut() == 0, "closing them gives every voice back");
}

void setup()
{
    printf("voice setup\n");
    FakeAx::setCore(0);
    std::string error;
    auto source = voices.take(2, error);
    if (!source) {
        check(false, "a source");
        return;
    }
    int16_t ring[64] = { };
    auto stereo = Audio::Layout::standard(2).rows(Audio::TvStereo, false);
    auto mono = Audio::Layout::standard(1).rows(Audio::TvStereo, false);
    Audio::Output::loop(source->voice(0), ring, 64, 44100, stereo[0]);
    Audio::Output::loop(source->voice(1), ring, 64, 44100, stereo[1]);
    check(FakeAx::resampled(source->voice(0)) && std::fabs(FakeAx::srcRatio(source->voice(0)) - 44100.0f / 48000) < 1e-6,
        "44.1 kHz goes through the voice's SRC");
    check(FakeAx::srcType(source->voice(0)) == 4, "the 16 kHz tap filter for a loop unless AUDIO_SRC_TYPE says");
    setenv("AUDIO_SRC_TYPE", "1", 1);
    Audio::Output::loop(source->voice(0), ring, 64, 44100, stereo[0]);
    check(FakeAx::srcType(source->voice(0)) == 1, "AUDIO_SRC_TYPE=1 gives the linear one back");
    setenv("AUDIO_SRC_TYPE", "9", 1);
    Audio::Output::loop(source->voice(0), ring, 64, 44100, stereo[0]);
    check(FakeAx::srcType(source->voice(0)) == 4, "and a value out of 1 to 4 is the default");
    unsetenv("AUDIO_SRC_TYPE");
    Audio::Output::loop(source->voice(0), ring, 64, 44100, stereo[0]);
    check(Audio::Output::srcTypeFor(nullptr, true) == 4 && Audio::Output::srcTypeFor(nullptr, false) == 1
            && Audio::Output::srcTypeFor("3", false) == 3 && Audio::Output::srcTypeFor("0", true) == 4,
        "srcTypeFor: 4 for a loop, 1 for a sound, 1 to 4 as given");
    check(FakeAx::tvVolume(source->voice(0), 0) == 0x8000 && FakeAx::tvVolume(source->voice(0), 1) == 0, "left to the left");
    check(FakeAx::tvVolume(source->voice(1), 0) == 0 && FakeAx::tvVolume(source->voice(1), 1) == 0x8000, "right to the right");
    check(FakeAx::ringFrames(source->voice(0)) == 64 && FakeAx::looping(source->voice(0)), "looping over the whole ring");
    check(FakeAx::drcVolume(source->voice(0), 0) == 0x8000 && FakeAx::drcVolume(source->voice(1), 1) == 0x8000
            && !FakeAx::drcVolume(source->voice(0), 1),
        "the GamePad the same");
    Audio::Output::loop(source->voice(0), ring, 64, 48000, mono[0]);
    check(!FakeAx::resampled(source->voice(0)), "48 kHz plays as it is");
    check(FakeAx::tvVolume(source->voice(0), 0) == 0x5a82 && FakeAx::tvVolume(source->voice(0), 1) == 0x5a82,
        "mono to both sides at -3 dB");
    Audio::Output::once(source->voice(0), ring, 40, 48000, stereo[0]);
    check(FakeAx::ringFrames(source->voice(0)) == 40 && !FakeAx::looping(source->voice(0)), "once through a sound, not looping");
    check(FakeAx::tvVolume(source->voice(0), 0) == 0x8000 && FakeAx::tvVolume(source->voice(0), 1) == 0, "set up like a loop");
    Audio::Output::once(source->voice(0), ring, 40, 32000, stereo[0]);
    check(FakeAx::resampled(source->voice(0)) && FakeAx::srcType(source->voice(0)) == 1, "a sound played once stays on the linear SRC");
}

// A gain change on playing voices moves over kRampFrames AX frames with the Ve delta, never past
// where it's going, and ends with the delta back at 0. On stopped voices it's there in one.
void ramps()
{
    printf("gain ramps\n");
    FakeAx::setCore(0);
    unsetenv("AUDIO_GAIN_RAMP");
    std::string error;
    auto source = voices.take(2, error);
    if (!source) {
        check(false, "a source");
        return;
    }
    check(FakeAx::frameCallbacksIn() == 1, "the ramps are on with AUDIO_GAIN_RAMP unset and put the frame callback in AX");
    // Full volume, the way AudioOutput sets its voices up.
    int16_t ring[64] = { };
    auto stereo = Audio::Layout::standard(2).rows(Audio::TvStereo, false);
    Audio::Output::loop(source->voice(0), ring, 64, 48000, stereo[0]);
    Audio::Output::loop(source->voice(1), ring, 64, 48000, stereo[1]);
    source->play();
    FakeAx::frames(kSettled);
    FakeAx::clearVolumes();
    source->setGain(0.5f);
    FakeAx::frames(kSettled);
    auto down = FakeAx::volumes(source->voice(0));
    bool steady = down.size() == kSettled;
    int steps = 0;
    for (size_t frame = 1; frame < down.size(); ++frame) {
        steady = steady && down[frame] <= down[frame - 1] && down[frame] >= 0x4000 && down[frame - 1] - down[frame] <= 0x1000 + 0x100;
        steps += down[frame] != down[frame - 1];
    }
    check(steady && down.back() == 0x4000, "0.5 comes down in steps no bigger than a quarter");
    check(steps >= static_cast<int>(Audio::Voices::Source::kRampFrames), "one a frame");
    check(!FakeAx::volumeDelta(source->voice(0)) && FakeAx::volumes(source->voice(1)) == down, "and stops there, on both voices");
    FakeAx::clearVolumes();
    source->setMuted(true);
    FakeAx::frames(kSettled);
    auto muted = FakeAx::volumes(source->voice(0));
    bool falling = true;
    for (size_t frame = 1; frame < muted.size(); ++frame)
        falling = falling && muted[frame] <= muted[frame - 1];
    check(falling && muted.back() == 0, "a mute goes to 0 without wrapping");
    FakeAx::clearVolumes();
    source->setMuted(false);
    source->setGain(1);
    FakeAx::frames(kSettled);
    check(FakeAx::volumes(source->voice(0)).back() == 0x8000, "and back up to 1");
    source->stop();
    FakeAx::clearVolumes();
    source->setGain(0.25f);
    FakeAx::frames(1);
    check(FakeAx::volume(source->voice(0)) == 0x2000 && !FakeAx::volumeDelta(source->voice(0)), "stopped voices jump");
    setenv("AUDIO_GAIN_RAMP", "1", 1);
    auto second = voices.take(1, error);
    unsetenv("AUDIO_GAIN_RAMP");
    check(second && FakeAx::frameCallbacksIn() == 1, "a second source shares the one callback");
    source.reset();
    check(FakeAx::frameCallbacksIn() == 1, "which stays while a source has a ramp");
    second.reset();
    check(FakeAx::voicesOut() == 0, "and give their voices back");
    check(FakeAx::frameCallbacksIn() == 0, "the last one out takes the callback out of AX");
}

// With AUDIO_GAIN_RAMP=0, AX never gets a callback and a gain change on a playing source is there
// in one frame.
void rampsOff()
{
    printf("gain ramps off\n");
    FakeAx::setCore(0);
    std::string error;
    setenv("AUDIO_GAIN_RAMP", "0", 1);
    auto source = voices.take(2, error);
    unsetenv("AUDIO_GAIN_RAMP");
    if (!source) {
        check(false, "a source");
        return;
    }
    int16_t ring[64] = { };
    auto stereo = Audio::Layout::standard(2).rows(Audio::TvStereo, false);
    Audio::Output::loop(source->voice(0), ring, 64, 48000, stereo[0]);
    Audio::Output::loop(source->voice(1), ring, 64, 48000, stereo[1]);
    source->play();
    check(FakeAx::frameCallbacksIn() == 0, "no frame callback");
    source->setGain(0.5f);
    FakeAx::frames(1);
    check(FakeAx::volume(source->voice(0)) == 0x4000 && FakeAx::volume(source->voice(1)) == 0x4000
            && !FakeAx::volumeDelta(source->voice(0)),
        "a playing source's gain steps");
    source.reset();
    check(FakeAx::voicesOut() == 0 && FakeAx::frameCallbacksIn() == 0, "and nothing of ours is left in AX");
}

// AudioOutput with a 5.1 layout: six voices, each with its row for the TV setting read at open.
void rows()
{
    printf("mix rows\n");
    FakeAx::setCore(0);
    const auto FL = Audio::Channel::FrontLeft, FR = Audio::Channel::FrontRight, FC = Audio::Channel::FrontCenter;
    const auto LFE = Audio::Channel::LowFrequency, SL = Audio::Channel::SideLeft, SR = Audio::Channel::SideRight;
    Audio::Layout fiveOne({ FL, FR, FC, LFE, SL, SR });
    auto volumeOf = [](float gain) { return static_cast<uint16_t>(std::lrint(gain * 0x8000)); };

    FakeAx::setTvMode(Audio::TvStereo);
    AudioOutput output;
    check(output.open(48000, fiveOne), "a 5.1 output opens");
    check(voices.voices() == 6 && output.tvMode() == Audio::TvStereo && !output.lfeMixed(), "six voices, TV stereo, LFE out");
    auto expected = fiveOne.rows(Audio::TvStereo, false);
    bool matches = true, surroundsEmpty = true, drcSame = true;
    output.play();
    for (unsigned index = 0; index < 6; ++index) {
        uint16_t left = volumeOf(expected[index].tv[0]), right = volumeOf(expected[index].tv[1]);
        const AXVoice* voice = FakeAx::voiceAt(index);
        matches = matches && voice && FakeAx::tvVolume(voice, 0) == left && FakeAx::tvVolume(voice, 1) == right;
        drcSame = drcSame && voice && FakeAx::drcVolume(voice, 0) == left && FakeAx::drcVolume(voice, 1) == right;
        for (unsigned channel = 2; channel < 6; ++channel)
            surroundsEmpty = surroundsEmpty && voice && !FakeAx::tvChannelVolume(voice, channel);
    }
    check(matches, "each voice has its channel's row");
    check(FakeAx::tvVolume(FakeAx::voiceAt(0), 0) == volumeOf(1 / (1 + 2 * Audio::kMinus3dB)) && !FakeAx::tvVolume(FakeAx::voiceAt(3), 0),
        "FL at 0.414, the LFE nowhere");
    check(drcSame, "the GamePad follows the TV");
    check(surroundsEmpty, "nothing in the TV's surround channels yet");
    unsigned section = FakeAx::stateSection(FakeAx::voiceAt(0));
    bool together = section != 0;
    for (unsigned index = 0; index < 6; ++index)
        together = together && FakeAx::playing(FakeAx::voiceAt(index)) && FakeAx::stateSection(FakeAx::voiceAt(index)) == section;
    check(together, "all six start in one AXUserBegin section");
    output.close();

    FakeAx::setTvMode(Audio::TvMono);
    check(output.open(48000, fiveOne) && output.tvMode() == Audio::TvMono, "the TV set to mono is read at the next open");
    bool same = true;
    for (unsigned index = 0; index < 6; ++index)
        same = same && FakeAx::tvVolume(FakeAx::voiceAt(index), 0) == FakeAx::tvVolume(FakeAx::voiceAt(index), 1)
            && FakeAx::drcVolume(FakeAx::voiceAt(index), 0) == FakeAx::tvVolume(FakeAx::voiceAt(index), 0);
    check(same && FakeAx::tvVolume(FakeAx::voiceAt(0), 0) > 0, "every voice the same on both sides, the GamePad too");
    output.close();

    FakeAx::setTvMode(Audio::TvSurround);
    check(output.open(48000, fiveOne) && output.tvMode() == Audio::TvSurround && output.discrete(), "surround is read");
    bool ownChannel = true;
    // FL FR FC LFE SL SR onto L R C Sub Ls Rs, AX channels 0 1 4 5 2 3.
    const unsigned slotOf[] = { 0, 1, 4, 5, 2, 3 };
    for (unsigned index = 0; index < 6; ++index) {
        for (unsigned channel = 0; channel < 6; ++channel)
            ownChannel = ownChannel && FakeAx::tvChannelVolume(FakeAx::voiceAt(index), channel) == (channel == slotOf[index] ? 0x8000 : 0);
        ownChannel = ownChannel && FakeAx::drcVolume(FakeAx::voiceAt(index), 0) == volumeOf(expected[index].drc[0])
            && FakeAx::drcVolume(FakeAx::voiceAt(index), 1) == volumeOf(expected[index].drc[1]);
    }
    check(ownChannel, "and puts each channel on its own TV channel, the GamePad on the fold");
    output.close();

    setenv("AUDIO_TV_ORDER", "014523", 1);
    check(output.open(48000, fiveOne), "AUDIO_TV_ORDER=014523 opens");
    check(FakeAx::tvChannelVolume(FakeAx::voiceAt(2), 2) == 0x8000 && FakeAx::tvChannelVolume(FakeAx::voiceAt(4), 4) == 0x8000
            && !FakeAx::tvChannelVolume(FakeAx::voiceAt(2), 4),
        "and moves C to AX channel 2 and Ls to 4");
    output.close();
    unsetenv("AUDIO_TV_ORDER");

    setenv("AUDIO_TV_SURROUND", "0", 1);
    check(output.open(48000, fiveOne) && !output.discrete(), "AUDIO_TV_SURROUND=0 is read at open");
    check(FakeAx::tvVolume(FakeAx::voiceAt(0), 0) == volumeOf(expected[0].tv[0]) && !FakeAx::tvChannelVolume(FakeAx::voiceAt(4), 2),
        "and plays the stereo fold on a surround TV");
    output.close();
    unsetenv("AUDIO_TV_SURROUND");

    check(output.open(48000, Audio::Layout::standard(2)) && !output.discrete() && FakeAx::tvVolume(FakeAx::voiceAt(0), 0) == 0x8000
            && !FakeAx::tvChannelVolume(FakeAx::voiceAt(0), 4),
        "stereo on a surround TV stays on L and R");
    output.close();

    FakeAx::setTvMode(Audio::TvMono, true);
    check(output.open(48000, fiveOne) && output.tvMode() == Audio::TvStereo, "a failed read is stereo");
    output.close();
    FakeAx::setTvMode(Audio::TvStereo);

    setenv("AUDIO_LFE_MIX", "1", 1);
    check(output.open(48000, fiveOne) && output.lfeMixed(), "AUDIO_LFE_MIX=1 is read at open");
    check(FakeAx::tvVolume(FakeAx::voiceAt(3), 0) && FakeAx::tvVolume(FakeAx::voiceAt(3), 1), "and puts the LFE on both sides");
    output.close();
    unsetenv("AUDIO_LFE_MIX");

    Audio::Layout sevenOne({ FL, FR, FC, LFE, Audio::Channel::BackLeft, Audio::Channel::BackRight, SL, SR });
    check(!output.open(48000, sevenOne) && voices.voices() == 0, "more than six channels don't open");
    check(FakeAx::voicesOut() == 0, "and hold no voices");
}

void takenBack()
{
    printf("voices AX takes back\n");
    FakeAx::setCore(0);
    std::string error;
    auto source = voices.take(2, error);
    if (!source) {
        check(false, "a source");
        return;
    }
    FakeAx::takeBackAll();
    check(source->takenBack() == 2, "the source counts them");
    source.reset();
    check(FakeAx::voicesOut() == 2 && voices.sources() == 0, "and leaves them to whoever has them now");

    // AX takes one source's voice back. Only that source leaves its voice, the other frees its own.
    auto lost = voices.take(1, error);
    auto kept = voices.take(2, error);
    if (!lost || !kept) {
        check(false, "two sources");
        return;
    }
    size_t before = FakeAx::voicesOut();
    const AXVoice* gone = lost->voice(0);
    FakeAx::takeBack(gone);
    check(lost->takenBack() == 1 && kept->takenBack() == 0, "each source counts only its own voices");
    lost->play();
    check(!FakeAx::playing(gone), "a source doesn't set a voice AX took back playing");
    kept->play();
    kept.reset();
    check(FakeAx::voicesOut() == before - 2, "a source whose voices weren't taken frees them");
    lost.reset();
    check(FakeAx::voicesOut() == before - 2, "and the one that lost its voice leaves it");
}

} // namespace

void ringSize()
{
    printf("AUDIO_RING_FRAMES\n");
    const char* note = nullptr;
    check(AudioOutput::ringFramesFor(nullptr, note) == 16384 && !note, "unset is the default");
    check(AudioOutput::ringFramesFor("32768", note) == 32768 && !note, "a multiple of 1024 in range takes");
    check(AudioOutput::ringFramesFor("20000", note) == 19456 && note, "anything else rounds down and says so");
    check(AudioOutput::ringFramesFor("100", note) == 4096 && note, "under the fewest is the fewest");
    check(AudioOutput::ringFramesFor("1000000", note) == 65536 && note, "over the most is the most");
    check(AudioOutput::ringFramesFor("lots", note) == 16384 && note, "not a number is the default");
    check(AudioOutput::ringFramesFor("-5", note) == 16384 && note, "a negative is the default");

    FakeAx::setCore(0);
    setenv("AUDIO_RING_FRAMES", "32768", 1);
    AudioOutput big;
    check(big.open(48000, 2), "an output with a bigger ring opens");
    check(big.space() == 32768, "and takes that many frames");
    big.close();
    unsetenv("AUDIO_RING_FRAMES");
    AudioOutput plain;
    check(plain.open(48000, 2), "one with the default opens");
    check(plain.space() == 16384, "and takes the default");
    plain.close();
}

int main()
{
    axCore();
    owner();
    allocator();
    releaseAndAcquire();
    output();
    contexts();
    setup();
    ramps();
    rampsOff();
    rows();
    takenBack();
    ringSize();
    printf(failures ? "%d FAILED\n" : "all passed\n", failures);
    return failures ? 1 : 0;
}
