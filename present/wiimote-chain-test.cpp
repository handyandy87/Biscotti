// Synthetic KPAD samples through the whole Mac chain: WiimoteLogic's events into WiimotePageMap into a
// fake View, for the click path the console has never fired. A on a valid pointer (a still press, a
// long one, a drag, ten in a row), A with the hand hidden, a remote that drops and returns around a
// press, and two remotes pointing. make wiimote-chain-test runs it.

#include "Biscotti.h"
#include "PressPrompts.h"
#include "WiimoteLogic.h"
#include "WiimotePage.h"

#include <cstdio>
#include <string>
#include <vector>

using namespace Present;
using Kind = WiimoteEvent::Kind;

static int failures = 0;

#define CHECK(condition)                                                          \
    do {                                                                          \
        if (!(condition)) {                                                       \
            std::printf("%s:%d: failed: %s\n", __FILE__, __LINE__, #condition);   \
            ++failures;                                                           \
        }                                                                         \
    } while (0)

constexpr int64_t kSample = 1000000 / 180;
constexpr int64_t kFrame = 1000000 / 60;
constexpr int64_t kMs = 1000;
constexpr uint32_t kCoreA = 0x0800, kCoreTwo = 0x0100;

struct Call {
    char what;
    int x, y;
};

struct FakeView {
    std::vector<Call> calls;
    bool pointer(Biscotti::Pointer kind, int x, int y)
    {
        calls.push_back({ kind == Biscotti::Pointer::Down ? 'd' : kind == Biscotti::Pointer::Up ? 'u' : kind == Biscotti::Pointer::Move ? 'm' : 'l', x, y });
        return true;
    }
    bool scroll(int dx, int dy)
    {
        calls.push_back({ 's', dx, dy });
        return true;
    }
    uint64_t pressableAt(int, int) { return 0; }
    int count(char what) const
    {
        int n = 0;
        for (auto& c : calls)
            n += c.what == what;
        return n;
    }
};

struct FakeSource {
    void hover(uint32_t) { }
};

struct Chain {
    Chain()
        : logic(WiimoteConfig { })
        , map(source)
    {
        events.reserve(4096);
    }

    // The engine loop at 60 Hz: samples at 180 Hz, then one apply() with what the logic made.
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
    void frame()
    {
        logic.tick(now);
        events.clear();
        logic.take(events);
        for (auto& e : events)
            seen.push_back(e);
        map.apply(view, events, 1280, 720, false, presses);
    }
    void hold(int channel, WiimoteSample s, int64_t duration)
    {
        run(duration, [&](int64_t t) {
            s.time = t;
            logic.feed(channel, s);
        });
    }
    void idle(int64_t duration)
    {
        int64_t end = now + duration;
        while (now < end) {
            now += kFrame;
            frame();
        }
    }
    void connect(int channel, const WiimoteSample& first)
    {
        logic.connected(channel, WiimoteExtension::Core, now);
        hold(channel, first, 2 * kSample);
    }
    int seenCount(Kind kind) const
    {
        int n = 0;
        for (auto& e : seen)
            n += e.kind == kind;
        return n;
    }
    // A whole press of A: still for a beat, held for holdFor, then let go. Counts what it added.
    void tap(float x, float y, int64_t holdFor)
    {
        hold(0, pointing(x, y), 60 * kMs);
        hold(0, pointing(x, y, kCoreA), holdFor);
        hold(0, pointing(x, y), 60 * kMs);
    }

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

    WiimoteLogic logic;
    FakeSource source;
    WiimotePageMap<FakeView, FakeSource> map;
    FakeView view;
    std::vector<WiimoteEvent> events;
    std::vector<WiimoteEvent> seen;
    std::vector<WiimotePadPress> presses;
    int64_t now { 1000000 };
    int64_t nextFrame { 1000000 };
};

// Sweeps the pointer over the bar so the logic owns it, in pointer mode and shown.
static void wake(Chain& c)
{
    c.connect(0, Chain::remote());
    int step = 0;
    c.run(400 * kMs, [&](int64_t t) {
        float f = static_cast<float>(++step % 120) / 120.0f;
        WiimoteSample s = Chain::pointing(-0.8f + 1.6f * f, -0.5f + 0.5f * f);
        s.time = t;
        c.logic.feed(0, s);
    });
    c.view.calls.clear();
    c.seen.clear();
}

static void stillPress()
{
    Chain c;
    wake(c);
    c.tap(0.4f, -0.5f, 120 * kMs);
    // The down and up reach the page as a move, a down and an up at the same pixel, and nothing else.
    CHECK(c.seenCount(Kind::PointerDown) == 1 && c.seenCount(Kind::PointerUp) == 1);
    CHECK(c.view.count('d') == 1 && c.view.count('u') == 1 && c.view.count('s') == 0);
    int d = -1, u = -1;
    for (size_t i = 0; i < c.view.calls.size(); ++i) {
        if (c.view.calls[i].what == 'd')
            d = static_cast<int>(i);
        if (c.view.calls[i].what == 'u')
            u = static_cast<int>(i);
    }
    CHECK(d > 0 && u == d + 1);
    CHECK(c.view.calls[d].x == c.view.calls[u].x && c.view.calls[d].y == c.view.calls[u].y);
    CHECK(c.view.calls[d - 1].what == 'm' && c.view.calls[d - 1].x == c.view.calls[d].x);
    CHECK(c.presses.empty());
    CHECK(c.map.takeCounts().clicks == 1);
}

static void longPress()
{
    // Held 2 s without moving: still one click, on release, and no scroll.
    Chain c;
    wake(c);
    c.tap(0.4f, -0.5f, 2000 * kMs);
    CHECK(c.view.count('d') == 1 && c.view.count('u') == 1 && c.view.count('s') == 0);
    // A held 2 s with the 2 button too is the same.
    c.view.calls.clear();
    c.hold(0, Chain::pointing(0.4f, -0.5f, kCoreTwo), 700 * kMs);
    c.hold(0, Chain::pointing(0.4f, -0.5f), 60 * kMs);
    CHECK(c.view.count('d') == 1 && c.view.count('u') == 1);
}

static void drag()
{
    // A held and the pointer moving up the picture: scroll calls, no down, no up, no Select.
    Chain c;
    wake(c);
    c.hold(0, Chain::pointing(0.4f, -0.5f), 60 * kMs);
    c.hold(0, Chain::pointing(0.4f, -0.5f, kCoreA), 50 * kMs);
    int step = 0;
    c.run(300 * kMs, [&](int64_t t) {
        WiimoteSample s = Chain::pointing(0.4f, -0.5f - 0.0035f * static_cast<float>(++step), kCoreA);
        s.time = t;
        c.logic.feed(0, s);
    });
    c.hold(0, Chain::pointing(0.4f, -0.7f), 60 * kMs);
    int total = 0;
    for (auto& call : c.view.calls) {
        if (call.what == 's')
            total += call.y;
    }
    CHECK(c.view.count('s') > 0 && total > 0);
    CHECK(c.view.count('d') == 0 && c.view.count('u') == 0 && c.presses.empty());
}

// A raw pointer position that lands in a checkerboard square.
static bool rawIn(uint32_t square, float& rx, float& ry)
{
    for (float y = -1.5f; y <= 1.5f; y += 0.05f) {
        for (float x = -1.5f; x <= 1.5f; x += 0.05f) {
            float cx, cy;
            WiimoteCalibration().map(x, y, cx, cy);
            if (WiimoteTestPrompts::squareAt(cx, cy) == square && cx > 0.02f && cx < 0.98f && cy > 0.02f && cy < 0.98f) {
                rx = x;
                ry = y;
                return true;
            }
        }
    }
    return false;
}

static void tenPresses()
{
    // wiimotetest's ten prompts, fed what its event loop feeds them: each still press in the lit
    // square passes, and the count is ten.
    Chain c;
    wake(c);
    std::vector<std::string> log;
    WiimoteTestPrompts::PressPrompts prompts([&](const std::string& line) { log.push_back(line); });
    uint32_t clock = 0;
    prompts.start(clock);
    size_t fed = 0;
    for (int i = 0; i < WiimoteTestPrompts::kPrompts; ++i) {
        float rx, ry;
        CHECK(rawIn(prompts.target(), rx, ry));
        c.tap(rx, ry, 90 * kMs + 15 * kMs * i);
        for (; fed < c.seen.size(); ++fed) {
            const WiimoteEvent& e = c.seen[fed];
            if (e.kind == Kind::PointerDown)
                prompts.down(e.x, e.y, clock);
            if (e.kind == Kind::PointerUp)
                prompts.up(e.x, e.y, clock);
        }
        clock += 1500;
    }
    CHECK(prompts.done() && prompts.passed() == 10 && prompts.failed() == 0);
    CHECK(prompts.summaryLine().find("10 of 10 passed") != std::string::npos);
    CHECK(c.map.takeCounts().clicks == 10);
    // The log carries the prompt and its result for every one.
    int passLines = 0;
    for (auto& line : log)
        passLines += line.find(", pass") != std::string::npos;
    CHECK(passLines == 10);
}

static void promptFailures()
{
    using namespace WiimoteTestPrompts;
    std::vector<std::string> log;
    PressPrompts p([&](const std::string& line) { log.push_back(line); });
    p.start(0);
    // A click in the wrong square, a drag with no click, a Select with the hand hidden, then silence.
    p.down(0.9f, 0.1f, 100);
    p.up(0.9f, 0.1f, 150);
    CHECK(p.failed() == 1 && !p.done());
    p.scrolled(200);
    p.tick(200 + kPromptMs);
    CHECK(p.failed() == 2);
    p.selectPressed(300);
    p.tick(200 + 2 * kPromptMs + 1);
    CHECK(p.failed() == 3);
    bool sawHidden = false;
    for (auto& line : log)
        sawHidden |= line.find("1 Select presses with the hand hidden") != std::string::npos;
    CHECK(sawHidden);
    // The rest time out.
    for (int i = 0; i < 20 && p.active(); ++i)
        p.tick(200 + (3 + i) * kPromptMs + 100 * i);
    CHECK(p.done() && p.passed() == 0 && p.failed() == 10);
}

static void hiddenHand()
{
    // The hand lost to the edge of the bar: A is Select on the GamePad's path, no click.
    Chain c;
    wake(c);
    c.hold(0, Chain::pointing(-1.85f, 0.76f, 0, 0), 700 * kMs);
    c.view.calls.clear();
    c.hold(0, Chain::pointing(-1.85f, 0.76f, kCoreA, 0), 100 * kMs);
    c.hold(0, Chain::pointing(-1.85f, 0.76f, 0, 0), 60 * kMs);
    CHECK(c.view.count('d') == 0 && c.view.count('u') == 0);
    CHECK(c.presses.size() >= 2 && c.presses[0].button == PadButton::A && c.presses[0].edge == PadEdge::Press);
}

static void dropAroundPress()
{
    // HOME drops the remote with A held: no click out of it, and A doesn't press again by itself
    // when the remote returns still holding it.
    Chain c;
    wake(c);
    c.hold(0, Chain::pointing(0.4f, -0.5f), 60 * kMs);
    c.hold(0, Chain::pointing(0.4f, -0.5f, kCoreA), 60 * kMs);
    c.logic.disconnected(0, c.now);
    c.idle(4500 * kMs);
    CHECK(c.view.count('d') == 0 && c.view.count('u') == 0);
    c.logic.connected(0, WiimoteExtension::Core, c.now);
    c.hold(0, Chain::pointing(0.4f, -0.5f, kCoreA), 300 * kMs);
    CHECK(c.view.count('d') == 0 && c.view.count('u') == 0);
    size_t pressesBefore = c.presses.size();
    c.hold(0, Chain::pointing(0.4f, -0.5f), 100 * kMs);
    CHECK(c.view.count('u') == 0 && c.presses.size() >= pressesBefore);
    // The pointer comes back with the first sweep over the bar, and a fresh press then clicks.
    int step = 0;
    c.run(400 * kMs, [&](int64_t t) {
        float f = static_cast<float>(++step % 120) / 120.0f;
        WiimoteSample s = Chain::pointing(-0.8f + 1.6f * f, -0.5f + 0.5f * f);
        s.time = t;
        c.logic.feed(0, s);
    });
    c.view.calls.clear();
    c.tap(0.4f, -0.5f, 100 * kMs);
    CHECK(c.view.count('d') == 1 && c.view.count('u') == 1);
}

static void goneFor12s()
{
    // Off for 12 s with the hand up: the page gets a leave, the logic says gone after the grace, and the
    // fresh connect after it starts clean (no click from the old press, hand hidden until it moves).
    Chain c;
    wake(c);
    c.tap(0.4f, -0.5f, 100 * kMs);
    c.hold(0, Chain::pointing(0.4f, -0.5f, kCoreA), 60 * kMs);
    c.view.calls.clear();
    c.logic.disconnected(0, c.now);
    c.idle(12000 * kMs);
    CHECK(c.seenCount(Kind::Away) == 1 && c.seenCount(Kind::Disconnect) == 1);
    CHECK(c.view.count('l') == 1 && c.view.count('d') == 0 && c.view.count('u') == 0);
    CHECK(!c.logic.info(0).connected && !c.logic.pointerShown());
    c.logic.connected(0, WiimoteExtension::Core, c.now);
    c.hold(0, Chain::remote(), 60 * kMs);
    c.hold(0, Chain::remote(kCoreA), 100 * kMs);
    c.hold(0, Chain::remote(), 60 * kMs);
    CHECK(c.view.count('d') == 0 && c.view.count('u') == 0);
}

static void twoRemotes()
{
    // The first remote owns the pointer; the second's presses with its hand over the bar don't click
    // at the first's place.
    Chain c;
    wake(c);
    c.logic.connected(1, WiimoteExtension::Core, c.now);
    c.hold(1, Chain::remote(), 2 * kSample);
    c.hold(0, Chain::pointing(0.2f, -0.2f), 60 * kMs);
    CHECK(c.logic.pointerOwner() == 0);
    c.view.calls.clear();
    c.hold(1, Chain::remote(kCoreA), 100 * kMs);
    c.hold(1, Chain::remote(), 60 * kMs);
    CHECK(c.view.count('d') == 0 && c.view.count('u') == 0);
    c.tap(0.2f, -0.2f, 100 * kMs);
    CHECK(c.view.count('d') == 1 && c.view.count('u') == 1);
}

int main()
{
    stillPress();
    longPress();
    drag();
    tenPresses();
    promptFailures();
    hiddenHand();
    dropAroundPress();
    goneFor12s();
    twoRemotes();
    if (failures) {
        std::printf("wiimote-chain-test: %d failed\n", failures);
        return 1;
    }
    std::printf("wiimote-chain-test: all passed\n");
    return 0;
}
