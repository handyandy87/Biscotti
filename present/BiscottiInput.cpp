#include "BiscottiInput.h"

#include "BiscottiInputModel.h"
#include "BiscottiLog.h"
#include "BiscottiScreen.h"
#include "GamePadInput.h"
#include "Screen.h"
#include "WiimoteInput.h"

#include <coreinit/time.h>
#include <vpad/input.h>

namespace Biscotti {

static_assert(InputModel::Vpad::A == VPAD_BUTTON_A && InputModel::Vpad::B == VPAD_BUTTON_B
        && InputModel::Vpad::X == VPAD_BUTTON_X && InputModel::Vpad::Y == VPAD_BUTTON_Y,
    "face buttons");
static_assert(InputModel::Vpad::Left == VPAD_BUTTON_LEFT && InputModel::Vpad::Right == VPAD_BUTTON_RIGHT
        && InputModel::Vpad::Up == VPAD_BUTTON_UP && InputModel::Vpad::Down == VPAD_BUTTON_DOWN,
    "pad");
static_assert(InputModel::Vpad::ZL == VPAD_BUTTON_ZL && InputModel::Vpad::ZR == VPAD_BUTTON_ZR
        && InputModel::Vpad::L == VPAD_BUTTON_L && InputModel::Vpad::R == VPAD_BUTTON_R,
    "shoulders");
static_assert(InputModel::Vpad::Plus == VPAD_BUTTON_PLUS && InputModel::Vpad::Minus == VPAD_BUTTON_MINUS
        && InputModel::Vpad::StickL == VPAD_BUTTON_STICK_L && InputModel::Vpad::StickR == VPAD_BUTTON_STICK_R,
    "plus, minus, stick clicks");

struct Input::State {
    explicit State(Screen& biscotti)
        : screen(biscotti.present())
        , pad(&screen)
        , model(Present::GestureSettings::fromEnvironment())
    {
    }

    Present::Screen& screen;
    Present::GamePadInput pad;
    Present::WiimoteInput remotes;
    InputModel::Model<Present::WiimoteInput> model;
    bool remotesOn { false };
    bool keyboardWasShown { false };
    std::vector<Present::GamePadEvent> padEvents;
    std::vector<InputModel::PadEvent> padEventsMade;
    double ticksPerMs { OSTimerClockSpeed / 1000.0 };
};

Input::Input(Screen& screen)
    : m_state(std::make_unique<State>(screen))
{
}

Input::~Input()
{
    if (m_state->remotesOn) {
        m_state->screen.setKeyboardRemotes(nullptr);
        m_state->remotes.stop();
    }
}

bool Input::start()
{
    State& state = *m_state;
    // The GamePad's sensor bar is a VPAD call, so VPAD comes up before the remotes.
    VPADInit();
    state.pad.useSwitches();
    state.remotes.setLogSink([](const char* line) { Log::info("%s", line); });
    state.remotesOn = state.remotes.start();
    if (!state.remotesOn) {
        Log::info("Input: the remotes didn't start, the GamePad is all there is");
        return false;
    }
    state.model.setRemotes(&state.remotes);
    state.screen.setKeyboardRemotes([&state](int channel, KPADStatus& status) { return state.remotes.keyboardStatus(channel, status); });
    return true;
}

bool Input::remotesRunning() const
{
    return m_state->remotesOn;
}

void Input::update()
{
    State& state = *m_state;
    state.pad.poll();

    // The pointers don't drive anything while the keyboard is up.
    bool shown = state.screen.keyboardShown();
    if (state.remotesOn && shown != state.keyboardWasShown)
        state.remotes.setBlocked(shown);
    state.keyboardWasShown = shown;
    state.model.setKeyboardUp(shown);

    state.padEvents.clear();
    state.pad.take(state.padEvents);
    state.padEventsMade.clear();
    for (auto& event : state.padEvents) {
        InputModel::PadEvent made;
        made.button = event.button;
        made.x = event.x;
        made.y = event.y;
        made.ms = event.time / state.ticksPerMs;
        made.speedX = event.speedX;
        made.speedY = event.speedY;
        switch (event.kind) {
        case Present::GamePadEvent::Kind::Press:
            made.kind = InputModel::PadEvent::Kind::Press;
            break;
        case Present::GamePadEvent::Kind::Release:
            made.kind = InputModel::PadEvent::Kind::Release;
            break;
        case Present::GamePadEvent::Kind::TouchDown:
            made.kind = InputModel::PadEvent::Kind::TouchDown;
            break;
        case Present::GamePadEvent::Kind::TouchMove:
            made.kind = InputModel::PadEvent::Kind::TouchMove;
            break;
        case Present::GamePadEvent::Kind::TouchUp:
            made.kind = InputModel::PadEvent::Kind::TouchUp;
            break;
        case Present::GamePadEvent::Kind::Repeat:
            // Nothing asks for repeats here, and an app that wants one counts frames.
            continue;
        }
        state.padEventsMade.push_back(made);
    }

    InputModel::PadSample sample;
    VPADStatus status;
    if (state.pad.status(status)) {
        sample.valid = true;
        sample.hold = status.hold;
        sample.leftX = status.leftStick.x;
        sample.leftY = status.leftStick.y;
        sample.rightX = status.rightStick.x;
        sample.rightY = status.rightStick.y;
    }
    state.model.update(sample, state.padEventsMade, OSGetSystemTime() / state.ticksPerMs);
}

const std::vector<InputEvent>& Input::events() const
{
    return m_state->model.events();
}

const ControllerState& Input::controller(int slot) const
{
    return m_state->model.controller(slot);
}

bool Input::rumble(int slot, Rumble kind)
{
    State& state = *m_state;
    if (!state.remotesOn || slot < 0 || slot >= kRemoteSlots || state.model.controller(slot).kind != Controller::Remote)
        return false;
    return state.remotes.rumble(slot, kind == Rumble::Error ? Present::WiimoteRumbleKind::Error : Present::WiimoteRumbleKind::Select);
}

bool Input::rumble(int slot, int onMs, int offMs, int count)
{
    State& state = *m_state;
    if (!state.remotesOn || slot < 0 || slot >= kRemoteSlots || state.model.controller(slot).kind != Controller::Remote)
        return false;
    Present::WiimotePulse pulse;
    pulse.on = onMs > 0 ? static_cast<int64_t>(onMs) * 1000 : 0;
    pulse.off = offMs > 0 ? static_cast<int64_t>(offMs) * 1000 : 0;
    pulse.count = static_cast<uint8_t>(count < 0 ? 0 : count > 255 ? 255 : count);
    return state.remotes.rumble(slot, Present::WiimoteRumbleKind::Select, pulse);
}

void Input::showKeyboard(const KeyboardRequest& request)
{
    m_state->screen.showKeyboard(request.text, request.hint, request.maxLength, request.password, request.tv);
}

void Input::cancelKeyboard()
{
    m_state->screen.hideKeyboard("app");
}

bool Input::keyboardShown() const
{
    return m_state->screen.keyboardShown();
}

Input::KeyboardAnswer Input::keyboardAnswer(std::string& text)
{
    switch (m_state->screen.keyboardAnswer(text)) {
    case Present::Screen::KeyboardAnswer::Ok:
        return KeyboardAnswer::Ok;
    case Present::Screen::KeyboardAnswer::Cancel:
        return KeyboardAnswer::Cancel;
    case Present::Screen::KeyboardAnswer::None:
        break;
    }
    return KeyboardAnswer::None;
}

} // namespace Biscotti
