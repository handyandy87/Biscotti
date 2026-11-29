# SDL2 on the Wii U

The devkitPro `wiiu-sdl2` port is the usual way to bring a game or a tool to the Wii U from
another platform. This page says what it covers, why it runs as its own app and never inside
a Biscotti app, what Biscotti offers a native developer instead, and the license facts.

Nothing here changes Biscotti. There is no SDL driver set for Biscotti.

## What the port covers

The package is SDL2 2.32.10 plus the Wii U driver patch, with SDL2_mixer and SDL2_net patches
beside it. It brings its own platform layer:

| Area | How the port does it |
|---|---|
| Video | `GX2Init`, its own scan buffers from the foreground heap, its own MEM1 expheap and GX2 shaders. `SDL_Renderer` draws through GX2. |
| Audio | AX, started by the port. |
| Input | The joystick driver reads the GamePad through `VPADRead`, and Wii Remotes and Pro Controllers through KPAD and WPAD. Touch is one `VPADRead` sample with no validity check or filtering. |
| Keyboard | The system keyboard (swkbd), with a gamma fix. |
| Threads and timers | Wrappers over the Cafe OS calls. |

## Why it is its own wuhb

An app that links the port owns the GPU, the controllers and the audio engine for the whole
process. Biscotti's `Screen` does the same, so the two can't share a process:

- GX2: both call `GX2Init` and `GX2RSetAllocator`, and the port also resets the context state
  around the keyboard and allocates and frees its scan buffers in the foreground callbacks.
- VPAD: the GamePad thread in a Biscotti app reads every 8 ms, and a second reader gets BUSY.
  KPAD and WPAD would be initialized twice.
- AX: Biscotti's media layer starts AX on core 2 with one `AXQuit` rule. The port starts its own
  voices on its own core.
- Code area: the SDL core, the driver, the render shaders, the mixer and SDL_ttf add to an
  engine app that is already near the 64 MiB limit. A standalone wuhb has its own.

A standalone SDL wuhb has none of Biscotti's idle manager, its audio fold and limiter, or its
Wii Remote framework. It gets what the port gives it.

## What Biscotti gives a native developer

- The core headers in [the API index](api.md): `BiscottiApp.h` for the ProcUI loop, `BiscottiLog.h`,
  `StoragePaths.h` and the version header.
- `WiimoteInput` for Wii Remotes and Pro Controllers beside the GamePad.
- `Media::AudioOutput` for audio.
- `Biscotti2D`, the 2D drawing layer over `Screen`, as it lands in SDK 0.2.

An app that wants those links them and skips SDL.

## License

SDL2 is under the zlib license. The files in the Wii U driver patch that were opened (audio,
joystick, render, swkbd, the graphics heap) carry the zlib text. The package's PKGBUILD says
`license=("LGPL")`, which doesn't match the files. An SDL wuhb that links no Biscotti code keeps
whatever license its own source has.

Biscotti is GPL-3.0, and `media/moonlight` holds GPL-3.0 files. See [licensing](licensing.md).

## Status

`webkit/samples/sdl2sample/` is the sample: a plain wuhb with its own Makefile (`make` with
`DEVKITPRO` set and devkitPPC on PATH). It opens a 1280x720 window, moves a rectangle, queues a
short generated beep each time the rectangle bounces, and quits on SDL's quit event. It logs
through `SDL_Log`, which reaches the OSConsole.

I checked it in Cemu 2.6 only: it links, starts, draws and the rectangle moves. Cemu on the Mac
gives no way to hear audio, so the beep is unchecked. HOME quit wasn't sent in Cemu. The
console is untested: HOME, GamePad touch, sleep and audio on HOME are open.
