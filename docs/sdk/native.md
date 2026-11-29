# Native apps

A native app is a game, player or tool that links no WebKit. It builds on the Biscotti core: the
engine's parts that never needed WebKit, as static libraries, one per component. Everything here
is Provisional, as [stability](stability.md) explains: it can change in any 0.x minor.

## Components

| Component | What it has | Needs |
|---|---|---|
| `app` | `BiscottiApp.h`'s ProcUI loop, `BiscottiLog.h`, `StoragePaths.h`, `VolumeSpace.h`, `Foreground.h`, `ThreadWatch`, `Heartbeat`, `BiscottiProfile.h` and the profiler, and libwiiucompat | |
| `input` | `BiscottiInput.h`'s controller model over `GamePadInput`, `WiimoteInput` with `WiimoteReader`, `WiimoteLogic`, `WiimoteMaps`, `WiimoteSpeaker` and `WiimoteRumble`, and `KeyboardFlow` with the keyboard headers ([Input](input.md)) | app, screen, draw2d |
| `audio` | `BiscottiAudio.h`'s streams, sounds and routing over `AudioOutput` and `media/audio/`, `AacDecoder`, `AudioDecoder`, `AudioFile`, and the UI sound bank ([Audio](audio.md)) | app |
| `media` | `BiscottiMedia.h` ([Media](media.md)), the MPEG-TS, fragmented MP4 and FFmpeg demuxers, H.264 and MPEG-2 parsing, `HardwareH264` and moonlight's presenter, `SoftwareVideo`, and `StreamPlayer` with the HLS code it plays through | app, audio, net |
| `net` | `BiscottiNet.h` ([Net](net.md)), `CurlFetcher`, `CurlRangeFetcher`, `Fetcher.h`, `Retry.h`, `Throughput.h` and `Discovery` | app |
| `screen` | `Screen`, `Yuv.h`, `LayerPattern.h` and the screen's shaders | |
| `draw2d` | `BiscottiScreen.h`'s layers and `Biscotti2D.h`'s canvas, images and fonts, over cairo, pixman, FreeType and libpng ([Biscotti2D](draw2d.md)) | screen |

`core.cmake` has the file lists. `AudioFile` reads through `FfmpegDemuxer`, so an app that plays
files links `media` too. The web apps' bindings (`AppRemotes`, `AppSounds`, `ComposedPage` and the
`*Page.h` headers) aren't in the core, and neither is `Biscotti.h`.

## Building one

`scripts/new-project nativeapp Name` (or `./new-app Name --native` beside a library checkout) makes
an app with all of this set up. [Your first native app](first-native-app.md) walks through it. By
hand it's:

```cmake
include("${ENGINE_DIR}/espresso/espresso.cmake")
set(DEPS_PREFIX "${ENGINE_DIR}/build/deps-wiiu" CACHE PATH "where deps/build.sh installs")
include("${ENGINE_DIR}/core.cmake")

add_executable(myapp main.cpp)
add_biscotti_core(myapp COMPONENTS app screen)

set(CODEAREA_TYPE native)
biscotti_native_checks(myapp)
wut_create_rpx(myapp)
```

`add_biscotti_core(<target> COMPONENTS ... [DEPS <lib>...])` builds each component it needs once per
configure as `biscotticore_<component>`, adds the core's include folders, and links the components
with their libraries from `DEPS_PREFIX` in one link group. `DEPS` adds more of the prefix's
libraries to that group, by name (`crypto` for `libcrypto.a`). Every component but `screen` needs
`DEPS_PREFIX`, since `app` links libwiiucompat; that brings in its malloc and `getentropy`, which
the link requires.

`biscotti_native_checks(<target>)` runs `check-codearea.py` with the native ceiling (12 MiB) and
`check-no-webkit.py`, which fails the link when anything of WebCore, WebKit, JSC or WTF is in it.
An app that calls `ffmpeg_set` gets both from there instead.

`check-core-includes.py` fails when a core file, or anything it includes, reaches `Biscotti.h`,
`BiscottiInternal.h`, `BiscottiBrowsing.h` or a page binding. The video player interface a core file
needs is `BiscottiPlayer.h`, which `Biscotti.h` includes.

## The sample

`samples/coresample` runs `Biscotti::App` with no View. Its frame clears both screens to a color
through `Screen`, A changes the color, and the log gets `coresample: start`, `coresample: color
<n>`, `coresample: suspend`, `coresample: resume` and `coresample: exit`, beside `BiscottiApp`'s own
`app:` lines. vodtest, playertest, audioprobe, wiimotetest and testclient build on the core the same way.

`samples/draw2d` is Biscotti2D's: shapes, a PNG, text and a box that follows touch on both screens,
with a frame time line once a second. [Biscotti2D](draw2d.md) has its log lines.

`samples/inputdemo` is the input model's: a card for each controller slot on the TV, the GamePad's
touch and gestures, the keyboard on X and a buzz on Y. [Input](input.md) has its log lines.

`samples/audiodemo` is the audio layer's: a tone on A, a WAV from its content folder on B, the
route on X (TV, GamePad, both) and a UI sound on Y, drawn on both screens. [Audio](audio.md) has its
log lines.

`samples/biscottiplayer` is a media player over `BiscottiMedia.h`, `BiscottiAudio.h`,
`Biscotti2D.h`, `BiscottiInput.h` and `BiscottiNet.h`: a list of the MP4 and TS files in
`sd:/wiiu/biscottiplayer/media/` (and `BISCOTTIPLAYER_URL` from `env.txt`), A to play and pause, L
and R to seek 10 seconds, and a progress bar and the time over the video. Its README says how to put
a file on the SD. The log has `biscottiplayer: open`, `first frame`, `seek`, `suspend`, `resume` and
`end` lines.
