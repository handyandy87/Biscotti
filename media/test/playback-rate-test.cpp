// PlaybackRate.h's pieces on the Mac:
//
//   playback-rate-test
//
// The rates an element gets and the caps, the timeline's times across rate changes, the
// resampler's lengths and its untouched rate 1, a frame rate from units out of order, and the
// decoder cap going down only when the decoder falls behind. Exits 1 on any failure.

#include "PlaybackRate.h"

#include <cmath>
#include <cstdio>
#include <vector>

namespace {

unsigned failures = 0;

void check(bool ok, const char* what)
{
    if (!ok) {
        ++failures;
        printf("FAIL: %s\n", what);
    }
}

bool near(double a, double b, double within = 1e-6)
{
    return std::fabs(a - b) <= within;
}

void rateChecks()
{
    check(Media::rateToPlay(1, 2) == 1, "1 plays at 1");
    check(Media::rateToPlay(1.5, 2) == 1.5, "1.5 plays at 1.5");
    check(Media::rateToPlay(3, 2) == 2, "3 plays at the fastest");
    check(Media::rateToPlay(0.25, 2) == 0.5, "0.25 plays at the slowest");
    check(Media::rateToPlay(2, 1.25) == 1.25, "2 plays at the cap");
    check(Media::rateToPlay(0.5, 1) == 0.5, "a cap of 1 still plays slower");
    check(Media::rateToPlay(2, 0) == 1 && Media::rateToPlay(0.5, 0) == 1, "a cap of 0 plays everything at 1");
    check(Media::rateToPlay(0, 2) == 1, "0 plays at 1");
    check(Media::rateToPlay(-1, 2) == 1, "a rate below 0 plays at 1");
    check(Media::rateToPlay(NAN, 2) == 1, "NaN plays at 1");

    check(Media::quarterBelow(1.99) == 1.75, "1.99 steps down to 1.75");
    check(Media::quarterBelow(1.25) == 1.25, "1.25 stays");
    check(Media::pixelCap(1920, 1080, 30, 70e6) == 1, "1080p30 caps at 1");
    check(Media::pixelCap(1920, 1080, 60, 70e6) == 1, "1080p60 caps at 1");
    check(Media::pixelCap(1280, 720, 60, 70e6) == 1.25, "720p60 caps at 1.25");
    check(Media::pixelCap(1280, 720, 30, 70e6) == 2, "720p30 caps at 2");
    check(Media::pixelCap(854, 480, 30, 70e6) == 2, "480p30 caps at 2");
    check(Media::pixelCap(1280, 720, 0, 70e6) == 2, "no frame rate yet caps at 2");
    check(Media::pixelCap(1920, 1080, 60, 0) == 2, "no limit caps at 2");
}

void timelineChecks()
{
    Media::RateTimeline timeline;
    check(!timeline.valid(), "a new timeline has nothing");
    timeline.reset(0, 10, 1, 48000);
    check(near(timeline.timeAt(48000), 11), "a second of frames at 1 is a second");
    timeline.mark(48000, 2);
    check(near(timeline.timeAt(48000), 11), "the mark keeps its frame's time");
    check(near(timeline.timeAt(96000), 13), "a second of frames at 2 is two seconds");
    check(near(timeline.timeAt(24000), 10.5), "a frame before the mark keeps rate 1");
    check(timeline.rateAt(24000) == 1 && timeline.rateAt(50000) == 2, "each frame has its mark's rate");
    timeline.mark(96000, 0.5);
    check(near(timeline.timeAt(144000), 13.5), "a second of frames at 0.5 is half a second");
    check(timeline.marks() == 3, "three marks");
    timeline.mark(96000, 0.5);
    check(timeline.marks() == 3, "the same rate again adds no mark");
    timeline.mark(72000, 1);
    check(timeline.marks() == 3 && near(timeline.timeAt(72000), 12) && near(timeline.timeAt(96000), 12.5),
        "a mark before the last one replaces the ones after it");
    timeline.forget(100000);
    check(timeline.marks() == 1 && near(timeline.timeAt(120000), 13), "forget keeps the mark played frames are on");

    Media::RateTimeline tail;
    tail.reset(4800, 5, 1, 48000);
    check(near(tail.timeAt(0), 4.9), "a frame before the first mark counts back at its rate");
}

std::vector<int16_t> ramp(size_t frames, uint32_t channels)
{
    std::vector<int16_t> out(frames * channels);
    for (size_t frame = 0; frame < frames; ++frame) {
        for (uint32_t channel = 0; channel < channels; ++channel)
            out[frame * channels + channel] = static_cast<int16_t>(frame * 4 + channel);
    }
    return out;
}

void resamplerChecks()
{
    auto in = ramp(1024, 2);
    std::vector<int16_t> out;
    Media::RateResampler one;
    one.run(in.data(), 1024, 2, 1, out);
    check(out == in, "rate 1 goes through untouched");

    for (double rate : { 2.0, 1.5, 0.5, 0.75 }) {
        Media::RateResampler resampler;
        std::vector<int16_t> whole;
        resampler.run(in.data(), 1024, 2, rate, whole);
        Media::RateResampler split;
        std::vector<int16_t> parts;
        for (size_t at = 0; at < 1024; at += 100)
            split.run(in.data() + at * 2, std::min<size_t>(100, 1024 - at), 2, rate, parts);
        char what[96];
        snprintf(what, sizeof(what), "rate %.2f gives the frames over the rate", rate);
        check(std::fabs(static_cast<double>(whole.size() / 2) - 1024 / rate) <= 2, what);
        snprintf(what, sizeof(what), "rate %.2f split over calls comes out the same", rate);
        check(parts == whole, what);
        bool line = true;
        for (size_t frame = 0; frame < whole.size() / 2; ++frame)
            line = line && near(whole[frame * 2], frame * rate * 4, 1) && near(whole[frame * 2 + 1], frame * rate * 4 + 1, 1);
        snprintf(what, sizeof(what), "rate %.2f lands on the line between frames", rate);
        check(line, what);
    }

    Media::RateResampler back;
    std::vector<int16_t> out2;
    back.run(in.data(), 512, 2, 2, out2);
    size_t before = out2.size();
    back.run(in.data() + 512 * 2, 512, 2, 1, out2);
    check(out2.size() - before >= 511 * 2 && out2.size() - before <= 513 * 2, "back at 1 gives every frame");
    check(out2.back() == in.back(), "back at 1 ends on the last frame untouched");
}

void frameRateChecks()
{
    Media::FrameRate rate;
    check(rate.fps() == 0, "no units, no frame rate");
    // IBBP order at 30 fps.
    double order[] = { 0, 3, 1, 2, 6, 4, 5, 9, 7, 8 };
    for (unsigned group = 0; group < 3; ++group) {
        for (double unit : order)
            rate.unit((group * 10 + unit) / 30.0);
    }
    check(near(rate.fps(), 30, 0.01), "30 units out of order read as 30 fps");
}

void capChecks()
{
    Media::DecodeCap cap;
    double wall = 0;
    double clock = 0;
    // At 2x on a 60 fps video, the decoder putting out every picture the clock needs.
    for (int step = 0; step < 100; ++step) {
        cap.look(wall, clock, true, 2, 60);
        for (int picture = 0; picture < 12; ++picture)
            cap.picture();
        wall += 0.1;
        clock += 0.2;
    }
    check(cap.cap() == 2, "a decoder that keeps up leaves the cap at 2");

    // The same, putting out 90 pictures a wall second where 120 are needed: 0.75 of them.
    for (int step = 0; step < 40; ++step) {
        cap.look(wall, clock, true, 2, 60);
        for (int picture = 0; picture < 9; ++picture)
            cap.picture();
        wall += 0.1;
        clock += 0.2;
    }
    check(cap.cap() == 1.5, "a decoder at 0.75 of what 2x needs caps at 1.5");
    check(near(cap.share(), 0.75, 0.05), "the share is about 0.75");

    Media::DecodeCap paused;
    for (int step = 0; step < 100; ++step) {
        paused.look(wall, clock, step % 10 != 0, 2, 60);
        wall += 0.1;
    }
    check(paused.cap() == 2, "no stretch that wasn't steady lowers the cap");

    Media::DecodeCap atOne;
    for (int step = 0; step < 100; ++step) {
        atOne.look(wall, clock, true, 1, 60);
        wall += 0.1;
        clock += 0.1;
    }
    check(atOne.cap() == 2, "rate 1 measures nothing");

    Media::DecodeCap slow;
    for (int step = 0; step < 40; ++step) {
        slow.look(wall, clock, true, 2, 60);
        for (int picture = 0; picture < 3; ++picture)
            slow.picture();
        wall += 0.1;
        clock += 0.2;
    }
    check(slow.cap() == 1, "a decoder far behind caps at 1, no lower");
}

} // namespace

int main()
{
    rateChecks();
    timelineChecks();
    resamplerChecks();
    frameRateChecks();
    capChecks();
    printf("%s\n", failures ? "FAIL" : "OK");
    return failures ? 1 : 0;
}
