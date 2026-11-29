// BootHold on the Mac: frames at 60 a second through a launch, with what each screen has on it, and
// when each screen comes on. Prints each launch's frame sequence. make boot-hold-test runs it.

#include "BootHold.h"

#include <cstdio>
#include <cstring>

using namespace Present;

static int failures = 0;

#define CHECK(condition)                                                          \
    do {                                                                          \
        if (!(condition)) {                                                       \
            std::printf("%s:%d: failed: %s\n", __FILE__, __LINE__, #condition);   \
            ++failures;                                                           \
        }                                                                         \
    } while (0)

constexpr double kFrameMs = 1000.0 / 60;

const char* stepName(BootHold::Step step)
{
    switch (step) {
    case BootHold::Step::None:
        return "none";
    case BootHold::Step::Content:
        return "content";
    case BootHold::Step::Back:
        return "back";
    case BootHold::Step::TimedOut:
        return "timed out";
    }
    return "?";
}

// One screen through a run of frames. has(frame) says whether that frame has something on it.
// Returns the frame the screen came on at, or -1, and prints the frames where anything changed.
template<typename Has>
int run(const char* name, BootHold& hold, int frames, double& now, Has has)
{
    int cameOn = -1;
    bool lastHas = false;
    for (int frame = 0; frame < frames; ++frame, now += kFrameMs) {
        bool content = has(frame);
        BootHold::Step step = hold.drawn(content, now);
        bool showing = hold.on() && step == BootHold::Step::None;
        if (frame == 0 || content != lastHas || step != BootHold::Step::None)
            std::printf("  %s frame %d at %.0f ms: %s, %s%s\n", name, frame, now, content ? "something" : "clear only",
                step != BootHold::Step::None ? "comes on, " : "", showing || step != BootHold::Step::None ? "app's frame" : "boot screen");
        if (step != BootHold::Step::None) {
            std::printf("  %s on: %s after %u frames, %.0f ms\n", name, stepName(step), hold.heldFrames(), hold.heldMs(now));
            if (cameOn < 0)
                cameOn = frame;
        }
        lastHas = content;
    }
    return cameOn;
}

// Biscotti Web-like: the GamePad's layer from the first frame, the TV's loading screen 18 s in.
void launchWithLateTV()
{
    std::printf("launch, GamePad layer at once, TV after 18 s:\n");
    BootHold tv, gamePad;
    double tvNow = 0, drcNow = 0;
    int tvOn = run("TV", tv, 1200, tvNow, [](int frame) { return frame >= 1080; });
    int drcOn = run("GamePad", gamePad, 1200, drcNow, [](int) { return true; });
    CHECK(tvOn == 1080);
    CHECK(drcOn == 0);
    CHECK(tv.heldFrames() == 1081);
}

// TwitchU-like: the boot screen images in both overlays from the first frame.
void launchWithOverlays()
{
    std::printf("launch, boot screens in the overlays at once:\n");
    BootHold tv;
    double now = 0;
    CHECK(run("TV", tv, 5, now, [](int) { return true; }) == 0);
}

// Nothing ever drawn: the screen comes on at kMostMs and not before.
void launchWithNothing()
{
    std::printf("launch, nothing drawn:\n");
    BootHold tv;
    double now = 0;
    int on = run("TV", tv, 3700, now, [](int) { return false; });
    // 60 s of frames, give or take one for the clock's rounding.
    CHECK(on >= 3599 && on <= 3601);
    CHECK(tv.on());
}

// After the HOME menu the buffers are new, the screen is off, and the first frame brings it back,
// clear or not, since the app has drawn before.
void backFromHome()
{
    std::printf("launch, then HOME and back with a still page:\n");
    BootHold tv;
    double now = 0;
    CHECK(run("TV", tv, 10, now, [](int frame) { return frame >= 3; }) == 3);
    tv.reset();
    CHECK(!tv.on());
    BootHold::Step step = tv.drawn(false, now);
    std::printf("  TV first frame after HOME: %s\n", stepName(step));
    CHECK(step == BootHold::Step::Back);
    CHECK(tv.on());
    CHECK(tv.heldFrames() == 1);
}

// Once on, nothing more comes out of it until a reset.
void onStaysOn()
{
    BootHold tv;
    CHECK(tv.drawn(true, 0) == BootHold::Step::Content);
    CHECK(tv.drawn(false, 16) == BootHold::Step::None);
    CHECK(tv.drawn(true, 32) == BootHold::Step::None);
    CHECK(tv.on());
    CHECK(tv.heldFrames() == 1);
}

// The frames a Biscotti Web launch draws while the engine starts: 7 draws a frame, nothing on
// either screen but the clear, for 13 s. The hold must stay through all of them, and the first
// frame with the load screen in it brings the screen on and says so in its log line.
void engineStartIsClearOnly()
{
    std::printf("launch, 13 s of clear-only frames, then the load screen:\n");
    BootHold tv;
    double now = 0;
    char line[200];
    unsigned frames = 0;
    for (; now < 13300; now += kFrameMs, ++frames) {
        BootHold::Step step = tv.drawn(false, now, 7);
        CHECK(step == BootHold::Step::None);
        CHECK(!tv.on());
        CHECK(releaseLine(line, sizeof(line), "TV", step, tv, now) == 0 && !line[0]);
    }
    BootHold::Step step = tv.drawn(true, now, 62);
    CHECK(step == BootHold::Step::Content);
    CHECK(tv.on());
    CHECK(tv.heldFrames() == frames + 1);
    int length = releaseLine(line, sizeof(line), "TV", step, tv, now);
    std::printf("  %s\n", line);
    CHECK(length > 0);
    CHECK(std::strstr(line, "boot hold: released after 13317 ms by a frame of 62 draws with content") == line);
    CHECK(std::strstr(line, "on the TV"));
}

// The other two ways out say so as well, and a step of None says nothing.
void releaseLines()
{
    char line[200];
    BootHold hold;
    BootHold::Step step = hold.drawn(false, 0, 3);
    CHECK(releaseLine(line, sizeof(line), "GamePad", step, hold, 0) == 0);
    step = hold.drawn(false, BootHold::kMostMs, 3);
    CHECK(step == BootHold::Step::TimedOut);
    CHECK(releaseLine(line, sizeof(line), "GamePad", step, hold, BootHold::kMostMs) > 0);
    CHECK(std::strstr(line, "boot hold: released after 60000 ms with nothing drawn"));
    hold.reset();
    step = hold.drawn(false, 70000, 5);
    CHECK(step == BootHold::Step::Back);
    CHECK(releaseLine(line, sizeof(line), "GamePad", step, hold, 70000) > 0);
    CHECK(std::strstr(line, "boot hold: released at once on the GamePad"));
}

// A launch with a boot picture: the screen is on at the first frame, the picture is drawn under
// every frame until one has content, and that frame lets it go. The step still says when, and the
// screen needs no enable of its own.
void launchWithPicture()
{
    std::printf("launch, boot picture first, 13 s of clear-only frames, then the load screen:\n");
    BootHold tv;
    tv.picture();
    CHECK(tv.on());
    CHECK(tv.pictured());
    CHECK(tv.drawsPicture());
    double now = 0;
    for (; now < 13300; now += kFrameMs) {
        CHECK(tv.drawn(false, now, 7) == BootHold::Step::None);
        CHECK(tv.drawsPicture());
    }
    BootHold::Step step = tv.drawn(true, now, 62);
    CHECK(step == BootHold::Step::Content);
    CHECK(!tv.drawsPicture());
    CHECK(tv.pictured());
    char line[200];
    CHECK(releaseLine(line, sizeof(line), "TV", step, tv, now) > 0);
    std::printf("  %s\n", line);
    CHECK(tv.drawn(false, now + kFrameMs, 7) == BootHold::Step::None);
    CHECK(!tv.drawsPicture());
}

// The picture times out like the dark screen did, and a screen with no picture never draws one.
void pictureTimesOutAndPlainScreen()
{
    BootHold tv;
    tv.picture();
    CHECK(tv.drawn(false, 0) == BootHold::Step::None);
    CHECK(tv.drawn(false, BootHold::kMostMs) == BootHold::Step::TimedOut);
    CHECK(!tv.drawsPicture());
    BootHold plain;
    CHECK(!plain.drawsPicture());
    CHECK(!plain.pictured());
    CHECK(plain.drawn(false, 0) == BootHold::Step::None);
    CHECK(!plain.on());
}

// After HOME the picture is gone for good: the first frame is a Back step that needs the enable.
void pictureThenHome()
{
    BootHold tv;
    tv.picture();
    CHECK(tv.drawn(true, 0) == BootHold::Step::Content);
    tv.reset();
    CHECK(!tv.on());
    CHECK(!tv.pictured());
    CHECK(!tv.drawsPicture());
    CHECK(tv.drawn(false, 100) == BootHold::Step::Back);
    CHECK(!tv.pictured());
}

int main()
{
    launchWithLateTV();
    launchWithOverlays();
    launchWithNothing();
    backFromHome();
    onStaysOn();
    engineStartIsClearOnly();
    releaseLines();
    launchWithPicture();
    pictureTimesOutAndPlainScreen();
    pictureThenHome();
    if (failures) {
        std::printf("boot-hold-test: %d failed\n", failures);
        return 1;
    }
    std::printf("boot-hold-test: all passed\n");
    return 0;
}
