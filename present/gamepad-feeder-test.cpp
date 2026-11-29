// feedNewestFirst and GamePadCounts on the Mac, with recorded button sequences and touches run through
// a model of VPAD's tight mode: a ring of 16 samples, and a read hands back what came since the last
// one, newest first, 16 at most. The touch cases cover each sample's time, VPAD's validity bits, the
// settle check on the first sample and the clamp. make gamepad-feeder-test runs it.

#include "GamePadInput.h"

#include <cmath>
#include <cstdio>
#include <string>
#include <vector>

using namespace Present;
using Kind = GamePadEvent::Kind;

static int failures = 0;

#define CHECK(condition)                                                          \
    do {                                                                          \
        if (!(condition)) {                                                       \
            std::printf("%s:%d: failed: %s\n", __FILE__, __LINE__, #condition);   \
            ++failures;                                                           \
        }                                                                         \
    } while (0)

// VPAD_BUTTON_A, B and RIGHT.
constexpr uint32_t A = 0x8000;
constexpr uint32_t B = 0x4000;
constexpr uint32_t Right = 0x0400;

struct TightVpad {
    GamePadSample ring[GamePadCounts::kMostSamples];
    unsigned written { 0 };
    unsigned taken { 0 };
    uint32_t hold { 0 };

    // One sample, with trigger and release against the one before, as the research reads VPAD.
    void sample(uint32_t buttons, bool touched = false, int x = 0, int y = 0, uint16_t validity = 0)
    {
        GamePadSample next;
        next.hold = buttons;
        next.trigger = buttons & ~hold;
        next.release = hold & ~buttons;
        next.touched = touched;
        next.x = x;
        next.y = y;
        next.validity = validity;
        ring[written % GamePadCounts::kMostSamples] = next;
        ++written;
        hold = buttons;
    }

    void samples(const std::vector<uint32_t>& buttons)
    {
        for (auto held : buttons)
            sample(held);
    }

    // VPADRead(..., 16, ...): newest first, then the error it would give.
    int read(GamePadSample* out, int& error)
    {
        unsigned fresh = written - taken;
        if (fresh > GamePadCounts::kMostSamples)
            fresh = GamePadCounts::kMostSamples;
        for (unsigned i = 0; i < fresh; ++i)
            out[i] = ring[(written - 1 - i) % GamePadCounts::kMostSamples];
        taken = written;
        error = fresh ? 0 : GamePadCounts::kNoSamples;
        return static_cast<int>(fresh);
    }
};

struct Reader {
    TightVpad vpad;
    GamePadFeed feed;
    GamePadCounts counts;
    std::vector<GamePadEvent> queue;
    int64_t now { 0 };

    // The touch track passing points through as they are, for the cases about edges and timing.
    void unfiltered()
    {
        TouchSettings settings;
        settings.settle = false;
        settings.filter = false;
        feed.track.setSettings(settings);
    }

    // Only the touch events, as "D10,20 M13,22 U13,22".
    std::string touches() const
    {
        std::string out;
        for (auto& event : queue) {
            char one[32];
            char kind = event.kind == Kind::TouchDown ? 'D' : event.kind == Kind::TouchMove ? 'M' : event.kind == Kind::TouchUp ? 'U' : 0;
            if (!kind)
                continue;
            std::snprintf(one, sizeof(one), "%s%c%d,%d", out.empty() ? "" : " ", kind, event.x, event.y);
            out += one;
        }
        return out;
    }

    void read()
    {
        GamePadSample samples[GamePadCounts::kMostSamples];
        int error;
        now += 10;
        int count = vpad.read(samples, error);
        counts.read(count, error, now);
        feedNewestFirst(feed, samples, count, now, queue, counts);
    }

    // The button events in order, as "+A" for a press and "-A" for a release.
    std::string buttons() const
    {
        std::string out;
        for (auto& event : queue) {
            if (event.kind != Kind::Press && event.kind != Kind::Release)
                continue;
            out += event.kind == Kind::Press ? '+' : '-';
            out += event.button == A ? "A" : event.button == B ? "B" : event.button == Right ? "R" : "?";
        }
        return out;
    }
};

// Five taps between two reads. Loose mode keeps only the newest sample, and that one has A up.
static void tapsInsideOneRead()
{
    Reader reader;
    reader.vpad.samples({ 0, A, 0, A, 0, A, A, 0, A, 0, A, 0 });
    reader.read();
    CHECK(reader.buttons() == "+A-A+A-A+A-A+A-A+A-A");
    CHECK(reader.counts.presses == 5 && reader.counts.releases == 5);
    CHECK(reader.counts.samples == 12 && reader.counts.full == 0);
    CHECK(reader.counts.mismatches == 0);

    Reader loose;
    loose.vpad.samples({ 0, A, 0, A, 0, A, A, 0, A, 0, A, 0 });
    GamePadSample samples[GamePadCounts::kMostSamples];
    int error;
    loose.vpad.read(samples, error);
    feedNewestFirst(loose.feed, samples, 1, 0, loose.queue, loose.counts);
    CHECK(loose.buttons().empty());
}

// Down in one read, up in the next, and two buttons crossing over.
static void pressAcrossReads()
{
    Reader reader;
    reader.vpad.samples({ 0, A, A });
    reader.read();
    CHECK(reader.buttons() == "+A");
    reader.vpad.samples({ A | B, B, B });
    reader.read();
    reader.vpad.samples({ 0 });
    reader.read();
    CHECK(reader.buttons() == "+A+B-A-B");
    CHECK(reader.counts.reads == 3 && reader.counts.samples == 7);
}

// Nothing new since the last read: no events, no error, and the held button stays held.
static void noSamples()
{
    Reader reader;
    reader.vpad.samples({ A });
    reader.read();
    reader.read();
    reader.read();
    CHECK(reader.buttons() == "+A");
    CHECK(reader.counts.empty == 2 && reader.counts.errors == 0);
    CHECK(reader.feed.edges.hold() == A);
}

// Reads every 7 samples, so the ring's end goes past its start over and over, with taps across the
// seams. Every tap arrives, in order.
static void ringWraps()
{
    Reader reader;
    std::vector<uint32_t> sequence;
    std::string expected;
    for (int tap = 0; tap < 20; ++tap) {
        uint32_t button = tap % 3 == 2 ? Right : tap % 2 ? B : A;
        sequence.insert(sequence.end(), { button, button, 0 });
        expected += std::string("+") + (button == A ? "A" : button == B ? "B" : "R");
        expected += std::string("-") + (button == A ? "A" : button == B ? "B" : "R");
    }
    for (size_t start = 0; start < sequence.size(); start += 7) {
        for (size_t i = start; i < start + 7 && i < sequence.size(); ++i)
            reader.vpad.sample(sequence[i]);
        reader.read();
    }
    CHECK(reader.vpad.written > 3 * GamePadCounts::kMostSamples);
    CHECK(reader.buttons() == expected);
    CHECK(reader.counts.presses == 20 && reader.counts.releases == 20);
    CHECK(reader.counts.full == 0 && reader.counts.mismatches == 0);
}

// Exactly 16 between reads: counted as full, nothing lost.
static void fullRing()
{
    Reader reader;
    reader.vpad.samples({ A, 0, A, 0, A, 0, A, 0, B, 0, B, 0, B, 0, B, 0 });
    reader.read();
    CHECK(reader.counts.samples == 16 && reader.counts.full == 1);
    CHECK(reader.buttons() == "+A-A+A-A+A-A+A-A+B-B+B-B+B-B+B-B");
}

// 20 between reads, a stalled reader: the oldest 4 are gone. A tap inside them never arrives, and
// a button that went down in them and is still held shows up from the first sample left.
static void ringOverrun()
{
    Reader reader;
    reader.vpad.samples({ B, 0, Right, Right });
    reader.vpad.samples({ Right, Right, 0, A, 0, A, 0, A, 0, A, 0, A, 0, A, 0, 0 });
    reader.read();
    CHECK(reader.counts.full == 1 && reader.counts.samples == 16);
    CHECK(reader.buttons() == "+R-R+A-A+A-A+A-A+A-A+A-A+A-A");
    // The first sample left says Right went down nowhere, so it doesn't match hold.
    CHECK(reader.counts.mismatches == 1);
}

// The keyboard has the GamePad: its presses don't reach the page, and A, down before the keyboard
// came up, still gets its release.
static void blocked()
{
    Reader reader;
    reader.vpad.samples({ A });
    reader.read();
    GamePadSample samples[4];
    uint32_t sequence[4] = { A | B, A, 0, B };
    uint32_t hold = A;
    for (int i = 0; i < 4; ++i) {
        auto& sample = samples[3 - i];
        sample.hold = sequence[i];
        sample.trigger = sequence[i] & ~hold;
        sample.release = hold & ~sequence[i];
        sample.blocked = true;
        hold = sequence[i];
    }
    feedNewestFirst(reader.feed, samples, 4, 20, reader.queue, reader.counts);
    CHECK(reader.buttons() == "+A-A");
    CHECK(reader.counts.mismatches == 0);
}

// B goes down while the keyboard has the GamePad and is still held after it goes: neither its press
// nor its release reaches the page, and the next press of it does.
static void heldThroughKeyboard()
{
    Reader reader;
    GamePadSample samples[5];
    uint32_t sequence[5] = { B, B, B, 0, B };
    bool blocked[5] = { true, true, false, false, false };
    uint32_t hold = 0;
    for (int i = 0; i < 5; ++i) {
        auto& sample = samples[4 - i];
        sample.hold = sequence[i];
        sample.trigger = sequence[i] & ~hold;
        sample.release = hold & ~sequence[i];
        sample.blocked = blocked[i];
        hold = sequence[i];
    }
    feedNewestFirst(reader.feed, samples, 5, 20, reader.queue, reader.counts);
    CHECK(reader.buttons() == "+B");
    CHECK(reader.queue.size() == 1);
}

// A touch goes down, moves across three samples and comes up, and the moves still waiting fold into
// one.
static void touch()
{
    Reader reader;
    reader.unfiltered();
    reader.vpad.sample(0, true, 10, 20);
    reader.vpad.sample(0, true, 11, 20);
    reader.vpad.sample(0, true, 12, 21);
    reader.vpad.sample(0, true, 13, 22);
    reader.vpad.sample(0, false);
    reader.read();
    CHECK(reader.queue.size() == 3);
    if (reader.queue.size() == 3) {
        CHECK(reader.queue[0].kind == Kind::TouchDown && reader.queue[0].x == 10);
        CHECK(reader.queue[1].kind == Kind::TouchMove && reader.queue[1].x == 13 && reader.queue[1].y == 22);
        CHECK(reader.queue[2].kind == Kind::TouchUp && reader.queue[2].x == 13);
    }
}

// Each sample of a read gets its own time, spacing apart back from the newest, and never one at or
// before the sample before it.
static void sampleTimes()
{
    Reader reader;
    reader.unfiltered();
    reader.feed.spacing = 3;
    reader.vpad.sample(0, true, 10, 20);
    reader.vpad.sample(0, true, 20, 20);
    reader.vpad.sample(0, true, 30, 20);
    reader.now = 90;
    reader.read();
    CHECK(reader.queue.size() == 2);
    if (reader.queue.size() == 2) {
        CHECK(reader.queue[0].time == 94);
        CHECK(reader.queue[1].time == 100);
    }
    // Four in a read 10 after the last, 3 apart: the oldest would come before the last read's
    // newest, so they spread over 101 to 110.
    reader.queue.clear();
    reader.vpad.sample(0, true, 40, 20);
    reader.vpad.sample(0, true, 50, 20);
    reader.vpad.sample(0, true, 60, 20);
    reader.vpad.sample(0, true, 70, 20);
    reader.read();
    TouchPoint ring[4];
    CHECK(reader.feed.track.recent(ring, 4) == 4);
    CHECK(ring[0].stamp == 101 && ring[1].stamp == 104 && ring[2].stamp == 107 && ring[3].stamp == 110);
    CHECK(reader.touches() == "M70,20");
    CHECK(reader.queue.size() == 1 && reader.queue[0].time == 110);
}

// An axis VPAD says isn't valid keeps the last valid value of that axis, a sample with neither valid
// is dropped without ending the touch, and one with an invalid axis and nothing before it to take
// is dropped too.
static void validity()
{
    Reader reader;
    reader.unfiltered();
    reader.vpad.sample(0, true, 999, 50, kTouchInvalidX);
    reader.vpad.sample(0, true, 100, 50);
    reader.read();
    reader.vpad.sample(0, true, 999, 60, kTouchInvalidX);
    reader.read();
    reader.vpad.sample(0, true, 110, 999, kTouchInvalidY);
    reader.read();
    reader.vpad.sample(0, true, 999, 999, kTouchInvalidX | kTouchInvalidY);
    reader.read();
    reader.vpad.sample(0, true, 120, 70);
    reader.read();
    reader.vpad.sample(0, false);
    reader.read();
    // The moves fold into one, since nothing took them between reads.
    CHECK(reader.touches() == "D100,50 M120,70 U120,70");
    CHECK(reader.counts.touched == 6);

    TouchPoint ring[TouchTrack::kRingSize];
    int count = reader.feed.track.recent(ring, TouchTrack::kRingSize);
    CHECK(count == 6);
    if (count == 6) {
        CHECK(ring[0].dropped && ring[0].rawX == 999 && ring[0].validity == kTouchInvalidX);
        CHECK(!ring[1].dropped && ring[1].x == 100 && ring[1].y == 50);
        CHECK(ring[2].x == 100 && ring[2].y == 60);
        CHECK(ring[3].x == 110 && ring[3].y == 60);
        CHECK(ring[4].dropped);
        CHECK(ring[5].serial == ring[0].serial + 5);
    }
}

// Points past the screen's edges come back on it.
static void clamp()
{
    Reader reader;
    reader.unfiltered();
    reader.vpad.sample(0, true, -5, 500);
    reader.vpad.sample(0, true, 900, -3);
    reader.vpad.sample(0, false);
    reader.read();
    CHECK(reader.touches() == "D0,479 M853,0 U853,0");
}

// The first sample after touch-down goes when it's over 30 px from both of the next two, and Down
// waits for them.
static void settle()
{
    TouchSettings settings;
    settings.filter = false;

    Reader far;
    far.feed.track.setSettings(settings);
    far.vpad.sample(0, true, 100, 100);
    far.vpad.sample(0, true, 200, 200);
    far.read();
    CHECK(far.touches().empty());
    far.vpad.sample(0, true, 201, 200);
    far.vpad.sample(0, true, 202, 200);
    far.vpad.sample(0, false);
    far.read();
    CHECK(far.touches() == "D200,200 M202,200 U202,200");

    // 25 px off is kept.
    Reader near;
    near.feed.track.setSettings(settings);
    near.vpad.sample(0, true, 175, 200);
    near.vpad.sample(0, true, 200, 200);
    near.vpad.sample(0, true, 201, 200);
    near.read();
    CHECK(near.touches() == "D175,200 M201,200");

    // Off only one of the next two is kept.
    Reader one;
    one.feed.track.setSettings(settings);
    one.vpad.sample(0, true, 100, 100);
    one.vpad.sample(0, true, 200, 200);
    one.vpad.sample(0, true, 110, 100);
    one.read();
    CHECK(one.touches() == "D100,100 M110,100");

    // A touch two samples long never has its next two, so both count.
    Reader shortTouch;
    shortTouch.feed.track.setSettings(settings);
    shortTouch.vpad.sample(0, true, 100, 100);
    shortTouch.vpad.sample(0, true, 200, 200);
    shortTouch.vpad.sample(0, false);
    shortTouch.read();
    CHECK(shortTouch.touches() == "D100,100 M200,200 U200,200");

    // Switched off, the first counts from the start.
    settings.settle = false;
    Reader off;
    off.feed.track.setSettings(settings);
    off.vpad.sample(0, true, 100, 100);
    off.read();
    CHECK(off.touches() == "D100,100");
}

// The keyboard taking the GamePad mid-touch ends the touch where it is, with no speed.
static void blockedTouch()
{
    Reader reader;
    reader.unfiltered();
    reader.feed.spacing = 5;
    for (int i = 0; i < 10; ++i)
        reader.vpad.sample(0, true, 100 + 10 * i, 100);
    reader.read();
    GamePadSample taken;
    taken.touched = true;
    taken.x = 300;
    taken.y = 100;
    taken.blocked = true;
    feedNewestFirst(reader.feed, &taken, 1, reader.now + 10, reader.queue, reader.counts);
    CHECK(reader.touches() == "D100,100 M190,100 U190,100");
    CHECK(!reader.queue.empty() && reader.queue.back().speedX == 0);
}

// A lift carries the speed of the points before it, in pixels a 60 Hz frame: 2 px every 5 ticks of
// a tick a ms is 400 px a second, 6.67 a frame.
static void liftSpeed()
{
    Reader reader;
    reader.unfiltered();
    reader.feed.spacing = 5;
    for (int i = 0; i < 16; ++i)
        reader.vpad.sample(0, true, 100 + 2 * i, 300 - 2 * i);
    reader.vpad.sample(0, false);
    reader.now = 1000;
    reader.read();
    CHECK(!reader.queue.empty() && reader.queue.back().kind == Kind::TouchUp);
    if (!reader.queue.empty()) {
        CHECK(std::fabs(reader.queue.back().speedX - 400 / 60.0) < 0.01);
        CHECK(std::fabs(reader.queue.back().speedY + 400 / 60.0) < 0.01);
    }
}

// The GamePad gone, as the reader handles it: one sample with nothing held lets go of A.
static void gamePadGone()
{
    Reader reader;
    reader.vpad.samples({ A });
    reader.read();
    reader.counts.read(0, -2, reader.now + 10);
    GamePadSample up;
    up.release = reader.feed.edges.hold();
    feedNewestFirst(reader.feed, &up, 1, reader.now + 10, reader.queue, reader.counts);
    CHECK(reader.buttons() == "+A-A");
    CHECK(reader.counts.errors == 1 && reader.counts.lastError == -2);
    CHECK(reader.counts.mismatches == 0);
}

// The worst gap between reads, and restart keeping the last read's time.
static void gaps()
{
    GamePadCounts counts;
    counts.read(1, 0, 100);
    counts.read(1, 0, 110);
    counts.read(0, -1, 150);
    counts.read(0, -4, 155);
    CHECK(counts.worstGap == 40);
    CHECK(counts.reads == 4 && counts.samples == 2 && counts.empty == 1 && counts.errors == 1 && counts.lastError == -4);
    counts.restart();
    CHECK(counts.reads == 0 && counts.worstGap == 0 && counts.lastRead == 155);
    counts.read(1, 0, 175);
    CHECK(counts.worstGap == 20);
}

// The page's thread stalls and the queue passes its limit: the Down and the Up both survive.
static void overflow()
{
    constexpr size_t most = 512;
    std::vector<GamePadEvent> queue;
    queue.push_back({ Kind::TouchDown, 0, 10, 10, 1 });
    for (int i = 0; i < 700; ++i) {
        queue.push_back({ Kind::TouchMove, 0, 10 + i % 100, 10, 2 + i });
        if (i % 50 == 0)
            queue.push_back({ Kind::Repeat, A, 0, 0, 2 + i });
    }
    queue.push_back({ Kind::TouchUp, 0, 50, 10, 900 });
    size_t before = queue.size();
    size_t dropped = trimEvents(queue, most);
    CHECK(dropped == before - queue.size());
    CHECK(queue.size() <= most);
    CHECK(queue.front().kind == Kind::TouchDown);
    CHECK(queue.back().kind == Kind::TouchUp);
    int moves = 0;
    for (auto& event : queue)
        moves += event.kind == Kind::TouchMove;
    CHECK(moves >= 1);
    CHECK(queue.size() == most);
    // The newest move is the one kept when moves are what's left to drop.
    CHECK(queue[queue.size() - 2].kind == Kind::TouchMove && queue[queue.size() - 2].time == 2 + 699);

    // Presses and releases outlast the moves and repeats around them, in order.
    queue.clear();
    for (int i = 0; i < 300; ++i) {
        queue.push_back({ Kind::Press, A, 0, 0, i * 4 });
        queue.push_back({ Kind::Repeat, A, 0, 0, i * 4 + 1 });
        queue.push_back({ Kind::TouchMove, 0, i, 0, i * 4 + 2 });
        queue.push_back({ Kind::Release, A, 0, 0, i * 4 + 3 });
    }
    trimEvents(queue, most);
    int presses = 0, releases = 0;
    int64_t last = -1;
    bool ordered = true;
    for (auto& event : queue) {
        presses += event.kind == Kind::Press;
        releases += event.kind == Kind::Release;
        ordered &= event.time > last;
        last = event.time;
    }
    CHECK(presses == 300 && releases == 300);
    CHECK(ordered);
    CHECK(queue.size() == 600);

    // Nothing but edges left: none go, even past the limit.
    queue.clear();
    for (int i = 0; i < 600; ++i) {
        queue.push_back({ Kind::Press, A, 0, 0, i * 2 });
        queue.push_back({ Kind::Release, A, 0, 0, i * 2 + 1 });
    }
    CHECK(trimEvents(queue, most) == 0);
    CHECK(queue.size() == 1200);

    queue.assign(10, GamePadEvent { Kind::TouchMove, 0, 1, 1, 1 });
    CHECK(trimEvents(queue, most) == 0 && queue.size() == 10);
}

int main()
{
    tapsInsideOneRead();
    pressAcrossReads();
    noSamples();
    ringWraps();
    fullRing();
    ringOverrun();
    blocked();
    heldThroughKeyboard();
    touch();
    sampleTimes();
    validity();
    clamp();
    settle();
    blockedTouch();
    liftSpeed();
    gamePadGone();
    gaps();
    overflow();
    if (failures) {
        std::printf("gamepad-feeder-test: %d failed\n", failures);
        return 1;
    }
    std::printf("gamepad-feeder-test: all passed\n");
    return 0;
}
