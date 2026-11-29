// KeyboardFlow on the Mac against a stand-in swkbd: fades that take a few frames, an Appear that
// fails or shows nothing, one that won't go away, OK, Cancel and B as backspace, an app that stops feeding
// the keyboard samples, and the keys alone with the input form in their place when they don't
// come up, and the keys' receiver arg and buffer, and the touches split above the keys' edge. Also
// a close during the fade-in, Disappears swkbd drops, and the login field's appear, close, reopen,
// cancel and empty OK run.
// make keyboard-flow-test runs it.

#include "KeyboardFlow.h"
#include "SwkbdKeys.h"

#include <algorithm>
#include <cstdio>
#include <cstring>
#include <deque>
#include <string>
#include <vector>

using namespace Present;
using Answer = KeyboardFlow::Answer;
using Reopen = KeyboardFlow::Reopen;

static int failures = 0;

#define CHECK(condition)                                                          \
    do {                                                                          \
        if (!(condition)) {                                                       \
            std::printf("%s:%d: failed: %s\n", __FILE__, __LINE__, #condition);   \
            ++failures;                                                           \
        }                                                                         \
    } while (0)

// VPAD_BUTTON_B and A.
constexpr uint32_t B = 0x4000;
constexpr uint32_t A = 0x8000;

enum { Hidden, FadeIn, Visible, FadeOut };

// swkbd as far as the flow sees it. Fades take fadeCalcs calcs, OK and Cancel stay decided until
// the keyboard goes, and B deletes a character.
struct FakeKeyboard {
    int st { Hidden };
    int fade { 0 };
    int fadeCalcs { 3 };
    bool appearReturns { true };
    bool appearShows { true };
    bool keysReturn { true };
    bool keysShow { true };
    bool fadeOutSticks { false };
    bool ok { false };
    bool cancel { false };
    std::string typed;
    int appears { 0 };
    int keyAppears { 0 };
    // Whether the last thing brought up was the keys alone.
    bool keys { false };
    int appearsWhileShowing { 0 };
    int disappears { 0 };
    KeyboardAsk lastAsk;

    // The app's latest sample, the one this frame runs on, and what the frames can read themselves.
    uint32_t appHold { 0 };
    bool appTouched { false };
    int appX { 427 };
    int appY { 400 };
    // The copy of the app's sample the keyboard gets, as Screen makes it.
    uint32_t keyHold { 0 };
    bool keyTouched { false };
    uint32_t hold { 0 };
    bool touched { false };
    std::deque<std::pair<uint32_t, bool>> vpad;
    int reads { 0 };
    // Whether each calc saw a finger down, and the buttons it saw held.
    std::vector<bool> calcTouched;
    std::vector<uint32_t> calcHold;

    uint32_t take(bool)
    {
        hold = keyHold;
        touched = keyTouched;
        return hold;
    }
    bool read(uint32_t& readHold, bool& readTouched)
    {
        ++reads;
        if (vpad.empty())
            return false;
        hold = readHold = vpad.front().first;
        touched = readTouched = vpad.front().second;
        vpad.pop_front();
        return true;
    }
    void lift()
    {
        touched = false;
        hold = 0;
    }
    bool appear(const KeyboardAsk& ask)
    {
        ++appears;
        if (st != Hidden)
            ++appearsWhileShowing;
        lastAsk = ask;
        typed = ask.text;
        keys = false;
        if (appearShows) {
            st = FadeIn;
            fade = fadeCalcs;
        }
        return appearReturns;
    }
    bool appearKeys(const KeyboardAsk& ask)
    {
        ++keyAppears;
        lastAsk = ask;
        typed = ask.text;
        keys = true;
        if (keysShow) {
            st = FadeIn;
            fade = fadeCalcs;
        }
        return keysReturn;
    }
    // A Disappear during the fade-in, which swkbd panics on or drops, leaving the keyboard up when
    // dropsEarly.
    int disappearsFadingIn { 0 };
    bool dropsEarly { false };
    // Disappears dropped while up, for one that ignores the first few.
    int dropsWhileUp { 0 };
    void disappear()
    {
        ++disappears;
        if (st == FadeIn)
            ++disappearsFadingIn;
        if (st == FadeIn && dropsEarly) {
            ok = cancel = false;
            return;
        }
        if (st == Visible && dropsWhileUp > 0) {
            --dropsWhileUp;
            return;
        }
        if (st != Hidden && st != FadeOut) {
            st = FadeOut;
            fade = fadeCalcs;
        }
        ok = cancel = false;
    }
    int state() { return st; }
    int calcs { 0 };
    void calc()
    {
        ++calcs;
        calcTouched.push_back(touched);
        calcHold.push_back(hold);
        if (st == FadeIn && --fade <= 0)
            st = Visible;
        else if (st == FadeOut && !fadeOutSticks && --fade <= 0)
            st = Hidden;
        if (st == Visible && (hold & B) && !typed.empty())
            typed.pop_back();
    }
    // As Screen has it: a newline at the end of the keys' buffer is Enter, and it comes off.
    bool enterInBuffer { false };
    bool decidedOk() { return ok || (enterInBuffer && keys && !typed.empty() && typed.back() == '\n'); }
    bool decidedCancel() { return cancel; }
    std::string text()
    {
        if (enterInBuffer && keys && !typed.empty() && typed.back() == '\n')
            return typed.substr(0, typed.size() - 1);
        return typed;
    }
    // The keys alone: a paste at the end or over everything, cut to limit bytes.
    size_t limit { 16 };
    int pastes { 0 };
    int selects { 0 };
    int paste(const std::string& text, bool replace)
    {
        ++pastes;
        if (replace)
            typed.clear();
        size_t take = std::min(text.size(), limit - typed.size());
        typed += text.substr(0, take);
        return static_cast<int>(take);
    }
    int selectAll()
    {
        ++selects;
        return static_cast<int>(typed.size());
    }
};

// The owner: the flow, its lock, the keyboard, a clock at 60 frames a second and the log.
struct Rig {
    KeyboardFlow flow;
    std::mutex lock;
    FakeKeyboard keyboard;
    int64_t now { 1000 };
    std::vector<std::string> lines;

    void ask(const std::string& text = "hello", bool live = false, bool keysOnly = false)
    {
        KeyboardAsk request;
        request.text = text;
        request.live = live;
        request.keysOnly = keysOnly;
        std::lock_guard<std::mutex> locker(lock);
        flow.ask(request);
    }
    void askWith(const KeyboardAsk& request)
    {
        std::lock_guard<std::mutex> locker(lock);
        flow.ask(request);
    }
    void dismiss(const char* why)
    {
        std::lock_guard<std::mutex> locker(lock);
        flow.dismiss(why);
    }
    // What a tap or A on a field that kept focus does.
    Reopen again(const std::string& text = "hello")
    {
        KeyboardAsk request;
        request.text = text;
        std::lock_guard<std::mutex> locker(lock);
        return flow.askAgain(request);
    }
    // The keyboard closes as the user answers it: the back arrow or OK, the answer taken and the fade
    // finished.
    void closeAndSettle(bool ok, std::string& text)
    {
        if (ok)
            keyboard.ok = true;
        else
            keyboard.cancel = true;
        frames(1);
        keyboard.ok = keyboard.cancel = false;
        CHECK(answer(text) == (ok ? Answer::Ok : Answer::Cancel));
        frames(12);
        CHECK(!busy());
    }
    bool feed(uint32_t hold = 0, bool touched = false)
    {
        return feedAt(hold, touched, keyboard.appX, keyboard.appY) == KeyboardFlow::Owner::Keyboard;
    }
    // A sample with its touch at x, y, and the keyboard's copy as Screen makes it: no reserved
    // buttons, and no finger while the touch is the app's.
    KeyboardFlow::Owner feedAt(uint32_t hold, bool touched, int x, int y)
    {
        keyboard.appHold = hold;
        keyboard.appTouched = touched;
        keyboard.appX = x;
        keyboard.appY = y;
        std::lock_guard<std::mutex> locker(lock);
        auto owner = flow.fed(touched, x, y, hold, now);
        keyboard.keyHold = flow.keyboardButtons(hold);
        keyboard.keyTouched = touched && flow.split().owner() != TouchSplit::Owner::App;
        return owner;
    }
    // Frames that left swkbd showing, which Screen then draws, with no calc in them.
    int drawnUnrun { 0 };
    void frame()
    {
        now += 16;
        int calcs = keyboard.calcs;
        flow.frame(now, keyboard, lock);
        if (keyboard.st != Hidden && keyboard.calcs == calcs)
            ++drawnUnrun;
        for (auto& line : flow.takeLines())
            lines.push_back(line);
    }
    // n frames, the app feeding its latest sample before each unless starving.
    void frames(int n, bool feeding = true)
    {
        for (int i = 0; i < n; ++i) {
            if (feeding)
                feed(keyboard.appHold, keyboard.appTouched);
            frame();
        }
    }
    bool busy()
    {
        std::lock_guard<std::mutex> locker(lock);
        return flow.busy();
    }
    Answer answer(std::string& text)
    {
        std::lock_guard<std::mutex> locker(lock);
        return flow.answer(text);
    }
    bool typed(std::string& text)
    {
        std::lock_guard<std::mutex> locker(lock);
        return flow.typed(text);
    }
    void paste(const std::string& text)
    {
        std::lock_guard<std::mutex> locker(lock);
        flow.paste(text);
    }
    void selectAll()
    {
        std::lock_guard<std::mutex> locker(lock);
        flow.selectAll();
    }
    bool keysUp(bool& selected)
    {
        std::lock_guard<std::mutex> locker(lock);
        selected = flow.keysSelected();
        return flow.keysUp();
    }
    int logged(const std::string& part) const
    {
        int count = 0;
        for (auto& line : lines)
            count += line.find(part) != std::string::npos;
        return count;
    }
};

static void okCycle()
{
    Rig rig;
    rig.ask("hi");
    CHECK(rig.busy());
    rig.frames(5);
    CHECK(rig.keyboard.st == Visible);
    CHECK(rig.keyboard.lastAsk.text == "hi");
    CHECK(rig.logged("keyboard: appear -> true state 1") == 1);
    rig.keyboard.typed = "hi there";
    rig.keyboard.ok = true;
    rig.frames(1);
    std::string text;
    CHECK(rig.answer(text) == Answer::Ok);
    CHECK(text == "hi there");
    CHECK(rig.answer(text) == Answer::None);
    CHECK(rig.logged("keyboard: closed ok, ") == 1);
    // It keeps the GamePad while it fades.
    CHECK(rig.busy());
    rig.frames(5);
    CHECK(!rig.busy());
    CHECK(rig.keyboard.st == Hidden);
}

static void appearFails()
{
    Rig rig;
    rig.keyboard.appearReturns = false;
    rig.keyboard.appearShows = false;
    rig.ask();
    rig.frames(1);
    std::string text;
    CHECK(rig.answer(text) == Answer::Cancel);
    CHECK(!rig.busy());
    CHECK(rig.logged("keyboard: appear -> false state 0") == 1);
    CHECK(rig.logged("keyboard: closed failed") == 1);
}

// swkbd said yes and showed nothing.
static void appearStaysHidden()
{
    Rig rig;
    rig.keyboard.appearShows = false;
    rig.ask();
    rig.frames(10);
    std::string text;
    CHECK(rig.answer(text) == Answer::None);
    CHECK(rig.busy());
    rig.frames(60);
    CHECK(rig.answer(text) == Answer::Cancel);
    CHECK(rig.logged("keyboard: closed hidden, 1.0 s") == 1);
    rig.frames(1);
    CHECK(!rig.busy());
}

// swkbd said no and showed anyway: the app gets Cancel and the keyboard is sent away once its
// fade-in ends.
static void appearFailsButShows()
{
    Rig rig;
    rig.keyboard.appearReturns = false;
    rig.ask();
    rig.frames(1);
    std::string text;
    CHECK(rig.answer(text) == Answer::Cancel);
    CHECK(rig.logged("fading in with nothing up") == 1);
    CHECK(rig.keyboard.disappears == 0);
    rig.frames(10);
    CHECK(rig.keyboard.disappears == 1);
    CHECK(rig.keyboard.disappearsFadingIn == 0);
    CHECK(rig.keyboard.st == Hidden);
    CHECK(!rig.busy());
}

static void blurBeforeAppear()
{
    Rig rig;
    rig.ask();
    rig.dismiss("blur");
    CHECK(!rig.busy());
    rig.frames(3);
    CHECK(rig.keyboard.appears == 0);
    std::string text;
    CHECK(rig.answer(text) == Answer::None);
    CHECK(rig.logged("keyboard: closed blur before it came up") == 1);
}

// A blur and a new focus between two frames: the hide is for the first, the second comes up.
static void hideThenAsk()
{
    Rig rig;
    rig.ask("one");
    rig.frames(5);
    rig.dismiss("blur");
    rig.ask("two");
    rig.frames(12);
    CHECK(rig.logged("keyboard: closed blur, ") == 1);
    CHECK(rig.keyboard.appears == 2);
    CHECK(rig.keyboard.appearsWhileShowing == 0);
    CHECK(rig.keyboard.lastAsk.text == "two");
    CHECK(rig.keyboard.st == Visible);
    rig.keyboard.ok = true;
    rig.frames(1);
    std::string text;
    CHECK(rig.answer(text) == Answer::Ok);
    CHECK(text == "two");
}

// A hide and a new ask between two frames: the new one comes up once and stays up.
static void hideThenAskBeforeAppear()
{
    Rig rig;
    rig.ask("one");
    rig.dismiss("blur");
    rig.ask("two");
    rig.frames(5);
    CHECK(rig.keyboard.appears == 1);
    CHECK(rig.keyboard.lastAsk.text == "two");
    CHECK(rig.keyboard.st == Visible);
    CHECK(rig.keyboard.disappears == 0);
}

static void twoAsksInARow()
{
    Rig rig;
    rig.ask("one");
    rig.frames(5);
    rig.ask("two");
    rig.frames(1);
    CHECK(rig.logged("keyboard: closed for the next one") == 1);
    CHECK(rig.busy());
    rig.frames(10);
    CHECK(rig.keyboard.appears == 2);
    CHECK(rig.keyboard.appearsWhileShowing == 0);
    rig.keyboard.cancel = true;
    rig.frames(1);
    std::string text;
    CHECK(rig.answer(text) == Answer::Cancel);
    CHECK(rig.answer(text) == Answer::None);
}

// OK was pressed and the app asked again before it took the answer: that answer is no one's.
static void oldAnswerDropped()
{
    Rig rig;
    rig.ask("one");
    rig.frames(5);
    rig.keyboard.ok = true;
    rig.frames(1);
    rig.ask("two");
    std::string text;
    CHECK(rig.answer(text) == Answer::None);
    rig.frames(10);
    CHECK(rig.keyboard.lastAsk.text == "two");
    CHECK(rig.keyboard.appearsWhileShowing == 0);
}

static void dismissDropsAnswer()
{
    Rig rig;
    rig.ask();
    rig.frames(5);
    rig.keyboard.ok = true;
    rig.frames(1);
    rig.dismiss("blur");
    std::string text;
    CHECK(rig.answer(text) == Answer::None);
}

// A new ask while the last keyboard fades waits for it to be gone.
static void askWhileFading()
{
    Rig rig;
    rig.keyboard.fadeCalcs = 10;
    rig.ask("one");
    rig.frames(12);
    rig.keyboard.ok = true;
    rig.frames(1);
    std::string text;
    CHECK(rig.answer(text) == Answer::Ok);
    rig.ask("two");
    rig.frames(3);
    CHECK(rig.keyboard.appears == 1);
    rig.frames(10);
    CHECK(rig.keyboard.appears == 2);
    CHECK(rig.keyboard.appearsWhileShowing == 0);
}

// One that never finishes going: the next ask gets Cancel after two seconds, and the app gets the
// GamePad back.
static void stuckFading()
{
    Rig rig;
    rig.ask("one");
    rig.frames(5);
    rig.keyboard.fadeOutSticks = true;
    rig.keyboard.ok = true;
    rig.frames(1);
    std::string text;
    CHECK(rig.answer(text) == Answer::Ok);
    rig.ask("two");
    rig.frames(100);
    CHECK(rig.busy());
    rig.frames(40);
    CHECK(rig.answer(text) == Answer::Cancel);
    CHECK(rig.logged("still isn't gone") == 1);
    CHECK(rig.logged("the GamePad goes back") == 1);
    CHECK(!rig.busy());
    CHECK(rig.keyboard.appears == 1);
    // Nothing sends it away again every frame while it hangs there.
    int disappears = rig.keyboard.disappears;
    rig.frames(200);
    CHECK(rig.keyboard.disappears == disappears);
}

// An ask closed while it waits for the last keyboard to go leaves no wait behind, so the next ask
// gets its own 2 s.
static void waitNotCarried()
{
    Rig rig;
    rig.ask("one");
    rig.frames(5);
    rig.keyboard.fadeOutSticks = true;
    rig.keyboard.ok = true;
    rig.frames(1);
    std::string text;
    CHECK(rig.answer(text) == Answer::Ok);
    rig.ask("two");
    rig.frames(10);
    rig.dismiss("blur");
    rig.frames(200);
    rig.ask("three");
    rig.frames(10);
    CHECK(rig.answer(text) == Answer::None);
    CHECK(rig.logged("still isn't gone") == 0);
    rig.frames(130);
    CHECK(rig.answer(text) == Answer::Cancel);
    CHECK(rig.logged("still isn't gone") == 1);
}

// A keyboard that showed and then went hidden with no answer, as swkbd might after HOME, is
// answered Cancel instead of keeping the GamePad.
static void hiddenAfterShowing()
{
    Rig rig;
    rig.ask();
    rig.frames(5);
    CHECK(rig.keyboard.st == Visible);
    rig.keyboard.st = Hidden;
    rig.frames(30);
    CHECK(rig.busy());
    rig.frames(40);
    std::string text;
    CHECK(rig.answer(text) == Answer::Cancel);
    CHECK(rig.logged("keyboard: closed hidden") == 1);
    rig.frames(2);
    CHECK(!rig.busy());
}

// The app stops feeding with a finger down: logged once, the finger lifts, and the line when
// samples come back.
static void starved()
{
    Rig rig;
    rig.ask();
    rig.frames(5);
    rig.feed(0, true);
    rig.frames(3, false);
    CHECK(rig.keyboard.calcTouched.back());
    rig.frames(60, false);
    CHECK(rig.logged("keyboard: nothing fed for 0.1 s") == 1);
    CHECK(!rig.keyboard.calcTouched.back());
    CHECK(rig.keyboard.reads == 0);
    rig.frames(2);
    CHECK(rig.logged("keyboard: fed again after") == 1);
    rig.frames(60, false);
    CHECK(rig.logged("keyboard: nothing fed for") == 2);
}

// A button held when the app stops feeding is let go, so the keyboard doesn't repeat it.
static void starvedWithButtonHeld()
{
    Rig rig;
    rig.ask();
    rig.frames(5);
    constexpr uint32_t left = 0x0800;
    rig.feed(left);
    rig.frames(3, false);
    CHECK(rig.keyboard.calcHold.back() == left);
    rig.frames(60, false);
    CHECK(rig.logged("keyboard: nothing fed for 0.1 s") == 1);
    CHECK(rig.keyboard.calcHold.back() == 0);
    // Fed again with it still held, it's held again.
    rig.frames(2);
    CHECK(rig.keyboard.calcHold.back() == left);
}

// With own reads on, a starved keyboard runs on what the frames read, B in it included.
static void ownReads()
{
    Rig rig;
    rig.flow.setOwnReads(true);
    rig.ask();
    rig.frames(5);
    rig.frames(10, false);
    CHECK(rig.logged("the frames read the GamePad") == 1);
    rig.keyboard.vpad.push_back({ 0, true });
    rig.keyboard.vpad.push_back({ 0, true });
    rig.frames(2, false);
    CHECK(rig.keyboard.calcTouched.back());
    rig.frames(60, false);
    CHECK(rig.logged("read by the frames") >= 1);
    rig.keyboard.vpad.push_back({ B, false });
    rig.frames(1, false);
    CHECK(rig.keyboard.calcHold.back() == B);
    CHECK(rig.keyboard.typed == "hell");
    std::string text;
    CHECK(rig.answer(text) == Answer::None);
    CHECK(rig.busy());
}

// B is backspace: it takes a character off, the keyboard stays up, and the sample is the
// keyboard's, not the app's.
static void bIsBackspace()
{
    Rig rig;
    rig.ask("abc");
    rig.frames(5);
    CHECK(rig.feed(B));
    rig.frame();
    std::string text;
    CHECK(rig.answer(text) == Answer::None);
    CHECK(rig.keyboard.st == Visible);
    CHECK(rig.keyboard.typed == "ab");
    CHECK(rig.logged("keyboard: closed") == 0);
    CHECK(rig.feed(0));
    rig.frame();
    // B held from before the keyboard came up doesn't close it either.
    Rig held;
    held.feed(B);
    held.ask();
    held.frames(10);
    CHECK(held.answer(text) == Answer::None);
    CHECK(held.keyboard.st == Visible);
}

// Every button goes to the keyboard while it's up, coming up or going, and none to the app.
static void buttonsAreTheKeyboards()
{
    constexpr uint32_t everything = 0xffffffffu;
    Rig rig;
    rig.ask("abc");
    CHECK(rig.feed(B));
    CHECK(rig.keyboard.keyHold == B);
    rig.frames(5);
    CHECK(rig.feed(everything));
    CHECK(rig.keyboard.keyHold == everything);
    std::string text;
    rig.keyboard.cancel = true;
    rig.frames(1);
    rig.keyboard.cancel = false;
    CHECK(rig.answer(text) == Answer::Cancel);
    // Still going: the GamePad stays the keyboard's until it's gone.
    CHECK(rig.busy());
    CHECK(rig.feed(B));
    rig.frames(12);
    CHECK(!rig.busy());
    CHECK(!rig.feed(B));
}

// The back arrow, Enter and Send each close it with nothing held over: the flow keeps no button of
// its own, so the next keyboard runs on what the app feeds and nothing else.
static void closesLeaveNoButtons()
{
    for (int how = 0; how < 3; ++how) {
        Rig rig;
        rig.keyboard.enterInBuffer = true;
        rig.ask("go", false, how != 0);
        rig.frames(5);
        if (how == 0)
            rig.keyboard.cancel = true;
        else if (how == 1)
            rig.keyboard.typed += '\n';
        else
            rig.keyboard.ok = true;
        rig.frame();
        rig.keyboard.ok = rig.keyboard.cancel = false;
        std::string text;
        CHECK(rig.answer(text) == (how == 0 ? Answer::Cancel : Answer::Ok));
        // B goes down as it fades and is held past the end: the keyboard's while it goes.
        CHECK(rig.feed(B));
        rig.frames(12);
        CHECK(!rig.busy());
        CHECK(rig.logged("keyboard: closed ") == 1);
        CHECK(!rig.feed(0));
        CHECK(rig.flow.reservedButtons() == 0);
        // The next keyboard starts with nothing held and isn't answered by the last one's buttons.
        rig.ask("next");
        rig.frames(5);
        CHECK(rig.keyboard.calcHold.back() == 0);
        CHECK(rig.answer(text) == Answer::None);
        CHECK(rig.keyboard.typed == "next");
    }
}

static void secondLines()
{
    Rig rig;
    rig.ask();
    rig.frames(5);
    rig.feed(0, true);
    rig.frames(150);
    CHECK(rig.logged("keyboard: up 1 s, ") == 1);
    CHECK(rig.logged("keyboard: up 2 s, ") == 1);
    CHECK(rig.logged("with a touch, state 2") == 2);
    // Four untouched samples after the one the Appear took, then the finger.
    CHECK(rig.logged("keyboard: up 1 s, 64 samples fed, 60 with a touch") == 1);
}

static void liveTyping()
{
    Rig rig;
    rig.ask("", true);
    rig.frames(10);
    std::string text;
    CHECK(!rig.typed(text));
    rig.keyboard.typed = "h";
    rig.frames(7);
    CHECK(rig.typed(text));
    CHECK(text == "h");
    CHECK(!rig.typed(text));
    rig.keyboard.typed = "hel";
    rig.frames(7);
    CHECK(rig.typed(text));
    CHECK(text == "hel");
    // Typed and decided in the same frame: the answer has it, typed doesn't.
    rig.keyboard.typed = "help";
    rig.keyboard.ok = true;
    rig.frames(7);
    CHECK(!rig.typed(text));
    CHECK(rig.answer(text) == Answer::Ok);
    CHECK(text == "help");
}

static void notLive()
{
    Rig rig;
    rig.ask("");
    rig.frames(10);
    rig.keyboard.typed = "hel";
    rig.frames(10);
    std::string text;
    CHECK(!rig.typed(text));
}

static void liveDismissed()
{
    Rig rig;
    rig.ask("", true);
    rig.frames(10);
    rig.keyboard.typed = "hel";
    rig.frames(7);
    rig.dismiss("blur");
    std::string text;
    CHECK(!rig.typed(text));
    rig.keyboard.typed = "hello";
    rig.frames(10);
    CHECK(!rig.typed(text));
}

static void keysOnly()
{
    Rig rig;
    rig.ask("go", true, true);
    rig.frames(5);
    CHECK(rig.keyboard.keys);
    CHECK(rig.keyboard.st == Visible);
    CHECK(rig.keyboard.appears == 0);
    CHECK(rig.logged("keyboard: keys -> true state 1") == 1);
    CHECK(rig.logged("keyboard: appear ->") == 0);
    rig.keyboard.typed = "goo";
    rig.frames(7);
    std::string text;
    CHECK(rig.typed(text));
    CHECK(text == "goo");
    rig.keyboard.ok = true;
    rig.frames(1);
    CHECK(rig.answer(text) == Answer::Ok);
    CHECK(text == "goo");
    rig.frames(5);
    CHECK(!rig.busy());
}

static void keysOnlyB()
{
    Rig rig;
    rig.ask("go", true, true);
    rig.frames(5);
    rig.keyboard.appHold = B;
    rig.frames(1);
    std::string text;
    CHECK(rig.answer(text) == Answer::None);
    CHECK(rig.keyboard.typed == "g");
    CHECK(rig.busy());
}

// Multi-byte text counts in UTF-16 units: more bytes than the buffer holds, fewer units.
static void keysTextCountsUnits()
{
    Rig rig;
    std::string text;
    for (size_t i = 0; i < SwkbdKeys::kMaxUnits / 3 + 1; ++i)
        text += "\xe4\xb8\xad";
    CHECK(text.size() > static_cast<size_t>(SwkbdKeys::kMaxUnits));
    CHECK(SwkbdKeys::utf16Units(text) <= static_cast<size_t>(SwkbdKeys::kMaxUnits));
    CHECK(SwkbdKeys::utf16Units("a\xf0\x9f\x98\x80\xe2\x82\xac") == 4);
    rig.ask(text, true, true);
    rig.frames(5);
    CHECK(rig.keyboard.keyAppears == 1);
    CHECK(rig.keyboard.appears == 0);
}

// Text past what the keys' buffer holds: the input form for that ask only, the keys for the next.
static void keysTextTooLong()
{
    Rig rig;
    rig.ask(std::string(SwkbdKeys::kMaxUnits + 1, 'a'), true, true);
    rig.frames(5);
    CHECK(rig.keyboard.keyAppears == 0);
    CHECK(rig.keyboard.appears == 1);
    CHECK(rig.logged("keyboard: 65536 UTF-16 units of text is more than the keys alone hold, the input form this time") == 1);
    CHECK(rig.logged("keyboard: the keys alone were refused") == 0);
    rig.keyboard.ok = true;
    rig.frames(1);
    std::string text;
    CHECK(rig.answer(text) == Answer::Ok);
    rig.frames(5);
    rig.keyboard.ok = false;
    rig.ask("go", true, true);
    rig.frames(5);
    CHECK(rig.keyboard.keyAppears == 1);
    CHECK(rig.keyboard.keys);
}

// swkbd said no to the keys alone: the input form right away, and from then on.
static void keysRefused()
{
    Rig rig;
    rig.keyboard.keysReturn = false;
    rig.keyboard.keysShow = false;
    rig.ask("go", true, true);
    rig.frames(5);
    CHECK(rig.keyboard.keyAppears == 1);
    CHECK(rig.keyboard.appears == 1);
    CHECK(!rig.keyboard.keys);
    CHECK(rig.keyboard.st == Visible);
    CHECK(rig.logged("keyboard: keys -> false state 0") == 1);
    CHECK(rig.logged("keyboard: the keys alone were refused, the input form from now on") == 1);
    CHECK(rig.logged("keyboard: appear -> true state 1") == 1);
    rig.keyboard.typed = "gone";
    rig.keyboard.ok = true;
    rig.frames(1);
    std::string text;
    CHECK(rig.answer(text) == Answer::Ok);
    CHECK(text == "gone");
    rig.frames(5);
    rig.keyboard.ok = false;
    rig.ask("again", true, true);
    rig.frames(5);
    CHECK(rig.keyboard.keyAppears == 1);
    CHECK(rig.keyboard.appears == 2);
}

// swkbd took the keys alone and never showed them: the input form after a second, no answer
// in between.
static void keysNeverShow()
{
    Rig rig;
    rig.keyboard.keysShow = false;
    rig.ask("go", true, true);
    rig.frames(70);
    CHECK(rig.keyboard.keyAppears == 1);
    CHECK(rig.keyboard.appears == 1);
    CHECK(rig.keyboard.st == Visible);
    CHECK(rig.logged("keyboard: the keys alone never showed in 1.0 s, the input form from now on") == 1);
    CHECK(rig.logged("keyboard: closed") == 0);
    std::string text;
    CHECK(rig.answer(text) == Answer::None);
    CHECK(rig.busy());
    rig.keyboard.ok = true;
    rig.frames(1);
    CHECK(rig.answer(text) == Answer::Ok);
    rig.frames(5);
    rig.keyboard.ok = false;
    rig.ask("again", true, true);
    rig.frames(5);
    CHECK(rig.keyboard.keyAppears == 1);
    CHECK(rig.keyboard.appears == 2);
}

// Neither comes up: Cancel, as for an input form that fails.
static void keysAndFormFail()
{
    Rig rig;
    rig.keyboard.keysReturn = rig.keyboard.keysShow = false;
    rig.keyboard.appearReturns = rig.keyboard.appearShows = false;
    rig.ask("go", true, true);
    rig.frames(1);
    std::string text;
    CHECK(rig.answer(text) == Answer::Cancel);
    CHECK(rig.logged("keyboard: closed failed") == 1);
    CHECK(!rig.busy());
}

// The input form never shows after the keys didn't: Cancel, as for any keyboard that shows nothing.
static void keysThenFormHidden()
{
    Rig rig;
    rig.keyboard.keysShow = false;
    rig.keyboard.appearShows = false;
    rig.ask("go", true, true);
    rig.frames(140);
    std::string text;
    CHECK(rig.answer(text) == Answer::Cancel);
    CHECK(rig.logged("keyboard: closed hidden") == 1);
    CHECK(rig.keyboard.appears == 1);
}

// The receiver arg as the six words swkbd reads.
static void keysArg()
{
    CHECK(SwkbdKeys::bufferUnits(100, 5) == 101);
    CHECK(SwkbdKeys::bufferUnits(0, 5) == SwkbdKeys::kNoLimitUnits + 1);
    CHECK(SwkbdKeys::bufferUnits(-1, 0) == SwkbdKeys::kNoLimitUnits + 1);
    CHECK(SwkbdKeys::bufferUnits(4, 9) == 10);
    CHECK(SwkbdKeys::bufferUnits(SwkbdKeys::kMaxUnits, 0) == SwkbdKeys::kMaxUnits + 1);
    CHECK(SwkbdKeys::bufferUnits(1000000000, 0) == SwkbdKeys::kMaxUnits + 1);
    CHECK(SwkbdKeys::bufferUnits(2147483647, 0) == SwkbdKeys::kMaxUnits + 1);
    CHECK(SwkbdKeys::bufferUnits(0, 100000) == SwkbdKeys::kMaxUnits + 1);
    CHECK(SwkbdKeys::fits(SwkbdKeys::kMaxUnits));
    CHECK(!SwkbdKeys::fits(SwkbdKeys::kMaxUnits + 1));

    auto arg = SwkbdKeys::receiverArg(0x10203040, 0x50607080, 101, 100, 5);
    uint32_t words[6];
    static_assert(sizeof(words) == sizeof(arg), "six words");
    std::memcpy(words, &arg, sizeof(words));
    CHECK(words[0] == 0x10203040);
    CHECK(words[1] == 0x50607080);
    CHECK(words[2] == 101);
    CHECK(static_cast<int32_t>(words[3]) == 100);
    CHECK(words[4] == 5);
    CHECK(static_cast<int32_t>(words[5]) == -1);

    auto unlimited = SwkbdKeys::receiverArg(1, 2, 1025, 0, 0);
    CHECK(unlimited.charLimit == -1);
    CHECK(unlimited.cursor == 0);

    // A limit past the capped buffer is the buffer's text room; one inside it is the field's.
    int capped = SwkbdKeys::bufferUnits(1000000000, 0);
    CHECK(SwkbdKeys::receiverArg(1, 2, capped, 1000000000, 0).charLimit == SwkbdKeys::kMaxUnits);
    CHECK(SwkbdKeys::receiverArg(1, 2, 10, 4, 9).charLimit == 4);

    // The defaults are wut's ReceiverArg's.
    SwkbdKeys::ReceiverArg blank;
    std::memcpy(words, &blank, sizeof(words));
    CHECK(words[0] == 0 && words[1] == 0 && words[2] == 0 && words[4] == 0);
    CHECK(static_cast<int32_t>(words[3]) == -1 && static_cast<int32_t>(words[5]) == -1);
}

// Slot 1's and 2's function words where swkbd looks for them.
static void keysVtable()
{
    SwkbdKeys::Vtable table;
    table.dirty.fn = 0x02001000;
    table.cursor.fn = 0x02002000;
    unsigned char bytes[sizeof(table)];
    std::memcpy(bytes, &table, sizeof(table));
    uint32_t at0C, at14, at04;
    std::memcpy(&at0C, bytes + 0x0C, 4);
    std::memcpy(&at14, bytes + 0x14, 4);
    std::memcpy(&at04, bytes + 0x04, 4);
    CHECK(at0C == 0x02001000);
    CHECK(at14 == 0x02002000);
    CHECK(at04 == 0);
    CHECK(table.dirty.delta == 0 && table.cursor.delta == 0);

    SwkbdKeys::Receiver receiver;
    SwkbdKeys::noteDirty(receiver, { 3, 7 });
    SwkbdKeys::noteDirty(receiver, { 0, 2 });
    SwkbdKeys::noteMove(receiver);
    CHECK(receiver.dirties == 2);
    CHECK(receiver.lastFrom == 0 && receiver.lastTo == 2);
    CHECK(receiver.moves == 1);
}

// What's typed, read back from the buffer.
static void keysRead()
{
    char16_t buffer[8] = { u'h', u'i', 0, u'x', u'x', 0, 0, 0 };
    auto typed = SwkbdKeys::read(buffer, 8);
    CHECK(typed.text == u"hi");
    CHECK(!typed.enter);

    char16_t entered[8] = { u'g', u'o', u'\n', 0 };
    typed = SwkbdKeys::read(entered, 8);
    CHECK(typed.text == u"go");
    CHECK(typed.enter);

    char16_t inside[8] = { u'a', u'\n', u'b', 0 };
    typed = SwkbdKeys::read(inside, 8);
    CHECK(typed.text == u"a\nb");
    CHECK(!typed.enter);

    // No NUL: stops at the end of the buffer.
    char16_t full[3] = { u'a', u'b', u'c' };
    typed = SwkbdKeys::read(full, 3);
    CHECK(typed.text == u"abc");

    CHECK(SwkbdKeys::read(nullptr, 8).text.empty());
    CHECK(SwkbdKeys::read(buffer, 0).text.empty());
}

// Paste and select all on the keys alone: at the end, over a selection, cut to the limit, and
// dropped while the keys aren't showing.
static void keysPaste()
{
    Rig rig;
    bool selected = true;
    rig.paste("early");
    rig.frames(1);
    CHECK(!rig.keysUp(selected));
    CHECK(rig.keyboard.pastes == 0);
    CHECK(rig.logged("keyboard: paste with no keys up, dropped") == 1);
    rig.ask("go", true, true);
    rig.frames(5);
    CHECK(rig.keysUp(selected));
    CHECK(!selected);
    rig.paste(" home");
    rig.frames(1);
    CHECK(rig.keyboard.typed == "go home");
    CHECK(rig.logged("keyboard: pasted 5 units of 5 characters at the end") == 1);
    rig.frames(7);
    std::string text;
    CHECK(rig.typed(text));
    CHECK(text == "go home");

    rig.selectAll();
    rig.frames(1);
    CHECK(rig.keysUp(selected));
    CHECK(selected);
    CHECK(rig.logged("keyboard: 7 units selected") == 1);
    rig.paste("away");
    rig.frames(1);
    CHECK(rig.keyboard.typed == "away");
    CHECK(rig.keysUp(selected));
    CHECK(!selected);
    CHECK(rig.logged("over the selection") == 1);

    // Typing ends a selection.
    rig.selectAll();
    rig.frames(1);
    CHECK(rig.keysUp(selected) && selected);
    rig.keyboard.typed = "awa";
    rig.frames(1);
    CHECK(rig.keysUp(selected) && !selected);
    CHECK(rig.logged("keyboard: the selection ended, the text changed") == 1);

    rig.paste("0123456789abcdefgh");
    rig.frames(1);
    CHECK(rig.keyboard.typed.size() == 16);
    CHECK(rig.logged("keyboard: pasted 13 units of 18 characters at the end") == 1);

    rig.keyboard.ok = true;
    rig.frames(1);
    CHECK(!rig.keysUp(selected));
    rig.selectAll();
    rig.frames(1);
    CHECK(rig.keyboard.selects == 2);
    CHECK(rig.logged("keyboard: select with no keys up, dropped") == 1);
}

// The input form is never the keys alone, so nothing is pasted into it.
static void formNoPaste()
{
    Rig rig;
    bool selected = false;
    rig.ask("go", true, false);
    rig.frames(5);
    CHECK(!rig.keysUp(selected));
    rig.paste("x");
    rig.frames(1);
    CHECK(rig.keyboard.pastes == 0);
    CHECK(rig.keyboard.typed == "go");
}

static void keysPasteBuffer()
{
    char16_t buffer[6] = { u'a', u'b', 0, 0, 0, 0 };
    CHECK(SwkbdKeys::length(buffer, 6) == 2);
    CHECK(SwkbdKeys::paste(buffer, 6, -1, u"cdefg", false) == 3);
    CHECK(std::u16string(buffer) == u"abcde");
    CHECK(SwkbdKeys::paste(buffer, 6, 3, u"xyz", true) == 3);
    CHECK(std::u16string(buffer) == u"xyz");
    CHECK(SwkbdKeys::paste(buffer, 6, 3, u"q", false) == 0);
    CHECK(std::u16string(buffer) == u"xyz");
    // Half a surrogate pair doesn't go in.
    char16_t pair[4] = { u'a', 0, 0, 0 };
    CHECK(SwkbdKeys::paste(pair, 4, -1, u"b\U0001F600", false) == 1);
    CHECK(std::u16string(pair) == u"ab");
    CHECK(SwkbdKeys::paste(nullptr, 4, -1, u"b", false) == 0);
}

// A buffer the way the keys alone make one: units of it, the text copied in, the rest NUL.
static std::vector<char16_t> keysBuffer(int maxLength, const std::u16string& text)
{
    std::vector<char16_t> buffer(SwkbdKeys::bufferUnits(maxLength, text.size()), 0);
    std::copy(text.begin(), text.end(), buffer.begin());
    return buffer;
}

static bool selects(const std::vector<char16_t>& buffer, int from, int cursor)
{
    SwkbdKeys::Selection all;
    bool ok = SwkbdKeys::selectAll(buffer.data(), static_cast<int>(buffer.size()), all);
    return ok && all.from == from && all.cursor == cursor;
}

// What Copy selects: the whole text, never more than the text has, never inside a pair.
static void keysSelection()
{
    SwkbdKeys::Selection all { 5, 5 };

    // An empty field has nothing to select, and the selection comes back as none.
    auto empty = keysBuffer(2048, u"");
    CHECK(!SwkbdKeys::selectAll(empty.data(), static_cast<int>(empty.size()), all));
    CHECK(all.from == -1 && all.cursor == 0);

    CHECK(selects(keysBuffer(2048, u"a"), 0, 1));
    CHECK(selects(keysBuffer(2048, u"ab"), 0, 2));

    // The console log: a field opened with one character, one typed after it, 2049 units of
    // buffer, two units selected.
    auto logged = keysBuffer(2048, u"x");
    CHECK(logged.size() == 2049);
    logged[1] = u'y';
    CHECK(SwkbdKeys::length(logged.data(), static_cast<int>(logged.size())) == 2);
    CHECK(selects(logged, 0, 2));
    CHECK(SwkbdKeys::selectionValid(logged.data(), static_cast<int>(logged.size()), { 0, 2 }));
    // Three would be past the text, and so would a start after the cursor.
    CHECK(!SwkbdKeys::selectionValid(logged.data(), static_cast<int>(logged.size()), { 0, 3 }));
    CHECK(!SwkbdKeys::selectionValid(logged.data(), static_cast<int>(logged.size()), { 2, 1 }));
    CHECK(!SwkbdKeys::selectionValid(logged.data(), static_cast<int>(logged.size()), { -1, 3 }));
    CHECK(!SwkbdKeys::selectionValid(logged.data(), static_cast<int>(logged.size()), { 0, -1 }));
    CHECK(SwkbdKeys::selectionValid(logged.data(), static_cast<int>(logged.size()), { 1, 1 }));
    CHECK(SwkbdKeys::selectionValid(logged.data(), static_cast<int>(logged.size()), { -1, 2 }));

    // A surrogate pair counts two units, and neither end sits between its halves.
    auto pair = keysBuffer(2048, u"a\U0001F600");
    CHECK(SwkbdKeys::length(pair.data(), static_cast<int>(pair.size())) == 3);
    CHECK(selects(pair, 0, 3));
    CHECK(SwkbdKeys::selectionValid(pair.data(), static_cast<int>(pair.size()), { 0, 1 }));
    CHECK(!SwkbdKeys::selectionValid(pair.data(), static_cast<int>(pair.size()), { 0, 2 }));
    CHECK(!SwkbdKeys::selectionValid(pair.data(), static_cast<int>(pair.size()), { 2, 3 }));
    CHECK(SwkbdKeys::selectionValid(pair.data(), static_cast<int>(pair.size()), { 1, 3 }));

    // Text at the limit fills the buffer up to its NUL, and all of it selects.
    auto full = keysBuffer(4, u"abcd");
    CHECK(full.size() == 5);
    CHECK(selects(full, 0, 4));
    CHECK(SwkbdKeys::selectionValid(full.data(), 5, { 0, 4 }));
    CHECK(!SwkbdKeys::selectionValid(full.data(), 5, { 0, 5 }));
    // A buffer with no NUL has no text length to select over.
    char16_t unended[3] = { u'a', u'b', u'c' };
    CHECK(!SwkbdKeys::selectAll(unended, 3, all));
    CHECK(!SwkbdKeys::selectionValid(unended, 3, { 0, 3 }));
    CHECK(!SwkbdKeys::selectAll(nullptr, 3, all));
    CHECK(!SwkbdKeys::selectAll(unended, 0, all));
    CHECK(!SwkbdKeys::selectionValid(nullptr, 3, { 0, 0 }));

    // Copy right after typing: the text the keys wrote, then selected, and again the same.
    auto typed = keysBuffer(2048, u"");
    typed[0] = u'h';
    typed[1] = u'i';
    CHECK(selects(typed, 0, 2));
    CHECK(selects(typed, 0, 2));
    typed[2] = u'!';
    CHECK(selects(typed, 0, 3));

    // Paste over a selection puts the text in place of all of it, and the selection after
    // covers what went in, even when the limit cut it short.
    auto over = keysBuffer(6, u"abcdef");
    int units = static_cast<int>(over.size());
    CHECK(selects(over, 0, 6));
    CHECK(SwkbdKeys::paste(over.data(), units, 6, u"xy", true) == 2);
    CHECK(selects(over, 0, 2));
    CHECK(SwkbdKeys::paste(over.data(), units, 6, u"0123456789", true) == 6);
    CHECK(selects(over, 0, 6));
    // A paste with a pair across the limit leaves the pair out, and the selection ends before it.
    CHECK(SwkbdKeys::paste(over.data(), units, 3, u"ab\U0001F600", true) == 2);
    CHECK(selects(over, 0, 2));
    // The paste of nothing over a selection leaves no text, so nothing to select.
    CHECK(SwkbdKeys::paste(over.data(), units, 6, u"", true) == 0);
    CHECK(!selects(over, 0, 0));
}

// A field that already holds a newline, as Google's search box did after OK typed one. The keys'
// buffer ending in one reads as Enter, so without the cleaning the keyboard answered OK on its
// first frame and was sent away before it came up.
static void newlineInField()
{
    {
        Rig rig;
        rig.keyboard.enterInBuffer = true;
        rig.flow.setSanitize(false);
        rig.ask("\n", true, true);
        rig.frames(1);
        std::string text;
        CHECK(rig.answer(text) == Answer::Ok);
        CHECK(rig.keyboard.lastAsk.text == "\n");
    }
    Rig rig;
    rig.keyboard.enterInBuffer = true;
    rig.ask("\n", true, true);
    rig.frames(10);
    std::string text;
    CHECK(rig.answer(text) == Answer::None);
    CHECK(rig.keyboard.st == Visible);
    CHECK(rig.keyboard.lastAsk.text.empty());
    CHECK(rig.keyboard.disappears == 0);
    CHECK(rig.logged("keyboard: initial text had 1 control characters, removed") == 1);
    // The user types and OKs.
    rig.keyboard.typed = "cats";
    rig.keyboard.ok = true;
    rig.frames(1);
    CHECK(rig.answer(text) == Answer::Ok);
    CHECK(text == "cats");
}

// The same in the input form, and the other strings.
static void cleanedStrings()
{
    Rig rig;
    KeyboardAsk request;
    request.text = "line one\r\nline two\t\x01";
    request.hint = "Search\n";
    request.ok = "Go\x7f";
    request.maxLength = 12;
    rig.askWith(request);
    rig.frames(5);
    CHECK(rig.keyboard.lastAsk.text == "line one lin");
    CHECK(rig.keyboard.lastAsk.hint == "Search");
    CHECK(rig.keyboard.lastAsk.ok == "Go");
    CHECK(rig.logged("keyboard: initial text had 4 control characters, removed") == 1);
    CHECK(rig.logged("keyboard: initial text had 6 characters over the length 12, cut") == 1);
    CHECK(rig.logged("keyboard: hint and OK label had 2 control characters and 0 invalid sequences, cleaned") == 1);
}

static void invalidText()
{
    Rig rig;
    rig.ask(std::string("ok\xed\xa0\x80\xff", 6));
    rig.frames(5);
    CHECK(rig.keyboard.lastAsk.text.find('\xed') == std::string::npos);
    CHECK(rig.keyboard.lastAsk.text.find('\xff') == std::string::npos);
    CHECK(rig.logged("invalid sequences, replaced") == 1);
}

// Pressing OK with nothing typed leaves a multi-line field as it was, and typing changes it.
static void unchangedAnswer()
{
    Rig rig;
    rig.ask("first\nsecond\n\nthird");
    rig.frames(5);
    CHECK(rig.keyboard.lastAsk.text == "first second third");
    rig.keyboard.ok = true;
    rig.frames(1);
    std::string text;
    CHECK(rig.answer(text) == Answer::Ok);
    CHECK(text == "first\nsecond\n\nthird");
    rig.frames(5);

    rig.ask("first\nsecond");
    rig.frames(5);
    rig.keyboard.typed = "first second!";
    rig.keyboard.ok = true;
    rig.frames(1);
    CHECK(rig.answer(text) == Answer::Ok);
    CHECK(text == "first second!");
}

static void sanitizeOff()
{
    Rig rig;
    rig.flow.setSanitize(false);
    rig.ask("a\nb");
    rig.frames(5);
    CHECK(rig.keyboard.lastAsk.text == "a\nb");
    CHECK(rig.logged("control characters") == 0);
    rig.keyboard.ok = true;
    rig.frames(1);
    std::string text;
    CHECK(rig.answer(text) == Answer::Ok);
    CHECK(text == "a\nb");
}

// The first tap brings the keyboard up as a focus does. After it closes the field keeps focus, and
// a tap on it asks again with what the field holds now.
static void reopenAfterClose()
{
    Rig rig;
    rig.ask("one");
    rig.frames(5);
    CHECK(rig.keyboard.st == Visible);
    std::string text;
    rig.closeAndSettle(true, text);
    CHECK(rig.again("two") == Reopen::Asked);
    rig.frames(12);
    CHECK(rig.keyboard.appears == 2);
    CHECK(rig.keyboard.appearsWhileShowing == 0);
    CHECK(rig.keyboard.lastAsk.text == "two");
    CHECK(rig.keyboard.st == Visible);
    rig.keyboard.typed = "two three";
    rig.keyboard.ok = true;
    rig.frames(1);
    CHECK(rig.answer(text) == Answer::Ok);
    CHECK(text == "two three");
}

// The same after B, three times over, the way a user hunts through a screen.
static void reopenAfterCancel()
{
    Rig rig;
    rig.ask("");
    rig.frames(5);
    std::string text;
    for (int i = 0; i < 3; ++i) {
        rig.closeAndSettle(false, text);
        CHECK(rig.again() == Reopen::Asked);
        rig.frames(12);
        CHECK(rig.keyboard.st == Visible);
        CHECK(rig.keyboard.appears == i + 2);
    }
    CHECK(rig.keyboard.appearsWhileShowing == 0);
}

// A tap with a keyboard up, or on its way up, doesn't take it down and bring it back.
static void reopenWhileUp()
{
    Rig rig;
    rig.ask("one");
    CHECK(rig.again("x") == Reopen::Up);
    rig.frames(5);
    CHECK(rig.again("x") == Reopen::Up);
    rig.keyboard.typed = "typed";
    rig.frames(20);
    CHECK(rig.again("x") == Reopen::Up);
    CHECK(rig.keyboard.appears == 1);
    CHECK(rig.keyboard.disappears == 0);
    CHECK(rig.keyboard.lastAsk.text == "one");
    CHECK(rig.logged("for the next one") == 0);
    rig.keyboard.ok = true;
    rig.frames(1);
    std::string text;
    CHECK(rig.answer(text) == Answer::Ok);
    CHECK(text == "typed");
}

// Two taps before a frame run ask once.
static void reopenDoubleTap()
{
    Rig rig;
    rig.ask("one");
    rig.frames(5);
    std::string text;
    rig.closeAndSettle(false, text);
    CHECK(rig.again("a") == Reopen::Asked);
    CHECK(rig.again("b") == Reopen::Up);
    rig.frames(12);
    CHECK(rig.keyboard.appears == 2);
    CHECK(rig.keyboard.lastAsk.text == "a");
    // And two more once it's up, frames apart.
    CHECK(rig.again("c") == Reopen::Up);
    rig.frames(3);
    CHECK(rig.again("d") == Reopen::Up);
    CHECK(rig.keyboard.appears == 2);
}

// A tap while the last keyboard is still fading asks after it's gone, like any ask.
static void reopenWhileFading()
{
    Rig rig;
    rig.keyboard.fadeCalcs = 10;
    rig.ask("one");
    rig.frames(12);
    rig.keyboard.cancel = true;
    rig.frames(1);
    rig.keyboard.cancel = false;
    std::string text;
    CHECK(rig.answer(text) == Answer::Cancel);
    CHECK(rig.busy());
    CHECK(rig.again("two") == Reopen::Asked);
    rig.frames(3);
    CHECK(rig.keyboard.appears == 1);
    rig.frames(12);
    CHECK(rig.keyboard.appears == 2);
    CHECK(rig.keyboard.appearsWhileShowing == 0);
    rig.frames(12);
    CHECK(rig.keyboard.st == Visible);
}

// An answer the app hasn't taken yet isn't dropped by a tap.
static void reopenKeepsAnswer()
{
    Rig rig;
    rig.ask("one");
    rig.frames(5);
    rig.keyboard.typed = "kept";
    rig.keyboard.ok = true;
    rig.frames(1);
    CHECK(rig.again("two") == Reopen::Answer);
    std::string text;
    CHECK(rig.answer(text) == Answer::Ok);
    CHECK(text == "kept");
    rig.keyboard.ok = false;
    rig.frames(12);
    CHECK(rig.again("kept") == Reopen::Asked);
    rig.frames(12);
    CHECK(rig.keyboard.appears == 2);
}

// Focus moves to another field with the keyboard up: the app hides it, the new field's focus asks,
// and a tap on that one after it closes asks again. The focus ask isn't a reopen, so it takes the
// old keyboard down as before.
static void reopenAfterFocusMoves()
{
    Rig rig;
    rig.ask("first");
    rig.frames(5);
    rig.dismiss("blur");
    rig.ask("second");
    rig.frames(12);
    CHECK(rig.keyboard.lastAsk.text == "second");
    CHECK(rig.keyboard.st == Visible);
    std::string text;
    rig.closeAndSettle(false, text);
    CHECK(rig.again("second") == Reopen::Asked);
    rig.frames(12);
    CHECK(rig.keyboard.appears == 3);
    CHECK(rig.keyboard.appearsWhileShowing == 0);
}

// The field stops being focused with the keyboard up and is focused again: the hide comes first, so
// a tap after it asks even before the frames took the keyboard down.
static void reopenAfterBlur()
{
    Rig rig;
    rig.ask("one");
    rig.frames(5);
    rig.dismiss("blur");
    CHECK(rig.again("one") == Reopen::Asked);
    rig.frames(12);
    CHECK(rig.logged("keyboard: closed blur, ") == 1);
    CHECK(rig.keyboard.appears == 2);
    CHECK(rig.keyboard.st == Visible);
}

// A hide for a keyboard no frame brought up yet leaves nothing for a tap to be ignored for.
static void reopenAfterHideBeforeUp()
{
    Rig rig;
    rig.ask("one");
    rig.dismiss("blur");
    CHECK(rig.again("one") == Reopen::Asked);
    rig.frames(12);
    CHECK(rig.keyboard.appears == 1);
    CHECK(rig.keyboard.st == Visible);
}

// The keys alone with an edge at 230, and the buttons the app keeps.
static KeyboardAsk splitAsk(int top = 230, uint32_t reserved = 0)
{
    KeyboardAsk request;
    request.text = "hi";
    request.keysOnly = true;
    request.keysTop = top;
    request.reservedButtons = reserved;
    return request;
}

using Owner = KeyboardFlow::Owner;

static void splitOwners()
{
    Rig rig;
    rig.askWith(splitAsk());
    rig.frames(5);
    CHECK(rig.keyboard.st == Visible);
    CHECK(rig.logged("keyboard: touches that start above y=230 go to the app") == 1);
    // Above the keys: the app's, and swkbd runs on no finger.
    CHECK(rig.feedAt(0, true, 400, 100) == Owner::App);
    CHECK(!rig.keyboard.keyTouched);
    rig.frame();
    CHECK(!rig.keyboard.calcTouched.back());
    // The lift goes to the app too, then an empty sample is the keyboard's again.
    CHECK(rig.feedAt(0, false, 400, 100) == Owner::App);
    CHECK(rig.feedAt(0, false, 400, 100) == Owner::Keyboard);
    // On the keys: swkbd's, as today.
    CHECK(rig.feedAt(0, true, 400, 300) == Owner::Keyboard);
    CHECK(rig.keyboard.keyTouched);
    rig.frame();
    CHECK(rig.keyboard.calcTouched.back());
    CHECK(rig.feedAt(0, false, 400, 300) == Owner::Keyboard);
    // Just above the edge and on it.
    CHECK(rig.feedAt(0, true, 0, 229) == Owner::App);
    CHECK(rig.feedAt(0, false, 0, 229) == Owner::App);
    CHECK(rig.feedAt(0, true, 853, 230) == Owner::Keyboard);
    CHECK(rig.feedAt(0, false, 853, 230) == Owner::Keyboard);
    CHECK(rig.busy());
    rig.frames(30);
    CHECK(rig.logged("keyboard: nothing fed") == 0);
}

static void splitCrossing()
{
    Rig rig;
    rig.askWith(splitAsk());
    rig.frames(5);
    // Starts above and drags down across the keys: the app's to the lift.
    for (int y = 100; y <= 460; y += 40) {
        CHECK(rig.feedAt(0, true, 300, y) == Owner::App);
        CHECK(!rig.keyboard.keyTouched);
        rig.frame();
        CHECK(!rig.keyboard.calcTouched.back());
    }
    CHECK(rig.feedAt(0, false, 300, 460) == Owner::App);
    rig.frame();
    // Starts on the keys and drags up past the edge: swkbd's to the lift.
    for (int y = 460; y >= 0; y -= 40) {
        CHECK(rig.feedAt(0, true, 300, y) == Owner::Keyboard);
        CHECK(rig.keyboard.keyTouched);
        rig.frame();
        CHECK(rig.keyboard.calcTouched.back());
    }
    CHECK(rig.feedAt(0, false, 300, 0) == Owner::Keyboard);
    rig.frame();
    CHECK(!rig.keyboard.calcTouched.back());
    CHECK(rig.busy());
}

static void splitDuringOpen()
{
    Rig rig;
    rig.askWith(splitAsk());
    // A touch above that starts before the keys show is the keyboard's, as today, to its lift.
    CHECK(rig.feedAt(0, true, 400, 100) == Owner::Keyboard);
    rig.frame();
    for (int i = 0; i < 8; ++i) {
        CHECK(rig.feedAt(0, true, 400, 100) == Owner::Keyboard);
        rig.frame();
    }
    CHECK(rig.keyboard.st == Visible);
    CHECK(rig.feedAt(0, false, 400, 100) == Owner::Keyboard);
    rig.frame();
    // The next one is the app's.
    CHECK(rig.feedAt(0, true, 400, 100) == Owner::App);
    CHECK(rig.feedAt(0, false, 400, 100) == Owner::App);
}

static void splitDuringClose()
{
    Rig rig;
    rig.askWith(splitAsk());
    rig.frames(5);
    rig.keyboard.ok = true;
    rig.frames(1);
    rig.keyboard.ok = false;
    std::string text;
    CHECK(rig.answer(text) == Answer::Ok);
    CHECK(rig.busy());
    // The keys are going: a touch above is the keyboard's while it goes, then the app's, as today.
    CHECK(rig.feedAt(0, true, 400, 100) == Owner::Keyboard);
    rig.frame();
    int keyboard = 0;
    for (int i = 0; i < 12; ++i) {
        if (rig.feedAt(0, true, 400, 100) == Owner::Keyboard)
            ++keyboard;
        rig.frame();
    }
    CHECK(keyboard > 0 && keyboard < 12);
    CHECK(!rig.busy());
    CHECK(rig.feedAt(0, true, 400, 100) == Owner::App);
    CHECK(rig.feedAt(0, false, 400, 100) == Owner::App);
}

static void splitAppTouchOutlivesKeys()
{
    Rig rig;
    rig.askWith(splitAsk());
    rig.frames(5);
    CHECK(rig.feedAt(0, true, 400, 100) == Owner::App);
    rig.frame();
    // The keyboard closes under the finger, and a new ask comes while it's still down.
    rig.dismiss("test");
    for (int i = 0; i < 12; ++i) {
        CHECK(rig.feedAt(0, true, 400, 300) == Owner::App);
        rig.frame();
    }
    CHECK(!rig.busy());
    rig.askWith(splitAsk());
    for (int i = 0; i < 8; ++i) {
        CHECK(rig.feedAt(0, true, 400, 300) == Owner::App);
        CHECK(!rig.keyboard.keyTouched);
        rig.frame();
    }
    CHECK(rig.keyboard.st == Visible);
    CHECK(rig.feedAt(0, false, 400, 300) == Owner::App);
    CHECK(rig.feedAt(0, true, 400, 300) == Owner::Keyboard);
}

// The tight reader's 180 samples a second, three to a frame.
static void split180Hz()
{
    Rig rig;
    rig.askWith(splitAsk());
    rig.frames(5);
    size_t calcs = rig.keyboard.calcTouched.size();
    int app = 0, keys = 0;
    // A second of dragging from the top over the edge, then a second on the keys, three times.
    for (int round = 0; round < 3; ++round) {
        for (int i = 0; i < 180; ++i) {
            app += rig.feedAt(0, true, 200 + i, 10 + i * 2) == Owner::App;
            if (i % 3 == 2)
                rig.frame();
        }
        app += rig.feedAt(0, false, 380, 370) == Owner::App;
        for (int i = 0; i < 180; ++i) {
            keys += rig.feedAt(0, true, 600 - i, 470 - i) == Owner::Keyboard;
            if (i % 3 == 2)
                rig.frame();
        }
        keys += rig.feedAt(0, false, 420, 290) == Owner::Keyboard;
        rig.frame();
    }
    CHECK(app == 3 * 181);
    CHECK(keys == 3 * 181);
    // Each frame ran swkbd once, on a finger only during the touches on the keys.
    int touchedCalcs = 0;
    for (size_t i = calcs; i < rig.keyboard.calcTouched.size(); ++i)
        touchedCalcs += rig.keyboard.calcTouched[i];
    CHECK(rig.keyboard.calcTouched.size() - calcs == 3 * 121);
    CHECK(touchedCalcs == 3 * 60);
    CHECK(rig.logged("keyboard: nothing fed") == 0);
    CHECK(rig.busy());
}

static void splitOff()
{
    // No edge, the input form, keys swkbd refuses, and KEYBOARD_SPLIT=0: every touch is swkbd's.
    for (int which = 0; which < 4; ++which) {
        Rig rig;
        KeyboardAsk request = splitAsk(which == 0 ? 0 : 230);
        if (which == 1)
            request.keysOnly = false;
        if (which == 2)
            rig.keyboard.keysReturn = false;
        if (which == 3)
            rig.flow.setSplit(false);
        rig.askWith(request);
        rig.frames(5);
        CHECK(rig.keyboard.st == Visible);
        CHECK(rig.feedAt(0, true, 400, 100) == Owner::Keyboard);
        CHECK(rig.keyboard.keyTouched);
        rig.frame();
        CHECK(rig.keyboard.calcTouched.back());
        CHECK(rig.feedAt(0, false, 400, 100) == Owner::Keyboard);
        CHECK(rig.logged("keyboard: touches that start above") == (which == 3 ? 1 : 0));
        CHECK(rig.logged("but KEYBOARD_SPLIT is off") == (which == 3 ? 1 : 0));
    }
}

static void splitReserved()
{
    constexpr uint32_t Minus = 0x0004;
    Rig rig;
    rig.askWith(splitAsk(230, Minus));
    rig.frames(5);
    // Minus goes to the app and never reaches swkbd, A still does.
    CHECK(rig.feedAt(Minus, false, 0, 0) == Owner::App);
    CHECK(rig.keyboard.keyHold == 0);
    CHECK(rig.feedAt(Minus | A, false, 0, 0) == Owner::App);
    CHECK(rig.keyboard.keyHold == A);
    CHECK(rig.feedAt(A, false, 0, 0) == Owner::Keyboard);
    // During a touch of swkbd's the sample stays swkbd's, still without Minus.
    CHECK(rig.feedAt(0, true, 400, 300) == Owner::Keyboard);
    CHECK(rig.feedAt(Minus, true, 400, 300) == Owner::Keyboard);
    CHECK(rig.keyboard.keyHold == 0);
    CHECK(rig.feedAt(0, false, 400, 300) == Owner::Keyboard);
    // B is backspace even when an ask reserves it.
    Rig reservedB;
    reservedB.askWith(splitAsk(230, Minus | B));
    reservedB.frames(5);
    CHECK(reservedB.feedAt(B, false, 0, 0) == Owner::Keyboard);
    CHECK(reservedB.keyboard.keyHold == B);
    CHECK(reservedB.flow.reservedButtons() == Minus);
    // With no reserved buttons Minus is swkbd's, as today.
    Rig plain;
    plain.askWith(splitAsk());
    plain.frames(5);
    CHECK(plain.feedAt(Minus, false, 0, 0) == Owner::Keyboard);
    CHECK(plain.keyboard.keyHold == Minus);
}

// An empty field of each kind, with nothing typed and OK, keys alone or the input form: the ask
// goes out empty with the field's limit, and the answer is an OK with no text.
static void emptyOkEachKind()
{
    struct Kind {
        const char* name;
        int maxLength;
        bool password;
    };
    for (bool keysOnly : { false, true }) {
        for (Kind kind : { Kind { "text", -1, false }, Kind { "search", -1, false }, Kind { "tel", 0, false }, Kind { "email", 254, false },
                 Kind { "number", -1, false }, Kind { "password", -1, true } }) {
            Rig rig;
            KeyboardAsk request;
            request.maxLength = kind.maxLength;
            request.password = kind.password;
            request.keysOnly = keysOnly;
            rig.askWith(request);
            rig.frames(5);
            CHECK(rig.keyboard.st == Visible);
            CHECK(rig.keyboard.lastAsk.text.empty());
            CHECK(rig.keyboard.lastAsk.maxLength == kind.maxLength);
            std::string text = "left over";
            rig.closeAndSettle(true, text);
            if (!text.empty())
                std::printf("  %s field, keys alone %d: OK answered with text\n", kind.name, keysOnly ? 1 : 0);
            CHECK(text.empty());
        }
    }
}

// The page blurs the field a frame after the keyboard appears, as RedditU's login page did: no
// Disappear goes out during the fade-in, one goes once it's up, and the keyboard runs every frame
// it shows.
static void closedDuringFadeIn()
{
    Rig rig;
    rig.ask("");
    rig.frames(1);
    CHECK(rig.keyboard.st == FadeIn);
    rig.dismiss("app");
    rig.frames(1);
    CHECK(rig.logged("keyboard: closed app, 0.0 s, still fading in") == 1);
    CHECK(rig.keyboard.disappears == 0);
    rig.frames(20);
    CHECK(rig.keyboard.disappears == 1);
    CHECK(rig.keyboard.disappearsFadingIn == 0);
    CHECK(rig.logged("keyboard: up now, state 2, sent away") == 1);
    CHECK(rig.logged("still going") == 0);
    CHECK(rig.keyboard.st == Hidden);
    CHECK(!rig.busy());
    CHECK(rig.drawnUnrun == 0);
    std::string text;
    CHECK(rig.answer(text) == Answer::None);
}

// swkbd ignores the first two Disappears once it's up: it gets them again, kResendEvery apart.
static void disappearDropped()
{
    Rig rig;
    rig.ask();
    rig.frames(5);
    rig.keyboard.dropsWhileUp = 2;
    rig.dismiss("app");
    rig.frames(80);
    CHECK(rig.keyboard.disappears == 3);
    CHECK(rig.logged("sent away again (2 of 3)") == 1);
    CHECK(rig.logged("still going") == 0);
    CHECK(rig.keyboard.st == Hidden);
    CHECK(!rig.busy());
    CHECK(rig.drawnUnrun == 0);
}

// One that never goes: the GamePad goes back after 2 s, the Disappears stop at kResends more, and
// it keeps running on an empty sample while it shows. A tap's ask waits on it, gets its tries
// again and Cancel at 2 s; once swkbd lets it go the next tap brings one up.
static void neverGoes()
{
    Rig rig;
    rig.ask();
    rig.frames(5);
    rig.keyboard.dropsWhileUp = 1000;
    rig.dismiss("app");
    rig.frames(140);
    CHECK(rig.logged("the GamePad goes back") == 1);
    CHECK(!rig.busy());
    rig.keyboard.appTouched = true;
    size_t from = rig.keyboard.calcTouched.size();
    rig.frames(300);
    CHECK(rig.keyboard.disappears == 1 + KeyboardFlow::kResends);
    CHECK(rig.drawnUnrun == 0);
    CHECK(std::none_of(rig.keyboard.calcTouched.begin() + from, rig.keyboard.calcTouched.end(), [](bool touched) { return touched; }));
    rig.keyboard.appTouched = false;
    CHECK(rig.again() == Reopen::Asked);
    rig.frames(140);
    std::string text;
    CHECK(rig.answer(text) == Answer::Cancel);
    CHECK(rig.logged("still isn't gone") == 1);
    CHECK(rig.keyboard.disappears == 1 + 2 * KeyboardFlow::kResends);
    CHECK(rig.keyboard.appears == 1);
    rig.keyboard.dropsWhileUp = 0;
    CHECK(rig.again() == Reopen::Asked);
    rig.frames(200);
    CHECK(rig.logged("keyboard: gone ") == 1);
    CHECK(rig.keyboard.appears == 2);
    CHECK(rig.keyboard.appearsWhileShowing == 0);
    CHECK(rig.keyboard.st == Visible);
    CHECK(rig.drawnUnrun == 0);
    rig.closeAndSettle(false, text);
}

// A blur and a tap in the same fade-in, the page moving focus off the field and back: the second
// keyboard comes up after the first goes, never over it.
static void reopenDuringFadeIn()
{
    Rig rig;
    rig.ask("");
    rig.frames(1);
    rig.dismiss("app");
    CHECK(rig.again("") == Reopen::Asked);
    rig.frames(30);
    CHECK(rig.keyboard.appears == 2);
    CHECK(rig.keyboard.appearsWhileShowing == 0);
    CHECK(rig.keyboard.disappearsFadingIn == 0);
    CHECK(rig.keyboard.st == Visible);
    CHECK(rig.busy());
    CHECK(rig.drawnUnrun == 0);
    std::string text = "left over";
    rig.closeAndSettle(true, text);
    CHECK(text.empty());
}

// The login field's whole run: appear, closed by the page during the fade-in with swkbd stuck up
// past 2 s, gone, a tap to reopen, cancel, another tap, and OK on an empty field. Every step ends,
// nothing is sent away mid fade-in, and nothing shows without running.
static void loginFieldRun()
{
    Rig rig;
    rig.ask("");
    rig.frames(1);
    rig.keyboard.dropsWhileUp = 5;
    rig.dismiss("app");
    rig.frames(200);
    CHECK(rig.logged("the GamePad goes back") == 1);
    CHECK(rig.keyboard.st == Visible);
    rig.keyboard.dropsWhileUp = 0;
    CHECK(rig.again("") == Reopen::Asked);
    rig.frames(60);
    CHECK(rig.keyboard.appears == 2);
    CHECK(rig.keyboard.st == Visible);
    std::string text;
    rig.closeAndSettle(false, text);
    CHECK(rig.again("") == Reopen::Asked);
    rig.frames(5);
    CHECK(rig.keyboard.appears == 3);
    text = "left over";
    rig.closeAndSettle(true, text);
    CHECK(text.empty());
    rig.frames(100);
    CHECK(!rig.busy());
    CHECK(rig.keyboard.st == Hidden);
    CHECK(rig.keyboard.disappearsFadingIn == 0);
    CHECK(rig.keyboard.appearsWhileShowing == 0);
    CHECK(rig.drawnUnrun == 0);
    CHECK(rig.answer(text) == Answer::None);
}

int main()
{
    okCycle();
    appearFails();
    appearStaysHidden();
    appearFailsButShows();
    blurBeforeAppear();
    hideThenAsk();
    hideThenAskBeforeAppear();
    twoAsksInARow();
    oldAnswerDropped();
    dismissDropsAnswer();
    askWhileFading();
    stuckFading();
    hiddenAfterShowing();
    waitNotCarried();
    starved();
    starvedWithButtonHeld();
    ownReads();
    bIsBackspace();
    buttonsAreTheKeyboards();
    closesLeaveNoButtons();
    secondLines();
    liveTyping();
    notLive();
    liveDismissed();
    keysOnly();
    keysTextCountsUnits();
    keysTextTooLong();
    keysOnlyB();
    keysRefused();
    keysNeverShow();
    keysAndFormFail();
    keysThenFormHidden();
    keysArg();
    keysVtable();
    keysRead();
    keysPaste();
    formNoPaste();
    keysPasteBuffer();
    keysSelection();
    newlineInField();
    cleanedStrings();
    invalidText();
    unchangedAnswer();
    sanitizeOff();
    reopenAfterClose();
    reopenAfterCancel();
    reopenWhileUp();
    reopenDoubleTap();
    reopenWhileFading();
    reopenKeepsAnswer();
    reopenAfterFocusMoves();
    reopenAfterBlur();
    reopenAfterHideBeforeUp();
    splitOwners();
    splitCrossing();
    splitDuringOpen();
    splitDuringClose();
    splitAppTouchOutlivesKeys();
    split180Hz();
    splitOff();
    splitReserved();
    emptyOkEachKind();
    closedDuringFadeIn();
    disappearDropped();
    neverGoes();
    reopenDuringFadeIn();
    loginFieldRun();
    if (failures) {
        std::printf("keyboard-flow-test: %d failed\n", failures);
        return 1;
    }
    std::printf("keyboard-flow-test: all passed\n");
    return 0;
}
