# Biscotti documentation

Pages by topic. The first group is the engine and platform reference, the second the test apps, the
third the reference for building an app on Biscotti.

## Engine and platform

| Page | What it covers | Read it for |
|---|---|---|
| [engine.md](engine.md) | What the engine is and how the port is laid over webkitty. | Where the code comes from. |
| [building.md](building.md) | Build tools, make targets, the link checks, ccache, the libraries, FFmpeg sets, ICU data. | How do I build it? Why did my link delete the ELF? How big is the code area? |
| [runtime.md](runtime.md) | Threads and their cores, the launch log lines, the SD card writer, cookies, storage, timing, the memory watchdog, the console's limits. | Which thread runs what? Where did the start go? What does the console do that an emulator doesn't? Where do writes go? |
| [media.md](media.md) | The player, the router, audio, Web Audio, the page's media elements, `window.wiiu.player`. | How does video and audio play? Which codecs? How does a page's player reach the console's decoder? |
| [display.md](display.md) | The screen, the GamePad and TV layouts, the compositor and its costs, the screensaver, Wii Remotes and the Pro Controller, the console browser's own assets. | How is a frame put together? What does a paint cost? How do controllers drive a page? |
| [ui-sounds.md](ui-sounds.md) | The browser archive event behind each UI sound name, measured, and the events too harsh for taps. | Which sound does a tap, A or B make? Which event should a new app use? |
| [web.md](web.md) | `window.wiiu`, the web features the engine supports, fonts, color-scheme, OffscreenCanvas. | Which web features work? What does a page see? |
| [network.md](network.md) | Connections, HTTP/2, TLS, certificates and their edge cases. | Why does a host fail to connect? What does TLS accept? |
| [compat-log.md](compat-log.md) | `COMPAT_LOG`: the SD file of page script errors by origin and class, what it holds, how to send it. | What does compat.log hold? How do I turn it on? |
| [status.md](status.md) | Where the engine stands: measurements and what runs. | How fast is it? What works today? |
| [license.md](license.md) | The license and notices. | What license is this under? |

## Test apps

| Page | Apps | Read it for |
|---|---|---|
| [tests-webtest.md](tests-webtest.md) | webtest | Running a page on the whole engine; its SD files and keys. |
| [tests-browser.md](tests-browser.md) | browsertest, tlstest, redditprobe | The browsing layer's checks, the TLS test and Reddit's feeds through the network stack. |
| [tests-input.md](tests-input.md) | kpadtest, wiimotetest | KPAD and WPAD, and the Wii Remote reader run the way an app runs it. |
| [tests-jsctest.md](tests-jsctest.md) | jsctest | JavaScriptCore on the console, its modes and caches. |
| [tests-media.md](tests-media.md) | playertest, vodtest, audioprobe | The player's pieces, the VOD backend and the audio path of a streaming music app. |
| [tests-graphics.md](tests-graphics.md) | screentest, texmaptest, painttest, gx2test | GX2 drawing, textures and paint costs. |
| [../testclient/README.md](../testclient/README.md) | testclient | One native app that runs the tests that need no hands by itself, asks for the ones that need you, and leaves one results file. |
| [tests-core.md](tests-core.md) | atomictest, entropytest, entropytest-v2, clocktest, clockdst, clockmalloc, sockettest, fstest, posixprobe, miifiles | Atomics across cores, randomness, the clock, malloc, sockets, files, one line per POSIX row. |

## SDK reference

| Page | What it covers |
|---|---|
| [sdk/overview.md](sdk/overview.md) | The layers, what an app gets, and the planned split into a core and a web layer. |
| [sdk/capabilities.md](sdk/capabilities.md) | Each capability, its status and the file that has it. |
| [sdk/stability.md](sdk/stability.md) | `BISCOTTI_VERSION`, and which declarations and headers are public, provisional or internal. Written by `check-stability.py`. |
| [sdk/window-wiiu.md](sdk/window-wiiu.md) | The `window.wiiu` bridge: version, capability query, every member. |
| [sdk/lifecycle.md](sdk/lifecycle.md) | `Biscotti::App`: the ProcUI loop, the app's hooks, HOME, the flush at release and the exit order. |
| [sdk/media.md](sdk/media.md) | `Biscotti::Media` for native apps: a file's tracks and samples, audio to PCM, video to the screen, codecs. |
| [sdk/net.md](sdk/net.md) | `Biscotti::Net` for native apps: the link and a wait, tuned sockets, an HTTP GET with cancel, UDP discovery. |
| [sdk/logging.md](sdk/logging.md) | `Biscotti::Log`: levels, `log.txt`, the page's console, its switches. |
| [sdk/profiling.md](sdk/profiling.md) | The sampling profiler: `profile.txt`, what an app calls, its log lines. |
| [sdk/env-switches.md](sdk/env-switches.md) | Environment variables and `env.txt` switches with their read sites, and which topic page describes the rest. |
| [sdk/assets.md](sdk/assets.md) | The policy on Nintendo's files and the loader that reads them from the console. |
| [sdk/posix.md](sdk/posix.md) | The POSIX calls by family: status, whether a test measured it, and what a port should avoid. |
| [sdk/licensing.md](sdk/licensing.md) | Each component's license and what it asks of an app. |
| [sdk/shaders.md](sdk/shaders.md) | Compiling an app's GLSL to GX2 shaders at build time with `mk/shaders.mk`. |
| [sdk/draw2d.md](sdk/draw2d.md) | Biscotti2D: layers on the TV and GamePad, and drawing shapes, PNGs and text on them with cairo. |
| [sdk/input.md](sdk/input.md) | Biscotti::Input: the GamePad, Wii Remotes and Pro Controllers in slots, with events, rumble and the system keyboard. |
| [sdk/audio.md](sdk/audio.md) | Biscotti::Audio: PCM streams, WAV sounds and the UI sounds, routed to the TV, the GamePad or both. |
| [sdk/features.md](sdk/features.md) | The feature probe page: rows, states, log lines, where it is and its test. |
| [sdk/developing.md](sdk/developing.md) | Building, putting an app on the console, the SD layout, logs, Cemu, crashes and hangs. |
| [sdk/first-app.md](sdk/first-app.md) | Your first Biscotti app: the webapp template, what's in it, its switches, log lines and export. |
| [sdk/first-native-app.md](sdk/first-native-app.md) | Your first native app: the nativeapp template on the Biscotti core, what's in it, its switches, log lines and export. |
| [sdk/clean-checkout.md](sdk/clean-checkout.md) | From a clone of the Biscotti repo to a web app: `new-app`, the build, what I ran and what's open. |
| [sdk/releasing.md](sdk/releasing.md) | How a Biscotti release goes out: the checklist, a release candidate, and a proposal for one way to pin Biscotti. |
| [sdk/storage.md](sdk/storage.md) | The app's paths and free space API, and every file an app writes on the SD card and who owns it. |
| [sdk/api.md](sdk/api.md) | The native headers an app includes, what each gives, its mark and its page. |
| [sdk/versioning.md](sdk/versioning.md) | Biscotti's and `window.wiiu`'s version numbers, what each mark promises, the ABI statement and the support statement. |
| [sdk/js-runtime.md](sdk/js-runtime.md) | What script can rely on in a page, by ECMA-429's list, the limits and how to bundle npm code. |
| [sdk/window-wiiu.d.ts](sdk/window-wiiu.d.ts) | TypeScript declarations for `window.wiiu`, checked against the bridge by `check-wiiu-dts.py`. |
| [sdk/compat.md](sdk/compat.md) | The compatibility table: site or API, symptom, fix route and date. No measured rows until the console run. |

## Maintaining the docs

`scripts/docs-links` checks that every relative link and anchor in `webkit/README.md` and this
folder resolves. CI runs it. `check-env-docs.py` fails when the code reads a switch that no README
or page here mentions. `check-thread-local.py` fails when a `thread_local`, `__thread` or
`_Thread_local` sits outside a Mac-only guard, since the console's link refuses TLS relocations.
A page for a new test app or topic gets a row in the table above.
