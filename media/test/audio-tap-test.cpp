// AudioTap on the Mac: the cases one step at a time, then a writer thread that plays like an output
// against a fake render thread that reads the way AudioDestinationWiiU does, four quanta a wake.
// make audio-tap-tsan runs it under ThreadSanitizer. Exits 1 on any failure.

#include "AudioTap.h"

#include <chrono>
#include <cmath>
#include <cstdio>
#include <cstdlib>
#include <initializer_list>
#include <thread>
#include <utility>
#include <vector>

namespace {

int failures = 0;

void check(bool ok, const char* what)
{
    printf("%s: %s\n", ok ? "ok" : "FAIL", what);
    if (!ok)
        ++failures;
}

constexpr uint32_t kRate = 48000;
constexpr double kLead = 0.04;

constexpr uint64_t kPeriod = 20000;

// A sample that says where it was written, so a read shows whether it came out in order. Positions
// come back modulo kPeriod.
int16_t sampleAt(uint64_t position)
{
    return static_cast<int16_t>(position % kPeriod) + 1;
}

uint64_t positionOf(float value)
{
    return static_cast<uint64_t>(std::lrint(value * 32768.0f)) - 1;
}

bool at(const std::vector<float>& samples, size_t index, uint64_t position)
{
    return positionOf(samples[index]) == position % kPeriod;
}

std::vector<int16_t> stereo(uint64_t from, size_t frames)
{
    std::vector<int16_t> samples;
    for (size_t frame = 0; frame < frames; ++frame) {
        samples.push_back(sampleAt(from + frame));
        samples.push_back(static_cast<int16_t>(-sampleAt(from + frame)));
    }
    return samples;
}

struct Read {
    std::vector<float> left;
    std::vector<float> right;
    size_t got { 0 };
};

Read read(Media::AudioTap& tap, size_t frames, double lead = kLead)
{
    Read result;
    result.left.assign(frames, 9);
    result.right.assign(frames, 9);
    float* outputs[] = { result.left.data(), result.right.data() };
    result.got = tap.read(outputs, 2, frames, lead);
    return result;
}

void steps()
{
    const uint64_t lead = static_cast<uint64_t>(kLead * kRate);

    {
        Media::AudioTap tap;
        uint32_t rate = 0;
        uint32_t channels = 0;
        check(!tap.format(rate, channels), "no format before a write");
        Read nothing = read(tap, 128);
        check(!nothing.got && nothing.left[0] == 0 && nothing.right[127] == 0, "silence before a write");
    }

    {
        Media::AudioTap tap;
        auto samples = stereo(0, 16384);
        tap.write(0, samples.data(), 16384, kRate, 2, 1);
        uint32_t rate = 0;
        uint32_t channels = 0;
        check(tap.format(rate, channels) && rate == kRate && channels == 2, "the format is the last write's");
        tap.played(1000);
        Read first = read(tap, 128);
        check(first.got == 128 && at(first.left, 0, 1000 + lead), "the first read jumps to played plus the lead");
        check(first.right[5] == -first.left[5], "the second channel stays apart");
        bool inOrder = true;
        for (size_t frame = 1; frame < 128; ++frame)
            inOrder = inOrder && positionOf(first.left[frame]) == positionOf(first.left[frame - 1]) + 1;
        check(inOrder, "a read comes out in order");
        Read second = read(tap, 128);
        check(at(second.left, 0, 1000 + lead + 128), "the next read goes on from the last");

        // Played moves on by less than a read: the reader stays ahead by the slack at most.
        tap.played(1100);
        Read third = read(tap, 128);
        check(third.got == 128 && at(third.left, 0, 1000 + lead + 256), "a reader a bit ahead keeps going");

        // Played stops, as it does for a pause: the reader reads whole quanta up to the slack and
        // then waits.
        uint64_t slack = static_cast<uint64_t>(Media::AudioTap::kSlack * kRate);
        uint64_t next = 1000 + lead + 384;
        for (int wake = 0; wake < 40; ++wake) {
            Read one = read(tap, 128);
            if (one.got != 128)
                break;
            next += 128;
        }
        check(next <= 1100 + lead + slack && next + 128 > 1100 + lead + slack, "a paused output holds the reader at the slack");
        Read held = read(tap, 128);
        check(!held.got && held.left[0] == 0 && tap.holds() == 1, "a held reader gets silence");

        // It waits until what plays is back at it, then goes on where it stopped.
        tap.played(1100 + slack / 2);
        check(!read(tap, 128).got, "the reader waits until what plays reaches it");
        tap.played(next - lead);
        Read resumed = read(tap, 128);
        check(resumed.got == 128 && at(resumed.left, 0, next), "after the wait it goes on where it was");

        // Far behind, as after the render thread stalled: it jumps to where it should be.
        tap.played(9000);
        unsigned jumps = tap.jumps();
        Read caught = read(tap, 128);
        check(tap.jumps() == jumps + 1 && at(caught.left, 0, 9000 + lead), "a reader far behind jumps to played plus the lead");
    }

    {
        // A new output: nothing from before comes out, and its frame 0 follows what was written.
        Media::AudioTap tap;
        auto samples = stereo(0, 4000);
        tap.write(0, samples.data(), 4000, kRate, 2, 1);
        tap.played(100);
        read(tap, 128);
        tap.restart();
        tap.played(0);
        Read gap = read(tap, 128);
        check(!gap.got, "after a restart nothing from before comes out");
        auto next = stereo(4000, 4000);
        tap.write(0, next.data(), 4000, kRate, 2, 1);
        Read after = read(tap, 128);
        check(after.got == 128 && at(after.left, 0, 4000 + lead), "the new output's frames follow on");
    }

    {
        // Mono goes to both channels, and the gain applies.
        Media::AudioTap tap;
        std::vector<int16_t> mono(4000, 16384);
        tap.write(0, mono.data(), 4000, kRate, 1, 0.5f);
        tap.played(0);
        Read both = read(tap, 128);
        check(both.got == 128 && both.left[3] == 0.25f && both.right[3] == 0.25f, "mono goes to both channels with the gain");
        float* one[] = { both.left.data() };
        check(tap.read(one, 1, 128, kLead) == 128, "one output channel takes the first");
    }

    {
        // A write past the last one leaves silence between.
        Media::AudioTap tap;
        auto samples = stereo(0, 1000);
        tap.write(0, samples.data(), 1000, kRate, 2, 1);
        auto later = stereo(3000, 2000);
        tap.write(3000, later.data(), 2000, kRate, 2, 1);
        tap.played(1000);
        Read hole = read(tap, 128);
        check(hole.got == 128 && hole.left[0] == 0 && hole.left[79] == 0 && at(hole.left, 80, 3000), "a hole between writes is silence");
        // A write over frames already written leaves them be.
        auto again = stereo(4000, 2000);
        tap.write(4000, again.data(), 2000, kRate, 2, 1);
        tap.played(4500 - lead);
        Read over = read(tap, 128);
        check(at(over.left, 0, 4500) && at(over.left, 127, 4627), "a write over what's written only adds what's new");
    }

    {
        // A reader that stops reading: the writer fills the ring and drops the rest, and what was
        // dropped comes out as silence once the reader is back.
        Media::AudioTap tap;
        auto samples = stereo(0, 1000);
        tap.write(0, samples.data(), 1000, kRate, 2, 1);
        tap.played(0);
        read(tap, 128);
        uint64_t written = 1000;
        while (written < lead + Media::AudioTap::kFrames + 20000) {
            auto more = stereo(written, 1000);
            tap.write(written, more.data(), 1000, kRate, 2, 1);
            written += 1000;
        }
        tap.played(written - 5000 - lead);
        Read back = read(tap, 128);
        check(back.got == 128 && back.left[0] == 0, "what didn't fit comes out as silence");
        auto fresh = stereo(written, 1000);
        tap.write(written, fresh.data(), 1000, kRate, 2, 1);
        tap.played(written - lead);
        Read after = read(tap, 128);
        check(after.got == 128 && at(after.left, 0, written), "writes after it come out again");
    }
}

// What a stream of read frames says about the tap. A frame of 0 is silence. Sound is in order when
// each frame follows the one before it, and a step forward past that is a skip: the reader jumped.
// A repeated or earlier frame is a step back.
struct Order {
    size_t first { 0 };
    size_t silent { 0 };
    size_t late { 0 };
    size_t skips { 0 };
    size_t backs { 0 };
};

// The reader starts at what plays plus the lead, and the writer's first burst may not have reached
// it yet. Silence after the first sound is allowed in the frames the lead and slack cover at the
// output's rate (70 ms), a scheduling allowance for the writer's first pass. Past that the writer
// is 16384 frames ahead, so there's none.
constexpr size_t kStartup = static_cast<size_t>((kLead + Media::AudioTap::kSlack) * kRate);

Order order(const std::vector<float>& left)
{
    Order result;
    while (result.first < left.size() && left[result.first] == 0)
        ++result.first;
    bool have = false;
    uint64_t last = 0;
    for (size_t index = result.first; index < left.size(); ++index) {
        if (left[index] == 0) {
            ++result.silent;
            if (index - result.first >= kStartup)
                ++result.late;
            continue;
        }
        uint64_t position = positionOf(left[index]);
        if (have && position != (last + 1) % kPeriod) {
            uint64_t ahead = (position + kPeriod - last) % kPeriod;
            if (ahead > 0 && ahead < kPeriod / 2)
                ++result.skips;
            else
                ++result.backs;
        }
        last = position;
        have = true;
    }
    return result;
}

// What the tap promises about a run that made jumps jumps: sound at all, in order, no step back, a
// skip only for a jump, and silence only in the startup window.
bool inOrder(const std::vector<float>& left, unsigned jumps)
{
    Order result = order(left);
    return result.first < left.size() && !result.backs && result.skips <= jumps && !result.late
        && result.silent <= kStartup;
}

std::vector<float> stream(std::initializer_list<std::pair<uint64_t, size_t>> runs)
{
    std::vector<float> left;
    for (auto run : runs) {
        for (size_t frame = 0; frame < run.second; ++frame)
            left.push_back(run.first ? sampleAt(run.first + frame) / 32768.0f : 0.0f);
    }
    return left;
}

// The check has to be able to fail: streams a healthy tap can't make.
void orderChecks()
{
    check(inOrder(stream({ { 0, 512 }, { 1920, 300 }, { 0, 200 }, { 2220, 5000 } }), 1),
        "a start with a gap of silence before the writer catches up is in order");
    check(inOrder(stream({ { 1920, 1000 }, { 4000, 1000 } }), 1), "a jump is a skip the tap counted");
    check(!inOrder(stream({ { 1920, 1000 }, { 4000, 1000 } }), 0), "a skip the tap didn't count fails");
    check(!inOrder(std::vector<float>(20000, 0.0f), 1), "a tap fed silence fails");
    std::vector<float> half;
    for (uint64_t block = 0; block < 100; ++block) {
        if (!(block & 1)) {
            auto part = stream({ { 1920 + block * 64, 64 } });
            half.insert(half.end(), part.begin(), part.end());
        }
    }
    check(!inOrder(half, 1), "a tap that drops half its frames fails");
    check(!inOrder(stream({ { 1920, 500 }, { 2100, 500 } }), 1), "a repeated frame fails");
    check(!inOrder(stream({ { 1920, 5000 }, { 0, 300 }, { 6920, 5000 } }), 1), "silence after the startup window fails");
    check(!inOrder(stream({ { 0, 512 }, { 1920, 100 }, { 0, static_cast<size_t>(kStartup + 1) }, { 2020, 100 } }), 1),
        "silence longer than the allowance fails");
}

// An output at 48 kHz against a fake render thread, for ThreadSanitizer and for the timing.
void threads()
{
    Media::AudioTap tap;
    const double seconds = 2;
    std::atomic<bool> done { false };
    auto begin = std::chrono::steady_clock::now();
    auto elapsed = [begin] {
        return std::chrono::duration<double>(std::chrono::steady_clock::now() - begin).count();
    };

    // The backend's audio thread: keeps 16384 frames written ahead of what plays, and says what's
    // played every 5 ms.
    std::thread writer([&] {
        uint64_t written = 0;
        tap.restart();
        while (!done) {
            uint64_t played = static_cast<uint64_t>(elapsed() * kRate);
            tap.played(played);
            while (written < played + 16384) {
                auto samples = stereo(written, 1024);
                tap.write(written, samples.data(), 1024, kRate, 2, 1);
                written += 1024;
            }
            std::this_thread::sleep_for(std::chrono::milliseconds(5));
        }
    });

    // The render thread: four quanta a wake, every 512 frames.
    std::vector<float> left;
    std::vector<double> offsets;
    std::thread reader([&] {
        std::vector<float> l(128);
        std::vector<float> r(128);
        float* outputs[] = { l.data(), r.data() };
        double next = 0;
        while (elapsed() < seconds) {
            for (int quantum = 0; quantum < 4; ++quantum) {
                tap.read(outputs, 2, 128, kLead);
                left.insert(left.end(), l.begin(), l.end());
            }
            double now = elapsed();
            // How far the last frame read is from played plus the lead, within half a period.
            if (left.back() != 0 && now > 0.2) {
                int64_t expected = static_cast<int64_t>(now * kRate + kLead * kRate) % kPeriod;
                int64_t off = static_cast<int64_t>(positionOf(left.back())) - expected;
                off = (off + 3 * static_cast<int64_t>(kPeriod) / 2) % static_cast<int64_t>(kPeriod) - static_cast<int64_t>(kPeriod) / 2;
                offsets.push_back(static_cast<double>(off) / kRate);
            }
            next += 512.0 / kRate;
            if (next > now)
                std::this_thread::sleep_for(std::chrono::duration<double>(next - now));
        }
    });
    reader.join();
    done = true;
    writer.join();

    Order result = order(left);
    double worst = 0;
    for (double offset : offsets)
        worst = std::max(worst, std::fabs(offset));
    printf("%zu frames read, %zu silent after the first sound, %zu skips, %zu steps back, %u jumps, %u holds, %u underruns, worst drift %.1f ms\n",
        left.size(), result.silent, result.skips, result.backs, tap.jumps(), tap.holds(), tap.underruns(), worst * 1000);
    check(result.first < left.size(), "the render thread gets the output's frames");
    check(inOrder(left, tap.jumps()), "what it gets is in order, skips only for jumps, silence only at the start");
    check(worst < Media::AudioTap::kSlack + 0.02, "it stays within the slack of what plays plus the lead");
}

} // namespace

int main()
{
    steps();
    orderChecks();
    threads();
    printf("%s\n", failures ? "FAIL" : "OK");
    return failures ? 1 : 0;
}
