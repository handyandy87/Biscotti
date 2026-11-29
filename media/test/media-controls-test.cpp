// Mac checks for Present::MediaControls, the controls an app draws over a page's <video>: the panel's
// layout, when it shows and hides, a drag on the timeline, the time text, and what an element that
// ends, fails, stalls, has only sound, or gives way to another one does to them. Each check feeds the
// controls a recorded run of element states a frame at a time, the way the app does.
//   media-controls-test

#include "MediaControls.h"

#include <cmath>
#include <cstdio>
#include <memory>
#include <string>

using namespace Present::MediaControls;

namespace {

int failures = 0;

void check(bool ok, const char* what)
{
    printf("%s %s\n", ok ? "  ok  " : "  FAIL", what);
    if (!ok)
        ++failures;
}

bool near(double a, double b)
{
    return std::fabs(a - b) < 1e-6;
}

constexpr double kFrame = 1.0 / 30;
constexpr double kTextWidth = 50;

Element video(uint64_t id)
{
    Element element;
    element.id = id;
    element.box = { 0, 0, 640, 360 };
    element.video = true;
    element.controls = true;
    element.readyState = 4;
    element.networkState = 1;
    element.hasVideo = true;
    element.hasAudio = true;
    element.duration = 100;
    return element;
}

Element playing(Element element, double time)
{
    element.paused = false;
    element.currentTime = time;
    return element;
}

// Feeds the same state every frame from one time up to another.
void run(Controls& controls, const Element& element, double from, double to)
{
    for (double t = from; t < to - 1e-9; t += kFrame)
        controls.update(element, t);
}

Layout layoutOf(const Controls& controls)
{
    return controls.layOut(1, kTextWidth, kTextWidth);
}

// A tap: down and up at the same point.
void tap(Controls& controls, double x, double y, double now)
{
    Layout layout = layoutOf(controls);
    controls.press(layout, x, y, now);
    controls.release(layout, x, y);
}

bool sent(Controls& controls, Command command)
{
    for (auto& out : controls.takeCommands()) {
        if (out.command == command)
            return true;
    }
    return false;
}

void timeText()
{
    check(formatTime(7) == "0:07", "7 s is 0:07, the minutes unpadded");
    check(formatTime(754) == "12:34", "754 s is 12:34");
    check(formatTime(3723) == "1:02:03", "an hour and more is h:mm:ss");
    check(formatTime(-5) == "-0:05", "a negative time gets a minus");
    check(formatTime(NAN) == "0:00" && formatTime(INFINITY) == "0:00", "a time that isn't a number is 0:00");
    Element element = video(1);
    element.currentTime = 65;
    check(durationText(element) == "1:40", "the right slot is the whole duration, with no minus");
    check(currentTimeText(element) == "1:05", "the left slot is the current time");
}

void layout()
{
    Box box { 0, 0, 640, 360 };
    Layout l = layOut(box, 1, true, kTextWidth, kTextWidth, 0.5, 0.75);
    check(near(l.panel.y, 312) && near(l.panel.height, 48), "the panel is 48 px along the bottom");
    check(near(l.playPause.x, 8) && near(l.playPause.width, 48), "play is 48 px with 8 px either side");
    check(near(l.currentTime.x, 72), "the current time follows");
    check(near(l.timeline.x, 138) && near(l.timeline.width, 364) && near(l.timeline.height, 10), "the timeline takes what's left, 10 px tall");
    check(near(l.duration.x, 518), "the duration follows the timeline");
    check(near(l.fullscreen.x, 584) && near(l.fullscreen.x + l.fullscreen.width + 8, 640), "fullscreen ends the row at the box's edge");
    check(near(l.timeline.y, 312 + 19), "the timeline sits in the middle of the panel");
    check(near(l.played.width, 182), "played runs to the thumb's middle, half way");
    check(near(l.buffered.x, 138 + 182) && near(l.buffered.width, 273 - 182), "buffered runs from there to the range's end");
    Layout start = layOut(box, 1, true, kTextWidth, kTextWidth, 0, 0);
    check(near(start.played.width, 11), "at 0 played still reaches the thumb's middle, 11 px");
    check(start.buffered.empty(), "no buffered fill when nothing is ahead");
    check(near(start.thumb.x, 132) && near(start.thumb.width, 22), "the thumb starts 7 px past the track's inner edge");
    Layout end = layOut(box, 1, true, kTextWidth, kTextWidth, 1, 1);
    check(near(end.thumb.x, 132 + 364 - 2 - 22), "and travels the track less its own width");
    check(near(fractionAt(l, 138 + 4), 0) && near(fractionAt(l, 138 + 4 + 171), 0.5) && near(fractionAt(l, 1000), 1),
        "a touch puts the thumb's middle under it");
    Layout noTimeline = layOut(box, 1, false, kTextWidth, kTextWidth, 0, 0);
    check(near(noTimeline.playPause.x, 264) && near(noTimeline.fullscreen.x, 328), "with no timeline, play and fullscreen sit in the middle");
    check(near(l.overlayPlay.x, 272) && near(l.overlayPlay.y, 132) && near(l.overlayPlay.width, 96), "the overlay play is 96 px in the middle");
    Layout zoomed = layOut({ 0, 0, 1280, 720 }, 2, true, kTextWidth, kTextWidth, 0, 0);
    check(near(zoomed.panel.height, 96) && near(zoomed.playPause.width, 96), "the controls follow the page's zoom");
}

// Before the first play only the overlay button shows, and once playback starts it's gone for good.
void firstPlay()
{
    Controls controls;
    Element element = video(1);
    run(controls, element, 0, 1);
    check(controls.overlayPlay() && !controls.panelShown(), "before the first play only the overlay play shows");
    Layout layout = layoutOf(controls);
    check(controls.partAt(layout, 320, 180) == Part::OverlayPlay, "the middle of the video is the overlay button");
    check(controls.partAt(layout, 20, 340) == Part::Root, "the panel's place is just the video while it's hidden");
    tap(controls, 320, 180, 1);
    check(sent(controls, Command::Play), "a tap on the overlay button plays");
    // The press also went to the element, which it hid the panel for: it stays hidden as it plays.
    run(controls, playing(element, 0), 1, 2);
    check(!controls.overlayPlay(), "the overlay button goes when playback starts");
    check(!controls.panelShown(), "a play from the overlay button starts with the panel hidden");
    tap(controls, 320, 100, 2);
    run(controls, playing(element, 1), 2, 2.2);
    check(controls.panelOpacity() == 1, "a tap on the video brings the panel up in 0.1 s");
    run(controls, playing(element, 1), 2.2, 16.9);
    check(controls.panelShown(), "it stays up while the pointer is over the video");
    run(controls, playing(element, 1), 16.9, 17.1);
    check(controls.panelShown() && controls.panelOpacity() < 1, "15 s after the tap it starts to fade");
    run(controls, playing(element, 1), 17.1, 17.4);
    check(!controls.panelShown(), "and it's gone 0.3 s later");
    run(controls, element, 17.4, 18);
    check(controls.panelOpacity() == 1 && !controls.overlayPlay(), "a pause brings the panel back, not the overlay button");
}

// Waiting for data after the press shows the panel as soon as playback starts.
void firstPlayAfterWait()
{
    Controls controls;
    Element element = video(1);
    element.readyState = 1;
    run(controls, element, 0, 1);
    tap(controls, 320, 180, 1);
    run(controls, playing(element, 0), 1, 2);
    Element ready = playing(element, 0);
    ready.readyState = 4;
    run(controls, ready, 2, 2.1);
    check(controls.panelOpacity() == 1, "a play that waited first shows the panel when it starts");
    run(controls, ready, 2.1, 16.9);
    check(controls.panelShown(), "the progress tick leaves it while the pointer is over the video");
    run(controls, ready, 16.9, 17.5);
    check(!controls.panelShown(), "the 15 s timer hides it");
}

// A play the page starts, with the pointer somewhere else, loses the panel to the progress tick.
void scriptPlay()
{
    Controls controls;
    Element element = video(1);
    run(controls, element, 0, 1);
    run(controls, playing(element, 0), 1, 1.2);
    check(controls.panelOpacity() == 1, "a play from script shows the panel");
    run(controls, playing(element, 0), 1.2, 1.6);
    check(!controls.panelShown(), "the first progress tick with the pointer off the video hides it");
}

// While it plays, a press on the panel keeps it up and one on the rest of the video toggles it.
void toggles()
{
    Controls controls;
    Element element = video(1);
    run(controls, element, 0, 1);
    run(controls, playing(element, 0), 1, 2);
    tap(controls, 320, 100, 2);
    run(controls, playing(element, 1), 2, 3);
    check(controls.panelOpacity() == 1, "a tap brings the panel up");
    tap(controls, 320, 100, 3);
    run(controls, playing(element, 2), 3, 3.4);
    check(!controls.panelShown(), "another tap on the video hides it");
    tap(controls, 320, 100, 3.4);
    run(controls, playing(element, 2), 3.4, 13);
    Layout layout = layoutOf(controls);
    check(controls.press(layout, 32, 336, 13) == Part::PlayPause, "the play button is the panel's first part");
    check(controls.art(Part::PlayPause) == Art::Pressed, "it shows pressed while the finger is on it");
    controls.release(layout, 32, 336);
    check(sent(controls, Command::Pause), "a click on it while playing pauses");
    run(controls, playing(element, 12), 13, 27.9);
    check(controls.panelShown(), "a press on the panel starts the 15 s over");
    run(controls, playing(element, 12), 27.9, 30);
    check(controls.panelShown(), "and the timer doesn't hide it while the pointer is on the panel");
    Layout moved = layoutOf(controls);
    controls.pointer(moved, 700, 100);
    run(controls, playing(element, 12), 30, 30.6);
    check(!controls.panelShown(), "the pointer leaving the video lets the progress tick hide it");

    Controls paused;
    run(paused, element, 0, 1);
    run(paused, playing(element, 0), 1, 1.5);
    run(paused, element, 1.5, 2);
    check(paused.panelOpacity() == 1, "a paused video keeps its panel");
    tap(paused, 320, 100, 2);
    run(paused, element, 2, 5);
    check(!paused.panelShown(), "a tap hides it even paused, and it stays hidden");
    tap(paused, 320, 100, 5);
    run(paused, element, 5, 30);
    check(paused.panelOpacity() == 1, "the next tap brings it back, with no timer while paused");
    Layout l = layoutOf(paused);
    paused.release(l, 0, 0);
    paused.press(l, 32, 336, 30);
    paused.release(l, 32, 336);
    check(sent(paused, Command::Play), "a click on play while paused plays");
    paused.press(l, 600, 336, 30);
    paused.release(l, 600, 336);
    check(paused.takeFullscreenRequest(), "the fullscreen button asks for full screen");
    paused.press(l, 32, 336, 30);
    paused.release(l, 300, 100);
    check(!sent(paused, Command::Play), "a press that lifts somewhere else clicks nothing");
}

void seekDrag()
{
    Controls controls;
    Element element = video(1);
    run(controls, element, 0, 1);
    run(controls, playing(element, 10), 1, 2);
    tap(controls, 320, 100, 2);
    run(controls, playing(element, 11), 2, 3);
    Layout layout = layoutOf(controls);
    check(controls.press(layout, 138 + 4 + 171, 336, 3) == Part::Timeline, "the timeline takes the press");
    auto out = controls.takeCommands();
    check(out.size() == 2 && out[0].command == Command::BeginScrub && out[1].command == Command::Seek && near(out[1].seconds, 50),
        "a press on the timeline starts scrubbing and seeks under the finger");
    check(controls.dragging() && controls.art(Part::Timeline) == Art::Pressed, "the thumb shows pressed during the drag");
    run(controls, playing(element, 11), 3, 3.5);
    controls.drag(layout, 138 + 4 + 342, 336);
    out = controls.takeCommands();
    check(out.size() == 1 && out[0].command == Command::Seek && near(out[0].seconds, 100), "the drag seeks as it goes, to the end");
    check(near(controls.fraction(), 1), "the thumb follows the finger, not the element");
    controls.drag(layout, 138 + 4 + 342, 336);
    check(controls.takeCommands().empty(), "no seek for a drag that doesn't move the thumb");
    run(controls, playing(element, 11), 3.5, 20);
    check(controls.panelOpacity() == 1, "the panel stays up during a drag");
    controls.release(layout, 138 + 4 + 342, 336);
    out = controls.takeCommands();
    check(out.size() == 1 && out[0].command == Command::EndScrub, "lifting ends the scrub");
    check(out.size() == 1 && out[0].from == Biscotti::MediaInput::Touch, "a touch's commands say so");
    run(controls, playing(element, 99), 20, 21);
    check(!controls.dragging() && near(controls.fraction(), 0.99), "the thumb goes back to the element's time");
    controls.click(Part::PlayPause);
    out = controls.takeCommands();
    check(out.size() == 1 && out[0].command == Command::Pause && out[0].from == Biscotti::MediaInput::Button, "a button's click says so");
}

void ended()
{
    Controls controls;
    Element element = video(1);
    run(controls, element, 0, 1);
    run(controls, playing(element, 99), 1, 2);
    Element done = element;
    done.ended = true;
    done.currentTime = 100;
    run(controls, done, 2, 3);
    check(controls.panelOpacity() == 1 && !controls.showsPause(), "at the end the panel is up with play on it");
    check(controls.tvNotice() == TvNotice::Finished, "the TV says the video finished");
    check(!controls.overlayPlay(), "the overlay button stays away");
    Layout layout = layoutOf(controls);
    controls.press(layout, 32, 336, 3);
    controls.release(layout, 32, 336);
    check(sent(controls, Command::Play), "play after the end plays again");
}

void error()
{
    Controls early;
    Element element = video(1);
    run(early, element, 0, 1);
    Element failed = element;
    failed.error = 2;
    run(early, failed, 1, 2);
    check(early.takeError() == 0, "one that fails before anything asks it to play raises nothing");

    Controls controls;
    run(controls, element, 0, 1);
    Element started = playing(element, 0);
    run(controls, started, 1, 2);
    failed = started;
    failed.error = 2;
    run(controls, failed, 2, 3);
    check(controls.takeError() == 2901, "a network error raises the dialog as 112-2901");
    run(controls, failed, 3, 4);
    check(controls.takeError() == 0, "once");
    check(controls.tvNotice() == TvNotice::Error, "the TV says an error happened");
    Element decode = started;
    decode.error = 3;
    run(controls, decode, 4, 5);
    check(controls.takeError() == 0, "an error that changes kind without clearing isn't a new one");
    run(controls, started, 5, 6);
    run(controls, decode, 6, 7);
    check(controls.takeError() == 2902, "a decode error after a reload is 112-2902");
    Element aborted = started;
    aborted.error = 1;
    Controls other;
    run(other, aborted, 0, 1);
    check(other.takeError() == 0, "an abort raises nothing");
    Element none = element;
    none.networkState = 3;
    none.error = 4;
    Controls unsupported;
    run(unsupported, none, 0, 1);
    check(unsupported.takeError() == 0, "a source that can't play raises nothing on its own");
    check(unsupported.overlayPlay() && unsupported.art(Part::OverlayPlay) == Art::Disabled, "its overlay button is the slashed one");
    none.paused = false;
    run(unsupported, none, 1, 2);
    check(unsupported.takeError() == 2903, "and 112-2903 once a script asks it to play");
}

void stall()
{
    Controls controls;
    Element element = video(1);
    run(controls, element, 0, 1);
    run(controls, playing(element, 0), 1, 3);
    check(!controls.panelShown(), "the panel went with the first progress tick");
    Element stalled = playing(element, 2);
    stalled.readyState = 2;
    run(controls, stalled, 3, 3.2);
    check(controls.panelOpacity() == 1, "a stall stops playback, which brings the panel up");
    run(controls, stalled, 3.2, 7);
    check(controls.spinner(7).phase == Spinner::Phase::Hidden, "the spinner waits 4 s into a stall");
    run(controls, stalled, 7, 7.2);
    Spinner spinner = controls.spinner(7.2);
    check(spinner.phase == Spinner::Phase::In, "then In");
    run(controls, stalled, 7.2, 8);
    check(controls.spinner(8).phase == Spinner::Phase::Loop, "then Default, looped");
    run(controls, playing(element, 2), 8, 8.1);
    check(controls.spinner(8.1).phase == Spinner::Phase::Out, "the wait ends with Out");
    run(controls, playing(element, 2), 8.1, 8.3);
    check(controls.spinner(8.3).phase == Spinner::Phase::Out, "which runs on after playback resumed");
    check(controls.panelShown(), "the panel from the stall stays up");
    run(controls, playing(element, 3), 8.3, 9.4);
    check(controls.spinner(9.4).phase == Spinner::Phase::Hidden, "and Out is gone after its 80 frames");
    run(controls, playing(element, 3), 9.4, 23.5);
    check(!controls.panelShown(), "until the progress tick after playback picks up");

    Controls start;
    run(start, element, 0, 1);
    Element opening = playing(element, 0);
    opening.readyState = 1;
    run(start, opening, 1, 2.1);
    check(start.spinner(2.1).phase == Spinner::Phase::In, "right after a play it waits only 1 s");
}

// Feeds one element each frame and returns the spinner's phase at the end.
Spinner::Phase phaseAfter(Controls& controls, const Element& element, double from, double to)
{
    run(controls, element, from, to);
    return controls.spinner(to - kFrame).phase;
}

void spinnerOut()
{
    using Phase = Spinner::Phase;
    Element base = video(1);
    Element stalled = playing(base, 2);
    stalled.readyState = 2;

    // A short wait never shows.
    Controls brief;
    run(brief, base, 0, 1);
    run(brief, stalled, 1, 1.8);
    check(brief.spinner(1.8).phase == Phase::Hidden, "a 0.8 s wait after a play shows nothing yet");
    run(brief, playing(base, 2), 1.8, 4);
    check(brief.spinner(4).phase == Phase::Hidden, "and nothing plays Out when it ends");

    // Out's frames count from the end of the wait.
    Controls controls;
    run(controls, base, 0, 1);
    run(controls, stalled, 1, 6);
    check(controls.spinner(6).phase == Phase::Loop, "a 5 s wait is in Default");
    run(controls, playing(base, 2), 6, 6.5);
    Spinner out = controls.spinner(6.5);
    check(out.phase == Phase::Out && out.frame >= 28 && out.frame <= 32, "Out starts at the end of the wait, 30 frames in at 0.5 s");
    check(phaseAfter(controls, playing(base, 2), 6.5, 7.3) == Phase::Out, "Out still plays at 1.3 s");
    check(phaseAfter(controls, playing(base, 2), 7.3, 7.4) == Phase::Hidden, "Out is gone after 80 frames");

    // Out is played to its end even if a new short wait begins inside it, and the new wait waits.
    Controls again;
    run(again, base, 0, 1);
    run(again, stalled, 1, 6);
    run(again, playing(base, 2), 6, 6.2);
    run(again, stalled, 6.2, 6.5);
    check(again.spinner(6.5).phase == Phase::Out, "a new wait inside Out leaves Out playing");
    run(again, stalled, 6.5, 7.4);
    check(again.spinner(7.4).phase != Phase::Out, "and Out is not played twice");

    // A seek is a wait, with the same delay, and a stall inside it is the same wait.
    Controls seek;
    run(seek, playing(base, 2), 0, 1);
    Element seeking = playing(base, 2);
    seeking.seeking = true;
    seeking.readyState = 1;
    run(seek, seeking, 1, 4);
    check(seek.spinner(4).phase == Phase::Hidden, "a 3 s seek shows nothing");
    Element stuck = playing(base, 2);
    stuck.readyState = 2;
    run(seek, stuck, 4, 5.2);
    check(seek.spinner(5.2).phase != Phase::Hidden, "the stall after the seek carries on the same wait, 4 s since it began");
    run(seek, playing(base, 2), 5.2, 5.3);
    check(seek.spinner(5.3).phase == Phase::Out, "and ends with Out");

    // A pause in the middle of a stall ends the wait.
    Controls paused;
    run(paused, base, 0, 1);
    run(paused, stalled, 1, 6);
    Element pause = stalled;
    pause.paused = true;
    run(paused, pause, 6, 6.2);
    check(paused.spinner(6.2).phase == Phase::Out, "a pause during a stall plays Out");
    run(paused, pause, 6.2, 8);
    check(paused.spinner(8).phase == Phase::Hidden, "and the spinner is gone");

    // Each element has its own: two on a page.
    Controls first;
    Controls second;
    Element other = video(2);
    run(first, base, 0, 1);
    run(second, other, 0, 1);
    run(first, stalled, 1, 6);
    run(second, playing(other, 2), 1, 6);
    check(first.spinner(6).phase != Phase::Hidden && second.spinner(6).phase == Phase::Hidden, "a stall on one video leaves the other's spinner alone");

    // An ended video or an error is no wait.
    Controls ended;
    run(ended, base, 0, 1);
    Element finished = stalled;
    finished.ended = true;
    run(ended, finished, 1, 6);
    check(ended.spinner(6).phase == Phase::Hidden, "an ended element never waits");
}

void audio()
{
    Element element = video(1);
    element.hasVideo = false;
    check(audioOnly(element), "a video with sound and no picture shows the speaker");
    element.readyState = 0;
    check(!audioOnly(element), "not before its tracks are known");
    Element tag = video(2);
    tag.video = false;
    tag.box = { };
    Controls controls;
    run(controls, tag, 0, 1);
    check(!controls.drawn() && !controls.overlayPlay() && controls.partAt(layoutOf(controls), 10, 10) == Part::None,
        "an <audio> gets nothing");
    Element bare = video(3);
    bare.controls = false;
    Controls none;
    run(none, bare, 0, 1);
    check(!none.drawn() && !none.overlayPlay(), "a video without controls gets nothing");
    Element live = video(4);
    live.duration = INFINITY;
    Controls stream;
    run(stream, live, 0, 1);
    run(stream, playing(live, 5), 1, 2);
    check(!stream.timeline() && !layoutOf(stream).timelineShown, "a live video has no timeline row");
}

// One video at a time: when another starts, the engine pauses the first, whose panel comes up.
void takeover()
{
    Controls first;
    Controls second;
    Element a = video(1);
    Element b = video(2);
    b.box = { 0, 400, 640, 360 };
    run(first, a, 0, 1);
    run(second, b, 0, 1);
    run(first, playing(a, 0), 1, 3);
    run(second, b, 1, 3);
    check(!first.panelShown() && second.overlayPlay(), "the first plays with its panel gone, the second waits");
    tap(second, 320, 580, 3);
    check(sent(second, Command::Play), "the second's overlay plays it");
    run(first, a, 3, 4);
    run(second, playing(b, 0), 3, 4);
    check(first.panelOpacity() == 1 && !first.overlayPlay(), "the first, paused by the engine, shows its panel");
    check(!second.overlayPlay(), "the second's overlay button is gone");
    Controls reused;
    run(reused, playing(a, 5), 0, 1);
    run(reused, b, 1, 2);
    check(reused.overlayPlay(), "a new element in the same controls starts over");
}

void pauseMark()
{
    Controls controls;
    Element element = video(1);
    run(controls, element, 0, 1);
    run(controls, playing(element, 0), 1, 2);
    controls.leftFullscreen(2, Biscotti::MediaInput::Button);
    check(sent(controls, Command::Pause), "leaving full screen while playing pauses");
    check(controls.pauseMarkFrame(2) == 0 && controls.pauseMarkFrame(2.5) == 30, "and runs the pause mark");
    check(controls.pauseMarkFrame(3.5) == -1, "for 90 frames");
    run(controls, element, 2, 4);
    controls.leftFullscreen(4, Biscotti::MediaInput::Touch);
    check(controls.takeCommands().empty() && controls.pauseMarkFrame(4) == -1, "leaving it paused does neither");
    check(controls.tvNotice() == TvNotice::Paused, "the TV says Paused while it's paused");
}

} // namespace

Element audioBar(uint64_t id)
{
    Element element = video(id);
    element.video = false;
    element.hasVideo = false;
    element.box = { 0, 0, 300, 40 };
    return element;
}

void audioControls()
{
    printf("an <audio controls>\n");
    Controls controls;
    Element element = audioBar(1);
    run(controls, element, 0, 1);
    check(controls.drawn() && controls.audioBar(), "an <audio> that asked for controls is drawn");
    check(controls.panelOpacity() == 1 && !controls.overlayPlay(), "the bar is up before the first play, with no big play button");
    Layout layout = layoutOf(controls);
    check(!layout.fullscreenShown && layout.fullscreen.width == 0, "no full-screen button");
    check(layout.playPause.x > 0 && layout.timeline.width > 0 && layout.timelineShown, "play and the timeline are laid out in its box");
    check(controls.partAt(layout, layout.playPause.x + 2, layout.playPause.y + 2) == Part::PlayPause, "a press lands on play");
    check(controls.partAt(layout, layout.panel.x + layout.panel.width - 2, layout.panel.y + 2) != Part::Fullscreen,
        "and the right end isn't a full-screen button");

    tap(controls, layout.playPause.x + 2, layout.playPause.y + 2, 1);
    check(sent(controls, Command::Play), "a tap on play plays it");
    run(controls, playing(element, 5), 1, 40);
    check(controls.panelOpacity() == 1, "the bar stays up while it plays, long past a video's 15 s");
    Layout again = layoutOf(controls);
    run(controls, playing(element, 5), 40, 41);
    controls.press(again, again.timeline.x + again.timeline.width / 2, again.timeline.y + 1, 41);
    check(controls.dragging(), "the timeline takes a drag");
    controls.release(again, again.timeline.x + again.timeline.width / 2, again.timeline.y + 1);
    controls.takeCommands();
    check(controls.takeError() == 0, "nothing asked for a dialog");

    Element failed = audioBar(2);
    failed.error = 4;
    failed.paused = false;
    Controls broken;
    run(broken, failed, 0, 1);
    check(broken.takeError() == 0, "a failed <audio> asks for no video dialog");

    Element hidden = audioBar(3);
    hidden.controls = false;
    Controls plain;
    run(plain, hidden, 0, 1);
    check(!plain.drawn() && plain.panelOpacity() == 0, "an <audio> without controls draws nothing");

    Layout box = layoutOf(controls);
    check(controls.partAt(box, box.root.x + 150, box.root.y + 1) != Part::Root, "the rest of its box belongs to the page");
}

// The pick a Captions command carries, -2 for no Captions command.
double captionsPick(Controls& controls)
{
    double pick = -2;
    for (auto& out : controls.takeCommands()) {
        if (out.command == Command::Captions)
            pick = out.seconds;
    }
    return pick;
}

// CC sits left of the full-screen button when the app asks for it and the video has tracks, turns
// the showing track off, and brings back the one that showed last.
void captions()
{
    Controls controls;
    Element element = playing(video(1), 10);
    element.captionTracks = 2;
    element.captionTrack = -1;
    run(controls, element, 0, 1);
    check(!layoutOf(controls).captionsShown, "no CC unless the app asks for it");
    controls.click(Part::Captions);
    check(captionsPick(controls) == -2, "and a click on it does nothing then");
    controls.setCaptionsButton(true);
    Layout layout = layoutOf(controls);
    check(layout.captionsShown && near(layout.fullscreen.x - layout.captions.x, 64), "CC is a button left of the full-screen one");
    check(controls.partAt(layout, layout.captions.x + 4, layout.captions.y + 4) == Part::Captions || !controls.panelShown(),
        "a touch on it is CC's while the panel shows");
    check(std::string(name(Part::Captions)) == "CC" && isButton(Part::Captions), "it logs as CC and is a button");
    controls.click(Part::Captions);
    check(captionsPick(controls) == 0, "with nothing showing, CC turns the first track on");
    element.captionTrack = 1;
    run(controls, element, 1, 2);
    controls.click(Part::Captions);
    check(captionsPick(controls) == -1, "with a track showing, CC turns it off");
    element.captionTrack = -1;
    run(controls, element, 2, 3);
    controls.click(Part::Captions);
    check(captionsPick(controls) == 1, "and back on to the one that showed last");
    element.captionTracks = 0;
    run(controls, element, 3, 4);
    check(!layoutOf(controls).captionsShown, "a video with no tracks has no CC");
    Layout plain = layOut({ 0, 0, 640, 360 }, 1, true, kTextWidth, kTextWidth, 0, 0);
    Layout withCc = layOut({ 0, 0, 640, 360 }, 1, true, kTextWidth, kTextWidth, 0, 0, true, true);
    check(near(plain.timeline.width - withCc.timeline.width, 64), "the timeline gives CC its room");
}

// The settings button sits left of CC when the app says its menu has something, and asks for the
// menu. With it, CC on a video with two tracks or more asks for the track list in place of toggling.
void menuButton()
{
    Controls controls;
    Element element = playing(video(1), 10);
    element.captionTracks = 2;
    element.captionTrack = -1;
    run(controls, element, 0, 1);
    controls.setCaptionsButton(true);
    check(!layoutOf(controls).menuShown, "no settings button unless the app has a menu");
    controls.click(Part::Menu);
    check(controls.takeMenuRequest() == Controls::MenuAsk::None, "and a click on it asks for nothing then");
    controls.setMenuButton(true);
    Layout layout = layoutOf(controls);
    check(layout.menuShown && near(layout.captions.x - layout.menu.x, 64), "it's a button left of CC");
    check(std::string(name(Part::Menu)) == "settings" && isButton(Part::Menu), "it logs as settings and is a button");
    controls.click(Part::Menu);
    check(controls.takeMenuRequest() == Controls::MenuAsk::Settings, "a click asks for the menu");
    check(controls.takeMenuRequest() == Controls::MenuAsk::None, "once");
    controls.click(Part::Captions);
    check(controls.takeMenuRequest() == Controls::MenuAsk::Captions && captionsPick(controls) == -2,
        "CC with two tracks asks for the track list and picks nothing itself");
    element.captionTracks = 1;
    run(controls, element, 1, 2);
    controls.click(Part::Captions);
    check(controls.takeMenuRequest() == Controls::MenuAsk::None && captionsPick(controls) == 0, "with one track CC still toggles");
    Layout three = layOut({ 0, 0, 640, 360 }, 1, true, kTextWidth, kTextWidth, 0, 0, true, true, true);
    Layout two = layOut({ 0, 0, 640, 360 }, 1, true, kTextWidth, kTextWidth, 0, 0, true, true);
    check(near(two.timeline.width - three.timeline.width, 64), "the timeline gives it its room");
    check(three.menu.x + three.menu.width <= three.captions.x && three.captions.x < three.fullscreen.x, "settings, CC, full screen, left to right");
}

// A page with a video that played, three pages on, back to it and forward again, the way the app's
// video controls keep their controls by element id. The page comes back from the back/forward cache
// with the element under its id and the stream loading over from the start.
void historyWalk()
{
    StartedIds away;
    auto controls = std::make_unique<Controls>();
    Element element = video(34);
    run(*controls, element, 0, 1);
    tap(*controls, 320, 180, 1);
    run(*controls, playing(element, 5), 1, 3);
    check(controls->started(), "the video played on its page");
    double now = 3;

    // The app drops the controls of an element that isn't in the page's list any more.
    auto leave = [&]() {
        if (controls && controls->started())
            away.remember(controls->element().id);
        controls.reset();
    };
    leave();
    check(away.size() == 1, "its id is kept when the page goes");
    // Three pages with no media, back over them, then forward.
    now += 14;

    Element back = video(34);
    back.readyState = 0;
    back.networkState = 2;
    back.duration = NAN;
    controls = std::make_unique<Controls>();
    controls->update(back, now);
    bool carried = away.take(34);
    if (carried)
        controls->carryOn(now);
    check(carried && away.size() == 0, "the restored element is the one remembered, once");
    run(*controls, back, now, now + 0.5);
    check(controls->panelShown() && !controls->overlayPlay(), "the panel is up after forward, not the overlay button");
    check(!controls->timeline(), "with no times while the stream loads again");
    back.readyState = 4;
    back.networkState = 1;
    back.duration = 100;
    run(*controls, back, now + 0.5, now + 1);
    check(controls->panelShown() && controls->timeline(), "the times show once the duration is back");
    check(durationText(controls->element()) == "1:40" && currentTimeText(controls->element()) == "0:00", "1:40 long, from 0:00");
    Layout layout = layoutOf(*controls);
    check(layout.timelineShown && layout.duration.width > 0, "the duration has its slot");

    // Without the carry on, the fresh controls hide the panel until a new play.
    Controls fresh;
    run(fresh, back, now, now + 1);
    check(!fresh.panelShown() && fresh.overlayPlay(), "fresh controls show only the overlay button");

    // An element that never played isn't kept, and the oldest go past the cap.
    controls = std::make_unique<Controls>();
    run(*controls, video(40), now, now + 1);
    leave();
    check(!away.take(40), "one that never played comes back as new");
    for (uint64_t id = 100; id < 100 + StartedIds::kKept + 1; ++id)
        away.remember(id);
    check(away.size() == StartedIds::kKept && !away.take(100) && away.take(101), "the ids kept are capped");
}

int main()
{
    menuButton();
    audioControls();
    timeText();
    layout();
    firstPlay();
    firstPlayAfterWait();
    scriptPlay();
    toggles();
    seekDrag();
    ended();
    error();
    stall();
    spinnerOut();
    audio();
    takeover();
    pauseMark();
    captions();
    historyWalk();
    printf(failures ? "%d failed\n" : "all passed\n", failures);
    return failures ? 1 : 0;
}
