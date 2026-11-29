// GamePadControls on the Mac: the dead zone and curve over a stick sweep, the scroll rate at several
// pushes on a fake clock, the speed-up, the default rows, D-pad repeat through GamePadEdges, an app's
// override rows, a page's mapping and a page that takes the GamePad, and the switches.
//
//   c++ -std=c++17 -Ipresent present/gamepad-controls-test.cpp && ./a.out

#include "GamePadControls.h"
#include "GamePadInput.h"

#include <cstdio>
#include <map>
#include <string>

using namespace Present;

static int failures = 0;

static void check(bool ok, const char* what)
{
    if (!ok) {
        std::printf("FAIL %s\n", what);
        ++failures;
    }
}

static bool near(double a, double b, double tolerance)
{
    return std::fabs(a - b) <= tolerance;
}

static void sweep()
{
    StickTuning tuning;
    double x;
    double y;
    double last = -1;
    bool rising = true;
    for (int i = 0; i <= 100; ++i) {
        double push = i / 100.0;
        shapeStick(0, push, tuning, x, y);
        check(x == 0, "sweep: a push straight up stays straight");
        if (push <= tuning.deadZone)
            check(y == 0, "sweep: nothing inside the dead zone");
        if (y < last)
            rising = false;
        last = y;
    }
    check(rising, "sweep: never goes down as the push grows");
    shapeStick(0, 1, tuning, x, y);
    check(near(y, 1, 1e-9), "sweep: all the way over is 1");
    shapeStick(0, tuning.deadZone + 0.01, tuning, x, y);
    check(y > 0 && y < 0.01, "sweep: just past the dead zone starts near 0, no jump");
    // Halfway past the dead zone with the 1.5 curve: 0.5^1.5.
    shapeStick(0, tuning.deadZone + (1 - tuning.deadZone) / 2, tuning, x, y);
    check(near(y, std::pow(0.5, 1.5), 1e-9), "sweep: the curve's middle");
    tuning.curve = 1;
    shapeStick(0, tuning.deadZone + (1 - tuning.deadZone) / 2, tuning, x, y);
    check(near(y, 0.5, 1e-9), "sweep: curve 1 is straight");
    shapeStick(-0.8, -0.8, tuning, x, y);
    check(near(x, y, 1e-9) && x < 0 && near(std::hypot(x, y), 1, 1e-9), "sweep: a diagonal past 1 keeps its way, length 1");
    shapeStick(0.1, 0.1, tuning, x, y);
    check(x == 0 && y == 0, "sweep: a short diagonal is in the dead zone");
}

// px a 60 Hz frame for a push straight down on the right stick, over 60 frames of 33 ms loops.
static double rate(double push, StickTuning tuning = { })
{
    GamePadControls controls;
    controls.setTuning(tuning);
    ControlsOutput out;
    controls.sticks(0, 0, 0, -push, 0, out);
    double now = 0;
    for (int loop = 0; loop < 18; ++loop) {
        now += 2 * GamePadControls::kFrameMs;
        controls.sticks(0, 0, 0, -push, now, out);
    }
    return out.scrollY / 36.0;
}

static void scrollRate()
{
    check(rate(0.1) == 0, "rate: inside the dead zone doesn't scroll");
    check(near(rate(1), 16, 0.1), "rate: all the way down is 16 px a frame");
    double half = 16 * std::pow((0.5 - 0.15) / 0.85, 1.5);
    check(near(rate(0.5), half, 0.1), "rate: half way follows the curve");
    check(rate(0.3) < rate(0.5) && rate(0.5) < rate(0.8), "rate: further is faster");
    StickTuning fast;
    fast.maxPx = 40;
    check(near(rate(1, fast), 40, 0.1), "rate: GAMEPAD_STICK_SCROLL_MAX sets the top speed");

    GamePadControls controls;
    ControlsOutput out;
    controls.sticks(0, 0.6, 0, 0, 0, out);
    controls.sticks(0, 0.6, 0, 0, 100, out);
    check(out.scrollY < 0 && out.scrollX == 0, "rate: the left stick pushed up goes up the page");
    ControlsOutput right;
    controls.sticks(0.6, 0, 0, 0, 200, right);
    check(right.scrollX > 0 && right.scrollY == 0, "rate: pushed right goes right");

    // A 2 s stall scrolls at most maxFrames.
    GamePadControls stalled;
    ControlsOutput once;
    stalled.sticks(0, 0, 0, -1, 0, once);
    stalled.sticks(0, 0, 0, -1, 2000, once);
    check(once.scrollY <= 30 * 16 + 1, "rate: a stalled loop doesn't jump");

    // Fractions carry: under 1 px a frame in 3 ms steps still adds up.
    StickTuning slow;
    slow.maxPx = 1;
    slow.curve = 1;
    GamePadControls fine;
    fine.setTuning(slow);
    ControlsOutput small;
    double now = 0;
    fine.sticks(0, 0, 0, -0.9, now, small);
    for (int i = 0; i < 1000; ++i) {
        now += 3;
        fine.sticks(0, 0, 0, -0.9, now, small);
    }
    check(near(small.scrollY, 3000 / GamePadControls::kFrameMs * 0.75 / 0.85, 1.01), "rate: fractions of a pixel carry over");

    // Held all the way over: 16 for 40 frames, then faster, up to 4 times.
    GamePadControls held;
    ControlsOutput a;
    now = 0;
    held.sticks(0, -1, 0, 0, now, a);
    for (int i = 0; i < 40; ++i)
        held.sticks(0, -1, 0, 0, now += GamePadControls::kFrameMs, a);
    ControlsOutput b;
    held.sticks(0, -1, 0, 0, now += GamePadControls::kFrameMs * 15, b);
    check(near(a.scrollY, 40 * 16, 2), "speed-up: the first 40 frames at 16");
    check(b.scrollY > 15 * 16 * 1.2, "speed-up: faster after 40 frames held");
    ControlsOutput c;
    for (int i = 0; i < 600; ++i)
        held.sticks(0, -1, 0, 0, now += GamePadControls::kFrameMs, c);
    ControlsOutput d;
    held.sticks(0, -1, 0, 0, now += GamePadControls::kFrameMs, d);
    check(near(d.scrollY, 64, 1.01), "speed-up: stops at 4 times");
    ControlsOutput e;
    held.sticks(0, 0, 0, 0, now += GamePadControls::kFrameMs, e);
    held.sticks(0, -1, 0, 0, now += GamePadControls::kFrameMs, e);
    check(near(e.scrollY, 16, 1.01), "speed-up: let go starts over at 16");
}

static std::string keysOf(const ControlsOutput& out)
{
    std::string text;
    for (auto& key : out.keys) {
        text += key.down ? "+" : "-";
        text += key.key.name;
        text += ' ';
    }
    return text;
}

static void defaultRows()
{
    using namespace PadButton;
    std::map<uint32_t, std::pair<std::string, int>> want = {
        { Up, { "ArrowUp", 38 } }, { Down, { "ArrowDown", 40 } }, { Left, { "ArrowLeft", 37 } },
        { Right, { "ArrowRight", 39 } }, { A, { "Enter", 13 } }, { B, { "Escape", 27 } },
        { X, { "ColorF0Red", 403 } }, { Y, { "ColorF1Green", 404 } }, { L, { "PageUp", 33 } },
        { R, { "PageDown", 34 } }, { ZL, { "Home", 36 } }, { ZR, { "End", 35 } },
        { Plus, { "ContextMenu", 93 } }, { Minus, { "Info", 457 } },
        { StickL, { "ColorF2Yellow", 405 } }, { StickR, { "ColorF3Blue", 406 } },
    };
    GamePadControls controls;
    for (auto& [button, key] : want) {
        ControlsOutput out;
        controls.button(PadEdge::Press, button, out);
        controls.button(PadEdge::Release, button, out);
        bool ok = out.keys.size() == 2 && key.first == out.keys[0].key.name && out.keys[0].key.code == key.second
            && out.keys[0].down && !out.keys[1].down && key.first == out.keys[1].key.name;
        std::string what = std::string("rows: ") + padButtonName(button) + " sends " + key.first;
        check(ok, what.c_str());
    }
    ControlsOutput home;
    controls.button(PadEdge::Press, Home, home);
    check(home.keys.empty(), "rows: HOME sends nothing");
    ControlsOutput stick;
    controls.button(PadEdge::Press, LStickUp, stick);
    check(stick.keys.empty(), "rows: the left stick scrolls by default, so no arrow");
    check(controls.repeatButtons() == (Up | Down | Left | Right | L | R), "rows: the D-pad and L, R repeat");
    check(findPadKey("NoSuchKey").name == nullptr, "rows: an unknown key name finds nothing");
}

static void dpadRepeat()
{
    // GamePadEdges with the controls' repeat set, ticks in ms: 400 ms then every 80.
    GamePadControls controls;
    GamePadEdges edges;
    edges.setRepeat(controls.repeatButtons(), 400, 80);
    std::vector<GamePadEvent> queue;
    std::string keys;
    int repeats = 0;
    for (int64_t now = 0; now <= 1000; now += 10) {
        uint32_t hold = now < 1000 ? PadButton::Down : 0;
        edges.feedButtons(hold, false, now, queue);
        for (auto& event : queue) {
            ControlsOutput out;
            PadEdge edge = event.kind == GamePadEvent::Kind::Press ? PadEdge::Press
                : event.kind == GamePadEvent::Kind::Release        ? PadEdge::Release
                                                                   : PadEdge::Repeat;
            if (event.kind == GamePadEvent::Kind::Repeat)
                ++repeats;
            controls.button(edge, event.button, out);
            keys += keysOf(out);
        }
        queue.clear();
    }
    // Down at 0, again at 400, 480, ... 960: 8 repeats.
    check(repeats == 8, "repeat: 400 ms then every 80");
    check(keys.rfind("+ArrowDown ", 0) == 0 && keys.size() > 12 && keys.substr(keys.size() - 11) == "-ArrowDown ", "repeat: arrows down, then one up");

    GamePadEdges plain;
    plain.setRepeat(controls.repeatButtons(), 400, 80);
    int aRepeats = 0;
    for (int64_t now = 0; now <= 1000; now += 10) {
        plain.feedButtons(PadButton::A, false, now, queue);
        for (auto& event : queue)
            aRepeats += event.kind == GamePadEvent::Kind::Repeat;
        queue.clear();
    }
    check(aRepeats == 0, "repeat: A doesn't");
}

static void overrides()
{
    using namespace PadButton;
    GamePadControls controls;
    controls.overrideRows({
        { ZL, "ZL", findPadKey("ChannelDown"), false },
        { Plus, "Plus", findPadKey("MediaPlayPause"), false },
        { Minus, "Minus", { }, false },
    });
    controls.setStick(true, StickUse::Arrows);
    controls.setStick(false, StickUse::PageKeys);
    ControlsOutput out;
    controls.button(PadEdge::Press, ZL, out);
    controls.button(PadEdge::Press, Plus, out);
    controls.button(PadEdge::Press, Minus, out);
    controls.button(PadEdge::Press, A, out);
    controls.button(PadEdge::Press, LStickUp, out);
    controls.button(PadEdge::Press, RStickDown, out);
    controls.button(PadEdge::Press, RStickLeft, out);
    check(keysOf(out) == "+ChannelDown +MediaPlayPause +Enter +ArrowUp +PageDown ", ("override: rows win, the rest stay: " + keysOf(out)).c_str());
    check((controls.repeatButtons() & (LStickUp | RStickDown)) == (LStickUp | RStickDown), "override: stick keys repeat");
    ControlsOutput scroll;
    controls.sticks(0, 0, 0, 0, 0, scroll);
    controls.sticks(0, 1, 0, 1, 100, scroll);
    check(scroll.scrollY == 0, "override: sticks that send keys don't scroll");

    // The page's mapping goes over the app's, and a new page puts the app's back.
    check(controls.setPageMapping("A", "Space") == false, "page: an unknown key name is refused");
    check(controls.setPageMapping("A", " "), "page: A as space");
    check(controls.setPageMapping("LeftStick", "scroll"), "page: the left stick scrolls");
    check(!controls.setPageMapping("LeftStick", "zoom"), "page: an unknown stick use is refused");
    check(!controls.setPageMapping("Home", "Enter"), "page: HOME can't be mapped");
    check(controls.setPageMapping("RightStickLeft", "MediaRewind"), "page: an emulation bit gets a key");
    ControlsOutput page;
    controls.button(PadEdge::Press, A, page);
    controls.button(PadEdge::Press, LStickUp, page);
    controls.button(PadEdge::Press, RStickLeft, page);
    check(keysOf(page) == "+  +MediaRewind ", ("page: mapping applied: " + keysOf(page)).c_str());
    controls.resetPage();
    ControlsOutput back;
    controls.button(PadEdge::Press, A, back);
    controls.button(PadEdge::Press, LStickUp, back);
    check(keysOf(back) == "+Enter +ArrowUp ", ("page: a new page has the app's rows: " + keysOf(back)).c_str());
}

static void takeover()
{
    using namespace PadButton;
    GamePadControls controls;
    ControlsOutput before;
    controls.button(PadEdge::Press, Down, before);
    controls.setPageHasPad(true);
    ControlsOutput out;
    for (uint32_t bit = 1; bit; bit <<= 1) {
        controls.button(PadEdge::Press, bit, out);
        controls.button(PadEdge::Repeat, bit, out);
    }
    controls.button(PadEdge::Release, Down, out);
    controls.sticks(1, 1, 1, 1, 0, out);
    controls.sticks(1, 1, 1, 1, 500, out);
    check(keysOf(out) == "-ArrowDown ", ("takeover: only the up of a key already down: " + keysOf(out)).c_str());
    check(out.scrollX == 0 && out.scrollY == 0, "takeover: no scrolling");
    controls.setPageHasPad(false);
    ControlsOutput again;
    controls.button(PadEdge::Press, A, again);
    check(keysOf(again) == "+Enter ", "takeover: given back, keys again");
}

// A mapping changed while its button is held: the repeats and the up are the key it went down with.
static void remapHeld()
{
    using namespace PadButton;
    GamePadControls controls;
    ControlsOutput out;
    controls.button(PadEdge::Press, Up, out);
    check(controls.setPageMapping("Up", "Enter"), "remap held: Up to Enter");
    controls.button(PadEdge::Repeat, Up, out);
    controls.button(PadEdge::Release, Up, out);
    check(keysOf(out) == "+ArrowUp +ArrowUp -ArrowUp ", ("remap held: the key it went down with: " + keysOf(out)).c_str());
    ControlsOutput next;
    controls.button(PadEdge::Press, Up, next);
    controls.button(PadEdge::Release, Up, next);
    check(keysOf(next) == "+Enter -Enter ", ("remap held: the next press has the new key: " + keysOf(next)).c_str());
}

static void switches()
{
    std::map<std::string, std::string> env = {
        { "GAMEPAD_STICK_DEADZONE", "0.3" },
        { "GAMEPAD_STICK_CURVE", "1" },
        { "GAMEPAD_STICK_SCROLL_MAX", "abc" },
        { "GAMEPAD_KEYS", "0" },
    };
    auto get = [&](const char* name) -> const char* {
        auto found = env.find(name);
        return found == env.end() ? nullptr : found->second.c_str();
    };
    GamePadControls controls;
    applyControlSwitches(controls, get);
    check(controls.table().tuning.deadZone == 0.3 && controls.table().tuning.curve == 1, "switches: dead zone and curve");
    check(controls.table().tuning.maxPx == 16, "switches: a bad number keeps the default");
    check(!controls.keysOn() && controls.sticksOn(), "switches: GAMEPAD_KEYS=0");
    ControlsOutput out;
    controls.button(PadEdge::Press, PadButton::A, out);
    check(out.keys.empty(), "switches: no keys with GAMEPAD_KEYS=0");
    env = { { "GAMEPAD_STICKS", "0" }, { "GAMEPAD_STICK_DEADZONE", "0.95" } };
    GamePadControls sticks;
    applyControlSwitches(sticks, get);
    check(!sticks.sticksOn() && sticks.keysOn() && sticks.table().tuning.deadZone == 0.15, "switches: GAMEPAD_STICKS=0, out of range dead zone ignored");
    ControlsOutput none;
    sticks.sticks(0, 1, 0, 1, 0, none);
    sticks.sticks(0, 1, 0, 1, 100, none);
    check(none.scrollY == 0, "switches: no scrolling with GAMEPAD_STICKS=0");
}

int main()
{
    sweep();
    scrollRate();
    defaultRows();
    dpadRepeat();
    remapHeld();
    overrides();
    takeover();
    switches();
    if (failures) {
        std::printf("%d failed\n", failures);
        return 1;
    }
    std::printf("gamepad-controls-test: all passed\n");
    return 0;
}
