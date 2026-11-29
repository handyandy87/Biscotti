// WiimotePageMap over a stand-in View and WiimoteInput, and the calibration screen's logic, on the
// Mac: moves coalesced to one a loop, clicks, scrolls, clicks left to the app, buttons as the
// GamePad's, leaves, hover settling, the screensaver's waking press, and the four-point calibration
// from combo to saved line. make wiimote-page-test runs it.

#include "WiimoteCalibrate.h"
#include "WiimotePage.h"
#include "WiimoteReader.h"

#include <cmath>
#include <cstdio>
#include <string>
#include <vector>

using namespace Present;

static int failures = 0;

#define CHECK(condition)                                                    \
    do {                                                                    \
        if (!(condition)) {                                                 \
            std::printf("%s:%d: %s\n", __FILE__, __LINE__, #condition);     \
            ++failures;                                                     \
        }                                                                   \
    } while (0)

struct Call {
    char what;
    int x, y;
};

struct FakeView {
    std::vector<Call> calls;
    // Pressable targets: x under 640 is target 7, at or over it 9, y over 600 nothing.
    int hitTests { 0 };
    bool flicker { false };

    bool pointer(Biscotti::Pointer kind, int x, int y)
    {
        char what = kind == Biscotti::Pointer::Down ? 'd' : kind == Biscotti::Pointer::Up ? 'u' : kind == Biscotti::Pointer::Move ? 'm' : 'l';
        calls.push_back({ what, x, y });
        return true;
    }
    bool scroll(int dx, int dy)
    {
        calls.push_back({ 's', dx, dy });
        return true;
    }
    uint64_t pressableAt(int x, int y)
    {
        ++hitTests;
        if (flicker)
            return hitTests % 2 ? 7 : 9;
        if (y > 600)
            return 0;
        return x < 640 ? 7 : 9;
    }
};

struct FakeSource {
    std::vector<uint32_t> hovers;
    void hover(uint32_t target) { hovers.push_back(target); }
};

static WiimoteEvent event(WiimoteEvent::Kind kind, float x = 0, float y = 0)
{
    WiimoteEvent e;
    e.kind = kind;
    e.x = x;
    e.y = y;
    e.device = WiimoteKind::Remote;
    return e;
}

static WiimoteEvent press(WiimoteEvent::Kind kind, WiimoteAction action)
{
    WiimoteEvent e = event(kind);
    e.action = action;
    return e;
}

static void movesCoalesce()
{
    FakeView view;
    FakeSource source;
    WiimotePageMap<FakeView, FakeSource> map(source);
    std::vector<WiimotePadPress> presses;
    std::vector<WiimoteEvent> events;
    for (int i = 0; i < 5; ++i)
        events.push_back(event(WiimoteEvent::Kind::PointerMove, 0.1f * i, 0.5f));
    map.apply(view, events, 1280, 720, false, presses);
    CHECK(view.calls.size() == 1);
    CHECK(view.calls[0].what == 'm');
    CHECK(view.calls[0].x == static_cast<int>(0.4f * 1279 + 0.5f));
    CHECK(view.calls[0].y == static_cast<int>(0.5f * 719 + 0.5f));
    WiimotePageCounts counts = map.takeCounts();
    CHECK(counts.moves == 5 && counts.movesSent == 1);
    CHECK(presses.empty());
}

static void clicksAndScrolls()
{
    FakeView view;
    FakeSource source;
    WiimotePageMap<FakeView, FakeSource> map(source);
    std::vector<WiimotePadPress> presses;
    std::vector<WiimoteEvent> events {
        event(WiimoteEvent::Kind::PointerMove, 0.30f, 0.30f),
        event(WiimoteEvent::Kind::PointerDown, 0.25f, 0.25f),
        event(WiimoteEvent::Kind::PointerUp, 0.25f, 0.25f),
    };
    map.apply(view, events, 1280, 720, false, presses);
    // The click lands where A went down, after a move there.
    CHECK(view.calls.size() == 3);
    CHECK(view.calls[0].what == 'm' && view.calls[1].what == 'd' && view.calls[2].what == 'u');
    CHECK(view.calls[0].x == view.calls[1].x && view.calls[1].x == view.calls[2].x);
    CHECK(view.calls[1].x == static_cast<int>(0.25f * 1279 + 0.5f));

    view.calls.clear();
    WiimoteEvent scroll = event(WiimoteEvent::Kind::Scroll);
    scroll.dx = 0;
    scroll.dy = 100;
    map.apply(view, { scroll }, 640, 360, false, presses);
    CHECK(view.calls.size() == 1 && view.calls[0].what == 's' && view.calls[0].y == 50);
    CHECK(map.takeCounts().clicks == 1);
}

static void buttonsAsGamePad()
{
    FakeView view;
    FakeSource source;
    WiimotePageMap<FakeView, FakeSource> map(source);
    std::vector<WiimotePadPress> presses;
    map.apply(view,
        { press(WiimoteEvent::Kind::Press, WiimoteAction::Select), press(WiimoteEvent::Kind::Release, WiimoteAction::Select),
            press(WiimoteEvent::Kind::Press, WiimoteAction::Back), press(WiimoteEvent::Kind::Repeat, WiimoteAction::Down),
            press(WiimoteEvent::Kind::Press, WiimoteAction::None) },
        1280, 720, false, presses);
    CHECK(presses.size() == 4);
    CHECK(presses[0].edge == PadEdge::Press && presses[0].button == PadButton::A);
    CHECK(presses[1].edge == PadEdge::Release && presses[1].button == PadButton::A);
    CHECK(presses[2].button == PadButton::B);
    CHECK(presses[3].edge == PadEdge::Repeat && presses[3].button == PadButton::Down);
    CHECK(view.calls.empty());
    // Every action has a button but None.
    for (int a = 1; a <= static_cast<int>(WiimoteAction::End); ++a)
        CHECK(wiimotePadButton(static_cast<WiimoteAction>(a)) != 0);
}

static void leaves()
{
    FakeView view;
    FakeSource source;
    WiimotePageMap<FakeView, FakeSource> map(source);
    std::vector<WiimotePadPress> presses;
    // A leave before any move sends nothing.
    map.apply(view, { event(WiimoteEvent::Kind::PointerHide) }, 1280, 720, false, presses);
    CHECK(view.calls.empty());
    map.apply(view, { event(WiimoteEvent::Kind::PointerMove, 0.5f, 0.5f) }, 1280, 720, false, presses);
    WiimoteEvent mode = event(WiimoteEvent::Kind::Mode);
    mode.pointer = false;
    map.apply(view, { mode, event(WiimoteEvent::Kind::PointerHide) }, 1280, 720, false, presses);
    int leavesSent = 0;
    for (auto& call : view.calls)
        leavesSent += call.what == 'l';
    CHECK(leavesSent == 1);
    // A move in the same loop before the leave doesn't go out after it.
    view.calls.clear();
    map.apply(view, { event(WiimoteEvent::Kind::PointerMove, 0.6f, 0.5f), event(WiimoteEvent::Kind::PointerHide) }, 1280, 720, false,
        presses);
    CHECK(view.calls.empty());
}

static void hoverSettles()
{
    FakeView view;
    FakeSource source;
    int64_t clock = 0;
    WiimotePageMap<FakeView, FakeSource> map(source);
    map.setClock([&clock] { return clock; });
    std::vector<WiimotePadPress> presses;
    // One engine loop is 40 ms here: two checks and kHoverDwell make three loops.
    auto loop = [&](std::vector<WiimoteEvent> events) {
        clock += 40000;
        map.apply(view, events, 1280, 720, false, presses);
    };
    loop({ event(WiimoteEvent::Kind::PointerMove, 0.2f, 0.2f) });
    CHECK(source.hovers.empty());
    loop({ });
    CHECK(source.hovers.empty());
    loop({ });
    CHECK(source.hovers.size() == 1 && source.hovers[0] == 7);
    // Nothing new, no hit test.
    int tests = view.hitTests;
    loop({ });
    CHECK(view.hitTests == tests);
    // A target that changes every loop never settles, so the motor doesn't buzz on an edge.
    view.flicker = true;
    for (int i = 0; i < 8; ++i)
        loop({ event(WiimoteEvent::Kind::PointerMove, 0.5f, 0.2f + 0.01f * i) });
    CHECK(source.hovers.size() == 1);
    view.flicker = false;
    // Over nothing, then a leave takes the hover off once.
    for (int i = 0; i < 4; ++i)
        loop({ event(WiimoteEvent::Kind::PointerMove, 0.9f, 0.9f) });
    CHECK(source.hovers.back() == 0);
    size_t before = source.hovers.size();
    loop({ event(WiimoteEvent::Kind::PointerHide) });
    CHECK(source.hovers.size() == before);
}

// The pointer shaking a few pixels across the edge between two targets (x 640) never changes the hover;
// moving more than kHoverSlop pixels past it does, once the dwell has passed.
static void hoverHysteresis()
{
    FakeView view;
    FakeSource source;
    int64_t clock = 0;
    WiimotePageMap<FakeView, FakeSource> map(source);
    map.setClock([&clock] { return clock; });
    std::vector<WiimotePadPress> presses;
    auto at = [&](int pixel) { return (static_cast<float>(pixel) / 1279.0f); };
    auto loop = [&](int pixel) {
        clock += 40000;
        std::vector<WiimoteEvent> events;
        if (pixel >= 0)
            events.push_back(event(WiimoteEvent::Kind::PointerMove, at(pixel), 0.2f));
        map.apply(view, events, 1280, 720, false, presses);
    };
    for (int i = 0; i < 4; ++i)
        loop(636);
    CHECK(source.hovers.size() == 1 && source.hovers[0] == 7);
    // 638 to 641 and back for a second: x 640 and over is the other target, 3 pixels from where 7 answered.
    loop(638);
    for (int i = 0; i < 25; ++i)
        loop(i % 2 ? 638 : 641);
    CHECK(source.hovers.size() == 1);
    CHECK(map.takeCounts().edgeHeld > 0);
    // Five pixels from where the old target last answered and held for the dwell: it changes once.
    for (int i = 0; i < 5; ++i)
        loop(650);
    CHECK(source.hovers.size() == 2 && source.hovers[1] == 9);
    // And back across the edge by a few pixels does not change it back.
    loop(642);
    for (int i = 0; i < 25; ++i)
        loop(i % 2 ? 642 : 639);
    CHECK(source.hovers.size() == 2);
    // A pass that moved quickly and stopped before the dwell is out gives nothing.
    loop(100);
    loop(100);
    CHECK(source.hovers.size() == 2);
    loop(100);
    CHECK(source.hovers.size() == 3 && source.hovers[2] == 7);
}

static void screensaverPress()
{
    double now = 0;
    IdleManager::Hooks hooks;
    hooks.now = [&] { return now; };
    hooks.log = [](const std::string&) { };
    hooks.players = [] { return std::vector<IdlePlayer>(); };
    IdleSettings settings;
    settings.screensaverSeconds = 5;
    IdleManager idle(settings, hooks);
    now = 6000;
    idle.tick();
    CHECK(idle.state() == IdleState::Screensaver);

    FakeView view;
    FakeSource source;
    WiimotePageMap<FakeView, FakeSource> map(source);
    map.setIdle(&idle);
    std::vector<WiimotePadPress> presses;
    // The press that wakes it, and its release, go nowhere; the next press goes.
    map.apply(view, { press(WiimoteEvent::Kind::Press, WiimoteAction::Select) }, 1280, 720, false, presses);
    CHECK(idle.state() != IdleState::Screensaver);
    CHECK(presses.empty());
    map.apply(view, { press(WiimoteEvent::Kind::Release, WiimoteAction::Select), press(WiimoteEvent::Kind::Press, WiimoteAction::Select) },
        1280, 720, false, presses);
    CHECK(presses.size() == 1 && presses[0].edge == PadEdge::Press);

    // A click that wakes it goes nowhere, up included.
    now += 6000;
    idle.tick();
    CHECK(idle.state() == IdleState::Screensaver);
    view.calls.clear();
    map.apply(view, { event(WiimoteEvent::Kind::PointerDown, 0.5f, 0.5f), event(WiimoteEvent::Kind::PointerUp, 0.5f, 0.5f) }, 1280, 720,
        false, presses);
    for (auto& call : view.calls)
        CHECK(call.what != 'd' && call.what != 'u');
}

static void swallowWhileCalibrating()
{
    FakeView view;
    FakeSource source;
    WiimotePageMap<FakeView, FakeSource> map(source);
    std::vector<WiimotePadPress> presses;
    map.apply(view, { event(WiimoteEvent::Kind::PointerMove, 0.5f, 0.5f), press(WiimoteEvent::Kind::Press, WiimoteAction::Select) }, 1280,
        720, true, presses);
    CHECK(view.calls.empty() && presses.empty());
    CHECK(map.takeCounts().swallowed == 2);
}

static void calibrationMath()
{
    // A remote whose pos runs -1..1 across and -0.5..0.5 down the picture.
    auto posAt = [](float x, float y, float& px, float& py) {
        px = -1 + 2 * x;
        py = -0.5f + y;
    };
    float xs[4], ys[4];
    for (int i = 0; i < 4; ++i) {
        float tx, ty;
        wiimoteCalibrationTarget(i, tx, ty);
        posAt(tx, ty, xs[i], ys[i]);
    }
    WiimoteCalibration c;
    CHECK(wiimoteCalibrationFrom(xs, ys, c));
    CHECK(std::fabs(c.xCenter) < 1e-4f && std::fabs(c.xHalfSpan - 1) < 1e-4f);
    CHECK(std::fabs(c.yCenter) < 1e-4f && std::fabs(c.yHalfSpan - 0.5f) < 1e-4f);
    float x, y, px, py;
    posAt(0.3f, 0.7f, px, py);
    c.map(px, py, x, y);
    CHECK(std::fabs(x - 0.3f) < 1e-4f && std::fabs(y - 0.7f) < 1e-4f);
    // The text round trip, and what WIIMOTE_POINTER_MAP takes.
    WiimoteCalibration back;
    CHECK(wiimoteCalibrationParse("# comment\n\n" + wiimoteCalibrationText(c) + "\n", back));
    CHECK(std::fabs(back.xHalfSpan - c.xHalfSpan) < 1e-3f && std::fabs(back.yCenter - c.yCenter) < 1e-3f);
    CHECK(!wiimoteCalibrationParse("", back));
    CHECK(!wiimoteCalibrationParse("1,2,3\n", back));
    CHECK(!wiimoteCalibrationParse("2,1,0,1\n", back));
    // Crossed or squashed readings are refused.
    float crossed[4] = { xs[1], xs[0], xs[3], xs[2] };
    CHECK(!wiimoteCalibrationFrom(crossed, ys, c));
    float flat[4] = { 0, 0.1f, 0.1f, 0 };
    CHECK(!wiimoteCalibrationFrom(flat, ys, c));
    float wild[4] = { xs[0], xs[1], 99, xs[3] };
    CHECK(!wiimoteCalibrationFrom(wild, ys, c));
    // The logic takes it, and refuses a span of nothing.
    WiimoteLogic logic;
    WiimoteCalibration none;
    none.xHalfSpan = 0;
    CHECK(!logic.setCalibration(none));
    CHECK(logic.setCalibration(back));
    CHECK(std::fabs(logic.config().calibration.xHalfSpan - back.xHalfSpan) < 1e-6f);
    // The raw pos is what the camera saw, before the calibration.
    float rx, ry;
    int64_t when;
    CHECK(!logic.rawPos(0, rx, ry, when));
    logic.connected(0, WiimoteExtension::Core, 1000);
    WiimoteSample sample;
    sample.time = 20000;
    sample.posValid = 1;
    sample.posX = 0.25f;
    sample.posY = -0.125f;
    sample.accY = -1;
    // The first report after a connect is dropped.
    logic.feed(0, sample);
    sample.time = 25000;
    logic.feed(0, sample);
    CHECK(logic.rawPos(0, rx, ry, when));
    CHECK(rx == 0.25f && ry == -0.125f && when == 25000);
    CHECK(!logic.rawPos(7, rx, ry, when));
}

static void comboAndRun()
{
    WiimoteCalibrationCombo combo;
    const uint32_t both = WiimoteButton::Minus | WiimoteButton::Plus;
    CHECK(!combo.feed(0, both, 1000));
    CHECK(!combo.feed(0, both, 2999000));
    CHECK(combo.feed(0, both, 3001000));
    // Once a hold.
    CHECK(!combo.feed(0, both, 5000000));
    CHECK(!combo.feed(0, WiimoteButton::Minus, 5100000));
    CHECK(!combo.feed(0, both, 5200000));
    CHECK(combo.feed(0, both, 8300000));
    CHECK(!combo.feed(1, WiimoteButton::Plus, 9000000));
    CHECK(!combo.feed(9, both, 9000000));

    WiimoteCalibrator run;
    run.open(0);
    CHECK(run.active() && run.step() == 0);
    // - and + still held from the combo, and A held from before, don't count until let go.
    CHECK(!run.feed(both | WiimoteButton::A, 0, 0, 0));
    CHECK(run.step() == 0);
    run.feed(0, 0, 0, 0);
    // A with the bar out of sight takes nothing.
    CHECK(!run.feed(WiimoteButton::A, 0, 0, -1));
    CHECK(run.missed() == 1 && run.step() == 0);
    run.feed(0, 0, 0, 0);
    float xs[4] = { -0.8f, 0.8f, 0.8f, -0.8f }, ys[4] = { -0.4f, -0.4f, 0.4f, 0.4f };
    for (int i = 0; i < 4; ++i) {
        CHECK(run.feed(WiimoteButton::A, xs[i], ys[i], 10000));
        run.feed(0, 0, 0, 0);
    }
    CHECK(run.state() == WiimoteCalibrator::State::Done);
    CHECK(std::fabs(run.result().xHalfSpan - 1) < 1e-4f);
    WiimoteCalibrationRect rects[16];
    int count = wiimoteCalibrationRects(run, 1280, 720, rects, 16);
    CHECK(count == 5);

    run.open(1);
    count = wiimoteCalibrationRects(run, 1280, 720, rects, 16);
    // The dim, the cross's two bars and its dot, and four marks.
    CHECK(count == 8);
    CHECK(std::fabs(rects[3].x + rects[3].width / 2 - 128) < 0.01f);
    run.feed(WiimoteButton::A, xs[0], ys[0], 0);
    run.feed(WiimoteButton::B, 0, 0, 0);
    CHECK(run.state() == WiimoteCalibrator::State::Canceled);
    count = wiimoteCalibrationRects(run, 1280, 720, rects, 16);
    CHECK(count == 1);
}

static void clicksToApp()
{
    FakeView view;
    FakeSource source;
    WiimotePageMap<FakeView, FakeSource> map(source);
    map.setClicksToPage(false);
    // The view is the TV's right half.
    map.setPicture(0.5f, 0, 0.5f, 1);
    std::vector<WiimotePadPress> presses;
    WiimoteEvent scroll = event(WiimoteEvent::Kind::Scroll);
    scroll.dy = 40;
    std::vector<WiimoteEvent> events {
        event(WiimoteEvent::Kind::PointerMove, 0.70f, 0.5f),
        event(WiimoteEvent::Kind::PointerDown, 0.75f, 0.5f),
        event(WiimoteEvent::Kind::PointerUp, 0.75f, 0.5f),
        scroll,
    };
    map.apply(view, events, 640, 720, false, presses);
    // The view hears only the move, to where A went down, and the app gets the click and the scroll.
    CHECK(view.calls.size() == 1 && view.calls[0].what == 'm');
    CHECK(view.calls[0].x == static_cast<int>(0.5f * 639 + 0.5f));
    CHECK(map.appEvents().size() == 2);
    CHECK(map.appEvents()[0].kind == WiimoteEvent::Kind::PointerUp && map.appEvents()[1].kind == WiimoteEvent::Kind::Scroll);
    int x = -1, y = -1;
    CHECK(map.toView(0.75f, 0.5f, x, y) && x == view.calls[0].x);
    // Off the view to the left is held to its edge.
    CHECK(!map.toView(0.25f, 0.5f, x, y) && x == 0);
    WiimotePageCounts counts = map.takeCounts();
    CHECK(counts.clicks == 1 && counts.scrolls == 1);
    // The next loop starts with none.
    map.apply(view, { }, 640, 720, false, presses);
    CHECK(map.appEvents().empty());
}

// The Classic and Pro defaults press the keys the GamePad's default does for the same button: a
// button's action goes to a GamePad button, and that button's key is the GamePad row's key.
static void defaultsAgreeWithGamePad()
{
    struct Pair {
        uint32_t wii;
        uint32_t pad;
    } pairs[] = { { WiimoteButton::A, PadButton::A }, { WiimoteButton::B, PadButton::B },
        { WiimoteButton::X, PadButton::X }, { WiimoteButton::Y, PadButton::Y },
        { WiimoteButton::L, PadButton::L }, { WiimoteButton::R, PadButton::R },
        { WiimoteButton::ZL, PadButton::ZL }, { WiimoteButton::ZR, PadButton::ZR },
        { WiimoteButton::Plus, PadButton::Plus }, { WiimoteButton::Minus, PadButton::Minus },
        { WiimoteButton::Up, PadButton::Up }, { WiimoteButton::Down, PadButton::Down },
        { WiimoteButton::Left, PadButton::Left }, { WiimoteButton::Right, PadButton::Right },
        { WiimoteButton::StickL, PadButton::StickL }, { WiimoteButton::StickR, PadButton::StickR } };
    ControlsTable table = defaultControls();
    auto keyOf = [&table](uint32_t pad) -> std::string {
        for (auto& row : table.buttons) {
            if (row.button == pad)
                return row.key.name ? row.key.name : "";
        }
        return "?";
    };
    for (WiimoteKind kind : { WiimoteKind::Classic, WiimoteKind::Pro }) {
        int checked = 0;
        for (auto& binding : wiimoteDefaultMap(kind)) {
            for (auto& pair : pairs) {
                if (pair.wii != binding.button)
                    continue;
                ++checked;
                uint32_t pad = wiimotePadButton(binding.action);
                CHECK(pad != 0 && keyOf(pad) == keyOf(pair.pad));
                if (pad == 0 || keyOf(pad) != keyOf(pair.pad))
                    std::printf("  kind %d button 0x%x: action %s gives %s, the GamePad gives %s\n", static_cast<int>(kind),
                        static_cast<unsigned>(pair.wii), wiimoteActionName(binding.action), keyOf(pad).c_str(), keyOf(pair.pad).c_str());
            }
        }
        // Every pair is bound but the stick clicks, which are the Pro Controller's.
        CHECK(checked >= (kind == WiimoteKind::Pro ? 16 : 14));
    }
}

int main()
{
    movesCoalesce();
    clicksAndScrolls();
    clicksToApp();
    buttonsAsGamePad();
    defaultsAgreeWithGamePad();
    leaves();
    hoverSettles();
    hoverHysteresis();
    screensaverPress();
    swallowWhileCalibrating();
    calibrationMath();
    comboAndRun();
    if (failures) {
        std::printf("wiimote-page-test: %d failed\n", failures);
        return 1;
    }
    std::printf("wiimote-page-test: all passed\n");
    return 0;
}
