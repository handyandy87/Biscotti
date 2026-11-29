// WiimoteLogic on the Mac, with sample streams shaped like the two kpadtest runs: a remote sweeping
// its pointer over the bar, a Pro Controller's sticks and buttons, HOME and longer drops, an
// extension change, two remotes, garbage samples, and ten minutes at 180 Hz with no allocation
// after the start. make wiimote-logic-test runs it.

#include "WiimoteLogic.h"

#include <cstdio>
#include <cstdlib>
#include <limits>
#include <new>
#include <vector>

using namespace Present;
using namespace WiimoteTuning;
using Kind = WiimoteEvent::Kind;
using Action = WiimoteAction;

static int failures = 0;
static size_t allocations = 0;

void* operator new(size_t size)
{
    ++allocations;
    if (void* p = std::malloc(size ? size : 1))
        return p;
    throw std::bad_alloc();
}
void operator delete(void* p) noexcept { std::free(p); }
void operator delete(void* p, size_t) noexcept { std::free(p); }

#define CHECK(condition)                                                          \
    do {                                                                          \
        if (!(condition)) {                                                       \
            std::printf("%s:%d: failed: %s\n", __FILE__, __LINE__, #condition);   \
            ++failures;                                                           \
        }                                                                         \
    } while (0)

// 180 reports a second, read in 60 Hz frames, times in microseconds.
constexpr int64_t kSample = 1000000 / 180;
constexpr int64_t kFrame = 1000000 / 60;
constexpr int64_t kMs = 1000;

// Native bits as KPAD gives them.
constexpr uint32_t kCoreA = 0x0800, kCoreB = 0x0400, kCoreOne = 0x0200, kCoreTwo = 0x0100;
constexpr uint32_t kCoreUp = 0x0008, kCoreDown = 0x0004, kCoreLeft = 0x0001, kCoreRight = 0x0002;
constexpr uint32_t kCorePlus = 0x0010, kCoreMinus = 0x1000, kCoreHome = 0x8000, kCoreZ = 0x2000, kCoreC = 0x4000;
constexpr uint32_t kProA = 0x10, kProB = 0x40, kProX = 0x08, kProY = 0x20, kProL = 0x2000, kProR = 0x200;
constexpr uint32_t kProZL = 0x80, kProZR = 0x04, kProUp = 0x01, kProPlus = 0x400, kProHome = 0x800;
constexpr uint32_t kProStickL = 0x20000, kProStickR = 0x10000, kProLSUp = 0x200000;

struct Rig {
    explicit Rig(const WiimoteConfig& config = { })
        : logic(config)
    {
        events.reserve(4096);
    }

    // Calls feed(now) at every report for duration, with tick and take once a frame.
    template<typename F> void run(int64_t duration, F feed)
    {
        int64_t end = now + duration;
        while (now < end) {
            now += kSample;
            feed(now);
            if (now >= nextFrame) {
                frame();
                nextFrame += kFrame;
            }
        }
        frame();
    }

    void hold(int channel, WiimoteSample s, int64_t duration)
    {
        run(duration, [&](int64_t t) {
            s.time = t;
            logic.feed(channel, s);
        });
    }

    // No samples, as during HOME.
    void idle(int64_t duration)
    {
        int64_t end = now + duration;
        while (now < end) {
            now += kFrame;
            frame();
        }
    }

    void frame()
    {
        logic.tick(now);
        logic.take(events);
    }

    int count(Kind kind, Action action = Action::None, int channel = -1) const
    {
        int n = 0;
        for (auto& e : events) {
            if (e.kind == kind && (action == Action::None || e.action == action) && (channel < 0 || e.channel == channel))
                ++n;
        }
        return n;
    }

    const WiimoteEvent* last(Kind kind) const
    {
        for (size_t i = events.size(); i > 0; --i) {
            if (events[i - 1].kind == kind)
                return &events[i - 1];
        }
        return nullptr;
    }

    // The channel connects, its first report is dropped and the second one latches what it holds.
    void connect(int channel, uint8_t extension, const WiimoteSample& first)
    {
        logic.connected(channel, extension, now);
        hold(channel, first, 2 * kSample);
    }

    WiimoteLogic logic;
    std::vector<WiimoteEvent> events;
    int64_t now { 1000000 };
    int64_t nextFrame { 1000000 };
};

static WiimoteSample remote(uint32_t hold = 0)
{
    WiimoteSample s;
    s.extension = WiimoteExtension::Core;
    s.coreHold = hold;
    s.accY = -1;
    return s;
}

static WiimoteSample pointing(float x, float y, uint32_t hold = 0, int8_t valid = 2)
{
    WiimoteSample s = remote(hold);
    s.posX = x;
    s.posY = y;
    s.posValid = valid;
    return s;
}

static WiimoteSample pro(uint32_t hold = 0, float lx = 0, float ly = 0, float rx = 0, float ry = 0)
{
    WiimoteSample s;
    s.extension = WiimoteExtension::Pro;
    s.extensionHold = hold;
    s.leftX = lx;
    s.leftY = ly;
    s.rightX = rx;
    s.rightY = ry;
    return s;
}

static void unified()
{
    using namespace WiimoteButton;
    CHECK(wiimoteKindOf(0x00) == WiimoteKind::Remote);
    CHECK(wiimoteKindOf(0x05) == WiimoteKind::Remote);
    CHECK(wiimoteKindOf(0x06) == WiimoteKind::Nunchuk);
    CHECK(wiimoteKindOf(0x07) == WiimoteKind::Classic);
    CHECK(wiimoteKindOf(0x1f) == WiimoteKind::Pro);
    CHECK(wiimoteKindOf(0xff) == WiimoteKind::None);
    CHECK(wiimoteKindOf(0xfd) == WiimoteKind::None);
    CHECK(wiimoteUnify(WiimoteKind::Remote, kCoreA | kCoreTwo | kCoreHome | kCoreZ, 0) == (A | Two | Home));
    CHECK(wiimoteUnify(WiimoteKind::Nunchuk, kCoreZ, 0) == Z);
    CHECK(wiimoteUnify(WiimoteKind::Nunchuk, 0, 0x4000) == C);
    // The Pro's own stick emulation bits don't come through: directions come from the sticks.
    CHECK(wiimoteUnify(WiimoteKind::Pro, kProA | kProZR | kProStickL | kProLSUp, 0) == 0);
    CHECK(wiimoteUnify(WiimoteKind::Pro, 0, kProA | kProZR | kProStickL | kProLSUp) == (A | ZR | StickL));
    CHECK(wiimoteUnify(WiimoteKind::Classic, 0, kProA | kProStickL) == A);
    CHECK(wiimoteRotateSideways(Up | A) == (Left | A));
    CHECK(wiimoteRotateSideways(Down | Left | Right) == (Right | Down | Up));
}

static void config()
{
    WiimoteConfig c;
    CHECK(c.enabled && c.pointer && !c.chords && c.gamePadSensorBar && c.grip == WiimoteConfig::Grip::Auto);
    CHECK(c.set("WIIMOTE", "0") && !c.enabled);
    CHECK(c.set("WIIMOTE_POINTER", "0") && !c.pointer);
    CHECK(c.set("WIIMOTE_CHORDS", "1") && c.chords);
    CHECK(c.set("WIIMOTE_SENSOR_BAR", "0") && !c.gamePadSensorBar);
    CHECK(c.set("WIIMOTE_SENSOR_BAR", "auto") && c.gamePadSensorBar);
    CHECK(c.set("WIIMOTE_GRIP", "sideways") && c.grip == WiimoteConfig::Grip::Sideways);
    CHECK(!c.set("WIIMOTE_GRIP", "diagonal") && c.grip == WiimoteConfig::Grip::Sideways);
    CHECK(!c.set("WIIMOTE_CHORDS", "yes") && c.chords);
    CHECK(!c.set("WIIMOTE_SOMETHING", "1"));

    // The stock browser's settings and the remote's outputs.
    CHECK(c.repeatDelay == 750000 && c.repeatPeriod == 250000);
    CHECK(c.set("WIIMOTE_REPEAT", "400,80") && c.repeatDelay == 400000 && c.repeatPeriod == 80000);
    CHECK(!c.set("WIIMOTE_REPEAT", "400") && !c.set("WIIMOTE_REPEAT", "5,80") && !c.set("WIIMOTE_REPEAT", "400,x"));
    CHECK(c.repeatDelay == 400000);
    CHECK(c.pointerPlay == 0.05f && c.crossClamp && !c.balanceBoard);
    CHECK(c.set("WIIMOTE_POINTER_PLAY", "menu") && c.pointerPlay == 0.06f);
    CHECK(c.set("WIIMOTE_POINTER_PLAY", "browser") && c.pointerPlay == 0.05f);
    CHECK(c.set("WIIMOTE_POINTER_PLAY", "0") && c.pointerPlay == 0);
    CHECK(!c.set("WIIMOTE_POINTER_PLAY", "2") && !c.set("WIIMOTE_POINTER_PLAY", "-0.1") && c.pointerPlay == 0);
    CHECK(c.set("WIIMOTE_CROSS_CLAMP", "0") && !c.crossClamp);
    CHECK(c.set("WIIMOTE_BALANCE_BOARD", "1") && c.balanceBoard);
    CHECK(c.rumble && c.rumbleHover && !c.rumbleSelect && c.rumbleConnect && !c.led && c.lowBattery == 1);
    CHECK(c.set("WIIMOTE_RUMBLE", "0") && !c.rumble);
    CHECK(c.set("WIIMOTE_RUMBLE_HOVER", "0") && !c.rumbleHover);
    CHECK(c.set("WIIMOTE_RUMBLE_SELECT", "0") && !c.rumbleSelect);
    CHECK(c.set("WIIMOTE_RUMBLE_SELECT", "1") && c.rumbleSelect);
    CHECK(c.set("WIIMOTE_RUMBLE_CONNECT", "0") && !c.rumbleConnect);
    CHECK(!c.set("WIIMOTE_RUMBLE_TICK", "15"));
    CHECK(c.rumbleSetting && c.set("WIIMOTE_RUMBLE_SETTING", "0") && !c.rumbleSetting);
    CHECK(c.set("WIIMOTE_LED", "1") && c.led);
    CHECK(c.set("WIIMOTE_LOW_BATTERY", "off") && c.lowBattery == -1);
    CHECK(c.set("WIIMOTE_LOW_BATTERY", "2") && c.lowBattery == 2);
    CHECK(!c.set("WIIMOTE_LOW_BATTERY", "4") && !c.set("WIIMOTE_LOW_BATTERY", "") && c.lowBattery == 2);

    // The default span is run 1's valid pos range.
    float x, y;
    c.calibration.map(kRunPosXMin, kRunPosYMin, x, y);
    CHECK(x == 0 && y == 0);
    c.calibration.map(kRunPosXMax, kRunPosYMax, x, y);
    CHECK(std::fabs(x - 1) < 1e-5f && std::fabs(y - 1) < 1e-5f);
    c.calibration.map(9, -9, x, y);
    CHECK(x == 1 && y == 0);

    CHECK(c.set("WIIMOTE_POINTER_MAP", "-1,1,-0.75,0.75"));
    c.calibration.map(0, 0, x, y);
    CHECK(x == 0.5f && y == 0.5f);
    c.calibration.map(-1, 0.75f, x, y);
    CHECK(x == 0 && y == 1);
    CHECK(!c.set("WIIMOTE_POINTER_MAP", "1,1,0,1"));
    CHECK(!c.set("WIIMOTE_POINTER_MAP", "-1,1,0"));
    CHECK(!c.set("WIIMOTE_POINTER_MAP", "-1,1,0,1,2"));
    CHECK(!c.set("WIIMOTE_POINTER_MAP", "-1,nan,0,1"));

    int px, py;
    wiimoteMapTo(0, 1, 10, 20, 1280, 720, px, py);
    CHECK(px == 10 && py == 739);
    wiimoteMapTo(0.5f, 0.5f, 0, 0, 1281, 721, px, py);
    CHECK(px == 640 && py == 360);
}

// Remote buttons, as run 1 pressed them, with the default map.
static void remoteButtons()
{
    Rig rig;
    rig.connect(0, WiimoteExtension::Core, remote());
    CHECK(rig.count(Kind::Connect) == 1);
    CHECK(rig.logic.info(0).connected && rig.logic.info(0).kind == WiimoteKind::Remote);
    struct Row {
        uint32_t bit;
        Action action;
    } rows[] = { { kCoreA, Action::Select }, { kCoreB, Action::Back }, { kCoreOne, Action::Back },
        { kCoreTwo, Action::Select }, { kCorePlus, Action::PlayPause }, { kCoreMinus, Action::Info },
        { kCoreUp, Action::Up }, { kCoreDown, Action::Down }, { kCoreLeft, Action::Left }, { kCoreRight, Action::Right } };
    for (auto& row : rows) {
        rig.events.clear();
        rig.hold(0, remote(row.bit), 150 * kMs);
        rig.hold(0, remote(), 150 * kMs);
        CHECK(rig.count(Kind::Press, row.action) == 1);
        CHECK(rig.count(Kind::Release, row.action) == 1);
        CHECK(rig.count(Kind::Repeat) == 0);
    }
    // HOME belongs to the system.
    rig.events.clear();
    rig.hold(0, remote(kCoreHome), 100 * kMs);
    rig.hold(0, remote(), 100 * kMs);
    CHECK(rig.events.empty());
    // A and 2 both down are one Select.
    rig.hold(0, remote(kCoreA), 50 * kMs);
    rig.hold(0, remote(kCoreA | kCoreTwo), 50 * kMs);
    rig.hold(0, remote(kCoreTwo), 50 * kMs);
    rig.hold(0, remote(), 50 * kMs);
    CHECK(rig.count(Kind::Press, Action::Select) == 1 && rig.count(Kind::Release, Action::Select) == 1);
}

static void repeats()
{
    Rig rig;
    rig.connect(0, WiimoteExtension::Core, remote());
    rig.hold(0, remote(kCoreDown), 1600 * kMs);
    rig.hold(0, remote(), 50 * kMs);
    // Press at 0, again at 750 ms, then every 250 ms up to 1.6 s: 750, 1000, 1250, 1500.
    int repeats = rig.count(Kind::Repeat, Action::Down);
    CHECK(repeats == 4);
    int64_t pressed = 0, first = 0;
    for (auto& e : rig.events) {
        if (e.kind == Kind::Press)
            pressed = e.time;
        if (e.kind == Kind::Repeat && !first)
            first = e.time;
    }
    CHECK(first - pressed >= kRepeatDelay && first - pressed < kRepeatDelay + kSample + kFrame);
    // WIIMOTE_REPEAT=400,80: again at 400 ms, then every 80 ms up to 1 s, 400, 480 ... 960.
    WiimoteConfig quick;
    quick.set("WIIMOTE_REPEAT", "400,80");
    Rig fast(quick);
    fast.connect(0, WiimoteExtension::Core, remote());
    fast.hold(0, remote(kCoreDown), 1000 * kMs);
    CHECK(fast.count(Kind::Repeat, Action::Down) == 8);
    // Select doesn't go again.
    rig.events.clear();
    rig.hold(0, remote(kCoreA), 1000 * kMs);
    CHECK(rig.count(Kind::Repeat) == 0);
    // A page that hasn't taken the last repeat doesn't get another.
    Rig busy;
    busy.connect(0, WiimoteExtension::Core, remote());
    for (int i = 0; i < 180; ++i) {
        busy.now += kSample;
        WiimoteSample s = remote(kCoreUp);
        s.time = busy.now;
        busy.logic.feed(0, s);
    }
    busy.logic.take(busy.events);
    CHECK(busy.count(Kind::Press, Action::Up) == 1 && busy.count(Kind::Repeat, Action::Up) == 0);
}

// Pro Controller sticks, with the numbers run 2 printed just before its direction bits changed.
static void proSticks()
{
    Rig rig;
    rig.connect(0, WiimoteExtension::Pro, pro());
    CHECK(rig.logic.info(0).kind == WiimoteKind::Pro);
    // Off at 0.430 (LSLeft at -0.430), 0.382 (LSUp) and 0.340 (LSDown) before a press.
    rig.hold(0, pro(0, -0.430f, 0), 100 * kMs);
    rig.hold(0, pro(0, 0, 0.382f), 100 * kMs);
    rig.hold(0, pro(0, 0, -0.340f), 100 * kMs);
    CHECK(rig.count(Kind::Press) == 0);
    // Up past the press point, then back down to 0.423, where run 2 still had LSDown on: still held.
    rig.hold(0, pro(0, 0, 0.9f), 100 * kMs);
    rig.hold(0, pro(0, 0, 0.423f), 100 * kMs);
    CHECK(rig.count(Kind::Press, Action::Up) == 1 && rig.count(Kind::Release, Action::Up) == 0);
    rig.hold(0, pro(0, 0, 0.38f), 50 * kMs);
    CHECK(rig.count(Kind::Release, Action::Up) == 1);
    // Rest noise as run 2's x range with y pushed: no direction and analog 0.
    rig.events.clear();
    rig.hold(0, pro(0, 0.116f, -0.089f), 100 * kMs);
    CHECK(rig.events.empty());
    WiimoteAnalog a = rig.logic.analog(0);
    CHECK(a.leftX == 0 && a.leftY == 0);
    rig.hold(0, pro(0, 0, 0), 50 * kMs);
    // A diagonal like run 2's L(+0.741,-0.672): both Right and Down.
    rig.events.clear();
    rig.hold(0, pro(0, 0.741f, -0.672f), 100 * kMs);
    CHECK(rig.count(Kind::Press, Action::Right) == 1 && rig.count(Kind::Press, Action::Down) == 1);
    a = rig.logic.analog(0);
    CHECK(a.leftX > 0.6f && a.leftY < -0.55f);
    rig.hold(0, pro(0, 1, -1), 50 * kMs);
    a = rig.logic.analog(0);
    CHECK(std::fabs(std::sqrt(a.leftX * a.leftX + a.leftY * a.leftY) - 1) < 1e-4f);
    rig.hold(0, pro(), 50 * kMs);
    CHECK(rig.count(Kind::Release, Action::Right) == 1 && rig.count(Kind::Release, Action::Down) == 1);
    // A circle on the right stick: up and down are page up and down, left and right nothing.
    rig.events.clear();
    for (int step = 0; step < 72; ++step) {
        float angle = static_cast<float>(step) * 3.14159265f / 36;
        rig.hold(0, pro(0, 0, 0, std::cos(angle), std::sin(angle)), 10 * kMs);
    }
    rig.hold(0, pro(), 50 * kMs);
    CHECK(rig.count(Kind::Press, Action::PageUp) == 1 && rig.count(Kind::Press, Action::PageDown) == 1);
    CHECK(rig.count(Kind::Press) == 2 && rig.count(Kind::Release) == 2);
    // A jittery stick right at the press point presses once.
    rig.events.clear();
    for (int i = 0; i < 100; ++i)
        rig.hold(0, pro(0, i % 2 ? 0.52f : 0.45f, 0), kSample);
    rig.hold(0, pro(), 50 * kMs);
    CHECK(rig.count(Kind::Press, Action::Right) == 1);
}

static void proButtons()
{
    Rig rig;
    rig.connect(0, WiimoteExtension::Pro, pro());
    struct Row {
        uint32_t bit;
        Action action;
    } rows[] = { { kProA, Action::Select }, { kProB, Action::Back }, { kProPlus, Action::PlayPause },
        { kProL, Action::PageUp }, { kProR, Action::PageDown }, { kProZL, Action::Home },
        { kProZR, Action::End }, { kProX, Action::Red }, { kProY, Action::Green }, { kProUp, Action::Up },
        { kProStickL, Action::Yellow }, { kProStickR, Action::Blue } };
    for (auto& row : rows) {
        rig.events.clear();
        rig.hold(0, pro(row.bit), 150 * kMs);
        rig.hold(0, pro(), 150 * kMs);
        CHECK(rig.count(Kind::Press, row.action) == 1 && rig.count(Kind::Release, row.action) == 1);
    }
    rig.events.clear();
    rig.hold(0, pro(kProHome), 100 * kMs);
    CHECK(rig.events.empty());
    // No IR on a Pro, ever.
    WiimoteSample s = pro();
    s.posValid = 2;
    s.posX = 0.5f;
    rig.hold(0, s, 100 * kMs);
    s.posX = -0.5f;
    rig.hold(0, s, 100 * kMs);
    CHECK(rig.logic.pointerOwner() < 0 && rig.count(Kind::PointerMove) == 0);
    // Battery and charging come in on their own.
    rig.events.clear();
    rig.logic.status(0, { 4, true, true }, rig.now);
    rig.logic.status(0, { 4, true, true }, rig.now);
    CHECK(rig.logic.info(0).battery == 4 && rig.logic.info(0).charging && rig.logic.info(0).wired);
    rig.logic.status(0, { 9, false, false }, rig.now);
    CHECK(rig.logic.info(0).battery == -1);
    rig.logic.take(rig.events);
    CHECK(rig.count(Kind::Battery) == 2);
}

// The valid points run 1 printed, in order, swept through at 180 Hz.
static void pointerSweep()
{
    const float points[][2] = { { -0.192f, -1.100f }, { -0.028f, -1.026f }, { 0.055f, -1.104f }, { 0.088f, -0.054f },
        { -0.266f, -0.654f }, { 0.401f, -1.611f }, { 0.716f, -0.811f }, { -0.314f, -0.733f }, { 0.926f, 0.724f },
        { -0.092f, -0.431f }, { -1.280f, -1.070f }, { 2.380f, -1.788f }, { -1.495f, -0.727f }, { 1.711f, -0.774f },
        { 0.075f, -1.883f }, { 0.521f, 0.922f } };
    Rig rig;
    rig.connect(0, WiimoteExtension::Core, remote());
    rig.hold(0, pointing(points[0][0], points[0][1]), 100 * kMs);
    float minX = 1, maxX = 0, minY = 1, maxY = 0;
    for (size_t i = 1; i < sizeof(points) / sizeof(points[0]); ++i) {
        int step = 0;
        rig.run(200 * kMs, [&](int64_t t) {
            float f = static_cast<float>(++step) / 36;
            f = f > 1 ? 1 : f;
            WiimoteSample s = pointing(points[i - 1][0] + (points[i][0] - points[i - 1][0]) * f,
                points[i - 1][1] + (points[i][1] - points[i - 1][1]) * f, 0, step % 3 ? 2 : 1);
            s.time = t;
            rig.logic.feed(0, s);
        });
    }
    for (auto& e : rig.events) {
        if (e.kind != Kind::PointerMove)
            continue;
        CHECK(e.x >= 0 && e.x <= 1 && e.y >= 0 && e.y <= 1);
        minX = std::fmin(minX, e.x);
        maxX = std::fmax(maxX, e.x);
        minY = std::fmin(minY, e.y);
        maxY = std::fmax(maxY, e.y);
    }
    CHECK(rig.logic.pointerOwner() == 0 && rig.logic.pointerMode() && rig.logic.pointerShown());
    CHECK(rig.count(Kind::Mode) == 1 && rig.last(Kind::Mode)->pointer);
    CHECK(minX < 0.01f && maxX > 0.99f && minY < 0.01f && maxY > 0.99f);
    CHECK(rig.logic.info(0).pointing);

    // A still and pressed: a click at the pointer on release, no Select.
    rig.events.clear();
    rig.hold(0, pointing(0.4f, -0.5f), 100 * kMs);
    rig.hold(0, pointing(0.4f, -0.5f, kCoreA), 120 * kMs);
    CHECK(rig.count(Kind::PointerDown) == 0);
    rig.hold(0, pointing(0.4f, -0.5f), 50 * kMs);
    CHECK(rig.count(Kind::PointerDown) == 1 && rig.count(Kind::PointerUp) == 1 && rig.count(Kind::Press) == 0);
    float cx, cy;
    WiimoteCalibration().map(0.4f, -0.5f, cx, cy);
    CHECK(rig.last(Kind::PointerUp)->x == cx && rig.last(Kind::PointerUp)->y == cy);

    // A held and moved up: a scroll down, no click.
    rig.events.clear();
    rig.hold(0, pointing(0.4f, -0.5f, kCoreA), 50 * kMs);
    int step = 0;
    rig.run(300 * kMs, [&](int64_t t) {
        WiimoteSample s = pointing(0.4f, -0.5f - 0.0035f * static_cast<float>(++step), kCoreA);
        s.time = t;
        rig.logic.feed(0, s);
    });
    rig.hold(0, pointing(0.4f, -0.7f), 50 * kMs);
    float scrolled = 0;
    for (auto& e : rig.events) {
        if (e.kind == Kind::Scroll)
            scrolled += e.dy;
    }
    CHECK(rig.count(Kind::Scroll) > 0 && scrolled > 0);
    CHECK(rig.count(Kind::PointerDown) == 0 && rig.count(Kind::Press) == 0);
    // A tiny wobble under the slop is still a click.
    rig.events.clear();
    rig.hold(0, pointing(0.4f, -0.7f, kCoreTwo), 50 * kMs);
    rig.hold(0, pointing(0.405f, -0.703f, kCoreTwo), 50 * kMs);
    rig.hold(0, pointing(0.405f, -0.703f), 50 * kMs);
    CHECK(rig.count(Kind::PointerDown) == 1 && rig.count(Kind::Scroll) == 0);

    // A short posValid 0 run, as in run 1, keeps the cursor. Half a second hides it, 3 s lets go.
    rig.events.clear();
    rig.hold(0, pointing(-1.850f, 0.759f, 0, 0), 150 * kMs);
    CHECK(rig.logic.pointerShown() && rig.count(Kind::PointerHide) == 0);
    rig.hold(0, pointing(-1.850f, 0.759f, 0, 0), 400 * kMs);
    CHECK(!rig.logic.pointerShown() && rig.count(Kind::PointerHide) == 1 && rig.logic.pointerOwner() == 0);
    rig.hold(0, pointing(0.4f, -0.5f), 50 * kMs);
    CHECK(rig.logic.pointerShown() && rig.count(Kind::PointerMove) >= 1);
    rig.hold(0, pointing(0, 0, 0, -1), 3100 * kMs);
    CHECK(rig.logic.pointerOwner() < 0 && !rig.logic.pointerMode());

    // The D-pad leaves pointer mode, Select comes from A again, and moving brings the pointer back.
    rig.hold(0, pointing(0.4f, -0.5f), 30 * kMs);
    rig.hold(0, pointing(0.6f, -0.5f), 30 * kMs);
    CHECK(rig.logic.pointerMode());
    rig.events.clear();
    rig.hold(0, pointing(0.6f, -0.5f, kCoreUp), 50 * kMs);
    rig.hold(0, pointing(0.6f, -0.5f), 50 * kMs);
    CHECK(!rig.logic.pointerMode() && rig.count(Kind::PointerHide) == 1 && rig.count(Kind::Press, Action::Up) == 1);
    rig.hold(0, pointing(0.6f, -0.5f, kCoreA), 50 * kMs);
    rig.hold(0, pointing(0.6f, -0.5f), 50 * kMs);
    CHECK(rig.count(Kind::Press, Action::Select) == 1 && rig.count(Kind::PointerDown) == 0);
    rig.hold(0, pointing(0.7f, -0.5f), 50 * kMs);
    CHECK(rig.logic.pointerMode() && rig.logic.pointerShown());

    // WIIMOTE_POINTER=0: no pointer at all, A is Select.
    WiimoteConfig off;
    off.pointer = false;
    Rig quiet(off);
    quiet.connect(0, WiimoteExtension::Core, remote());
    quiet.hold(0, pointing(0, 0), 100 * kMs);
    quiet.hold(0, pointing(1, 0), 100 * kMs);
    quiet.hold(0, pointing(1, 0, kCoreA), 50 * kMs);
    CHECK(quiet.count(Kind::PointerMove) == 0 && quiet.count(Kind::Press, Action::Select) == 1);
}

// What int38's run recorded on the remote, with presses shaped like kpadtest's: the pointer moves
// a few percent of the picture during a press, a 2 held for 217 ms while the pointer swept up
// made 40 scrolls (57, 156 px) and no click, and a click button never turns into Select while
// the pointer drives.
static void clickButtons()
{
    // pos units across the picture, from WiimoteCalibration's default span.
    const float xSpan = WiimoteTuning::kRunPosXMax - WiimoteTuning::kRunPosXMin;
    const float ySpan = WiimoteTuning::kRunPosYMax - WiimoteTuning::kRunPosYMin;
    auto wake = [&](Rig& rig) {
        rig.connect(0, WiimoteExtension::Core, remote());
        rig.hold(0, pointing(0.0f, -0.5f), 100 * kMs);
        int step = 0;
        rig.run(200 * kMs, [&](int64_t t) {
            WiimoteSample s = pointing(0.01f * static_cast<float>(++step), -0.5f);
            s.time = t;
            rig.logic.feed(0, s);
        });
        rig.hold(0, pointing(0.4f, -0.5f), 100 * kMs);
        CHECK(rig.logic.pointerMode() && rig.logic.pointerShown());
        rig.events.clear();
    };
    // button held for duration while the pointer goes by (dx, dy) of the picture, then let go.
    auto press = [&](Rig& rig, uint32_t button, int64_t duration, float dx, float dy) {
        int64_t start = rig.now;
        float x = 0.4f, y = -0.5f;
        rig.run(duration, [&](int64_t t) {
            float f = static_cast<float>(t - start) / static_cast<float>(duration);
            f = f > 1 ? 1 : f;
            WiimoteSample s = pointing(x + dx * xSpan * f, y + dy * ySpan * f, button);
            s.time = t;
            rig.logic.feed(0, s);
        });
        rig.hold(0, pointing(x + dx * xSpan, y + dy * ySpan), 100 * kMs);
    };
    auto clickEnds = [](const Rig& rig, WiimoteEvent::Click how) {
        int n = 0;
        for (auto& e : rig.events) {
            if (e.kind == Kind::ClickEnd && e.click == how)
                ++n;
        }
        return n;
    };

    // The presses kpadtest recorded: A 157 ms moving (0.042, 0.026), 2 255 ms (-0.027, -0.021), 2 108 ms
    // (-0.011, -0.026) of the picture. Each is a click at the pointer, not a scroll and not Select.
    {
        Rig rig;
        wake(rig);
        press(rig, kCoreA, 157 * kMs, 0.042f, 0.026f);
        CHECK(rig.count(Kind::PointerDown) == 1 && rig.count(Kind::PointerUp) == 1);
        CHECK(rig.count(Kind::Scroll) == 0 && rig.count(Kind::Press) == 0);
        CHECK(clickEnds(rig, WiimoteEvent::Click::Clicked) == 1);
        press(rig, kCoreTwo, 255 * kMs, -0.027f, -0.021f);
        CHECK(rig.count(Kind::PointerDown) == 2 && rig.count(Kind::PointerUp) == 2);
        CHECK(rig.count(Kind::Scroll) == 0 && rig.count(Kind::Press) == 0);
        press(rig, kCoreTwo, 108 * kMs, -0.011f, -0.026f);
        CHECK(rig.count(Kind::PointerDown) == 3 && rig.count(Kind::PointerUp) == 3);
        CHECK(rig.count(Kind::Scroll) == 0 && clickEnds(rig, WiimoteEvent::Click::Clicked) == 3);
    }

    // The run's 2: held 217 ms while the pointer went up the picture, 57 and 156 px of scroll in all
    // and no click or Select. The run's 40 scroll events were one a report from the first one
    // on, since the old slop was crossed at once; the new one is crossed a fifth of the way up.
    // Tilt scrolling off: its pair window holds a lone 2 back for 80 ms before the map sees it.
    {
        WiimoteConfig noTilt;
        noTilt.motion.tilt = false;
        Rig rig(noTilt);
        wake(rig);
        press(rig, kCoreTwo, 217 * kMs, -0.045f, -0.217f);
        float dx = 0, dy = 0;
        for (auto& e : rig.events) {
            if (e.kind == Kind::Scroll) {
                dx += e.dx;
                dy += e.dy;
            }
        }
        CHECK(rig.count(Kind::Scroll) >= 28 && rig.count(Kind::Scroll) <= 39);
        CHECK(std::fabs(dx - 57) < 12 && std::fabs(dy - 156) < 12);
        CHECK(rig.count(Kind::PointerDown) == 0 && rig.count(Kind::Press) == 0);
        CHECK(clickEnds(rig, WiimoteEvent::Click::Scrolled) == 1);
    }

    // Focus mode: 2 and A are Select, with no click events.
    {
        Rig rig;
        wake(rig);
        rig.hold(0, pointing(0.4f, -0.5f, kCoreDown), 50 * kMs);
        rig.hold(0, pointing(0.4f, -0.5f), 50 * kMs);
        CHECK(!rig.logic.pointerMode());
        rig.events.clear();
        rig.hold(0, pointing(0.4f, -0.5f, kCoreTwo), 100 * kMs);
        rig.hold(0, pointing(0.4f, -0.5f), 50 * kMs);
        rig.hold(0, pointing(0.4f, -0.5f, kCoreA), 100 * kMs);
        rig.hold(0, pointing(0.4f, -0.5f), 50 * kMs);
        CHECK(rig.count(Kind::Press, Action::Select) == 2 && rig.count(Kind::Release, Action::Select) == 2);
        CHECK(rig.count(Kind::PointerDown) == 0 && rig.count(Kind::ClickEnd) == 0);
    }

    // Pointer mode with the pointer hidden after half a second without a pos: A is Select.
    {
        Rig rig;
        wake(rig);
        rig.hold(0, pointing(0.4f, -0.5f, 0, 0), 600 * kMs);
        CHECK(rig.logic.pointerMode() && !rig.logic.pointerShown());
        rig.events.clear();
        rig.hold(0, pointing(0.4f, -0.5f, kCoreA, 0), 100 * kMs);
        rig.hold(0, pointing(0.4f, -0.5f, 0, 0), 50 * kMs);
        CHECK(rig.count(Kind::Press, Action::Select) == 1 && rig.count(Kind::PointerDown) == 0);
    }

    // A pressed while pointing and the pos lost for half a second: no click, no Select, and
    // the cancel is an event.
    {
        Rig rig;
        wake(rig);
        rig.hold(0, pointing(0.4f, -0.5f, kCoreA), 100 * kMs);
        rig.hold(0, pointing(0.4f, -0.5f, kCoreA, 0), 600 * kMs);
        rig.hold(0, pointing(0.4f, -0.5f), 50 * kMs);
        CHECK(rig.count(Kind::PointerDown) == 0 && rig.count(Kind::Press, Action::Select) == 0);
        CHECK(clickEnds(rig, WiimoteEvent::Click::Canceled) == 1);
    }

    // The keyboard is up: the press is dropped and says so.
    {
        Rig rig;
        wake(rig);
        rig.logic.setBlocked(true, rig.now);
        rig.hold(0, pointing(0.4f, -0.5f, kCoreTwo), 100 * kMs);
        rig.hold(0, pointing(0.4f, -0.5f), 50 * kMs);
        CHECK(rig.count(Kind::PointerDown) == 0 && rig.count(Kind::Press) == 0);
        CHECK(clickEnds(rig, WiimoteEvent::Click::Blocked) == 1);
    }
}

static void twoRemotes()
{
    Rig rig;
    rig.connect(0, WiimoteExtension::Core, remote());
    rig.connect(1, WiimoteExtension::Core, remote());
    float x0 = 0, x1 = 0;
    auto both = [&](int64_t duration, float dx0, float dx1, uint32_t hold1 = 0) {
        rig.run(duration, [&](int64_t t) {
            x0 += dx0;
            x1 += dx1;
            WiimoteSample a = pointing(x0, -0.5f);
            WiimoteSample b = pointing(x1, -0.5f, hold1);
            a.time = b.time = t;
            rig.logic.feed(0, a);
            rig.logic.feed(1, b);
        });
    };
    // Both still: nobody has it. Both move a little at once: the lower channel takes it.
    both(200 * kMs, 0, 0);
    CHECK(rig.logic.pointerOwner() < 0);
    both(200 * kMs, 0.005f, 0.005f);
    CHECK(rig.logic.pointerOwner() == 0);
    // The other moving a little doesn't take it, moving a lot more than the owner does.
    both(300 * kMs, 0, 0.002f);
    CHECK(rig.logic.pointerOwner() == 0);
    both(300 * kMs, 0.001f, 0.02f);
    CHECK(rig.logic.pointerOwner() == 1);
    CHECK(rig.last(Kind::PointerMove)->channel == 1);
    // Channel 0's buttons still go, tagged with its channel.
    rig.events.clear();
    rig.run(50 * kMs, [&](int64_t t) {
        WiimoteSample a = pointing(x0, -0.5f, kCoreB);
        a.time = t;
        rig.logic.feed(0, a);
    });
    CHECK(rig.count(Kind::Press, Action::Back, 0) == 1);
    // A on channel 0, which isn't the owner, is Select, not a click.
    both(50 * kMs, 0, 0);
    rig.run(50 * kMs, [&](int64_t t) {
        WiimoteSample a = pointing(x0, -0.5f, kCoreA);
        a.time = t;
        rig.logic.feed(0, a);
    });
    CHECK(rig.count(Kind::Press, Action::Select, 0) == 1 && rig.count(Kind::PointerDown) == 0);
    // The owner drops: the pointer goes, the other can take it.
    rig.logic.disconnected(1, rig.now);
    rig.frame();
    CHECK(rig.logic.pointerOwner() < 0 && !rig.logic.pointerShown());
    rig.run(200 * kMs, [&](int64_t t) {
        x0 += 0.005f;
        WiimoteSample a = pointing(x0, -0.5f);
        a.time = t;
        rig.logic.feed(0, a);
    });
    CHECK(rig.logic.pointerOwner() == 0);
}

// HOME as both runs saw it: a disconnect, reads that fail for about 4.5 s, then connected again.
static void homeGap()
{
    Rig rig;
    rig.connect(0, WiimoteExtension::Core, remote());
    rig.hold(0, remote(kCoreRight), 100 * kMs);
    CHECK(rig.count(Kind::Press, Action::Right) == 1);
    rig.hold(0, remote(kCoreRight | kCoreHome), 80 * kMs);
    rig.logic.readFailed(0, kReadNoController, rig.now);
    rig.logic.disconnected(0, rig.now + 9 * kMs);
    rig.frame();
    CHECK(rig.count(Kind::Away) == 1 && rig.count(Kind::Release, Action::Right) == 1);
    CHECK(rig.logic.info(0).link == WiimoteLink::Away && !rig.logic.info(0).connected);
    for (int i = 0; i < 270; ++i) {
        rig.logic.readFailed(0, kReadNoController, rig.now);
        rig.idle(kFrame);
    }
    CHECK(rig.count(Kind::Disconnect) == 0 && rig.logic.info(0).link == WiimoteLink::Away);
    // Samples still on the way while away are dropped.
    uint32_t dropped = rig.logic.dropped();
    rig.hold(0, remote(kCoreA), 20 * kMs);
    CHECK(rig.logic.dropped() > dropped && rig.count(Kind::Press, Action::Select) == 0);
    // Back after 4.5 s, the extension unknown as run 2's callback said: still a remote. The first
    // sample is dropped, Right still held from before HOME waits for its release.
    rig.logic.connected(0, WiimoteExtension::Unknown, rig.now);
    rig.frame();
    CHECK(rig.count(Kind::Back) == 1 && rig.count(Kind::Connect) == 1 && rig.count(Kind::Disconnect) == 0);
    CHECK(rig.logic.info(0).kind == WiimoteKind::Remote && rig.logic.info(0).connected);
    rig.hold(0, remote(kCoreRight), 300 * kMs);
    CHECK(rig.count(Kind::Press, Action::Right) == 1);
    rig.hold(0, remote(), 50 * kMs);
    rig.hold(0, remote(kCoreRight), 50 * kMs);
    CHECK(rig.count(Kind::Press, Action::Right) == 2);
    rig.hold(0, remote(), 50 * kMs);

    // Gone for 12 s: away, then disconnected at the grace, then a fresh connect.
    rig.events.clear();
    rig.logic.disconnected(0, rig.now);
    int64_t left = rig.now;
    rig.idle(12000 * kMs);
    CHECK(rig.count(Kind::Away) == 1 && rig.count(Kind::Disconnect) == 1);
    const WiimoteEvent* gone = rig.last(Kind::Disconnect);
    CHECK(gone->time - left >= kAwayGrace && gone->time - left < kAwayGrace + kFrame);
    CHECK(!rig.logic.info(0).connected && rig.logic.info(0).kind == WiimoteKind::None);
    rig.connect(0, WiimoteExtension::Core, remote(kCoreB));
    rig.hold(0, remote(kCoreB), 50 * kMs);
    CHECK(rig.count(Kind::Connect) == 1 && rig.count(Kind::Back) == 0 && rig.count(Kind::Press) == 0);

    // ProcUI's acquire resets whatever was held.
    rig.hold(0, remote(), 50 * kMs);
    rig.hold(0, remote(kCoreDown), 50 * kMs);
    rig.events.clear();
    rig.logic.reset(rig.now);
    rig.frame();
    CHECK(rig.count(Kind::Release, Action::Down) == 1);
    rig.hold(0, remote(kCoreDown), 50 * kMs);
    CHECK(rig.count(Kind::Press) == 0);
}

static void extensionChange()
{
    Rig rig;
    rig.connect(0, WiimoteExtension::Core, remote());
    rig.hold(0, remote(kCoreA), 50 * kMs);
    // A Nunchuk goes in: the probe says so first, then the samples.
    rig.logic.connected(0, WiimoteExtension::Nunchuk, rig.now);
    rig.frame();
    CHECK(rig.count(Kind::Extension) == 1 && rig.count(Kind::Release, Action::Select) == 1);
    CHECK(rig.logic.info(0).kind == WiimoteKind::Nunchuk);
    WiimoteSample n = remote();
    n.extension = WiimoteExtension::Nunchuk;
    n.leftY = 0.9f;
    rig.hold(0, n, 100 * kMs);
    CHECK(rig.count(Kind::Press, Action::Up) == 0);
    n.leftY = 0;
    rig.hold(0, n, 50 * kMs);
    n.leftY = 0.9f;
    rig.hold(0, n, 50 * kMs);
    CHECK(rig.count(Kind::Press, Action::Up) == 1);
    n.leftY = 0;
    n.extensionHold = 0x2000;
    rig.hold(0, n, 50 * kMs);
    // One from the remote's A before the Nunchuk went in, one from Z.
    CHECK(rig.count(Kind::Press, Action::Select) == 2);
    n.extensionHold = 0;
    n.coreHold = kCoreC;
    rig.hold(0, n, 50 * kMs);
    CHECK(rig.count(Kind::Press, Action::Back) == 1);
    // 1 waits for 2, the tilt pair, before it goes out.
    n.coreHold = kCoreOne;
    rig.hold(0, n, 100 * kMs);
    CHECK(rig.count(Kind::Press, Action::Rewind) == 1);
    n.coreHold = 0;
    rig.hold(0, n, 50 * kMs);
    // Out again, seen from the samples alone this time.
    rig.events.clear();
    rig.hold(0, remote(), 50 * kMs);
    CHECK(rig.count(Kind::Extension) == 1 && rig.logic.info(0).kind == WiimoteKind::Remote);
    // A Classic Controller: analog triggers, both sticks.
    rig.logic.connected(0, WiimoteExtension::Classic, rig.now);
    WiimoteSample c;
    c.extension = WiimoteExtension::Classic;
    c.leftTrigger = 0.7f;
    c.rightTrigger = std::numeric_limits<float>::quiet_NaN();
    c.rightY = -0.8f;
    rig.hold(0, c, 100 * kMs);
    c.rightY = -0.95f;
    rig.hold(0, c, 50 * kMs);
    WiimoteAnalog a = rig.logic.analog(0);
    CHECK(a.leftTrigger == 0.7f && a.rightTrigger == 0 && a.rightY < -0.9f);
    CHECK(rig.count(Kind::Press, Action::PageDown) == 0);
    c.rightY = 0;
    rig.hold(0, c, 50 * kMs);
    c.rightY = -0.8f;
    c.extensionHold = kProL;
    rig.hold(0, c, 50 * kMs);
    CHECK(rig.count(Kind::Press, Action::PageDown) == 1 && rig.count(Kind::Press, Action::PageUp) == 1);
}

static void grip()
{
    Rig rig;
    rig.connect(0, WiimoteExtension::Core, remote());
    WiimoteSample side = remote();
    side.accX = -1;
    side.accY = 0.1f;
    // A blip shorter than the hold doesn't turn it.
    rig.hold(0, side, 200 * kMs);
    rig.hold(0, remote(), 100 * kMs);
    CHECK(!rig.logic.info(0).sideways && rig.count(Kind::Grip) == 0);
    rig.hold(0, side, 400 * kMs);
    CHECK(rig.logic.info(0).sideways && rig.count(Kind::Grip) == 1);
    // At rest flat, neither axis wins: it stays sideways.
    WiimoteSample flat = remote();
    flat.accY = 0.05f;
    flat.accZ = 1;
    rig.hold(0, flat, 500 * kMs);
    CHECK(rig.logic.info(0).sideways);
    // The pad's Up points left in the hand.
    side.coreHold = kCoreUp;
    rig.events.clear();
    rig.hold(0, side, 50 * kMs);
    side.coreHold = kCoreRight;
    rig.hold(0, side, 50 * kMs);
    side.coreHold = kCoreTwo;
    rig.hold(0, side, 50 * kMs);
    side.coreHold = 0;
    rig.hold(0, side, 50 * kMs);
    CHECK(rig.count(Kind::Press, Action::Left) == 1 && rig.count(Kind::Press, Action::Up) == 1);
    CHECK(rig.count(Kind::Press, Action::Select) == 1);
    // Pointing at the bar turns it upright at once.
    rig.hold(0, pointing(0, 0), 2 * kSample);
    CHECK(!rig.logic.info(0).sideways);
    // NaN acc changes nothing.
    WiimoteSample bad = remote();
    bad.accX = std::numeric_limits<float>::quiet_NaN();
    rig.hold(0, bad, 500 * kMs);
    CHECK(!rig.logic.info(0).sideways);

    // WIIMOTE_GRIP=sideways and upright fix it.
    WiimoteConfig fixed;
    fixed.grip = WiimoteConfig::Grip::Sideways;
    Rig sideways(fixed);
    sideways.connect(0, WiimoteExtension::Core, remote());
    sideways.hold(0, remote(kCoreDown), 50 * kMs);
    CHECK(sideways.count(Kind::Press, Action::Right) == 1);
    fixed.grip = WiimoteConfig::Grip::Upright;
    Rig upright(fixed);
    upright.connect(0, WiimoteExtension::Core, remote());
    upright.hold(0, side, 600 * kMs);
    CHECK(!upright.logic.info(0).sideways);
    // A Nunchuk is always upright.
    Rig nunchuk;
    WiimoteSample n = side;
    n.extension = WiimoteExtension::Nunchuk;
    nunchuk.connect(0, WiimoteExtension::Nunchuk, n);
    nunchuk.hold(0, n, 600 * kMs);
    CHECK(!nunchuk.logic.info(0).sideways);
}

static void chords()
{
    // Off: B is Back at once.
    Rig plain;
    plain.connect(0, WiimoteExtension::Core, remote());
    plain.hold(0, remote(kCoreB), 30 * kMs);
    CHECK(plain.count(Kind::Press, Action::Back) == 1);
    plain.hold(0, remote(kCoreB | kCoreRight), 30 * kMs);
    CHECK(plain.count(Kind::Press, Action::Right) == 1 && plain.count(Kind::Press, Action::FastForward) == 0);

    WiimoteConfig on;
    on.chords = true;
    Rig rig(on);
    rig.connect(0, WiimoteExtension::Core, remote());
    // A tap on B: Back on its release.
    rig.hold(0, remote(kCoreB), 120 * kMs);
    CHECK(rig.count(Kind::Press, Action::Back) == 0);
    rig.hold(0, remote(), 30 * kMs);
    CHECK(rig.count(Kind::Press, Action::Back) == 1 && rig.count(Kind::Release, Action::Back) == 1);
    // B then Right: fast-forward, no Back.
    rig.events.clear();
    rig.hold(0, remote(kCoreB), 60 * kMs);
    rig.hold(0, remote(kCoreB | kCoreRight), 60 * kMs);
    rig.hold(0, remote(kCoreB), 30 * kMs);
    rig.hold(0, remote(kCoreB | kCoreUp), 60 * kMs);
    rig.hold(0, remote(), 30 * kMs);
    CHECK(rig.count(Kind::Press, Action::FastForward) == 1 && rig.count(Kind::Release, Action::FastForward) == 1);
    CHECK(rig.count(Kind::Press, Action::NextItem) == 1);
    CHECK(rig.count(Kind::Press, Action::Back) == 0 && rig.count(Kind::Press, Action::Right) == 0);
    // B held long and let go: nothing.
    rig.events.clear();
    rig.hold(0, remote(kCoreB), 500 * kMs);
    rig.hold(0, remote(), 30 * kMs);
    CHECK(rig.events.empty());
    // 1 is still Back, once the tilt pair's wait is over.
    rig.hold(0, remote(kCoreOne), 100 * kMs);
    CHECK(rig.count(Kind::Press, Action::Back) == 1);
}

static void overrides()
{
    Rig rig;
    rig.logic.setMap(WiimoteKind::Remote,
        { { WiimoteButton::Plus, Action::Search }, { WiimoteButton::Minus, Action::None }, { WiimoteButton::One, Action::Red } });
    rig.connect(0, WiimoteExtension::Core, remote());
    rig.hold(0, remote(kCorePlus), 30 * kMs);
    rig.hold(0, remote(kCoreMinus), 30 * kMs);
    rig.hold(0, remote(kCoreOne), 30 * kMs);
    rig.hold(0, remote(kCoreB), 30 * kMs);
    CHECK(rig.count(Kind::Press, Action::Search) == 1 && rig.count(Kind::Press, Action::PlayPause) == 0);
    CHECK(rig.count(Kind::Press, Action::Info) == 0 && rig.count(Kind::Press, Action::Red) == 1);
    CHECK(rig.count(Kind::Press, Action::Back) == 1);
    // Another kind keeps its defaults.
    Rig other;
    other.logic.setMap(WiimoteKind::Remote, { { WiimoteButton::Plus, Action::Search } });
    other.connect(0, WiimoteExtension::Pro, pro());
    other.hold(0, pro(kProPlus), 30 * kMs);
    CHECK(other.count(Kind::Press, Action::PlayPause) == 1);
}

static void blocked()
{
    Rig rig;
    rig.connect(0, WiimoteExtension::Core, remote());
    rig.hold(0, remote(kCoreUp), 30 * kMs);
    rig.logic.setBlocked(true, rig.now);
    rig.hold(0, remote(kCoreUp | kCoreA), 600 * kMs);
    rig.hold(0, remote(kCoreA), 30 * kMs);
    CHECK(rig.count(Kind::Release, Action::Up) == 1 && rig.count(Kind::Press, Action::Select) == 0);
    CHECK(rig.count(Kind::Repeat) == 0);
    rig.logic.setBlocked(false, rig.now);
    rig.hold(0, remote(kCoreA), 30 * kMs);
    CHECK(rig.count(Kind::Press, Action::Select) == 0);
    rig.hold(0, remote(), 30 * kMs);
    rig.hold(0, remote(kCoreA), 30 * kMs);
    CHECK(rig.count(Kind::Press, Action::Select) == 1);
}

// B on a Wii Remote and on a Pro Controller, pressed while the keyboard is up and held past it:
// no Back either way, and the next press is one.
static void backHeldThroughKeyboard()
{
    for (int onPro = 0; onPro < 2; ++onPro) {
        Rig rig;
        auto sample = [&](uint32_t buttons) { return onPro ? pro(buttons) : remote(buttons); };
        uint32_t b = onPro ? kProB : kCoreB;
        rig.connect(0, onPro ? WiimoteExtension::Pro : WiimoteExtension::Core, sample(0));
        rig.logic.setBlocked(true, rig.now);
        rig.hold(0, sample(b), 300 * kMs);
        rig.logic.setBlocked(false, rig.now);
        rig.hold(0, sample(b), 30 * kMs);
        rig.hold(0, sample(0), 30 * kMs);
        CHECK(rig.count(Kind::Press, Action::Back) == 0 && rig.count(Kind::Release, Action::Back) == 0);
        rig.hold(0, sample(b), 30 * kMs);
        CHECK(rig.count(Kind::Press, Action::Back) == 1);
    }
}

static void garbage()
{
    const float nan = std::numeric_limits<float>::quiet_NaN();
    const float inf = std::numeric_limits<float>::infinity();
    Rig rig;
    rig.logic.feed(0, remote(kCoreA));
    rig.logic.feed(7, remote(kCoreA));
    rig.logic.feed(-1, remote(kCoreA));
    rig.logic.connected(9, 0, rig.now);
    rig.frame();
    CHECK(rig.events.empty());
    rig.connect(0, WiimoteExtension::Core, remote());
    rig.events.clear();
    // NaN, infinite and far-off pos, and posValid values that aren't 1 or 2: no pointer.
    float bad[][2] = { { nan, 0 }, { 0, nan }, { inf, 0 }, { 1e9f, 0 }, { 0, -5 } };
    for (auto& p : bad) {
        rig.hold(0, pointing(p[0], p[1]), 50 * kMs);
        rig.hold(0, pointing(-p[0], p[1]), 50 * kMs);
    }
    for (int valid : { -1, 0, 3, 127, -128 }) {
        rig.hold(0, pointing(-1, 0, 0, static_cast<int8_t>(valid)), 50 * kMs);
        rig.hold(0, pointing(1, 0, 0, static_cast<int8_t>(valid)), 50 * kMs);
    }
    CHECK(rig.count(Kind::PointerMove) == 0 && rig.logic.pointerOwner() < 0);
    // Repeated and backward times are dropped.
    uint32_t dropped = rig.logic.dropped();
    WiimoteSample s = remote(kCoreA);
    s.time = rig.now;
    rig.logic.feed(0, s);
    s.time = rig.now - kSample;
    rig.logic.feed(0, s);
    rig.frame();
    CHECK(rig.logic.dropped() == dropped + 2 && rig.count(Kind::Press) == 0);
    // Unknown extension samples are dropped.
    s = remote(kCoreA);
    s.extension = WiimoteExtension::Unknown;
    rig.hold(0, s, 50 * kMs);
    CHECK(rig.count(Kind::Press) == 0 && rig.logic.info(0).kind == WiimoteKind::Remote);
    // NaN and huge sticks on a Pro.
    rig.logic.connected(1, WiimoteExtension::Pro, rig.now);
    rig.hold(1, pro(0, nan, inf), 100 * kMs);
    rig.hold(1, pro(0, nan, nan, -1e9f, nan), 100 * kMs);
    WiimoteAnalog a = rig.logic.analog(1);
    CHECK(a.leftX == 0 && a.leftY == 0 && a.rightX == -1 && a.rightY == 0);
    CHECK(std::isfinite(a.leftX) && std::isfinite(a.rightY));
    // A page that never takes: the queue stops at its limit.
    Rig full;
    full.connect(0, WiimoteExtension::Core, remote());
    for (int i = 0; i < 2000; ++i) {
        full.now += kSample;
        WiimoteSample p = remote(i % 2 ? kCoreA : 0);
        p.time = full.now;
        full.logic.feed(0, p);
    }
    std::vector<WiimoteEvent> taken;
    full.logic.take(taken);
    CHECK(taken.size() == kQueueMost && full.logic.lost() > 0);
}

// Ten minutes of a remote pointing and pressing at 180 Hz, with a HOME gap: nothing allocates
// after the first second.
static void longRun()
{
    Rig rig;
    rig.logic.connected(0, WiimoteExtension::Core, rig.now);
    rig.logic.connected(1, WiimoteExtension::Pro, rig.now);
    rig.run(1000 * kMs, [&](int64_t t) {
        WiimoteSample s = pointing(0, 0);
        s.time = t;
        rig.logic.feed(0, s);
    });
    rig.events.clear();
    size_t before = allocations;
    size_t capacity = rig.events.capacity();
    int64_t start = rig.now;
    uint32_t n = 0;
    int presses = 0;
    while (rig.now - start < 600 * 1000 * kMs) {
        rig.now += kSample;
        ++n;
        float phase = static_cast<float>(n % 1800) / 1800;
        WiimoteSample s = pointing(-1.4f + 3.7f * phase, -1.8f + 2.6f * phase, (n / 90) % 7 == 3 ? kCoreA : 0,
            n % 50 < 3 ? 0 : 2);
        s.time = rig.now;
        if (n % 54000 == 30000) {
            rig.logic.disconnected(0, rig.now);
            rig.now += kHomeGapMeasured;
            rig.logic.connected(0, WiimoteExtension::Core, rig.now);
        }
        rig.logic.feed(0, s);
        WiimoteSample p = pro((n / 120) % 5 == 0 ? kProA : 0, phase * 2 - 1, 0);
        p.time = rig.now;
        rig.logic.feed(1, p);
        if (n % 3 == 0) {
            rig.logic.tick(rig.now);
            rig.logic.take(rig.events);
            for (auto& e : rig.events)
                presses += e.kind == Kind::Press || e.kind == Kind::PointerUp;
            rig.events.clear();
        }
    }
    CHECK(allocations == before);
    CHECK(rig.events.capacity() == capacity);
    CHECK(presses > 200 && rig.logic.lost() == 0);
    std::printf("long run: %u samples a channel, %d presses and clicks, %u dropped, %zu allocations\n", n, presses,
        rig.logic.dropped(), allocations - before);
}

// LowBattery once at or under the level, again only after the level was back over it, never while
// charging or wired, and fresh after the channel is gone.
static void lowBattery()
{
    Rig rig;
    rig.connect(0, WiimoteExtension::Core, remote());
    auto battery = [&](int8_t level, bool charging = false) {
        WiimoteStatus status;
        status.battery = level;
        status.charging = charging;
        rig.logic.status(0, status, rig.now);
        rig.frame();
    };
    battery(4);
    battery(2);
    CHECK(rig.count(Kind::LowBattery) == 0 && rig.count(Kind::Battery) == 2);
    battery(1);
    CHECK(rig.count(Kind::LowBattery) == 1 && rig.last(Kind::LowBattery)->channel == 0);
    battery(0);
    CHECK(rig.count(Kind::LowBattery) == 1);
    battery(0, true);
    battery(0);
    CHECK(rig.count(Kind::LowBattery) == 2);
    battery(2);
    battery(1);
    CHECK(rig.count(Kind::LowBattery) == 3);
    battery(-1);
    CHECK(rig.count(Kind::LowBattery) == 3);

    // Unknown in between counts as back over.
    battery(1);
    CHECK(rig.count(Kind::LowBattery) == 4);
    // Gone and back: said again.
    rig.logic.disconnected(0, rig.now);
    rig.idle(kAwayGrace + kFrame);
    CHECK(rig.count(Kind::Disconnect) == 1);
    rig.connect(0, WiimoteExtension::Core, remote());
    battery(1);
    CHECK(rig.count(Kind::LowBattery) == 5);

    WiimoteConfig never;
    never.set("WIIMOTE_LOW_BATTERY", "off");
    Rig quiet(never);
    quiet.connect(0, WiimoteExtension::Core, remote());
    WiimoteStatus empty;
    empty.battery = 0;
    quiet.logic.status(0, empty, quiet.now);
    quiet.frame();
    CHECK(quiet.count(Kind::Battery) == 1 && quiet.count(Kind::LowBattery) == 0);
}

int main()
{
    unified();
    config();
    remoteButtons();
    repeats();
    proSticks();
    proButtons();
    pointerSweep();
    clickButtons();
    twoRemotes();
    homeGap();
    extensionChange();
    grip();
    chords();
    overrides();
    blocked();
    backHeldThroughKeyboard();
    garbage();
    lowBattery();
    longRun();
    if (failures) {
        std::printf("%d failed\n", failures);
        return 1;
    }
    std::printf("wiimote logic: all passed\n");
    return 0;
}
