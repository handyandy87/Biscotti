// The GamePad's sticks and buttons as what a page needs: keys for the buttons, scrolling or keys for
// the sticks. One default table every app starts from, rows an app puts over it, and what a page asks
// for through window.wiiu.gamepad on top. Nothing of the console's in it, so the Mac tests build it.
//
// Buttons come in as GamePadInput's press, release and repeat events and go out as keys. The sticks
// come in as positions once an engine loop and go out as scroll pixels for View::scroll, the path a
// touch drag takes, worked out for every 60 Hz frame since the last loop. HOME is never in a table.
//
// The tables are data: a ButtonRow per button, a StickUse per stick and one StickTuning, so another
// device adds a table of its own that names the same keys and uses.
//
// Provisional.

#pragma once

#include <algorithm>
#include <cmath>
#include <cstdint>
#include <cstdlib>
#include <cstring>
#include <string>
#include <vector>

namespace Present {

// VPAD's button bits, the values vpad/input.h gives them.
namespace PadButton {
constexpr uint32_t A = 0x8000;
constexpr uint32_t B = 0x4000;
constexpr uint32_t X = 0x2000;
constexpr uint32_t Y = 0x1000;
constexpr uint32_t Left = 0x0800;
constexpr uint32_t Right = 0x0400;
constexpr uint32_t Up = 0x0200;
constexpr uint32_t Down = 0x0100;
constexpr uint32_t ZL = 0x0080;
constexpr uint32_t ZR = 0x0040;
constexpr uint32_t L = 0x0020;
constexpr uint32_t R = 0x0010;
constexpr uint32_t Plus = 0x0008;
constexpr uint32_t Minus = 0x0004;
constexpr uint32_t Home = 0x0002;
constexpr uint32_t StickR = 0x00020000;
constexpr uint32_t StickL = 0x00040000;
// VPAD sets these while a stick is pushed past about half way.
constexpr uint32_t RStickLeft = 0x04000000;
constexpr uint32_t RStickRight = 0x02000000;
constexpr uint32_t RStickUp = 0x01000000;
constexpr uint32_t RStickDown = 0x00800000;
constexpr uint32_t LStickLeft = 0x40000000;
constexpr uint32_t LStickRight = 0x20000000;
constexpr uint32_t LStickUp = 0x10000000;
constexpr uint32_t LStickDown = 0x08000000;
constexpr uint32_t LStickAll = LStickLeft | LStickRight | LStickUp | LStickDown;
constexpr uint32_t RStickAll = RStickLeft | RStickRight | RStickUp | RStickDown;
} // namespace PadButton

// A key as a page sees it: its KeyboardEvent key and keyCode. A null name is no key.
struct PadKey {
    const char* name { nullptr };
    int code { 0 };
};

// Every key a row or a page's setMapping can name. The color, info and channel codes are the ones
// TV browsers send (403 to 406, 457, 427 and 428), and the media ones 415, 412 and 417.
inline constexpr PadKey kPadKeys[] = {
    { "ArrowUp", 38 }, { "ArrowDown", 40 }, { "ArrowLeft", 37 }, { "ArrowRight", 39 },
    { "Enter", 13 }, { "Escape", 27 }, { "Backspace", 8 }, { "Tab", 9 }, { " ", 32 },
    { "PageUp", 33 }, { "PageDown", 34 }, { "Home", 36 }, { "End", 35 },
    { "ContextMenu", 93 }, { "Info", 457 },
    { "ColorF0Red", 403 }, { "ColorF1Green", 404 }, { "ColorF2Yellow", 405 }, { "ColorF3Blue", 406 },
    { "MediaPlayPause", 415 }, { "MediaRewind", 412 }, { "MediaFastForward", 417 },
    { "ChannelUp", 427 }, { "ChannelDown", 428 },
    { "BrowserSearch", 170 }, { "BrowserHome", 172 },
};

inline PadKey findPadKey(const char* name)
{
    if (name)
        for (auto& key : kPadKeys)
            if (!std::strcmp(key.name, name))
                return key;
    return { };
}

// One button's row: its name for overrides and the page, the key it sends, and whether a held press
// goes again (400 ms, then every 80).
struct ButtonRow {
    uint32_t button { 0 };
    const char* name { "" };
    PadKey key;
    bool repeat { false };
};

// What a stick does. Arrows and PageKeys go by VPAD's emulation bits, so they act like the D-pad.
enum class StickUse {
    None,
    // Scrolls the page under the view's center, faster the further it's pushed.
    Scroll,
    // Arrow keys, which move focus in a page that has its own.
    Arrows,
    // Up and down as PageUp and PageDown, left and right as nothing.
    PageKeys,
};

inline const char* stickUseName(StickUse use)
{
    switch (use) {
    case StickUse::Scroll:
        return "scroll";
    case StickUse::Arrows:
        return "arrows";
    case StickUse::PageKeys:
        return "pagekeys";
    default:
        return "none";
    }
}

inline bool stickUseFromName(const char* name, StickUse& use)
{
    if (!name)
        return false;
    for (StickUse u : { StickUse::None, StickUse::Scroll, StickUse::Arrows, StickUse::PageKeys }) {
        if (!std::strcmp(name, stickUseName(u))) {
            use = u;
            return true;
        }
    }
    return false;
}

// How a stick's position turns into a scroll speed.
struct StickTuning {
    // GAMEPAD_STICK_DEADZONE: a push shorter than this is nothing. Past it the speed ramps up from 0,
    // so there's no jump where it starts.
    double deadZone { 0.15 };
    // GAMEPAD_STICK_CURVE: the ramp's power, 1 for straight. Above 1 a small push is slower and a
    // full one the same.
    double curve { 1.5 };
    // GAMEPAD_STICK_SCROLL_MAX: px a 60 Hz frame with the stick all the way over. 16 is the console
    // browser's.
    double maxPx { 16 };
    // The console browser speeds a stick held all the way over: after 40 frames, 1.25 times every 15
    // frames. It stops at speedUpMax times.
    int steadyFrames { 40 };
    double speedUp { 1.25 };
    double speedUpFrames { 15 };
    double speedUpMax { 4 };
    // A loop that took longer than this many frames scrolls this many, so a stall doesn't jump.
    double maxFrames { 30 };
};

// A device's whole table.
struct ControlsTable {
    std::vector<ButtonRow> buttons;
    StickUse left { StickUse::Scroll };
    StickUse right { StickUse::Scroll };
    StickTuning tuning;
};

// The default: the D-pad as arrows, A Enter, B Escape, L and R a page up and down, ZL and ZR the top
// and bottom, + and - the menu and info keys, X, Y and the stick presses the four color keys. Both
// sticks scroll, the left one the way the console browser's does.
inline ControlsTable defaultControls()
{
    using namespace PadButton;
    ControlsTable table;
    table.buttons = {
        { Up, "Up", findPadKey("ArrowUp"), true },
        { Down, "Down", findPadKey("ArrowDown"), true },
        { Left, "Left", findPadKey("ArrowLeft"), true },
        { Right, "Right", findPadKey("ArrowRight"), true },
        { A, "A", findPadKey("Enter"), false },
        { B, "B", findPadKey("Escape"), false },
        { X, "X", findPadKey("ColorF0Red"), false },
        { Y, "Y", findPadKey("ColorF1Green"), false },
        { L, "L", findPadKey("PageUp"), true },
        { R, "R", findPadKey("PageDown"), true },
        { ZL, "ZL", findPadKey("Home"), false },
        { ZR, "ZR", findPadKey("End"), false },
        { Plus, "Plus", findPadKey("ContextMenu"), false },
        { Minus, "Minus", findPadKey("Info"), false },
        { StickL, "LeftStickPress", findPadKey("ColorF2Yellow"), false },
        { StickR, "RightStickPress", findPadKey("ColorF3Blue"), false },
    };
    return table;
}

// The name a page and an override use for a button, the emulation bits included.
inline const char* padButtonName(uint32_t button)
{
    using namespace PadButton;
    switch (button) {
    case A: return "A";
    case B: return "B";
    case X: return "X";
    case Y: return "Y";
    case Left: return "Left";
    case Right: return "Right";
    case Up: return "Up";
    case Down: return "Down";
    case ZL: return "ZL";
    case ZR: return "ZR";
    case L: return "L";
    case R: return "R";
    case Plus: return "Plus";
    case Minus: return "Minus";
    case Home: return "Home";
    case StickL: return "LeftStickPress";
    case StickR: return "RightStickPress";
    case LStickUp: return "LeftStickUp";
    case LStickDown: return "LeftStickDown";
    case LStickLeft: return "LeftStickLeft";
    case LStickRight: return "LeftStickRight";
    case RStickUp: return "RightStickUp";
    case RStickDown: return "RightStickDown";
    case RStickLeft: return "RightStickLeft";
    case RStickRight: return "RightStickRight";
    default: return nullptr;
    }
}

// A stick at x, y (-1..1, up positive) after the dead zone and curve, the same direction with a
// length of 0 to 1.
inline void shapeStick(double x, double y, const StickTuning& tuning, double& outX, double& outY)
{
    double length = std::sqrt(x * x + y * y);
    if (length <= tuning.deadZone || length == 0 || tuning.deadZone >= 1) {
        outX = outY = 0;
        return;
    }
    double clipped = std::min(length, 1.0);
    double ramp = std::pow((clipped - tuning.deadZone) / (1 - tuning.deadZone), tuning.curve > 0 ? tuning.curve : 1);
    outX = x / length * ramp;
    outY = y / length * ramp;
}

// A key going down or up, and the button behind it.
struct ControlKey {
    PadKey key;
    bool down { false };
    uint32_t button { 0 };
};

struct ControlsOutput {
    std::vector<ControlKey> keys;
    // For View::scroll: positive goes right and down the page.
    int scrollX { 0 };
    int scrollY { 0 };
};

enum class PadEdge {
    Press,
    Release,
    Repeat,
};

class GamePadControls {
public:
    explicit GamePadControls(ControlsTable table = defaultControls())
        : m_base(std::move(table))
    {
        m_table = m_base;
    }

    // An app's rows over the table it started from: each replaces the row for its button, or is added
    // when there's none, and a row with no key turns its button off. This is the table setMapping
    // and resetPage go back to.
    void overrideRows(const std::vector<ButtonRow>& rows)
    {
        for (auto& row : rows)
            setRow(m_base, row);
        m_table = m_base;
    }

    void setStick(bool left, StickUse use)
    {
        (left ? m_base.left : m_base.right) = use;
        (left ? m_table.left : m_table.right) = use;
    }

    void setTuning(const StickTuning& tuning)
    {
        m_base.tuning = tuning;
        m_table.tuning = tuning;
    }

    const ControlsTable& table() const { return m_table; }

    // The row a button press goes by, the sticks' Arrows and PageKeys included. One with no key for
    // none.
    ButtonRow row(uint32_t button) const
    {
        for (auto& row : m_table.buttons)
            if (row.button == button)
                return row;
        for (auto& row : stickRows())
            if (row.button == button)
                return row;
        return { button, padButtonName(button), { }, false };
    }

    // For GamePadInput::setRepeat.
    uint32_t repeatButtons() const
    {
        uint32_t buttons = 0;
        for (auto& row : m_table.buttons)
            if (row.repeat)
                buttons |= row.button;
        for (auto& row : stickRows())
            if (row.repeat && row.key.name)
                buttons |= row.button;
        return buttons;
    }

    // GAMEPAD_KEYS=0 and GAMEPAD_STICKS=0.
    void setKeysOn(bool on) { m_keysOn = on; }
    void setSticksOn(bool on) { m_sticksOn = on; }
    bool keysOn() const { return m_keysOn; }
    bool sticksOn() const { return m_sticksOn; }

    // window.wiiu.gamepad.releaseKeys(false): the page has the GamePad, so no keys and no scrolling
    // go out until it gives it back or the page goes away. A key already down still gets its up.
    void setPageHasPad(bool has) { m_pageHasPad = has; }
    bool pageHasPad() const { return m_pageHasPad; }

    // window.wiiu.gamepad.setMapping(name, action): name is a button's, with action a key name or
    // "none", or LeftStick or RightStick, with action a stick use. False when either isn't known.
    bool setPageMapping(const std::string& name, const std::string& action)
    {
        if (name == "LeftStick" || name == "RightStick") {
            StickUse use;
            if (!stickUseFromName(action.c_str(), use))
                return false;
            (name == "LeftStick" ? m_table.left : m_table.right) = use;
            return true;
        }
        PadKey key = findPadKey(action.c_str());
        if (!key.name && action != "none")
            return false;
        for (auto& row : m_table.buttons) {
            if (name == row.name) {
                row.key = key;
                return true;
            }
        }
        for (uint32_t bit = 1; bit; bit <<= 1) {
            const char* buttonName = padButtonName(bit);
            if (buttonName && name == buttonName && bit != PadButton::Home) {
                setRow(m_table, { bit, buttonName, key, true });
                return true;
            }
        }
        return false;
    }

    // A new page: the app's table again, and the GamePad back with the framework.
    void resetPage()
    {
        m_table = m_base;
        m_pageHasPad = false;
    }

    // One of GamePadInput's button events. A press or repeat of a row's button sends its key down,
    // a release sends it up. A held button keeps the key it went down with until it's let go, so a
    // mapping changed meanwhile can't leave that key without its up.
    void button(PadEdge edge, uint32_t button, ControlsOutput& out)
    {
        int index = bitIndex(button);
        if (index < 0)
            return;
        if (edge == PadEdge::Release) {
            if (m_down[index].name) {
                out.keys.push_back({ m_down[index], false, button });
                m_down[index] = { };
            }
            return;
        }
        if (!m_keysOn || m_pageHasPad)
            return;
        ButtonRow found = row(button);
        if (!found.key.name || (edge == PadEdge::Repeat && !found.repeat))
            return;
        PadKey key = edge == PadEdge::Repeat && m_down[index].name ? m_down[index] : found.key;
        out.keys.push_back({ key, true, button });
        m_down[index] = key;
    }

    // The sticks at nowMs, x and y from -1 to 1 with up positive. The scroll for every 60 Hz frame
    // since the last call goes on out; the first call only starts the clock.
    void sticks(double lx, double ly, double rx, double ry, double nowMs, ControlsOutput& out)
    {
        double frames = m_lastMs < 0 ? 0 : std::clamp((nowMs - m_lastMs) / kFrameMs, 0.0, m_table.tuning.maxFrames);
        m_lastMs = nowMs;
        double vx = 0;
        double vy = 0;
        bool full = false;
        auto add = [&](StickUse use, double x, double y) {
            if (use != StickUse::Scroll)
                return;
            double sx;
            double sy;
            shapeStick(x, y, m_table.tuning, sx, sy);
            vx += sx;
            vy += sy;
            full = full || std::hypot(sx, sy) >= kFull;
        };
        if (m_sticksOn && !m_pageHasPad) {
            add(m_table.left, lx, ly);
            add(m_table.right, rx, ry);
        }
        if (!vx && !vy) {
            m_steady = 0;
            m_restX = m_restY = 0;
            return;
        }
        double speed = m_table.tuning.maxPx * speedUpFactor(frames, full);
        // Up on the stick goes up the page, so y turns over.
        m_restX += vx * speed * frames;
        m_restY += -vy * speed * frames;
        int dx = static_cast<int>(m_restX);
        int dy = static_cast<int>(m_restY);
        m_restX -= dx;
        m_restY -= dy;
        out.scrollX += dx;
        out.scrollY += dy;
    }

    static constexpr double kFrameMs = 1000.0 / 60;

private:
    // Pushed this far, a stick counts as all the way over for the speed-up.
    static constexpr double kFull = 0.95;

    double speedUpFactor(double frames, bool full)
    {
        if (!full) {
            m_steady = 0;
            return 1;
        }
        m_steady += frames;
        auto& tuning = m_table.tuning;
        if (m_steady <= tuning.steadyFrames)
            return 1;
        double factor = std::pow(tuning.speedUp, (m_steady - tuning.steadyFrames) / tuning.speedUpFrames);
        return std::min(factor, tuning.speedUpMax);
    }

    static void setRow(ControlsTable& table, const ButtonRow& row)
    {
        for (auto& existing : table.buttons) {
            if (existing.button == row.button) {
                existing = row;
                return;
            }
        }
        table.buttons.push_back(row);
    }

    static int bitIndex(uint32_t button)
    {
        if (!button || (button & (button - 1)))
            return -1;
        int index = 0;
        while (!(button & 1)) {
            button >>= 1;
            ++index;
        }
        return index;
    }

    // The emulation-bit rows a stick's use makes, kept apart so an app's row for the same bit wins.
    std::vector<ButtonRow> stickRows() const
    {
        using namespace PadButton;
        std::vector<ButtonRow> rows;
        auto add = [&](StickUse use, uint32_t up, uint32_t down, uint32_t left, uint32_t right) {
            if (use == StickUse::Arrows) {
                rows.push_back({ up, padButtonName(up), findPadKey("ArrowUp"), true });
                rows.push_back({ down, padButtonName(down), findPadKey("ArrowDown"), true });
                rows.push_back({ left, padButtonName(left), findPadKey("ArrowLeft"), true });
                rows.push_back({ right, padButtonName(right), findPadKey("ArrowRight"), true });
            } else if (use == StickUse::PageKeys) {
                rows.push_back({ up, padButtonName(up), findPadKey("PageUp"), true });
                rows.push_back({ down, padButtonName(down), findPadKey("PageDown"), true });
            }
        };
        add(m_table.left, LStickUp, LStickDown, LStickLeft, LStickRight);
        add(m_table.right, RStickUp, RStickDown, RStickLeft, RStickRight);
        return rows;
    }

    ControlsTable m_base;
    ControlsTable m_table;
    bool m_keysOn { true };
    bool m_sticksOn { true };
    bool m_pageHasPad { false };
    PadKey m_down[32];
    double m_lastMs { -1 };
    double m_restX { 0 };
    double m_restY { 0 };
    double m_steady { 0 };
};

// The switches as env.txt gives them, through get (getenv or the app's own reader). A value that
// doesn't parse, or is out of range, leaves the default.
template<typename Get>
inline void applyControlSwitches(GamePadControls& controls, Get get)
{
    auto number = [&](const char* name, double low, double high, double& value) {
        const char* text = get(name);
        if (!text || !*text)
            return;
        char* end = nullptr;
        double parsed = std::strtod(text, &end);
        if (end != text && !*end && parsed >= low && parsed <= high)
            value = parsed;
    };
    auto off = [&](const char* name) {
        const char* text = get(name);
        return text && text[0] == '0' && !text[1];
    };
    StickTuning tuning = controls.table().tuning;
    number("GAMEPAD_STICK_DEADZONE", 0, 0.9, tuning.deadZone);
    number("GAMEPAD_STICK_CURVE", 0.2, 5, tuning.curve);
    number("GAMEPAD_STICK_SCROLL_MAX", 1, 200, tuning.maxPx);
    controls.setTuning(tuning);
    controls.setSticksOn(!off("GAMEPAD_STICKS"));
    controls.setKeysOn(!off("GAMEPAD_KEYS"));
}

} // namespace Present
