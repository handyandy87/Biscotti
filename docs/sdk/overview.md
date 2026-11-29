# Biscotti SDK overview

Biscotti is the layers a Wii U app needs to run on Cafe OS, with a WebKit engine on top. This page
names the layers, says what an app gets from them, and states the direction for splitting them
into a core and a web layer. Everything here is in `webkit/` unless a path says otherwise.

## Layers

| Layer | Where | What it is |
|---|---|---|
| Engine | `port/`, `webkitty.patch`, `src/` | WTF, JavaScriptCore with the asm LLInt and the baseline and DFG JITs, WebCore with Cairo painting on the CPU, and WebKitLegacy with the Wii U embedding in `port/Source/WebKitLegacy/wiiu`. `src/` is fetched, never committed. |
| Embedding API | `port/Source/WebKitLegacy/wiiu/Biscotti.h`, `BiscottiBrowsing.h`, `BiscottiVersion.h` | Namespace `Biscotti`: `initialize`, `shutdown`, `iterate`, `View`, `Player`, `mapHost`, trust roots, ad filter, disk cache size, cookie jar location. |
| Bridge | `port/Source/WebKitLegacy/wiiu/Bridge*.{h,cpp}`, `PlayerBinding.*` | `window.wiiu` for page script. See [window.wiiu](window-wiiu.md). |
| Platform layer | `present/` | The TV and the GamePad through GX2 (`Screen`), the page and its compositor (`ComposedPage`), controller input (`GamePadInput`), the system keyboard (`KeyboardFlow`), the media controls and toolbar, YUV drawing, the GLSL shaders in `present/shaders/`. |
| Media | `media/` | The player behind `Biscotti::Player`: HLS, MPEG-TS and MP4 demuxing, the console's H.264 decoder, FFmpeg audio and software video, AX audio output, the router that picks a path, the element players behind a page's `video` and `audio`, and the thread watchdog. `media/moonlight` holds the GPL-3.0 files. |
| Compatibility library | `deps/compat/` | `libwiiucompat`: what wut leaves out for the libraries and the engine. Atomics, pthread key hooks, `posix_memalign`, `getentropy`, clock and time zones, file calls, the SD writer, threads, a malloc. |
| Build support | `espresso/`, `crt-order.ld`, `check-*.py`, `deps/build.sh` | The assembler wrapper that makes `lwarx`/`stwcx.` atomic across Espresso's cores, the link order script, the checks every app's link runs, and the cross build of the libraries. |
| Apps | `webtest/`, `browsertest/`, `jsctest/` and the other test apps here; `../biscottiweb`; `../wiiu/TwitchU` | Each app has a `main`, links the layers it needs and runs its own ProcUI loop. |

[POSIX status](posix.md) says which libc calls work on Cafe OS and which were measured. `posixprobe` runs one check per row.

[Native apps](native.md) covers the Biscotti core, the parts an app with no WebKit links.

The test apps are listed in [docs index](../README.md) with the page that covers each.

The rest of the SDK pages: [native API index](api.md), [versions and support](versioning.md),
[JS runtime](js-runtime.md) with the [TypeScript declarations](window-wiiu.d.ts) for `window.wiiu`,
the [compatibility table](compat.md), [lifecycle](lifecycle.md), [logging](logging.md),
[storage](storage.md), [stability](stability.md), [features](features.md), [capabilities](capabilities.md),
[SDL2](sdl.md) and [releasing](releasing.md).

## What an app gets

- A web view: load a URL or HTML, run script, paint, key, pointer and scroll input, text fields
  reported out so the app can raise the keyboard, back and forward, ad blocking, user agent,
  user style sheet, form control skin.
- Compositing on the app's GPU through `startCompositing`, so a page draws as a GX2 texture.
- Two screens through `present/Screen`: a layout for each, video under the page, the page over it,
  the app's own quads and image, and the system keyboard over everything, at vsync.
- GamePad input as edges and events, and touch as pointer input for the page.
- Video and audio: `Biscotti::Player` for an app that plays streams itself, and element players that
  back a page's media elements.
- Networking for the engine: curl with HTTP/2, OpenSSL, the Mozilla roots, extra trust roots from
  the app, and `mapHost` to send a name to an address.
- Storage under the app's data directory: cookies, web storage, SQLite, the HTTP disk cache.
- Time and threads: the clock with the console's time zone, thread placement on cores, and the
  watchdog that reports stuck threads.
- The link checks listed under Build support.

What an app writes itself today: the ProcUI loop (each app has its own copy), logging, settings,
focus navigation, drawing outside the page, and any native UI. The [capabilities](capabilities.md)
page lists each of those with where the code stands.

## Two tiers

From 0.2 Biscotti has two tiers:

- The native tier: the core's components and their headers ([native apps](native.md)), which a
  game, player or tool links with no WebKit.
- The web tier: the engine, `Biscotti::View` and `window.wiiu`, for an app whose UI is a page.

The native tier doesn't have everything below yet; [capabilities](capabilities.md) says what it
has. The rest of this section is the direction: a core with no WebKit and a web layer on top of it.

- The core: lifecycle, input, storage, networking, audio and video, drawing and text, and system
  information, as a native C and C++ API. A native app links only the core.
- The web layer: the engine, `Biscotti::View` and `window.wiiu`, built on the core. The web engine
  is one consumer of each core service, and a native app is another.

The basis is the size of the link. In the linker maps of webtest, Biscotti Web and TwitchU, WebCore
and JavaScriptCore are about 34.6 MiB of the roughly 47 MiB of text, and the three apps use 55 to 56
MiB of the loader's 64 MiB code area. jsctest, which links no WebCore, uses 16.8 MiB. A native app
that links the libraries a core would carry (OpenSSL, curl, SQLite, FFmpeg, Cairo, FreeType, the
image decoders and the shared layers) comes to an estimated 7 to 10.5 MiB. That estimate is an
inference from the webtest map, not a measured build.

Today's code already puts most of the core in shared folders: `present/`, `media/`, `port/` and
`deps/compat/`. Lifecycle (the ProcUI loop), logging and a general native HTTP client are the
parts that are only inside apps or only inside the engine.
