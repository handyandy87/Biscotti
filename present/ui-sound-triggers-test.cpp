// Mac check for UiSoundTriggers.h: when a press, a slide off a button, a scroll step and an end stop make
// their sounds, and how often an event reaches the log.

#include "UiSoundTriggers.h"

#include <cstdio>
#include <utility>

using namespace Present;

static int failures = 0;

#define CHECK(expr) \
    do { \
        if (!(expr)) { \
            printf("  FAIL line %d: %s\n", __LINE__, #expr); \
            ++failures; \
        } \
    } while (0)

static void presses()
{
    // Down on a button, a few moves on it, lifting on it.
    PressSounds tap;
    CHECK(tap.down(true) == PressEvent::Down);
    CHECK(tap.move(true) == PressEvent::None);
    CHECK(tap.move(true) == PressEvent::None);
    CHECK(tap.up(true) == PressEvent::Go);
    CHECK(!tap.holding());

    // Sliding off says so once, going back on and lifting there is quiet, and lifting off is quiet too.
    PressSounds slide;
    CHECK(slide.down(true) == PressEvent::Down);
    CHECK(slide.move(false) == PressEvent::Cancel);
    CHECK(slide.move(false) == PressEvent::None);
    CHECK(slide.move(true) == PressEvent::None);
    CHECK(slide.up(true) == PressEvent::None);
    CHECK(slide.down(true) == PressEvent::Down);
    CHECK(slide.move(false) == PressEvent::Cancel);
    CHECK(slide.up(false) == PressEvent::None);

    // A lift that comes before any move saw it off the button is the Cancel.
    PressSounds quick;
    CHECK(quick.down(true) == PressEvent::Down);
    CHECK(quick.up(false) == PressEvent::Cancel);

    // A row a drag scrolls makes the tap and never a Cancel.
    PressSounds row;
    CHECK(row.down(true, false) == PressEvent::Down);
    CHECK(!row.holding());
    CHECK(row.move(false) == PressEvent::None);
    CHECK(row.up(false) == PressEvent::None);

    // A touch that lands on nothing makes nothing, and the next press starts fresh.
    PressSounds none;
    CHECK(none.down(false) == PressEvent::None);
    CHECK(none.move(false) == PressEvent::None);
    CHECK(none.up(false) == PressEvent::None);
    CHECK(none.down(true) == PressEvent::Down);
    CHECK(none.up(true) == PressEvent::Go);
}

// A scroll that remembers where it was, the way a screen's position does.
struct Scroller {
    ScrollSounds sounds;
    float at { 0 };
    void start(float position)
    {
        at = position;
        sounds.start(position);
    }
    ScrollSounds::Event move(float position, float limit)
    {
        return sounds.move(std::exchange(at, position), position, limit);
    }
};

static int clicksAlong(Scroller& scroll, float from, float to, float step, float limit, int& ends)
{
    int clicks = 0;
    for (float at = from; step > 0 ? at <= to : at >= to; at += step) {
        auto event = scroll.move(at, limit);
        clicks += event == ScrollSounds::Event::Click;
        ends += event == ScrollSounds::Event::End;
    }
    return clicks;
}

static void scrolling()
{
    using Event = ScrollSounds::Event;

    // Nothing plays for a position it hasn't left, or for less than the distance.
    Scroller scroll;
    scroll.start(100);
    CHECK(scroll.move(100, 1000) == Event::None);
    CHECK(scroll.move(130, 1000) == Event::None);
    CHECK(scroll.move(147, 1000) == Event::None);
    CHECK(scroll.move(148, 1000) == Event::Click);

    // Once a click has played, the next few moves are held off even past the distance, and then one
    // click comes for each distance from the last.
    CHECK(scroll.move(200, 1000) == Event::None);
    CHECK(scroll.move(260, 1000) == Event::None);
    CHECK(scroll.move(300, 1000) == Event::None);
    CHECK(scroll.move(340, 1000) == Event::None);
    CHECK(scroll.move(360, 1000) == Event::Click);

    // A steady drag of 6 pixels a move down 1000 clicks about once each 48 pixels, held off five moves at a time.
    Scroller drag;
    drag.start(0);
    int ends = 0;
    int clicks = clicksAlong(drag, 6, 960, 6, 1000, ends);
    CHECK(clicks == 960 / 48);
    CHECK(ends == 0);

    // The same going back up clicks the same and stops once at the top.
    clicks = clicksAlong(drag, 954, 0, -6, 1000, ends);
    CHECK(clicks >= 960 / 48 - 1 && clicks <= 960 / 48);
    CHECK(ends == 1);

    // Arriving at the bottom stops once, and a move that stays there is quiet.
    Scroller bottom;
    bottom.start(900);
    CHECK(bottom.move(1000, 1000) == Event::End);
    CHECK(bottom.move(1000, 1000) == Event::None);
    CHECK(bottom.move(990, 1000) == Event::None);
    CHECK(bottom.move(1000, 1000) == Event::End);

    // The stop takes the click's place, and the move after it is held off.
    Scroller both;
    both.start(960);
    CHECK(both.move(1000, 1000) == Event::End);
    CHECK(both.move(1000 - 60, 1000) == Event::None);

    // Starting at an end and moving off it makes no stop, and a short scroll with no limit makes none.
    Scroller off;
    off.start(0);
    CHECK(off.move(10, 1000) == Event::None);
    Scroller nothing;
    nothing.start(0);
    CHECK(nothing.move(0, 0) == Event::None);
    CHECK(nothing.move(100, 0) == Event::Click);

    // A jump over an end in one move lands on it and stops.
    Scroller jump;
    jump.start(500);
    CHECK(jump.move(0, 1000) == Event::End);
}

static void logGate()
{
    SoundLogGate<3> gate;
    CHECK(gate.allow(0, 0));
    CHECK(!gate.allow(0, 999));
    CHECK(gate.allow(1, 500));
    CHECK(gate.allow(0, 1000));
    CHECK(!gate.allow(1, 1499));
    CHECK(gate.allow(1, 1500));
    CHECK(!gate.allow(3, 5000));
    CHECK(gate.allow(2, 0));
}

int main()
{
    presses();
    scrolling();
    logGate();
    printf(failures ? "%d failed\n" : "all passed\n", failures);
    return failures ? 1 : 0;
}
