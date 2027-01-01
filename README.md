# Biscotti

Biscotti is a web engine and app platform for the Wii U. The engine is WebKit by way of webkitty,
the MorphOS WebKit behind the Wayfarer browser. It's a port to the Wii U's PowerPC and Cafe OS, with
the layers an app needs built around it. A web app is a page packed in a `.wuhb`. A native app links
the same layers without WebKit.

## What it does

- Loads and draws web pages on the TV, with the GamePad as the touch screen, the keyboard and a
  second screen.
- Runs JavaScript with a baseline JIT and a DFG JIT.
- Loads pages over HTTP/2, and over TLS with Mozilla's root certificates.
- Plays video and audio from a page or from native code, using the console's H.264 decoder.
- Reads the GamePad, Wii Remotes and the Pro Controller.
- Keeps cookies, web storage and a disk cache on the SD card.
- Gives a page a versioned `window.wiiu` object, so it can ask what the app offers and control it.

Biscotti Web, TwitchU, LitefinU, Spotify ConnectU, and RedditU are all built on it.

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
