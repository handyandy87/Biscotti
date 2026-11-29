# Native API index

The headers an app includes, with what each gives and the page that covers it. The marks come from
the headers, and [stability](stability.md) lists every declaration with its mark.

| Header | What it gives | Mark | Page |
|---|---|---|---|
| `port/Source/WebKitLegacy/wiiu/Biscotti.h` | `Biscotti::initialize`, `shutdown`, `iterate`, `View`, `Player`, `mapHost`, `addTrustRoots`, the cookie jar and disk cache settings, `version()` and `versionString()`. | each declaration | [overview](overview.md), [stability](stability.md) |
| `port/Source/WebKitLegacy/wiiu/BiscottiBrowsing.h` | `Rect`, `Security`, `Certificate`, `Popup`: what a View reports about a page. | each declaration | [stability](stability.md) |
| `port/Source/WebKitLegacy/wiiu/BiscottiVersion.h` | `BISCOTTI_VERSION_MAJOR`, `_MINOR`, `_PATCH`, `BISCOTTI_VERSION` (major * 10000 + minor * 100 + patch), `BISCOTTI_VERSION_STRING` and `BISCOTTI_DEPRECATED`. | public | [versioning](versioning.md) |
| `present/BiscottiApp.h` | `Biscotti::App`, the ProcUI loop, with `AppHooks` for suspend, resume and exit, and `AppPlatform` for a Mac test's stand-in. | provisional | [lifecycle](lifecycle.md) |
| `port/Source/WebKitLegacy/wiiu/BiscottiLog.h` | `Biscotti::Log`: `start`, `stop`, `write` and one call for each of the four levels, `setLevel`, `level`, `milliseconds`, the console route. | provisional | [logging](logging.md) |
| `port/Source/WebKitLegacy/wiiu/StoragePaths.h` | `Biscotti::storagePaths(app)`, `validAppName`, `freeSpace` and `describe`. | provisional | [storage](storage.md) |
| `port/Source/WebKitLegacy/wiiu/BiscottiInternal.h` | The engine's measurements and test hooks. `Biscotti.h` brings it in only with `BISCOTTI_WITH_INTERNAL` defined. | internal | [stability](stability.md) |
| `port/Source/WebKitLegacy/wiiu/BiscottiPlayer.h` | `Biscotti::Player`, which `Biscotti.h` includes and the media layer builds on. | each declaration | [stability](stability.md) |
| `present/BiscottiScreen.h` | `Biscotti::Screen` and `Layer`: the TV and GamePad for a native app, layers on each, a frame call at vsync. | provisional | [Biscotti2D](draw2d.md) |
| `present/Biscotti2D.h` | `Biscotti::Canvas`, `Image`, `Font`, `Color`: shapes, PNG images, text and clipping on a layer. | provisional | [Biscotti2D](draw2d.md) |
| `present/BiscottiInput.h` | `Biscotti::Input`: GamePad, Wii Remotes and the Pro Controller by slot, events, rumble. | provisional | [input](input.md) |
| `present/BiscottiAudio.h` | `Biscotti::Audio`, `AudioStream`, `Sound`: PCM streams, WAV sounds, the UI bank, routing and volume. | provisional | [audio](audio.md) |
| `media/BiscottiMedia.h` | `Biscotti::Media`: `File`, tracks and samples, `AudioDecoder` to PCM, `VideoDecoder` to the screen. | provisional | [media](media.md) |
| `media/BiscottiNet.h` | `Biscotti::Net`: link state and a wait, socket tuning, a small HTTP GET, UDP discovery. | provisional | [net](net.md) |

`window.wiiu` for page script is in [window-wiiu](window-wiiu.md) with TypeScript declarations in
[window-wiiu.d.ts](window-wiiu.d.ts).

The libc calls an app can use are in [posix](posix.md), and the switches that change behavior are in
[env-switches](env-switches.md).
