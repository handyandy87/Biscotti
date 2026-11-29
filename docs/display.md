# Screen, compositor and input

## The screen

`present/Screen` puts an app on the TV and the GamePad through GX2, from the thread that runs
ProcUI's loop, a frame at every vsync. On 720p and 1080p sets the TV's picture is 1280x720 and the
scaler does the rest, the way OSScreen does it; 480p sets get 854x480, or 640x480 at 4:3.

`PRESENT_TV_1080P=1` in `env.txt` gives a 1080p set a 1920x1080 TV buffer instead. The picture stays
1280x720: everything on the TV is still placed in its units and the page still paints at 1280x720,
and the GPU draws each unit 1.5 pixels across, so video in the page's box gets up to 1920x1080 of
the set's pixels and the page, layers and cursor get drawn up. It's off by default and no app sets
it. The buffer takes 8.3 MB of MEM1 where 1280x720 takes 3.7 MB, and the scan buffers in the
foreground bucket go from 7.4 MB to 16.6 MB. 720p, 1080i and 480p sets keep their buffer, and when
MEM1 or the bucket can't take the big one the TV falls back to 1280x720 and logs it:

    Present::Screen: PRESENT_TV_1080P=1, TV scan mode 7, a 1920x1080 buffer for the 1280x720 picture
    Present::Screen: no room for a 1920x1080 TV buffer, the TV gets 1280x720

Each screen has a layout, set when the app makes the screen: where the page goes, and whether the
app draws an image of its own over it. The page gets scaled to fit inside its rect and centered,
`kWholeScreen` puts it over a whole screen whatever the TV's size, and an empty rect leaves it off.
A frame fills the box the page leaves for video and puts the video in it, draws the page over that
by the page's own alpha, premultiplied the way Cairo paints, then the app's layer, then the app's
image the way the page goes, and the keyboard last. `setPageRect` moves the page on a screen from the next frame on, or takes it
off, and `pageRect` says where the last frame put it, so a touch on the GamePad maps back to the
page. The TwitchU app shows the page over both screens. webtest's GamePad shows its log over no
page, and a browser would lay the page between its own bars on the GamePad and put its progress
bar over the page on the TV.

Pictures for the video box come from the app's `VideoSource`, the player in webtest, asked once a
frame for the latest one while a screen shows the page. They go in the box fitted and centered,
with the box's color around them, on each screen where the page is, and the texture cache gets
invalidated over them each frame, since the decoder writes them where the GPU can't see.

A picture drawn at its size or bigger gets one bilinear tap a pixel (`present/shaders/nv12.frag`).
One drawn more than 1.2 times smaller, 1080p on the TV or 720p and up on the GamePad, gets a grid of
bilinear taps a side as wide as the pixel's footprint, 1 to 4, sized from the texture coordinate's
derivatives and kept inside the picture (`nv12down.frag`), since one tap skips source rows and
thin detail beats like interlaced video. Pictures from the software decoder (MPEG-2, three planes)
always get one tap. `VIDEO_DOWNSCALE=0` in `env.txt` goes back to one tap
everywhere. The screen logs which it uses when the first picture comes, and the scale on each
screen whenever the picture's size or the box's changes:

    Present::Screen: VIDEO_DOWNSCALE=(unset), video drawn over 1.2:1 smaller gets averaged over each pixel
    Present::Screen: video 1920x1080 at 1.50:1 on the TV, averaged over each pixel

The system keyboard (swkbd) draws into the screen's UNORM color buffer, and its art expects an sRGB
target, so its grays come out dark and its translucent parts blend in the wrong space. So the
keyboard draws through an sRGB view of the same buffer, in every app that brings it up (Biscotti
Web, TwitchU, LitefinU, webtest and screentest). `KEYBOARD_SRGB=0` in `env.txt` draws it into the
UNORM buffer as it used to, and anything else or unset leaves the correction on. Compare the
keyboard's grays and its translucent parts with each setting. The screen logs the choice when the
keyboard first draws:

    Present::Screen: KEYBOARD_SRGB=(unset), the keyboard draws into an sRGB view

While the keyboard is up the screen logs, about once a second, the frame's time in swkbd's `Calc`
and in its font and prediction calcs, which run inline in the frame:

    keyboard: frame calc over 59 frames: Calc 1.20 ms on average, 3.10 at most; font and prediction calcs 0.02 on average, 0.30 at most

Each call that brings the keyboard up or takes it down runs on the frame and can block it, so each is
logged with how long it took and how much of that the SD writer had the card, with what the writer is
on at the end:

    keyboard: AppearKeyboard took 790 ms, the SD writer had the card for 640 ms of it, emote picture

`KEYBOARD_LANGUAGE` and `KEYBOARD_REGION` in `env.txt` set the system keyboard's language and
region. Unset, it's English for USA. A language is a name (Japanese, English, French, German,
Italian, Spanish, SimplifiedChinese, Korean, Dutch, Portuguese, Russian, TraditionalChinese) or
its id 0 to 11, a region is a name (Japan, USA, Europe, China, Korea, Taiwan) or its id 0 to 5,
and case doesn't matter. A language alone takes the first region that has it (German gets Europe,
French gets USA). A value that isn't in the tables, or a pair swkbd would turn into English, is
refused and the default stands. The screen logs the choice when the keyboard is made, and each
time one opens:

    Present::Screen: KEYBOARD_LANGUAGE=German, KEYBOARD_REGION=(unset), the keyboard is German for Europe
    Present::Screen: keyboard opens in German for Europe

The page lives twice. The app paints into one copy while holding the page's lock, then hands over
the rects it changed, and at the start of the next frame the GPU copies just those rects into the
texture the frames sample. The GPU never samples a page halfway through a paint, and a paint that
takes a second holds up the page but not the frames. The texture reads Cairo's A,R,G,B bytes in
the order it needs, so nothing gets converted on the CPU. The app's images over the screens work
the same way.

A page composited on the GPU comes as a texture instead, from the app's `PageSource`
(`setPageSource`). Each frame asks it for the latest texture and video box, draws that where the
painted page would go, and tells it the GX2 timestamp the GPU is done with the frame at. Without a
source the frames go back to the painted page, with the video box that came with it.
`present/ComposedPage` is that source for a View that composites: the engine thread hands it each
texture it draws, and before drawing again passes on what the frames said to the View, which never
draws into a texture a frame may still read.

An app can also give each screen a layer of textured quads, which the frames draw over the page
and under the app's image, the way the console's own apps draw their layouts on the GPU. Each
corner of a quad has a position in the screen's pixels, texture coordinates and a color, and the
quad has its texture, a black and a white its texels run between, wrapping on each axis, a blend
(over, add or multiply, on straight alpha) and an alpha test. Textures come from any thread and get
copied in, as straight-alpha RGBA or as a GX2 surface the way a BFLIM holds one, tiled and
swizzled. `setLayer` hands over a screen's whole list from any thread, the next frame turns it
into vertices, and every frame after that draws them until another list comes, so a layer that
stays put costs the CPU nothing. Quads in a row that share a texture, wrapping, blend and alpha
test go in one draw. A texture taken away drops out of the quads that name it, and its memory goes
at the start of the next frame. `gpuTimes` says how long the GPU took over the last frame's layer on
each screen and over the whole frame, from timestamps the GPU writes as it gets through each part.
`takeFrameCounts` and `takeCountLines` say what the frames since the last call sent: draws a frame,
copies and clears included, the CPU's milliseconds putting a frame's commands together, with the
keyboard's Calc and the page source's `pageFrame` left out, and context states set, with the ones
other holders set after `lockGPU` counted in. A frame past 1,500 draws or 2 ms gets counted, and the lines carry a warning then. The warning splits those
frames' time: the average, the part spent waiting on the layer and layout locks, the part in swkbd's
draws, and how many of them went off their core while sending (a lock wait, or a higher-priority
thread on the same core).
screentest, Biscotti Web and the TwitchU app log them every 5 s, webtest every 10 s, and webtest logs the
same for its composites, from the GL layer's own counts. With `setIdleFrames(true)` a frame where
nothing was handed over or set since the last one, and nothing on screen moves by itself (a video,
the keyboard, a pass, a page source), isn't drawn: it waits for the next vsync and the screens keep
the last frame, and a still screen still draws once a second. Every setter counts a change as it
returns, so a frame never takes a change before its state is in. The count line then ends with
`, N let go with nothing new`. Biscotti Web turns it on; the other apps draw every frame.

At the start each screen stays off, so it keeps showing the system's boot screen, until a frame has
something on it there: a painted page, the page source's picture, the video box, a layer, the cursors,
an overlay with an image in it, the keyboard, a pass or the cover. Frames before that draw and swap
as usual but stay off the screen. The screen comes on once that frame has flipped, so the boot
screen goes straight to it. After the HOME menu the first frame brings both back, and a screen with
nothing on it for 60 s comes on anyway. The log has `boot screen held on the TV` (and the GamePad)
at the first frame and `boot screen let go on the TV after N frames, M ms` when it comes on. Every
`GX2Invalidate` in the screen goes
through `Present::invalidate`, which widens the range to whole 256-byte blocks, and so does every one
in the GL layer.

The screen's shaders are GLSL in `present/shaders`: one vertex shader for a quad that's already
in clip space, one pixel shader that draws a texture as it is, one that turns the decoder's
pictures into RGB with BT.709's limited-range matrix, and a pair for the layer that runs each
texel from its quad's black to its white and multiplies it by its corner's color. `make shaders` compiles them to GX2's GFD
format with CafeGLSL, Mesa's GLSL compiler made to write GX2 shaders, pinned by version and
checksum, and writes them out as headers, so a build never needs the compiler.

GX2 takes commands from the one core that set it up. Anything else that draws from a thread on that
core, like the engine's GL layer, holds the screen's GPU lock around what it sends
(`lockGPU`, `unlockGPU`), the way the frames do. Every holder sets its own GX2 context state before
it sends anything, and `lockGPU` says whether something else held the lock since, so a holder
knows when its state has to go in again. A frame holds the lock while it puts its commands
together and lets go of it before waiting for the GPU.

The screen also brings up the system keyboard, swkbd, over the GamePad, or over the TV as well when
an app asks. Any thread can ask; the frames run it on the GamePad's latest sample, each sample
counting once, and draw it last on each screen. While it's up or on its way down it has the
GamePad's input, and OK or Cancel come back to the app with the text. It gets made the first time
it's asked for and keeps its work memory, which Cemu puts at 26,112 KiB.

B in the keyboard is backspace, and it doesn't close it. The keyboard's back arrow closes it with
Cancel, and Enter or its OK key (Send, when an app labels it that) closes it with OK. No button
reaches the app or the page while it's up or going, and a button that went down meanwhile stays
the keyboard's until it lifts, so B held as the keyboard goes doesn't go back in the app after.

The engine's side of typing: `ViewClient::textFieldFocused` and `textFieldBlurred` say when a text
field takes focus or loses it, with what's in it, its placeholder and length limit and whether it's
a password or takes new lines. `View::setTextFieldValue` selects what the focused field holds and
types over it through WebCore's editing commands, so the page gets the input events a keyboard
sends.

OK on the keyboard also sends Enter to the field it typed into, after the text is in and only for
OK, never Cancel. When the page moves focus before that Enter goes, from its input handler or
before the next frame, there's no Enter, and the log says `keyboard: the page moved focus while the
text went in, no Enter` or `keyboard: focus moved before the Enter an OK owed, no Enter`. `TextField::enterOnOk` says which fields get it: every input, password fields
too, and a textarea that's a search or chat box, meaning `enterkeyhint` is `send`, `search` or
`go`, or it has `rows="1"` and no hint. Any other textarea keeps OK as done, since Enter there is
a new line, and the keyboard's own Enter key still types one. `KEYBOARD_ENTER_ON_OK=0` in
`env.txt` stops the Enter for every field. The engine logs the choice when the first field takes
focus:

    engine: KEYBOARD_ENTER_ON_OK=(unset), OK on the keyboard also sends Enter

The Enter is a go, not a line break. `View::enterForOk` sends a `keydown` and a `keyup` with `key`
and `code` Enter and key code 13 through the engine's key path, so the events are trusted. An input
also gets the `keypress`, which is what submits its form. A textarea gets none, because that is
what types the line break, so the page's own handler for Enter runs and nothing is typed. When the
page handled the keydown, that's all. When it didn't and the textarea is in a form, the engine
submits the form (`requestSubmit`, so `onsubmit` and validation run) the way an input's Enter
would. OK with nothing typed, or only white space, sends no Enter at all, and a one-row textarea
that already holds a line break opens the keyboard without it. `KEYBOARD_OK_GO=0` in `env.txt`
brings back the old behavior: every OK sends a full key press, `keypress` included, even when
the field is empty. The engine logs the choice and what it did:

    engine: KEYBOARD_OK_GO=(unset), OK on the keyboard is a go: no line break typed, nothing sent when empty
    engine: keyboard OK with nothing typed, no Enter sent
    engine: keyboard OK: the page handled the Enter keydown
    engine: keyboard OK: the page left the Enter keydown alone, the form is submitted

What goes to swkbd is cleaned first, in every app, by `Present::KeyboardFlow` with
`KeyboardText.h`: the text, the hint and the OK label. Control characters (line breaks, tab, NUL,
the rest below 0x20, 0x7F and the C1 range) are taken out or turned into a space, a run of line
breaks inside the text is one space and the ones at either end go, bytes that aren't UTF-8 and
lone surrogates become U+FFFD, and the text is cut to the field's length. The keys-only keyboard
reads a line break at the end of its buffer as the Enter key, so a field that held one answered
OK on the first frame and swkbd was told to go before it finished coming up, which is the
`seadAssertCafe` panic. An OK with the text the field opened with, cleaned and not touched,
answers with the field's own text, so a multi-line field isn't flattened by pressing OK.
`KEYBOARD_SANITIZE=0` in `env.txt` hands swkbd the text as it is. The screen logs the choice at
the first ask, and the flow logs each time it changed something:

    Present::Screen: KEYBOARD_SANITIZE=(unset), text for the keyboard is cleaned of control characters first
    keyboard: initial text had 1 control characters, removed

swkbd takes every GamePad touch while it's up, even the keys-only keyboard that leaves the top of
the screen showing. An app that draws its own controls above the keys sets `keysTop` in
`Screen::KeyboardLook` to the keys' top edge in GamePad pixels (854x480), and `Present::TouchSplit`
then splits the touches while the keys alone show: one that starts above the edge belongs to the
app until the finger lifts, one that starts on the keys belongs to swkbd until it lifts, and a
drag across the edge stays with its owner. For the app's touches `keyboardInput` returns false, so
`GamePadInput` hands the app the sample as it is, and swkbd runs on the same sample with no finger
on it, so it still runs every frame. A touch that starts before the keys show, or while they go,
is swkbd's as before. Buttons go to swkbd as before, except the ones in `reservedButtons`, which
only the app gets. B is never one of them, since it's swkbd's backspace. `keysTop` is 0 unless an
app sets it, which is the old behavior: the keyboard
takes every touch. The input form never splits. `KEYBOARD_SPLIT=0` in `env.txt` turns `keysTop`
off. The screen logs the choice at the first ask with an edge, the flow logs the edge when the
keys show, and the once-a-second line counts the app's touches:

    Present::Screen: KEYBOARD_SPLIT=(unset), touches above the keys alone go to the app
    keyboard: touches that start above y=230 go to the app
    keyboard: up 3 s, 540 samples fed, 120 with a touch, state 2, 4 touches to the app

`make touch-split-test` and `make keyboard-flow-test` check the split on the Mac.

The `keyboard` check in browsertest stands in for the keyboard's answer the way each app handles
it. Its page has a form with a search input, a chat textarea, a one-row textarea and a four-row
one, then a one-row textarea with a keydown handler that takes Enter (the shape of Google's
search box), one in a form with no handler, an `enterkeyhint="send"` box in a form, a one-row
box that holds a newline, and a multi-line one. It checks that OK on the input submits the form,
that a trusted keydown and keyup arrive with key code 13, that no textarea ever gets a keypress
or a typed line break, that the handler ran once and the form wasn't submitted on top of it,
that a form with no handler submits once, that an empty OK sends nothing, that Cancel and the
four-row textarea get none, and that `KEYBOARD_ENTER_ON_OK=0` and `KEYBOARD_OK_GO=0` do what
they say. The rules are checked on the Mac by `make keyboard-switch-test`, and the cleaning and
the flow's use of it by `make keyboard-text-test` and `make keyboard-flow-test`.

A text field keeps focus after its keyboard closes, so tapping it again changes nothing the page
reports and `textFieldFocused` doesn't fire. `ViewClient::textFieldTapped` covers that: the engine
sends it when a click, `Pointer::Down` then `Pointer::Up`, lands on the text field that already had
focus, with no field taking or losing focus in between and the point inside the field's box. It
carries the same `TextField` as a focus. An app that leaves it unset gets `textFieldFocused` in its
place. Only the fields `textFieldFocused` covers count, which are inputs that take text and
textareas. A page that focuses a field by itself still opens nothing. `Screen::reopenKeyboard` is
what LitefinU, RedditU, TwitchU, Connect and webtest call from it, and from A on the focused field.
It asks like `showKeyboard` unless a keyboard is up or coming up, or the last answer isn't taken
yet, and then it does nothing, so a second tap or a rapid double tap can't take the keyboard down
and bring it back. One that is only fading out is asked after as usual. Biscotti Web keeps its own
tap handling in `clickPage` and leaves the callback unused. `KEYBOARD_REOPEN=0` in `env.txt` stops
the engine sending it, which is the old behavior: only a focus change opens the keyboard. The engine
logs the choice with the first tap, and each reopen:

    engine: KEYBOARD_REOPEN=(unset), a tap on the focused text field brings its keyboard back
    engine: keyboard reopen: tap on the text field that has focus
    Present::Screen: keyboard reopen: tap on a field that kept focus
    Present::Screen: keyboard reopen: tap, a keyboard is already up, nothing new

`FieldTap.h` decides which clicks count and `make field-tap-test` checks it on the Mac, and the
flow's side is in `make keyboard-flow-test`.

`PageKeyboard.h` is the app side of all that, one copy for LitefinU, RedditU, TwitchU and Connect: which
field has focus, the ask on focus, the reopen on a tap and on A, the typed text over the field on OK
and the Enter a frame later for a field that takes it. The app's `textFieldFocused`, `textFieldTapped`
and `textFieldBlurred` call it, its A press goes to `pressA`, and its loop calls `frame` once. A
keyboard run on the console should show the same `Present::Screen: keyboard ...` lines in every app,
and `keyboard: OK, but no text field has focus now` when OK lands after the field went away.
An app with a keyboard screen of its own, Twitch's GamePad chat, takes a focus with `heldFocus`
(nothing comes up) and later asks with `ask`, a `KeyboardLook` and a length, for the field that has
focus; `frame` hands back each answer so the app sees Cancel too.

The keyboard is on the GamePad alone unless the app says which controller pressed last. LitefinU
calls `followInput` once and `inputFrom` each loop something was pressed, true for a Wii Remote or
Pro Controller, and the keyboard then comes up on the TV too after a remote's press or click. An ask
made while the app hands the page its input waits for `inputEnds`, so a remote's pointer click
that focused a field still lands on the TV.

After an OK or a Cancel, a field the page focuses on its own brings no keyboard until the app hands
the page a touch or a button press. A page that rebuilds its search box on the Enter and focuses the
new one would otherwise bring the keyboard back after every OK. The app calls `inputStarts` before
it hands the page its touches and buttons and `inputEnds` after, with whether a touch went down or a
button was pressed: a focus in between is the user's and brings the keyboard as usual, and so do a
tap or A on the field. `KEYBOARD_FOCUS_HOLD=0` in `env.txt` turns the hold off. A held focus logs:

    keyboard: the page focused a text field after the keyboard closed, no keyboard until a touch or a button

An OK with nothing typed on a field that was empty and still is leaves the field alone, so the page
sees no edit, and logs `keyboard: OK on an empty field with nothing typed, the field is left alone`.

`Screen::setKeyboardTrace` takes a line before and after each swkbd call (Create, AppearInputForm,
AppearKeyboard, the receiver, Disappear, the OK and cancel decisions, GetInputFormString) with
lengths and settings, never the text. The apps hand it `wiiu_diag_now`, which has the line on the
card before the call, so a console that hangs inside swkbd leaves the step it was on in `log.txt`.
The lines default on only at `LOG_LEVEL=debug`. Explicit `KEYBOARD_TRACE=0` turns them off at
debug; `KEYBOARD_TRACE=1` turns them on at warning, where the warning filter keeps their info
lines out of `log.txt`. A field limit under 1 goes to swkbd as -1, no limit.

`make page-keyboard-test` checks it against a stand-in screen and view.

`ErrorPage.h` is the page those apps show when their own page doesn't load, in each app's colors:
the address, the reason, a Try again link and a Leave button (left off for Twitch, which has no
exit). A tap or a Wii Remote click presses them. A retries while it is up, and B does nothing there. The log has:

    load: <address> didn't load: <reason>
    error: A, trying again
    error: Try again from the page, loading
    exit: the page asked to leave, back to the Wii U Menu

The page's Try again is a link to the address that failed, so the app sees an ordinary load start
and counts it as a retry once the error page has settled. `make error-page-test` checks the text, the
escaping and that rule.

`UiPage.h` reads an app's `<APP>_UI_SCALE` (1.00 to 1.25) and `<APP>_LAYOUT` (`tv`, `gamepad` or
`auto`) and builds the `?view=` and `scale=` query an app puts on its own page's address, or the
script that zooms a page it doesn't own. A value outside the range falls back to 1 with a `ui:` line
in the log. `make ui-page-test` checks the parsing and the address.

`GamePadInput` reads the GamePad for an app, hands the keyboard each sample first, and queues every
press, release and touch in order for the thread that drives the page, which takes them when it
next runs. That thread can be busy for a second while a page loads, and reading the GamePad only
when it gets around to it misses every press that goes down and up in between. The buttons an app
names repeat once held, but only after their last press or repeat has been taken, so a stall
doesn't leave a pile of them to overshoot with. A press the keyboard took never reaches the page,
and a press the page saw still gets its release under the keyboard. An app that reads the buttons
and sticks itself, as Biscotti Web does, takes the newest sample with `status()`, whose trigger and
release carry every press and release since its last call.

It reads in VPAD's tight button mode, where VPAD keeps each of the last 16 samples' own buttons and
touch. Once the app has read `env.txt` it calls `useSwitches`, and the next frame hands VPAD to a
thread of its own, `GamePad`, on core 1 at priority 15, which reads every 8 ms, so each read finds
the one or two samples the panel sent since the last (it sends 180 a second). VPAD answers a second
reader with BUSY, so the screen's thread stops reading. Core 1 is where every other VPAD reader
runs, and a read from another core hasn't been tried. The thread sets tight mode again after HOME
and after the GamePad comes back, lets go of whatever was held while it's gone, and puts loose mode
back when the app ends. With `GAMEPAD_TIGHT=0` it reads once a frame on the screen's thread in loose
mode instead, which keeps only the latest buttons and the newest touch sample.
While HOME has the foreground the thread waits on a gate and makes no passes, and the acquire opens it.
`PRESENT_PARK=0` leaves it polling through HOME. The acquire logs `present: GamePad reader, HOME had the
foreground N ms, M passes made in it, parking on`.

Each sample of a read gets its own time: the newest the read's, and each older one
`GAMEPAD_SAMPLE_MS` (5.56) before the one after it, kept after the last read's newest. Touch then
goes through a track (`GamePadTouch.h`, nothing of the console's in it) before it becomes events:

- An axis VPAD marks invalid takes the last valid value of that axis in the touch, and a sample with
  both invalid is dropped.
- The first sample after touch-down is dropped when it's over 30 px from both of the next two, a
  resistive panel's contact settling. Down waits for those two, about 11 ms.
- Points are clamped to 0..853 by 0..479.
- A 3-sample median takes out single-sample spikes, then a 1-euro filter (Casiez, Roussel and Vogel)
  takes out the shake of a held stylus while letting a fast one through: its cutoff is 1.5 Hz plus
  0.04 for every px/s the stylus moves. `GAMEPAD_MEDIAN=0` puts a spike gate where the median is: a
  sample more than `GAMEPAD_GATE_PX` from the last one kept is held for a slot, and goes through if
  the next sample is near it, and is dropped if the next is near the kept one. The gate trails the
  stylus less (3 px against 6 at 600 px/s, 4 against 12 at 1500) and shakes a little more when held
  (1.6 px against 1.4), and a stylus held before the lift now and then reads fast enough to glide.
- A lift carries the stylus's speed in px a 60 Hz frame (`TouchVelocity.h`): a least-squares line
  through the median's points of the last 30 ms with their own times, 0 when the filtered point sat
  within 2 px for the 40 ms before the lift, and leaving out a last sample whose validity flickered.
  The median's points rather than the filtered ones, since the filter's lag at the start of a quick
  flick takes a quarter off its speed.

Moves and taps go by the filtered points. The last 32 touched samples, raw and filtered with their
times, stay in a ring that `recentTouches()` copies out, for code that wants every point rather than
the coalesced events.

| Name | Values | Default | What it does |
|---|---|---|---|
| `GAMEPAD_TIGHT` | 0 or 1 | 1 | 0 reads in loose mode once a frame. `VPAD_TIGHT` is its old name and still works |
| `GAMEPAD_SAMPLE_MS` | ms | 5.56 | The time between two samples of one read |
| `GAMEPAD_SETTLE` | 0 or 1 | 1 | 0 keeps the first sample of a touch whatever it is |
| `GAMEPAD_FILTER` | 0 or 1 | 1 | 0 passes points through with no median and no 1-euro filter |
| `GAMEPAD_MEDIAN` | 0 or 1 | 1 | 0 takes out spikes with the gate instead of the 3-sample median. The lift speed still goes through the median's points |
| `GAMEPAD_GATE_PX` | px | 40 | With `GAMEPAD_MEDIAN=0`, how far a sample can be from the last kept one before it's held a slot |
| `GAMEPAD_FILTER_MINCUTOFF` | Hz | 1.5 | The 1-euro filter's cutoff for a still stylus. Lower holds steadier and lags more when slow |
| `GAMEPAD_FILTER_BETA` | per px/s, 0 up | 0.04 | How fast the cutoff rises with speed. Higher lags less on a fast line and shakes more when slow |
| `GAMEPAD_VELOCITY_MS` | ms | 30 | How far back the lift speed's line goes. Stock's glide starts at the finger's last frame, so a short window lets a lift that slows or rests glide less. Longer is steadier through noise (40 is the first to try) |
| `GAMEPAD_DRAG_SCROLL` | 0 or 1 | 1 | 0 hands every touch to the page as the mouse, down, moves and up, with no scrolling |
| `GAMEPAD_AXIS_LOCK` | 0 or 1 | 1 | 0 lets a drag go any way. On, a drag stays on an axis until the finger goes 26 px off it when its first move past the slop went over 1.25 times as far along that axis as across it (within 38.7° of it), with under 13 px across |
| `GAMEPAD_TAP_SLOP` | px, 1 to 60 | 13 | How far a touch goes before it's a drag and not a tap or a long press. 20 is the one to try if a stylus tap that wanders keeps turning into a drag |
| `GAMEPAD_SCROLL_INDICATORS` | 0 or 1 | 1 | 0 leaves the scroll indicators off, in the apps that draw them |
| `GAMEPAD_WHEEL_AT_TOUCH` | 0 or 1 | 1 | 0 scrolls the page itself rather than whatever scrolls under the finger |
| `GAMEPAD_BUSY_LOOP_MS` | 0 to 33 | 16 | The engine loop's floor while a finger is down or a glide runs. 0 keeps 33 throughout |

`present/GamePadGestures.h` and `present/PageGestures.h` turn those touches into what a page gets,
with the stock browser's numbers: a touch that moves more than 13 px on either axis is a drag, which
scrolls the page from there and 1:1 with the finger, and anything less is a tap, a press and a
release where it went down, sent as the finger lifts. A hold of 525 ms is a long press, and two taps
within 250 ms and 30 px are a double tap. A drag let go of glides on at the lift speed, slowing by
0.94 a frame until it's under 3 px a frame, and stops at the end of the page with no rubber band. An
element with `touch-action: none` or `data-gamepad-raw`, or anything inside one, gets the touch as
the mouse as before. A `gestures:` line in the log has the switches at the start and the counts every
10 s with touches in them.

An app can set two more. `GestureSettings::keepFirstMove` scrolls the move that takes a drag past
the slop by what it went past the slop, so a first move that arrives in one lump from a busy loop
pass isn't dropped. Off, that whole move is the slop. `PageGestures::Options::logDrags` adds a
`gestures: drag of` line for each drag once it and its glide are over: how far the finger went on the
GamePad and how long it took, the lift speed, whether it glided and how far, how many of the drag's
and the glide's scrolls the page took, the biggest single step in view pixels, and the loop passes
from the touch to the end with the longest and the mean gap, which is about the page's frame time.
ConnectU sets both, and the other apps neither.

To tune the filter, hold the stylus still and lower `GAMEPAD_FILTER_MINCUTOFF` until the point stops
shaking, then draw quick straight lines and raise `GAMEPAD_FILTER_BETA` until the point stops
trailing the stylus.

The system log gets:

    GamePadInput: GAMEPAD_TIGHT=(unset), tight mode from the next frame
    GamePadInput: samples 5.56 ms apart, settle on, filter on (median, mincutoff 1.500 Hz, beta 0.0400), velocity over 30 ms
    GamePadInput: tight mode on, VPAD says 1
    GamePadInput: tight N reads, M samples in T ms while touched
    GamePadInput: tight, 10 s: R reads, S samples, T touched, F full, E empty, P presses, P releases, M mismatches, N errors (last C), worst gap G ms

The touched line comes once a second while the screen is touched, and as a touch lifts unless one
came in the last second, so M against T gives the panel's real rate. The count line comes every 10 s in both modes. A full read
came back with all 16, so older samples may have gone unread. Mismatches are samples whose `trigger`
or `release` isn't what `hold` against the sample before says, since nothing public says which one
VPAD means per sample in tight mode. The page gets its edges from `hold`. The error is VPADRead's
code: -2 no GamePad, -4 busy, -5 not set up.

`make gamepad-feeder-test` runs the feeder on the Mac with recorded button sequences through a model
of VPAD's 16-sample ring, and the touch cases: each sample's time, validity, settling and the clamp.
`make gamepad-touch-test` runs the filter and the lift speed on synthetic stylus traces: a held point
with 4 px of noise, a fast line, a spike, and lifts at a steady speed, slowing, through noise, after
a stop and with a flicker. `make gamepad-replay` builds `build/gamepad-feeder/gamepad-replay`, which
runs a trace through the reader's timing and the whole track and prints the points, the filtered
points and the lift speed next to the finger's. Its traces are the Cemu gesture battery's finger
paths with 180 Hz noise on top (`--gesture NAME`, `--all` for a table over seeds, `--list`), or a
recorded one (`--trace FILE`, lines of `ms,touched,validity,x,y`). It takes the `GAMEPAD_` switches
from its environment, so filter settings can be tried on the Mac first.
`make gamepad-golden-test` is the golden replay, with the default settings and fixed noise seeds: held
shake under 1.5 px, the lag at 600 and 1500 px/s, the flick's lift speed within 10 percent of the
finger's, lifts after a stop or a hold, and the lift speed of 17 finger paths against what the stock
browser did on the same paths (`reference/tools/gesture-battery/stock-release.csv`). Every change to
`GamePadTouch.h` or `TouchVelocity.h` runs it in CI.

## The compositor

WebCore can composite a page: it splits the page into layers, Cairo paints each one once into a
texture, and from then on the GPU moves, fades, clips and filters them. Its compositor,
TextureMapper, is built into the engine (`USE_TEXTURE_MAPPER`) with GraphicsLayerTextureMapper's
layer tree, which runs in one process the way WebKitLegacy does.

Each layer's backing store is tiles 512 px on a side at most, each with a texture the tile's full
size. A composite works out where every layer lands first, animations included, and paints only
the tiles near the view: the view with a view's width and height more on every side, mapped into
the layer. Tiles away from it give their textures back, so a long page holds a few screens of them
rather than all of itself. A tile that comes near with no texture, is new, or had its rect changed
along with its layer's size gets painted whole whatever's dirty, and the rest get what's dirty in
them. WebCore marks a whole layer dirty when its size changes, and a layer bigger than a tile skips
that here, the way tiled layers do on WebKit's other ports, so a document that grows as it loads
only has its edge tiles painted again. A layer inside a flattened 3D subtree or with a transform
that isn't affine, masks and replicas, and a layer with a replica or filters or under one, get all
of their tiles painted, since a reflection or a blur can show tiles away from the view.

The tiles in the view get painted first, every layer's, then the ones near it, one at a time while
the composite's paint is under 30 ms, and always at least one. A tile near the view that doesn't
get its turn keeps what changed in it and waits, and the View composites again until none wait, so
a page that keeps repainting in the view, a spinner or a chat, still gets one near tile painted in
every composite. A tile that moves into the view gets
painted in the composite that draws it there, with whatever changed while it waited, so what's on
screen is never stale. The first screen of a page paints the tiles in the view and one near it
before it shows. `WEBKIT_PAINT_VISIBLE_FIRST=0` in an app's `env.txt` paints every near tile in
the same composite again.

An element that scrolls its overflow gets its contents on a layer of their own while the page
composites, and a scroll moves that layer through its container's bounds origin rather than
painting the element's box again, so a step paints only the tiles it brings near the view. WebCore
hands a user's scroll to a scrolling thread on other ports; there's none here, so both kinds of
scroll move the layer right away.

Cairo paints each tile straight into its texture's memory: the GL layer waits for the GPU to be
done with the texture, copies a tiled one into linear memory first, and hands back its pixels and
pitch. The rect being painted gets cleared, painted, and flushed out of the data cache in one range
from its first row to its last, and nothing else in the texture changes. The texture holds Cairo's byte order and the shader swaps
the channels, the same as for a copy. `WEBKIT_PAINT_IN_PLACE=0` in `env.txt` has Cairo paint each
tile into a buffer of its own instead, which then gets copied into the texture, the way it goes for
a texture the GL layer has no room to untile. The engine logs which of the two switches are on when
compositing starts.

Two paint workers replay tiles next to the engine thread: one at priority 26 on core 0 and one at
27 on core 2, under the player's audio, decode and trace threads and the engine's own. Each pass
over the layers (the tiles in the view, then the ones near it) puts its paints in place off to the
end of the pass. Then the engine thread either paints them itself or walks each tile again in
pieces of at most 256 by 256, records each piece, and posts the ones of 16k pixels and up to the
workers, which clear, replay and flush them. It replays the small ones and whatever nobody took,
and waits for the rest before the textures get drawn. A tile at a contents scale other than 1 goes
to the workers too, since the replay applies the scale the way a direct paint would, and
`WEBKIT_PAINT_SCALED=0` keeps those on the engine thread. Each recorded path is a copy of its own,
so a worker never touches the page's. While a player plays one worker helps, the one on core 2, and
before each piece it waits a millisecond at a time while the player's audio is under 100 ms queued
or it has fewer than two pictures ready, going ahead once it has waited 8 ms and the engine thread
is waiting on it. A tuner keeps a running ns-a-pixel average for each way and four sizes of pass,
takes the faster, and tries the other one pass in ten. A breaker watches the player's underruns and
dropped pictures: more of them in the 5 s after the workers painted than the rate without them
gives turns the workers off for 30 s, then 60 s, up to 5 min, and logs `paint: workers off for N s
(underruns +A, drops +D)`. It leaves the first 10 s of playback alone until it has a rate to go by.
HOME parks the workers and getting the foreground back lets them go on.

`WEBKIT_PAINT_THREADS` in `env.txt` is `auto` without it, `0` for the engine thread alone, and `1`
or `2` for that many workers on every pass of 16k pixels and up. `WEBKIT_PAINT_BREAKER=0` turns the
breaker off, and `WEBKIT_PAINT_VERIFY=1` replays each piece again on the engine thread into a
buffer of its own, paints it directly there too, and logs `paint verify:` with the piece, its layer
and its scale when either differs. The engine logs them when compositing starts, and webtest logs a
`paint threads:` line every 10 s: the passes each way with their ns a pixel, the pieces and how
many ran on the workers, the recording, replay and glyph time, the font lock's wait and its share
of the replay, the join's wait and its share while a player plays, the engine thread's own font
lock waits, the workers' hold-offs for the player, the verify counts, the breaker, and the tuner's
averages by size.

`WEBKIT_PAINT_SPLIT=1` in an app's `env.txt` times each tile's paint in parts: making the buffer
(clearing the rect, painting in place),
walking the layer's render tree and painting it, and the texture write. `WEBKIT_PAINT_SPLIT=record`
has Cairo's OperationRecorder record each tile at scale 1 instead, then replays the recording into the same
buffer or texture on the same thread, timing the recording, the replay and the replay's glyph runs, which hold
WebCore's one FreeType lock, and counting the operations. Both are off without it, and the engine
logs which one is on when compositing starts. `View::lastCompositeCosts()` has the parts. The
texture writes get timed either way, four clock reads each: waiting for the GPU or untiling,
copying the rows (none, in place) and flushing them. It counts the tiles painted in place too, and
the tiles painted in the view, near it, and left waiting. The recorder fills an inset shadow with the state's fill color,
the way a direct paint does, and takes only a device scale of 1, which is all the console has.

A View that doesn't composite paints into one surface the size of the view, and WebCore's
invalidations mark 64-pixel tiles of it that `paint()` paints again and hands the app to copy. A
scroll of the page paints every tile again. With `WEBKIT_SCROLL_BLIT=1` in `env.txt` it moves the
pixels already there instead, at the start of the next `paint()`, and paints only the band the move
uncovered and what WebCore invalidates around it, which covers fixed elements where they were and
where they are. The app still copies the whole view. A page with a fixed background takes WebCore's
slow scroll and paints everything either way. The engine logs `web: scroll blit on` or `off` the
first time a page paints. Set to any value, the switch also has the engine log `web: painted page`
every 10 s: the paints, the scroll moves, the pixels painted and the time it took, so
`WEBKIT_SCROLL_BLIT=0` gives the same counts without the move.

A View composites with `setCompositing(true)`, once the app has started the GL layer below with
`Biscotti::startCompositing`, and paints everything into one surface otherwise. Compositing
forces layers on for the whole page, the root included, and every reason WebCore has for an element
to get a layer of its own counts: transforms, animations, fixed position, video and the rest.
`View::composite()` takes `paint()`'s place. It lays out, runs the rendering update, has Cairo paint
the layers that changed, and has TextureMapper put them together into the next of two textures the
View's size, which share one depth and stencil buffer. It draws only when something changed or an
animation is running, and only once the screen has shown the last texture it drew, so the other one
is free. `View::textureShown` passes on the GX2 timestamp each frame that showed a texture is done
at, and a composite waits for that before drawing into the texture again.

The page's see-through box for video gets a composited layer of its own while the page composites.
When TextureMapper draws that layer, it first clears the box's content out of everything drawn under
it, through the layer's transform and clip and by its opacity, then draws the layer, whose own
painting clears the box too. Anything over the box draws over it as usual. The box it cleared, in
view pixels, is where the video goes, so `View::videoRect()` follows animations the GPU runs. Video
stays a plane the screen draws at vsync, since the page composites far less often than that. Inside
a group drawn apart first (a parent with opacity whose composited children overlap, a filter, a
mask) the clear only reaches the group, and no video shows there.

TextureMapper draws with OpenGL ES 2, and the console has GX2, so the port has a GL layer over it
(`WebCore/platform/graphics/wiiu/GLESWiiU.cpp`) with the part of GLES 2 that TextureMapper calls:
textures, framebuffers with depth and stencil, vertex buffers, blending, the scissor and stencil
tests, clears, and programs with their uniforms. GL state stays on the CPU, and a draw sends GX2
whatever of it changed. Textures are 32-bit RGBA and get their memory when something first needs
it: tiled when the GPU draws into them first, which it does faster, and linear when the CPU writes
them first, so an upload is a plain copy. Depth and stencil live in GX2 depth buffers, 24 bits and
8. Clears get drawn as a quad, which keeps the scissor box and the write masks on them the way GL
has it.
What the GPU still reads is kept track of by batch, from one of the layer's flushes to the next: a
CPU write to a texture or a buffer the GPU isn't done with waits for it, and memory gets freed once
the batch that last used it is done. The layer holds the screen's GPU lock around what it sends
and keeps a context state of its own. GL puts a framebuffer's first row at the bottom of clip space
and GX2 puts it at the top, so the vertex shaders flip y at the end, and everything else stays the
way GL has it.

There's no GLSL compiler on the console. TextureMapper writes its shaders at run time from 26
option bits, so `make glshaders`, which `make wiiu` runs, takes those templates and the order
TextureMapper puts them together in straight from the WebKit tree. It writes the sources for every
set of options TextureMapper's draws ask for, 224 of them, plus the GL layer's own two for clears
and copies, compiles each pair with CafeGLSL, and puts them in `build/glshaders/shaders.bin`, about 900 KiB,
which WebCore embeds. The GL layer finds a program by the hash of its two sources. A source that
isn't there leaves that draw out and says so in the system log, and `glshaders/build.py` stops the
build when TextureMapper starts putting its sources together some other way.

## The screensaver

`present/Idle.h` is the idle manager and `present/IdleScreen` puts it on the console. After
`IDLE_SCREENSAVER_SECONDS` with no input, both screens go black with one app asset on each, a
quarter of the screen's width inside a 5 percent safe area, at 70 percent brightness. It fades in
and out over about 1 s and moves to a new place every `IDLE_SCREENSAVER_MOVE_SECONDS`, never the
place it was at and never partly off the screen. The page keeps running under it and audio keeps
playing. While it's up the screen sends only its two quads, and a frame where nothing moved or
faded goes to the GPU not at all.

What counts as input: GamePad buttons, touch, sticks past 30 percent and motion, Wii Remote
presses and the pointer moving 1 percent of the screen, the keyboard, and HOME. The press or touch
that ends the screensaver goes nowhere else, and neither do the samples after it until everything
is let go. Motion wakes it and goes through as usual. Motion means 3 samples in a row turning
faster than 18 degrees a second, or 0.12 g off the GamePad's resting pull, which a GamePad on a
table or in still hands stays under and a pickup goes over. Phone commands count only with
`IDLE_PHONE_COMMANDS_WAKE=1`. Timers, page scripts and the network never count.

A video holds it off while one plays, prepares, buffers or seeks and its position moves. One that
sits 30 s in any of those with no progress counts as stopped, and so does one paused for more than
20 frames, ended, failed or never started. Audio with no video doesn't hold it off. A video that
starts playing ends the screensaver. HOME takes it down and starts the wait again on the way back.

Dimming is the system's. The apps draw no dim of their own and leave the Energy Saver settings as
they are, and ScreenWake only puts auto power-down in video mode while a video plays, the way the
stock browser does. `IDLE_APD=keep` turns auto power-down off while the screensaver shows and audio
plays, and back on after, when the setting is on.

Each app names what it shows: TwitchU its wordmark and LitefinU its lockup with `showImage`, Biscotti Web the date and time with `showClock` (asked for its text once a second while it's up, drawn again when the text changes), and
Spotify ConnectU the now playing card with `showCard`. The card has the album art, the title,
artist and album cut to fit, and the logo under them, or a dark tile with the logo when nothing is
playing. The page sets it with `window.wiiu.idle.setCard`, the art loads once a track, and a new
track fades in where the card is without waking the screen.

| Switch | Values | What it does |
| --- | --- | --- |
| `IDLE` | `0`, `1` | The screensaver. On for TwitchU, LitefinU, Spotify ConnectU and RedditU, off for Biscotti Web. |
| `IDLE_SCREENSAVER_SECONDS` | 5 to 86400, default 900, 1800 in Biscotti Web | Seconds with no input before it comes up. |
| `IDLE_SCREENSAVER_MOVE_SECONDS` | 2 to 3600, default 30 | Seconds between moves. |
| `IDLE_PHONE_COMMANDS_WAKE` | `0`, `1`, default `0` | Whether a command from the phone counts as input. |
| `IDLE_APD` | `system`, `keep`, default `system` | `keep` holds auto power-down off while the screensaver shows and audio plays. |
| `IDLE_ART_MAX_PIXELS` | 65536 to 33554432, default 4194304 | The most pixels the card's artwork may have once decoded. A bigger picture is refused and the card keeps its placeholder, with the reason in the log. A JPEG's own size is capped at 33554432 pixels whatever this says. `IDLE_ART_MAX_PIXELS=2097152` halves it. |

Artwork loads over http or https only, redirects included. The log says `idle: IDLE=1 ...` with every switch at the start, `idle: card art didn't load (curl, HTTP, bytes, reason)` when the art is refused or can't be read, `idle: screensaver on at x,y on
the TV, x,y on the GamePad`, `idle: moved to ...`, `idle: woke by <input>`, with the turn rate and
pull for motion, `idle: held off by video <player>`, and `idle: video <player> buffering 30 s with
no progress, counts as stopped`. `make idle-test` runs the manager on a made-up clock, and
`make idle-render` draws the screensaver and the card on the Mac.

## Wii Remotes and the Pro Controller

Apps on the engine take up to four Wii Remotes, with or without a Nunchuk or a Classic Controller,
and Wii U Pro Controllers, next to the GamePad. Every controller drives the same keys:

| | Wii Remote | with a Nunchuk | Classic Controller | Pro Controller |
|---|---|---|---|---|
| Move | D-pad | stick or D-pad | D-pad or left stick | D-pad or left stick |
| Select | A or 2 | A or Z | A | A |
| Back | B or 1 | B or C | B | B |
| Play / pause | + | + | + | + |
| Info | - | - | - | - |
| Rewind / fast-forward | | 1 / 2 | | |
| Page up / down | | | L / R or right stick | L / R or right stick |
| Home / end | | | ZL / ZR | ZL / ZR |
| Red / green | | | X / Y | X / Y |
| Yellow / blue | | | | stick clicks |

On the on-screen keyboard a Wii Remote points at the keys and A presses one, the same way it does on a page, and a Pro or Classic Controller moves with its sticks and D-pad. `WIIMOTE_KEYBOARD=0` leaves the keyboard to the GamePad.

HOME is always the system's. Holding a direction moves again after 750 ms, then every 250 ms, as in
the console's browser.

Point a Wii Remote at the sensor bar and move it, and a pointer shows on the TV. A or 2 clicks where
it points, and holding A while moving drags the page. Any D-pad press hides the pointer and goes back
to moving focus. With two remotes pointing, the one that moves takes the pointer, and every remote's
buttons still work. Holding a remote sideways turns its D-pad with it. Pressing HOME drops the remote
for about 4.5 s; it shows as reconnecting for up to 5.5 s before it counts as gone. The pointer gets
the browser's jitter filter, so it holds still when the hand does, and the sticks are clamped to
their gate.

The remote buzzes like the Wii U Menu. There is one pattern: 12 frames at 60 a second with the bits 1011,
which is on 33 ms, off 17 ms, on 17 ms, then quiet until 200 ms are up. It starts on the first frame the
pointer is over something that takes a click, and not again until the pointer has left it and gone
back (or onto another one). A new one is dropped while the last is still running, so they are never
closer than 200 ms. Clicking A doesn't buzz, the way the Menu doesn't. Only Wii Remote channels buzz:
the GamePad never goes through this call, and a Pro Controller is skipped and counted, since the Menu
doesn't buzz it either and it hasn't been measured through `WPADControlMotor`. A remote that connects
(or comes back from HOME) gets a longer buzz, a duty of 0.8 for 10 frames. An app can also send its own
(`select`, `error`, or its own pattern or on time), never while a video plays, and a pulse that starts
while another runs only goes through when it's a stronger kind. Nothing runs longer than 12 frames
or 200 ms on. The motor stops at HOME, when the remote drops and when the app exits. The HOME Menu's
Rumble setting is read with `WPADIsMotorEnabled` at start and after each HOME, and nothing buzzes
while it's off. The player LEDs are left to the system unless `WIIMOTE_LED=1`, and a remote whose
battery runs low (one bar) tells the app once.

Speaker: the HOME Menu plays its connect sound on a remote's own speaker, one semitone higher for each
channel, and holds the speaker volume setting. The browser and the Wii U Menu play nothing on a
remote's speaker, and by default neither does an app: every UI sound goes to the TV alone. An app
can send any of its UI sounds to a remote's speaker, the TV or both (`AppSounds::setRoute`), to a
channel, the remote holding the pointer, the remote whose press caused the sound, or every remote.
The sound plays on an AX voice whose remote mix (`AXSetVoiceDeviceMix` with the controller device,
then `AXSetVoiceRmtOn`) puts it in AX's remote output at 6000 samples a second, and a pump thread
(row `WIIMOTE_SPEAKER`, core 0, which reads nothing from AX until `AXIsInit` says it is up and logs `AX isn't initialized, the pump waits for it` once, then `AX is up after N passes`) takes 40 samples at a time from there into each remote's line of 4
packets, and sends the oldest whenever `WPADCanSendStreamData` says the remote can take one, every
1 ms while a sound plays and every 3 ms otherwise. Each packet is encoded with `WENCGetEncodeData` as
it goes, 20 bytes to `WPADSendStreamData`, so a busy remote delays the sound by a packet or two
instead of cutting holes in it, and WENC stays in step with the remote's decoder. Each sound ends
with a log line of its packets, the ones a full line dropped, the busy steps and the longest wait. The speakers only turn on once an app asks for
a remote sound, and turn off at HOME, when a remote drops and at stop. The volume is the HOME Menu's
setting, read with `WPADGetSpeakerVolume` and never set; at 0 the speakers stay off. On top of it an
app has a gain from 0 to 1 (`WiimoteInput::setSpeakerGain`), a mute (`setSpeakerMuted`) and a mute
while a video plays (`setSpeakerMuteForMedia`, which a video starting and stopping in a page also sets through `setMediaPlaying`). With no remote speaker on, a sound meant for one
plays on the TV instead, unless the app muted the remotes. All of this needs `WIIMOTE_SPEAKER=1`: the
speaker is off by default, `window.wiiu.input` reports no remote speaker (`speakers()` is empty) and
the log says `WiimoteSpeaker: WIIMOTE_SPEAKER=0 (the default, ...)` at start. `WIIMOTE_SPEAKER_CONNECT=1` plays the
app's connect sound (`check` unless the app picks another) on a remote's speaker when it connects
while the app runs, a semitone higher for each channel like the HOME Menu, and never for remotes
that were there at start or come back after HOME.

Each remote that points gets the browser's hand cursor in its player color, the closed hand while A
is held. A hand that sits still goes faint at half of `WIIMOTE_CURSOR_HIDE` and goes away at it. The
TV shows the hand and the GamePad its shadow, where the page is. A remote with a MotionPlus (built in
or plugged on) has it turned on, and when the pointer loses the sensor bar the gyro keeps it moving
for a moment. Holding 1 and 2 together for half a second turns tilt scrolling on: tip the remote
forward or back to scroll down or up, roll it to scroll sideways, and hold 1 and 2 again to turn it
off. With tilt scrolling around, 1 or 2 pressed alone goes out 80 ms late.

`env.txt` switches:

| switch | default | what |
|---|---|---|
| `WIIMOTE` | 1 | 0 leaves Wii Remotes and Pro Controllers alone |
| `WIIMOTE_GRIP` | auto | `upright` or `sideways` fixes how the remote is held, `auto` reads it from the remote's tilt |
| `WIIMOTE_POINTER` | 1 | 0 never shows a pointer, buttons only |
| `WIIMOTE_CHORDS` | 0 | 1 makes B plus left or right rewind and fast-forward and B plus down or up skip items (C plus left or right with a Nunchuk). B then sends Back when let go instead of when pressed |
| `WIIMOTE_SENSOR_BAR` | auto | `auto` turns on the GamePad's own sensor bar at start and after HOME, 0 leaves it alone |
| `WIIMOTE_POINTER_MAP` | -1.495,2.380,-1.883,0.922 | where the TV picture's left, right, top and bottom edges are in the remote's pointer range, for a pointer that doesn't reach an edge or runs off one |
| `WIIMOTE_REPEAT` | 750,250 | a held direction's first repeat and the time between the rest, in ms |
| `WIIMOTE_POINTER_PLAY` | 0.05 | the pointer's jitter filter (`KPADSetPosParam`'s play radius), 0 for the raw pointer, `menu` for the Wii U Menu's 0.06 and `browser` for 0.05 |
| `WIIMOTE_CROSS_CLAMP` | 1 | 0 leaves Nunchuk, Classic and Pro sticks unclamped |
| `WIIMOTE_BALANCE_BOARD` | 0 | 1 lets a Balance Board connect (WPADEnableWBC). Reserved: nothing reads its weight data yet |
| `WIIMOTE_RUMBLE` | 1 | 0 never runs a remote's motor |
| `WIIMOTE_RUMBLE_HOVER` | 1 | 0 stops the pattern when the pointer goes onto something, so the app sends its own |
| `WIIMOTE_RUMBLE_SELECT` | 0 | 1 buzzes on a click on something that takes one, which the Menu never does |
| `WIIMOTE_RUMBLE_CONNECT` | 1 | 0 leaves out the longer buzz when a remote connects |
| `WIIMOTE_RUMBLE_SETTING` | 1 | 0 sends pulses even when the HOME Menu's Rumble setting is off |
| `WIIMOTE_SPEAKER` | 0 | 1 turns the remote speakers on. Off, none turns on, no pump thread starts, the AX remote mix isn't used, and a page's remote-only sound is dropped with one log line (one meant for both plays on the TV) |
| `WIIMOTE_SPEAKER_CONNECT` | 0 | 1 plays the app's connect sound on a remote's speaker when it connects while the app runs |
| `WIIMOTE_SPEAKER_SOURCE` | ax | `pcm` sends the app's own copy of each sound, resampled to 6000 Hz, instead of AX's remote output |
| `WIIMOTE_SPEAKER_LEAD` | 1 | 2 to 4 holds a sound's first packet until that many are in line, so the remote starts with some ahead |
| `WIIMOTE_LED` | 0 | 1 lights each remote's player LED for its channel at connect and after HOME |
| `WIIMOTE_LOW_BATTERY` | 1 | the battery level, 0 to 3 of 4, at or under which the app hears about it once, `off` for never |
| `WIIMOTE_CURSORS` | one | `one` draws the hand of the remote that has the pointer, `all` every remote's that points, `off` none |
| `WIIMOTE_CURSOR_HIDE` | 4 | seconds a still hand stays before it goes, faint from half of that, 0 for never |
| `WIIMOTE_MOTIONPLUS` | 1 | 0 leaves MotionPlus off |
| `WIIMOTE_MPLS_HOLD` | 300 | ms the gyro keeps the pointer moving after the sensor bar is lost, 0 for none |
| `WIIMOTE_TILT_SCROLL` | 1 | 0 never scrolls by tilt, and 1 and 2 go out at once |
| `WIIMOTE_TILT_CHORD` | 1+2 | the two buttons held together that turn tilt scrolling on and off, from `a`, `b`, `1`, `2`, `plus`, `minus`, `z` and `c` |
| `WIIMOTE_TILT_HOLD` | 500 | ms the pair is held before tilt scrolling turns on or off |
| `WIIMOTE_TILT_GYRO` | 1 | 0 reads the tilt from the accelerometer alone, even with MotionPlus on |
| `WIIMOTE_CALIBRATION` | 1 | 0 neither reads the saved pointer calibration nor opens the calibration screen |
| `WIIMOTE_KEYBOARD` | 1 | 0 leaves the on-screen keyboard to the GamePad. On, a Wii Remote points at the keyboard and presses its keys with A, and a Pro Controller moves and presses with its sticks and buttons |
| `WIIMOTE_BATTERY_ICON` | 0 | 1 draws a small battery glyph per connected Wii Remote in the TV's top right corner (player strip, four bars: red at 0 and 1, yellow at 2, green at 3 and 4, blue while charging) |

In the apps, `present/AppRemotes.h` does the wiring: the main thread makes `AppRemotes` after env.txt
and the GamePad, which starts the remotes and draws the hands on both screens, and the engine thread's
`RemotesPage` hands the page `window.wiiu.input` and turns each loop's remote events into the page's
pointer, scroll and the GamePad buttons they stand for (`present/WiimotePage.h`). Moves go to the page
once a loop, at the last place. A thing under the hand buzzes once it has been the answer on two checks at least 80 ms apart, and
the hand has moved 4 view pixels or more from the last place the old target answered, so a hand
shaking across an edge doesn't buzz; the count line says how many changes that held. `make
wiimote-chain-test` runs synthetic KPAD samples through the logic and `WiimotePage.h` into a fake view:
still, long and ten presses, a drag, a hidden hand, HOME and a 12 s drop, two remotes.
Remote input wakes the screensaver, and the press that wakes it goes no further. `add_wiimote` in
`present/wiimote.cmake` links it. The log says `WiimoteInput: ...` at start, at each connect and drop,
and every 10 s with counts.

Holding - and + together on a Wii Remote for 3 seconds opens the pointer calibration: a cross shows
near each corner of the TV picture in turn, point at its middle and press A, B cancels. The four
readings set where the picture's edges are, and the result is saved as `wiimote-calibration.txt` in
the app's folder on the SD and read at the next start. `WIIMOTE_POINTER_MAP` in env.txt wins over the
saved file. A green frame means it took, a red one that the points were too close together.

The logic is `present/WiimoteLogic.h` and `present/WiimoteMaps.h`, with no console code in them;
`make wiimote-logic-test` runs it on the Mac against sample streams shaped like kpadtest's console
runs.

`present/WiimoteInput.h` is what an app makes to use it: `start()` after env.txt is read, then
`take()` once a frame for the events, with `info()`, `analog()`, `buttons()` and `pointer()` for
the rest. For the motor, `setHitTest()` before `start()` takes a function that says what's under
the pointer (0 for nothing that takes a click), or the app calls `hover()` with it whenever it knows;
either way a `Hover` event goes out on each change. `rumble()` sends a pulse, `setMediaPlaying()`
holds them back while a video plays. `LowBattery` comes as an event. The pulses and the gate are
`present/WiimoteRumble.h`, and `make wiimote-rumble-test` runs them on a fake clock.
`pointerState()` says what each channel's hand shows, and `present/WiimoteCursorLayer.h` draws the
hands with `Screen`: the app loads `NativeAssets` with `DpdCursor` in its layouts and calls
`update()` once a frame. MotionPlus, the gyro hold and tilt scrolling are `present/WiimoteMotion.h`,
the hands' look and pieces `present/WiimoteCursor.h`, and `make wiimote-cursor-test` runs them on a
fake clock. It turns on Pro Controller support, starts KPAD with four channels and runs two threads
from the thread table, `WIIMOTE_INPUT` (reads every 5 ms) and `WIIMOTE_INFO` (the slow
`WPADGetInfo` calls for battery). While HOME has the foreground neither reads, and after it
everything held goes up and the remotes are probed again. The GamePad's sensor bar is turned on at
start and after HOME unless `WIIMOTE_SENSOR_BAR=0`. It needs VPAD initialized first, since the
sensor bar call is VPAD's. `make wiimote-input-test` runs the reader against a fake KPAD on the Mac, and `make
wiimote-syntax` compiles the console file and `wiimotetest` with devkitPPC's compiler, nothing
linked.

## Native assets

`present/NativeAssets.h` reads the console browser's own look at run time: layout textures,
the UI sounds, `Skin.dat`, `UserCss.dat`, `error.html`, `AudioOnly.gtx`, the bookmark favicon and
the Mii body models, each by name. None of those files are in the repo or in any package. An app
picks one source at start, as one value:

- **Title**: the browser title the console has, US `1001210a`, then EU `1001220a`, then JP
  `1001200a`. `present/TitleFiles.cpp` opens it on its own FS client unlocked through libmocha,
  reads each file whole through a 64 KiB bounce buffer with a cap for every file, and deletes the
  client once loading is done. When libmocha won't start it reads the same paths as plain files,
  64 KiB a call, with the same caps. That's how Cemu's copy of the title is reached.
- **Packed**: a folder laid out like an app's content (`ui/layouts/<Layout>/timg/*.bflim`,
  `browser/Skin.dat`, `browser/sounds.bin`, `mediaplayer/AudioOnly.gtx` and so on), in the wuhb or
  on the SD card.
- **Auto**: the title, and the packed folder for any kind of asset the title didn't give.

What neither has is "not found", and the app draws without it. `initial.oma` and `preload.oma`
are inflated with a 64 MiB cap and their SARC archives read by entry name. A texture is named
after its layout file, with `_2` on the second archive of a layout with the same name. The sounds
are rendered from `wiiu_surf.bfsar` into mono 16-bit clips at load, sequences and all, the same
samples the kit's `sound_pack.py` makes. A system without the title gets the packed folder or the
plain look.

The log lines, all starting with `assets:`:

    title 1001210a (US) through plain files   the title used, the route (mocha or plain), and before it the status of each one that failed
    no browser title (US -6, EU -6, JP -6)    none, so the plain look unless the packed folder has it
    title source off: libmocha didn't start (-17); plain files can't open ...   neither route opens
    title 1001210a preload.oma: 11475013 bytes inflated, 132 files, 94 archives, 1046 entries
    textures from title 1001210a, 632, 8052648 bytes, 77 ms   one a kind: source, count, bytes, ms
    skin not found (title 1001210a: browser/Skin.dat -6; packed: browser/Skin.dat missing)
    title files closed after 132 ms
    cache: 15 assets from the last read of the title, 8421376 bytes, 380 ms
    cache: not used, the title's files or the request changed

An app that calls `useCache` with what `freshCache()` gave it last time gets the title's assets from
those bytes: the key is the title id, the size of every title file the loader reads and the
request, so a title update or a different request reads the title again. A load that read the title
hands back a new cache to save, unless a title file that's there didn't read or didn't decode. The
cache is in the host's byte order, and the app does the file reading and writing.

Checks:

    make native-assets-test                    synthetic SARC, .oma and BFSAR archives, the title
                                               order, the sources, cut and corrupted archives, caps, the cache
    make native-assets-real-check TITLES=dir   a real copy of the title (dir holds 1001210a/content)
                                               against the kit in reference/, on the Mac only

### assetstest

`make assetstest` builds a console app that loads every kind of asset, logs each kind's source,
count, bytes and ms, draws the biggest texture it got as one quad on both screens through
`present/Screen`'s layer (a gray square without one), plays one UI sound and prints
`assetstest: done` before going back to the menu. The log goes to OSReport and
`sd:/wiiu/assetstest/results.txt`. `sd:/wiiu/assetstest/env.txt` takes:

    NATIVE_ASSETS=title          title, packed or auto (the default)
    NATIVE_ASSETS_PACKED=/vol/external01/wiiu/assetstest/packed/   the packed folder

### UI sounds

`present/AppSounds.h` gives an app the browser's UI sounds. It reads only the sound archive through
`NativeAssets`, from the browser title or a packed `browser/sounds.bin` in the app's content, takes
4 AX voices of its own and plays by action ([ui-sounds.md](ui-sounds.md) has the table): nothing
as a finger lands on something a tap presses (`touchOn` has no event), `decide` as it lifts there, `cancel` as it slides off, `select` for an arrow the page used,
`enter`, `back`, `scrollTick` and `scrollEnd` for page up and down, and the rest of the names in
window.wiiu.sound. `present/PageSounds.h` ties it to a View: the engine's `View::pressableAt` says
what a tap presses, `View::key`'s answer says whether a key did anything, and it answers
window.wiiu.sound for the page. Each sound rests 40 ms before it plays again, `select` 90 ms,
`scrollTick` 60 ms and `scrollEnd` 400 ms, nothing plays while ProcUI has the foreground released,
and the voices aren't the player's, so the release-stop and the video ring never see them.
`present/ui-sounds.cmake` adds it to an app's target. TwitchU, LitefinU and Connect use it, and
Biscotti Web plays the same archive, on its own switches, through `present/UiSoundBank.h` with its own triggers.

An app logs one line as it starts: `ui sounds: N of 21 from <source>, K KB, on 4 voices of their
own, volume P%`, `ui sounds: none, <why>, so silent` without the archive, or `ui sounds: off,
UI_SOUNDS=0`, or `ui sounds: off, UI_SOUNDS is unset and the default is off, UI_SOUNDS=1 turns them on` for an app with no Sounds switch. An app with one (RedditU, LitefinU) loads them with `ui sounds: held, ...` and its page turns them on with `window.wiiu.sound.mute(false)`, so the order is: UI_SOUNDS=0 off, UI_SOUNDS=1 on, otherwise the page's Sounds switch, off to start with. RedditU tells its page with `sounds=1`, `sounds=0` or `sounds=off` in its address (`AppSounds::pageQuery()`), and LitefinU with `soundsForced` in its overrides' config. While on, the first of each sound in a second logs `ui sounds: <name>, <event>, voice
V`. In the app's env.txt:

    UI_SOUNDS=1           the UI sounds and window.wiiu.sound, over the page's Sounds switch; off by default in the page apps
    UI_SOUNDS_VOLUME=40   0 to 100, the default 100

`make ui-sounds-test` checks the action table, the switches, the rests, the tap and key rules,
the tail fade, the routes and AppSounds over a fake AX on the Mac.

Key taps on the keyboard aren't UI sounds. The keyboard is the console's own (nn::swkbd), it plays them itself, and no switch, default, `UI_SOUNDS` or playback mute here reaches them. `make keyboard-taps-test` checks that.

With `AppSounds::setSpeakers(wiimotes.speakers())` each sound can go to a Wii Remote's speaker too
(see Wii Remotes). Every sound starts on the TV alone; `setRoute(action, {target, remote, channel})`
or `setRoutes()` change that, and `play(action, source)` takes the channel of the remote that
pressed. The first of each sound in a second also logs `, remotes 0xM` and `and the TV` when it
went to a remote. `make wiimote-speaker-test` runs the pump against a fake AX ring and padscore:
the speaker turning on, no answer, the packet cadence, AX's ring running dry and backing up, a
busy remote, one that drops, HOME, the system volume, the mutes and the connect sound.
