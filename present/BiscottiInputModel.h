// What BiscottiInput.h does with the frameworks' output, with nothing of the console's in it, so the Mac
// tests drive it with fakes. RemoteSlots turns each Wii Remote channel's info, buttons and sticks
// into a slot and its connect, disconnect and button events; PadSlot turns the GamePad's samples,
// presses and touches into the GamePad slot and its events, with the gesture layer on the touches.
// Model holds both and the states and events an Input hands out.
//
// A remote source is anything with the calls WiimoteInput has: take(events), info(channel),
// buttons(channel), analog(channel) and pointerState(channel).
//
// Internal.

#pragma once

#include "BiscottiInput.h"
#include "GamePadGestures.h"
#include "WiimoteCursor.h"
#include "WiimoteLogic.h"
#include "WiimoteMaps.h"

#include <algorithm>
#include <array>
#include <cmath>
#include <cstdint>
#include <memory>
#include <vector>

namespace Biscotti::InputModel {

// VPADStatus::hold's bits. BiscottiInput.cpp checks them against the SDK's.
namespace Vpad {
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
constexpr uint32_t StickR = 0x00020000;
constexpr uint32_t StickL = 0x00040000;
}

// The GamePad's stick dead zone, the same 0.15 the page controls use.
constexpr float kPadDeadZone = 0.15f;

// How long the GamePad's slot is kept after its samples stop before it goes with a Disconnect. The
// remote's away grace, since no GamePad gap has been measured.
constexpr double kPadAwayGraceMs = Present::WiimoteTuning::kAwayGrace / 1000;

inline uint32_t buttonsFromVpad(uint32_t hold)
{
    struct Row {
        uint32_t vpad;
        uint32_t button;
    };
    static constexpr Row rows[] = {
        { Vpad::A, Button::A }, { Vpad::B, Button::B }, { Vpad::X, Button::X }, { Vpad::Y, Button::Y },
        { Vpad::L, Button::L }, { Vpad::R, Button::R }, { Vpad::ZL, Button::ZL }, { Vpad::ZR, Button::ZR },
        { Vpad::Plus, Button::Plus }, { Vpad::Minus, Button::Minus }, { Vpad::Up, Button::Up },
        { Vpad::Down, Button::Down }, { Vpad::Left, Button::Left }, { Vpad::Right, Button::Right },
        { Vpad::StickL, Button::StickL }, { Vpad::StickR, Button::StickR },
    };
    uint32_t buttons = 0;
    for (auto& row : rows) {
        if (hold & row.vpad)
            buttons |= row.button;
    }
    return buttons;
}

// The Wii Remote framework's unified bits. Home, the Nunchuk's Z and C and the stick directions
// have no button here.
inline uint32_t buttonsFromWiimote(uint32_t unified)
{
    struct Row {
        uint32_t wiimote;
        uint32_t button;
    };
    static constexpr Row rows[] = {
        { Present::WiimoteButton::A, Button::A }, { Present::WiimoteButton::B, Button::B },
        { Present::WiimoteButton::X, Button::X }, { Present::WiimoteButton::Y, Button::Y },
        { Present::WiimoteButton::L, Button::L }, { Present::WiimoteButton::R, Button::R },
        { Present::WiimoteButton::ZL, Button::ZL }, { Present::WiimoteButton::ZR, Button::ZR },
        { Present::WiimoteButton::Plus, Button::Plus }, { Present::WiimoteButton::Minus, Button::Minus },
        { Present::WiimoteButton::Up, Button::Up }, { Present::WiimoteButton::Down, Button::Down },
        { Present::WiimoteButton::Left, Button::Left }, { Present::WiimoteButton::Right, Button::Right },
        { Present::WiimoteButton::StickL, Button::StickL }, { Present::WiimoteButton::StickR, Button::StickR },
        { Present::WiimoteButton::One, Button::One }, { Present::WiimoteButton::Two, Button::Two },
    };
    uint32_t buttons = 0;
    for (auto& row : rows) {
        if (unified & row.wiimote)
            buttons |= row.button;
    }
    return buttons;
}

// A raw stick with a round dead zone: nothing inside it, and the rest stretched to fill 0 to 1 so
// the stick leaves the zone without a jump.
inline Stick stickWithDeadZone(float x, float y, float zone = kPadDeadZone)
{
    float length = std::sqrt(x * x + y * y);
    if (length <= zone || length == 0)
        return { };
    float clipped = length > 1 ? 1 : length;
    float scale = (clipped - zone) / (1 - zone) / length;
    return { x * scale, y * scale };
}

// The controller a channel's info is, as a slot sees it: a remote with or without a Nunchuk is a
// remote, a Pro Controller is one, and a Classic Controller or nothing known yet is no slot.
inline Controller controllerOf(const Present::WiimoteInfo& info)
{
    if (info.link == Present::WiimoteLink::Gone)
        return Controller::None;
    switch (info.kind) {
    case Present::WiimoteKind::Remote:
    case Present::WiimoteKind::Nunchuk:
        return Controller::Remote;
    case Present::WiimoteKind::Pro:
        return Controller::Pro;
    default:
        return Controller::None;
    }
}

// Release events for every bit of buttons, lowest first.
inline void releaseAll(int slot, Controller controller, uint32_t buttons, std::vector<InputEvent>& out, double ms = 0)
{
    for (int bit = 0; bit < 32; ++bit) {
        uint32_t mask = 1u << bit;
        if (!(buttons & mask))
            continue;
        InputEvent event;
        event.kind = InputEvent::Kind::Release;
        event.slot = slot;
        event.controller = controller;
        event.button = mask;
        event.ms = ms;
        out.push_back(event);
    }
}

// A controller's buttons as the app gets them, from before and what's held now. A button that went
// down while the keyboard was up goes in kept, the keyboard's, and stays out until it lifts.
inline uint32_t keepFromKeyboard(bool keyboardUp, uint32_t before, uint32_t held, uint32_t& kept)
{
    if (keyboardUp)
        kept |= held & ~before;
    kept &= held;
    return held & ~kept;
}

inline void pressAndRelease(int slot, Controller controller, uint32_t before, uint32_t after, std::vector<InputEvent>& out)
{
    releaseAll(slot, controller, before & ~after, out);
    for (int bit = 0; bit < 32; ++bit) {
        uint32_t mask = 1u << bit;
        if (!(after & ~before & mask))
            continue;
        InputEvent event;
        event.kind = InputEvent::Kind::Press;
        event.slot = slot;
        event.controller = controller;
        event.button = mask;
        out.push_back(event);
    }
}

inline void connectEvent(InputEvent::Kind kind, int slot, Controller controller, std::vector<InputEvent>& out, double ms = 0)
{
    InputEvent event;
    event.kind = kind;
    event.slot = slot;
    event.controller = controller;
    event.ms = ms;
    out.push_back(event);
}

template <class Remotes>
class RemoteSlots {
public:
    explicit RemoteSlots(Remotes& remotes)
        : m_remotes(remotes)
    {
    }

    // Whether the system keyboard is up, for the updates after.
    void setKeyboardUp(bool up) { m_keyboardUp = up; }

    // Once a frame: every channel's slot in slots[0..3] brought up to date, with the events that
    // took, onto the end of out.
    void update(std::array<ControllerState, kInputSlots>& slots, std::vector<InputEvent>& out)
    {
        // The reader keeps its own event queue for the page bindings, and nothing here reads it, so
        // it's emptied to keep it from filling.
        m_scratch.clear();
        m_remotes.take(m_scratch);
        for (int channel = 0; channel < kRemoteSlots; ++channel)
            updateSlot(channel, slots[channel], out);
    }

private:
    void updateSlot(int channel, ControllerState& state, std::vector<InputEvent>& out)
    {
        Present::WiimoteInfo info = m_remotes.info(channel);
        Controller now = controllerOf(info);
        if (state.kind != Controller::None && now != state.kind) {
            releaseAll(channel, state.kind, state.buttons, out);
            connectEvent(InputEvent::Kind::Disconnect, channel, state.kind, out);
            state = { };
        }
        if (now == Controller::None)
            return;
        if (state.kind == Controller::None) {
            state.kind = now;
            connectEvent(InputEvent::Kind::Connect, channel, now, out);
        }
        state.reconnecting = info.link == Present::WiimoteLink::Away;
        state.battery = info.battery;
        state.charging = info.charging;

        uint32_t buttons = state.reconnecting ? 0 : buttonsFromWiimote(m_remotes.buttons(channel));
        buttons = keepFromKeyboard(m_keyboardUp, state.buttons, buttons, m_keyboardButtons[channel]);
        pressAndRelease(channel, now, state.buttons, buttons, out);
        state.buttons = buttons;

        if (now == Controller::Pro && !state.reconnecting) {
            Present::WiimoteAnalog analog = m_remotes.analog(channel);
            state.left = { analog.leftX, analog.leftY };
            state.right = { analog.rightX, analog.rightY };
        } else {
            state.left = { };
            state.right = { };
        }
        if (now == Controller::Remote && !state.reconnecting) {
            Present::WiimotePointerState pointer = m_remotes.pointerState(channel);
            state.pointer = { pointer.shown, pointer.x, pointer.y };
        } else
            state.pointer = { };
    }

    Remotes& m_remotes;
    bool m_keyboardUp { false };
    // Per channel, the buttons that went down while the keyboard was up.
    std::array<uint32_t, kRemoteSlots> m_keyboardButtons { };
    std::vector<Present::WiimoteEvent> m_scratch;
};

// One of VPADRead's samples as the model takes it: valid is false while the GamePad is gone.
struct PadSample {
    bool valid { false };
    // VPADStatus::hold's bits.
    uint32_t hold { 0 };
    float leftX { 0 };
    float leftY { 0 };
    float rightX { 0 };
    float rightY { 0 };
};

// GamePadEvent as the model takes it, with its time in milliseconds on the clock update() is given.
struct PadEvent {
    enum class Kind : uint8_t {
        Press,
        Release,
        TouchDown,
        TouchMove,
        TouchUp,
    };
    Kind kind { Kind::Press };
    // One of VPADStatus::hold's bits, for Press and Release.
    uint32_t button { 0 };
    int x { 0 };
    int y { 0 };
    double ms { 0 };
    float speedX { 0 };
    float speedY { 0 };
};

class PadSlot {
public:
    explicit PadSlot(const Present::GestureSettings& settings = { })
        : m_gestures(settings)
    {
    }

    // Whether the system keyboard is up, for the updates after. Its presses and releases are
    // already gone from the events, GamePadInput.h.
    void setKeyboardUp(bool up) { m_keyboardUp = up; }

    // Once a frame: the newest sample, every event since the last frame in order, and the time in
    // ms. Brings state up to date and puts the events onto the end of out, each stamped no earlier
    // than the one before it.
    void update(const PadSample& sample, const std::vector<PadEvent>& events, double now, ControllerState& state,
        std::vector<InputEvent>& out)
    {
        if (!sample.valid) {
            if (state.kind == Controller::None)
                return;
            if (!state.reconnecting)
                away(state, now, out);
            else if (now - m_goneSince >= kPadAwayGraceMs)
                leave(state, now, out);
            return;
        }
        size_t first = out.size();
        if (state.kind == Controller::None) {
            state.kind = Controller::GamePad;
            double ms = events.empty() ? now : std::min(now, events.front().ms);
            connectEvent(InputEvent::Kind::Connect, kGamePadSlot, Controller::GamePad, out, ms);
        }
        state.reconnecting = false;
        for (auto& event : events)
            handle(event, state, out);
        m_gesturesOut.clear();
        m_gestures.step(now, m_gesturesOut);
        gesturesToEvents(out);
        for (size_t i = first + 1; i < out.size(); ++i)
            out[i].ms = std::max(out[i].ms, out[i - 1].ms);
        state.buttons = keepFromKeyboard(m_keyboardUp, state.buttons, buttonsFromVpad(sample.hold), m_keyboardButtons);
        state.left = stickWithDeadZone(sample.leftX, sample.leftY);
        state.right = stickWithDeadZone(sample.rightX, sample.rightY);
    }

private:
    void handle(const PadEvent& event, ControllerState& state, std::vector<InputEvent>& out)
    {
        InputEvent made;
        made.slot = kGamePadSlot;
        made.controller = Controller::GamePad;
        made.x = event.x;
        made.y = event.y;
        made.ms = event.ms;
        m_gesturesOut.clear();
        switch (event.kind) {
        case PadEvent::Kind::Press:
        case PadEvent::Kind::Release:
            // HOME and the sync button have no bit here.
            made.button = buttonsFromVpad(event.button);
            if (!made.button)
                return;
            made.kind = event.kind == PadEvent::Kind::Press ? InputEvent::Kind::Press : InputEvent::Kind::Release;
            out.push_back(made);
            return;
        case PadEvent::Kind::TouchDown:
            made.kind = InputEvent::Kind::TouchDown;
            state.touch = { true, event.x, event.y };
            m_gestures.down(event.x, event.y, event.ms, false, m_gesturesOut);
            break;
        case PadEvent::Kind::TouchMove:
            made.kind = InputEvent::Kind::TouchMove;
            state.touch = { true, event.x, event.y };
            m_gestures.move(event.x, event.y, event.ms, m_gesturesOut);
            break;
        case PadEvent::Kind::TouchUp:
            made.kind = InputEvent::Kind::TouchUp;
            made.dx = event.speedX;
            made.dy = event.speedY;
            state.touch = { false, event.x, event.y };
            m_gestures.up(event.ms, event.speedX, event.speedY, m_gesturesOut);
            break;
        }
        out.push_back(made);
        gesturesToEvents(out);
    }

    // The GamePad's samples stopped: a button held is let go, a finger down is lifted and a drag
    // ends with no glide, and the slot is kept, reconnecting, for kPadAwayGraceMs.
    void away(ControllerState& state, double now, std::vector<InputEvent>& out)
    {
        releaseAll(kGamePadSlot, Controller::GamePad, state.buttons, out, now);
        if (state.touch.down) {
            InputEvent up;
            up.kind = InputEvent::Kind::TouchUp;
            up.slot = kGamePadSlot;
            up.controller = Controller::GamePad;
            up.x = state.touch.x;
            up.y = state.touch.y;
            up.ms = now;
            out.push_back(up);
        }
        m_gesturesOut.clear();
        m_gestures.cancel(now, m_gesturesOut);
        gesturesToEvents(out);
        state.reconnecting = true;
        state.buttons = 0;
        state.touch.down = false;
        state.left = { };
        state.right = { };
        m_goneSince = now;
    }

    // The grace ran out: the slot goes.
    void leave(ControllerState& state, double now, std::vector<InputEvent>& out)
    {
        connectEvent(InputEvent::Kind::Disconnect, kGamePadSlot, Controller::GamePad, out, now);
        state = { };
    }

    void gesturesToEvents(std::vector<InputEvent>& out)
    {
        using Gesture = Present::PageGesture;
        for (auto& gesture : m_gesturesOut) {
            InputEvent event;
            event.slot = kGamePadSlot;
            event.controller = Controller::GamePad;
            event.x = static_cast<int>(std::lround(gesture.x));
            event.y = static_cast<int>(std::lround(gesture.y));
            event.ms = gesture.time;
            switch (gesture.kind) {
            case Gesture::Kind::Tap:
                // A lift after a long press already had its LongPress.
                if (gesture.held)
                    continue;
                event.kind = InputEvent::Kind::Tap;
                event.second = gesture.second;
                break;
            case Gesture::Kind::LongPress:
                event.kind = InputEvent::Kind::LongPress;
                break;
            case Gesture::Kind::Scroll:
                event.kind = InputEvent::Kind::Drag;
                event.dx = static_cast<float>(gesture.dx);
                event.dy = static_cast<float>(gesture.dy);
                switch (gesture.phase) {
                case Gesture::Phase::Began:
                    event.phase = InputEvent::Phase::Began;
                    break;
                case Gesture::Phase::Changed:
                    event.phase = InputEvent::Phase::Changed;
                    break;
                case Gesture::Phase::Ended:
                    event.phase = InputEvent::Phase::Ended;
                    break;
                case Gesture::Phase::Momentum:
                    event.phase = InputEvent::Phase::Glide;
                    break;
                case Gesture::Phase::MomentumEnded:
                    event.phase = InputEvent::Phase::GlideEnded;
                    break;
                }
                break;
            default:
                // The raw pointer kinds, which only come with GAMEPAD_DRAG_SCROLL=0.
                continue;
            }
            out.push_back(event);
        }
        m_gesturesOut.clear();
    }

    Present::GestureLayer m_gestures;
    bool m_keyboardUp { false };
    uint32_t m_keyboardButtons { 0 };
    // When the samples stopped, while state.reconnecting.
    double m_goneSince { 0 };
    std::vector<Present::PageGesture> m_gesturesOut;
};

// Both, with the states and the events of the last update.
template <class Remotes>
class Model {
public:
    explicit Model(const Present::GestureSettings& settings = { })
        : m_pad(settings)
    {
    }

    // The remotes to read, or nullptr for none: their slots stay empty. Between updates.
    void setRemotes(Remotes* remotes)
    {
        m_remoteSlots = remotes ? std::make_unique<RemoteSlots<Remotes>>(*remotes) : nullptr;
    }

    // Whether the system keyboard is up. While it is, a button that goes down is the keyboard's
    // until it lifts: no event for it and no hold in the controller's state.
    void setKeyboardUp(bool up)
    {
        m_keyboardUp = up;
        m_pad.setKeyboardUp(up);
    }

    void update(const PadSample& sample, const std::vector<PadEvent>& padEvents, double now)
    {
        m_events.clear();
        if (m_remoteSlots) {
            m_remoteSlots->setKeyboardUp(m_keyboardUp);
            m_remoteSlots->update(m_slots, m_events);
        }
        // The remotes' buttons are polled once a frame, so their events have the frame's time.
        for (auto& event : m_events)
            event.ms = now;
        m_pad.update(sample, padEvents, now, m_slots[kGamePadSlot], m_events);
        // Oldest first. Each controller's events are in order already; at the same time the
        // GamePad's go first.
        std::stable_sort(m_events.begin(), m_events.end(), [](const InputEvent& a, const InputEvent& b) {
            if (a.ms != b.ms)
                return a.ms < b.ms;
            return a.slot == kGamePadSlot && b.slot != kGamePadSlot;
        });
    }

    const std::vector<InputEvent>& events() const { return m_events; }
    const ControllerState& controller(int slot) const
    {
        static const ControllerState none;
        return slot >= 0 && slot < kInputSlots ? m_slots[slot] : none;
    }

private:
    bool m_keyboardUp { false };
    std::unique_ptr<RemoteSlots<Remotes>> m_remoteSlots;
    PadSlot m_pad;
    std::array<ControllerState, kInputSlots> m_slots;
    std::vector<InputEvent> m_events;
};

} // namespace Biscotti::InputModel
