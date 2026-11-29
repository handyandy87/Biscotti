// What an app's UI sounds are called and when they may play, apart from playing them. Each action
// is one event from the browser's sound archive, or none for one that stays silent, picked from
// the measured table in webkit/docs/ui-sounds.md. The switches, the repeat throttle,
// the page's mute, the HOME hold and the press logic for page taps and focus moves are here, so
// the Mac checks run them. AppSounds.h plays what these let through.

#pragma once

#include "UiSoundTriggers.h"

#include <array>
#include <cstddef>
#include <cstdint>
#include <cstdlib>
#include <iterator>
#include <string>

namespace Present {

enum class UiAction {
    // A finger lands on something pressable, slides off it, or lifts on it.
    TouchOn,
    Cancel,
    Decide,
    // A lift on a plain button, the stock toolbar's.
    Button,
    // The D-pad moves the focus, A presses what has it, B goes back.
    Select,
    Enter,
    Back,
    // A click for each stretch scrolled, and the stop at either end.
    ScrollTick,
    ScrollEnd,
    Error,
    Check,
    Finish,
    // A favorite or a like set and cleared, and a move to the next or previous item.
    FavoriteSet,
    FavoriteUnset,
    Next,
    Previous,
    // A tab picked, and a tab or panel closed.
    Tab,
    Close,
    Waiting,
    // The keyboard coming up and closing with OK or Cancel.
    KeyboardOpen,
    KeyboardOk,
    KeyboardCancel,
    Count,
};

struct UiActionName {
    // What a page and the log call it.
    const char* name;
    // The archive's event, empty for an action that plays nothing.
    const char* event;
};

inline constexpr UiActionName kUiActions[] = {
    { "touchOn", "" },
    { "cancel", "SE_CMN_TOUCH_CANCEL" },
    { "decide", "SE_SF_DECIDE_TOUCHOFF" },
    { "button", "SE_SF_BTN_TOUCHOFF" },
    { "select", "SE_CMN_DPD_SELECT" },
    { "enter", "SE_SF_DECIDE_TOUCHOFF" },
    { "back", "SE_SF_CANCEL_TOUCHOFF" },
    { "scrollTick", "SE_BAR_SCROLL" },
    { "scrollEnd", "SE_BAR_SCROLL_END" },
    { "error", "SE_BAR_ERROR_APPEAR" },
    { "check", "SE_BAR_BTN_CHECK_TOUCH_OFF" },
    { "finish", "SE_BAR_BTN_FINISH_TOUCH_OFF" },
    { "favoriteSet", "SE_SF_FAV_TOUCHOFF" },
    { "favoriteUnset", "SE_SF_DELTAB_TOUCHOFF" },
    { "next", "SE_SF_NEXT" },
    { "previous", "SE_SF_PREV" },
    { "tab", "SE_SF_TAB_TOUCHOFF" },
    { "close", "SE_SF_DELTAB_TOUCHOFF" },
    { "waiting", "SE_BAR_WAITING" },
    { "keyboardOpen", "SE_SKB_APPEAR_KEYBOARD" },
    { "keyboardOk", "SE_SKB_BTN_FINISH_OK_DECIDE" },
    { "keyboardCancel", "SE_SKB_BTN_FINISH_NG_DECIDE" },
};
static_assert(std::size(kUiActions) == static_cast<size_t>(UiAction::Count));

inline const char* uiActionName(UiAction action)
{
    return action < UiAction::Count ? kUiActions[static_cast<int>(action)].name : "";
}

inline const char* uiActionEvent(UiAction action)
{
    return action < UiAction::Count ? kUiActions[static_cast<int>(action)].event : "";
}

// Whether action has an event to play. A silent one keeps its name, so a page can still ask for it.
inline bool uiActionSounds(UiAction action)
{
    return *uiActionEvent(action) != 0;
}

// The action a page or the log calls name, Count for none.
inline UiAction uiActionNamed(const std::string& name)
{
    for (int index = 0; index < static_cast<int>(UiAction::Count); ++index) {
        if (name == kUiActions[index].name)
            return static_cast<UiAction>(index);
    }
    return UiAction::Count;
}

// UI_SOUNDS=0 turns them off, 1 on, anything else or nothing leaves them at defaultOn. UI_SOUNDS_VOLUME
// is 0 to 100, in percent of the sounds' own level, 100 when unset or not a number in range.
struct UiSoundSwitches {
    bool on { true };
    float volume { 1 };
    // What was wrong with a value that got ignored, empty when nothing was.
    std::string note;
};

inline UiSoundSwitches parseUiSoundSwitches(const char* on, const char* volume, bool defaultOn = true)
{
    UiSoundSwitches switches;
    switches.on = defaultOn;
    if (on && *on) {
        std::string value = on;
        if (value == "0")
            switches.on = false;
        else if (value == "1")
            switches.on = true;
        else
            switches.note = "UI_SOUNDS=" + value + (defaultOn ? " isn't 0 or 1, so on" : " isn't 0 or 1, so off");
    }
    if (volume && *volume) {
        char* end = nullptr;
        long percent = strtol(volume, &end, 10);
        if (*end || percent < 0 || percent > 100) {
            if (!switches.note.empty())
                switches.note += "; ";
            switches.note += std::string("UI_SOUNDS_VOLUME=") + volume + " isn't 0 to 100, so 100";
        } else
            switches.volume = percent / 100.0f;
    }
    return switches;
}

// Whether an action may start now. The same action again within its rest is dropped, so a held
// D-pad or a fast scroll gives a steady tick and not a buzz. Nothing plays while the page muted
// the sounds or while the app is in the HOME release.
class UiSoundGate {
public:
    // The rest between two of the same action, in milliseconds.
    static constexpr double kRestMs = 40;
    static constexpr double kSelectRestMs = 90;
    static constexpr double kScrollTickRestMs = 60;
    // A held page key at the end of the page repeats, and the end sound plays once per push.
    static constexpr double kScrollEndRestMs = 400;

    static double restMs(UiAction action)
    {
        switch (action) {
        case UiAction::Select:
            return kSelectRestMs;
        case UiAction::ScrollTick:
            return kScrollTickRestMs;
        case UiAction::ScrollEnd:
            return kScrollEndRestMs;
        default:
            return kRestMs;
        }
    }

    bool allow(UiAction action, double nowMs)
    {
        if (action >= UiAction::Count || m_muted || m_held)
            return false;
        double& last = m_last[static_cast<int>(action)];
        if (last >= 0 && nowMs - last < restMs(action))
            return false;
        last = nowMs;
        return true;
    }

    void setMuted(bool muted) { m_muted = muted; }
    bool muted() const { return m_muted; }
    // The app lost the foreground, or got it back.
    void setHeld(bool held) { m_held = held; }
    bool held() const { return m_held; }

private:
    std::array<double, static_cast<size_t>(UiAction::Count)> m_last = [] {
        std::array<double, static_cast<size_t>(UiAction::Count)> last { };
        last.fill(-1);
        return last;
    }();
    bool m_muted { false };
    bool m_held { false };
};

// A finger on a page, as the engine's hit test sees it: the pressable element under the finger,
// 0 for none, and where it is in view pixels. TouchOn as it lands on one, Decide as it lifts on the
// same one, Cancel as it slides off or lifts off it. Moving further than kSlop from where it landed
// counts as off, since that drag scrolls the page.
class PageTouchSounds {
public:
    static constexpr int kSlop = 16;

    UiAction down(uint64_t pressable, int x, int y)
    {
        m_pressed = pressable;
        m_x = x;
        m_y = y;
        m_dragged = false;
        return m_press.down(pressable != 0) == PressEvent::Down ? UiAction::TouchOn : UiAction::Count;
    }

    UiAction move(uint64_t pressable, int x, int y)
    {
        return m_press.move(on(pressable, x, y)) == PressEvent::Cancel ? UiAction::Cancel : UiAction::Count;
    }

    UiAction up(uint64_t pressable, int x, int y)
    {
        switch (m_press.up(on(pressable, x, y))) {
        case PressEvent::Go:
            return UiAction::Decide;
        case PressEvent::Cancel:
            return UiAction::Cancel;
        default:
            return UiAction::Count;
        }
    }

    bool holding() const { return m_press.holding(); }

private:
    bool on(uint64_t pressable, int x, int y)
    {
        if (std::abs(x - m_x) > kSlop || std::abs(y - m_y) > kSlop)
            m_dragged = true;
        return !m_dragged && pressable == m_pressed;
    }

    PressSounds m_press;
    uint64_t m_pressed { 0 };
    int m_x { 0 };
    int m_y { 0 };
    bool m_dragged { false };
};

// The buttons that move around a page and press what has focus, as the app maps them to keys.
enum class PageKey {
    Up,
    Down,
    Left,
    Right,
    Enter,
    Back,
    PageUp,
    PageDown,
    Other,
};

// The sound a key gives as it goes down, and only when the page used it: an arrow that moved the
// focus or scrolled gives Select, Enter gives Enter and Back gives Back. A key the page didn't use
// stays silent, so a D-pad on a page with nothing to move to makes no sound. Page up and down are
// the exception: one that scrolled ticks, one the page couldn't use hit the end.
inline UiAction pageKeySound(PageKey key, bool used)
{
    if (key == PageKey::PageUp || key == PageKey::PageDown)
        return used ? UiAction::ScrollTick : UiAction::ScrollEnd;
    if (!used)
        return UiAction::Count;
    switch (key) {
    case PageKey::Up:
    case PageKey::Down:
    case PageKey::Left:
    case PageKey::Right:
        return UiAction::Select;
    case PageKey::Enter:
        return UiAction::Enter;
    case PageKey::Back:
        return UiAction::Back;
    default:
        return UiAction::Count;
    }
}

} // namespace Present
