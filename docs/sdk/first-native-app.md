# Your first native app

A native app on Biscotti is C++ in a `.wuhb` with no WebKit in it: a game, a player or a tool on the
Biscotti core. The `nativeapp` template has a `Biscotti::App` with its hooks, "Hello" on both
screens with Biscotti2D, a color that changes on A, and the build. Status: provisional, like the
rest of the [native tier](native.md).

## Make one

From the repo root:

```bash
scripts/new-project nativeapp MyGame
make -C wiiu/MyGame syntax
```

`new-project` copies `wiiu/templates/nativeapp` to `wiiu/MyGame` and puts the name in. The name is
the build target, the `.wuhb`'s name, the Menu title, and in lowercase the app's folder on the SD
card, `sd:/wiiu/mygame/`. `make syntax` runs `src/` through devkitPPC with nothing built.

Outside this repo, beside a Biscotti library checkout:

```bash
./new-app MyGame --native
make -C ../MyGame syntax
```

To build the `.wuhb`, the core's libraries have to be there first:

```bash
make -C wiiu/MyGame deps
make -C wiiu/MyGame
```

`make deps` runs the engine's fetch the first time and cross-builds libwiiucompat, cairo, pixman,
FreeType, Fontconfig, libxml2 and libpng into `webkit/build/deps-wiiu`. `BISCOTTI_DEPS` names others
for an app on more components (`make deps BISCOTTI_DEPS=` builds every one). `DEPS_PREFIX=<path>`
uses a prefix you already have. The link deletes the ELF when the loader would refuse it, when it
has any WebKit in it, or when it's past the native code area ceiling (12 MiB), so a `MyGame.wuhb`
there is one that passed. The template comes to about 2.5 MiB of code area.

## What's in it

| File | What it is |
|---|---|
| `Makefile` | `TARGET`, `TITLE` (the Menu's name), `AUTHOR`, `BISCOTTI_COMPONENTS`, `BISCOTTI_URL` and `BISCOTTI_TAG`, then `mk/nativeapp.mk`. |
| `src/main.cpp` | The app: storage paths, `env.txt`, then `Biscotti::App` with start, frame, suspend, resume and exit hooks. |
| `src/AppInfo.h` | `NATIVEAPP_VERSION` and `NATIVEAPP_DESCRIPTION`, once each. A release tag has to match the version. |
| `data/env.txt` | Switches the app ships with, read before the SD card's. |
| `data/icon.png`, `boot-tv.png`, `boot-drc.png` | The Menu icon (128x128) and boot screens (1280x720, 854x480). |
| `data/*` | Anything else in `data/` goes in `/vol/content` as it is. |
| `NOTICE` | The third-party list for the app, input, screen and draw2d components. |
| `LICENSE` | GPL-3.0, the same as Biscotti. |
| `README.md` | For people installing it. |

`BISCOTTI_COMPONENTS` is the list `add_biscotti_core` gets: `app input audio media net screen
draw2d`, each bringing the ones it needs. An app that adds `audio`, `media` or `net` adds their
libraries to `NOTICE` too. Two optional files in the app's folder reach the build in `mk/nativeapp`:
`app.cmake`, read once the target exists (more sources, `DEPS`, `CODEAREA_BUDGET_MIB`), and
`content.cmake`, read once `data/` and `NOTICE` are in `CONTENT_DIR`.

The hooks run on the main thread. `start` sets up the screen, input and font and returns false to
go back to the Menu. `frame` runs once a frame between `input->update()` and the screen's
`endFrame()`. `suspend` and `resume` bracket HOME, and `exit` drops everything before the screen
goes. [Lifecycle](lifecycle.md) has the order, [Input](input.md) the controller model and
[Biscotti2D](draw2d.md) the drawing.

## Switches

`env.txt`, the one in `data/` first and then `sd:/wiiu/<app>/env.txt`, one `NAME=value` a line:

| Switch | Default | What it does |
|---|---|---|
| `LOG_LEVEL` | `debug` | `info`, `warning` or `error` drops the lines below it. |
| `BISCOTTI_APP_LOOP` | the core's loop | `legacy` leaves the SD card writer alone on HOME and keeps the rest. |
| `BISCOTTI_APP_FLUSH_MS` | the core's loop | n waits up to n ms (at most 500) on HOME for the SD card writer's pass, for measuring. |

## Log lines

`log.txt` in the app's folder, each line also in the system log with `<app>: ` in front:

| Line | When |
|---|---|
| `app: <app> starting, ProcUI up` | `Biscotti::App` is up. |
| `start v0.1.0` | The start hook, with the version from `AppInfo.h`. |
| `font system` | The system font loaded. `font none` means boxes with no text. |
| `app: started in <n> ms, loop running` | Start returned true. |
| `A <n> from slot <s>` | A was pressed, slot 4 is the GamePad, 0 to 3 the remotes. |
| `app: suspend: HOME has the foreground` and `suspend` | HOME opened. |
| `app: resume: back in the foreground` and `resume` | Back from HOME. |
| `exit after <n> presses` | The exit hook. |
| `app: exit: loop ended after ...` | The end. |

## Publishing

In my dev repo, `scripts/export wiiu/MyGame vX.Y.Z` stages it like a web app: the Makefile, README, LICENSE, NOTICE,
`docs/`, `src/`, `data/`, `mk/nativeapp.mk` and `mk/nativeapp/`, the toolchain's Dockerfile and the license
texts, and a `.gitmodules` with Biscotti in `biscotti/` at `BISCOTTI_TAG` from `BISCOTTI_URL`. The
export's own build links the staged app against `webkit/` here, so run `make deps` first.

The public repo's workflow checks `src/` on every push, and for a tag builds the libraries and the
`.wuhb` and publishes the release.

An app made with `./new-app` has no `scripts/export`. Put its folder in a git repo with `licenses/`,
LICENSE and NOTICE in it, and add the Biscotti repo as a submodule in `biscotti/` with the Makefile's
`BISCOTTI` pointing there, so the source says which Biscotti it's built from. A release needs the
`.wuhb`, NOTICE, `licenses/` and a link to that source. [Licensing](licensing.md) has what each
component asks for.
