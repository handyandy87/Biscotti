# Audio

Sound for a native app: PCM streams the app fills, WAV sounds played from memory, and the console
browser's UI sounds, each on the TV, the GamePad or both at a volume of its own. It's the core's
`audio` component (see [native apps](native.md)), a thin layer over the engine's AX mixer
(`AudioOutput` and `media/audio/`), with no voice code of its own, and everything in it is
Provisional.

```cpp
Biscotti::Audio audio;
audio.start();

auto music = audio.openStream(48000, 2, [](int16_t* samples, size_t frames) {
    return synth.render(samples, frames);   // interleaved, up to frames, returns how many
});
music->play();

auto jump = audio.loadWav("/vol/content/jump.wav");

// each frame:
audio.update();
if (pressed)
    audio.play(jump, Biscotti::AudioRoute::GamePad);

// in Biscotti::AppHooks:
hooks.suspend = [] { audio.suspend(); };
hooks.resume = [] { audio.resume(); };
hooks.exit = [] { audio.reset(); };   // an Audio held in a unique_ptr goes here
```

Every call comes from the thread that runs ProcUI's loop, `BiscottiApp`'s frame hook, and a pull
callback runs on it inside `update()`.

## Streams

`openStream(rate, channels, pull)` gives a stream of 16-bit samples, mono or stereo, at any rate
from 1000 to 96000 Hz. Each channel is one AX voice at priority 31, and the voice resamples to
AX's own 48 kHz, so a stream at 48000 costs the least. It starts paused.

- With a pull, `update()` asks it for up to 2048 frames at a time until it gives fewer than asked
  or the ring is full. The ring is 16384 frames a channel, about a third of a second at 48 kHz
  (`AUDIO_RING_FRAMES` in env.txt changes it), so one `update()` a frame keeps it fed with room to
  spare.
- Without one, `write()` takes up to `space()` frames whenever the app has them.
- `play()` and `pause()`, `setVolume(0 to 1)` (it ramps over four AX frames), `setRoute()`,
  `played()` frames since it opened and `underruns()`, the times playing caught up with what was
  written, which plays silence instead of old samples.
- `close()`, or the last `shared_ptr` going, gives the voices back.

## Routing

`Biscotti::AudioRoute` is `Both`, `TV` or `GamePad`. A stream's route sets its voices' TV and
GamePad mix from the next AX frame without touching where it's playing. A stereo stream on the TV
follows the console's TV setting (mono, stereo or surround, read when the stream opens); this layer
never puts a channel on the surround speakers. `nextAudioRoute()` goes TV, GamePad, both.

## Sounds

`loadWav(path)` or `loadWav(bytes, size)` takes a WAV of 16-bit PCM, mono or stereo, at any rate,
up to `Audio::kMostWavBytes` (16 MiB, about 87 seconds of 48 kHz stereo), and keeps its samples. A
file that can't be read all the way is an error. `play(sound, route, volume)` plays it from the start through a short stream
of its own, which `update()` feeds and closes when it has played through. Up to eight play at once
and a ninth cuts off the oldest. A sound longer than the ring is fine, since `update()` keeps
feeding it.

## The UI sound bank

`loadBank()` loads the console browser's UI sounds (the decide, back, cursor, tab and keyboard
sounds in [ui-sounds.md](../ui-sounds.md)) from the browser's title on the console, and from `browser/sounds.bin` in the
folder it's given when the title doesn't have them. `playBank("decide", route)` plays one by its
short name or the archive's (`SE_SF_DECIDE_TOUCHOFF`), and `bankNames()` lists what loaded. They play on
two voices of their own, so a UI sound never takes a stream's voice. In an emulator without the
browser's files the bank is empty and `loadBank()` says why.

## HOME and exit

At ProcUI's release the engine stops every voice before the HOME menu comes up, and the first
`update()` after the acquire starts the ones that were playing again. `suspend()` and `resume()`
keep `update()` from pulling and sounds from starting while the app is away. Nothing is fed then,
so a stream comes back with the ring it had, plays it out and goes on from the pull.

`start()` starts AX on a thread of its own on core 2 (`AUDIO_AX_CORE` in env.txt moves it, `caller`
for the calling thread's core) unless something already has. The `Audio` going closes every
stream and sound, gives the bank's voices back and quits AX if it started it, so it has to go in
`AppHooks::exit`, before ProcUI shuts down.

## What isn't there

- A stream of more than two channels. `AudioOutput` plays up to 5.1 with the fold and discrete
  rows `media/audio/Layout.h` makes, and an app that needs it can use that directly.
- Skipping the mixer. Every stream goes through the shared voices, so HOME and the voice count
  work the same for everything in the process. An app that wants one voice of its own can still
  call `Media::Audio::Output::start()` and `AXAcquireVoice` itself, as `Output.h` says.
- The Wii Remote speakers. The UI sound bank can play on them (`UiSoundBank::play` with remote
  bits), but this layer doesn't offer it yet.
- Compressed files. `AudioFile` and `AudioDecoder` decode AAC, MP3 and Vorbis to PCM in the `media`
  component, and a pull stream can play what they give.

## The sample

`samples/audiodemo` draws the route, the tone, the volume, the sounds playing and the bank on both
screens. A starts and stops a 440 Hz tone from a pull stream at 48 kHz stereo, B plays
`chime.wav` from its content folder (22050 Hz stereo, a different note on each side), X moves the
tone and the next sounds to the TV, the GamePad or both, Y plays the bank's Decide, and up and down
change the tone's volume. Its log:

- `audiodemo: stream open 48000 2`
- `audiodemo: chime 22050 Hz 2 channels 0.60 s`
- `audiodemo: bank <n> sounds`, with why when it's 0
- `audiodemo: route <tv|gamepad|both>`, at start and on each X
- `audiodemo: tone on` and `tone off`, `volume <percent>`
- `audiodemo: sound 0.60 s` and `bank decide played` or `refused`
- `audiodemo: suspend` and `audiodemo: resume`
- `audiodemo: after resume played <frames> frames in 1 s, underruns <n>`, a second after a resume
  with the tone on, and `voices ...` with each voice as AX sees it. About 48000 frames is a pass;
  0 is a voice that didn't start again.

`AudioOutput`'s own `audio:` lines go to the system log beside them, among them:

- `audio: bus TV <gain> GamePad <gain> on <n> voices` on each route change, beside the open's rows

## Checked

`make biscotti-audio-test` runs the route, pull and sound rules, then streams, routing on the
voices' mix, WAVs, sounds that end and the cap, a HOME release and acquire, and the bank from a
packed folder, on the Mac over the fake AX and `AudioOutput`, under ASan and UBSan. In Cemu the
sample starts AX on core 2, opens the tone on two voices at priority 31, changes the bus on each X,
plays the chime at 22050 Hz through the voices' own resampling and closes it after, and loads all 20
UI sounds from the browser's title. I couldn't listen to Cemu's output. The GamePad speaker, HOME
with a stream playing, the TV's surround setting and the voices coming back after a resume have only
been looked at on the Mac.
