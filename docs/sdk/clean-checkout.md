# From a clean checkout

How to get from a clone of the Biscotti repo to a web app on a Wii U, with nothing else around: no
other repo, no notes folder, no console files. Status: provisional, like everything in 0.x.

The Biscotti repo holds the engine, its build, the docs and `template/`, the web app template laid
out the way a published app's repo is. `new-app` copies the template to a folder beside the
checkout and points it at the engine.

## What it needs

- devkitPPC, wut and devkitPro's ppc-zlib, with `DEVKITPRO` set (usually `/opt/devkitpro`).
- cmake, ninja, meson, pkg-config, perl, python3, ruby, curl and git on the Mac. `node` if you want
  `make page-check`. [Developing](developing.md) has the full list.
- On macOS, install zstd for CafeGLSL with `brew install zstd` or `sudo port install zstd`.
- Disk for the engine's sources and build (the fetch alone is 690 MB), and a long first build.

## Steps

```bash
git clone <the Biscotti repo> Biscotti
cd Biscotti
./new-app MyApp                 # makes ../MyApp
make -C ../MyApp syntax         # src/ through devkitPPC, no engine needed
make -C ../MyApp page-check     # the page's scripts through node --check
make -C ../MyApp                # fetches and builds the engine, then MyApp.wuhb
```

What each step does:

1. `./new-app MyApp [DIR] [--author NAME]` copies `template/` to `DIR`, `../MyApp` by default. The
   name goes in as the build target, the Menu's title, the `.wuhb`'s name and, in lowercase, the
   app's folder on the SD card. The author is the name on the Menu, the app's name unless you give
   one. The new Makefile's `BISCOTTI` line is the relative path back to the checkout, so move the
   two together or edit that line.
2. `make syntax` is the quick check. It needs only devkitPPC. It passes before any engine exists.
3. `make` runs `fetch.sh` in the checkout the first time (webkitty and the pinned libraries, each
   checked against the hash in `PINS`), builds ICU for the Mac and the console, cross-builds the
   libraries, then builds the engine with the baseline and DFG JITs. `src/` is 690 MB after the
   fetch. The app comes last: it compiles, links, and the link runs the engine's checks on the ELF
   (section alignment, calls in the static constructor tables, savres stubs, `stwcx.` with no
   `dcbst`, the 64 MiB code area and malloc's lock). A check that fails deletes the ELF, so a
   `MyApp.wuhb` next to the Makefile is one that passed.
4. `make -C ../MyApp app` rebuilds the app alone once the engine is built.

Copy `MyApp.wuhb` to `sd:/wiiu/apps/` and start it from the Wii U Menu. The template's page,
switches and log lines are in [your first Biscotti app](first-app.md).

## Keeping the app

`../MyApp` has no repo yet. `git init` it and commit. `.gitignore` leaves out `build/` and the
`.wuhb`. To publish it with the engine pinned, add the Biscotti repo as the submodule `biscotti/`,
change the Makefile's `BISCOTTI` to `$(TOPDIR)/biscotti`, and set `BISCOTTI_URL` and `BISCOTTI_TAG`
to the release you built against. `LICENSE` is GPL-3.0, since the app links Biscotti.
[Licensing](licensing.md) says what else an app owes.

## What a first run looks like

In `sd:/wiiu/myapp/log.txt`: `app: MyApp starting, ProcUI up`, `MyApp v0.1.0`,
`engine up in <n> ms`, `load: page up <n> ms after start` and `app: page loaded`. The full list is
in [your first Biscotti app](first-app.md). Cemu can't run the engine's JavaScript, so the first run
is on a console.

## What I ran

On 2026-10-05, from a scratch clone of the library tree `scripts/export-lib` staged, with no
`.scratch` and no `reference/` in it:

| Step | Result |
|---|---|
| `scripts/export-lib` staging, check-publishable, check-lib-tree | passed, 1,286 files |
| `./new-app MyApp` | made the app, no mention of the template left in it |
| `make syntax`, `make page-check` | passed with devkitPPC from `/opt/devkitpro` |
| `./fetch.sh` | passed, every download matched its pin |
| `make -n webcore` | resolved from the clone alone: ICU host, deps, engine |
| `deps/build.sh compat`, then the app's 40 object files | compiled |
| The engine build, the link, the link checks, the `.wuhb` | not run |
| Cemu | not run, there was no `.wuhb` and Cemu can't run the engine |

The last three rows are the open part of this walkthrough. They need a full engine build from a
clone, which takes hours.
