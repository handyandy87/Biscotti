// Mac checks for Present::MediaToolbar, the full-screen player's GamePad bar: the time text, when the
// bar hides, a drag on the timeline, the buttons by touch and by key, Display, screen size, the
// D-pad scrub, HOME in the middle of a drag, the settings button, and an element that ends, fails or
// has no duration.
// Each check feeds the bar a recorded run of element states and input a frame at a time, the way
// the app does.
//   media-toolbar-test

#include "MediaToolbar.h"

#include <cmath>
#include <limits>
#include <cstdio>
#include <string>

using namespace Present::MediaToolbar;

namespace {

int failures = 0;

void check(bool ok, const char* what)
{
    printf("%s %s\n", ok ? "  ok  " : "  FAIL", what);
    if (!ok)
        ++failures;
}

bool near(double a, double b, double within = 1e-6)
{
    return std::fabs(a - b) < within;
}

constexpr double kFrame = 1.0 / 60;

Element video(double duration = 100)
{
    Element element;
    element.id = 7;
    element.video = true;
    element.readyState = 4;
    element.networkState = 1;
    element.hasVideo = true;
    element.hasAudio = true;
    element.videoWidth = 1280;
    element.videoHeight = 720;
    element.duration = duration;
    element.paused = false;
    element.currentTime = 10;
    element.bufferedEnd = 30;
    return element;
}

// Feeds the same state every frame from one time up to another.
double run(Toolbar& bar, const Element& element, double from, double to)
{
    double t = from;
    for (; t < to - 1e-9; t += kFrame)
        bar.update(element, t);
    return t;
}

int count(const std::vector<Present::MediaControls::Controls::Out>& out, Command command)
{
    int n = 0;
    for (auto& one : out)
        n += one.command == command;
    return n;
}

void times()
{
    check(timeText(5, 100) == "0:05", "m:ss under ten minutes");
    check(timeText(65, 900) == "01:05", "mm:ss from ten minutes");
    check(timeText(3725, 4000) == "1:02:05", "h:mm:ss from an hour");
    check(timeText(59, 3600) == "0:00:59", "an hour-long video puts its hours on the current time too");
    check(totalText(NAN) == "--:--", "no duration shows no total");
    check(totalText(INFINITY) == "--:--", "a live one neither");
    check(timeText(NAN, NAN) == "0:00", "a time that isn't a number shows 0:00");
}

void showAndHide()
{
    Toolbar bar;
    Element element = video();
    bar.open(element, 0);
    Pose pose = bar.pose(0);
    check(!pose.hidden && pose.bar == BarAnim::FrameIn && pose.barFrame == 0, "the bar slides in when the player opens");
    check(bar.pose(1).barFrame == kFrameInFrames, "and stays at FrameIn's end");
    double t = run(bar, element, 0, 14.9);
    check(!bar.pose(t).hidden, "still up just short of 15 seconds");
    t = run(bar, element, t, 15.1);
    pose = bar.pose(t);
    check(pose.hidden && pose.bar == BarAnim::FrameOut, "gone with FrameOut 15 seconds after the last input");

    bar.touch(400, 200, t);
    bar.release(t);
    check(!bar.pose(t).hidden, "a touch on the picture brings it back");
    check(bar.takeCommands().empty() && bar.takeActions().empty(), "and does nothing else");

    Element paused = element;
    paused.paused = true;
    t = run(bar, paused, t, t + 30);
    check(!bar.pose(t).hidden, "paused, it stays up");

    Keys keys;
    keys.stickPress = true;
    bar.keys(keys, t);
    check(bar.pose(t).hidden, "a press on the left stick hides it");
    bar.keys(Keys(), t + kFrame);
    bar.keys(keys, t + 2 * kFrame);
    check(!bar.pose(t + 2 * kFrame).hidden, "and the next one shows it");
}

void wakeSaysWasHidden()
{
    Toolbar bar;
    Element element = video();
    check(!bar.wake(0), "nothing to wake before open");
    bar.open(element, 0);
    check(!bar.wake(1), "waking a bar that is up says it wasn't hidden");
    double t = run(bar, element, 1, 17.5);
    check(bar.pose(t).hidden, "the bar went away after 15 seconds");
    check(bar.wake(t) && !bar.pose(t).hidden, "waking a hidden bar says so and shows it");
    check(!bar.wake(t + kFrame), "the next wake finds it up");
}

void tapAndX()
{
    Toolbar bar;
    Element element = video();
    bar.open(element, 0);
    double t = run(bar, element, 0, 1);
    check(bar.takeBarMoves().empty(), "opening logs no bar move");
    bar.touch(400, 200, t);
    check(!bar.pose(t).hidden, "a finger down on the picture doesn't hide it yet");
    bar.release(t);
    check(bar.pose(t).hidden && bar.pose(t).bar == BarAnim::FrameOut, "the lift hides the bar with FrameOut");
    auto moves = bar.takeBarMoves();
    check(moves.size() == 1 && !moves[0], "and says it went away");
    check(bar.takeCommands().empty() && bar.takeActions().empty(), "a tap sends and does nothing else");
    t += kFrame;
    bar.touch(400, 200, t);
    bar.release(t);
    moves = bar.takeBarMoves();
    check(!bar.pose(t).hidden && moves.size() == 1 && moves[0], "the next tap brings it back");
    t = run(bar, element, t, t + 1);
    check(!bar.pose(t).hidden, "and the bar stays up after");

    // A drag that starts on the picture and a tap on the bar's own gaps leave it up.
    bar.touch(400, 200, t);
    bar.cancel(t);
    bar.release(t);
    check(!bar.pose(t).hidden, "a canceled touch hides nothing");
    bar.touch(400, 456, t);
    bar.release(t);
    check(!bar.pose(t).hidden, "a tap in the bar's own band leaves it up");

    // A cancel leaves the keys stale until they're all let go.
    bar.keys(Keys(), t);
    Keys x;
    x.x = true;
    bar.keys(x, t);
    auto actions = bar.takeActions();
    check(actions.size() == 1 && actions[0] == Action::Display && bar.top(), "X sends the video to the TV alone");
    check(bar.pose(t).buttons[int(Button::Display)].anim == ButtonAnim::KeyDecide, "with Display's KeyDecide");
    check(bar.takeCues().size() >= 1, "and its touch-on sound");
    bar.keys(x, t + kFrame);
    check(bar.takeActions().empty(), "X held does it once");
    bar.keys(Keys(), t + 2 * kFrame);
    x.x = true;
    bar.keys(x, t + 3 * kFrame);
    actions = bar.takeActions();
    check(actions.size() == 1 && !bar.top(), "the next X brings it back");

    // At the top the bar never hides, and a tap on the picture is the page's.
    Toolbar top;
    top.open(element, 0, true);
    t = run(top, element, 0, 1);
    top.touch(400, 300, t);
    top.release(t);
    check(!top.pose(t).hidden && top.takeBarMoves().empty(), "on the TV alone a tap on the picture hides nothing");

    // With the bar away, X brings it back and does its job.
    Toolbar away;
    away.open(element, 0);
    t = run(away, element, 0, 16);
    check(away.pose(t).hidden, "gone after 15 seconds");
    away.keys(x, t);
    check(!away.pose(t).hidden && away.takeActions().size() == 1, "X with the bar away shows it and sends the video to the TV");
}

void drag()
{
    Toolbar bar;
    Element element = video();
    bar.open(element, 0);
    double t = run(bar, element, 0, 1);
    Pose pose = bar.pose(t);
    check(near(pose.knobX, 271 + 0.1 * 300) && near(pose.played, 0.1 * 308) && near(pose.buffered, 0.3 * 308),
        "knob, played and buffered follow the time");
    check(pose.currentTime == "0:10" && pose.totalTime == "1:40", "the times");

    // Grab the knob where it is and pull it 64 pixels right: the knob goes the finger's 64 of the 300 a whole length takes.
    double x = pose.knobX;
    bar.touch(x, 456, t);
    auto out = bar.takeCommands();
    check(out.size() == 1 && out[0].command == Command::BeginScrub, "grabbing the knob holds the element still, no seek");
    check(bar.pose(t).knob == KnobAnim::Select, "SelectCf on the knob");
    for (int step = 1; step <= 8; ++step) {
        t += kFrame;
        bar.update(element, t);
        bar.touch(x + step * 8, 456, t);
    }
    out = bar.takeCommands();
    check(count(out, Command::Seek) == 8, "a seek every frame the knob moves");
    check(near(out.back().seconds, (0.1 + 64.0 / 300) * 100), "to where the finger took it, a 300th a pixel");
    check(bar.pose(t).currentTime == "0:31", "the time shows where the knob is");
    t = run(bar, element, t, t + 20);
    check(!bar.pose(t).hidden, "the bar doesn't hide during a drag");
    bar.release(t);
    out = bar.takeCommands();
    check(out.size() == 2 && out[0].command == Command::Seek && out[1].command == Command::EndScrub, "letting go seeks once more and ends the scrub");
    check(bar.pose(t).knob == KnobAnim::UnselectCf, "UnselectCf after");

    // A touch on the slide area away from the knob jumps it there, and seeks when it lifts, after
    // the scrub has ended so the page's own handler can take it.
    bar.touch(271 + 225, 456, t);
    out = bar.takeCommands();
    check(out.size() == 1 && out[0].command == Command::BeginScrub && count(out, Command::Seek) == 0, "a touch on the slide area holds the element, no seek yet");
    check(near(bar.pose(t).knobX, 271 + 225), "the knob jumps to the finger");
    bar.release(t);
    out = bar.takeCommands();
    check(out.size() == 2 && out[0].command == Command::EndScrub && out[1].command == Command::Seek && near(out[1].seconds, 75),
        "the tap seeks after the scrub ends");
    // A tap that slid past the slop seeks as a drag does, before the scrub ends.
    bar.touch(271 + 225, 456, t);
    bar.takeCommands();
    bar.touch(271 + 225 + 40, 456, t);
    bar.release(t);
    out = bar.takeCommands();
    check(count(out, Command::Seek) >= 2 && out.back().command == Command::EndScrub, "a slide seeks while it moves and once more before the scrub ends");

    // The times and the rest of the timeline's touch area don't seek.
    bar.touch(620, 456, t);
    bar.release(t);
    check(bar.takeCommands().empty(), "the total time's part of the timeline does nothing");
}

void buttons()
{
    Toolbar bar;
    Element element = video();
    bar.open(element, 0);
    double t = run(bar, element, 0, 1);

    bar.touch(140, 456, t);
    check(bar.pose(t).buttons[int(Button::Play)].anim == ButtonAnim::Select, "finger down on play: SelectB");
    bar.touch(40, 456, t + kFrame);
    Pose pose = bar.pose(t + kFrame);
    check(pose.buttons[int(Button::Play)].anim == ButtonAnim::Unselect, "slid off: UnselectB");
    check(pose.buttons[int(Button::Close)].anim == ButtonAnim::Rest, "and the button under it stays at rest");
    bar.release(t + 2 * kFrame);
    check(bar.takeCommands().empty() && bar.takeActions().empty(), "lifted off it, nothing");

    bar.touch(140, 456, t + 1);
    bar.release(t + 1.1);
    check(bar.pose(t + 1.1).buttons[int(Button::Play)].anim == ButtonAnim::Decide, "lifted on it: DecideB");
    auto out = bar.takeCommands();
    check(out.size() == 1 && out[0].command == Command::Pause, "and it pauses a playing element");
    check(out.size() == 1 && out[0].from == Biscotti::MediaInput::Touch, "a touch's command says so");

    Keys keys;
    keys.a = true;
    Element paused = element;
    paused.paused = true;
    t = run(bar, paused, t + 1.1, t + 2);
    check(bar.pose(t).playToggle == 0, "paused, play shows its arrow");
    bar.keys(keys, t);
    check(bar.pose(t).buttons[int(Button::Play)].anim == ButtonAnim::KeyDecide, "A: KeyDecideB on play");
    out = bar.takeCommands();
    check(out.size() == 1 && out[0].command == Command::Play, "and it plays");
    check(out.size() == 1 && out[0].from == Biscotti::MediaInput::Button && bar.lastInput() == Biscotti::MediaInput::Button,
        "a button's command says so");
    t = run(bar, element, t, t + 0.5);
    check(bar.pose(t).playToggle == kToggleFrames, "playing, the pause bars");

    keys = Keys();
    keys.b = true;
    bar.keys(Keys(), t);
    bar.keys(keys, t + kFrame);
    auto actions = bar.takeActions();
    check(actions.size() == 1 && actions[0] == Action::Close, "B closes");

    // L and R skip on release, and R held past half a second skips nothing.
    bar.keys(Keys(), t);
    keys = Keys();
    keys.l = true;
    bar.keys(keys, t);
    bar.keys(Keys(), t + 0.1);
    out = bar.takeCommands();
    check(out.size() == 1 && out[0].command == Command::Seek && near(out[0].seconds, 0), "L goes back 10 seconds, no further than the start");
    keys = Keys();
    keys.r = true;
    bar.keys(keys, t);
    bar.keys(Keys(), t + 0.1);
    out = bar.takeCommands();
    check(out.size() == 1 && near(out[0].seconds, 25), "R goes forward 15");
    bar.keys(keys, t);
    bar.keys(keys, t + 0.6);
    bar.keys(Keys(), t + 0.7);
    check(count(bar.takeCommands(), Command::Seek) == 0, "R held past 30 frames skips nothing on release");

    check(bar.pose(t).screenSizeInvalid, "a 16:9 video's screen size can't be used");
    check(bar.pose(t).hq && bar.pose(t).hdBadge, "a 720-line video shows the HD badge and HQ");
}

void display()
{
    Toolbar bar;
    Element element = video();
    bar.open(element, 0);
    double t = run(bar, element, 0, 1);
    bar.touch(800, 456, t);
    bar.release(t);
    auto actions = bar.takeActions();
    check(actions.size() == 1 && actions[0] == Action::Display, "Display sends the video to the TV alone");
    Pose pose = bar.pose(t + 0.1);
    check(pose.top && pose.bar == BarAnim::Move && pose.displayDown, "BtoT, with the icon for bringing it back");
    check(bar.buttonAt(800, 456) < 0 && bar.buttonAt(800, 24) == int(Button::Display), "the touch areas move to the top");
    t = run(bar, element, t, t + 60);
    check(!bar.pose(t).hidden, "at the top the bar never hides");
    Keys keys;
    keys.stickPress = true;
    bar.keys(keys, t);
    check(!bar.pose(t).hidden, "and the stick doesn't hide it there");
    bar.touch(800, 24, t);
    bar.release(t);
    pose = bar.pose(t);
    check(bar.takeActions().size() == 1 && !pose.top && pose.bar == BarAnim::Move && !pose.displayDown, "and back down with TtoB");
}

void screenSize()
{
    Toolbar bar;
    Element element = video();
    element.videoWidth = 640;
    element.videoHeight = 480;
    bar.open(element, 0);
    double t = run(bar, element, 0, 1);
    check(!bar.pose(t).screenSizeInvalid && !bar.pose(t).hdBadge, "a 4:3 video can change screen size, and has no HD badge");
    bar.touch(740, 456, t);
    bar.release(t);
    check(bar.filled(), "screen size fills");
    double target = (16.0 / 9) / (4.0 / 3) * 0.997;
    // run() stops a frame short of t, so this update is the frame after the press.
    bar.update(element, t);
    check(near(bar.pose(t).zoom, 1 + (target - 1) * 0.25), "easing a quarter of the way a frame");
    t = run(bar, element, t + kFrame, t + 1);
    check(near(bar.pose(t).zoom, target), "until it gets there");
    check(bar.pose(t).screenSizeToggle == kToggleFrames, "with the shrink arrows");
}

void homeDuringDrag()
{
    Toolbar bar;
    Element element = video();
    bar.open(element, 0);
    double t = run(bar, element, 0, 1);
    bar.touch(301, 456, t);
    bar.touch(333, 456, t + kFrame);
    bar.takeCommands();
    bar.cancel(t + 2 * kFrame);
    auto out = bar.takeCommands();
    check(out.size() == 1 && out[0].command == Command::EndScrub, "HOME in a drag ends it where it got to, with no last seek");
    check(!bar.dragging(), "no drag after");
    bar.touch(333, 456, t + 3);
    check(bar.dragging(), "the next touch is a new one");
    bar.release(t + 3);
    bar.takeCommands();

    bar.touch(140, 456, t + 4);
    bar.cancel(t + 4.1);
    bar.release(t + 5);
    check(bar.takeCommands().empty(), "a button held through HOME doesn't decide");

    Keys keys;
    keys.l = true;
    bar.keys(keys, t + 6);
    bar.cancel(t + 6.1);
    bar.keys(keys, t + 7);
    bar.keys(Keys(), t + 7.1);
    check(bar.takeCommands().empty(), "nor does L held through it");
}

void scrub()
{
    Toolbar bar;
    Element element = video(270);
    element.currentTime = 0;
    bar.open(element, 0);
    double t = run(bar, element, 0, 1);
    Keys keys;
    keys.right = true;
    for (int frame = 0; frame <= 60; ++frame) {
        bar.update(element, t);
        bar.keys(keys, t);
        t += kFrame;
    }
    auto out = bar.takeCommands();
    check(out.front().command == Command::BeginScrub, "the D-pad scrubs like a drag");
    // 15 frames of ramp from a ninth, then 45 frames at a 270th of the length each.
    double ramp = 0;
    for (int held = 1; held <= 15; ++held)
        ramp += std::min(1.0, 1.0 / 9 + (8.0 / 9) * held / 15);
    check(near(out.back().seconds, ramp + 45, 1e-3), "a 270th of the length a frame once it gets going");
    bar.keys(Keys(), t);
    out = bar.takeCommands();
    check(out.size() == 1 && out[0].command == Command::EndScrub, "let go, the scrub ends");
}

// R held past half a second is double speed until it's let go, and a short press is the skip.
// The speed is the element's maxRate when that's less than 2, none when it plays every rate at 1,
// and letting go goes back to the rate it had.
void doubleSpeed()
{
    Toolbar bar;
    Element element = video();
    element.maxRate = 2;
    bar.open(element, 0);
    double t = run(bar, element, 0, 1);
    Keys held;
    held.r = true;
    std::vector<Present::MediaControls::Controls::Out> out;
    auto frames = [&](const Keys& keys, int count) {
        for (int frame = 0; frame < count; ++frame) {
            bar.update(element, t);
            bar.keys(keys, t);
            t += kFrame;
        }
    };

    frames(held, 31);
    check(!bar.fast() && bar.takeCommands().empty(), "R held for 30 frames hasn't asked for anything yet");
    frames(held, 1);
    out = bar.takeCommands();
    check(bar.fast() && out.size() == 1 && out[0].command == Command::Rate && near(out[0].seconds, 2), "one frame past that the element is asked for twice the speed");
    check(out[0].from == Biscotti::MediaInput::Button, "and it's the buttons' doing");
    frames(held, 120);
    check(bar.fast() && bar.takeCommands().empty(), "held on, it asks once");
    frames(Keys(), 1);
    out = bar.takeCommands();
    check(!bar.fast() && out.size() == 1 && out[0].command == Command::Rate && near(out[0].seconds, 1), "letting go puts the speed back to 1, and skips nothing");
    frames(Keys(), 5);
    check(bar.takeCommands().empty(), "and nothing more follows");

    frames(held, 10);
    frames(Keys(), 1);
    out = bar.takeCommands();
    check(!bar.fast() && out.size() == 1 && out[0].command == Command::Seek && near(out[0].seconds, 25), "a short press is the skip, with no speed asked");

    frames(held, 40);
    bar.takeCommands();
    bar.cancel(t);
    out = bar.takeCommands();
    check(!bar.fast() && out.size() == 1 && out[0].command == Command::Rate && near(out[0].seconds, 1), "HOME while it's held puts the speed back to 1");
    frames(held, 60);
    check(!bar.fast() && bar.takeCommands().empty(), "R still down after HOME asks for nothing");
    frames(Keys(), 2);
    frames(held, 40);
    out = bar.takeCommands();
    check(bar.fast() && out.size() == 1 && out[0].command == Command::Rate && near(out[0].seconds, 2), "let go and held again, it asks again");
    frames(Keys(), 1);
    out = bar.takeCommands();
    check(out.size() == 1 && near(out[0].seconds, 1), "and ends again");

    // While it's held, the other buttons do what they did.
    Keys both = held;
    frames(both, 40);
    bar.takeCommands();
    both.a = true;
    frames(both, 1);
    out = bar.takeCommands();
    check(count(out, Command::Pause) == 1 && count(out, Command::Rate) == 0, "A pauses with R held, and the speed stays");
    frames(Keys(), 1);
    bar.takeCommands();

    element.maxRate = 1.25;
    element.rate = 0.75;
    frames(held, 40);
    out = bar.takeCommands();
    check(bar.fast() && out.size() == 1 && out[0].command == Command::Rate && near(out[0].seconds, 1.25), "a cap of 1.25 is the speed R asks for");
    frames(Keys(), 1);
    out = bar.takeCommands();
    check(out.size() == 1 && out[0].command == Command::Rate && near(out[0].seconds, 0.75), "letting go goes back to the rate before, 0.75");

    element.maxRate = 0;
    element.rate = 1;
    frames(held, 60);
    check(!bar.fast() && bar.takeCommands().empty(), "an element that plays every rate at 1 doesn't go fast");
    frames(Keys(), 1);
    check(bar.takeCommands().empty(), "and letting go asks for nothing");

    // The page's viewMode moves the bar the way the Display button does.
    Toolbar page;
    page.open(element, 0);
    page.setTop(false, 1);
    check(!page.top() && page.takeActions().empty(), "the screens it's on already: nothing");
    page.setTop(true, 1);
    auto actions = page.takeActions();
    check(page.top() && actions.size() == 1 && actions[0] == Present::MediaToolbar::Action::Display, "the TV alone: the bar moves up and Display follows");
    check(page.pose(1).top && page.takeCues().empty(), "the pose has the bar at the top, with no sound");
    page.setTop(false, 2);
    actions = page.takeActions();
    check(!page.top() && actions.size() == 1, "both screens: back down");
}

void ended()
{
    Toolbar bar;
    Element element = video();
    bar.open(element, 0);
    double t = run(bar, element, 0, 1);
    Element done = element;
    done.paused = true;
    done.ended = true;
    done.currentTime = 100;
    t = run(bar, done, t, t + 30);
    Pose pose = bar.pose(t);
    check(!pose.hidden && pose.playToggle == 0, "ended: the bar stays up with play showing");
    check(bar.takeActions().empty(), "and nothing closes the player");
    bar.keys(Keys { true }, t);
    auto out = bar.takeCommands();
    check(out.size() == 1 && out[0].command == Command::Play, "A plays it again");
}

void error()
{
    Toolbar bar;
    Element element = video();
    bar.open(element, 0);
    Element failed = element;
    failed.error = 2;
    failed.paused = true;
    double t = run(bar, failed, 0, 1);
    check(bar.pose(t).playInvalid, "a failed element's play is dimmed");
    bar.keys(Keys { true }, t);
    check(bar.pose(t).buttons[int(Button::Play)].anim == ButtonAnim::KeyInvalid && bar.takeCommands().empty(), "A on it: KeyInvalid and nothing sent");
}

void noDuration()
{
    Toolbar bar;
    Element element = video(NAN);
    element.currentTime = 12;
    bar.open(element, 0);
    double t = run(bar, element, 0, 1);
    Pose pose = bar.pose(t);
    check(pose.knob == KnobAnim::Valid && near(pose.knobX, 271) && pose.played == 0, "no duration: ValidCf's flat knob at the start");
    check(pose.currentTime == "0:12" && pose.totalTime == "--:--", "the time counts with no total");
    bar.touch(400, 456, t);
    bar.release(t);
    check(bar.takeCommands().empty(), "the timeline can't be touched");
    Keys keys;
    keys.r = true;
    bar.keys(keys, t);
    bar.keys(Keys(), t + 0.1);
    check(bar.takeCommands().empty(), "nor skipped");

    Element live = video(INFINITY);
    bar.open(live, 0);
    pose = bar.pose(0);
    check(near(pose.knobX, 571) && near(pose.played, 308), "live: the knob stays at the end");
}

}

using Cue = Present::MediaControls::Cue;

// A finger down and up on x, and the cues it made.
std::vector<Cue> tap(Toolbar& bar, double x, double& t)
{
    bar.takeCues();
    bar.touch(x, 456, t);
    bar.release(t + 0.1);
    t += 1;
    return bar.takeCues();
}

void cues()
{
    printf("sounds\n");
    using Cues = std::vector<Cue>;
    Element element = video();
    Toolbar bar;
    bar.open(element, 0);
    double t = run(bar, element, 0, 1);

    check(tap(bar, 140, t).empty(), "pause: none");
    check(tap(bar, 690, t).empty(), "HQ: none");
    check(tap(bar, 740, t).empty(), "the size button: none");
    check(tap(bar, 50, t) == Cues({ Cue::TouchOn, Cue::Close }), "Close: touch on, then cancel");
    bar.open(element, t);
    t = run(bar, element, t, t + 1);
    check(tap(bar, 800, t) == Cues({ Cue::TouchOn, Cue::Display }), "the TV button: touch on, then its own wave");

    bar.open(element, t);
    t = run(bar, element, t, t + 1);
    bar.takeCues();
    bar.touch(bar.pose(t).knobX, 456, t);
    bar.touch(bar.pose(t).knobX + 30, 456, t + 0.1);
    bar.release(t + 0.2);
    check(bar.takeCues().empty(), "the knob, a drag and letting go: none");
    t += 1;
    bar.takeCues();
    bar.touch(140, 456, t);
    bar.touch(40, 456, t + 0.1);
    bar.touch(41, 456, t + 0.2);
    bar.release(t + 0.3);
    check(bar.takeCues().empty(), "sliding off pause: none");
    t += 1;

    Element paused = element;
    paused.paused = true;
    run(bar, paused, t, t + 1);
    t += 1;
    check(tap(bar, 140, t) == Cues({ Cue::TouchOn }), "play: touch on");
    paused.ended = true;
    run(bar, paused, t, t + 1);
    t += 1;
    check(tap(bar, 140, t) == Cues({ Cue::TouchOn }), "play again after the end: touch on");

    run(bar, element, t, t + 1);
    t += 1;
    bar.takeCues();
    Keys keys;
    keys.a = true;
    bar.keys(keys, t);
    check(bar.takeCues().empty(), "A on pause: none");
    bar.keys(Keys(), t + 0.1);
    keys = Keys();
    keys.b = true;
    bar.keys(keys, t + 1);
    check(bar.takeCues() == Cues({ Cue::TouchOn, Cue::Back }), "B: touch on, then the previous wave");
    keys = Keys();
    keys.l = true;
    bar.keys(Keys(), t + 3.1);
    bar.keys(keys, t + 3.2);
    bar.keys(Keys(), t + 3.3);
    check(bar.takeCues().empty(), "a skip makes none");

    Toolbar hidden;
    hidden.open(element, 0);
    double h = run(hidden, element, 0, 40);
    hidden.touch(140, 456, h);
    check(hidden.takeCues().empty(), "a touch that only brings the bar back makes none");

    Toolbar noKnob;
    Element live = video(std::numeric_limits<double>::infinity());
    noKnob.open(live, 0);
    double u = run(noKnob, live, 0, 1);
    noKnob.touch(271 + 100, 456, u);
    check(noKnob.takeCues().empty(), "a timeline that can't seek has no knob to grab");
}

void quality()
{
    printf("HQ\n");
    Toolbar bar;
    Element element = video();
    bar.open(element, 0);
    double t = run(bar, element, 0, 1);
    bar.takeCues();

    // A single file has nothing to step to.
    bar.touch(690, 456, t);
    check(bar.pose(t).buttons[int(Button::Quality)].anim == ButtonAnim::Select, "a touch on the HQ slot takes it");
    bar.release(t + 0.1);
    check(bar.pose(t + 0.1).buttons[int(Button::Quality)].anim == ButtonAnim::KeyInvalid, "with no variant above it shows Invalid");
    check(bar.takeCommands().empty(), "and asks for nothing");
    bar.takeCues();

    Element ladder = element;
    ladder.qualityUp = true;
    t = run(bar, ladder, t + 0.2, t + 1);
    bar.touch(690, 456, t);
    bar.release(t + 0.1);
    auto out = bar.takeCommands();
    check(out.size() == 1 && out[0].command == Command::Quality, "with one above it asks for the step up");
    check(bar.pose(t + 0.1).buttons[int(Button::Quality)].anim == ButtonAnim::Decide, "and decides");
    auto cues = bar.takeCues();
    check(cues.empty(), "with no sound");

    // Slid off, nothing happens.
    bar.touch(690, 456, t + 1);
    bar.touch(40, 456, t + 1.1);
    bar.release(t + 1.2);
    check(bar.takeCommands().empty(), "lifted off it, nothing");

    Toolbar off;
    off.open(ladder, 0, false, false);
    double w = run(off, ladder, 0, 1);
    off.touch(690, 456, w);
    off.release(w + 0.1);
    check(!off.pose(w).hq && off.takeCommands().empty() && off.takeCues().empty(), "with the button off the slot is dead and silent");

    Toolbar keyBar;
    keyBar.open(ladder, 0);
    double u = run(keyBar, ladder, 0, 1);
    check(keyBar.pose(u).hdBadge && keyBar.pose(u).hq, "the badge still follows the picture");
    Element small = ladder;
    small.videoHeight = 360;
    u = run(keyBar, small, u, u + 1);
    check(!keyBar.pose(u).hdBadge && keyBar.pose(u).hq, "a 360-line picture has no badge, and HQ stays");
}

void menuSlot()
{
    printf("settings button\n");
    Toolbar bar;
    Element element = video();
    bar.open(element, 0);
    bar.setMenuSlot(true);
    bar.setMenuUsable(false);
    double t = run(bar, element, 0, 1);
    check(bar.pose(t).menu && bar.pose(t).hq && !bar.pose(t).hdBadge, "the quality slot is the settings button, with no HD badge");
    check(bar.pose(t).menuInvalid, "dim while the menu has nothing");
    bar.touch(690, 456, t);
    bar.release(t + 0.1);
    check(bar.takeActions().empty() && bar.takeCommands().empty(), "a tap on it then does nothing");
    check(bar.pose(t + 0.1).buttons[int(Button::Quality)].anim == ButtonAnim::KeyInvalid, "and shows Invalid");
    bar.takeCues();

    bar.setMenuUsable(true);
    t = run(bar, element, t + 0.2, t + 1);
    check(!bar.pose(t).menuInvalid, "lit once the menu has something");
    bar.touch(690, 456, t);
    bar.release(t + 0.1);
    auto actions = bar.takeActions();
    check(actions.size() == 1 && actions[0] == Action::Menu, "a tap asks for the menu");
    check(bar.takeCommands().empty(), "and steps no quality");
    auto cues = bar.takeCues();
    check(cues.size() == 1 && cues[0] == Present::MediaControls::Cue::TouchOn, "with the touch-on sound");

    Keys plus;
    plus.plus = true;
    bar.keys(plus, t + 1);
    bar.keys(Keys { }, t + 1.1);
    actions = bar.takeActions();
    check(actions.size() == 1 && actions[0] == Action::Menu, "+ asks for it too");
    check(bar.pose(t + 1).buttons[int(Button::Quality)].anim == ButtonAnim::KeyDecide, "with KeyDecide on the slot");

    Toolbar hq;
    hq.open(element, 0);
    double u = run(hq, element, 0, 1);
    hq.keys(plus, u);
    hq.keys(Keys { }, u + 0.1);
    check(hq.takeActions().empty(), "without the menu + does nothing");
}

int main()
{
    quality();
    menuSlot();
    cues();
    times();
    showAndHide();
    wakeSaysWasHidden();
    tapAndX();
    drag();
    buttons();
    display();
    screenSize();
    homeDuringDrag();
    scrub();
    doubleSpeed();
    ended();
    error();
    noDuration();
    printf("%s\n", failures ? "media-toolbar-test: FAILED" : "media-toolbar-test: all passed");
    return failures ? 1 : 0;
}
