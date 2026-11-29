# App lifecycle

`present/BiscottiApp.h` has `Biscotti::App`, the loop an app's `main()` hands over to. It's header
only and includes nothing from WebKit. Provisional in 0.1.

```cpp
Biscotti::AppHooks hooks;
hooks.start = [&] { /* screen, input, engine thread */ return true; };
hooks.frame = [&] { input.poll(); screen.frame(); };
hooks.exit = [&] { /* let go of pictures and voices, stop the engine thread */ };
Biscotti::App app("myapp", hooks, "/vol/external01/wiiu/myapp");
return app.run();
```

## What run() does

1. `WHBProcInit`, then registers its release and acquire callbacks.
2. Opens `log.txt` with `Biscotti::Log` when it's given a folder. An app that opens its own log
   passes none.
3. `start`. When it returns false the app asks for the Wii U Menu, waits for ProcUI to end the loop,
   and goes on to `exit`. Where the engine's start can fail, call `app.checkStart(started, failure)`
   first and return false when it does: it logs the reason, shows it on both screens through
   `failure.show` (`Present::showNotice` draws it as the screen's cover), holds it about 10 s with
   `failure.frame` running, and returns false. `BISCOTTI_APP_FORCE_START_FAIL=1` forces it.
4. The loop: one pass per `WHBProcIsRunning`. Each pass hands a finished page load to `pageLoaded`,
   asks for the Wii U Menu once if `requestExit()` was called, then calls `frame`.
5. After the loop, `exit`, the closing line, `Biscotti::Log::stop` and `WHBProcShutdown`.

## HOME and back

ProcUI's release callbacks run highest priority first. The screen, input and the app's own
release run at 100, paint workers at 105, the hardware decoder at 110 and the voices' early stop at
115. `App` asks the engine thread for its storage save at 120, calls `suspend` at 100 and nudges the SD card writer at 90, after the rest gave their
parts back: the writer runs its queue (the log and the saves already handed to it) as soon as it
can, while the HOME menu is up or once the app is back, and the release doesn't wait for it. The
writer can't finish a pass while a release is under way, so a release callback must never wait on
it.

The storage save at 120 runs first, while the engine thread still has its screen and paint workers.
The engine thread runs `Biscotti::saveStorage()` at the start of its next `Biscotti::iterate()`: the
cookie jar's changes still in its 3 s timer go to the writer as a sealed `cookie.jar.db` save right
away, and web storage's changes still in their 1 s timer go to the storage thread, which hands them
to the writer. The release waits up to 250 ms for that and never on the writer, so both saves are
queued before the nudge at 90 and go out with its pass. When the engine thread doesn't answer in
time (a long script, a stuck page), the release says so and goes on, and the save runs whenever the
engine thread gets to it, going out with the writer's next regular pass. `BISCOTTI_APP_SAVE_MS=<n>`
sets the wait, up to 1000 ms, and `0` turns the save off. A value that isn't a number keeps the
default. Apps that run their own ProcUI loop (Connect) call
`Biscotti::storageSaveRequests().requestWithin()` from their own release.

Every release callback is bounded. The screen waits at most 100 ms for the GPU lock and gives the
display back without it after that; whoever holds the lock sees `gpuAvailable()` turn false before
its next GX2 call. The hardware decoder waits up to 2000 ms. Nothing else at release waits.

`AppHooks::released` gets the release's lines at 90, before the nudge, so a file it hands the
writer goes out with that pass. The Test Client saves them as `release.txt`.

The screen's acquire waits at most 1000 ms for the GPU lock and takes the display back without
it after that, with `acquire: gave up waiting for the GPU lock after 1000 ms` at most once a minute.

Acquire calls `resume`. The engine thread takes each change in order with `takeForeground()`,
and `foreground()` answers from any thread.

`BISCOTTI_APP_FLUSH_MS=<n>` waits up to n ms (at most 500) for the writer's pass instead of the
nudge, for measuring how long a pass takes at release. `BISCOTTI_APP_LOOP=legacy` leaves the writer
alone at release and keeps everything else. They and `BISCOTTI_APP_SAVE_MS` are read at each
release.

## Leaving

`requestExit()` is for any thread, the page's `window.wiiu.exit()` included. The main loop asks
for the Wii U Menu once, ProcUI releases the foreground, and the loop ends. `exit` then runs on the
main thread. The order that works:

1. The screen lets go of the players' pictures and the page's texture.
2. Anything holding AX voices outside the engine stops (a boot sound, a separate audio sink).
3. The engine thread ends its loop, drops its players and calls `Biscotti::shutdown()`, which quits
   AX on the core that started it.
4. Join the engine thread, then the app's other threads. Every join here has a bound: 5 s for the
   engine thread, 500 ms for each heartbeat thread, 3 s for the SD card writer's stop. One still
   running at its bound is left, with everything it uses: an app whose engine thread didn't end
   keeps its screen, input and remotes for the rest of the process.
5. Close the app's own logs, then the screen and input.

## Log lines

Each step logs one `app:` line:

| Line | When |
|---|---|
| `app: <name> starting, ProcUI up` | after `WHBProcInit` |
| `app: started in N ms, loop running` | `start` returned true |
| `app: start failed, back to the Wii U Menu` | `start` returned false |
| `app: release: <path>` | after `start`: the writer's nudge, a bounded flush or nothing |
| `app: page loaded` | before `pageLoaded` |
| `app: release: storage saved in N ms, <what the engine did>` | release, at 120, the engine thread answered |
| `app: release: storage save gave up after N ms, the engine thread didn't answer; it saves when it gets to it` | release, at 120, past `BISCOTTI_APP_SAVE_MS` |
| `app: release: no storage save, no engine thread serves it` | release, at 120, before `Biscotti::initialize` finished or after `Biscotti::shutdown` started |
| `app: release: no storage save (BISCOTTI_APP_SAVE_MS=0)` | release, at 120, with the switch at 0 |
| `app: release: suspend starting` | release, at 100 |
| `app: suspend: HOME has the foreground` | release |
| `app: release: suspend done in N ms` | after `suspend` |
| `app: release: SD card writer starting` | release, at 90 |
| `app: suspend: SD card writer nudged, passes started A done B, busy with <job> for N ms` | the nudge (`idle` with no job running) |
| `app: suspend: SD card writer flushed in N ms` | `BISCOTTI_APP_FLUSH_MS` set, the pass finished |
| `app: suspend: SD card writer flush gave up after N ms, busy with <job> for M ms, step S, passes started A done B` | `BISCOTTI_APP_FLUSH_MS` set, the pass didn't finish |
| `app: suspend: no SD card flush (BISCOTTI_APP_LOOP=legacy)` | release with the switch set |
| `app: couldn't start the engine: <reason>, showing it for 10 s` | `checkStart` in the start hook, after the engine's start failed or `BISCOTTI_APP_FORCE_START_FAIL=1` |
| `app: release: done in N ms` | end of `App`'s part of the release |
| `app: resume: back in the foreground` | acquire |
| `app: exit: asking ProcUI for the Wii U Menu` | after `requestExit()` |
| `app: exit: loop ended after N frames, stopping the app` | before `exit` |
| `app: exit: app stopped in N ms` | after `exit` |
| `app: <name> closed` | before the log closes |

At exit, through `OSReport` only:

| Line | When |
|---|---|
| `exit: stopping the <thread>` | before a bounded join |
| `exit: <thread> stopped in N ms` | the thread ended |
| `exit: <thread> still running after N ms, the SD card writer busy with <job> for M ms; ...` | the bound ran out |
| `exit: engine thread still running after N ms, ...; waiting up to M ms` | the engine thread's 5 s window ran out, then once a second up to 30 s (`Present::joinHolding`) |
| `exit: engine thread still running after 30000 ms, the process ends under it` | the 30 s hold ran out |
| `writer: N cache writes dropped, M jobs kept` | the first step of the engine's exit, and the writer's stop, took the droppable jobs out of the queue |
| `writer: stop gave up after 3000 ms, busy with <job> for N ms` | the writer's stop ran out |
| `writer: stop gave up, N jobs left queued and not run` | the thread was on a job when the stop ran out, and starts none after it |
| `log: the last lines are still with the SD card writer after 3000 ms, busy with <job> for N ms` | the log's last flush ran out |
| `Present::Screen: the release couldn't take the GPU lock in 100 ms, the frame gives it up` | the screen's release ran out |

## Apps on it

Biscotti Web, TwitchU, Litefin and Reddit build their screen, input, remotes and engine thread in
the `start` hook, draw in `frame`, and stop everything in `exit` in the order above. Their own lines
(`TwitchU starting`, `TV 1280x720 through GX2`, the env and idle lines) come from the hooks as they
did before `App`, and the `app:` lines go in front of them and after them. Litefin and Reddit hand
the page's exit to `requestExit()` from their frame hook. Biscotti Web keeps its own release and
acquire callbacks at 120. Connect still has its own loop: its session, player and network threads
are some twenty locals with an order of their own.

## Testing

`make biscottiapp-test` runs the loop on the Mac against a stand-in ProcUI. `make
biscottiapp-syntax` checks the header through devkitPPC with wut's headers, and webtest's `main.cpp`
too when `DEPS_PREFIX` names the built dependencies. `make apps-syntax` runs each app's own
`syntax.sh` (Biscotti Web, TwitchU, Reddit, Connect) the same way, and LitefinU's `make syntax` from
the web app build.
