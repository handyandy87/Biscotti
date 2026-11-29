// The hand cursors, MotionPlus's pointer hold and tilt scrolling on the Mac, on a fake clock with
// fake samples. make wiimote-cursor-test runs it. With --sprites <file> it also writes the hands
// it lays out, one piece a line, for a render on the Mac.

#include "WiimoteBattery.h"
#include "WiimoteCursor.h"
#include "WiimoteLogic.h"

#include <cmath>
#include <cstdio>
#include <cstring>
#include <utility>
#include <vector>

using namespace Present;
using Kind = WiimoteEvent::Kind;
using Action = WiimoteAction;

static int failures = 0;

#define CHECK(condition)                                                          \
    do {                                                                          \
        if (!(condition)) {                                                       \
            std::printf("%s:%d: failed: %s\n", __FILE__, __LINE__, #condition);   \
            ++failures;                                                           \
        }                                                                         \
    } while (0)

constexpr int64_t kSample = 1000000 / 180;
constexpr int64_t kMs = 1000;
constexpr uint32_t kCoreA = 0x0800, kCoreOne = 0x0200, kCoreTwo = 0x0100;

static bool near(float a, float b, float slop = 0.01f) { return std::fabs(a - b) <= slop; }

struct Rig {
    explicit Rig(const WiimoteConfig& config = plain())
        : logic(config)
    {
    }

    static WiimoteConfig plain()
    {
        WiimoteConfig config;
        config.set("WIIMOTE_POINTER_MAP", "-1,1,-1,1");
        return config;
    }

    void connect(int channel)
    {
        // The first sample is dropped, and the next one's buttons wait for their release.
        logic.connected(channel, WiimoteExtension::Core, now);
        feed(channel, sample());
        feed(channel, sample());
        take();
    }

    static WiimoteSample sample(uint32_t hold = 0)
    {
        WiimoteSample s;
        s.extension = WiimoteExtension::Core;
        s.coreHold = hold;
        s.accY = -1;
        return s;
    }

    static WiimoteSample at(float x, float y, uint32_t hold = 0)
    {
        WiimoteSample s = sample(hold);
        s.posValid = 2;
        s.posX = 2 * x - 1;
        s.posY = 2 * y - 1;
        return s;
    }

    void feed(int channel, WiimoteSample s)
    {
        now += kSample;
        s.time = now;
        logic.feed(channel, s);
        logic.tick(now);
    }

    void hold(int channel, const WiimoteSample& s, int64_t duration)
    {
        for (int64_t end = now + duration; now < end;)
            feed(channel, s);
        take();
    }

    // The pointer swept a little back and forth at x, y.
    void sweep(int channel, float x, float y, int64_t duration)
    {
        int n = 0;
        for (int64_t end = now + duration; now < end; ++n)
            feed(channel, at(x + (n % 2 ? 0.03f : 0), y));
        take();
    }

    void take() { logic.take(events); }

    int count(Kind kind, Action action = Action::None) const
    {
        int n = 0;
        for (auto& e : events) {
            if (e.kind == kind && (action == Action::None || e.action == action))
                ++n;
        }
        return n;
    }

    float scrolled() const
    {
        float dy = 0;
        for (auto& e : events) {
            if (e.kind == Kind::Scroll)
                dy += e.dy;
        }
        return dy;
    }

    WiimoteLogic logic;
    int64_t now { 1000000 };
    std::vector<WiimoteEvent> events;
};

static void testConfig()
{
    WiimoteConfig config;
    CHECK(config.motion.cursors == WiimoteCursors::All && config.motion.cursorHide == 4000000);
    CHECK(config.motion.motionPlus && config.motion.mplsHold == 300000);
    CHECK(config.motion.tilt && config.motion.tiltChord == (WiimoteButton::One | WiimoteButton::Two));
    CHECK(config.set("WIIMOTE_CURSORS", "one") && config.motion.cursors == WiimoteCursors::One);
    CHECK(!config.set("WIIMOTE_CURSORS", "two") && config.motion.cursors == WiimoteCursors::One);
    CHECK(config.set("WIIMOTE_CURSOR_HIDE", "2.5") && config.motion.cursorHide == 2500000);
    CHECK(config.set("WIIMOTE_CURSOR_HIDE", "0") && config.motion.cursorHide == 0);
    CHECK(!config.set("WIIMOTE_CURSOR_HIDE", "-1"));
    CHECK(config.set("WIIMOTE_MOTIONPLUS", "0") && !config.motion.motionPlus);
    CHECK(config.set("WIIMOTE_MPLS_HOLD", "150") && config.motion.mplsHold == 150000);
    CHECK(!config.set("WIIMOTE_MPLS_HOLD", "5000"));
    CHECK(config.set("WIIMOTE_TILT_CHORD", "b+a") && config.motion.tiltChord == (WiimoteButton::A | WiimoteButton::B));
    CHECK(config.set("WIIMOTE_TILT_CHORD", "plus+minus"));
    CHECK(!config.set("WIIMOTE_TILT_CHORD", "1+1") && !config.set("WIIMOTE_TILT_CHORD", "1") && !config.set("WIIMOTE_TILT_CHORD", "x+y"));
    CHECK(config.motion.tiltChord == (WiimoteButton::Plus | WiimoteButton::Minus));
    CHECK(config.set("WIIMOTE_TILT_HOLD", "250") && config.motion.tiltHold == 250000);
    CHECK(config.set("WIIMOTE_TILT_SCROLL", "0") && !config.motion.tilt);
    CHECK(config.set("WIIMOTE_TILT_GYRO", "0") && !config.motion.tiltGyro);
}

// The hide time the look tests use.
constexpr int64_t kTestHide = 4000000;

static void testLook()
{
    using namespace WiimoteMotionTuning;
    const int64_t timeout = 500000;
    WiimotePointerRaw raw;
    raw.connected = raw.havePos = true;
    raw.x = 0.25f;
    raw.y = 0.75f;
    raw.owner = raw.ownerShown = true;
    raw.lastValid = raw.lastMove = 10000000;
    int64_t t = raw.lastMove;
    auto look = [&](int64_t at, WiimoteCursors mode = WiimoteCursors::All, int64_t h = kTestHide) {
        return wiimotePointerLook(raw, at, mode, h, timeout);
    };

    WiimotePointerState s = look(t);
    CHECK(s.shown && s.x == 0.25f && s.y == 0.75f && !s.faded && s.alpha == 1);
    // Fades at 2 s over the ramp, stays faded, goes over the ramp from 4 s.
    CHECK(look(t + 1999000).alpha == 1);
    s = look(t + 2000000 + kCursorRamp / 2);
    CHECK(s.shown && !s.faded && near(s.alpha, (1 + kFadedAlpha) / 2));
    s = look(t + 3000000);
    CHECK(s.shown && s.faded && near(s.alpha, kFadedAlpha));
    s = look(t + 4000000 + kCursorRamp / 2);
    CHECK(s.shown && s.faded && near(s.alpha, kFadedAlpha / 2));
    CHECK(!look(t + 4000000 + kCursorRamp).shown);
    // Never with hide 0, and never while A is held.
    CHECK(look(t + 60000000, WiimoteCursors::All, 0).alpha == 1);
    raw.grabbing = true;
    s = look(t + 60000000);
    CHECK(s.shown && s.grabbing && s.alpha == 1);
    raw.grabbing = false;
    // The owner follows the logic, whatever its pos's age.
    raw.ownerShown = false;
    CHECK(!look(t).shown);
    // Another channel shows with All while its pos is recent, never with One.
    raw.owner = false;
    CHECK(look(t + timeout - 1).shown && !look(t + timeout).shown);
    CHECK(!look(t, WiimoteCursors::One).shown);
    raw.owner = raw.ownerShown = true;
    CHECK(!look(t, WiimoteCursors::Off).shown);
    raw.blocked = true;
    CHECK(!look(t).shown);
    raw.blocked = false;
    raw.connected = false;
    CHECK(!look(t).shown);
}

static void testSprites()
{
    WiimotePointerState state;
    state.shown = true;
    state.alpha = 1;
    WiimoteCursorSprite out[4];

    // Player 1 at the fingertip 100, 200: shadow, glow, hand, outline, as the layout's rects.
    CHECK(wiimoteCursorSprites(0, state, WiimoteCursorLook::Hand, 100, 200, 1, out) == 4);
    CHECK(out[0].texture == WiimoteCursorTexture::BaseShadow && near(out[0].left, 61.78f) && near(out[0].top, 193.76f));
    CHECK((out[0].color & 0xff) == 200);
    CHECK(out[1].texture == WiimoteCursorTexture::BaseShadow && out[1].black == 0x0099ff00 && out[0].black == 0x80808000 && out[0].white == 0x969696ff && near(out[1].right - out[1].left, 104.832f));
    CHECK(out[2].texture == WiimoteCursorTexture::Base && near(out[2].left, 62.279f) && near(out[2].bottom - out[2].top, 98.842f));
    CHECK(out[3].texture == WiimoteCursorTexture::BaseAlpha1 && out[3].white == 0x008cffff && out[3].color == 0xffffffff);

    // Player 3 grabbing, on a 1080p TV.
    state.grabbing = true;
    CHECK(wiimoteCursorSprites(2, state, WiimoteCursorLook::Hand, 960, 540, 1.5f, out) == 4);
    CHECK(out[0].texture == WiimoteCursorTexture::HoldShadow && out[2].texture == WiimoteCursorTexture::Hold);
    CHECK(out[3].texture == WiimoteCursorTexture::HoldAlpha3 && out[3].white == 0x00a65fff);
    CHECK(near(out[3].left, 960 - 38.22f * 1.5f) && near(out[3].right - out[3].left, 99.84f * 1.5f));

    // Faded: no shadow, everything at the state's alpha.
    state.grabbing = false;
    state.faded = true;
    state.alpha = 64.0f / 255;
    CHECK(wiimoteCursorSprites(3, state, WiimoteCursorLook::Hand, 0, 0, 1, out) == 3);
    CHECK(out[0].black == 0xff800000 && out[2].texture == WiimoteCursorTexture::BaseAlpha4);
    CHECK((out[1].color & 0xff) == 64 && (out[2].color & 0xff) == 64);

    // The GamePad's look: the shadow alone, under the fingertip.
    state.faded = false;
    state.alpha = 1;
    CHECK(wiimoteCursorSprites(1, state, WiimoteCursorLook::ShadowOnly, 10, 10, 0.5f, out) == 1);
    CHECK(out[0].texture == WiimoteCursorTexture::BaseShadow && near(out[0].top, 10 - 12.48f * 0.5f));

    // Nothing for a hidden hand, a bad channel or no alpha.
    state.shown = false;
    CHECK(wiimoteCursorSprites(0, state, WiimoteCursorLook::Hand, 0, 0, 1, out) == 0);
    state.shown = true;
    CHECK(wiimoteCursorSprites(4, state, WiimoteCursorLook::Hand, 0, 0, 1, out) == 0);
    state.alpha = 0;
    CHECK(wiimoteCursorSprites(0, state, WiimoteCursorLook::Hand, 0, 0, 1, out) == 0);
    CHECK(std::strcmp(wiimoteCursorTextureName(WiimoteCursorTexture::HoldShadow), "layouts/DpdCursor/timg/CursorHoldShadow^q.bflim") == 0);
}

static void testPointerRaw()
{
    Rig rig;
    rig.connect(0);
    rig.connect(1);
    CHECK(!rig.logic.pointerRaw(0).havePos);
    rig.sweep(0, 0.5f, 0.5f, 100 * kMs);
    WiimotePointerRaw raw = rig.logic.pointerRaw(0);
    CHECK(raw.connected && raw.havePos && raw.owner && raw.ownerShown && !raw.grabbing);
    int64_t moved = raw.lastMove;
    // Creeping under kCursorStill isn't a move, a press is.
    rig.hold(0, Rig::at(0.501f, 0.5f), 50 * kMs);
    CHECK(rig.logic.pointerRaw(0).lastMove == moved);
    rig.hold(0, Rig::at(0.501f, 0.5f, kCoreA), 20 * kMs);
    raw = rig.logic.pointerRaw(0);
    CHECK(raw.grabbing && raw.lastMove > moved);
    rig.hold(0, Rig::at(0.501f, 0.5f), 20 * kMs);
    CHECK(!rig.logic.pointerRaw(0).grabbing);
    // A second remote that points without moving much keeps its hand, not the pointer.
    rig.hold(1, Rig::at(0.2f, 0.2f), 50 * kMs);
    raw = rig.logic.pointerRaw(1);
    CHECK(raw.havePos && !raw.owner && near(raw.x, 0.2f, 0.04f));

    // MotionPlus going on changes the extension number, not the device: nothing is let go.
    rig.events.clear();
    WiimoteSample s = Rig::at(0.5f, 0.5f);
    s.extension = WiimoteExtension::MotionPlus;
    rig.hold(0, s, 50 * kMs);
    CHECK(rig.count(Kind::Extension) == 0 && rig.count(Kind::PointerHide) == 0);
    CHECK(rig.logic.info(0).extension == WiimoteExtension::MotionPlus && rig.logic.pointerOwner() == 0);
}

static void testGyroHold()
{
    // The IR drops while the remote turns left at a tenth of a turn a second.
    auto run = [](const WiimoteConfig& config, bool mpls) {
        Rig rig(config);
        rig.connect(0);
        rig.sweep(0, 0.5f, 0.5f, 100 * kMs);
        float startX = rig.logic.pointerRaw(0).x;
        rig.events.clear();
        WiimoteSample lost = Rig::sample();
        lost.extension = WiimoteExtension::MotionPlus;
        lost.mplsValid = mpls;
        lost.gyroY = 0.1f;
        rig.hold(0, lost, 450 * kMs);
        return std::make_pair(rig.logic.pointerRaw(0).x - startX, rig.count(Kind::PointerMove));
    };
    WiimoteConfig config = Rig::plain();
    auto held = run(config, true);
    // 0.3 s at 36 degrees a second is 10.8 degrees, 0.65 pos units, a third of the 2-unit picture.
    // Nose left moves it left, and it stops at the hold.
    CHECK(held.first < -0.3f && held.first > -0.35f && held.second == 1);
    CHECK(run(config, false).second == 0);
    config.set("WIIMOTE_MPLS_HOLD", "0");
    CHECK(run(config, true).second == 0);
    config.set("WIIMOTE_MPLS_HOLD", "100");
    auto shorter = run(config, true);
    CHECK(shorter.first > -0.12f && shorter.first < -0.1f);
}

// A remote tilted nose up by degrees from (0, -1, 0), with the guessed axis signs.
static WiimoteSample tilted(float degrees, uint32_t hold = 0)
{
    WiimoteSample s = Rig::sample(hold);
    float r = degrees / 57.29578f;
    s.accY = -std::cos(r);
    s.accZ = WiimoteMotionTuning::kNoseUpAccZ * std::sin(r);
    return s;
}

static void testTiltChord()
{
    Rig rig;
    rig.connect(0);
    // 1 alone still goes out, after the pair's wait, and a quick tap too.
    rig.hold(0, Rig::sample(kCoreOne), 120 * kMs);
    CHECK(rig.count(Kind::Press, Action::Back) == 1);
    rig.hold(0, Rig::sample(), 20 * kMs);
    rig.hold(0, Rig::sample(kCoreOne), 30 * kMs);
    rig.hold(0, Rig::sample(), 20 * kMs);
    CHECK(rig.count(Kind::Press, Action::Back) == 2 && rig.count(Kind::Release, Action::Back) == 2);
    // The pair held short does nothing at all.
    rig.events.clear();
    rig.hold(0, Rig::sample(kCoreOne), 20 * kMs);
    rig.hold(0, Rig::sample(kCoreOne | kCoreTwo), 200 * kMs);
    rig.hold(0, Rig::sample(), 50 * kMs);
    CHECK(rig.events.empty());
    // Held for half a second: on, once, and nothing else.
    rig.hold(0, Rig::sample(kCoreOne | kCoreTwo), 600 * kMs);
    CHECK(rig.count(Kind::Tilt) == 1 && rig.events.back().pointer && rig.logic.tiltOn(0));
    rig.hold(0, Rig::sample(kCoreTwo), 50 * kMs);
    rig.hold(0, Rig::sample(), 50 * kMs);
    CHECK(rig.events.size() == 1);
    // Again: off.
    rig.hold(0, Rig::sample(kCoreOne | kCoreTwo), 600 * kMs);
    rig.hold(0, Rig::sample(), 50 * kMs);
    CHECK(rig.count(Kind::Tilt) == 2 && !rig.events.back().pointer && !rig.logic.tiltOn(0));
    CHECK(rig.count(Kind::Press) == 0);
    // 2 while A is held goes out at once with no wait.
    rig.events.clear();
    rig.hold(0, Rig::sample(kCoreA), 30 * kMs);
    rig.hold(0, Rig::sample(kCoreA | kCoreTwo), 10 * kMs);
    rig.hold(0, Rig::sample(kCoreTwo), 30 * kMs);
    rig.hold(0, Rig::sample(), 30 * kMs);
    CHECK(rig.count(Kind::Press, Action::Select) == 1 && rig.count(Kind::Release, Action::Select) == 1);

    // Switched off, 1 is Back at once.
    WiimoteConfig off = Rig::plain();
    off.set("WIIMOTE_TILT_SCROLL", "0");
    Rig plain(off);
    plain.connect(0);
    plain.hold(0, Rig::sample(kCoreOne), 10 * kMs);
    CHECK(plain.count(Kind::Press, Action::Back) == 1);
    plain.hold(0, Rig::sample(kCoreOne | kCoreTwo), 600 * kMs);
    CHECK(plain.count(Kind::Tilt) == 0);
}

static void testTiltScroll()
{
    Rig rig;
    rig.connect(0);
    rig.hold(0, Rig::sample(kCoreOne | kCoreTwo), 600 * kMs);
    rig.hold(0, Rig::sample(), 50 * kMs);
    CHECK(rig.logic.tiltOn(0));

    // Inside the dead zone: nothing.
    rig.events.clear();
    rig.hold(0, tilted(-4), 500 * kMs);
    CHECK(rig.count(Kind::Scroll) == 0);
    // Nose down 20 degrees for a second scrolls down, merged into one event a take.
    rig.events.clear();
    rig.hold(0, tilted(-20), 1000 * kMs);
    float speed = wiimoteTiltSpeed(-20, WiimoteMotionTuning::kTiltDeadZone, WiimoteMotionTuning::kTiltFull, WiimoteMotionTuning::kTiltMost);
    CHECK(rig.count(Kind::Scroll) == 1);
    CHECK(rig.scrolled() > -speed * 0.8f && rig.scrolled() < -speed * 1.05f);
    // Nose up past full: the cap, up.
    rig.events.clear();
    rig.hold(0, tilted(60), 1000 * kMs);
    CHECK(rig.scrolled() < -WiimoteMotionTuning::kTiltMost * 0.8f && rig.scrolled() >= -WiimoteMotionTuning::kTiltMost * 1.01f);
    // Rolled right scrolls right.
    rig.events.clear();
    WiimoteSample roll = Rig::sample();
    float r = 25 / 57.29578f;
    roll.accX = WiimoteMotionTuning::kRollRightAccX * std::sin(r);
    roll.accY = -std::cos(r);
    rig.hold(0, roll, 500 * kMs);
    float dx = 0;
    for (auto& e : rig.events)
        dx += e.kind == Kind::Scroll ? e.dx : 0;
    CHECK(dx > 100);

    // A drop turns it off with an event.
    rig.events.clear();
    rig.logic.disconnected(0, rig.now);
    rig.take();
    CHECK(rig.count(Kind::Tilt) == 1 && !rig.logic.tiltOn(0));
    // So does the keyboard.
    rig.connect(1);
    rig.hold(1, Rig::sample(kCoreOne | kCoreTwo), 600 * kMs);
    CHECK(rig.logic.tiltOn(1));
    rig.logic.setBlocked(true, rig.now);
    CHECK(!rig.logic.tiltOn(1));
}

static void testTiltGyro()
{
    // A shaking remote reads 2 g, so only the gyro says it pitched: 50 degrees a second nose down.
    auto run = [](bool gyroSwitch, bool mpls) {
        WiimoteConfig config = Rig::plain();
        config.set("WIIMOTE_TILT_GYRO", gyroSwitch ? "1" : "0");
        Rig rig(config);
        rig.connect(0);
        rig.hold(0, Rig::sample(kCoreOne | kCoreTwo), 600 * kMs);
        rig.hold(0, Rig::sample(), 30 * kMs);
        rig.events.clear();
        WiimoteSample s = Rig::sample();
        s.accY = -2;
        s.extension = WiimoteExtension::MotionPlus;
        s.mplsValid = mpls;
        s.gyroX = -WiimoteMotionTuning::kNoseUpRate * 50.0f / 360;
        rig.hold(0, s, 600 * kMs);
        return rig.scrolled();
    };
    CHECK(run(true, true) > 50);
    CHECK(run(true, false) == 0);
    CHECK(run(false, true) == 0);
    CHECK(wiimoteTiltSpeed(3, 6, 35, 1500) == 0 && wiimoteTiltSpeed(-35, 6, 35, 1500) == -1500 && wiimoteTiltSpeed(90, 6, 35, 1500) == 1500);
    CHECK(near(wiimoteTiltSpeed(20.5f, 6, 35, 1500), 375, 1));
}

// One line a piece: screen, channel, texture name, left, top, right, bottom, color, black, white.
static void writeSprites(const char* path)
{
    FILE* file = std::fopen(path, "w");
    if (!file)
        return;
    struct Hand {
        const char* screen;
        int channel;
        bool grabbing, faded;
        float alpha;
        WiimoteCursorLook look;
        float x, y, scale;
    };
    const Hand hands[] = {
        { "tv", 0, false, false, 1, WiimoteCursorLook::Hand, 200, 260, 1 },
        { "tv", 1, true, false, 1, WiimoteCursorLook::Hand, 420, 260, 1 },
        { "tv", 2, false, false, 1, WiimoteCursorLook::Hand, 640, 260, 1 },
        { "tv", 3, true, false, 1, WiimoteCursorLook::Hand, 860, 260, 1 },
        { "tv", 0, false, true, 64.0f / 255, WiimoteCursorLook::Hand, 1080, 260, 1 },
        { "drc", 0, false, false, 1, WiimoteCursorLook::ShadowOnly, 300, 200, 854.0f / 1280 },
        { "drc", 1, false, false, 1, WiimoteCursorLook::Hand, 560, 200, 854.0f / 1280 },
    };
    for (const Hand& hand : hands) {
        WiimotePointerState state;
        state.shown = true;
        state.grabbing = hand.grabbing;
        state.faded = hand.faded;
        state.alpha = hand.alpha;
        WiimoteCursorSprite out[4];
        int n = wiimoteCursorSprites(hand.channel, state, hand.look, hand.x, hand.y, hand.scale, out);
        for (int i = 0; i < n; ++i)
            std::fprintf(file, "%s %d %s %.2f %.2f %.2f %.2f %08x %08x %08x\n", hand.screen, hand.channel,
                wiimoteCursorTextureName(out[i].texture), out[i].left, out[i].top, out[i].right, out[i].bottom, out[i].color,
                out[i].black, out[i].white);
    }
    std::fclose(file);
}

// The fingertip at each corner of a 1280 x 720 picture: all four layers keep the fingertip on the
// corner (the hand hangs past the right and bottom edges and the screen's scissor trims it), and every
// layer still overlaps the picture. Two remotes at one place: each has its own texture and colors, and
// the order the layer draws them in (channel 3 down to 0) leaves player 1's outline on top.
static void testEdges()
{
    WiimotePointerState state;
    state.shown = true;
    state.alpha = 1;
    WiimoteCursorSprite out[4];
    const float corners[4][2] = { { 0, 0 }, { 1279, 0 }, { 0, 719 }, { 1279, 719 } };
    for (auto& corner : corners) {
        int count = wiimoteCursorSprites(0, state, WiimoteCursorLook::Hand, corner[0], corner[1], 1, out);
        CHECK(count == 4);
        for (int i = 0; i < count; ++i) {
            CHECK(out[i].right > 0 && out[i].bottom > 0 && out[i].left < 1280 && out[i].top < 720);
            CHECK(out[i].right > out[i].left && out[i].bottom > out[i].top);
        }
        // The hand's own rect keeps the fingertip inside it.
        CHECK(out[2].left < corner[0] && out[2].right > corner[0] && out[2].top < corner[1] && out[2].bottom > corner[1]);
    }
    WiimoteCursorSprite first[4], second[4];
    CHECK(wiimoteCursorSprites(0, state, WiimoteCursorLook::Hand, 640, 360, 1, first) == 4);
    CHECK(wiimoteCursorSprites(1, state, WiimoteCursorLook::Hand, 640, 360, 1, second) == 4);
    CHECK(first[3].texture != second[3].texture && first[3].white != second[3].white && first[1].black != second[1].black);
    CHECK(near(first[2].left, second[2].left) && near(first[2].top, second[2].top));
}

static void testBattery()
{
    WiimoteBatteryState states[4];
    WiimoteCalibrationRect rects[kBatteryMostRects];
    CHECK(wiimoteBatteryRects(states, 1280, 720, rects, kBatteryMostRects) == 0);
    // Remote 1 full, remote 3 at 1 and charging: eight rects each, the second glyph below the first.
    states[0] = { true, 4, false };
    states[2] = { true, 1, true };
    int count = wiimoteBatteryRects(states, 1280, 720, rects, kBatteryMostRects);
    CHECK(count == 16);
    CHECK(rects[0].color == 0x008cffff && rects[8].color == 0x00a65fff && rects[8].y > rects[0].y + 18);
    // Four bars in the green, and the other glyph's lit bar in the charging blue.
    int green = 0, blue = 0;
    for (int i = 0; i < count; ++i) {
        green += rects[i].color == 0x40d040ff;
        blue += rects[i].color == 0x30a0f0ff;
        CHECK(rects[i].x + rects[i].width <= 1280 && rects[i].y >= 0);
    }
    CHECK(green == 4 && blue == 1);
    // At 0 and 1 the bars are red, at 2 yellow; a 1920 picture scales the same glyph by 1.5.
    states[0] = { true, 2, false };
    states[2] = { };
    CHECK(wiimoteBatteryRects(states, 1920, 1080, rects, kBatteryMostRects) == 8);
    CHECK(near(rects[1].width, 36 * 1.5f) && rects[4].color == 0xe0c030ff && rects[6].color == 0x505050ff);
    // The count never passes what the caller allows.
    states[1] = { true, 3, false };
    CHECK(wiimoteBatteryRects(states, 1280, 720, rects, 5) == 5);
}

int main(int argc, char** argv)
{
    testEdges();
    testBattery();
    testConfig();
    testLook();
    testSprites();
    testPointerRaw();
    testGyroHold();
    testTiltChord();
    testTiltScroll();
    testTiltGyro();
    if (argc == 3 && !std::strcmp(argv[1], "--sprites"))
        writeSprites(argv[2]);
    if (failures) {
        std::printf("%d failed\n", failures);
        return 1;
    }
    std::printf("wiimote cursor: all passed\n");
    return 0;
}
