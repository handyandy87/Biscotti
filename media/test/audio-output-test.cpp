// Mac checks for the real AudioOutput.cpp over the fake AX, built twice: with the address and
// undefined behavior sanitizers, and with the thread sanitizer. A feed thread writes and reads the
// clock the way a player's audio thread does while another thread closes and opens the output, a
// thread stands in for the DSP reading every playing voice's ring, and the output opens and closes
// in a loop at 44.1 kHz, which goes through AX's converter, and at 48 kHz. The rings' block is
// tried against a made-up physical map, and AX's protection calls answer -2 the way they do in a
// frame, or leave a section open.
//   audio-output-test
//   audio-output-tsan

#include "AudioHandoff.h"
#include "AudioOutput.h"
#include "FakeAx.h"
#include "audio/Imports.h"
#include "audio/Output.h"
#include "audio/Protect.h"
#include "audio/RingBlock.h"
#include "audio/Voices.h"

#include <atomic>
#include <chrono>
#include <cstdio>
#include <memory>
#include <thread>
#include <vector>

using namespace Media;
using namespace std::chrono_literals;

namespace {

int failures = 0;

void check(bool ok, const char* what)
{
    printf("%s %s\n", ok ? "  ok  " : "  FAIL", what);
    if (!ok)
        ++failures;
}

// Stereo frames of a quiet ramp, so a ring read back isn't all zeros.
std::vector<int16_t> samples(size_t frames)
{
    std::vector<int16_t> data(frames * 2);
    for (size_t index = 0; index < data.size(); ++index)
        data[index] = static_cast<int16_t>(index % 512);
    return data;
}

// The DSP: reads every playing voice's ring until told to stop.
class Dsp {
public:
    Dsp()
        : m_thread([this] {
            while (!m_done) {
                m_sum += FakeAx::readPlaying();
                ++m_reads;
                std::this_thread::sleep_for(1ms);
            }
        })
    {
    }
    ~Dsp()
    {
        m_done = true;
        m_thread.join();
    }
    unsigned reads() const { return m_reads; }

private:
    std::atomic<bool> m_done { false };
    std::atomic<unsigned> m_reads { 0 };
    std::atomic<uint64_t> m_sum { 0 };
    std::thread m_thread;
};

void race()
{
    printf("a feed thread racing close() and open()\n");
    Dsp dsp;
    AudioOutput output;
    check(output.open(44100, 2), "opens at 44.1 kHz");
    auto data = samples(1024);
    std::atomic<bool> done { false };
    std::atomic<unsigned> writes { 0 };
    std::thread feed([&] {
        FakeAx::setCore(0);
        while (!done) {
            size_t took = output.write(data.data(), 1024);
            output.played();
            output.queued();
            output.underruns();
            output.play();
            if (took)
                ++writes;
            std::this_thread::sleep_for(1ms);
        }
    });
    FakeAx::setCore(1);
    bool reopened = true;
    for (unsigned round = 0; round < 40; ++round) {
        std::this_thread::sleep_for(std::chrono::milliseconds(2 + round % 5));
        output.close();
        std::this_thread::sleep_for(1ms);
        reopened = output.open(round % 2 ? 48000 : 44100, 2) && reopened;
    }
    done = true;
    feed.join();
    check(reopened, "opens again after every close");
    check(writes > 40, "the feed wrote while the output closed and opened under it");
    check(dsp.reads() > 0, "the DSP stand-in read the rings");
    output.close();
    check(FakeAx::voicesOut() == 0, "every voice back after the last close");
}

void closesWhileFeeding()
{
    printf("the output destroyed while the feed thread still writes\n");
    Dsp dsp;
    auto data = samples(512);
    for (unsigned round = 0; round < 20; ++round) {
        auto* output = new AudioOutput;
        output->open(44100, 2);
        std::atomic<bool> done { false };
        std::thread feed([&] {
            while (!done) {
                output->write(data.data(), 512);
                output->played();
                output->play();
            }
        });
        std::this_thread::sleep_for(3ms);
        // The feed thread is still in write() or played() here, as Connect's was when its sink closed.
        output->close();
        done = true;
        feed.join();
        delete output;
    }
    check(FakeAx::voicesOut() == 0, "every voice back after 20 outputs");
}

void converterClock()
{
    printf("44.1 kHz through the converter\n");
    AudioOutput output;
    check(output.open(44100, 2), "opens");
    const AXVoice* voice = FakeAx::voiceAt(0);
    check(voice && FakeAx::resampled(voice), "the voice resamples");
    check(voice && FakeAx::srcRatio(voice) > 0.918f && FakeAx::srcRatio(voice) < 0.919f, "at 44100 / 48000");
    auto data = samples(8192);
    size_t took = output.write(data.data(), 8192);
    check(took == 8192, "takes half a ring");
    output.play();
    std::this_thread::sleep_for(100ms);
    uint64_t played = output.played();
    printf("        %llu frames in 100 ms\n", static_cast<unsigned long long>(played));
    check(played > 3000 && played < 6000, "the clock runs at about 44.1 kHz");
    check(output.underruns() == 0, "no underrun with frames queued");
    output.close();
    check(output.write(data.data(), 1024) == 0, "a closed output takes nothing");
    check(output.played() == 0, "and plays nothing");
    output.close();
}

void openCloseLoop()
{
    printf("open and close in a loop\n");
    Dsp dsp;
    auto data = samples(2048);
    AudioOutput output;
    bool opened = true;
    for (unsigned round = 0; round < 100; ++round) {
        opened = output.open(round % 3 ? 44100 : 48000, 1 + round % 2) && opened;
        output.write(data.data(), 2048 / (1 + round % 2));
        output.play();
        if (round % 4 == 0)
            output.pause();
        output.close();
        if (round % 5 == 0)
            output.close();
    }
    check(opened, "opened 100 times");
    check(FakeAx::voicesOut() == 0, "every voice back");
}

// Eight outputs with voices closed together wait for the drain once, not once each.
void closeAllOnce()
{
    printf("closeAll drains once for eight outputs\n");
    auto data = samples(2048);
    std::vector<std::unique_ptr<AudioOutput>> owned;
    std::vector<AudioOutput*> outputs;
    bool opened = true;
    for (int i = 0; i < 8; ++i) {
        owned.push_back(std::make_unique<AudioOutput>());
        opened = owned.back()->open(48000, 2) && opened;
        owned.back()->write(data.data(), 1024);
        owned.back()->play();
        outputs.push_back(owned.back().get());
    }
    check(opened, "eight open");
    auto started = std::chrono::steady_clock::now();
    AudioOutput::closeAll(outputs);
    auto took = std::chrono::duration_cast<std::chrono::milliseconds>(std::chrono::steady_clock::now() - started).count();
    printf("        %lld ms\n", static_cast<long long>(took));
    check(took < 40, "one drain wait, not eight");
    check(FakeAx::voicesOut() == 0, "every voice back");
    check(outputs[0]->write(data.data(), 1024) == 0, "a closed output takes nothing");
}

// Made-up allocations for RingBlock: addresses only, never touched, handed out in order. The
// physical address is the effective one plus 0x40000000, as MEM2 maps, so 0x20000000 is a block line.
std::vector<uintptr_t> handOut;
size_t handedOut = 0;
std::vector<uintptr_t> released;

void* fakeAllocate(size_t, size_t)
{
    return handedOut < handOut.size() ? reinterpret_cast<void*>(handOut[handedOut++]) : nullptr;
}

void fakeRelease(void* block)
{
    released.push_back(reinterpret_cast<uintptr_t>(block));
}

uint32_t fakePhysical(uintptr_t effective)
{
    return static_cast<uint32_t>(effective + 0x40000000);
}

Audio::RingBlock::Taken takeFrom(std::vector<uintptr_t> addresses, size_t bytes)
{
    handOut = std::move(addresses);
    handedOut = 0;
    released.clear();
    return Audio::RingBlock::take(bytes, bytes / 2, fakeAllocate, fakeRelease, fakePhysical);
}

void ringBlock()
{
    printf("the rings' block\n");
    // Two rings of 16384 frames.
    const size_t bytes = 2 * 16384 * 2;
    auto taken = takeFrom({ 0x1fff8000, 0x20010000 }, bytes);
    check(taken.block == reinterpret_cast<void*>(0x20010000) && taken.oneBlock && taken.tries == 2,
        "a block across the line is passed over for the next");
    check(released.size() == 1 && released[0] == 0x1fff8000, "and freed once one fits");
    check(taken.physical == 0x60010000, "the physical start is the one kept");

    taken = takeFrom({ 0x1fff0000, 0x1fff8000 }, bytes);
    check(taken.block == reinterpret_cast<void*>(0x1fff0000) && taken.oneBlock && taken.tries == 1 && released.empty(),
        "one ending right under the line fits at once");

    taken = takeFrom({ 0x1fff8000, 0x1fff9000, 0x1fffa000, 0x1fffb000, 0x20010000 }, bytes);
    check(!taken.block && taken.crossed && taken.tries == Audio::RingBlock::kTries,
        "after kTries with a ring across the line there's no block");
    check(released.size() == Audio::RingBlock::kTries, "and every one is freed");

    taken = takeFrom({ 0x1fff9000, 0x1fffa000, 0x1fffb000, 0x1fff8000, 0x20010000 }, bytes);
    check(taken.block == reinterpret_cast<void*>(0x1fff8000) && !taken.oneBlock && taken.tries == Audio::RingBlock::kTries,
        "after kTries the last is used when the line falls between two rings");
    check(released.size() == Audio::RingBlock::kTries - 1, "and the others freed");

    taken = takeFrom({ }, bytes);
    check(!taken.block && !taken.tries, "no memory, no block");

    AudioOutput output;
    output.open(48000, 2);
    check(FakeAx::voicesOut() == 2, "a stereo output takes two voices");
    output.close();
}

bool moves(AudioOutput& output)
{
    uint64_t before = output.played();
    std::this_thread::sleep_for(40ms);
    return output.played() > before;
}

void protection()
{
    printf("AX's protection calls\n");
    auto data = samples(8192);
    AudioOutput output;
    unsigned retried = Audio::Protect::counts().retried;

    FakeAx::inFrame(3);
    bool opened = output.open(48000, 2);
    output.write(data.data(), 8192);
    output.play();
    check(opened && moves(output), "a Begin in a frame is tried again and the voices play");
    check(Audio::Protect::counts().retried > retried, "and counted");
    check(FakeAx::sectionsOpen() == 0, "no section left open");
    output.close();

    output.open(48000, 2);
    output.write(data.data(), 8192);
    FakeAx::userEndInFrame(3);
    output.play();
    check(FakeAx::sectionsOpen() == 0, "an AXUserEnd in a frame is tried again till the section closes");
    check(moves(output), "and the voices play");
    output.close();

    // An End that never got through, as before the calls were tried again.
    AXUserBegin();
    output.open(48000, 2);
    output.write(data.data(), 8192);
    output.play();
    check(!moves(output), "a section left open holds a new output's voices still");
    check(output.describe().find("AX user section open") != std::string::npos, "which describe() says");
    check(Audio::Voices::shared().closeLeftOpen() == 1, "closeLeftOpen() ends the one left open");
    check(FakeAx::sectionsOpen() == 0 && moves(output), "and the voices play");
    check(Audio::Voices::shared().closeLeftOpen() == 0, "with none open it ends none");
    output.close();
}

} // namespace

// AX takes back a playing voice and the fake keeps it moving, the way it plays for its new owner.
void voiceTakenBack()
{
    printf("a voice AX takes back\n");
    AudioOutput output;
    check(output.open(48000, 2), "opens");
    const AXVoice* first = FakeAx::voiceAt(0);
    const AXVoice* second = FakeAx::voiceAt(1);
    auto data = samples(8192);
    output.write(data.data(), 8192);
    output.play();
    std::this_thread::sleep_for(30ms);
    uint64_t held = output.played();
    check(held > 0, "the clock ran before");
    FakeAx::takeBack(first);
    uint16_t tv = first ? FakeAx::tvVolume(first, 0) : 0;
    uint16_t kept = second ? FakeAx::tvVolume(second, 1) : 0;
    std::this_thread::sleep_for(30ms);
    check(output.played() == held, "the clock holds instead of following the new owner");
    output.setBus(Audio::Bus { 0, 1 });
    check(first && FakeAx::tvVolume(first, 0) == tv, "the bus leaves the taken voice's mix alone");
    check(second && FakeAx::tvVolume(second, 1) != kept, "and sets the kept one's");
    output.pause();
    check(first && FakeAx::playing(first), "a pause leaves the taken voice playing");
    check(second && !FakeAx::playing(second), "and stops the kept one");
    check(output.describe().find("taken back") != std::string::npos, "the log line says it");
    output.close();
    // The new owner is done with it.
    if (first) {
        AXSetVoiceState(const_cast<AXVoice*>(first), AX_VOICE_STATE_STOPPED);
        AXFreeVoice(const_cast<AXVoice*>(first));
    }
    check(output.open(48000, 2), "opens again with voices of its own");
    output.write(data.data(), 8192);
    output.play();
    std::this_thread::sleep_for(30ms);
    check(output.played() > 0, "and the clock runs");
    output.close();
}

// A voice the new owner is done with, for the next open.
void giveBack(const AXVoice* voice)
{
    if (voice) {
        AXSetVoiceState(const_cast<AXVoice*>(voice), AX_VOICE_STATE_STOPPED);
        AXFreeVoice(const_cast<AXVoice*>(voice));
    }
}

// Web Audio's destination keeps a few wakes queued and has no stuck watch: lost() tells it to open
// the output again, and the clock runs on.
void destinationReopens()
{
    printf("a destination that loses a voice\n");
    AudioOutput output;
    check(output.open(48000, 2), "opens");
    auto data = samples(2048);
    output.write(data.data(), 2048);
    output.play();
    std::this_thread::sleep_for(20ms);
    check(!output.lost(), "nothing lost while it plays");
    const AXVoice* first = FakeAx::voiceAt(0);
    FakeAx::takeBack(first);
    size_t queued = output.queued();
    std::this_thread::sleep_for(30ms);
    check(output.queued() == queued && output.lost(), "a voice taken back: the queue stays and lost() says so");
    output.close();
    giveBack(first);
    check(output.open(48000, 2), "opens again");
    check(!output.lost(), "with voices of its own");
    output.write(data.data(), 2048);
    output.play();
    std::this_thread::sleep_for(30ms);
    check(output.queued() < 2048, "and what's queued plays");
    output.close();
}

// A parked output whose voice AX took back closes, since its tail never plays.
void parkedLost()
{
    printf("a parked output that loses a voice\n");
    auto output = std::make_unique<AudioOutput>();
    check(output->open(48000, 2), "opens");
    auto data = samples(8192);
    output->write(data.data(), 8192);
    output->play();
    std::this_thread::sleep_for(10ms);
    const AXVoice* first = FakeAx::voiceAt(0);
    FakeAx::takeBack(first);
    auto& handoff = AudioHandoff::shared();
    handoff.park(std::move(output), 48000, Audio::Layout::standard(2), samples(48000));
    check(handoff.parked(), "parked");
    for (int wait = 0; wait < 40 && handoff.parked(); ++wait)
        std::this_thread::sleep_for(50ms);
    check(!handoff.parked(), "closes within its grace, though the tail hasn't played");
    handoff.closeAll();
    giveBack(first);
}

int main()
{
    race();
    closesWhileFeeding();
    converterClock();
    voiceTakenBack();
    destinationReopens();
    parkedLost();
    openCloseLoop();
    closeAllOnce();
    ringBlock();
    protection();
    Audio::Output::stop();
    check(!Audio::Output::up(), "AX quit at the end");
    printf(failures ? "%d FAILED\n" : "all passed\n", failures);
    return failures ? 1 : 0;
}
