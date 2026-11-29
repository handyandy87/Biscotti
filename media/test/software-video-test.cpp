// The software picture path on the Mac, with no FFmpeg and no captured media:
//
//   software-video-test
//
// PicturePool's sizes, pitch and alignment, one block per pool, given back at release and when it
// sets up for another size. SoftwareVideo over FakeCodec: slots handed in with units in decode
// order come back with pictures in time order, each holding the pattern for its time, a unit with
// no picture gets its slot back at once, flush lets out what's held and cleanup gives the block
// back. Then 10 s of 29.97 fps through a ring of 10 slots the way FfmpegBackend keeps them, and
// Picker at 60 Hz against a fake audio clock: every picture goes up once and in time order, none
// dropped, each within a frame of the clock, and none decoded into while it's up. Last, units left
// out count by type in DecodeStats' line, and a line with none left out reads as it always has.
// Exits 1 on any failure.

#include "DecodeStats.h"
#include "Demuxer.h"
#include "FakeVideo.h"
#include "Picker.h"
#include "Screen.h"
#include "SoftwareVideo.h"

#include <cmath>
#include <cstdint>
#include <cstdio>
#include <cstring>
#include <deque>
#include <string>
#include <vector>

namespace {

int failures = 0;

void check(bool ok, const char* what)
{
    printf("  %s %s\n", ok ? "ok  " : "FAIL", what);
    failures += !ok;
}

constexpr double kFrame = 1001.0 / 30000;
constexpr int kSlots = 10;
// FfmpegBackend's: the units still to go in that a ready picture has to be no later than.
constexpr size_t kOrderAhead = 4;

// Display index d of a 15-picture GOP with two B pictures between anchors.
char typeAt(int d)
{
    return d % 15 == 0 ? 'I' : d % 3 == 0 ? 'P' : 'B';
}

Media::VodReader::Unit unitAt(int d)
{
    Media::VodReader::Unit unit;
    unit.video = true;
    unit.videoCodec = Media::VideoCodec::Mpeg2;
    unit.time = d * kFrame;
    unit.duration = kFrame;
    unit.pictureType = typeAt(d);
    unit.keyframe = unit.pictureType == 'I';
    unit.reference = unit.pictureType != 'B';
    unit.data.assign(16, static_cast<uint8_t>(d));
    return unit;
}

// count pictures in decode order: each anchor, then the B pictures shown before it.
std::vector<Media::VodReader::Unit> decodeOrder(int count)
{
    std::vector<Media::VodReader::Unit> units;
    std::vector<int> waiting;
    for (int d = 0; d < count; ++d) {
        if (typeAt(d) == 'B') {
            waiting.push_back(d);
            continue;
        }
        units.push_back(unitAt(d));
        for (int b : waiting)
            units.push_back(unitAt(b));
        waiting.clear();
    }
    for (int b : waiting)
        units.push_back(unitAt(b));
    return units;
}

const Media::PicturePool::Picture& pictureIn(Media::SoftwareVideo& video, int slot)
{
    return video.pool().at(slot);
}

// Whether slot's planes hold the pattern for time, at a few places away from the stamped corner.
bool holdsPattern(Media::SoftwareVideo& video, int slot, double time)
{
    const auto& picture = pictureIn(video, slot);
    const auto& y = picture.planes[0];
    const auto& cb = picture.planes[1];
    const auto& cr = picture.planes[2];
    if (Media::FakeCodec::timeIn(y.data) != time)
        return false;
    int points[][2] = { { 9, 0 }, { 100, 37 }, { y.width - 1, y.height - 1 } };
    for (auto& point : points) {
        if (y.data[point[1] * y.pitch + point[0]] != Media::FakeCodec::luma(point[0], point[1], time))
            return false;
        int cx = point[0] / 2, cy = point[1] / 2;
        if (cb.data[cy * cb.pitch + cx] != Media::FakeCodec::cb(cx, cy, time))
            return false;
        if (cr.data[cy * cr.pitch + cx] != Media::FakeCodec::cr(cx, cy, time))
            return false;
    }
    return true;
}

void pool()
{
    printf("PicturePool\n");
    Media::PicturePool pool;
    check(pool.allocate(kSlots, 720, 480), "10 pictures of 720x480 set aside");
    check(Media::PicturePool::blocksHeld() == 1, "in one block");
    const auto& first = pool.at(0);
    check(first.planes[0].width == 720 && first.planes[0].height == 480 && first.planes[1].width == 360
            && first.planes[1].height == 240 && first.planes[2].width == 360 && first.planes[2].height == 240,
        "luma at the picture's size, both chroma planes at half");
    check(first.planes[0].pitch == 768 && first.planes[1].pitch == 512, "rows 256 bytes apart");
    size_t expected = static_cast<size_t>(kSlots) * (768 * 480 + 2 * 512 * 240);
    printf("    %zu bytes\n", pool.bytes());
    check(pool.bytes() == expected, "the block is the pictures' planes and nothing more");
    bool apart = true;
    bool aligned = true;
    bool textures = true;
    const uint8_t* last = nullptr;
    for (int index = 0; index < kSlots; ++index) {
        for (const auto& plane : pool.at(index).planes) {
            size_t size = static_cast<size_t>(plane.pitch) * plane.height;
            apart = apart && (!last || plane.data >= last);
            last = plane.data + size;
            aligned = aligned && !(reinterpret_cast<uintptr_t>(plane.data) % 256);
            textures = textures && plane.texture.surface.image == plane.data && plane.texture.surface.imageSize == size
                && plane.texture.surface.width == static_cast<uint32_t>(plane.width);
        }
    }
    check(apart, "no two planes overlap");
    check(aligned, "every plane starts on 256 bytes");
    check(textures, "each plane's texture is over its own memory");
    check(pool.allocate(kSlots, 1920, 1080) && Media::PicturePool::blocksHeld() == 1 && pool.at(9).planes[0].width == 1920,
        "setting up for 1080p gives the 480 block back first");
    pool.release();
    check(Media::PicturePool::blocksHeld() == 0, "release gives the block back");
    check(!pool.allocate(kSlots, 0, 480) && Media::PicturePool::blocksHeld() == 0, "a picture with no size sets nothing aside");
}

// A codec that holds no picture for any unit, the way one with nothing to show for a unit does.
class EmptyCodec final : public Media::SoftwareCodec {
public:
    const char* name() const override { return "empty"; }
    bool open(int, int) override { return true; }
    void close() override { }
    int send(const Media::VodReader::Unit&) override { return 0; }
    bool receive(Media::YuvPicture&) override { return false; }
    void drain() override { }
    int held() const override { return 0; }
};

void queue()
{
    printf("SoftwareVideo over FakeCodec\n");
    std::vector<std::string> lines;
    {
        Media::SoftwareVideo video(std::make_unique<Media::FakeCodec>(), [&](const std::string& line) { lines.push_back(line); });
        check(video.setup(640, 360, kSlots, 1 << 20) == 0, "sets up");
        std::deque<int> free;
        for (int slot = 0; slot < kSlots; ++slot)
            free.push_back(slot);
        auto units = decodeOrder(30);
        std::vector<double> out;
        bool patterns = true;
        bool slotsOk = true;
        std::vector<int> taken(kSlots, 0);
        auto collect = [&] {
            int slot;
            double time;
            while (video.takeOutput(&slot, &time)) {
                out.push_back(time);
                patterns = patterns && holdsPattern(video, slot, time);
                slotsOk = slotsOk && taken[slot] == 1;
                taken[slot] = 0;
                free.push_back(slot);
            }
        };
        for (const auto& unit : units) {
            int slot = free.front();
            free.pop_front();
            int result = video.decode(unit, slot);
            if (result == WIIU_DECODER_NO_PICTURE)
                free.push_front(slot);
            else
                taken[slot] = 1;
            slotsOk = slotsOk && (result == 0 || result == WIIU_DECODER_NO_PICTURE);
            collect();
        }
        size_t beforeFlush = out.size();
        video.flush();
        collect();
        printf("    %zu units in, %zu pictures out before the flush, %zu after\n", units.size(), beforeFlush, out.size());
        bool ordered = out.size() == units.size();
        for (size_t index = 0; ordered && index < out.size(); ++index)
            ordered = std::fabs(out[index] - index * kFrame) < 1e-9;
        check(beforeFlush == units.size() - 2, "two pictures held back until the flush");
        check(ordered, "pictures come out in time order, every one of them");
        check(patterns, "each slot holds the pattern for its picture's time");
        check(slotsOk, "each slot comes back once, and only after it went in");
        Present::VideoFrame frame;
        frame.format = Present::PictureFormat::Nv12;
        check(video.picture(3, frame) && frame.format == Present::PictureFormat::Yuv420p && frame.luma && frame.chroma && frame.cr
                && frame.luma->surface.image == pictureIn(video, 3).planes[0].data
                && frame.cr->surface.image == pictureIn(video, 3).planes[2].data,
            "picture() hands over a slot's three planes as YUV 4:2:0");
        check(!video.picture(kSlots, frame), "and nothing for a slot past the pool");
        video.cleanup();
        check(Media::PicturePool::blocksHeld() == 0, "cleanup gives the block back");
        check(!video.picture(0, frame), "and no picture after it");
    }
    {
        Media::SoftwareVideo video(std::make_unique<EmptyCodec>(), nullptr);
        video.setup(64, 64, kSlots, 1 << 20);
        check(video.decode(unitAt(0), 4) == WIIU_DECODER_NO_PICTURE, "a unit with no picture gets its slot back at once");
    }
    check(Media::PicturePool::blocksHeld() == 0, "a decoder going away gives its block back");
}

struct Ready {
    int slot;
    double time;
};

void throughPicker()
{
    printf("10 s of 29.97 fps through Picker at 60 Hz\n");
    Media::SoftwareVideo video(std::make_unique<Media::FakeCodec>(), nullptr);
    video.setup(1280, 720, kSlots, 1 << 20);
    auto units = decodeOrder(300);
    std::deque<Media::VodReader::Unit> waiting(units.begin(), units.end());
    std::deque<int> free;
    for (int slot = 0; slot < kSlots; ++slot)
        free.push_back(slot);
    std::deque<Ready> ready;
    Media::Picker picker;
    int shown = -1;
    double shownTime = -1;
    unsigned wentUp = 0, dropped = 0, repeats = 0, backwards = 0, overwritten = 0, wrong = 0, decodedIntoShown = 0;
    double worst = 0;
    bool flushed = false;
    // The audio starts a tenth of a second after the first vsync, the way it waits on its buffer.
    const double start = 0.1;
    for (int vsync = 0; vsync < 60 * 11; ++vsync) {
        double now = vsync / 60.0;
        double clock = std::max(0.0, now - start);
        bool running = now >= start;
        while (!free.empty() && !waiting.empty()) {
            int slot = free.front();
            free.pop_front();
            decodedIntoShown += slot == shown;
            if (video.decode(waiting.front(), slot) == WIIU_DECODER_NO_PICTURE)
                free.push_front(slot);
            waiting.pop_front();
        }
        if (waiting.empty() && !flushed) {
            video.flush();
            flushed = true;
        }
        int slot;
        double time;
        while (video.takeOutput(&slot, &time)) {
            auto at = ready.end();
            while (at != ready.begin() && std::prev(at)->time > time)
                --at;
            ready.insert(at, { slot, time });
        }
        size_t inOrder = ready.size();
        if (!free.empty()) {
            double floor = INFINITY;
            for (size_t index = 0; index < kOrderAhead && index < waiting.size(); ++index)
                floor = std::min(floor, waiting[index].time);
            inOrder = 0;
            while (inOrder < ready.size() && ready[inOrder].time <= floor)
                ++inOrder;
        }
        size_t take = picker.pick(inOrder, [&](size_t index) { return ready[index].time; }, clock, running, shown >= 0, now);
        int chosen = -1;
        double chosenTime = 0;
        for (size_t index = 0; index < take; ++index) {
            if (chosen >= 0) {
                free.push_back(chosen);
                ++dropped;
            }
            chosen = ready.front().slot;
            chosenTime = ready.front().time;
            ready.pop_front();
        }
        if (chosen >= 0) {
            if (shown >= 0)
                free.push_back(shown);
            backwards += chosenTime <= shownTime;
            shown = chosen;
            shownTime = chosenTime;
            ++wentUp;
            if (running)
                worst = std::max(worst, std::fabs(chosenTime - clock));
            Present::VideoFrame frame;
            wrong += !video.picture(shown, frame) || Media::FakeCodec::timeIn(static_cast<const uint8_t*>(frame.luma->surface.image)) != shownTime
                || !holdsPattern(video, shown, shownTime);
        } else if (shown >= 0 && running) {
            repeats += wentUp < 300;
            overwritten += Media::FakeCodec::timeIn(pictureIn(video, shown).planes[0].data) != shownTime;
        }
    }
    printf("    %u went up, %u dropped, %u repeats, %.1f ms off the clock at worst\n", wentUp, dropped, repeats, worst * 1000);
    check(wentUp == 300, "all 300 pictures went up");
    check(!dropped && !backwards, "none dropped, and in time order");
    check(worst <= kFrame + 0.008, "each one within a frame of the clock");
    check(!wrong, "each one showed the pattern for its time");
    check(!decodedIntoShown && !overwritten, "no slot decoded into while it was up");
    check(repeats >= 290 && repeats <= 310, "about every other vsync repeats the picture up until the last one");
    video.cleanup();
}

void stats()
{
    printf("DecodeStats\n");
    Media::DecodeStats plain;
    Media::PictureKind keyframe { true, true, true, 'I' };
    Media::PictureKind b { true, false, false, 'B' };
    plain.decoded(keyframe, 0, 0.010, 0);
    plain.out(0, 0.02);
    std::string line;
    check(plain.line(5, line), "a line after 5 s");
    printf("    %s\n", line.c_str());
    check(line.rfind("5.0 s: I 1 at 10.0 ms, 10.0 worst, 0 non-reference; out ", 0) == 0,
        "with nothing left out it reads as it always has");
    Media::DecodeStats dropping;
    dropping.decoded(keyframe, 0, 0.010, 0);
    dropping.leftOut(b, 1);
    dropping.leftOut(b, 2);
    dropping.leftOut(b, 3);
    dropping.leftOut(Media::PictureKind(), 3);
    check(dropping.line(5, line), "a line with units left out");
    printf("    %s\n", line.c_str());
    check(line.find(" B 0 at 0.0 ms, 0.0 worst, 0 non-reference, 3 left out;") != std::string::npos,
        "B pictures left out count under B");
    check(line.find(" other 0 at 0.0 ms, 0.0 worst, 0 non-reference, 1 left out;") != std::string::npos,
        "one of no known type under other");
}

} // namespace

int main()
{
    pool();
    queue();
    throughPicker();
    stats();
    printf(failures ? "%d FAILED\n" : "all passed\n", failures);
    return failures ? 1 : 0;
}
