// The video sync trace's measures on the Mac, over a fake page: the see-through hole against the
// video's box, a page that scrolls 3 px a frame with the picture and the controls in step and a
// frame behind, and the line a second of that makes. make media-unit-test runs it.

#include "VideoSync.h"

#include <cstdint>
#include <cstdio>
#include <string>
#include <vector>

using namespace Present;

static int failures = 0;

#define CHECK(condition)                                                          \
    do {                                                                          \
        if (!(condition)) {                                                       \
            std::printf("%s:%d: failed: %s\n", __FILE__, __LINE__, #condition);   \
            ++failures;                                                           \
        }                                                                         \
    } while (0)

struct Box {
    int x { 0 };
    int y { 0 };
    int width { 0 };
    int height { 0 };
};

// An opaque page with a see-through hole where hole says.
struct Page {
    static constexpr int kWidth = 320;
    static constexpr int kHeight = 200;
    std::vector<uint32_t> pixels = std::vector<uint32_t>(kWidth * kHeight, 0xff202020);

    explicit Page(const Box& hole)
    {
        for (int y = std::max(hole.y, 0); y < std::min(hole.y + hole.height, kHeight); ++y) {
            for (int x = std::max(hole.x, 0); x < std::min(hole.x + hole.width, kWidth); ++x)
                pixels[y * kWidth + x] = 0;
        }
    }

    int apart(const Box& box) const { return holeApart(pixels.data(), kWidth, kWidth, kHeight, box); }
};

static void hole()
{
    std::printf("the page's hole\n");
    Box box { 40, 50, 160, 90 };
    CHECK(Page(box).apart(box) == 0);
    Box lower = box;
    lower.y += 3;
    CHECK(Page(box).apart(lower) == 3);
    CHECK(Page({ 0, 0, 0, 0 }).apart(box) == kNoHole);
    CHECK(Page(box).apart({ 400, 50, 160, 90 }) == 0);
    // Scrolled partly off the top: the cut box and the hole both start at row 0.
    Box above { 40, -30, 160, 90 };
    CHECK(Page(above).apart(above) == 0);
    CHECK(edgesApart(box, lower) == 3);
    Box wider = box;
    wider.width += 5;
    CHECK(edgesApart(box, wider) == 5);
}

// Ten frames of a page scrolling up 3 px a frame. The picture fills the box the frame took with the
// page, as Biscotti Web's unlockPage() hands them over. The controls are laid out a frame behind
// when controlsLag, as on the app's layer, and with the page otherwise.
static SyncWindow scroll(bool controlsLag)
{
    SyncWindow window;
    unsigned pictureRun = 0;
    unsigned controlsRun = 0;
    Box before;
    Box controls { 40, 80, 160, 90 };
    for (int frame = 0; frame < 10; ++frame) {
        Box box { 40, 80 - 3 * frame, 160, 90 };
        Page page(box);
        ++window.frames;
        window.moved += edgesApart(box, before) != 0;
        before = box;
        countApart(window.picture, pictureRun, page.apart(box));
        countApart(window.controls, controlsRun, edgesApart(controlsLag ? controls : box, box));
        controls = box;
    }
    return window;
}

static void scrolling()
{
    std::printf("a page scrolling under a video\n");
    SyncWindow inStep = scroll(false);
    CHECK(inStep.frames == 10 && inStep.moved == 10);
    CHECK(inStep.picture.frames == 0 && inStep.controls.frames == 0);
    std::string line = syncLine(inStep);
    CHECK(line == "10 frames drew the video box and 10 moved it; the picture off the page's hole in 0, 0 px and 0 frames in a row at most; "
                  "the controls off the box in 0, 0 px and 0 frames in a row at most");
    std::printf("  in step: %s\n", line.c_str());

    SyncWindow behind = scroll(true);
    CHECK(behind.picture.frames == 0);
    // The first frame's controls are where the page starts, so nine frames are 3 px off.
    CHECK(behind.controls.frames == 9 && behind.controls.most == 3 && behind.controls.longest == 9);
    std::printf("  controls a frame behind: %s\n", syncLine(behind).c_str());

    unsigned run = 0;
    SyncCount count;
    countApart(count, run, 1);
    CHECK(count.frames == 0 && run == 0);
    countApart(count, run, 4);
    countApart(count, run, 2);
    countApart(count, run, 0);
    countApart(count, run, 6);
    CHECK(count.frames == 3 && count.most == 6 && count.longest == 2 && run == 1);
}

static void lines()
{
    std::printf("the trace's line\n");
    CHECK(syncLine({ }).empty());
    SyncWindow window;
    window.frames = 60;
    window.moved = 12;
    window.unchecked = 2;
    window.noControls = 60;
    window.picture = { 3, 4, 2 };
    CHECK(syncLine(window) == "60 frames drew the video box and 12 moved it; the picture off the page's hole in 3, 4 px and 2 frames in a row "
                              "at most (2 frames' pages not looked at); no box for the controls");
    window.noHole = 5;
    CHECK(syncLine(window) == "60 frames drew the video box and 12 moved it; the picture off the page's hole in 3, 4 px and 2 frames in a row "
                              "at most (2 frames' pages not looked at) (5 frames' pages opaque at the box's middle); no box for the controls");
}

int main()
{
    hole();
    scrolling();
    lines();
    std::printf(failures ? "%d FAILED\n" : "all passed\n", failures);
    return failures ? 1 : 0;
}
