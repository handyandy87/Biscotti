# Biscotti

The web engine and platform layer for Wii U apps. It's WebKit by way of webkitty, the MorphOS WebKit
behind Wayfarer, ported to 32-bit big-endian PowerPC and Cafe OS: WTF, JavaScriptCore with the asm LLInt and the baseline and DFG JITs,
WebCore painting with Cairo on the CPU, and WebKitLegacy with a Wii U embedding in
`port/Source/WebKitLegacy/wiiu`. Apps build on its namespace, `Biscotti`, in `Biscotti.h` and
`BiscottiBrowsing.h`.

Around the engine are the layers an app needs to run on the console.

| Folder | What it is |
|---|---|
| `port/` | The Wii U port of WebKit, laid over webkitty: the `Biscotti` embedding, the `window.wiiu` bridge and the platform code for WTF, JavaScriptCore, WebCore and WebKitLegacy. |
| `present/` | The TV and the GamePad through GX2, the page compositor, controller input and the system keyboard. |
| `media/` | H.264 and AAC playback through the console's decoder, for a page's video and audio and for apps that play streams themselves. |
| `deps/` | The cross build of the libraries, and `deps/compat`, which fills in what wut leaves out. |
| `espresso/` | The assembler wrapper and the checks every app's link runs. |

## What it does

- Loads and draws web pages on the TV, with the GamePad as the touch screen, the keyboard and a
  second screen.
- Runs JavaScript, HTTP/2 and TLS with the Mozilla roots.
- Plays video and audio from a page or from native code.
- Keeps cookies, web storage and a disk cache on the SD card.
- Gives a page a versioned `window.wiiu` object for asking what the app offers and driving the
  app's player.

## Apps built on it

- Biscotti Web (`../biscottiweb`), a web browser for the GamePad and TV.
- TwitchU (`../wiiu/TwitchU`), Twitch's own TV app with the console's decoder.
- Test apps in this folder, each a Wii U app that exercises one part: `webtest`, `browsertest`,
  `jsctest`, `playertest`, `vodtest`, `screentest`, `texmaptest`, `painttest`, `gx2test`,
  `atomictest`, `entropytest`, `clocktest`, `sockettest`, `fstest`, `miifiles`, `tlstest` and more.

## Building

devkitPPC, wut and devkitPro's ppc-zlib, plus cmake, ninja, meson, pkg-config, perl, python3 and
ruby on the Mac, and ccache if you have it.

    make fetch      # webkitty, ICU and the libraries into src/, port applied
    make deps       # the libraries, cross-built into build/deps-wiiu
    make jsctest    # ICU and JavaScriptCore for the console, then build/jsctest/jsctest.wuhb
    make webtest    # WebCore and WebKitLegacy too, then build/webtest/webtest.wuhb

Nothing from webkitty, ICU or the libraries WebCore needs is committed. `fetch.sh` gets them at
pinned versions and checksums. [docs/building.md](docs/building.md) has every make target, the
build checks and the ICU data.

To write a web app on the engine, `./new-app MyApp` copies `template/` to `../MyApp`, set up to
build against this checkout. [docs/sdk/clean-checkout.md](docs/sdk/clean-checkout.md) has the steps.

## Installing and running

Each app builds to a `.wuhb`. Copy it to `sd:/wiiu/apps/` and start it from the Aroma menu, or
send it with wiiload. An app reads its settings from `sd:/wiiu/<app>/env.txt`, one `name=value`
to a line. [docs/sdk/developing.md](docs/sdk/developing.md) covers the SD layout, the logs and
running on the console, and [docs/sdk/env-switches.md](docs/sdk/env-switches.md) lists every
switch.

`WEBKIT_CACHE_SHIM=1` lets an owned secure page load `webshared/cache-shim.js`. Its `biscottiCaches`
helper uses IndexedDB and leaves native `caches` off.

## Documentation

[docs/README.md](docs/README.md) is the index. It lists the pages by topic: building, the runtime,
the media player, the screen, the web platform, the network stack, each test app and where the work
stands. [docs/sdk/overview.md](docs/sdk/overview.md) starts the reference for building an app on
Biscotti.

## License

GPL-3.0 (`LICENSE`). The player links moonlight-wiiu's H.264 decoder, which is GPL-3.0, so an app
built on Biscotti is GPL-3.0 too. `NOTICE` says which files keep their own headers, and
[docs/sdk/licensing.md](docs/sdk/licensing.md) lists each component's license.
