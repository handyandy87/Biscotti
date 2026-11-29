# Logging

`Biscotti::Log` is the app's log: one line per call, to the system log and to `log.txt` in the app's
folder. Status: provisional. The names can change between 0.x releases.

Header: `port/Source/WebKitLegacy/wiiu/BiscottiLog.h`. It is all inline and calls libwiiucompat's
shared log (`deps/compat/diag.c`), so an app that doesn't use the engine can include it and link
`wiiucompat` alone. TwitchU, Reddit and Connect write it through their own `Log.cpp`, TwitchU's and Reddit's over `Biscotti::Log`; Biscotti Web and LitefinU call `Biscotti::Log` itself. `Biscotti::App` opens and closes it for Biscotti Web, TwitchU, LitefinU and Reddit.

## Using it

```cpp
#include "BiscottiLog.h"

Biscotti::Log::start("myapp", "/vol/external01/wiiu/myapp");   // once, early, on the main thread
Biscotti::Log::info("loaded %d items", count);
Biscotti::Log::warning("slow card: %u ms", ms);
Biscotti::Log::error("can't open %s", path);
Biscotti::Log::debug("state %d", state);
Biscotti::Log::stop();                                         // before the program ends
```

| Call | What it does |
|---|---|
| `start(app, directory)` | Makes the folder if it's missing, moves the last `log.txt` to `log.prev.txt`, opens a new one and writes the t0 and SD health lines. `app` starts every line in the system log. |
| `stop()` | Writes out what is still in memory and closes the file. |
| `error`, `warning`, `info`, `debug` (printf style) | One line at that level. Callable from any thread. |
| `write(level, ...)` | The same with the level as an argument. |
| `vwrite(level, format, args)` | `write` for a caller that already has a `va_list`, such as an app's own `logLine`. |
| `setLevel`, `level` | The lowest priority kept. A line less important than it is dropped before it reaches either log. |
| `setMaxKB`, `maxKB` | The file budget in KiB per run, 0 for unlimited. Set an app's default before `start` and before reading `env.txt`. |
| `levelFromName(name, out)` | `error`, `warning` (or `warn`), `info` or `debug`, any case. False for anything else. |
| `milliseconds()` | The number in a line's stamp. |
| `console(source, line, level, text)` | A line a page printed. See below. |
| `consoleLevel(n)` | The level for a JavaScriptCore message level (0 to 4). |

A line in `log.txt` looks like `[12.345] W slow card: 450 ms`. The seconds count from the start of
the program, and the letter is E, W, I or D. The first line, `log: t0 is console uptime X s, local
time Y, UTC+Z min`, says what the console's own clock read at zero, so a line can be matched to
the system log. Lines are cut at 1000 bytes with `...` in place of the rest.

Lines stay in memory until the SD writer thread writes and syncs them, up to 1 MiB between
passes. A crash or `abort` writes what is held and then the trace straight to the file (`abort.c`,
`crash.c`), so the file ends where the program did. If the card is read only, the start line says
`can't write` and the system log keeps working.

`log.txt` and the run before it are all there is: a third start replaces `log.prev.txt`.

TwitchU and ConnectU set warning and 1024 KiB before opening the log. Other apps keep debug and
no byte cap. The t0, SD health and logging settings lines survive the level filter. Applied
`env.txt` values and the reader's counts use warning when the current level is warning, with the
same secret redaction as at info, so a quiet log still says which switches were set.

Unset debug traces follow the effective log level after `env.txt`: `KEYBOARD_TRACE` is on,
`WEBKIT_MEMORY_LOG_S` is 10 s, `WEBKIT_MEMORY_BREAKDOWN` reports startup and memory events,
`WEBKIT_IMAGE_TRACE` gives counts and capped event lines, and `WEBKIT_GC_LOG_MS` is 20 ms only at
debug. Below debug all five default off. Biscotti Web, LitefinU, RedditU and the test apps keep
debug and those trace defaults. The shared `wiiu_diag_trace_enabled` helper reads the effective
level when a trace reads its default. Individual settings take precedence: `KEYBOARD_TRACE=0` stays
off at debug, and `KEYBOARD_TRACE=1` runs at warning, where the warning filter keeps its info lines
out of `log.txt`. An explicit GC threshold of 0 logs every collection; `99999999` suppresses
ordinary collections. Level-dependent trace defaults are omitted from the env reader's
equal-to-default count. HEARTBEAT stall-only reporting stays on.

The byte budget counts startup, console and immediate watchdog records, plus the writer's failure
counts. It reserves
160 bytes for one stamped `log: log.txt reached its byte cap for this run, further lines go to the
system log only` notice. Once a line would use that reserve, it and further non-crash records go
only to the system log, subject to `LOG_LEVEL`. Crash and abort traces bypass the budget and append
to the same file, even when it is already at the cap. Those records can make
either retained log larger than the cap. A limit applied after logging starts counts bytes already
queued; it cannot remove them, and its notice can exceed a newly lowered limit.

## The page's console

`console.log`, `info`, `warn`, `error` and `debug` on a page reach `Biscotti::Log` with these
levels: `log` and `info` are I, `warn` is W, `error` is E, `debug` is D. Objects and arrays print as
their contents (`{"a":1}`), several arguments make one line
(`port/Source/WebCore/platform/wiiu/ConsoleTextWiiU.cpp`).

A line reads `console <source>:<line> <text>`, or `console: <text>` for a message with no source.
Every address in it, the source's too, is cut to no user name, no password and nothing after `?` or
`#` (shown as `?...` and `#...`), so a log a user sends in has no API key or login in it.

This happens when the app sets no `ViewClient::consoleMessage`. An app that sets one gets the
message instead and the engine logs nothing. It can still call `Biscotti::Log::console` itself.
Litefin, Reddit, Starshot and Connect set none. Biscotti Web and the test apps keep their own.

`CONSOLE_LOG` in `env.txt` picks what happens:

| Value | System log | `log.txt` |
|---|---|---|
| `0` | nothing | nothing |
| `1` (default) | every message | warnings and errors |
| `2` | every message | every message |

`log.txt` takes at most 200 console lines a run in every mode. The 201st writes one line saying so,
and the rest go to the system log only. That keeps a page that prints in a loop from filling the card.

## Switches

| Switch | Default | Effect |
|---|---|---|
| `LOG_LEVEL` | `warning` in TwitchU and ConnectU; `debug` elsewhere | `error`, `warning`, `info` or `debug`. Keeps that level and the more important ones, in the system log and `log.txt`. Overrides the app's default. |
| `LOG_MAX_KB` | `1024` in TwitchU and ConnectU; `0` elsewhere | `log.txt` bytes per run in KiB, 0 for unlimited. A whole decimal number from 0 to 4194303. Overrides the app's default. |
| `CONSOLE_LOG` | `1` | `0`, `1` or `2`, as above. |

These are read when `env.txt` is applied; earlier lines use the app's defaults. A value the parser
doesn't know logs a warning and leaves the setting as it was. When one is set, the log says
`log: keeping <level> and above, page console <what>, LOG_MAX_KB=<n> (0 is unlimited)`.

## Seeing info lines and the page's console

The level filter comes first, so at warning, the level TwitchU and ConnectU keep, an info line
reaches neither log, and that takes in a page's `console.log` and `console.info`. A page's
warnings and errors still reach `log.txt`. To see more, put these in the app's `env.txt`:

| To see | `env.txt` |
|---|---|
| info lines, the page's `console.log` among them, in the system log | `LOG_LEVEL=info` |
| the page's `console.log` in `log.txt` too | `LOG_LEVEL=info` and `CONSOLE_LOG=2` |
| debug lines and `console.debug` as well | `LOG_LEVEL=debug`, with `CONSOLE_LOG=2` for `log.txt` |

The other apps keep debug, so there `CONSOLE_LOG=2` alone puts every page line in `log.txt`.

## What to look for

- `log: t0 is console uptime ...` and `sd: writable` first in every app's `log.txt`.
  `LOG_SD_SPACE=1` in `env.txt` adds `sd: N MiB free` 60 s after the log starts, once the SD card writer gets to it. FSA's
  count takes 10 to 17 seconds on a big card and holds up every other SD call meanwhile, so it
  stays off at start.
- `log: keeping warning and above, page console to both, LOG_MAX_KB=1024 (0 is unlimited)` after
  the env lines, with those switches set.
- `console https://...:<line> <text>` for a page's warning or error, with `?...` where a query was.
- `console: log.txt has its share of the page's lines for this run, the rest go to the system log
  only` after 200 of them.

## Checks

`make biscotti-log-test` and `make diag-test`, in `webkit/`, run on the Mac. They cover the stamp
and level letter, the cut at 1000 bytes, the level filter and its names, rotation over three runs,
the three console modes, address cutting, the 200-line cap, the byte cap under concurrent writes,
direct traces after the cap, unlimited logging, invalid values, env overrides of app defaults and
the header's calls. Nothing here is checked on the console yet.
