# Profiling

A sampling profiler for one thread, in every app that runs on `Biscotti::App`. It's off unless
`profile.txt` is in the app's folder. With no file nothing starts: no alarm, no buffer, and each
call is a branch on a bool. Status: provisional.

Headers: `present/BiscottiProfile.h` (the session an app uses) and `present/profiler.h` (the sampler
under it, console only). `present/profiler.cpp` is the one source file to link.

## Turning it on

Put `profile.txt` in the app's folder on the SD card, even empty, and run the app. It samples the
engine thread until a frame count or a time limit, then writes `profile.bin` beside it. Lines are
`name=value`:

| Line | Default | What it does |
|---|---|---|
| `interval` | 500 | Microseconds between samples, 100 at least. |
| `frames` | 5 | The painted frame to stop after. 0 means no frame limit. |
| `seconds` | 30 | The most it runs, 60 at most. A sample's 32-bit tick count covers 69 s. |
| `megabytes` | 16 | Room for the samples, 1 at least. Samples that don't fit are counted as dropped. |

Unknown lines are ignored. An app can change the defaults it passes `ProfileSession`.

Read the file on the Mac with `webtest/profile.py profile.bin <ELF of the same build>`. It takes
`--span frame:2`, `--step paint`, `--running`, `--waiting`, `--tree TEXT` and `--lines N`.

## In an app

```cpp
Biscotti::App app("myapp", hooks, "/vol/external01/wiiu/myapp");  // profile.txt is looked for there
// An app that opens its own log: app.profile().setDirectory(dir);

// On the engine thread, once it's pinned to its core:
static const char* volatile step = "start";
app.profile().begin(&step);            // false, and silent, with no profile.txt

// Each frame, on the same thread:
uint32_t began = app.profile().ticks();
// ... the frame; set step to what it's doing ...
app.profile().frame(frameNumber, began);   // ends the profile at the limit

app.profile().mark("load finished");       // a point in time the report can find
app.profile().finish();                    // on the same thread, when the thread stops
```

`begin`, `mark`, `frame` and `finish` have to come from the thread that follows: the sampler's alarm
is set on that thread's core and cancelled there, and the alarm callback reads that thread's saved
registers. The thread has to run on one core only. `step` is a pointer to a string the app sets as it
moves between phases; every sample records it, and `--step` filters on it. `Biscotti::App` can't finish a
profile for the app (it runs on the main thread), so it logs a line at exit if one is still sampling.

## Log lines

| Line | Meaning |
|---|---|
| `profile: sampling every N us to frame F or S s` | It started. A pass looks like this line, then the summary. |
| `profile: no memory to profile with` | `profile.txt` was there but the buffer didn't fit. Nothing was sampled. |
| `profile: N samples, D dropped, W walks ended on a bad link, T threads, M modules, ...` | `profile.bin` was written. Dropped should be 0. |
| `profile: can't write <path>` | The write failed. |
| `app: exit: the profile is still sampling, its thread has to call profile().finish()` | The app left with a profile open. No `profile.bin`. |

Lines go through the App's log. webtest's go to its own `results.txt`.

## Limits

- One profile at a time, and one followed thread.
- A fault inside the alarm callback takes the console down, not only the app ([developing](developing.md)).
- Biscotti Web still drives `Profiler` directly: it starts a profile per page load and writes
  `profile-N.bin`. It shares `present/profiler.cpp` and reads the same `profile.txt`.

## Tests

`make biscottiprofile-test` runs the session against a fake backend on the Mac: no file and no
directory mean no calls, the settings and their clamps, the frame and time limits, one write. `make
biscottiapp-test` covers the App's hookup. `make biscottiapp-syntax` and `make apps-syntax` check
the console side through devkitPPC.
