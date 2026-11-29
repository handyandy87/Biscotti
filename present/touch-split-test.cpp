// TouchSplit on the Mac: who gets each touch by where it starts, drags across the edge, lifts,
// no edge, and KeyboardFlow running ten minutes of 180 Hz samples with the keys alone up while
// the heap stays where it was. make touch-split-test runs it.

#include "KeyboardFlow.h"
#include "TouchSplit.h"

#include <cstdio>
#include <cstdlib>
#include <mutex>
#include <new>
#include <string>

using namespace Present;
using Split = TouchSplit::Owner;

static int failures = 0;

#define CHECK(condition)                                                          \
    do {                                                                          \
        if (!(condition)) {                                                       \
            std::printf("%s:%d: failed: %s\n", __FILE__, __LINE__, #condition);   \
            ++failures;                                                           \
        }                                                                         \
    } while (0)

// Blocks the heap hands out and hasn't had back, and all it has handed out.
static long liveBlocks = 0;
static long allBlocks = 0;

void* operator new(size_t size)
{
    void* block = std::malloc(size ? size : 1);
    if (!block)
        throw std::bad_alloc();
    ++liveBlocks;
    ++allBlocks;
    return block;
}

void operator delete(void* block) noexcept
{
    if (block)
        --liveBlocks;
    std::free(block);
}

void operator delete(void* block, size_t) noexcept
{
    operator delete(block);
}

static void startDecides()
{
    TouchSplit split;
    CHECK(split.feed(false, 0, 0, 230) == Split::None);
    CHECK(split.feed(true, 10, 229, 230) == Split::App);
    CHECK(split.startX() == 10 && split.startY() == 229);
    CHECK(split.feed(true, 10, 400, 230) == Split::App);
    CHECK(split.feed(false, 10, 400, 230) == Split::App);
    CHECK(split.owner() == Split::None);
    CHECK(split.feed(false, 0, 0, 230) == Split::None);
    CHECK(split.feed(true, 10, 230, 230) == Split::Keys);
    CHECK(split.feed(true, 10, 0, 230) == Split::Keys);
    CHECK(split.feed(false, 10, 0, 230) == Split::Keys);
    // Off the top of the screen still counts as above.
    CHECK(split.feed(true, 10, -4, 230) == Split::App);
    CHECK(split.feed(false, 10, -4, 230) == Split::App);
    CHECK(split.appTouches() == 2);
    CHECK(split.keyTouches() == 1);
}

static void edgeMovesMidTouch()
{
    TouchSplit split;
    // The edge going away or coming during a touch changes nothing until the lift.
    CHECK(split.feed(true, 0, 100, 230) == Split::App);
    CHECK(split.feed(true, 0, 100, 0) == Split::App);
    CHECK(split.feed(false, 0, 100, 0) == Split::App);
    CHECK(split.feed(true, 0, 100, 0) == Split::Keys);
    CHECK(split.feed(true, 0, 100, 230) == Split::Keys);
    CHECK(split.feed(false, 0, 100, 230) == Split::Keys);
}

static void noEdge()
{
    TouchSplit split;
    for (int y = -10; y < 500; y += 7) {
        CHECK(split.feed(true, 400, y, 0) == Split::Keys);
        CHECK(split.feed(false, 400, y, 0) == Split::Keys);
    }
    CHECK(split.appTouches() == 0);
}

// swkbd up as the keys alone and staying up, for the long run.
struct StayingKeys {
    int st { 0 };
    std::string typed;
    unsigned calcs { 0 };
    unsigned touchedCalcs { 0 };
    bool touched { false };
    bool keyTouched { false };

    uint32_t take(bool)
    {
        touched = keyTouched;
        return 0;
    }
    bool read(uint32_t&, bool&) { return false; }
    void lift() { touched = false; }
    bool appear(const KeyboardAsk&) { return false; }
    bool appearKeys(const KeyboardAsk&)
    {
        st = 2;
        return true;
    }
    void disappear() { st = 0; }
    int state() { return st; }
    void calc()
    {
        ++calcs;
        touchedCalcs += touched;
    }
    bool decidedOk() { return false; }
    bool decidedCancel() { return false; }
    std::string text() { return typed; }
    int paste(const std::string&, bool) { return 0; }
    int selectAll() { return 0; }
};

static void tenMinutes()
{
    KeyboardFlow flow;
    std::mutex lock;
    StayingKeys keyboard;
    KeyboardAsk request;
    request.keysOnly = true;
    request.keysTop = 230;
    request.live = true;
    flow.ask(request);
    int64_t now = 1000;
    // The keys show on the first frame.
    flow.frame(now, keyboard, lock);
    flow.takeLines();
    CHECK(flow.keysUp());
    uint64_t app = 0, keys = 0;
    long settled = 0;
    long startBlocks = allBlocks;
    // 180 samples and 60 frames a second: a touch above, a touch on the keys and a drag across,
    // each a fifth of a second, then a gap.
    const int seconds = 600;
    for (int sample = 0; sample < seconds * 180; ++sample) {
        int phase = sample % 180;
        bool touched = phase < 36 || (phase >= 54 && phase < 90) || (phase >= 108 && phase < 144);
        int y = phase < 54 ? 120 : phase < 108 ? 400 : 100 + (phase - 108) * 9;
        {
            std::lock_guard<std::mutex> locker(lock);
            auto owner = flow.fed(touched, 427, y, 0, now);
            keyboard.keyTouched = touched && flow.split().owner() != Split::App;
            if (touched)
                (owner == KeyboardFlow::Owner::App ? app : keys) += 1;
        }
        if (sample % 3 == 2) {
            now += 16;
            flow.frame(now, keyboard, lock);
            flow.takeLines();
        }
        // A minute in, everything that grows once has.
        if (sample == 60 * 180)
            settled = liveBlocks;
    }
    CHECK(flow.keysUp());
    CHECK(app == static_cast<uint64_t>(seconds) * 72);
    CHECK(keys == static_cast<uint64_t>(seconds) * 36);
    CHECK(keyboard.calcs == static_cast<unsigned>(seconds) * 60 + 1);
    CHECK(keyboard.touchedCalcs == static_cast<unsigned>(seconds) * 12);
    CHECK(flow.split().appTouches() == static_cast<uint32_t>(seconds) * 2);
    CHECK(flow.split().keyTouches() == static_cast<uint32_t>(seconds));
    CHECK(liveBlocks == settled);
    std::printf("touch-split-test: ten minutes, %ld blocks handed out and back, %ld live at one minute and at the end\n",
        allBlocks - startBlocks, liveBlocks);
}

int main()
{
    long before = liveBlocks;
    // Called by name, so the compiler can't leave it out.
    void* counted = ::operator new(16);
    CHECK(liveBlocks == before + 1);
    ::operator delete(counted);
    CHECK(liveBlocks == before);
    startDecides();
    edgeMovesMidTouch();
    noEdge();
    tenMinutes();
    if (failures) {
        std::printf("touch-split-test: %d failed\n", failures);
        return 1;
    }
    std::printf("touch-split-test: all passed\n");
    return 0;
}
