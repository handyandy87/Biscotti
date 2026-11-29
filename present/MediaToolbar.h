/*
 * The console browser's full-screen video player on the GamePad: the ToolbarMv bar along the bottom,
 * or along the top while the video shows on the TV alone, with Close, play, the times and the
 * timeline, quality, screen size and display, and what the GamePad's buttons and sticks do there.
 * Like MediaControls.h it draws nothing. The app hands it the element's state, the touch and the
 * buttons each frame, poses the layout the way pose() says, and carries out the commands and
 * actions it gives back.
 *
 * Positions are the layout's 854x480 GamePad pixels. Animations count frames at 60 a second, the
 * way the layout's own do.
 *
 * Internal.
 */

#pragma once

#include "GamePadGestures.h"
#include "MediaControls.h"

#include <algorithm>
#include <cmath>
#include <string>
#include <utility>
#include <vector>

namespace Present {
namespace MediaToolbar {

using Element = Biscotti::MediaElement;
using Command = Biscotti::MediaCommand;
using MediaControls::Box;

// The layout's touch areas along the bottom. At the top they sit the same distance from the top edge.
constexpr double kTouchTop = 430;
constexpr double kTouchHeight = 52;
constexpr double kScreenHeight = 480;
constexpr Box kClose { 0, kTouchTop, 100, kTouchHeight };
constexpr Box kPlay { 100, kTouchTop, 80, kTouchHeight };
constexpr Box kTimelineBase { 180, kTouchTop, 538, kTouchHeight };
constexpr Box kQuality { 662, kTouchTop, 56, kTouchHeight };
constexpr Box kScreenSize { 718, kTouchTop, 56, kTouchHeight };
constexpr Box kDisplay { 774, kTouchTop, 80, kTouchHeight };
// B_SlideArea, the knob's center's travel, and the knob P_BtnCfS around that center.
constexpr Box kSlideArea { 271, 444, 300, 24 };
constexpr double kKnobSize = 35;
constexpr double kKnobCenterY = 456;
// W_ProgBar and W_LoadProg grow from x 267 up to this.
constexpr double kBarWidth = 308;

// A drag moves the knob with the finger: a 300th of the timeline for each pixel, the slide area's width.
constexpr double kDragPerPixel = 1.0 / kSlideArea.width;
// L and R, on release, in seconds.
constexpr double kBack = -10;
constexpr double kForward = 15;
// R held longer than this is the player's double speed, and its release skips nothing.
constexpr int kLongHoldFrames = 30;
constexpr double kFastRate = 2;
// Holding the D-pad or tilting the stick scrubs the whole timeline in kScrubFrames. The D-pad
// starts at kScrubStart of that and gets there over kScrubRampFrames. The stick counts past
// kStickDead and ramps kStickRamp a frame.
constexpr int kScrubFrames = 270;
constexpr double kScrubStart = 1.0 / 9;
constexpr int kScrubRampFrames = 15;
constexpr double kStickDead = 0.75;
constexpr double kStickRamp = 0.05;

// The bar goes 15 seconds after the last input.
constexpr int kHideFrames = 900;

// The layout's animations.
constexpr int kFrameInFrames = 20;
constexpr int kFrameOutFrames = 12;
constexpr int kMoveFrames = 20;
// A button's Select, Unselect and Decide, the same as every GamePad button's.
constexpr int kSelectFrames = static_cast<int>(PressMotion::kSelectFrames);
constexpr int kUnselectFrames = static_cast<int>(PressMotion::kUnselectFrames);
constexpr int kDecideFrames = static_cast<int>(PressMotion::kDecideFrames);
constexpr int kKeyDecideFrames = 10;
constexpr int kKeyInvalidFrames = 10;
constexpr int kToggleFrames = 2;
constexpr int kSelectCfFrames = 2;
constexpr int kUnselectCfFrames = 4;

// Screen size: a picture's shape within kSnap of 16:9 fills the screen already and the button
// can't be used. Filled, the short side fills and the rest gets cut, a bit short of the edge by
// kFillShort, easing kFillEase of the way there each frame.
constexpr double kScreenAspect = 16.0 / 9;
constexpr double kSnap = 0.05;
constexpr double kFillShort = 0.997;
constexpr double kFillEase = 0.25;
// The quality slot's HD badge from this many lines up.
constexpr int kHDLines = 720;

enum class Button {
    Close,
    Play,
    Quality,
    ScreenSize,
    Display,
};
constexpr int kButtons = 5;

inline const char* name(Button button)
{
    switch (button) {
    case Button::Close: return "close";
    case Button::Play: return "play";
    case Button::Quality: return "quality";
    case Button::ScreenSize: return "screen size";
    case Button::Display: return "display";
    }
    return "?";
}

enum class Part {
    None,
    Button,
    Knob,
    SlideArea,
    TimelineBase,
};

// What the app does for the player.
enum class Action {
    // Back to the page.
    Close,
    // The video to the TV alone and the page to the GamePad, or back.
    Display,
    // The app's settings menu, from the quality slot or +.
    Menu,
};

// One button's animation: SelectB and the rest, or the T twins with the bar at the top.
enum class ButtonAnim {
    Rest,
    Select,
    Unselect,
    Decide,
    KeyDecide,
    KeyInvalid,
};

enum class BarAnim {
    FrameIn,
    FrameOut,
    // BtoT going to the top, TtoB coming back.
    Move,
};

enum class KnobAnim {
    Rest,
    // SelectCf, held at its end while the knob is held.
    Select,
    UnselectCf,
    // ValidCf, for a timeline that can't seek.
    Valid,
};

struct ButtonPose {
    ButtonAnim anim { ButtonAnim::Rest };
    int frame { 0 };

    bool operator==(const ButtonPose&) const = default;
};

// Everything the layout shows, for one frame.
struct Pose {
    // At the top, the T twins. The bar's animation runs to its end and stays there.
    bool top { false };
    BarAnim bar { BarAnim::FrameIn };
    int barFrame { 0 };
    // Slid off, so touches go to the picture.
    bool hidden { false };
    ButtonPose buttons[kButtons];
    // Toggle bound to StatePlay and StateSS: 0 at play and expand, kToggleFrames at pause and shrink.
    int playToggle { 0 };
    int screenSizeToggle { 0 };
    bool playInvalid { false };
    bool screenSizeInvalid { false };
    // P_PictDisplay_01 in place of _00.
    bool displayDown { false };
    // The quality slot: the HD badge by the picture's height, and HQ, always up and dead unless the stream
    // has a variant above the one playing.
    bool hdBadge { false };
    bool hq { false };
    // The slot is the settings button in place of HQ, and Invalid while the menu has nothing.
    bool menu { false };
    bool menuInvalid { false };
    KnobAnim knob { KnobAnim::Rest };
    int knobFrame { 0 };
    // The knob's center, and the played and buffered bars' widths from x 267.
    double knobX { kSlideArea.x };
    double played { 0 };
    double buffered { 0 };
    std::string currentTime;
    std::string totalTime;
    // How much bigger than fitted the picture draws, for Screen::setVideoBox.
    double zoom { 1 };

    bool operator==(const Pose&) const = default;
};

// One frame of the GamePad buttons the player reads, held or not.
struct Keys {
    bool a { false };
    bool b { false };
    bool x { false };
    bool l { false };
    bool r { false };
    bool left { false };
    bool right { false };
    bool stickPress { false };
    bool plus { false };
    // The left stick, -1 to 1.
    double stickX { 0 };
};

// The time labels share one form, by the duration: h:mm:ss from an hour, mm:ss from ten minutes,
// m:ss under that. A duration that isn't a number, or a live one, shows no total.
inline std::string timeText(double time, double duration)
{
    if (!std::isfinite(time) || time < 0)
        time = 0;
    long seconds = static_cast<long>(time);
    long hours = seconds / 3600;
    long minutes = seconds / 60 % 60;
    seconds %= 60;
    double longest = std::isfinite(duration) ? std::max(duration, time) : time;
    char text[32];
    if (longest >= 3600)
        std::snprintf(text, sizeof text, "%01ld:%02ld:%02ld", hours, minutes, seconds);
    else if (longest >= 600)
        std::snprintf(text, sizeof text, "%02ld:%02ld", minutes, seconds);
    else
        std::snprintf(text, sizeof text, "%01ld:%02ld", minutes, seconds);
    return text;
}

inline std::string totalText(double duration)
{
    return std::isfinite(duration) ? timeText(duration, duration) : "--:--";
}

inline double aspectOf(const Element& element)
{
    return element.videoWidth > 0 && element.videoHeight > 0 ? double(element.videoWidth) / element.videoHeight : 0;
}

// Screen size can change something: the picture's shape is known and more than kSnap off 16:9.
inline bool screenSizeUsable(const Element& element)
{
    double aspect = aspectOf(element);
    return aspect > 0 && std::fabs(aspect / kScreenAspect - 1) > kSnap;
}

// How much bigger than fitted a filled picture draws.
inline double fillZoom(const Element& element)
{
    double aspect = aspectOf(element);
    if (!screenSizeUsable(element))
        return 1;
    return (aspect < kScreenAspect ? kScreenAspect / aspect : aspect / kScreenAspect) * kFillShort;
}

inline Box moved(const Box& box, bool top)
{
    return top ? Box { box.x, kScreenHeight - box.y - box.height, box.width, box.height } : box;
}

class Toolbar {
public:
    // The player opens on element: the bar slides in at the bottom, or at the top with the video
    // on the TV alone.
    // hqButton false leaves the quality slot with only the HD badge, dead.
    void open(const Element& element, double now, bool top = false, bool hqButton = true)
    {
        *this = Toolbar();
        m_hqButton = hqButton;
        m_element = element;
        m_has = true;
        m_last = now;
        m_zoom = 1;
        m_top = top;
        show(now);
        m_barMoves.clear();
    }

    // The quality slot opens the app's settings menu, and + does too, in place of HQ's step up.
    // After open().
    void setMenuSlot(bool on) { m_menuSlot = on; }
    // Each frame, before update(): whether the menu has anything for the element.
    void setMenuUsable(bool usable) { m_menuUsable = usable; }
    // Input the bar doesn't take itself, like a Wii Remote's pointer moving over the TV: the bar
    // comes back and its 15 s start over. True when the bar was hidden and this brought it back,
    // for a click that should only wake it.
    bool wake(double now)
    {
        if (!m_has)
            return false;
        bool wasHidden = !m_shown;
        show(now);
        return wasHidden;
    }

    bool has() const { return m_has; }
    const Element& element() const { return m_element; }
    bool top() const { return m_top; }
    // R is held past kLongHoldFrames and the element has been asked to play at kFastRate, or at its
    // maxRate when that's less. An element that plays every rate at 1 doesn't go fast.
    bool fast() const { return m_fast; }
    // The rate the element had before R went fast, which letting go asks for again.
    double rateBeforeFast() const { return m_rateBeforeFast; }
    bool filled() const { return m_filled; }
    bool dragging() const { return m_drag != Drag::None; }

    // The video goes to the TV alone, with the bar at the top, or comes back to both screens: what
    // the Display button does, and what a page's wiiu.videoplayer.viewMode does, so the Display
    // action follows either. Nothing when it's there already.
    void setTop(bool top, double now)
    {
        if (top == m_top)
            return;
        m_top = top;
        m_barAnim = BarAnim::Move;
        m_barSince = now;
        m_shown = true;
        m_actions.push_back(Action::Display);
    }

    // Each frame with the element's state, before the input.
    void update(const Element& element, double now)
    {
        bool wasPlaying = showsPause();
        m_element = element;
        int steps = std::max(0, frames(now - m_last));
        if (steps)
            m_last += steps / 60.0;
        if (!screenSizeUsable(element))
            m_filled = false;
        double target = m_filled ? fillZoom(element) : 1;
        for (int step = 0; step < steps && m_zoom != target; ++step) {
            m_zoom += (target - m_zoom) * kFillEase;
            if (std::fabs(target - m_zoom) < 0.001)
                m_zoom = target;
        }
        if (showsPause() != wasPlaying)
            m_playToggleSince = now;

        // Paused, a drag, or a scrub holds the bar up and starts its 15 seconds over.
        if (!showsPause() || m_drag != Drag::None)
            restartTimer(now);
        if (!m_top && m_shown && m_hideAt >= 0 && now >= m_hideAt)
            hide(now);
    }

    // A finger down or moved to x, y.
    void touch(double x, double y, double now)
    {
        m_input = Biscotti::MediaInput::Touch;
        if (!m_touching) {
            m_touching = true;
            touchDown(x, y, now);
            return;
        }
        if (m_drag == Drag::Touch) {
            if (std::fabs(x - m_downX) > kTapSlop)
                m_tapSeek = false;
            dragTo(m_dragOrigin + (x - m_downX) * kDragPerPixel);
            return;
        }
        if (m_pressed < 0)
            return;
        bool on = buttonAt(x, y) == m_pressed;
        if (on != m_pressedOn) {
            animate(m_pressed, on ? ButtonAnim::Select : ButtonAnim::Unselect, now);
        }
        m_pressedOn = on;
    }

    // The finger lifted.
    void release(double now)
    {
        if (!m_touching)
            return;
        m_input = Biscotti::MediaInput::Touch;
        m_touching = false;
        if (m_drag == Drag::Touch) {
            endDrag(now, true);
            return;
        }
        if (std::exchange(m_tapHide, false)) {
            hide(now);
            return;
        }
        int pressed = std::exchange(m_pressed, -1);
        if (pressed < 0 || !m_pressedOn)
            return;
        Button button = static_cast<Button>(pressed);
        if (invalid(button)) {
            animate(pressed, ButtonAnim::KeyInvalid, now);
            return;
        }
        animate(pressed, ButtonAnim::Decide, now);
        releaseCue(button);
        decide(button, now);
    }

    // The buttons, each frame they're read.
    void keys(const Keys& keys, double now)
    {
        bool held = keys.a || keys.b || keys.x || keys.plus || keys.l || keys.r || keys.left || keys.right || keys.stickPress || std::fabs(keys.stickX) > kStickDead;
        if (held)
            m_input = Biscotti::MediaInput::Button;
        // Buttons held through a cancel count from when they're all let go.
        if (m_keysStale) {
            if (held)
                return;
            m_keysStale = false;
        }
        Keys was = m_keys;
        m_keys = keys;
        if (keys.a && !was.a)
            keyDecide(Button::Play, now);
        if (keys.b && !was.b)
            keyDecide(Button::Close, now);
        if (keys.x && !was.x)
            keyDecide(Button::Display, now);
        if (keys.plus && !was.plus && m_menuSlot)
            keyDecide(Button::Quality, now);
        if (keys.stickPress && !was.stickPress && !m_top) {
            if (m_shown)
                hide(now);
            else
                show(now);
        }
        if (keys.l && !was.l)
            m_lSince = now;
        if (!keys.l && was.l && m_lSince >= 0)
            skip(kBack, now);
        if (keys.r && !was.r)
            m_rSince = now;
        if (keys.r && !m_fast && m_rSince >= 0 && frames(now - m_rSince) > kLongHoldFrames && m_element.maxRate > 1) {
            m_fast = true;
            m_rateBeforeFast = m_element.rate;
            send(Command::Rate, std::min(kFastRate, m_element.maxRate));
        }
        if (!keys.r && was.r) {
            if (m_fast)
                endFast();
            else if (m_rSince >= 0 && frames(now - m_rSince) <= kLongHoldFrames)
                skip(kForward, now);
        }
        if (!keys.l)
            m_lSince = -1;
        if (!keys.r)
            m_rSince = -1;
        scrub(keys, now);
    }

    // HOME, the power button or the GamePad going away: a touch or a hold in progress comes to
    // nothing, and a drag stops where it got to.
    void cancel(double now)
    {
        if (m_pressed >= 0 && m_pressedOn)
            animate(m_pressed, ButtonAnim::Unselect, now);
        m_pressed = -1;
        m_pressedOn = false;
        m_tapHide = false;
        m_touching = false;
        if (m_drag != Drag::None)
            endDrag(now, false);
        m_keysStale = true;
        m_lSince = -1;
        m_rSince = -1;
        if (m_fast)
            endFast();
    }

    // What the user last did to the toolbar, a touch or a button.
    Biscotti::MediaInput lastInput() const { return m_input; }

    std::vector<MediaControls::Controls::Out> takeCommands()
    {
        std::vector<MediaControls::Controls::Out> out;
        out.swap(m_out);
        return out;
    }

    // The sounds the touches and the A and B buttons made since the last call, in order. A dead
    // button, pausing, the timeline, HQ, the size button and the buttons that scrub or skip make none.
    std::vector<MediaControls::Cue> takeCues()
    {
        std::vector<MediaControls::Cue> out;
        out.swap(m_cues);
        return out;
    }

    // Each time the bar came up (true) or went away (false) since the last call: a tap on the
    // picture, the stick press, a touch or button while it's away, its 15 seconds.
    std::vector<bool> takeBarMoves()
    {
        std::vector<bool> out;
        out.swap(m_barMoves);
        return out;
    }

    std::vector<Action> takeActions()
    {
        std::vector<Action> out;
        out.swap(m_actions);
        return out;
    }

    Pose pose(double now) const
    {
        Pose pose;
        pose.top = m_top;
        pose.bar = m_barAnim;
        int barLength = m_barAnim == BarAnim::FrameIn ? kFrameInFrames : m_barAnim == BarAnim::FrameOut ? kFrameOutFrames : kMoveFrames;
        pose.barFrame = std::min(barLength, frames(now - m_barSince));
        pose.hidden = !m_shown;
        for (int index = 0; index < kButtons; ++index) {
            auto& animation = m_buttons[index];
            int length = frameCount(animation.anim);
            int frame = frames(now - animation.since);
            if (animation.anim == ButtonAnim::Select || frame < length)
                pose.buttons[index] = { animation.anim, std::min(frame, length) };
        }
        int toggle = std::min(kToggleFrames, frames(now - m_playToggleSince));
        pose.playToggle = showsPause() ? toggle : kToggleFrames - toggle;
        toggle = std::min(kToggleFrames, frames(now - m_screenSizeSince));
        pose.screenSizeToggle = m_filled ? toggle : kToggleFrames - toggle;
        pose.playInvalid = invalid(Button::Play);
        pose.screenSizeInvalid = invalid(Button::ScreenSize);
        pose.displayDown = m_top;
        pose.hdBadge = !m_menuSlot && m_element.videoHeight >= kHDLines;
        pose.hq = m_hqButton || m_menuSlot;
        pose.menu = m_menuSlot;
        pose.menuInvalid = m_menuSlot && !m_menuUsable;

        if (!seekable()) {
            pose.knob = KnobAnim::Valid;
            pose.knobFrame = 2;
        } else if (m_drag != Drag::None) {
            pose.knob = KnobAnim::Select;
            pose.knobFrame = std::min(kSelectCfFrames, frames(now - m_knobSince));
        } else if (m_knobSince > -1e9 && frames(now - m_knobSince) < kUnselectCfFrames) {
            pose.knob = KnobAnim::UnselectCf;
            pose.knobFrame = frames(now - m_knobSince);
        }
        double f = fraction();
        pose.knobX = kSlideArea.x + f * kSlideArea.width;
        pose.played = f * kBarWidth;
        pose.buffered = bufferedFraction() * kBarWidth;
        double shownTime = m_drag != Drag::None && seekable() ? f * m_element.duration : m_element.currentTime;
        pose.currentTime = timeText(shownTime, m_element.duration);
        pose.totalTime = totalText(m_element.duration);
        pose.zoom = m_zoom;
        return pose;
    }

    // Where the knob is, 0 to 1: under the finger or the scrub while one runs, otherwise the time.
    double fraction() const
    {
        if (m_drag != Drag::None)
            return m_fraction;
        if (std::isinf(m_element.duration))
            return 1;
        if (!seekable() || m_element.duration <= 0)
            return 0;
        return std::clamp(m_element.currentTime / m_element.duration, 0.0, 1.0);
    }

    double bufferedFraction() const
    {
        if (!seekable() || m_element.duration <= 0)
            return std::isinf(m_element.duration) ? 1 : 0;
        return std::clamp(m_element.bufferedEnd / m_element.duration, 0.0, 1.0);
    }

    // The button a touch at x, y lands on, -1 for none.
    int buttonAt(double x, double y) const
    {
        const Box* boxes[kButtons] = { &kClose, &kPlay, &kQuality, &kScreenSize, &kDisplay };
        for (int index = 0; index < kButtons; ++index) {
            if (index == static_cast<int>(Button::Quality) && !m_hqButton && !m_menuSlot)
                continue;
            if (moved(*boxes[index], m_top).contains(x, y))
                return index;
        }
        return -1;
    }

    Part partAt(double x, double y) const
    {
        if (buttonAt(x, y) >= 0)
            return Part::Button;
        double knobY = m_top ? kScreenHeight - kKnobCenterY : kKnobCenterY;
        double knobX = kSlideArea.x + fraction() * kSlideArea.width;
        if (std::fabs(x - knobX) < kKnobSize / 2 && std::fabs(y - knobY) < kKnobSize / 2)
            return Part::Knob;
        if (moved(kSlideArea, m_top).contains(x, y))
            return Part::SlideArea;
        if (moved(kTimelineBase, m_top).contains(x, y))
            return Part::TimelineBase;
        return Part::None;
    }

private:
    enum class Drag {
        None,
        Touch,
        Scrub,
    };

    struct Animation {
        ButtonAnim anim { ButtonAnim::Rest };
        double since { -1e9 };
    };

    static int frames(double seconds) { return static_cast<int>(std::floor(seconds * 60 + 1e-6)); }

    static int frameCount(ButtonAnim anim)
    {
        switch (anim) {
        case ButtonAnim::Rest: return 0;
        case ButtonAnim::Select: return kSelectFrames;
        case ButtonAnim::Unselect: return kUnselectFrames;
        case ButtonAnim::Decide: return kDecideFrames;
        case ButtonAnim::KeyDecide: return kKeyDecideFrames;
        case ButtonAnim::KeyInvalid: return kKeyInvalidFrames;
        }
        return 0;
    }

    bool showsPause() const { return !m_element.paused && !m_element.ended; }
    bool seekable() const { return std::isfinite(m_element.duration) && m_element.duration > 0; }

    bool invalid(Button button) const
    {
        switch (button) {
        case Button::Play:
            return MediaControls::disabled(m_element) || m_element.error;
        case Button::ScreenSize:
            return !screenSizeUsable(m_element);
        case Button::Quality:
            return m_menuSlot ? !m_menuUsable : !m_element.qualityUp;
        default:
            return false;
        }
    }

    void animate(int button, ButtonAnim anim, double now)
    {
        m_buttons[button] = { anim, now };
    }

    void restartTimer(double now)
    {
        m_hideAt = now + kHideFrames / 60.0;
    }

    void show(double now)
    {
        restartTimer(now);
        if (m_shown)
            return;
        m_shown = true;
        m_barAnim = BarAnim::FrameIn;
        m_barSince = now;
        m_barMoves.push_back(true);
    }

    void hide(double now)
    {
        if (!m_shown)
            return;
        m_shown = false;
        m_barAnim = BarAnim::FrameOut;
        m_barSince = now;
        m_barMoves.push_back(false);
    }

    void touchDown(double x, double y, double now)
    {
        // With the bar off, a touch brings it back and does nothing else.
        if (!m_shown) {
            show(now);
            return;
        }
        restartTimer(now);
        int button = buttonAt(x, y);
        if (button >= 0) {
            m_pressed = button;
            m_pressedOn = true;
            animate(button, ButtonAnim::Select, now);
            pressCue(static_cast<Button>(button));
            return;
        }
        Part part = partAt(x, y);
        // A tap on the picture, above the bar, hides the bar when the finger lifts. The bar stays
        // up with the video on the TV alone.
        if (part == Part::None && !m_top && y < kTouchTop) {
            m_tapHide = true;
            return;
        }
        if ((part != Part::Knob && part != Part::SlideArea) || !seekable())
            return;
        double start = part == Part::Knob ? fraction() : std::clamp((x - kSlideArea.x) / kSlideArea.width, 0.0, 1.0);
        beginDrag(Drag::Touch, start, now);
        m_downX = x;
        m_dragOrigin = start;
        // A press on the slide area seeks when the finger lifts, after the scrub ends, so a page's own
        // seek handler gets it.
        m_tapSeek = part == Part::SlideArea;
    }

    void keyDecide(Button button, double now)
    {
        if (!m_shown)
            show(now);
        restartTimer(now);
        int index = static_cast<int>(button);
        if (invalid(button)) {
            animate(index, ButtonAnim::KeyInvalid, now);
            return;
        }
        animate(index, ButtonAnim::KeyDecide, now);
        pressCue(button);
        if (button == Button::Close)
            m_cues.push_back(MediaControls::Cue::Back);
        decide(button, now);
    }

    // Starting the video, Close, the TV button and the settings button take the touch-on sound;
    // pausing, HQ and the size button make none.
    void pressCue(Button button)
    {
        if (button == Button::Close || button == Button::Display || (button == Button::Quality && m_menuSlot)
            || (button == Button::Play && MediaControls::canPlay(m_element)))
            m_cues.push_back(MediaControls::Cue::TouchOn);
    }

    // What lifting the finger on a button adds.
    void releaseCue(Button button)
    {
        if (button == Button::Close)
            m_cues.push_back(MediaControls::Cue::Close);
        else if (button == Button::Display)
            m_cues.push_back(MediaControls::Cue::Display);
    }

    void decide(Button button, double now)
    {
        switch (button) {
        case Button::Close:
            m_actions.push_back(Action::Close);
            break;
        case Button::Play:
            send(MediaControls::canPlay(m_element) ? Command::Play : Command::Pause);
            break;
        case Button::Quality:
            if (m_menuSlot)
                m_actions.push_back(Action::Menu);
            else
                send(Command::Quality);
            break;
        case Button::ScreenSize:
            m_filled = !m_filled;
            m_screenSizeSince = now;
            break;
        case Button::Display:
            setTop(!m_top, now);
            break;
        }
    }

    void beginDrag(Drag drag, double start, double now)
    {
        m_drag = drag;
        m_fraction = start;
        m_knobSince = now;
        send(Command::BeginScrub);
    }

    void dragTo(double fraction)
    {
        fraction = std::clamp(fraction, 0.0, 1.0);
        if (fraction == m_fraction)
            return;
        m_fraction = fraction;
        if (!m_tapSeek)
            send(Command::Seek, fraction * m_element.duration);
    }

    // A drag or a scrub ends. A touch lifting seeks once more where it let go.
    void endDrag(double now, bool finalSeek)
    {
        bool tap = std::exchange(m_tapSeek, false) && finalSeek;
        if (finalSeek && !tap)
            send(Command::Seek, m_fraction * m_element.duration);
        send(Command::EndScrub);
        if (tap)
            send(Command::Seek, m_fraction * m_element.duration);
        m_drag = Drag::None;
        m_knobSince = now;
        m_scrubHeld = 0;
        m_stick = 0;
        restartTimer(now);
    }

    void skip(double seconds, double now)
    {
        if (!seekable() || m_drag != Drag::None)
            return;
        show(now);
        double to = std::clamp(fraction() + seconds / m_element.duration, 0.0, 1.0);
        send(Command::Seek, to * m_element.duration);
    }

    // The D-pad and the stick, a step each frame they're held.
    void scrub(const Keys& keys, double now)
    {
        int direction = keys.right - keys.left;
        if (!direction && std::fabs(keys.stickX) > kStickDead)
            direction = keys.stickX > 0 ? 1 : -1;
        bool pad = keys.left || keys.right;
        if (!direction || !seekable() || m_drag == Drag::Touch) {
            if (m_drag == Drag::Scrub)
                endDrag(now, false);
            return;
        }
        if (m_drag == Drag::None) {
            show(now);
            beginDrag(Drag::Scrub, fraction(), now);
            m_scrubLast = now;
            m_scrubHeld = 0;
            m_stick = 0;
        }
        int steps = frames(now - m_scrubLast);
        m_scrubLast += steps / 60.0;
        double moved = m_fraction;
        for (int step = 0; step < steps; ++step) {
            ++m_scrubHeld;
            m_stick = std::min(1.0, m_stick + kStickRamp);
            double speed = pad ? std::min(1.0, kScrubStart + (1 - kScrubStart) * m_scrubHeld / kScrubRampFrames) : m_stick;
            moved += direction * speed / kScrubFrames;
        }
        dragTo(moved);
        restartTimer(now);
    }

    void endFast()
    {
        m_fast = false;
        send(Command::Rate, m_rateBeforeFast);
    }

    void send(Command command, double seconds = 0)
    {
        m_out.push_back({ command, seconds, m_input });
    }

    Element m_element;
    bool m_has { false };
    double m_last { 0 };
    bool m_top { false };
    bool m_filled { false };
    double m_zoom { 1 };
    double m_screenSizeSince { -1e9 };
    double m_playToggleSince { -1e9 };

    bool m_shown { false };
    BarAnim m_barAnim { BarAnim::FrameIn };
    double m_barSince { -1e9 };
    double m_hideAt { -1 };

    Animation m_buttons[kButtons];
    bool m_hqButton { true };
    bool m_menuSlot { false };
    bool m_menuUsable { false };
    bool m_touching { false };
    int m_pressed { -1 };
    bool m_pressedOn { false };
    bool m_tapHide { false };

    Drag m_drag { Drag::None };
    double m_fraction { 0 };
    double m_dragOrigin { 0 };
    double m_downX { 0 };
    bool m_tapSeek { false };
    double m_knobSince { -1e9 };
    int m_scrubHeld { 0 };
    double m_scrubLast { 0 };
    double m_stick { 0 };

    Keys m_keys;
    bool m_keysStale { false };
    double m_lSince { -1 };
    double m_rSince { -1 };
    bool m_fast { false };
    double m_rateBeforeFast { 1 };

    Biscotti::MediaInput m_input { Biscotti::MediaInput::Touch };
    std::vector<MediaControls::Controls::Out> m_out;
    std::vector<Action> m_actions;
    std::vector<bool> m_barMoves;
    std::vector<MediaControls::Cue> m_cues;
};

} // namespace MediaToolbar
} // namespace Present
