// BiscottiInputModel.h on the Mac: the button and stick mapping, the GamePad's presses, touches and
// gestures, and the remote slots through hot-plug sequences, first against a stand-in source and
// then against the real WiimoteReader over a fake KPAD. make biscotti-input-test runs it.

#include "CallbackSlot.h"
#include "BiscottiInputModel.h"
#include "WiimoteReader.h"

#include <atomic>
#include <chrono>
#include <cstdio>
#include <functional>
#include <string>
#include <thread>
#include <vector>

using namespace Biscotti;
using namespace Biscotti::InputModel;
using Kind = InputEvent::Kind;

static int failures = 0;

#define CHECK(condition)                                                          \
    do {                                                                          \
        if (!(condition)) {                                                       \
            std::printf("%s:%d: failed: %s\n", __FILE__, __LINE__, #condition);   \
            ++failures;                                                           \
        }                                                                         \
    } while (0)

static int count(const std::vector<InputEvent>& events, Kind kind, int slot = -1)
{
    int n = 0;
    for (auto& event : events) {
        if (event.kind == kind && (slot < 0 || event.slot == slot))
            ++n;
    }
    return n;
}

static const InputEvent* first(const std::vector<InputEvent>& events, Kind kind)
{
    for (auto& event : events) {
        if (event.kind == kind)
            return &event;
    }
    return nullptr;
}

// A remote source whose answers a test sets.
struct FakeRemotes {
    struct Channel {
        Present::WiimoteInfo info;
        uint32_t buttons { 0 };
        Present::WiimoteAnalog analog;
        Present::WiimotePointerState pointer;
    };
    Channel channels[4];
    int takes { 0 };

    void take(std::vector<Present::WiimoteEvent>&) { ++takes; }
    Present::WiimoteInfo info(int channel) { return channels[channel].info; }
    uint32_t buttons(int channel) { return channels[channel].buttons; }
    Present::WiimoteAnalog analog(int channel) { return channels[channel].analog; }
    Present::WiimotePointerState pointer(int) { return { }; }
    Present::WiimotePointerState pointerState(int channel) { return channels[channel].pointer; }

    void plug(int channel, Present::WiimoteKind kind, int8_t battery = 3)
    {
        Channel& c = channels[channel];
        c.info = { };
        c.info.link = Present::WiimoteLink::Connected;
        c.info.connected = true;
        c.info.kind = kind;
        c.info.battery = battery;
    }
    void unplug(int channel) { channels[channel] = { }; }
};

static void testNames()
{
    CHECK(std::string(controllerName(Controller::GamePad)) == "gamepad");
    CHECK(std::string(controllerName(Controller::Remote)) == "remote");
    CHECK(std::string(controllerName(Controller::Pro)) == "pro");
    CHECK(std::string(controllerName(Controller::None)) == "none");
    CHECK(std::string(buttonName(Button::A)) == "A");
    CHECK(std::string(buttonName(Button::Two)) == "Two");
    CHECK(std::string(buttonName(Button::A | Button::B)) == "?");
}

static void testMapping()
{
    // Every button is one bit, and each is named.
    uint32_t seen = 0;
    for (int bit = 0; bit < 18; ++bit) {
        uint32_t mask = 1u << bit;
        CHECK(std::string(buttonName(mask)) != "?");
        seen |= mask;
    }
    CHECK(seen == (Button::Two << 1) - 1);

    // The GamePad: every VPAD bit that has a button, and the ones that don't (HOME, sync, TV) don't.
    CHECK(buttonsFromVpad(Vpad::A | Vpad::B) == (Button::A | Button::B));
    CHECK(buttonsFromVpad(Vpad::X | Vpad::Y | Vpad::L | Vpad::R | Vpad::ZL | Vpad::ZR)
        == (Button::X | Button::Y | Button::L | Button::R | Button::ZL | Button::ZR));
    CHECK(buttonsFromVpad(Vpad::Up | Vpad::Down | Vpad::Left | Vpad::Right)
        == (Button::Up | Button::Down | Button::Left | Button::Right));
    CHECK(buttonsFromVpad(Vpad::Plus | Vpad::Minus | Vpad::StickL | Vpad::StickR)
        == (Button::Plus | Button::Minus | Button::StickL | Button::StickR));
    CHECK(buttonsFromVpad(0x0002 | 0x0001 | 0x00010000) == 0);
    CHECK(buttonsFromVpad(0) == 0);

    // The remotes: same bits, One and Two, and no HOME, Nunchuk or stick direction.
    using namespace Present;
    CHECK(buttonsFromWiimote(WiimoteButton::A | WiimoteButton::One | WiimoteButton::Two)
        == (Button::A | Button::One | Button::Two));
    CHECK(buttonsFromWiimote(WiimoteButton::DPad) == (Button::Up | Button::Down | Button::Left | Button::Right));
    CHECK(buttonsFromWiimote(WiimoteButton::Plus | WiimoteButton::Minus | WiimoteButton::StickL | WiimoteButton::StickR)
        == (Button::Plus | Button::Minus | Button::StickL | Button::StickR));
    CHECK(buttonsFromWiimote(WiimoteButton::Home | WiimoteButton::Z | WiimoteButton::C | WiimoteButton::StickDirections) == 0);
    CHECK(buttonsFromWiimote(WiimoteButton::X | WiimoteButton::Y | WiimoteButton::ZL | WiimoteButton::ZR | WiimoteButton::L
        | WiimoteButton::R) == (Button::X | Button::Y | Button::ZL | Button::ZR | Button::L | Button::R));
}

static void testStickDeadZone()
{
    CHECK(stickWithDeadZone(0, 0).x == 0);
    CHECK(stickWithDeadZone(0.1f, 0.1f).x == 0 && stickWithDeadZone(0.1f, 0.1f).y == 0);
    Stick edge = stickWithDeadZone(0.151f, 0);
    CHECK(edge.x > 0 && edge.x < 0.01f);
    Stick full = stickWithDeadZone(1, 0);
    CHECK(std::fabs(full.x - 1) < 1e-5f && full.y == 0);
    // A corner past the unit circle is clipped to length 1, in the stick's direction.
    Stick corner = stickWithDeadZone(1, 1);
    CHECK(std::fabs(std::sqrt(corner.x * corner.x + corner.y * corner.y) - 1) < 1e-4f);
    CHECK(std::fabs(corner.x - corner.y) < 1e-5f);
    Stick negative = stickWithDeadZone(-0.575f, 0);
    CHECK(std::fabs(negative.x + 0.5f) < 1e-4f);
}

// A frame's worth of input to PadSlot.
struct PadRig {
    PadSlot pad;
    ControllerState state;
    std::vector<InputEvent> out;
    double now { 1000 };

    void frame(const PadSample& sample, const std::vector<PadEvent>& events = { }, double advance = 16)
    {
        now += advance;
        out.clear();
        pad.update(sample, events, now, state, out);
    }
    static PadSample sample(uint32_t hold = 0)
    {
        PadSample s;
        s.valid = true;
        s.hold = hold;
        return s;
    }
    static PadEvent touch(PadEvent::Kind kind, int x, int y, double ms)
    {
        PadEvent e;
        e.kind = kind;
        e.x = x;
        e.y = y;
        e.ms = ms;
        return e;
    }
};

static void testPadButtons()
{
    PadRig rig;
    // Nothing before the GamePad is read.
    rig.frame({ });
    CHECK(rig.out.empty() && !rig.state.connected());

    rig.frame(PadRig::sample());
    CHECK(rig.out.size() == 1 && rig.out[0].kind == Kind::Connect);
    CHECK(rig.out[0].slot == kGamePadSlot && rig.out[0].controller == Controller::GamePad);
    CHECK(rig.state.kind == Controller::GamePad);
    rig.frame(PadRig::sample());
    CHECK(rig.out.empty());

    // A and HOME in one frame: A comes through, HOME has no button. A press and a release inside one
    // frame both arrive, in order, though the held state at the end of the frame is empty.
    PadEvent a { PadEvent::Kind::Press, Vpad::A };
    PadEvent home { PadEvent::Kind::Press, 0x0002 };
    PadEvent aUp { PadEvent::Kind::Release, Vpad::A };
    rig.frame(PadRig::sample(), { a, home, aUp });
    CHECK(rig.out.size() == 2);
    CHECK(rig.out[0].kind == Kind::Press && rig.out[0].button == Button::A);
    CHECK(rig.out[1].kind == Kind::Release && rig.out[1].button == Button::A);
    CHECK(rig.state.buttons == 0);

    PadSample held = PadRig::sample(Vpad::B | Vpad::StickL);
    held.leftX = 1;
    held.rightY = -0.5f;
    rig.frame(held, { PadEvent { PadEvent::Kind::Press, Vpad::B } });
    CHECK(rig.state.held(Button::B | Button::StickL));
    CHECK(rig.state.left.x > 0.99f && rig.state.left.y == 0);
    CHECK(rig.state.right.y < -0.4f);
}

static void testPadGestures()
{
    using K = PadEvent::Kind;
    // A tap: down and up inside the slop.
    PadRig tap;
    tap.frame(PadRig::sample());
    double t = tap.now;
    tap.frame(PadRig::sample(), { PadRig::touch(K::TouchDown, 100, 200, t), PadRig::touch(K::TouchUp, 102, 201, t + 60) });
    CHECK(count(tap.out, Kind::TouchDown) == 1 && count(tap.out, Kind::TouchUp) == 1);
    const InputEvent* made = first(tap.out, Kind::Tap);
    CHECK(made && made->x == 100 && made->y == 200 && !made->second);
    CHECK(!tap.state.touch.down);

    // A second tap close behind it, on the same spot, is the second of a double tap.
    t = tap.now;
    tap.frame(PadRig::sample(), { PadRig::touch(K::TouchDown, 101, 200, t), PadRig::touch(K::TouchUp, 101, 200, t + 50) });
    made = first(tap.out, Kind::Tap);
    CHECK(made && made->second);

    // A long press: held still, the event comes with the finger down, and the lift makes no tap.
    PadRig held;
    held.frame(PadRig::sample());
    t = held.now;
    held.frame(PadRig::sample(), { PadRig::touch(K::TouchDown, 300, 300, t) }, 16);
    CHECK(count(held.out, Kind::LongPress) == 0);
    CHECK(held.state.touch.down && held.state.touch.x == 300);
    held.frame(PadRig::sample(), { }, 600);
    made = first(held.out, Kind::LongPress);
    CHECK(made && made->x == 300 && made->y == 300);
    held.frame(PadRig::sample(), { PadRig::touch(K::TouchUp, 300, 300, held.now) });
    CHECK(count(held.out, Kind::Tap) == 0 && count(held.out, Kind::TouchUp) == 1);

    // A drag: past the slop it scrolls with the finger, then glides when it lifts fast.
    PadRig drag;
    drag.frame(PadRig::sample());
    t = drag.now;
    drag.frame(PadRig::sample(), { PadRig::touch(K::TouchDown, 400, 300, t), PadRig::touch(K::TouchMove, 400, 320, t + 8),
        PadRig::touch(K::TouchMove, 400, 340, t + 16) });
    CHECK(count(drag.out, Kind::Tap) == 0);
    int dragEvents = count(drag.out, Kind::Drag);
    CHECK(dragEvents >= 1);
    made = first(drag.out, Kind::Drag);
    CHECK(made && made->phase == InputEvent::Phase::Began);
    float total = 0;
    for (auto& event : drag.out) {
        if (event.kind == Kind::Drag)
            total += event.dy;
    }
    // The content follows the finger: a finger moving down moves it up.
    CHECK(total < 0);

    t = drag.now;
    PadEvent up = PadRig::touch(K::TouchUp, 400, 340, t + 8);
    up.speedY = 30;
    drag.frame(PadRig::sample(), { up });
    bool ended = false;
    for (auto& event : drag.out) {
        if (event.kind == Kind::Drag && event.phase == InputEvent::Phase::Ended)
            ended = true;
    }
    CHECK(ended);
    CHECK(count(drag.out, Kind::Tap) == 0);
    bool glided = false, glideEnded = false;
    for (int i = 0; i < 120 && !glideEnded; ++i) {
        drag.frame(PadRig::sample());
        for (auto& event : drag.out) {
            if (event.kind == Kind::Drag && event.phase == InputEvent::Phase::Glide)
                glided = true;
            if (event.kind == Kind::Drag && event.phase == InputEvent::Phase::GlideEnded)
                glideEnded = true;
        }
    }
    CHECK(glided && glideEnded);
}

static void testPadGone()
{
    using K = PadEvent::Kind;
    PadRig rig;
    rig.frame(PadRig::sample());
    double t = rig.now;
    rig.frame(PadRig::sample(Vpad::A | Vpad::Up), { PadEvent { K::Press, Vpad::A }, PadEvent { K::Press, Vpad::Up },
        PadRig::touch(K::TouchDown, 50, 60, t) });
    CHECK(rig.state.connected() && rig.state.touch.down);
    // The GamePad goes with a button and a finger down: both let go at once, and the slot is kept.
    rig.frame({ });
    CHECK(count(rig.out, Kind::Release) == 2);
    CHECK(count(rig.out, Kind::TouchUp) == 1);
    CHECK(count(rig.out, Kind::Disconnect) == 0);
    CHECK(rig.state.connected() && rig.state.reconnecting);
    CHECK(rig.state.buttons == 0 && !rig.state.touch.down);
    // Nothing more inside the grace, and the Disconnect once it runs out.
    double gone = rig.now;
    int disconnects = 0;
    while (rig.now - gone < kPadAwayGraceMs - 16) {
        rig.frame({ });
        CHECK(rig.out.empty());
    }
    CHECK(rig.state.connected());
    while (rig.now - gone < kPadAwayGraceMs + 100) {
        rig.frame({ });
        disconnects += count(rig.out, Kind::Disconnect);
    }
    CHECK(disconnects == 1);
    CHECK(!rig.state.connected() && !rig.state.reconnecting);
}

// Back inside the grace: no Connect, and no tap from the finger that was down when it went.
static void testPadAwayBack()
{
    using K = PadEvent::Kind;
    PadRig rig;
    rig.frame(PadRig::sample());
    rig.frame(PadRig::sample(Vpad::A), { PadEvent { K::Press, Vpad::A }, PadRig::touch(K::TouchDown, 50, 60, rig.now) });
    rig.frame({ });
    rig.frame({ }, { }, 2000);
    CHECK(rig.out.empty() && rig.state.reconnecting);
    rig.frame(PadRig::sample());
    CHECK(rig.out.empty());
    CHECK(rig.state.connected() && !rig.state.reconnecting && !rig.state.touch.down);
    rig.frame(PadRig::sample(), { }, 1000);
    CHECK(count(rig.out, Kind::Tap) == 0 && count(rig.out, Kind::LongPress) == 0);
    // A new touch works as before.
    double t = rig.now;
    rig.frame(PadRig::sample(), { PadRig::touch(K::TouchDown, 80, 90, t), PadRig::touch(K::TouchUp, 80, 90, t + 50) });
    CHECK(count(rig.out, Kind::Tap) == 1);
}

// Gone past the grace: one Disconnect, then a Connect when it answers again.
static void testPadAwayLong()
{
    PadRig rig;
    rig.frame(PadRig::sample());
    std::vector<InputEvent> seen;
    for (int i = 0; i < 6000 / 16; ++i) {
        rig.frame({ });
        seen.insert(seen.end(), rig.out.begin(), rig.out.end());
    }
    CHECK(count(seen, Kind::Disconnect) == 1 && seen.size() == 1);
    CHECK(!rig.state.connected());
    rig.frame(PadRig::sample());
    CHECK(rig.out.size() == 1 && rig.out[0].kind == Kind::Connect);
    CHECK(rig.state.connected() && !rig.state.reconnecting);
}

struct RemoteRig {
    FakeRemotes remotes;
    RemoteSlots<FakeRemotes> slots { remotes };
    std::array<ControllerState, kInputSlots> states;
    std::vector<InputEvent> out;

    void frame()
    {
        out.clear();
        slots.update(states, out);
    }
};

static void testRemoteSlots()
{
    RemoteRig rig;
    rig.frame();
    CHECK(rig.out.empty());
    CHECK(rig.remotes.takes == 1);

    // A remote in slot 2 and a Pro Controller in slot 0, in one frame, slot order.
    rig.remotes.plug(2, Present::WiimoteKind::Remote, 2);
    rig.remotes.plug(0, Present::WiimoteKind::Pro, 4);
    rig.frame();
    CHECK(rig.out.size() == 2);
    CHECK(rig.out[0].kind == Kind::Connect && rig.out[0].slot == 0 && rig.out[0].controller == Controller::Pro);
    CHECK(rig.out[1].kind == Kind::Connect && rig.out[1].slot == 2 && rig.out[1].controller == Controller::Remote);
    CHECK(rig.states[0].kind == Controller::Pro && rig.states[2].kind == Controller::Remote);
    CHECK(rig.states[0].battery == 4 && rig.states[2].battery == 2);
    CHECK(rig.states[1].kind == Controller::None && rig.states[3].kind == Controller::None);
    rig.frame();
    CHECK(rig.out.empty());

    // Buttons and sticks: the Pro's sticks are the logic's, the remote has none, and the remote's
    // pointer is its own.
    using namespace Present;
    rig.remotes.channels[0].buttons = WiimoteButton::A | WiimoteButton::Home | WiimoteButton::LUp;
    rig.remotes.channels[0].analog.leftX = 0.5f;
    rig.remotes.channels[0].analog.rightY = -1;
    rig.remotes.channels[2].buttons = WiimoteButton::One | WiimoteButton::DPad;
    rig.remotes.channels[2].analog.leftX = 1;
    rig.remotes.channels[2].pointer = { true, 0.25f, 0.75f };
    rig.frame();
    CHECK(count(rig.out, Kind::Press, 0) == 1 && rig.out[0].button == Button::A);
    CHECK(count(rig.out, Kind::Press, 2) == 5);
    CHECK(rig.states[0].buttons == Button::A && rig.states[0].left.x == 0.5f && rig.states[0].right.y == -1);
    CHECK(rig.states[2].held(Button::One | Button::Up) && rig.states[2].left.x == 0);
    CHECK(rig.states[2].pointer.shown && rig.states[2].pointer.x == 0.25f && rig.states[2].pointer.y == 0.75f);
    CHECK(!rig.states[0].pointer.shown);

    // Release one, keep the others.
    rig.remotes.channels[2].buttons = WiimoteButton::One;
    rig.frame();
    CHECK(rig.out.size() == 4 && count(rig.out, Kind::Release, 2) == 4);

    // Slot 0 goes: its held button is let go before the Disconnect, and the slot is empty.
    rig.remotes.unplug(0);
    rig.frame();
    CHECK(rig.out.size() == 2);
    CHECK(rig.out[0].kind == Kind::Release && rig.out[0].slot == 0 && rig.out[0].button == Button::A);
    CHECK(rig.out[1].kind == Kind::Disconnect && rig.out[1].slot == 0 && rig.out[1].controller == Controller::Pro);
    CHECK(!rig.states[0].connected() && rig.states[0].buttons == 0 && rig.states[0].left.x == 0);
    CHECK(rig.states[2].connected());

    // The slot is free again: a remote takes it, and slot 2 hasn't moved.
    rig.remotes.plug(0, Present::WiimoteKind::Remote);
    rig.frame();
    CHECK(rig.out.size() == 1 && rig.out[0].slot == 0 && rig.out[0].controller == Controller::Remote);
    CHECK(rig.states[2].kind == Controller::Remote);
}

static void testRemoteKinds()
{
    using namespace Present;
    RemoteRig rig;
    // A Nunchuk makes a remote that reads like any other, with Z, C and the stick left out.
    rig.remotes.plug(0, WiimoteKind::Nunchuk);
    rig.remotes.channels[0].buttons = WiimoteButton::A | WiimoteButton::Z | WiimoteButton::C;
    rig.remotes.channels[0].analog.leftX = 1;
    rig.frame();
    CHECK(rig.out.size() == 2 && rig.out[0].controller == Controller::Remote);
    CHECK(rig.states[0].buttons == Button::A && rig.states[0].left.x == 0);

    // A Classic Controller takes no slot and makes no event.
    rig.remotes.plug(1, WiimoteKind::Classic);
    rig.remotes.channels[1].buttons = WiimoteButton::A;
    rig.frame();
    CHECK(rig.out.empty() && !rig.states[1].connected());
    // A kind not known yet doesn't either, until the probe says.
    rig.remotes.plug(3, WiimoteKind::None);
    rig.frame();
    CHECK(rig.out.empty() && !rig.states[3].connected());
    rig.remotes.channels[3].info.kind = WiimoteKind::Remote;
    rig.frame();
    CHECK(rig.out.size() == 1 && rig.out[0].kind == Kind::Connect && rig.out[0].slot == 3);

    // The Classic Controller comes out of channel 1 and a remote is there: that's a Connect, then
    // the A it holds.
    rig.remotes.channels[1].info.kind = WiimoteKind::Remote;
    rig.frame();
    CHECK(rig.out.size() == 2 && rig.out[0].kind == Kind::Connect && rig.out[0].slot == 1);
    CHECK(rig.out[1].kind == Kind::Press && rig.out[1].button == Button::A);

    // A remote's slot that turns into a Pro Controller, a remote swapped in the same channel: the
    // old one goes first, and what was held is let go.
    rig.remotes.channels[0].info.kind = WiimoteKind::Pro;
    rig.frame();
    const InputEvent* gone = first(rig.out, Kind::Disconnect);
    const InputEvent* came = first(rig.out, Kind::Connect);
    CHECK(gone && came && gone->controller == Controller::Remote && came->controller == Controller::Pro && gone < came);
    CHECK(rig.states[0].kind == Controller::Pro);
}

static void testRemoteAway()
{
    using namespace Present;
    RemoteRig rig;
    rig.remotes.plug(1, WiimoteKind::Remote);
    rig.remotes.channels[1].buttons = WiimoteButton::B;
    rig.frame();
    CHECK(rig.states[1].held(Button::B));

    // HOME drops the remote for a few seconds: the slot stays, its buttons read up, it says it's
    // coming back and nothing says it left.
    rig.remotes.channels[1].info.link = WiimoteLink::Away;
    rig.remotes.channels[1].pointer = { true, 0.5f, 0.5f };
    rig.frame();
    CHECK(rig.out.size() == 1 && rig.out[0].kind == Kind::Release && rig.out[0].button == Button::B);
    CHECK(rig.states[1].connected() && rig.states[1].reconnecting && rig.states[1].buttons == 0);
    CHECK(!rig.states[1].pointer.shown);

    // It's back: no Connect, and what it holds counts as pressed again.
    rig.remotes.channels[1].info.link = WiimoteLink::Connected;
    rig.frame();
    CHECK(!rig.states[1].reconnecting);
    CHECK(count(rig.out, Kind::Connect) == 0 && count(rig.out, Kind::Disconnect) == 0);
    CHECK(count(rig.out, Kind::Press, 1) == 1);

    // Gone for good: the Disconnect comes when the reader gives up on it.
    rig.remotes.channels[1].info.link = WiimoteLink::Away;
    rig.frame();
    rig.out.clear();
    rig.remotes.unplug(1);
    rig.frame();
    CHECK(rig.out.size() == 1 && rig.out[0].kind == Kind::Disconnect && rig.out[0].slot == 1);
}

static void testInputModel()
{
    FakeRemotes remotes;
    InputModel::Model<FakeRemotes> model;
    remotes.plug(1, Present::WiimoteKind::Pro);

    // With no remotes, only the GamePad is heard.
    model.update(PadRig::sample(), { }, 1000);
    CHECK(model.events().size() == 1 && model.events()[0].slot == kGamePadSlot);
    CHECK(model.controller(kGamePadSlot).connected() && !model.controller(1).connected());

    model.setRemotes(&remotes);
    model.update(PadRig::sample(), { }, 1016);
    CHECK(model.events().size() == 1 && model.events()[0].slot == 1);
    CHECK(model.controller(1).kind == Controller::Pro);
    CHECK(remotes.takes == 1);
    // A slot out of range is empty, not an error.
    CHECK(!model.controller(-1).connected() && !model.controller(kInputSlots).connected());

    model.update({ }, { }, 1032);
    CHECK(count(model.events(), Kind::Disconnect, kGamePadSlot) == 0);
    CHECK(model.controller(kGamePadSlot).reconnecting);
    model.update({ }, { }, 1032 + kPadAwayGraceMs);
    CHECK(count(model.events(), Kind::Disconnect, kGamePadSlot) == 1);
    CHECK(model.controller(1).connected());
    model.setRemotes(nullptr);
    model.update({ }, { }, 1048 + kPadAwayGraceMs);
    CHECK(model.events().empty());
}

// Across controllers the events are oldest first: a GamePad press from before the frame comes ahead
// of a remote's, which has the frame's time, and at the same time the GamePad's go first.
static void testEventOrder()
{
    FakeRemotes remotes;
    InputModel::Model<FakeRemotes> model;
    model.setRemotes(&remotes);
    auto ordered = [&] {
        for (size_t i = 1; i < model.events().size(); ++i)
            CHECK(model.events()[i - 1].ms <= model.events()[i].ms);
    };

    // Both connect in one frame: the GamePad's first.
    remotes.plug(0, Present::WiimoteKind::Remote);
    remotes.plug(2, Present::WiimoteKind::Pro);
    model.update(PadRig::sample(), { }, 1000);
    CHECK(model.events().size() == 3);
    CHECK(model.events()[0].kind == Kind::Connect && model.events()[0].slot == kGamePadSlot);
    CHECK(model.events()[1].slot == 0 && model.events()[2].slot == 2);
    ordered();

    // A GamePad press 8 ms before the frame comes ahead of the remotes' presses in it, which keep
    // their slot order.
    PadEvent a { PadEvent::Kind::Press, Vpad::A };
    a.ms = 1008;
    remotes.channels[0].buttons = Present::WiimoteButton::A;
    remotes.channels[2].buttons = Present::WiimoteButton::B;
    model.update(PadRig::sample(Vpad::A), { a }, 1016);
    CHECK(model.events().size() == 3);
    CHECK(model.events()[0].slot == kGamePadSlot && model.events()[0].ms == 1008);
    CHECK(model.events()[1].slot == 0 && model.events()[1].ms == 1016);
    CHECK(model.events()[2].slot == 2);
    ordered();

    // A GamePad tap inside the frame comes ahead of a remote's release, in its own order.
    remotes.channels[0].buttons = 0;
    model.update(PadRig::sample(Vpad::A),
        { PadRig::touch(PadEvent::Kind::TouchDown, 10, 10, 1020), PadRig::touch(PadEvent::Kind::TouchUp, 10, 10, 1040) }, 1048);
    ordered();
    CHECK(model.events().size() == 4);
    CHECK(model.events()[0].kind == Kind::TouchDown && model.events()[1].kind == Kind::TouchUp);
    CHECK(model.events()[2].kind == Kind::Tap);
    CHECK(model.events()[3].kind == Kind::Release && model.events()[3].slot == 0);
}

// B on a Pro Controller and on the GamePad goes down while the keyboard is up and stays down after
// it goes: no event for it either way and no hold in the state, and the next press is one. A held
// from before the keyboard keeps its hold and gets its release.
static void testKeyboardUp()
{
    FakeRemotes remotes;
    InputModel::Model<FakeRemotes> model;
    remotes.plug(1, Present::WiimoteKind::Pro);
    model.setRemotes(&remotes);
    double now = 1000;
    auto frame = [&](uint32_t pad) { model.update(PadRig::sample(pad), { }, now += 16); };
    frame(Vpad::A);
    remotes.channels[1].buttons = Present::WiimoteButton::A;
    frame(Vpad::A);
    CHECK(count(model.events(), Kind::Press, 1) == 1);

    model.setKeyboardUp(true);
    remotes.channels[1].buttons = Present::WiimoteButton::A | Present::WiimoteButton::B;
    frame(Vpad::A | Vpad::B);
    CHECK(model.events().empty());
    CHECK(model.controller(1).held(Button::A) && !model.controller(1).held(Button::B));
    CHECK(model.controller(kGamePadSlot).held(Button::A) && !model.controller(kGamePadSlot).held(Button::B));
    remotes.channels[1].buttons = Present::WiimoteButton::B;
    frame(Vpad::B);
    CHECK(count(model.events(), Kind::Release, 1) == 1);

    model.setKeyboardUp(false);
    frame(Vpad::B);
    CHECK(model.events().empty());
    CHECK(!model.controller(1).held(Button::B) && !model.controller(kGamePadSlot).held(Button::B));
    remotes.channels[1].buttons = 0;
    frame(0);
    CHECK(model.events().empty());
    remotes.channels[1].buttons = Present::WiimoteButton::B;
    frame(Vpad::B);
    CHECK(count(model.events(), Kind::Press, 1) == 1);
    CHECK(model.controller(1).held(Button::B) && model.controller(kGamePadSlot).held(Button::B));
}

// A KPAD that answers what a test sets, enough for a WiimoteReader to run on.
struct FakeKpad : Present::WiimoteHardware {
    struct Channel {
        std::vector<std::vector<Present::WiimoteReading>> reads;
        int probeResult { -1 };
        uint8_t probeExtension { Present::WiimoteExtension::NotFound };
        bool callback { false };
        int callbackError { 0 };
    };
    Channel channels[4];
    int64_t clock { 1000000 };

    int read(int channel, Present::WiimoteReading* out, int most, int& error) override
    {
        Channel& c = channels[channel];
        if (c.reads.empty()) {
            error = Present::WiimoteTuning::kReadNoSamples;
            return 0;
        }
        auto batch = c.reads.front();
        c.reads.erase(c.reads.begin());
        int n = 0;
        for (auto& reading : batch) {
            if (n < most)
                out[n++] = reading;
        }
        error = 0;
        return n;
    }
    int probe(int channel, uint8_t& extension) override
    {
        extension = channels[channel].probeExtension;
        return channels[channel].probeResult;
    }
    int info(int, int8_t& battery) override
    {
        battery = 3;
        return 0;
    }
    bool takeConnect(int channel, int& error, bool& dropped) override
    {
        Channel& c = channels[channel];
        if (!c.callback)
            return false;
        c.callback = false;
        error = c.callbackError;
        dropped = false;
        return true;
    }
    void enableDpd(int) override { }
    void gamePadSensorBar(bool) override { }
    bool motorEnabled() override { return true; }
    void motor(int, bool) override { }
    int led(int, uint8_t) override { return 0; }
    void pointerParams(int, float, float) override { }
    void crossClamp() override { }
    int motionPlusPresent(int) override { return 0; }
    void motionPlus(int, int) override { }
    int64_t now() override { return clock; }
    void log(const char*) override { }
};

struct ReaderRig {
    FakeKpad hw;
    Present::WiimoteReader reader;
    InputModel::Model<Present::WiimoteReader> model;
    std::vector<InputEvent> seen;

    static Present::WiimoteConfig quiet()
    {
        Present::WiimoteConfig config;
        config.gamePadSensorBar = false;
        config.rumbleConnect = false;
        return config;
    }
    ReaderRig()
        : reader(hw, quiet())
    {
        reader.acquire();
        model.setRemotes(&reader);
    }

    // The reader's step and the model's frame, 5 ms and 16 ms apart.
    void step(int64_t ms = 16)
    {
        for (int64_t at = 0; at < ms; at += 4) {
            hw.clock += 4000;
            reader.step();
        }
        model.update({ }, { }, static_cast<double>(hw.clock) / 1000);
        seen.insert(seen.end(), model.events().begin(), model.events().end());
    }
    static Present::WiimoteReading remote(uint32_t coreHold)
    {
        Present::WiimoteReading r;
        r.sample.extension = Present::WiimoteExtension::Core;
        r.sample.coreHold = coreHold;
        r.sample.accY = -1;
        return r;
    }
    static Present::WiimoteReading pro(uint32_t hold)
    {
        Present::WiimoteReading r;
        r.sample.extension = Present::WiimoteExtension::Pro;
        r.sample.extensionHold = hold;
        return r;
    }
    void connect(int channel, uint8_t extension)
    {
        auto& c = hw.channels[channel];
        c.probeResult = 0;
        c.probeExtension = extension;
        c.callback = true;
        c.callbackError = 0;
    }
    void drop(int channel)
    {
        auto& c = hw.channels[channel];
        c.probeResult = -1;
        c.callback = true;
        c.callbackError = -1;
        c.reads.clear();
    }
};

// WiimoteReader in the chain: the connect callback, the probe, the drop and the grace after it.
static void testReaderHotPlug()
{
    constexpr uint32_t kCoreA = 0x0800;
    constexpr uint32_t kProA = 0x10;
    ReaderRig rig;
    rig.step();
    CHECK(rig.seen.empty());

    // A remote on channel 1, then a Pro Controller on channel 3.
    rig.connect(1, Present::WiimoteExtension::Core);
    rig.step();
    rig.step();
    CHECK(count(rig.seen, Kind::Connect, 1) == 1);
    CHECK(rig.model.controller(1).kind == Controller::Remote);
    rig.connect(3, Present::WiimoteExtension::Pro);
    rig.step();
    rig.step();
    CHECK(count(rig.seen, Kind::Connect, 3) == 1 && rig.model.controller(3).kind == Controller::Pro);
    CHECK(count(rig.seen, Kind::Connect) == 2);

    // Buttons from each.
    rig.seen.clear();
    rig.hw.channels[1].reads.push_back({ ReaderRig::remote(kCoreA) });
    rig.hw.channels[3].reads.push_back({ ReaderRig::pro(kProA) });
    rig.step();
    CHECK(rig.model.controller(1).held(Button::A));
    CHECK(rig.model.controller(3).held(Button::A));
    CHECK(count(rig.seen, Kind::Press, 1) == 1 && count(rig.seen, Kind::Press, 3) == 1);

    // The remote on channel 1 powers off. It reads as coming back for the grace, then it's gone.
    rig.seen.clear();
    rig.drop(1);
    rig.step();
    CHECK(rig.model.controller(1).connected() && rig.model.controller(1).reconnecting);
    CHECK(count(rig.seen, Kind::Disconnect) == 0);
    CHECK(count(rig.seen, Kind::Release, 1) == 1);
    CHECK(rig.model.controller(3).connected() && !rig.model.controller(3).reconnecting);
    for (int i = 0; i < 400 && !rig.seen.empty() && count(rig.seen, Kind::Disconnect) == 0; ++i)
        rig.step();
    CHECK(count(rig.seen, Kind::Disconnect, 1) == 1);
    CHECK(!rig.model.controller(1).connected());
    CHECK(rig.model.controller(3).connected());

    // Channel 1 is free: the next one the console pairs lands there, and channel 3 hasn't moved.
    rig.seen.clear();
    rig.connect(1, Present::WiimoteExtension::Pro);
    rig.step();
    rig.step();
    CHECK(count(rig.seen, Kind::Connect, 1) == 1);
    CHECK(rig.model.controller(1).kind == Controller::Pro);
    CHECK(rig.model.controller(3).kind == Controller::Pro);
}

// A remote HOME dropped that comes back inside the grace keeps its slot, and no events say otherwise.
static void testReaderAway()
{
    ReaderRig rig;
    rig.connect(0, Present::WiimoteExtension::Core);
    rig.step();
    rig.step();
    CHECK(rig.model.controller(0).kind == Controller::Remote);
    rig.seen.clear();
    rig.drop(0);
    rig.step();
    CHECK(rig.model.controller(0).reconnecting);
    // Two seconds later it answers again.
    for (int i = 0; i < 120; ++i)
        rig.step();
    CHECK(rig.model.controller(0).connected() && rig.model.controller(0).reconnecting);
    rig.connect(0, Present::WiimoteExtension::Core);
    rig.step();
    rig.step();
    CHECK(rig.model.controller(0).connected() && !rig.model.controller(0).reconnecting);
    CHECK(count(rig.seen, Kind::Disconnect) == 0 && count(rig.seen, Kind::Connect) == 0);
}

// The keyboard's remote callback the way an app object registers it: [this] into the slot, cleared
// in its destructor. A call already running holds the clear back, and none runs after it.
struct SlotOwner {
    Present::CallbackSlot<bool(int)>& slot;
    std::atomic<bool>& entered;
    std::atomic<bool>& release;
    int value { 7 };
    SlotOwner(Present::CallbackSlot<bool(int)>& into, std::atomic<bool>& enteredFlag, std::atomic<bool>& releaseFlag)
        : slot(into)
        , entered(enteredFlag)
        , release(releaseFlag)
    {
        slot.set([this](int channel) {
            entered = true;
            while (!release)
                std::this_thread::yield();
            return channel == value;
        });
    }
    ~SlotOwner() { slot.set(nullptr); }
};

static void testCallbackSlot()
{
    Present::CallbackSlot<bool(int)> slot;
    CHECK(!slot.with([](auto&) { }));

    std::atomic<bool> entered { false };
    std::atomic<bool> release { false };
    auto* owner = new SlotOwner(slot, entered, release);
    bool answer = false;
    std::thread caller([&] { slot.with([&](auto& callback) { answer = callback(7); }); });
    while (!entered)
        std::this_thread::yield();
    std::atomic<bool> cleared { false };
    std::thread clearer([&] {
        delete owner;
        cleared = true;
    });
    std::this_thread::sleep_for(std::chrono::milliseconds(50));
    CHECK(!cleared);
    release = true;
    caller.join();
    clearer.join();
    CHECK(cleared);
    CHECK(answer);

    int calls = 0;
    CHECK(!slot.with([&](auto&) { ++calls; }));
    CHECK(calls == 0);
}

int main()
{
    testCallbackSlot();
    testNames();
    testMapping();
    testStickDeadZone();
    testPadButtons();
    testPadGestures();
    testPadGone();
    testPadAwayBack();
    testPadAwayLong();
    testRemoteSlots();
    testRemoteKinds();
    testRemoteAway();
    testInputModel();
    testKeyboardUp();
    testEventOrder();
    testReaderHotPlug();
    testReaderAway();
    if (failures) {
        std::printf("biscotti-input-test: %d failed\n", failures);
        return 1;
    }
    std::printf("biscotti-input-test: ok\n");
    return 0;
}
