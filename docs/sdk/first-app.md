# Your first Biscotti app

A web app on Biscotti is a page in a `.wuhb`: the page fills the TV, the GamePad mirrors it, and a
small native shell runs the engine. The `webapp` template has the shell, a page to start from, and
the build. Status: provisional, like everything in 0.x.

## Make one

See [the prerequisites](clean-checkout.md#what-it-needs) before building. On macOS, CafeGLSL
needs zstd. Run `brew install zstd` or `sudo port install zstd`.

From the repo root:

```bash
scripts/new-project webapp MyApp
make -C wiiu/MyApp syntax
```

`new-project` copies `wiiu/templates/webapp` to `wiiu/MyApp` and puts the name in. The name is the
folder, the build target, the `.wuhb`'s name and the public repo's name, and in lowercase the app's
folder on the SD card, `sd:/wiiu/myapp/`. It's letters, digits and hyphens.

`make syntax` runs `src/` through devkitPPC's compiler with no engine build, so it's the quick
check. The full build:

```bash
make -C wiiu/MyApp           # the engine in webkit/, then MyApp.wuhb
make -C wiiu/MyApp app       # the app alone, once the engine is built
```

The first `make` builds the engine with the baseline and DFG JITs, which takes a long time cold.
Copy `MyApp.wuhb` to `sd:/wiiu/apps/` and start it from the Wii U Menu.

In a clone of the Biscotti repo there's no `scripts/new-project`. The same template is `template/`,
and `./new-app MyApp` copies it to `../MyApp`. [From a clean checkout](clean-checkout.md) has those
steps.

## What's in it

| Path | What it is |
|---|---|
| `Makefile` | `TARGET`, `TITLE` (the Menu's name), `AUTHOR`, `FFMPEG_SET`, `BISCOTTI_URL` and `BISCOTTI_TAG`, then `mk/webapp.mk`. |
| `src/main.cpp` | `Biscotti::App` with three hooks: `start` makes the screen, the GamePad and the engine thread, `frame` puts a frame up, `exit` stops them in order. See [lifecycle](lifecycle.md). |
| `src/EngineThread.cpp` | The page in a `Biscotti::Tab`, the GamePad's buttons, touches and keyboard, the players behind `<video>` and `<audio>`, the UI sounds, the error page, and `window.wiiu` for the packed page. |
| `src/AppInfo.h` | `WEBAPP_VERSION("v0.1.0")` and `WEBAPP_DESCRIPTION(...)`, once each. A release's tag has to match the version. |
| `data/web/` | The page. Everything in it is packed to `/vol/content/<app>/`, and `index.html` is the start page. Pages under `/vol/content` can fetch any origin. Other `file://` pages, one on the SD card say, keep the `file:` origin's limits unless the app trusts their folder with `Biscotti::trustLocalFolder`. |
| `data/web/features.html` | A copy of the [feature probe](features.md). |
| `data/env.txt` | The app's default switches, packed to `/vol/content/env.txt`. |
| `data/icon.png`, `boot-tv.png`, `boot-drc.png` | Placeholder Menu icon (128x128) and boot screens (1280x720, 854x480). Replace them. |
| `docs/` | The settings and building pages the README links. The Makefile's `EXPORT_FILES` sends them out with the app. |
| `NOTICE`, `LICENSE` | The third-party list and GPL-3.0, since the app links Biscotti, which is GPL-3.0. See [licensing](licensing.md). |

The template's page shows four things, so a first run says whether the basics work:
- what the feature probe found, from `features.html` in a hidden frame, with a link to the table;
- `window.wiiu`'s version and a few `has()` answers, and a button that calls `window.wiiu.exit()`;
- the app's folders, which the shell puts in the start page's address (`version`, `folder`, `data`,
  `cache`), from `Biscotti::storagePaths`;
- a button that writes a line through `console.log`, which reaches `log.txt`.

## Working on the page

Put an address on the first line of `sd:/wiiu/myapp/start.txt` and the app loads it in place of
the packed page, so a page served from a computer reloads without a new `.wuhb`. That page gets no
`window.wiiu`, since only `file://` pages get the bridge. `make page-check` runs the page's scripts
through `node --check`.

Write for the engine's oldest path: the template's script is plain ES2017. The probe says what
else the engine has, and [developing](developing.md) covers logs, Cemu and crashes.

## Switches

The engine's switches are in [env switches](env-switches.md). The template adds three, read from
`/vol/content/env.txt` and then `sd:/wiiu/<app>/env.txt`:

| Switch | Default | What it does |
|---|---|---|
| `WEBAPP_GAMEPAD=off` | on | Leaves the GamePad dark in place of mirroring the TV. Touch is off with it. |
| `WEBAPP_BRIDGE=off` | on | Keeps `window.wiiu` off the page. |
| `WEBAPP_FOREGROUND=off` | on | HOME doesn't mark the page hidden. |

## Log lines

`log.txt` in the app's folder, each line also in the system log:

| Line | When |
|---|---|
| `app: <app> starting, ProcUI up` | `Biscotti::App` is up. |
| `<App> v0.1.0` | The shell's first line. |
| `storage: <app> at ..., data ..., <N> MiB free` | The paths and free space. |
| `TV <w>x<h> through GX2, GamePad mirrors it, ...` | The screen started. |
| `engine up in <n> ms` | `Biscotti::initialize` returned. |
| `bridge: window.wiiu for file:// pages, WEBAPP_BRIDGE=off for none` | The bridge is on. |
| `load: start page file:///vol/content/<app>/index.html?..., from the app's content, ...` | The first load. |
| `load: page up <n> ms after start` | The first page finished. |
| `webapp: page up` | The page's script ran. |
| `webapp: window.wiiu version <x.y.z>, gamepad yes, ...` | The page sees the bridge. |
| `webapp: features: <n> rows: <n> have, ...` | The probe finished in the frame. |
| `biscotti-features: probe 1, ...` | The probe's own lines, see [features](features.md). |
| `foreground: released, the page hidden` and `acquired` | HOME and back. |
| `exit: the page asked to leave, back to the Wii U Menu` | The page's Back to the Wii U Menu button. |
| `app: <app> closed` | The end. |

## Publishing

In my dev repo, `scripts/export wiiu/MyApp vX.Y.Z` stages the app the way it does a plugin: the Makefile, README,
LICENSE, NOTICE, `docs/`, `src/`, `data/`, `mk/webapp.mk` and `mk/webapp/`, the toolchain's Dockerfile and
the license texts. A web app's public repo also gets a `.gitmodules` with the engine in `biscotti/`,
and the Makefile's `BISCOTTI` points there. The engine isn't copied. On `--push`, the submodule is
pinned at the commit `BISCOTTI_TAG` names in `BISCOTTI_URL`, and the export stops when that tag
isn't there. The export's own build links the staged app against `webkit/` here, so build the engine
first.

The public repo's workflow checks `src/` and the page on every push and builds the engine and the
`.wuhb` for a tag.

An app made with `./new-app` has no `scripts/export`. Put its folder in a git repo with `licenses/`,
LICENSE and NOTICE in it, and add the Biscotti repo as a submodule in `biscotti/` with the Makefile's
`BISCOTTI` pointing there, so the source says which Biscotti it's built from. A release needs the
`.wuhb`, NOTICE, `licenses/` and a link to that source. [Licensing](licensing.md) has what each
component asks for.
