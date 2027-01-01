# Capabilities

What an app built on Biscotti can rely on, checked against the code on main at commit 3ccf308c, Biscotti 0.2.0 (first checked at 0.1.0 on fb88d934).
Each row is one capability.

Status:

- Have: in the code and used.
- Partial: some of it is there. The Notes column says what.
- App only: written inside one app, not in a shared layer, so another app can't use it yet.
- Not found: nothing in the tree. The row is a capability Biscotti is meant to offer.
- Unverified: I couldn't confirm it from the code.

The letter after the status says what a console has seen of it:

- C: it has run on a console. The first Test Client run and the hands-on runs of the apps (both 2026-10-05) are what I counted. The Notes say what showed up.
- B: built and tested on the Mac or in Cemu only, or the console run it needs hasn't happened.
- U: I found no run either way.

A row with no letter is a capability nothing in the tree provides, so there is nothing to run.

Layer: shared means `present/`, `media/`, `port/` or `deps/compat/`, so every app links it. A
shared capability still needs a public API before an app outside this repo can call it.

## Application lifecycle

| Capability | Status | Where | Notes |
|---|---|---|---|
| ProcUI loop | Have C | `present/BiscottiApp.h` `App::run` | `Biscotti::App` runs WHBProc's loop and calls the app's `AppHooks`. webtest, Biscotti Web, TwitchU, LitefinU, Reddit and the web app template run on it; Connect still has its own loop. Provisional. See [lifecycle](lifecycle.md). The HOME exit hung the console on Twitch, LitefinU and Biscotti Web in the 2026-10-05 hands-on run; Connect exited clean. The release fix is on main and a console hasn't re-run it. |
| Suspend and resume callbacks | Have C | `present/BiscottiApp.h` `AppHooks` | `suspend` and `resume` on ProcUI's release and acquire. The screen, audio, decoder, input and paint workers keep their own callbacks. |
| Shutdown callback | Have C | `present/BiscottiApp.h` `AppHooks`, `Biscotti.h` `shutdown` | `exit` after the loop ends, before ProcUI's shutdown; the engine thread calls `Biscotti::shutdown()`. No power-off hook beyond ProcUI's exit. |
| Foreground and background state | Have U | `present/BiscottiApp.h` `App::foreground`, `App::takeForeground` | A query and a queue for the engine thread. Pages get `window.wiiu.app`'s `state`, `onsuspend`, `onresume` and the `wiiususpend` and `wiiuresume` events. |
| Nudge on suspend | Have B | `present/BiscottiApp.h` `writerAtRelease` | The SD card writer is asked for a pass at release (`wiiu_writer_nudge`) and the release doesn't wait for it, so what's queued goes out while the HOME menu is up or once the app is back. Before that, at 120, the engine thread's `Biscotti::saveStorage()` queues the cookie jar's and web storage's waiting changes, waited on up to 250 ms (`BISCOTTI_APP_SAVE_MS`, 0 turns it off), so they go out with the nudge's pass. `BISCOTTI_APP_FLUSH_MS=<n>` waits up to n ms (at most 500) instead, `BISCOTTI_APP_LOOP=legacy` leaves the writer alone. This is the HOME freeze fix. The release path with it hasn't run on a console. |
| Launch arguments | Not found | | Nothing in `present/` or the apps reads the system's launch arguments. Biscotti Web's launch path is unverified. |

## Input

| Capability | Status | Where | Notes |
|---|---|---|---|
| Buttons and sticks | Have C | `present/GamePadInput.h`, `present/WiimoteInput.h` | GamePad buttons and sticks, and Wii Remotes and the Pro Controller through KPAD. Events carry any VPAD hold bit. The TV key map is in `present/GamePadControls.h` and reaches pages as `window.wiiu.app.keys`. Test Client run 1: 16 of 16 GamePad buttons, 8 of 8 stick corners, a Wii Remote's 10 of 10 buttons. |
| Controller hot-plug | Partial B | `present/WiimoteInput.h`, `window.wiiu.input` | Native apps get connect and disconnect events from `BiscottiInput`, and a slot whose controller drops keeps its slot until it's gone. A page's `remotes()` asks again on each call, with no event. No run on a console plugged or unplugged a controller. |
| GamePad touch | Have C | `present/GamePadInput.h` | Touch down, move and up events. Test Client run 1: 24 of 24 touch cells, first touch at 19 ms. |
| Pointer events for pages | Have C | `Biscotti.h` `Pointer` | `Biscotti::Pointer`, with `View::pointer` and `View::scroll`. A Wii Remote's pointer hit 88 percent of the targets in Test Client run 1. |
| System keyboard | Have C | `present/KeyboardFlow.h`, `present/Screen.cpp` | Raised for a focused text field. Test Client run 1 measured it: up in 16 ms, down in 240 ms, the split between the app and the keys works, and B deletes a character instead of closing it. Open: a tap on a still-focused field reopening it (#1202), and the Reddit login page's keyboard, which crashed the console in the hands-on run. |
| Focus navigation | App only U | `wiiu/BiscottiWeb/` | |
| Motion | Partial U | `present/WiimoteInput.h` | MotionPlus is switched on per remote and feeds the pointer. No motion data for apps or pages. Test Client run 1 read a GamePad shake of 1.86 g through its own probe. |
| Rumble | Have C | `present/WiimoteRumble.h`, `window.wiiu.input` | Patterns and pulses on a Wii Remote, gated to 200 ms on, 500 ms off, 4 pulses. GamePad rumble stays in Biscotti Web behind `BISCOTTI_WEB_RUMBLE`. Test Client run 1: a Wii Remote's rumble was felt. |
| `window.wiiu.gamepad` | Have B | `present/GamePadPage.h`, `BridgeCapabilities.h` | Button and stick state, events, `setMapping` and `releaseKeys`. Provisional. See [window.wiiu](window-wiiu.md). |

## Storage

| Capability | Status | Where | Notes |
|---|---|---|---|
| SQLite | Partial U | `port/Source/WebKitLegacy/wiiu/Biscotti.cpp` (the `SQLite` step) | SQLite's `unix-none` VFS is the default. No custom VFS. |
| HTTP cache | Have C | `webkit/port/Source/WebCore/platform/wiiu/DiskCache*WiiU.h` | A per-file disk cache with layout, freshness and size limits. A start after hours away can take 9 to 19 s while the index loads. |
| Key-value store | Not found | | |
| Cookie jar | Have U | `Biscotti.h` `cookiesKeptOnDisk`, `BiscottiInternal.h` `reopenCookieJar` | `reopenCookieJar` is for tests. `data/cookie.jar.db` on the SD card, written by the SD card writer, with the changes saved at suspend through `Biscotti::saveStorage()`. |
| Credential store | App only U | `wiiu/SpotifyConnectU/` | Connect keeps its sign-in in `credentials.bin` itself. Nothing shared. |
| Web storage | Have U | `BridgeCapabilities.h` | localStorage and IndexedDB. |
| Storage paths and free space | Have C | `StoragePaths.h`, `VolumeSpace.h`, `Biscotti.h` `initialize` | `storagePaths(app)`, `freeSpace(path)` and `describe`; `initialize(dataDirectory, resourceDirectory)` takes the paths. `freeSpace` takes the first nonzero `statvfs` answer up the folders, with a second query for each that is where the console's FSA count goes. Test Client run 1 found `statvfs` giving zeros on the SD card; libwiiucompat answers from FSA now and a console hasn't re-run it. See [storage](storage.md). |

## Networking

| Capability | Status | Where | Notes |
|---|---|---|---|
| Native HTTP client | Partial C | `media/BiscottiNet.h`, `media/CurlFetcher.cpp`, `media/CurlRangeFetcher.cpp` | `Biscotti::Net` has a small HTTP GET with cancel. `CurlFetcher` has POST, cookies and HTTP/2 inside the media layer, with no public API. Test Client run 1: 2 MiB at 3.44 MiB/s with the 128 KiB receive buffer, 0.50 MiB/s with the default 8 KiB. |
| TLS and certificates | Have C | `webkit/fetch.sh:53`, `Biscotti.h` `addTrustRoots` | OpenSSL, the Mozilla roots, `addTrustRoots` for more. Test Client run 1: handshakes of 110 to 158 ms to Google, Twitch, Reddit and Spotify. |
| Host-mapping hook | Have C | `Biscotti.h` `mapHost` | `Biscotti::mapHost`. |
| WebSockets | Have B | `webkit/browsertest/netcheck/`, `webkit/port/CMakeLists.txt` | In the engine, through curl. No native API. The netcheck page passes in Playwright's WebKit on the Mac and is the console check; it hasn't run on a console. |
| Network status | Have C | `media/BiscottiNet.h`, `window.wiiu.wake` | `Biscotti::Net` link state and a wait for it; `window.wiiu.wake.network()` gives a page the address, netmask and broadcast, or null with no link, on pages that have `wake`. Biscotti Web's settings also read nn::ac. |
| Entropy | Have C | `deps/compat/entropy.c` | `getentropy` times scattered writes against the time base, checks the bytes and fails with EIO when the checks trip. OpenSSL seeds from it and TLS from the console works. See [posix](posix.md). |
| Local discovery | Have B | `Discovery.h`, `DiscoveryBinding.cpp` | `window.wiiu.discovery`: a UDP broadcast probe on ports the app names, and `Biscotti::Net` has the native side. Provisional. No mDNS. Its console run is pending. |

## Rendering, UI and text

| Capability | Status | Where | Notes |
|---|---|---|---|
| GX2 screen setup | Have C | `present/Screen.h`, `present/Screen.cpp` | TV and GamePad surfaces, vsync. |
| Screen layouts | Have C | `present/Screen.h` | `Layout` per screen. |
| Shaders | Have C | `present/shaders/`, `webkit/Makefile` | `make shaders` runs the build-time GLSL compiler. |
| 2D drawing API | Partial C | `present/Biscotti2D.h`, `wiiu/BiscottiWeb/src/Layer.cpp` | `Biscotti2D` is the native one: filled and stroked rectangles, PNG images, text, clipping, no gradients or transforms. The Test Client's screens draw with it on a console. Biscotti Web's layer is separate and `Screen`'s. |
| UI toolkit | App only C | `wiiu/BiscottiWeb/` | Shell, settings and bookmark screens. |
| Text rendering | Have C | WebCore with cairo, freetype, harfbuzz | Inside WebCore. CJK fonts are read from the console (unverified). |
| Image decode | Have C | WebCore with libpng, libjpeg-turbo, libwebp | Inside WebCore. |
| Wii U look | Partial C | `reference/` | The assets are Nintendo's. See [assets](assets.md). |
| UI sounds | Have B | `present/AppSounds.h`, `window.wiiu.sound` | The console browser's sounds for an app that reads them at run time, one per role as [ui-sounds.md](../ui-sounds.md) lists. Provisional. The Test Client's sound check is the console run, and it hasn't been done. |

## Media

| Capability | Status | Where | Notes |
|---|---|---|---|
| Player | Have C | `Biscotti.h` `Player`, `media/` | `Biscotti::Player` includes seek. |
| Routing | Have C | `media/Router.cpp`, `media/ElementRouter.cpp` | Live H.264 to the hardware path, the rest to FFmpeg. |
| Video surface | Have C | `present/Screen.h`, `media/` | Under the page. |
| Audio output | Have C | `media/AudioOutput.cpp`, `present/BiscottiAudio.h` | AX output up to 5.1, with the fold to the TV's setting; TV, GamePad or both. Test Client run 1: stereo and 5.1 each played 3 s with no underruns. `BiscottiAudio` puts nothing on the surround speakers itself. No Wii Remote speaker. |
| Audio decode, resample, mix | Have C | `media/AacDecoder.cpp`, `media/AudioDecoder.cpp` | AAC, MP3, AC-3 and E-AC-3 through FFmpeg, with the fold and a limiter. Test Client run 1 decoded AAC 5.1 and AC-3 on a console; both fold to 2 channels. |
| Codec set | Partial B | `webkit/deps/ffmpeg-sets.txt` | Sets named web, today, tier2 and full. Opus, FLAC and Vorbis are in tier2 and full and play only with `PLAYER_AUDIO_FORMATS=1`. No console run of those three. |
| `window.wiiu.player` | Have C | `Bridge.cpp`, `PlayerBinding.cpp` | See [window.wiiu](window-wiiu.md). |

## Web engine embedding

| Capability | Status | Where | Notes |
|---|---|---|---|
| Web view | Have C | `Biscotti.h` `View` | `Biscotti::View`: load, navigate, reload, stop, script, paint. |
| Public header | Have C | `Biscotti.h`, `BiscottiBrowsing.h`, `BiscottiVersion.h` | Every declaration marked public, provisional or internal, listed in [stability](stability.md). `BISCOTTI_VERSION` is 0.2.4. Test hooks are in `BiscottiInternal.h`. |
| `window.wiiu` bridge | Have C | `BridgeVersion.h`, `BridgeCapabilities.h` | Versioned, with a capability query. |
| Miiverse post thumbnail | Have B | `CommunityBridge.h`, `CommunityOlvPost.h`, `CommunityFormat.h` | `thumbnail`: a JPEG beside `externalImage`, 171x96 with an 800x450 picture, 171x103 with 400x240, 171x128 with 320x240; 1 to 131,072 bytes, 524,288 with the picture. Refused as `unproven` without `unproven.thumbnail`. Community version 3, bridge 1.26.0. Mac tests and a fake library only; no console has run it. See [window.wiiu](window-wiiu.md). |
| Miiverse post body memo | Have B | `CommunityBridge.h`, `CommunityOlvPost.h`, `CommunityFormat.h` | `bodyMemo`: 320x120 top-down RGBA the engine wraps as a memo TGA. Refused as `field` with nonempty text. Community version 3, bridge 1.26.0. Mac tests and a fake library only; no console has run it. See [window.wiiu](window-wiiu.md). |
| Miiverse post stamps | Have B | `CommunityBridge.h`, `CommunityOlvPost.h`, `CommunityFormat.h` | `stamps`: 1 to 100 entries of 100x100 or 200x200 RGBA, 256 KiB of pixels in all, offered to the Post App one at a time. Community version 3, bridge 1.26.0. Mac tests and a fake library only; no console has run it. See [window.wiiu](window-wiiu.md). |
| Miiverse post feeling | Have B | `CommunityBridge.h`, `CommunityOlvPost.h`, `CommunityFormat.h` | `feeling`: integer 0 to 5. The value names aren't known. Community version 3, bridge 1.26.0. Mac tests and a fake library only; no console has run it. See [window.wiiu](window-wiiu.md). |
| Miiverse post search keys | Have B | `CommunityBridge.h`, `CommunityOlvPost.h`, `CommunityFormat.h` | `searchKeys`: 1 to 5 strings of 1 to 50 UTF-16 units in slots 0 up. Refused as `field` with a nonempty `searchKey`. Community version 3, bridge 1.26.0. Mac tests and a fake library only; no console has run it. See [window.wiiu](window-wiiu.md). |
| Miiverse pending state | Have B | `CommunityBridge.h`, `Community.h` `Service::pending`, `CommunityBinding.cpp` | `window.wiiu.community.pending`: true from a `post` or `open` the engine took until the screen has the foreground, the answer, or 20 s; the `wiiucommunitypending` event on each change. Community version 4, bridge 1.27.0. Mac tests and a fake library only; no console has run it. See [window.wiiu](window-wiiu.md). |
| Content policy hooks | Have C | `Biscotti.h` `setAdFilterList`, `setAdFilterListInBackground`, `setFormControlSkin`, `setUserStyleSheet` | Ad filter list, form control skin, user style sheet, error pages. |
| JS runtime | Partial B | `window.wiiu.d.ts`, `template/data/web/features.html` | The web APIs a script can rely on, by ECMA-429's list, with limits and a bundling recipe. Most rows are unverified until the feature probe runs on a console. Iterator helpers, set methods and the rest of 2.50's defaults are on; `Temporal` and `DisposableStack` are off. `WebAssembly` is its own row. See [js-runtime](js-runtime.md). |
| WebAssembly | Not found | `webkit/Makefile` `JSC_WASM` | A Mac-only interpreter build option (`WEBKIT_WASM=1`, little-endian typed arrays, 64 MiB per memory). The PowerPC lowering for the Wasm interpreter doesn't exist, so no console engine builds with it. |
| JS engine tiers | Have C | `webkit/Makefile`, `scripts/int-build` | The staged builds run the asm LLInt with the baseline and DFG JITs. `WEBKIT_JIT=0` runs the asm LLInt alone and `WEBKIT_DFG=0` stops at the baseline JIT; the asm LLInt alone ran on a console in the 2026-10-03 battery. CLoop is a build of its own (`int-build --flavor cloop`). The "js tiers:" line in log.txt says what ran; it hasn't been seen on a console. `WEBKIT_JIT_ROUNDING=1` turns on the DFG's inline rounding, off by default and never run on a console. |

## System information

| Capability | Status | Where | Notes |
|---|---|---|---|
| Language and region | App only C | `wiiu/BiscottiWeb/src/ConsoleSettings.cpp` | The Test Client read USA, English and the UTC offset from the console. |
| Audio setting (mono, stereo, surround) | Have B | `media/AudioDecoder.cpp`, `media/AudioOutput.cpp` | The TV's setting is read when a stream opens. The console run that switches it is pending. |
| Parental controls | App only U | `wiiu/BiscottiWeb/src/Parental.cpp` | |
| Date, time and time zone | Have C | `deps/compat/clock.c`, `deps/compat/clockzones.c` | Daylight saving from the console's time zone id. Test Client run 1 read the offset; a console run of the daylight saving change is pending. |
| Idle and screensaver | Have B | `present/Idle.h`, `present/IdleScreen.h`, `window.wiiu.idle` | An idle manager, a screensaver and a hold for a page that plays. Provisional. |
| Battery | Partial U | `present/BiscottiInput.h`, `present/WiimoteBattery.h` | A Wii Remote's or Pro Controller's battery, 0 to 4, and charging, reach apps and pages, and `WIIMOTE_BATTERY_ICON=1` draws it. The console's own and the GamePad's aren't read. |

## Diagnostics

| Capability | Status | Where | Notes |
|---|---|---|---|
| Logging | Have C | `BiscottiLog.h`, `deps/compat/diag.c` | `Biscotti::Log`: system log and `log.txt`, four levels, `LOG_LEVEL`, the page's console through it, `log.prev.txt`. Provisional. See [logging](logging.md). |
| Crash reports | Unverified | |  |
| Watchdog | Have C | `media/ThreadWatch.cpp`, `BiscottiInternal.h` `checkThreadSuspend` | `ThreadWatch` and `Biscotti::checkThreadSuspend`. It fired on core 2 in the Biscotti Web Reddit freeze. |
| Profiler | Have C | `present/BiscottiProfile.h`, `present/profiler.cpp` | `app.profile()` on `Biscotti::App`: on with `profile.txt`, nothing when off. Biscotti Web drives the sampler directly. Provisional. See [profiling](profiling.md). |
| Network trace | Have U | `webkit/webkitty.patch` | `WEBKIT_CURL_VERBOSE`. |

## Threading and platform primitives

| Capability | Status | Where | Notes |
|---|---|---|---|
| Safe locks and atomics | Have C | `espresso/` | `dcbst` before every `stwcx.`, checked at link. |
| Threads on chosen cores | Partial C | `webkit/webkitty.patch`, `deps/compat/threads.c` | Affinity is set by the engine and the apps. |
| Timers | Not found | | Nothing for a native app: `BiscottiApp.h` has no timer or callback API, and the app polls in its frame. Pages have `setTimeout` and `setInterval`. |

## Developer experience

| Capability | Status | Where | Notes |
|---|---|---|---|
| App template | Partial B | `wiiu/templates/webapp`, `wiiu/mk/webapp.mk` | `scripts/new-project webapp Name`. Lives beside the plugin and module templates, not in the engine's folder. See [your first Biscotti app](first-app.md). |
| Build integration for outside apps | Partial B | `template/`, `new-app`, `mk/webapp.mk` | `./new-app Name` makes an app beside a Biscotti checkout that builds against it. Syntax and page checks and the fetch are proven from a clean clone; the engine build and link from one aren't yet. See [from a clean checkout](clean-checkout.md). |
| API docs | Partial | this folder | An index of the native headers in [api](api.md), the stability table, the JS runtime page, TypeScript declarations and the compat table (empty until the console run). Versions and the support statement are in [versioning](versioning.md). |
| Feature probe | Have B | `template/data/web/features.html` | One page that prints which web APIs the engine has. See [features](features.md). Console run pending. |
| Sample apps | Partial B | `webkit/samples/`, `webkit/*test/` | Native: `coresample`, `draw2d`, `inputdemo`, `audiodemo`, `biscottiplayer`, `netdemo`, `mediatest`, and `sdl2sample`, a plain SDL2 wuhb. One test app per web area. The samples ran in Cemu or on the Mac. The Test Client is the native app that has run on a console. |

## Native tier at 0.2

What an app with no WebKit gets from the core headers at 0.2.0. Every header here is
provisional. [Native apps](native.md) has the components and [first native app](first-native-app.md)
the template.

| Capability | Status | Where | Notes |
|---|---|---|---|
| ProcUI loop with no page | Have C | `present/BiscottiApp.h`, `samples/coresample` | `pageLoaded` is optional, so a native app runs the same loop. The Test Client is a native app and ran on a console. `coresample` starts in Cemu and hasn't run on one. |
| Log and paths | Have C | `BiscottiLog.h`, `StoragePaths.h` | Same as the web apps: the system log, `log.txt` and `sd:/wiiu/<app>/`. |
| TV and GamePad surfaces | Have C | `present/BiscottiScreen.h` | A clear color and layers on each screen, put up at vsync. Only changed rows go to the GPU. |
| 2D drawing | Partial C | `present/Biscotti2D.h`, `samples/draw2d` | Filled and stroked rectangles and rounded rectangles, PNG images, text in the console's font or a TrueType file, clipping. No gradients, rotation, transforms or multi-line layout. |
| Controllers | Partial C | `present/BiscottiInput.h`, `samples/inputdemo` | GamePad buttons, sticks and touch, Wii Remotes and the Pro Controller by slot, connect and disconnect events, Wii Remote rumble. No Nunchuk or Classic Controller, no motion, no GamePad or Pro rumble. |
| System keyboard | Partial C | `present/KeyboardFlow.h` | In the `input` component, with no call of its own in `BiscottiInput.h`. The Test Client's keyboard probe ran on a console. |
| Audio | Partial C | `present/BiscottiAudio.h`, `samples/audiodemo` | PCM streams, WAV sounds, the UI sound bank, TV, GamePad or both, volume. Stereo at most; no Wii Remote speaker. |
| Media files | Partial C | `media/BiscottiMedia.h`, `samples/biscottiplayer` | MP4 and MPEG-TS from a path or URL, tracks and samples, AAC and the set's other audio to PCM, Opus, FLAC and Vorbis where the set has them and `PLAYER_AUDIO_FORMATS=1` is set, H.264 through the console's decoder. Hardware video is console only. The Test Client decoded AAC 5.1, AC-3 and H.264 on a console. Opus, FLAC and Vorbis haven't run on one. |
| Networking | Partial C | `media/BiscottiNet.h`, `samples/netdemo` | Link state and a wait, a tuned socket, a small HTTP GET with cancel, UDP discovery. No POST, cookies, HTTP/2 or connection reuse; `CurlFetcher` has those for an app that needs them. The Test Client's network module ran on a console. |
| GL or a shader API | Not found | `wiiu/mk/shaders.mk` | `shaders.mk` builds an app's own GX2 shaders. No GL for native apps. |
| SDL2 | Partial B | [SDL2](sdl.md), `webkit/samples/sdl2sample` | A separate app on the `wiiu-sdl2` portlib, never in one process with Biscotti, and no SDL driver set for Biscotti. The sample links, starts and draws in Cemu 2.6; its audio, HOME, touch and sleep haven't run anywhere, and no console has seen it. |
| Native app template | Have B | `wiiu/templates/nativeapp`, `scripts/new-project nativeapp` | Starts with `BiscottiApp`, `BiscottiScreen` and `BiscottiInput`. |

## What a developer can't do yet

In the order I'd expect an outside developer to hit them. "Missing API" means the console can do it and Biscotti has no call. "Console" means a console run is what's missing. "Unbuilt" means nothing is written.

1. Run a native sample on a console. Row: Sample apps. Console: only the Test Client has run there; `coresample`, `draw2d`, `inputdemo`, `audiodemo`, `biscottiplayer`, `netdemo` and `mediatest` ran in Cemu or on the Mac.
2. Quit with HOME and trust it. Row: ProcUI loop. Console: three apps hung the console at HOME in the hands-on run. The fix is on main and hasn't had a console run.
3. Read launch arguments, or keep a setting or a sign-in with a shared call. Rows: Launch arguments, Key-value store, Credential store. Unbuilt. Connect's `credentials.bin` is its own.
4. Draw with more than rectangles, images and text. Rows: 2D drawing, GL or a shader API. Missing API: no gradients, transforms or multi-line text in `Biscotti2D`, and no GL. `shaders.mk` is the way to a custom GX2 shader.
5. Use the controllers beyond the basics. Rows: Controllers, Motion, Rumble. Missing API: no Nunchuk or Classic Controller, no motion data, no GamePad or Pro rumble, no Wii Remote speaker.
6. Make a general HTTP request from a native app. Row: Native HTTP client. Missing API: `Biscotti::Net` has GET only; POST, cookies and HTTP/2 stay inside `CurlFetcher`.
7. Open a WebSocket, or find a device by name, from a native app. Rows: WebSockets, Local discovery. Missing API: pages have WebSockets and a UDP probe, native code has only the probe, and there is no mDNS.
8. Run WebAssembly in a page. Row: WebAssembly. Unbuilt on the console: the interpreter has no PowerPC lowering.
9. Use a timer or a callback in a native app. Row: Timers. Unbuilt. The app polls in its frame.
10. Use SDL2 and Biscotti together, or SDL2 on a console. Row: SDL2. Unbuilt together; the SDL2 sample has run in Cemu only.
11. Read the console's own battery, or a crash report. Rows: Battery, Crash reports. Missing API, and nothing found.
12. Build against Biscotti from a clean clone. Row: Build integration for outside apps. Console: the engine build and link from a clean clone haven't been proven.

## Built but not run on a console yet

Each is on main, passes its Mac checks, and has no console run that shows it works.

- The HOME release path with the writer nudge (Nudge on suspend), and the `home-exit` module in the Test Client.
- The `js tiers:` start line and `WEBKIT_JIT_ROUNDING=1` (JS engine tiers). The `Iterator.concat` flip and the new `web:` and `media:` start lines.
- Opus, FLAC and Vorbis playback behind `PLAYER_AUDIO_FORMATS=1` (Codec set).
- The statvfs and posix fixes from the first Test Client run (Storage paths and free space, and the posix table in [posix](posix.md)).
- Daylight saving from the time zone id (Date, time and time zone).
- `window.wiiu.discovery` and Litefin's Nearby list (Local discovery).
- The Miiverse post extras `thumbnail`, `bodyMemo`, `stamps`, `feeling` and `searchKeys`, each behind its `unproven` flag.
- The netcheck page for WebSocket and streamed fetch (WebSockets).
- The feature probe and the JS tier page (Feature probe, JS runtime).
- A tap on a still-focused field reopening the keyboard (System keyboard).
- The idle manager and screensaver (Idle and screensaver) and the UI sound check (UI sounds).
- The native samples, the native app template and the SDL2 sample.
- `WEBKIT_SCROLL_BLIT=1` and `WEBKIT_COMPAT_SHIMS` in the engine, both off by default.

## Changes since 0.1

- Rows brought up to date: Nudge on suspend (the release asks the writer and doesn't wait; Partial to Have), JS engine tiers (asm LLInt with the JITs, not CLoop), Audio output (5.1 played on a console; Partial to Have), Audio decode (Partial to Have), Entropy (Partial to Have), 2D drawing (`Biscotti2D`; App only to Partial), Native HTTP client and Network status (`Biscotti::Net`), Codec set (Opus, FLAC and Vorbis), SQLite (the path in Biscotti.cpp was out of date), Battery (Not found to Partial: a Wii Remote's), Public header (0.2.0), SDL2 (Not found to Partial: the sample exists), WebSockets (Unverified to Have), Audio setting (Unverified to Have) and Launch arguments and Timers (still Not found, and the Notes say what I looked at).
- New row: WebAssembly.
- New in every status cell: the C, B or U letter. The native tier table has it too.
- New sections: What a developer can't do yet, and Built but not run on a console yet.
