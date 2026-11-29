/*
 * One media element's controls the way the console's own browser shows them. In the page, a
 * <video controls> gets its engine's inline controls: the panel along the bottom and the big play
 * button in the middle before the first play. The full-screen player's spinner, the pause mark that
 * flashes on the way back to the page, and the TV's notices go by the same element state, so they're
 * here too. It draws nothing and knows nothing of the engine past the element's state. The app hands
 * it that state and the user's input each frame, draws what it says, and sends the commands it gives
 * back to the element.
 *
 * Sizes are CSS pixels from the browser's MediaControls.css, times are seconds, and the full-screen
 * overlays count frames at 60 a second like the browser's layouts.
 *
 * Internal.
 */

#pragma once

#include "BiscottiBrowsing.h"

#include <algorithm>
#include <cmath>
#include <cstdint>
#include <cstdio>
#include <string>
#include <utility>
#include <vector>

namespace Present {
namespace MediaControls {

using Element = Biscotti::MediaElement;
using Command = Biscotti::MediaCommand;
using Input = Biscotti::MediaInput;

constexpr double kPanelHeight = 48;
constexpr double kButtonSize = 48;
constexpr double kMargin = 8;
constexpr double kOverlayPlaySize = 96;
constexpr double kTimelineHeight = 10;
constexpr double kTimelineMinWidth = 25;
constexpr double kTimelineBorder = 1;
constexpr double kTimelineRadius = 4;
// Skin.dat's thumb, pulled 7 pixels into the track at each end and raised a pixel.
constexpr double kThumbSize = 22;
constexpr double kThumbMargin = 7;
constexpr double kThumbRaise = 1;
constexpr double kTimeFontSize = 20;

// The track the engine's theme fills under the border, 0xRRGGBB, with round ends half its height.
constexpr uint32_t kTrackColor = 0x000000;
constexpr uint32_t kPlayedColor = 0x00c4de;
constexpr uint32_t kBufferedColor = 0x004e59;

// The panel's one-shot hide timer, the playback progress tick that also hides it, and its fades.
constexpr double kHideAfter = 15;
constexpr double kProgressInterval = 0.25;
constexpr double kFadeIn = 0.1;
constexpr double kFadeOut = 0.3;

// The spinner, in the full-screen player and over a video in the page: LoadingIcon's In, then
// Default looped, once a wait has gone on for kSpinnerAfterFrames, or kSpinnerAfterPlayFrames right
// after a play starts, then Out to its end once the wait is over. CanvasMpInline's Pause is
// kPauseMarkFrames long.
constexpr int kSpinnerInFrames = 20;
constexpr int kSpinnerLoopFrames = 60;
constexpr int kSpinnerAfterFrames = 240;
constexpr int kSpinnerAfterPlayFrames = 60;
constexpr int kSpinnerOutFrames = 80;
constexpr int kPauseMarkFrames = 90;

// HTMLMediaElement's readyState HAVE_METADATA and HAVE_FUTURE_DATA, and networkState NETWORK_EMPTY
// and NETWORK_NO_SOURCE.
constexpr int kHaveMetadata = 1;
constexpr int kHaveFutureData = 3;
constexpr int kNetworkEmpty = 0;
constexpr int kNetworkNoSource = 3;

enum class State {
    Playing,
    Paused,
    Ended,
    // Playing but short of data, or seeking.
    Waiting,
    Error,
};

inline State stateOf(const Element& element)
{
    if (element.error)
        return State::Error;
    if (element.ended)
        return State::Ended;
    if (element.seeking || (!element.paused && element.readyState < kHaveFutureData))
        return State::Waiting;
    return element.paused ? State::Paused : State::Playing;
}

inline const char* name(State state)
{
    switch (state) {
    case State::Playing: return "playing";
    case State::Paused: return "paused";
    case State::Ended: return "ended";
    case State::Waiting: return "waiting";
    case State::Error: return "error";
    }
    return "?";
}

// HTMLMediaElement's potentiallyPlaying, which the controls' started and stopped go by.
inline bool playing(const Element& element)
{
    return !element.paused && !element.ended && !element.error && element.readyState >= kHaveFutureData;
}

// HTMLMediaElement's canPlay: a press on play would start it.
inline bool canPlay(const Element& element)
{
    return element.paused || element.ended || element.readyState < kHaveMetadata;
}

// The art's disabled state, with nothing to load.
inline bool disabled(const Element& element)
{
    return element.networkState == kNetworkEmpty || element.networkState == kNetworkNoSource;
}

// The row with the times and the timeline shows only for a duration that's a number.
inline bool timelineShown(const Element& element)
{
    return std::isfinite(element.duration);
}

// A <video> with sound and no picture, which the player shows its speaker picture for.
inline bool audioOnly(const Element& element)
{
    return element.video && element.readyState >= kHaveMetadata && element.hasAudio && !element.hasVideo;
}

// m:ss, or h:mm:ss from an hour up, the first field unpadded, a minus in front of a negative time
// and 0:00 for one that isn't a number.
inline std::string formatTime(double time)
{
    if (!std::isfinite(time))
        time = 0;
    const char* sign = time < 0 ? "-" : "";
    long seconds = static_cast<long>(std::fabs(time));
    long hours = seconds / 3600;
    long minutes = seconds / 60 % 60;
    seconds %= 60;
    char text[32];
    if (hours)
        std::snprintf(text, sizeof text, "%s%01ld:%02ld:%02ld", sign, hours, minutes, seconds);
    else
        std::snprintf(text, sizeof text, "%s%01ld:%02ld", sign, minutes, seconds);
    return text;
}

inline std::string currentTimeText(const Element& element)
{
    return formatTime(element.currentTime);
}

// The right-hand slot shows the whole duration, with no minus.
inline std::string durationText(const Element& element)
{
    return formatTime(element.duration);
}

// The code in the browser's error dialog, 112-NNNN, for the element's error, 0 for none. The
// player's own error kinds with no finer code under them are 2901 network, 2902 decode and 2903 not
// supported, and an abort isn't an error there.
inline int errorCode(const Element& element)
{
    switch (element.error) {
    case 2: return 2901;
    case 3: return 2902;
    case 4: return 2903;
    default: return 0;
    }
}

struct Box {
    double x { 0 };
    double y { 0 };
    double width { 0 };
    double height { 0 };

    bool empty() const { return width <= 0 || height <= 0; }
    bool contains(double px, double py) const { return px >= x && px < x + width && py >= y && py < y + height; }
};

inline Box boxOf(const Element& element)
{
    return { double(element.box.x), double(element.box.y), double(element.box.width), double(element.box.height) };
}

enum class Part {
    None,
    // Over the element with nothing else under it.
    Root,
    Panel,
    PlayPause,
    CurrentTime,
    Timeline,
    Duration,
    Fullscreen,
    OverlayPlay,
    Captions,
    // An app's settings menu: speed, quality and captions in one list.
    Menu,
};

// A sound the full-screen player's buttons make, all but the last to the GamePad only: a button
// taken, then the one it adds for Close, the TV button, B, or X's curtain. The inline controls
// make none.
enum class Cue {
    TouchOn,
    Close,
    Display,
    Back,
    CurtainOpen,
};

inline bool isButton(Part part)
{
    return part == Part::PlayPause || part == Part::Fullscreen || part == Part::OverlayPlay || part == Part::Captions || part == Part::Menu;
}

inline const char* name(Part part)
{
    switch (part) {
    case Part::None: return "none";
    case Part::Root: return "video";
    case Part::Panel: return "panel";
    case Part::PlayPause: return "play";
    case Part::CurrentTime: return "time";
    case Part::Timeline: return "timeline";
    case Part::Duration: return "duration";
    case Part::Fullscreen: return "fullscreen";
    case Part::OverlayPlay: return "overlay play";
    case Part::Captions: return "CC";
    case Part::Menu: return "settings";
    }
    return "?";
}

// Skin.dat's four states for each picture.
enum class Art {
    Normal,
    Focus,
    Pressed,
    Disabled,
};

struct Layout {
    Box root;
    Box panel;
    Box playPause;
    Box currentTime;
    Box timeline;
    Box duration;
    Box fullscreen;
    // The thumb's whole picture, which reaches past the timeline's ends and above and below it.
    Box thumb;
    Box overlayPlay;
    // The theme's fills inside the timeline's box, empty for none.
    Box played;
    Box buffered;
    bool timelineShown { false };
    // An <audio> bar has no full-screen button.
    bool fullscreenShown { true };
    // CC, left of the full-screen button, only for an app that asks and a video with tracks.
    Box captions;
    bool captionsShown { false };
    // The settings button, left of CC, only for an app that asks and a menu with something in it.
    Box menu;
    bool menuShown { false };
    // CSS pixels to view pixels, for the art and the text.
    double scale { 1 };
};

// Lays the panel out in the element's box the way the style sheet does: a row along the bottom,
// centered, with the timeline taking what the rest leaves, or with play and fullscreen alone when
// the timeline doesn't show. The text widths are the two times as the app's font measures them at
// kTimeFontSize, in CSS pixels. fraction is where the thumb is, 0 to 1, and buffered where the
// buffered range around it ends.
inline Layout layOut(Box box, double scale, bool timeline, double currentTimeWidth, double durationWidth,
    double fraction, double buffered, bool fullscreenButton = true, bool captionsButton = false, bool menuButton = false)
{
    Layout layout;
    layout.scale = scale;
    layout.timelineShown = timeline;
    layout.fullscreenShown = fullscreenButton;
    layout.captionsShown = captionsButton;
    layout.menuShown = menuButton;
    double panelHeight = kPanelHeight * scale;
    // An <audio>'s box can be shorter than the panel, which then grows the box evenly up and down.
    if (!fullscreenButton && box.height < panelHeight) {
        box.y -= (panelHeight - box.height) / 2;
        box.height = panelHeight;
    }
    layout.root = box;
    layout.panel = { box.x, box.y + box.height - panelHeight, box.width, panelHeight };

    double margin = kMargin * scale;
    double button = kButtonSize * scale + 2 * margin;
    int buttons = (fullscreenButton ? 2 : 1) + (captionsButton ? 1 : 0) + (menuButton ? 1 : 0);
    double current = timeline ? currentTimeWidth * scale + 2 * margin : 0;
    double remaining = timeline ? durationWidth * scale + 2 * margin : 0;
    double track = 0;
    if (timeline)
        track = std::max(kTimelineMinWidth * scale, box.width - buttons * button - current - remaining - 2 * margin);
    double total = buttons * button + current + remaining + (timeline ? track + 2 * margin : 0);
    double x = box.x + (box.width - total) / 2;
    double y = layout.panel.y;

    layout.playPause = { x + margin, y, kButtonSize * scale, panelHeight };
    x += button;
    if (timeline) {
        layout.currentTime = { x + margin, y, currentTimeWidth * scale, panelHeight };
        x += current;
        double height = kTimelineHeight * scale;
        layout.timeline = { x + margin, y + (panelHeight - height) / 2, track, height };
        x += track + 2 * margin;
        layout.duration = { x + margin, y, durationWidth * scale, panelHeight };
        x += remaining;
    }
    if (menuButton) {
        layout.menu = { x + margin, y, kButtonSize * scale, panelHeight };
        x += button;
    }
    if (captionsButton) {
        layout.captions = { x + margin, y, kButtonSize * scale, panelHeight };
        x += button;
    }
    if (fullscreenButton)
        layout.fullscreen = { x + margin, y, kButtonSize * scale, panelHeight };

    double overlay = kOverlayPlaySize * scale;
    layout.overlayPlay = { box.x + (box.width - overlay) / 2, box.y + (box.height - overlay) / 2, overlay, overlay };
    if (!timeline)
        return layout;

    // The slider lays the thumb out from the track inside the border, less the thumb's own width.
    double border = kTimelineBorder * scale;
    double thumb = kThumbSize * scale;
    double f = std::clamp(fraction, 0.0, 1.0);
    layout.thumb = {
        layout.timeline.x + border - kThumbMargin * scale + f * std::max(0.0, layout.timeline.width - 2 * border - thumb),
        layout.timeline.y + layout.timeline.height / 2 - thumb / 2 - kThumbRaise * scale,
        thumb, thumb,
    };

    // The theme fills played up to the thumb's middle as it works it out, and buffered from there to
    // the range's end, each only when it's at least as wide as the ends are round.
    const Box& t = layout.timeline;
    double radius = t.height / 2;
    double played = f * t.width + thumb / 2 * (1 - 2 * f);
    if (played >= radius)
        layout.played = { t.x, t.y, played, t.height };
    double end = std::clamp(buffered, 0.0, 1.0) * t.width;
    if (end - played >= radius)
        layout.buffered = { t.x + played, t.y, end - played, t.height };
    return layout;
}

// Where on the timeline a touch at x puts the thumb, 0 to 1: the slider puts the thumb's middle
// under the touch, give or take its margin.
inline double fractionAt(const Layout& layout, double x)
{
    double span = layout.timeline.width - kThumbSize * layout.scale;
    if (span <= 0)
        return 0;
    double position = x - layout.timeline.x - (kThumbSize / 2 - kThumbMargin) * layout.scale;
    return std::clamp(position, 0.0, span) / span;
}

// The part of the controls at x, y in the layout, with the panel and the overlay button as drawn.
inline Part partAt(const Layout& layout, bool panel, bool overlay, double x, double y)
{
    if (!layout.root.contains(x, y))
        return Part::None;
    if (overlay && layout.overlayPlay.contains(x, y))
        return Part::OverlayPlay;
    if (!panel || !layout.panel.contains(x, y))
        return Part::Root;
    if (layout.playPause.contains(x, y))
        return Part::PlayPause;
    if (layout.fullscreenShown && layout.fullscreen.contains(x, y))
        return Part::Fullscreen;
    if (layout.menuShown && layout.menu.contains(x, y))
        return Part::Menu;
    if (layout.captionsShown && layout.captions.contains(x, y))
        return Part::Captions;
    if (layout.timelineShown) {
        Box thumb = layout.thumb;
        if (layout.timeline.contains(x, y) || thumb.contains(x, y)
            || (x >= layout.timeline.x && x < layout.timeline.x + layout.timeline.width))
            return Part::Timeline;
        if (layout.currentTime.contains(x, y))
            return Part::CurrentTime;
        if (layout.duration.contains(x, y))
            return Part::Duration;
    }
    return Part::Panel;
}

// The spinner's animation and its frame in it.
struct Spinner {
    enum class Phase {
        Hidden,
        In,
        Loop,
        Out,
    };
    Phase phase { Phase::Hidden };
    int frame { 0 };
    bool operator==(const Spinner& other) const { return phase == other.phase && frame == other.frame; }
};

// The TV notice board's line for the full-screen player, in the browser's table order.
enum class TvNotice {
    Paused,
    Finished,
    Error,
    None,
};

class Controls {
public:
    // Each frame with the element's state, now in seconds from any start. A new element id starts
    // over.
    void update(const Element& element, double now)
    {
        if (!m_has || element.id != m_element.id)
            reset();
        bool first = !m_has;
        m_has = true;
        bool wasPaused = m_element.paused;
        Signature signature { element.paused, element.ended, element.seeking, element.readyState, element.networkState, element.error, m_dragging };
        bool changed = first || !(signature == m_signature);
        m_signature = signature;
        m_element = element;
        if (element.captionTrack >= 0)
            m_lastTrack = element.captionTrack;
        advanceOpacity(now);

        // The dialog comes from the player, which runs once something asks the element to play.
        if (!element.paused)
            m_playAsked = true;
        if (element.error && element.video && m_playAsked && !m_errorSeen) {
            m_errorSeen = true;
            m_errorPending = errorCode(element);
        }
        if (!element.error)
            m_errorSeen = false;

        // A play starting, which the spinner waits less after.
        if (wasPaused && !element.paused)
            m_playStarted = true;
        updateWaiting(now);

        // The element tells its controls it started or stopped whenever its state changes.
        if (changed) {
            if (playing(element) && !m_dragging)
                playbackStarted(now);
            else
                playbackStopped(now);
        }
        if (m_nextProgress >= 0 && now >= m_nextProgress) {
            // The progress tick hides the panel whenever the pointer isn't over the element.
            while (m_nextProgress <= now)
                m_nextProgress += kProgressInterval;
            if (!m_overRoot)
                makeTransparent(now);
        }
        if (m_hideAt >= 0 && now >= m_hideAt) {
            m_hideAt = -1;
            if (!m_overPanel)
                makeTransparent(now);
        }
        advanceOpacity(now);
    }

    bool has() const { return m_has; }
    bool started() const { return m_started; }
    // Carries on from controls this element already had: playback counts as started, so the panel
    // and the times show again without a new play. Call after the first update.
    void carryOn(double now)
    {
        m_started = true;
        advanceOpacity(now);
    }
    const Element& element() const { return m_element; }
    State state() const { return stateOf(m_element); }

    // The controls are there at all: a <video> or an <audio> that asked for them and is laid out.
    bool drawn() const { return m_has && m_element.controls && !boxOf(m_element).empty(); }
    // An <audio controls>: the panel alone, always up, with play, the times and the timeline.
    bool audioBar() const { return drawn() && !m_element.video; }

    // CC in the bar: an app turns it on, and it shows for a video with subtitle or caption tracks.
    void setCaptionsButton(bool on) { m_captionsButton = on; }
    bool captionsButton() const { return m_captionsButton && m_element.video && m_element.captionTracks > 0; }
    // The settings button: the app says each frame whether its menu has anything for the element.
    void setMenuButton(bool on) { m_menuButton = on; }
    bool menuButton() const { return m_menuButton && m_element.video; }
    // What a press asked the app to open since the last call: its settings menu, or the caption
    // track list from CC on a video with two tracks or more.
    enum class MenuAsk {
        None,
        Settings,
        Captions,
    };
    MenuAsk takeMenuRequest() { return std::exchange(m_menuAsk, MenuAsk::None); }
    // How much of the panel shows, 0 to 1. Nothing before the first play, and for an <audio> always.
    double panelOpacity() const { return audioBar() ? 1 : drawn() && m_started ? m_opacity : 0; }
    bool panelShown() const { return panelOpacity() > 0; }
    // The big play button in the middle, until the first play.
    bool overlayPlay() const { return drawn() && !audioBar() && !m_started && canPlay(m_element); }
    bool timeline() const { return timelineShown(m_element); }

    // Pause shows while it plays, play the rest of the time and whenever it's disabled.
    bool showsPause() const { return !m_element.paused && !m_element.ended && !disabled(m_element); }
    Art art(Part part) const
    {
        if (disabled(m_element) && part != Part::Timeline)
            return Art::Disabled;
        if (m_pressed == part && m_pressedOn)
            return Art::Pressed;
        if (part == Part::Timeline && m_dragging)
            return Art::Pressed;
        return Art::Normal;
    }

    // Where the thumb is, 0 to 1: under the touch during a drag, otherwise the element's time.
    double fraction() const
    {
        if (m_dragging && m_dragFraction >= 0)
            return m_dragFraction;
        if (!m_has || !std::isfinite(m_element.duration) || m_element.duration <= 0)
            return 0;
        return std::clamp(m_element.currentTime / m_element.duration, 0.0, 1.0);
    }
    // Where the buffered range around the current time ends, 0 to 1.
    double bufferedFraction() const
    {
        if (!m_has || !std::isfinite(m_element.duration) || m_element.duration <= 0)
            return 0;
        return std::clamp(m_element.bufferedEnd / m_element.duration, 0.0, 1.0);
    }

    Layout layOut(double scale, double currentTimeWidth, double durationWidth) const
    {
        return MediaControls::layOut(boxOf(m_element), scale, timeline(), currentTimeWidth, durationWidth, fraction(), bufferedFraction(),
            !audioBar(), captionsButton(), menuButton());
    }

    Part partAt(const Layout& layout, double x, double y) const
    {
        if (!drawn())
            return Part::None;
        Part part = MediaControls::partAt(layout, panelShown(), overlayPlay(), x, y);
        // The rest of an <audio>'s box is the page's.
        return audioBar() && part == Part::Root ? Part::None : part;
    }

    // The pointer is at x, y: where the last touch went down or moved to, which stays after it lifts
    // the way the engine keeps its mouse. Leaving the element stops the hide timer.
    void pointer(const Layout& layout, double x, double y)
    {
        bool overRoot = drawn() && layout.root.contains(x, y);
        if (m_overRoot && !overRoot)
            m_hideAt = -1;
        m_overRoot = overRoot;
        m_overPanel = overRoot && m_started && layout.panel.contains(x, y);
    }

    // A touch going down at x, y. The element's own press: a press on the panel keeps it up, one
    // anywhere else on the element toggles it. Returns the part it went down on, which takes the
    // touch unless it's the element itself or nothing.
    Part press(const Layout& layout, double x, double y, double now)
    {
        m_input = Input::Touch;
        pointer(layout, x, y);
        Part part = partAt(layout, x, y);
        m_pressed = part;
        m_pressedOn = true;
        if (part == Part::None)
            return part;
        if (m_opaque && !m_overPanel) {
            m_hideAt = -1;
            makeTransparent(now);
        } else {
            makeOpaque(now);
            if (!canPlay(m_element))
                m_hideAt = now + kHideAfter;
        }
        if (part == Part::Timeline && timeline()) {
            m_dragging = true;
            m_dragFraction = -1;
            send(Command::BeginScrub);
            seekTo(fractionAt(layout, x));
        }
        return part;
    }

    void drag(const Layout& layout, double x, double y)
    {
        m_input = Input::Touch;
        pointer(layout, x, y);
        if (m_dragging)
            seekTo(fractionAt(layout, x));
        else {
            m_pressedOn = m_pressed != Part::None && partAt(layout, x, y) == m_pressed;
        }
    }

    // The touch lifting at x, y: a click on the part it went down on.
    void release(const Layout& layout, double x, double y)
    {
        m_input = Input::Touch;
        pointer(layout, x, y);
        Part pressed = m_pressed;
        m_pressed = Part::None;
        m_pressedOn = false;
        if (m_dragging) {
            m_dragging = false;
            send(Command::EndScrub);
            return;
        }
        if (pressed == Part::None || partAt(layout, x, y) != pressed)
            return;
        activate(pressed);
    }

    // A press of a part from a GamePad button, a click with no touch.
    void click(Part part)
    {
        m_input = Input::Button;
        activate(part);
    }

    bool dragging() const { return m_dragging; }

    // The fullscreen button was clicked since the last call.
    bool takeFullscreenRequest() { return std::exchange(m_fullscreenRequested, false); }

    // The code of an error the browser's dialog tells about, once for each time the element fails,
    // 0 for none.
    int takeError() { return std::exchange(m_errorPending, 0); }

    struct Out {
        Command command;
        double seconds;
        // What the user did for it.
        Input from { Input::Touch };
    };
    // The commands for the element since the last call, in order.
    std::vector<Out> takeCommands()
    {
        std::vector<Out> out;
        out.swap(m_out);
        return out;
    }

    // The spinner at now.
    Spinner spinner(double now) const
    {
        Spinner spinner;
        if (m_spinnerOn < 0)
            return spinner;
        if (m_spinnerOff >= 0) {
            int out = frames(now - m_spinnerOff);
            if (out < kSpinnerOutFrames) {
                spinner.phase = Spinner::Phase::Out;
                spinner.frame = out;
            }
            return spinner;
        }
        int frame = frames(now - m_spinnerOn);
        if (frame < kSpinnerInFrames) {
            spinner.phase = Spinner::Phase::In;
            spinner.frame = frame;
        } else {
            spinner.phase = Spinner::Phase::Loop;
            spinner.frame = (frame - kSpinnerInFrames) % kSpinnerLoopFrames;
        }
        return spinner;
    }

    // Going back to the page from the full-screen player, from a touch or a button: a playing
    // element pauses and the pause mark flashes over it.
    void leftFullscreen(double now, Input from)
    {
        if (!m_has || m_element.paused || m_element.ended)
            return;
        m_pauseMarkSince = now;
        m_input = from;
        send(Command::Pause);
    }
    // CanvasMpInline's Pause frame, -1 when it isn't showing.
    int pauseMarkFrame(double now) const
    {
        if (m_pauseMarkSince < 0)
            return -1;
        int frame = frames(now - m_pauseMarkSince);
        return frame < kPauseMarkFrames ? frame : -1;
    }

    // The TV's line while the full-screen player is on it.
    TvNotice tvNotice() const
    {
        if (!m_has)
            return TvNotice::None;
        if (m_element.error)
            return TvNotice::Error;
        if (m_element.ended)
            return TvNotice::Finished;
        if (m_element.paused)
            return TvNotice::Paused;
        return TvNotice::None;
    }

private:
    static int frames(double seconds) { return static_cast<int>(std::floor(seconds * 60 + 1e-6)); }

    void playbackStarted(double now)
    {
        m_started = true;
        if (m_nextProgress < 0)
            m_nextProgress = now + kProgressInterval;
        if (m_opaque && m_hideAt < 0)
            m_hideAt = now + kHideAfter;
    }

    void playbackStopped(double now)
    {
        m_nextProgress = -1;
        m_hideAt = -1;
        makeOpaque(now);
    }

    void makeOpaque(double now)
    {
        m_opaque = true;
        advanceOpacity(now);
    }

    void makeTransparent(double now)
    {
        m_opaque = false;
        advanceOpacity(now);
    }

    // The fades run at their own rate from wherever the last one left off. Before the first play
    // the panel isn't displayed, so it's at either end with no fade.
    void advanceOpacity(double now)
    {
        double step = m_lastNow < 0 ? 0 : std::max(0.0, now - m_lastNow);
        m_lastNow = now;
        if (!m_started)
            m_opacity = m_opaque ? 1 : 0;
        else if (m_opaque)
            m_opacity = std::min(1.0, m_opacity + step / kFadeIn);
        else
            m_opacity = std::max(0.0, m_opacity - step / kFadeOut);
    }

    // A wait is a seek, or a play short of data. A seek that runs into a stall is one wait.
    void updateWaiting(double now)
    {
        bool live = !m_element.ended && !m_element.error;
        bool waiting = live && (m_element.seeking || (!m_element.paused && m_element.readyState < kHaveFutureData));
        // Out runs to its end whatever the element does meanwhile.
        if (m_spinnerOff >= 0 && frames(now - m_spinnerOff) >= kSpinnerOutFrames) {
            m_spinnerOn = -1;
            m_spinnerOff = -1;
        }
        if (waiting) {
            if (m_waitingSince < 0)
                m_waitingSince = now;
            int frame = frames(now - m_waitingSince);
            int after = m_playStarted ? kSpinnerAfterPlayFrames : kSpinnerAfterFrames;
            if (m_spinnerOn < 0 && frame > after)
                m_spinnerOn = now;
            return;
        }
        m_waitingSince = -1;
        m_playStarted = false;
        if (m_spinnerOn >= 0 && m_spinnerOff < 0)
            m_spinnerOff = now;
    }

    // A click on part, from a touch or a button.
    void activate(Part part)
    {
        switch (part) {
        case Part::PlayPause:
            if (!disabled(m_element))
                send(canPlay(m_element) ? Command::Play : Command::Pause);
            break;
        case Part::OverlayPlay:
            if (canPlay(m_element))
                send(Command::Play);
            break;
        case Part::Fullscreen:
            m_fullscreenRequested = true;
            break;
        case Part::Menu:
            if (menuButton())
                m_menuAsk = MenuAsk::Settings;
            break;
        // Off when a track shows, and back on to the one that showed last. With two tracks or more
        // it asks for the list, when the app has a menu.
        case Part::Captions:
            if (captionsButton() && m_menuButton && m_element.captionTracks > 1)
                m_menuAsk = MenuAsk::Captions;
            else if (captionsButton())
                send(Command::Captions, m_element.captionTrack >= 0 ? -1 : std::clamp(m_lastTrack, 0, m_element.captionTracks - 1));
            break;
        default:
            break;
        }
    }

    void send(Command command, double seconds = 0)
    {
        if (command == Command::Play)
            m_playAsked = true;
        m_out.push_back({ command, seconds, m_input });
    }

    void seekTo(double fraction)
    {
        if (fraction == m_dragFraction)
            return;
        m_dragFraction = fraction;
        send(Command::Seek, fraction * m_element.duration);
    }

    void reset()
    {
        *this = Controls();
    }

    // What the element's own state changes go by.
    struct Signature {
        bool paused, ended, seeking;
        int readyState, networkState, error;
        bool dragging;
        bool operator==(const Signature& other) const
        {
            return paused == other.paused && ended == other.ended && seeking == other.seeking && readyState == other.readyState
                && networkState == other.networkState && error == other.error && dragging == other.dragging;
        }
    };

    Element m_element;
    Signature m_signature { };
    bool m_has { false };
    // Playback has started once, which puts the overlay button away and lets the panel show.
    bool m_started { false };
    bool m_opaque { true };
    double m_opacity { 1 };
    double m_lastNow { -1 };
    double m_hideAt { -1 };
    double m_nextProgress { -1 };
    bool m_overRoot { false };
    bool m_overPanel { false };
    Part m_pressed { Part::None };
    bool m_pressedOn { false };
    bool m_dragging { false };
    double m_dragFraction { -1 };
    bool m_fullscreenRequested { false };
    bool m_captionsButton { false };
    bool m_menuButton { false };
    MenuAsk m_menuAsk { MenuAsk::None };
    // The caption track that showed last, for CC to bring back.
    int m_lastTrack { 0 };
    bool m_errorSeen { false };
    int m_errorPending { 0 };
    bool m_playAsked { false };
    bool m_playStarted { false };
    double m_waitingSince { -1 };
    double m_spinnerOn { -1 };
    double m_spinnerOff { -1 };
    double m_pauseMarkSince { -1 };
    // What the user last did to the controls, for the commands it makes.
    Input m_input { Input::Touch };
    std::vector<Out> m_out;
};

// The ids of elements whose controls had started when they left the page's list. A page back from
// the back/forward cache has the same elements under the same ids, with any load that hadn't finished
// started over, and their controls carry on from started.
class StartedIds {
public:
    void remember(uint64_t id)
    {
        if (std::find(m_ids.begin(), m_ids.end(), id) != m_ids.end())
            return;
        m_ids.push_back(id);
        if (m_ids.size() > kKept)
            m_ids.erase(m_ids.begin());
    }

    // Whether id was remembered, which it isn't after.
    bool take(uint64_t id)
    {
        auto at = std::find(m_ids.begin(), m_ids.end(), id);
        if (at == m_ids.end())
            return false;
        m_ids.erase(at);
        return true;
    }

    size_t size() const { return m_ids.size(); }

    // The oldest go past this many.
    static constexpr size_t kKept = 64;

private:
    std::vector<uint64_t> m_ids;
};

} // namespace MediaControls
} // namespace Present
