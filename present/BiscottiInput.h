// Every controller a native app can hear, as one model: the GamePad and up to four Wii Remotes or
// Pro Controllers, each in a slot, with its buttons, sticks, touch and pointer, and events for
// connects, disconnects, button edges, touches and gestures. The system keyboard and the remotes'
// rumble are here too. It sits over the GamePad, Wii Remote and keyboard frameworks the web apps use
// and has no device code of its own.
//
//   Biscotti::Input input(screen);
//   input.start();
//   // each frame, before screen.beginFrame():
//   input.update();
//   for (auto& event : input.events()) { ... }
//   const Biscotti::ControllerState& pad = input.gamePad();
//
// Slots 0 to 3 are the console's four Wii Remote channels, a remote or a Pro Controller each, and
// slot 4 is the GamePad. A slot keeps its number while its controller is there. When it goes the
// number is free, and the console picks which free channel the next controller gets.
//
// The Wii Remote's Nunchuk and Classic Controller extensions aren't read: a remote with a Nunchuk
// shows as a remote, and its Z, C and stick aren't there. A Classic Controller takes a channel and
// gets no slot. The HOME button belongs to the system and isn't a button here.
//
// Everything runs on the thread that runs ProcUI's loop, once a frame. A remote's buttons are read
// at the frame, so a press shorter than one is missed. The GamePad's presses and touches are read
// at 8 ms and kept in order, so none are.
//
// Provisional.

#pragma once

#include <cstdint>
#include <memory>
#include <string>
#include <vector>

namespace Biscotti {

class Screen;

// Provisional.
enum class Controller : uint8_t {
    None,
    GamePad,
    Remote,
    Pro,
};

// "gamepad", "remote", "pro" or "none", for a log line. Provisional.
inline const char* controllerName(Controller controller)
{
    switch (controller) {
    case Controller::GamePad:
        return "gamepad";
    case Controller::Remote:
        return "remote";
    case Controller::Pro:
        return "pro";
    case Controller::None:
        break;
    }
    return "none";
}

// Provisional.
constexpr int kRemoteSlots = 4;
constexpr int kGamePadSlot = 4;
constexpr int kInputSlots = 5;

// One bit each, the same for every controller. A remote has A, B, One, Two, Plus, Minus and the
// pad. A Pro Controller has the GamePad's buttons without its screen. Provisional.
namespace Button {
enum : uint32_t {
    A = 1u << 0,
    B = 1u << 1,
    X = 1u << 2,
    Y = 1u << 3,
    L = 1u << 4,
    R = 1u << 5,
    ZL = 1u << 6,
    ZR = 1u << 7,
    Plus = 1u << 8,
    Minus = 1u << 9,
    Up = 1u << 10,
    Down = 1u << 11,
    Left = 1u << 12,
    Right = 1u << 13,
    StickL = 1u << 14,
    StickR = 1u << 15,
    One = 1u << 16,
    Two = 1u << 17,
};
}

// The button's name for a log line, "A", "Plus", "One", and "?" for anything else. Provisional.
inline const char* buttonName(uint32_t button)
{
    switch (button) {
    case Button::A: return "A";
    case Button::B: return "B";
    case Button::X: return "X";
    case Button::Y: return "Y";
    case Button::L: return "L";
    case Button::R: return "R";
    case Button::ZL: return "ZL";
    case Button::ZR: return "ZR";
    case Button::Plus: return "Plus";
    case Button::Minus: return "Minus";
    case Button::Up: return "Up";
    case Button::Down: return "Down";
    case Button::Left: return "Left";
    case Button::Right: return "Right";
    case Button::StickL: return "StickL";
    case Button::StickR: return "StickR";
    case Button::One: return "One";
    case Button::Two: return "Two";
    }
    return "?";
}

// A stick, -1 to 1 on each axis with y up, after a dead zone. Provisional.
struct Stick {
    float x { 0 };
    float y { 0 };
};

// Where a finger is on the GamePad's 854x480 screen. Provisional.
struct TouchPoint {
    bool down { false };
    int x { 0 };
    int y { 0 };
};

// Where a remote points: 0 to 1 across the TV's picture, y down, when it sees the sensor bar.
// Provisional.
struct PointerPoint {
    bool shown { false };
    float x { 0 };
    float y { 0 };
};

// A slot as it is now. Provisional.
struct ControllerState {
    // None while the slot is empty.
    Controller kind { Controller::None };
    // A controller that dropped and may come back within a few seconds, the way HOME makes remotes
    // drop. Its slot is kept, its buttons read as up and its finger as lifted. It goes empty with a
    // Disconnect if it doesn't come back.
    bool reconnecting { false };
    // Bits from Button, the buttons held at the last update().
    uint32_t buttons { 0 };
    Stick left;
    Stick right;
    // The GamePad's touch screen.
    TouchPoint touch;
    // A remote's pointer.
    PointerPoint pointer;
    // 0 to 4, -1 when unknown. Wireless controllers only.
    int battery { -1 };
    bool charging { false };

    bool connected() const { return kind != Controller::None; }
    bool held(uint32_t button) const { return (buttons & button) == button; }
};

// What happened between two update() calls. Provisional.
struct InputEvent {
    enum class Kind : uint8_t {
        // A controller arrived in slot, or went from it. controller says which; a Disconnect names
        // the one that left. A slot whose controller changes kind gets both, the Disconnect first.
        Connect,
        Disconnect,
        // button is one Button bit.
        Press,
        Release,
        // The GamePad's finger, at x and y. A TouchUp carries the speed it lifted at in dx and dy, in
        // pixels a 60 Hz frame.
        TouchDown,
        TouchMove,
        TouchUp,
        // A touch that stayed within the slop and lifted, at where it went down. second is the
        // second tap of a double tap.
        Tap,
        // A touch held still past the long press time, at where it went down, finger still down.
        LongPress,
        // A touch that moved past the slop: dx and dy are how far the content follows it, positive
        // right and down, as a scroll would. Glide is the movement after the finger lifted, and
        // GlideEnded the last of it.
        Drag,
    };
    enum class Phase : uint8_t {
        Began,
        Changed,
        Ended,
        Glide,
        GlideEnded,
    };
    Kind kind { Kind::Press };
    int slot { 0 };
    Controller controller { Controller::None };
    uint32_t button { 0 };
    int x { 0 };
    int y { 0 };
    float dx { 0 };
    float dy { 0 };
    Phase phase { Phase::Changed };
    bool second { false };
    // When it happened, in ms on the update clock. A remote's events have the time of the update
    // that saw them.
    double ms { 0 };
};

// How a remote's motor buzzes. Provisional.
enum class Rumble : uint8_t {
    // A short tap, the one an app's select makes.
    Select,
    // A short double pulse.
    Error,
};

// Provisional.
class Input {
public:
    // Provisional.
    explicit Input(Screen&);
    // Takes the remotes off and puts the GamePad's reader down.
    ~Input();

    Input(const Input&) = delete;
    Input& operator=(const Input&) = delete;

    // After the screen's start(). Starts the GamePad's reader and the remotes' threads, and hands the
    // keyboard the remotes' pointers. The GamePad is read in any case; false only says the remotes
    // didn't start, which WIIMOTE=0 does too. Provisional.
    bool start();
    bool remotesRunning() const;

    // Once a frame on the thread that runs the loop, before the screen's beginFrame(): reads every
    // controller, makes the events and the states. Provisional.
    void update();

    // The events update() made, oldest first, until the next one. Provisional.
    const std::vector<InputEvent>& events() const;

    // A slot's state as of update(), kInputSlots of them. Provisional.
    const ControllerState& controller(int slot) const;
    const ControllerState& gamePad() const { return controller(kGamePadSlot); }

    // The remote in slot buzzes. True when a pulse started: false for a slot with no remote in it, a
    // Pro Controller (the framework doesn't drive its motor), the GamePad, the console's own Rumble
    // setting being off, or a pulse too close behind the last. The motor goes off by itself at the end
    // of the pattern and when the app goes to HOME. WIIMOTE_RUMBLE=0 in env.txt turns the motors
    // off. Provisional.
    bool rumble(int slot, Rumble);
    // A pattern of count pulses, on for onMs and off for offMs. The remote's own limits cap it: 200
    // ms on, 500 off and 4 pulses. Provisional.
    bool rumble(int slot, int onMs, int offMs, int count);

    // The system keyboard, on the GamePad and on the TV too with tv. text is what the field holds,
    // hint what it shows while empty, both UTF-8, and maxLength is in characters, -1 for none. While
    // it's up it has every controller: the GamePad, and the remotes' pointers and buttons. Asking
    // again before the answer is taken replaces the earlier ask. Provisional.
    struct KeyboardRequest {
        std::string text;
        std::string hint;
        int maxLength { -1 };
        bool password { false };
        bool tv { false };
    };
    void showKeyboard(const KeyboardRequest&);
    // Takes it down with no answer. Provisional.
    void cancelKeyboard();
    // Up, or on its way up or down. Provisional.
    bool keyboardShown() const;
    // What the keyboard came back with, handed out once: Ok and the text, or Cancel. Every ask gets
    // one answer unless cancelKeyboard or a newer ask comes first. None otherwise. Provisional.
    enum class KeyboardAnswer : uint8_t {
        None,
        Ok,
        Cancel,
    };
    KeyboardAnswer keyboardAnswer(std::string& text);

    struct State;

private:
    std::unique_ptr<State> m_state;
};

} // namespace Biscotti
