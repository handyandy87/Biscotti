// TvBuffer.h: which TV buffer each scan mode and PRESENT_TV_1080P get, the fallback when 1920x1080
// doesn't fit, the units-to-pixels scale, and the video box on a 1280x720 and a 1920x1080 buffer.

#include "TvBuffer.h"

#include <cmath>
#include <cstdio>

namespace {

int failures = 0;

void expect(bool ok, const char* what)
{
    if (!ok) {
        fprintf(stderr, "tv-buffer-test: FAIL %s\n", what);
        ++failures;
    }
}

bool near(float a, float b)
{
    return std::fabs(a - b) < 0.001f;
}

bool sameBox(const Present::TvBox& a, float x, float y, float width, float height)
{
    return near(a.x, x) && near(a.y, y) && near(a.width, width) && near(a.height, height);
}

using Present::TvBuffer;
using Present::TvRender;
using Present::TvScan;

void switches()
{
    expect(!Present::tv1080Asked(nullptr), "unset is off");
    expect(Present::tv1080Asked("1"), "1 is on");
    expect(Present::tv1080Asked("on"), "on is on");
    expect(!Present::tv1080Asked("0"), "0 is off");
    expect(!Present::tv1080Asked(""), "empty is off");
    expect(!Present::tv1080Asked("yes"), "yes is off");
}

void choices()
{
    TvBuffer buffer = Present::chooseTvBuffer(TvScan::Scan1080p, true, true);
    expect(buffer.mode == TvRender::Wide1080 && buffer.width == 1920 && buffer.height == 1080, "1080p asked gets 1920x1080");
    expect(buffer.pictureWidth == 1280 && buffer.pictureHeight == 720, "under a 1280x720 picture");

    buffer = Present::chooseTvBuffer(TvScan::Scan1080p, true, false);
    expect(buffer.mode == TvRender::Wide720 && buffer.width == 1280 && buffer.height == 720, "1080p not asked stays 1280x720");

    buffer = Present::chooseTvBuffer(TvScan::Scan1080i, true, true);
    expect(buffer.mode == TvRender::Wide720 && buffer.width == 1280, "1080i asked stays 1280x720");

    buffer = Present::chooseTvBuffer(TvScan::Scan720p, true, true);
    expect(buffer.mode == TvRender::Wide720 && buffer.width == 1280, "720p asked stays 1280x720");

    buffer = Present::chooseTvBuffer(TvScan::Other, true, true);
    expect(buffer.mode == TvRender::Wide720 && buffer.width == 1280, "576i asked stays 1280x720");

    buffer = Present::chooseTvBuffer(TvScan::Scan480, true, true);
    expect(buffer.mode == TvRender::Wide480 && buffer.width == 854 && buffer.height == 480 && buffer.pictureWidth == 854,
        "480p wide gets 854x480 asked or not");

    buffer = Present::chooseTvBuffer(TvScan::Scan480, false, false);
    expect(buffer.mode == TvRender::Standard480 && buffer.width == 640 && buffer.pictureWidth == 640, "480p 4:3 gets 640x480");
}

void fallback()
{
    TvBuffer smaller {};
    expect(Present::smallerTvBuffer(Present::chooseTvBuffer(TvScan::Scan1080p, true, true), smaller), "1920x1080 has a smaller one");
    expect(smaller.mode == TvRender::Wide720 && smaller.width == 1280 && smaller.height == 720 && smaller.pictureWidth == 1280,
        "and it's 1280x720 with the same picture");
    expect(!Present::smallerTvBuffer(smaller, smaller), "1280x720 has none");
    expect(!Present::smallerTvBuffer(Present::chooseTvBuffer(TvScan::Scan480, true, false), smaller), "854x480 has none");
}

void scales()
{
    expect(near(Present::tvPixelScale(Present::chooseTvBuffer(TvScan::Scan1080p, true, true)), 1.5f), "1920x1080 is 1.5 pixels a unit");
    expect(near(Present::tvPixelScale(Present::chooseTvBuffer(TvScan::Scan1080p, true, false)), 1), "1280x720 is 1");
    expect(near(Present::tvPixelScale(Present::chooseTvBuffer(TvScan::Scan480, true, false)), 1), "854x480 is 1");
}

void boxes()
{
    // The whole page on the TV, its video box a 16:9 band in the middle.
    Present::TvBox whole { 0, 0, 1280, 720 };
    Present::TvBox video { 160, 90, 960, 540 };
    Present::TvBox onScreen = Present::pageBoxOnScreen(whole, 1280, 720, video);
    expect(sameBox(onScreen, 160, 90, 960, 540), "a page over the whole TV keeps its box");
    expect(sameBox(Present::bufferBox(onScreen, 1), 160, 90, 960, 540), "a 1280x720 buffer draws it at the same pixels");
    expect(sameBox(Present::bufferBox(onScreen, 1.5f), 240, 135, 1440, 810), "a 1920x1080 buffer draws it 1.5 times as big");

    // A full-screen hole is the whole buffer at either size.
    Present::TvBox full = Present::pageBoxOnScreen(whole, 1280, 720, whole);
    expect(sameBox(Present::bufferBox(full, 1.5f), 0, 0, 1920, 1080), "a full-page hole is all of 1920x1080");

    // The page drawn smaller and moved, the box going with it.
    Present::TvBox half { 320, 180, 640, 360 };
    onScreen = Present::pageBoxOnScreen(half, 1280, 720, video);
    expect(sameBox(onScreen, 400, 225, 480, 270), "a page at half size takes its box along");
    expect(sameBox(Present::bufferBox(onScreen, 1.5f), 600, 337.5f, 720, 405), "and in 1920x1080 pixels");

    // The GamePad's page is 854x480 over a 1280x720 page.
    onScreen = Present::pageBoxOnScreen({ 0, 0, 854, 480 }, 1280, 720, whole);
    expect(sameBox(onScreen, 0, 0, 854, 480), "the GamePad's full hole is its whole screen");

    expect(sameBox(Present::pageBoxOnScreen(whole, 0, 720, video), 0, 0, 0, 0), "no page, no box");
}

void pictures()
{
    // A 1920x1080 picture in a full-screen hole: 1.5:1 smaller on 1280x720, drawn at its size on 1920x1080.
    expect(near(Present::pictureToBuffer(1920, 1080, 1280, 720, 1), 1.5f), "1080p video on 1280x720 is 1.5:1 smaller");
    expect(near(Present::pictureToBuffer(1920, 1080, 1280, 720, 1.5f), 1), "and 1:1 on 1920x1080");
    expect(near(Present::pictureToBuffer(1280, 720, 1280, 720, 1.5f), 1280.0f / 1920), "720p video gets drawn up on 1920x1080");
    expect(near(Present::pictureToBuffer(1920, 1080, 640, 360, 1.5f), 2), "a half-size box is 2:1 smaller there");
    expect(near(Present::pictureToBuffer(100, 100, 0, 0, 1), 100), "an empty box counts as one pixel");
}

} // namespace

int main()
{
    switches();
    choices();
    fallback();
    scales();
    boxes();
    pictures();
    if (failures) {
        fprintf(stderr, "tv-buffer-test: %d failed\n", failures);
        return 1;
    }
    printf("tv-buffer-test: all passed\n");
    return 0;
}
