# Input

One model for every controller a native app can hear: the GamePad and up to four Wii Remotes or
Pro Controllers, each in a slot, with its buttons, sticks, touch and pointer, and events for
connects, disconnects, button edges, touches and gestures. The system keyboard and the remotes'
rumble are in it too. It's the core's `input` component (see [native apps](native.md)), a thin
layer over the frameworks the web apps use, with no device code of its own, and everything in it is
Provisional.

One header, `BiscottiInput.h`, and it includes nothing from the console, so an app's own code that
only reads `ControllerState` and `InputEvent` builds on the Mac.

```cpp
Biscotti::Input input(screen);   // screen is a Biscotti::Screen that has started
input.start();

// each frame, before screen.beginFrame():
input.update();
for (const Biscotti::InputEvent& event : input.events()) {
    if (event.kind == Biscotti::InputEvent::Kind::Press && event.button == Biscotti::Button::A)
        jump(event.slot);
}
const Biscotti::ControllerState& pad = input.gamePad();
float speed = pad.left.x;
```

`update()` and everything else runs on the thread that runs ProcUI's loop, `BiscottiApp`'s frame
hook. Not for use beside `AppRemotes`: each starts the remotes' reader.

## Slots

| Slot | What it is |
|---|---|
| 0 to 3 | a Wii Remote channel, holding a remote or a Pro Controller |
| 4 (`kGamePadSlot`) | the GamePad |

A slot keeps its number while its controller is there. When the controller goes the number is free,
and the console picks which free channel the next one gets. `controller(slot)` returns a
`ControllerState` for each of the `kInputSlots`; an empty slot has `kind == Controller::None`.

## What a state has

- `kind`: `GamePad`, `Remote`, `Pro` or `None`.
- `buttons`, a set of `Button` bits, and `held(Button::A | Button::B)`. One bit each, the same on
  every controller: A, B, X, Y, L, R, ZL, ZR, Plus, Minus, Up, Down, Left, Right, StickL, StickR
  (the stick clicks), One and Two. A remote has A, B, One, Two, Plus, Minus and the pad. A Pro
  Controller and the GamePad have the rest. The HOME button belongs to the system and isn't one.
  `buttonName(button)` gives "A", "Plus" and so on for a log line.
- `left` and `right`: sticks, -1 to 1 with y up. The GamePad's go through a round dead zone of 0.15
  (the same the page controls use), stretched so a stick leaves the zone without a jump. A Pro
  Controller's come from the remote framework, which has its own dead zone. A remote has none.
- `touch`, for the GamePad: `down` and `x`, `y` in its 854x480 pixels. The remote framework's touch
  filter has been through it.
- `pointer`, for a remote: `shown` while it sees the sensor bar, `x` and `y` from 0 to 1 across the
  TV's picture with y down. It uses the framework's default calibration. There's no calibration
  screen in the native tier yet.
- `battery`, 0 to 4 or -1 when unknown, and `charging`, for the wireless ones.
- `reconnecting`, see below.

## Events

`events()` is what happened since the last `update()`, oldest first. Each event has `ms`, when it
happened, in milliseconds on the system clock. A remote's events are stamped with the frame they
were seen in, so a GamePad press from earlier in the frame comes before them. At the same time the
GamePad's come first, and each controller's events stay in the order they happened.

| Kind | Fields |
|---|---|
| `Connect`, `Disconnect` | `slot`, `controller` (a Disconnect names the one that left) |
| `Press`, `Release` | `slot`, `button` |
| `TouchDown`, `TouchMove`, `TouchUp` | `x`, `y`; a TouchUp has the lift speed in `dx`, `dy`, in pixels a 60 Hz frame |
| `Tap` | `x`, `y` where it went down, `second` for the second tap of a double tap |
| `LongPress` | `x`, `y`, the finger still down |
| `Drag` | `phase`, `dx`, `dy`, positive right and down, `x`, `y` |

The GamePad is slot 4 and connects on the first frame, so a log has `connect 4 gamepad` before
anything else.

**Presses.** The GamePad's presses and touches are read every 8 ms and kept in order, so a press
shorter than a frame still arrives, and a press and its release in one frame come out as two
events while `buttons` at the end of the frame is empty. A remote's buttons are read at the frame
by comparing, so a press shorter than one frame (16 ms) is missed. Nobody taps that fast, but a
test that sends one will see it.

**Gestures.** They come from the framework's gesture layer, the stock browser's way: a touch that
stays within 13 pixels and lifts is a `Tap`, one held still for 525 ms is a `LongPress` (and its
lift is no tap), one that goes past the slop is a `Drag`. A Drag's `dx` and `dy` are how far
content follows the finger, so a finger moving down gives a negative `dy`, the way a scroll
reads. `Began`, `Changed` and `Ended` follow the finger. After a fast lift, `Glide` events carry
on with decaying movement until `GlideEnded`. The `GAMEPAD_TAP_SLOP`, `GAMEPAD_AXIS_LOCK` and the
other `GAMEPAD_` gesture switches in env.txt apply, if the app reads env.txt (the engine's apps do;
a native app reads it itself and `setenv`s before `Input::start()`).

**Hot-plug.** A remote that drops doesn't leave at once. The console can't tell a remote that
HOME dropped for a few seconds from one that was switched off, so the reader holds the slot for
5.5 s: `reconnecting` is true, the buttons read up (with a `Release` for each that was held), the
pointer is hidden, and no event says it left. If it comes back, `reconnecting` goes false and
nothing else is sent. If it doesn't, a `Disconnect` follows after the 5.5 s. An app that wants
to show "controller lost" at once reads `reconnecting`. A slot whose controller changes kind (a
remote swapped for a Pro Controller) gets a `Disconnect` and then a `Connect`, and a controller
that goes with buttons held gets their `Release` events before its `Disconnect`. The GamePad can go
too, out of range or off, and gets the same 5.5 s hold: its buttons get their `Release` and a finger
down gets its `TouchUp` at once, with no tap and no glide. If it comes back inside the 5.5 s, no
`Connect` is sent and the next touch starts fresh.

## Rumble

`rumble(slot, Rumble::Select)` is a short tap, `Rumble::Error` a double one, and
`rumble(slot, onMs, offMs, count)` a pattern of your own, which the reader caps at 200 ms on, 500
off and 4 pulses so a motor can't stay on. Each returns whether a pulse started, so false is a slot
with no remote in it, a Pro Controller (the framework doesn't drive its motor), the GamePad (it has
no rumble here), the console's own Rumble setting being off (`WIIMOTE_RUMBLE_SETTING=0` ignores
it), or the framework's gate refusing a pulse too close behind the last. The motors go off at HOME
and when the app exits. `WIIMOTE_RUMBLE=0` turns them off for the app.

## The keyboard

```cpp
Biscotti::Input::KeyboardRequest request;
request.hint = "Name";
request.maxLength = 32;
input.showKeyboard(request);
...
std::string text;
switch (input.keyboardAnswer(text)) {
case Biscotti::Input::KeyboardAnswer::Ok:     // text holds UTF-8
case Biscotti::Input::KeyboardAnswer::Cancel:
case Biscotti::Input::KeyboardAnswer::None:   // not yet
}
```

The system's keyboard comes up over everything on the GamePad, and on the TV too with `tv`. While it
is up it has every controller: the GamePad's touch and buttons, and the remotes' pointers and
buttons, so no event for the app comes from the GamePad meanwhile. B is the keyboard's backspace and
doesn't close it: the keyboard's back arrow answers `Cancel`, and Enter or its OK key answers `Ok`.
A button that went down while it was up stays the keyboard's until it lifts. Each ask gets one answer, `Ok`
with the text or `Cancel`, handed out once, unless `cancelKeyboard()` or a newer ask comes first.
The text is cleaned before the keyboard gets it, so a field with a newline in it doesn't close the
keyboard, and `maxLength` is in characters.
`keyboardShown()` says whether it is up or on its way up or down.

An app that logs what it asks should log the length of the answer and not the text.

## What isn't there

- **Nunchuk and Classic Controller.** A remote with a Nunchuk is a `Remote` and its Z, C and stick
  aren't read. A Classic Controller takes a channel and gets no slot and no event.
- **The GamePad's motor, its gyro and accelerometer, and the remotes' motion data** (MotionPlus,
  tilt, the accelerometer). The frameworks read them for the page bindings, and nothing here
  exposes them yet.
- **The remotes' speakers and LEDs.**
- **A pointer calibration screen,** and the hand cursors, which are drawn by `WiimoteCursorLayer`
  for the web apps.
- **Button repeat.** An app that wants it counts frames.

## The sample

`samples/inputdemo` has a card for each slot on the TV: the kind, the 18 buttons lit when held, both
sticks, and the battery, or the touch for the GamePad, or the pointer for a remote. The GamePad
shows its own card, the last events, the keyboard's last answer and a dot under the finger. X opens
the keyboard and Y buzzes (a remote buzzes itself, the GamePad's Y buzzes every remote). Its log:

- `inputdemo: remotes on` (or `off` with WIIMOTE=0)
- `inputdemo: connect <slot> <kind>` and `inputdemo: disconnect <slot>`
- `inputdemo: press <slot> <button>` and `release`
- `inputdemo: tap <x> <y>` (with `second`), `long press <x> <y>`, `drag begin` and `drag end`
- `inputdemo: keyboard ask`, then `keyboard ok <n> characters` or `keyboard cancel`, with the
  length only
- `inputdemo: rumble <slot> sent` or `refused`

The remote framework's own lines (`WiimoteInput: ...`) go to the app's log too, each beside the same
line in the system log.

## Checked

`make biscotti-input-test` runs the mapping, the GamePad's gestures and the hot-plug sequences on
the Mac against stand-in sources and against the real `WiimoteReader` over a fake KPAD. In Cemu,
with an emulated Pro Controller and the GamePad on a DSU server, the sample connects both and logs
presses, taps, a double tap, a long press, a drag and the keyboard's ask. Cemu's keyboard library is
unsupported, so no answer comes back there. Pairing real remotes, a second remote, a power-off
disconnect, rumble and the keyboard's answer have only been looked at on the Mac.
