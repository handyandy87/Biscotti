# Test apps: controllers

## kpadtest

What KPAD and WPAD give an app: Wii Remotes, Nunchuks, Classic Controllers, Wii U Pro Controllers,
the IR pointer, pairing and the sensor bar. It reads channels 0 to 3 with `KPADReadEx` every frame
and logs, with the time in ms since start, each connect and disconnect (error, extension, data
format, `WPADGetInfo`), every button edge of the core buttons and of each extension with the pos
and acceleration at that moment, sticks and triggers, and once a second the pos, `posValid`, dist,
angle, sample rate and battery, with the min and max seen. HOME is logged from ProcUI's release and
acquire, and a thread keeps reading while the app is in the background, so the log shows what
KPAD returns before, during and after. KPAD isn't re-initialized after HOME unless L is pressed.

GamePad buttons: A the GamePad's own sensor bar on (`VPADSetSensorBar`), B off, a stick click
the `WPADSetSensorBar` calls on, the other stick off, X start sync, Y cancel sync, L KPAD re-init, R toggle
`WPADEnableURCC`, ZL sensor bar below or above the TV, ZR toggle `KPADEnableDPD`, + summary of the
min and max, - clear them. The TV and the GamePad show the four channels and the last log lines.
The calls wut's installed headers don't declare (sensor bar, sensor height, sync cancel) are
declared in `main.cpp` by their export names.

    make kpadtest
    sd:/wiiu/apps/kpadtest.wuhb
    sd:/wiiu/kpadtest/results.txt

## wiimotetest

`WiimoteInput` run the way an app runs it: the reader starts, and the app logs what comes out. Each
press, release and repeat as the action it became, the unified buttons held (stick directions
included) as they change, the pointer when valid, clicks, hides, scrolls, and the reader's own
lines for connects, drops, battery, grip and mode, with a count line every 10 s per channel and a
summary every 30 s. The TV and the GamePad show the pointer state, one block per channel and the
last log lines. The GamePad's buttons drive the remote's outputs on every connected channel: A, B
and X the hover pattern, the connect pulse and the error pulse, Y a raw pulse of 33, 50, 100 or 200 ms in turn, L a video
playing (rumble held back) or not, R the LEDs (each channel's own, all four, none), ZL the next rung
of the speaker ladder on the first remote, ZR the speaker volume for the next rung. Each rung is one
second of a 500 Hz tone: made and sent at 6000, 5000, 4000 and 3000 Hz (the one that matches a
phone's 500 Hz is the speaker's rate), then at 6000 Hz two packets ahead, with the motor on for the
middle half, with buttons-only reports (`WPAD_FMT_CORE`), at level 8000 and 32000, as 8-bit PCM at
3000 Hz with the speaker's config written for it, and on a 6.667 ms alarm that drops a packet the
remote is too busy for, as the browser's sound library sends. Each rung logs the speaker's config
registers, the first packets in hex, the gaps between sends, how long the remote stays busy after a
send, and every packet as `late/noes/busy-after` in 0.1 ms. The framework speakers take the rest, on the remote holding the pointer or the
first one connected: MINUS turns them on or off (ZL's ladder waits while they're on), UP plays the next UI
sound, on the remote alone for the first 20 and then on the remote and the TV, DOWN a sweep of 250,
500, 1000 and 2000 Hz at 25, 50 and 100% for 300 ms each, LEFT five `select` sounds 150 ms apart,
RIGHT the connect sound on every remote whose speaker is on, and PLUS the app gain, 1, 0.5, 0.25,
then muted. Each logs what its calls answered, and the pump logs its own counts every 10 s. The pointer's hit test is a checkerboard of 4 by 3 squares, the top left one and
every other one from it taking a click. It takes the Wii Remote and the Pro Controller, and a Nunchuk or Classic
Controller on a remote when there is one. `sd:/wiiu/wiimotetest/env.txt` takes the `WIIMOTE_*`
switches, `THREAD_CORE_WIIMOTE_INPUT` and `THREAD_CORE_WIIMOTE_SPEAKER`. It sets `WIIMOTE_SPEAKER=1` and `UI_SOUNDS=1` itself for the speaker steps, and an env.txt line beats that. Each hand, MotionPlus mode and tilt change gets a line too.
Clicking the left stick starts ten press prompts (`WIIMOTETEST_PRESSES=1` starts them 20 s after launch):
each lights a square (with `WIIMOTETEST_HANDS=1`) and logs `press prompt 3 of 10: point at square 6 ...`;
a still A in that square is a pass, and the summaries end with `press prompts: N of 10 passed`. A step's
start and end line also flush the queue to `results.txt` from the main thread.
With `WIIMOTETEST_HANDS=1` it draws the checkerboard through `Screen` instead of the text, with each
remote's hand over it from the browser title's textures, and the summary gives the hands' worst
update time.

Each button press and each startup phase is a numbered step, `step 7 speaker tone: start` before
any of it runs and `step 7 speaker tone: done` after; the tone and the sweep say done from their
own threads. Lines go to the system log at once and to `results.txt` through a thread of its own
(row `SD_WRITER`), which adds each run to the end of the file, flushes every line and syncs the
file after each batch, so a power cut keeps what was written.

The heartbeat (`present/Heartbeat.h`) runs too: a thread pinned to each core (row `HEARTBEAT`)
logs a line every second naming the app's threads on that core, what each is in and its loop
count. The reader's threads, the main loop, the results thread and the tone and sweep threads mark
every padscore, AX and file call. When a core's beat is late or a thread stops looping, another
core's heartbeat logs a `watchdog from core N:` line naming it, then a line per thread with its
state, priority, pc, lr, what it waits on and a few return addresses off its stack. Those lines go to `results.txt` too, when the log
lock is free. `env.txt` takes `HEARTBEAT=0` (off), `HEARTBEAT_MS` (1000) and `HEARTBEAT_LATE_MS`
(3000). `make heartbeat-test` runs the board on the Mac with a fake clock.

    make wiimotetest
    sd:/wiiu/apps/wiimotetest.wuhb
    sd:/wiiu/wiimotetest/results.txt
    make heartbeat-test
