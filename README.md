# Biscotti

Biscotti is a web engine and app platform for the Wii U. The engine is WebKit by way of webkitty,
the MorphOS WebKit behind the Wayfarer browser. It's a port to the Wii U's PowerPC and Cafe OS, with
the layers an app needs built around it. A web app is a page packed in a `.wuhb`. A native app links
the same layers without WebKit.

## What it does

Biscotti gives a Wii U app a web engine from December 2025, where the console's own browser is on
one from the early 2010s, and the console layers to go with it. Write an app in HTML, CSS and
JavaScript, or in C++ with no web engine at all.

- **Modern WebKit.** WebKitGTK 2.50.4, with CSS grid, nesting, container queries and `:has()`, and
  modules, `fetch`, web workers, WebSockets and IndexedDB.
- **JavaScript compiled for the Wii U's CPU.** An interpreter in PowerPC assembly, a baseline JIT,
  the optimizing DFG JIT and a regular expression JIT. On the console, the Kraken benchmark takes
  28 seconds with the DFG and 279 with the interpreter alone.
- **Pages drawn by the GPU.** WebKit's compositor runs on GX2 through an OpenGL ES 2 layer made for
  this port. Its shaders are compiled at build time, since the console can't compile GLSL.
- **Hardware video.** H.264 up to 720p60 through the console's decoder, from HLS, MP4, MPEG-TS or
  Media Source Extensions. Web Audio works too, and a page can sit on top of the video.
- **The console from JavaScript.** `window.wiiu` gives a page the video player, controllers, rumble,
  system sounds, a screensaver, servers on the local network and Miiverse posts. It's versioned, and
  comes with TypeScript declarations.
- **Both screens and every input.** Separate TV and GamePad layouts, touch, the system keyboard, Wii
  Remotes and the Pro Controller.
- **A native side.** The app loop, input, audio, video, network and 2D drawing are C++ components.
  Link the ones you want, without WebKit.
- **Current networking.** HTTP/2, TLS 1.3, Mozilla's root certificates and a disk cache on the SD
  card.
- **Tools.** One command starts an app. Every link is checked for what breaks on this console, like
  unsafe atomics and too much code for the loader. There's a sampling profiler, and many of the
  tests run on your computer.

It's still 0.x, so the API can change. WebAssembly, WebGL, service workers and DRM video aren't
supported. [Capabilities](docs/sdk/capabilities.md) lists what has run on a console and what hasn't.

Biscotti Web, TwitchU, LitefinU, Spotify ConnectU, and RedditU are all built on it.

## Benchmarks

The same pages, run on my Wii U in the console's own browser and in a Biscotti test app on October
3, 2026:

| Benchmark | Console's browser | Biscotti | Difference |
|---|---|---|---|
| Speedometer 1.0, runs a minute | 3.3 | 6.06 | 1.8 times as fast |
| Octane 2.0: DeltaBlue | 296 | 1203 | 4.1 times the score |
| Octane 2.0: Richards | 452 | 1452 | 3.2 times the score |
| Octane 2.0: RayTrace | 424 | 1230 | 2.9 times the score |
| Octane 2.0: Crypto | 415 | 1137 | 2.7 times the score |
| SunSpider 1.0.2, total time | 2,116 ms | 1,902 ms | 10% less time |

Octane ran out of memory in the console's browser on its fifth test. Biscotti got to the end, with
13 of its 15 tests scored. The other two, Mandreel and zlib, need a little-endian CPU. SunSpider is
close because its scripts are short, and compiling them takes a good part of the time.

## What you need

- devkitPPC, wut and devkitPro's ppc-zlib, with `DEVKITPRO` set.
- cmake, ninja, meson, pkg-config, perl, python3, ruby, curl and git on the computer. ccache is
  optional. On macOS, install zstd for CafeGLSL with `brew install zstd` or `sudo port install
  zstd`.
- A Wii U running Aroma. Cemu can't run the JavaScript engine, only native apps.

## Start an app

In a clone of the Biscotti repo:

```bash
./new-app MyApp                 # makes ../MyApp, add --native for one with no WebKit
make -C ../MyApp syntax         # a quick compile check, no engine needed
make -C ../MyApp                # fetches and builds the engine, then MyApp.wuhb
```

The first full build takes hours. Copy the `.wuhb` to `sd:/wiiu/apps/` and open it from the Wii U
Menu. [From a clean checkout](docs/sdk/clean-checkout.md) walks through each step. To see
what's in the new folder, read [Your first Biscotti app](docs/sdk/first-app.md) or
[Your first native app](docs/sdk/first-native-app.md).

## If something goes wrong

Each app writes a log to `sd:/wiiu/<app>/log.txt` and reads its switches from `env.txt` in the same
folder. It keeps cookies in `data/`, so never share that folder.
[Developing](docs/sdk/developing.md) covers logs, crashes and hangs.

## More

- [SDK overview](docs/sdk/overview.md): the layers and the reference pages.
- [`window.wiiu`](docs/sdk/window-wiiu.md): what a page can ask the app for.
- [env.txt switches](docs/sdk/env-switches.md)
- [Building](docs/building.md): every make target, the link checks and the libraries.
- [Versions and support](docs/sdk/versioning.md): what can change between releases.
- [All the pages](docs/README.md)

## Credits

| Project | By | What it's used for |
|---|---|---|
| [webkitty](https://github.com/jacadcaps/webkitty) | jacadcaps | The WebKit port the engine is built from |
| [WebKit](https://github.com/WebKit/WebKit) | The WebKit project | The web engine under webkitty |
| [moonlight-wiiu](https://github.com/GaryOderNichts/moonlight-wiiu) | GaryOderNichts | The H.264 video decoding code |
| [Moonlight Embedded](https://github.com/moonlight-stream/moonlight-embedded) | Iwan Timmer and the Moonlight project | What moonlight-wiiu is a port of |
| [FFmpeg](https://github.com/FFmpeg/FFmpeg) | The FFmpeg project | Reading media files and decoding sound |
| [ABPFilterParser](https://github.com/brave-experiments/ad-block) | Brian R. Bondy | The ad filter |
| [ICU](https://github.com/unicode-org/icu) | The Unicode Consortium | Text in every language |
| [HarfBuzz](https://github.com/harfbuzz/harfbuzz) | Behdad Esfahbod and contributors | Text shaping |
| [nghttp2](https://github.com/nghttp2/nghttp2) | Tatsuhiro Tsujikawa and contributors | HTTP/2 |
| [curl](https://github.com/curl/curl) | Daniel Stenberg and contributors | Network requests |
| [OpenSSL](https://github.com/openssl/openssl) | The OpenSSL Project | Secure connections |
| [wut](https://github.com/devkitPro/wut) | devkitPro and the wut authors | The Wii U toolkit Biscotti and its apps are built with |
| [CafeGLSL](https://github.com/Exzap/CafeGLSL) | Exzap | Compiling the shaders when Biscotti is built |
| [Aroma](https://github.com/wiiu-env/Aroma) | wiiu-env | The homebrew environment the apps run in |

[Licensing](docs/sdk/licensing.md) has the rest, with each license.

## Built with AI assistance

The code and docs here were done with AI help. That doesn't mean I did nothing and let it
vibecode the whole thing unchecked. I directed, reviewed and tested everything in here. This
wasn't thrown together without planning, thought or care.

If you'd rather not run software built that way, that's fair. I'd sooner you knew before you
install anything.

## License

GPL-3.0 (`LICENSE`). The player links moonlight-wiiu's H.264 decoder, which is GPL-3.0, so an app
built on Biscotti is GPL-3.0 too. `NOTICE` says which files keep their own headers, and
[Licensing](docs/sdk/licensing.md) lists each component's license.
