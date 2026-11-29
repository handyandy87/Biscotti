# Developing on Biscotti

Where a fact comes from the code or the build files, the page says where. Where it comes from my
runs on the console and isn't in this tree, the page says so.

## Build

Needs devkitPPC, wut and devkitPro's ppc-zlib, plus cmake, ninja, meson, pkg-config, perl, python3
and ruby on the Mac. ccache is optional.

    make fetch      # webkitty, ICU and the libraries into src/, port applied
    make deps       # the libraries, cross-built into build/deps-wiiu
    make jsctest    # JavaScriptCore for the console, build/jsctest/jsctest.wuhb
    make webtest    # the whole engine, build/webtest/webtest.wuhb

Run them in `webkit/`. Every app's link runs `check-stwcx.py`, `check-codearea.py` and
`check-malloc-lock.py` and deletes the ELF when one fails, so a missing output means a check
failed. [Building](../building.md) lists every target and what each check proves. The 64 MiB code
area is the limit that matters: the web apps use 55 to 56 MiB of it. The loader refuses an RPX
with error 160-2203 when a section asks for more alignment than it takes, and `check-codearea.py`
deletes the ELF past 62 MiB. An app sets its type (`native`, `web` or `engine`) and the check holds its budget under that type's ceiling, listed in `app-types.txt`; a `native` app, which carries no WebKit, also fails the link if a WebCore, WebKit, JSC or WTF symbol turns up in it.

`make media-unit-test`, `make bridge-test` and the other `-test` targets run on the Mac without a
toolchain. CI runs them as the engine tool tests.

## Putting an app on the console

An app builds to a `.wuhb`. Either copy it to the SD card as `sd:/wiiu/apps/<app>.wuhb`, or send
it with the Aroma wiiload plugin and the `wiiload` command on the Mac, which starts it without a
card swap. The wiiload route isn't in this tree's code or build files and is unverified here. The
console has to be on the same network as the Mac.

## SD layout

An app keeps its files in `sd:/wiiu/<app>/`, which the app sees as `/vol/external01/wiiu/<app>/`. [Storage](storage.md) has the paths API, the free space call and the full list of files and owners.

| File | Read or written by | What it is |
|---|---|---|
| `env.txt` | every app that reads settings | Environment variables, one `name=value` per line. A blank line, a line starting with `#`, a line with no `=` and a line starting with `=` are skipped. A trailing carriage return or space is dropped. See [environment switches](env-switches.md). |
| `log.txt` | Biscotti Web, TwitchU, Litefin, Reddit, Connect | The app's log, `Biscotti::Log` ([logging](logging.md)). Lines stay in memory, up to 1 MiB between passes, and the SD writer thread writes them. The run before is `log.prev.txt`. |
| `start.txt` | webtest | A URL to load instead of `index.html`, on the first line. |
| `jsc.txt` | webtest | JavaScriptCore options, one `name=value` per line. |
| `hosts.txt` | webtest | `name address` lines that send a name to an address. |
| `profile.txt` | every app on `Biscotti::App` that begins a profile (webtest, Biscotti Web) | Turns the profiler on, `name=value` lines ([profiling](profiling.md)). Writes `profile.bin`. |

The other files webtest reads are in the list in [webtest](../tests-webtest.md). Each app documents
its own files; the table is what the code of these three shows. Whether every other app writes a
`log.txt` is unverified, and the test apps log to the system log.

The engine writes its caches, cookies and web storage under the data directory the app gives
`Biscotti::initialize`. File writes that nobody waits for go through one SD writer thread on core 2,
so a frame never waits on the card.

## Logs

Every app writes to the system log through OSReport. The shipped apps also write `log.txt` through `Biscotti::Log` ([logging](logging.md)). The
system log shows on the Aroma side with the console's own logging.

The Aroma base plugin can send the system log over TCP and offer Cafe OS's debug shell on the same
connection. This is from my console runs, with Aroma Beta-26 or later, and is not checked in this
tree:

- The setting is under the plugin config menu, Aroma Base Plugin, Debug, "Enables logging and
  shell access via TCP".
- The console listens for a UDP broadcast beacon on port 4445, then connects to the Mac on TCP
  port 7965 and sends the whole boot's history. The listener has to send a `\0` keepalive at least
  every 5 s. Lines end in `\r`.
- The stream is produced on the IOSU side, so it keeps going while every PowerPC core is stuck.
- Lines sent back on the same connection go to the shell. `cos threads` prints the scheduler lock
  owner and every thread's state, core, priority, stack, link register, program counter and what
  it waits on. `cos coretrace` prints each core's interrupt state, registers and a symbolized
  stack. `iosu reboot` restarts the console's IOSU side.
- `cos` commands run on core 1 and arrive by interrupt. If core 1 has interrupts off they don't
  answer, and that is itself the answer. A `cos` command sent during a core 1 hang has blocked the
  log stream for good, so send `iosu reboot` first when a hang is suspected.
- A symbol in an app's own text maps to the ELF at the link address 0x02000000 plus the offset the
  shell prints.

## What Cemu can run

Cemu runs apps that use wut and GX2 and nothing else: `screentest`, `texmaptest` and `gx2test` are
built for it too, per `webkit/Makefile`. A surface that draws right in Cemu can still be wrong on
the console, since Cemu ignores every rectangle of a `GX2CopySurfaceEx` but the whole surface,
and it can't check cache flushes, invalidates or timing. See [The runtime](../runtime.md).

Cemu can't run the JavaScript engine. I tried Cemu 2.6 and JavaScriptCore didn't run, so jsctest,
webtest, Biscotti Web and TwitchU need the console. The check is mine and isn't in this tree.

Cemu's emulated SD card is a folder, and a file's contents show on the host only when the app
closes the file.

## Crashes and hangs

- A CPU fault takes the app down. The system log gets "COS encountered unrecoverable error". In my runs the
  console dropped off the network about 80 s after that line, so a remote reboot couldn't be
  delivered. The power
  button is the way out then.
- A fault inside an alarm callback takes the console down, not only the app. The profiler's sampler
  runs from one.
- A float or double load or store at an address that isn't a multiple of its size stops the app.
  Every part of the engine is built with `-mstrict-align` for that reason.
- A thread that can't be stopped for the garbage collector takes the app down with a system log
  line that says which thread.
- An RPX whose text and relocations don't fit the loader's code area, or that has an over-aligned
  section, is refused at load with an error screen, not at run time.
- A stuck thread shows in the watchdog's thread report in the system log (`media/ThreadWatch`
  and `Biscotti::checkThreadSuspend`). The report is part of webtest. Whether another app prints one
  is unverified.
- The system keeps the HOME menu's GPU claim while the menu is up, so an app's frames stop until
  it comes back. The engine's compositing code checks for that through the `available` call it is
  given.

## Where a change goes

A change to `webkit/port/`, `webkitty.patch` or anything WebKit compiles needs an engine build to
know it compiles. A change to media, the screen or the compatibility library has a Mac test or a
test app that covers it, which the page for that area names. Docs under `webkit/docs/` are checked
by `scripts/docs-links`.
