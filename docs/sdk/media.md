# Media for native apps

`media/BiscottiMedia.h`, namespace `Biscotti::Media`, is how a native app reads a media file and
decodes it: a file's tracks and samples, audio to PCM, and video into pictures the screen draws.
It's a thin layer over the classes the players already use (`VodReader`, the demuxers,
`AudioDecoder`, `HardwareH264`, `SoftwareVideo`). No FFmpeg type or header is part of it.

It's Provisional, as [stability](stability.md) explains: it can change in any 0.x minor. It comes
with the `media` component (see [native apps](native.md)):

```cmake
add_biscotti_core(myapp COMPONENTS app audio media net screen)
```

## Reading a file

```cpp
#include "BiscottiMedia.h"

Biscotti::Media::File file;
if (!file.open("/vol/external01/wiiu/myapp/clip.mp4")) {
    // file.error() says why
}
for (auto& track : file.tracks()) {
    // track.kind, track.codec, track.duration, track.width and track.height, track.sampleRate
    // and track.channels, track.language, track.chosen
}
Biscotti::Media::Sample sample;
while (file.read(sample)) {
    // sample.kind, sample.time and sample.duration in seconds, sample.keyframe, sample.data
}
file.seek(30.0);
```

- `open(path)` reads a file on a mounted volume. `open(fetcher, url)` reads one through a
  `Media::Fetcher`, in ranges. The fetcher has to outlive the file.
- Samples come in file order, video and audio mixed. Video is Annex B with the SPS and PPS in
  front of each keyframe. Audio is one frame per sample.
- Only one audio track plays: the one the file marks as the default, else the first in
  `OpenOptions::audioLanguage`, else the first. `chooseAudio(index)` picks another from the next
  seek on. `OpenOptions::audioOnly` skips video unread.
- `seek(seconds)` goes to the keyframe at or before that time, of the video or else the audio.
- `stop()`, from any thread, ends a read that's waiting on the network. Only `seek()` comes after.
- `describe()` gives a log line: `video h264 1280x720 60 fps, audio aac 48000 Hz 2 ch`.

## Audio to PCM

```cpp
Biscotti::Media::AudioDecoder audio;
std::vector<Biscotti::Media::Pcm> pcm;
if (sample.kind == Biscotti::Media::Kind::Audio)
    audio.decode(sample, pcm);
```

Each `Pcm` is interleaved 16-bit samples with its rate, channel count, frame count and time.
Surround is folded to stereo. A sample with `opensDecoder` set opens the decoder again for its
codec, so a track change or a new config just works. After a seek, call `flush()` to drop what the
decoder still holds; at the end of the file, `flush()` hands that out. Playing the PCM is the
audio component's job.

## Video to the screen

```cpp
Biscotti::Media::VideoDecoder video;
screen.setVideoSource(&video.source());

// per video sample, in file order
auto result = video.decode(sample);
// once a frame, with the playback clock in seconds on the file's timeline
video.present(clock);
```

- H.264 goes to the console's decoder through `HardwareH264`'s lease. MPEG-2 decodes in software
  when the app's FFmpeg set has `mpeg2video`. That's the same choice the VOD player makes.
- `decode()` returns `Decoded`, `Full` (every picture slot is in use: call `present()` and give
  the same sample again), `NotNow` (no foreground, or another player has the decoder) or `Failed`
  (`error()` says why). Samples before the first keyframe are skipped.
- `present(now)` shows the latest decoded picture whose time has come, or the first one before
  anything plays. The screen picks it up on its own thread.
- `reset()` after a seek drops pictures not yet shown. `drain()` at the end of the file lets the
  pictures held back to reorder come out. `close()` gives the decoder back.
- Make the `VideoDecoder` early, before the heap fills: its constructor sets the decoder's memory
  aside for the app's life. Only one player holds the hardware decoder at a time.
- The screen has to stop asking for pictures (`setVideoSource(nullptr)`) before the decoder goes
  away.

### HOME and the foreground

When the app gives up the foreground, the hardware decoder ends before the release goes on, and
`decode()` returns `NotNow` until the foreground is back. Then decoding starts again at the next
keyframe. The app doesn't need its own ProcUI callback for this. If no `decode()` call comes during
the release, `HardwareH264` ends the decoder itself after its short grace period.

## Codecs

The codecs a file can hold are the app's FFmpeg set's, from `deps/ffmpeg-sets.txt`:

| Set | Decoders | Demuxers |
|---|---|---|
| `web` | AAC, MP3 | MP4, AAC, MP3 |
| `today` | AAC, MP3, AC-3, E-AC-3 | MP4, AAC, MP3, AC-3, E-AC-3 |
| `vod` | as `today` | as `today`, plus MPEG-TS and Matroska |
| `tier2` | as `today`, plus MPEG-2 video, Opus, FLAC and Vorbis | as `today`, plus MPEG-PS, MPEG-TS, MPEG video, Ogg and FLAC |
| `full` | as `tier2` | as `tier2`, plus Matroska |

H.264 never goes through FFmpeg: the console's decoder takes it, so every set plays H.264 video.
MPEG-TS that comes in HLS segments goes through Biscotti's own demuxer, but a `.ts` file through
`File` goes through FFmpeg's, which needs a set with `mpegts`. Opus, FLAC and Vorbis (Ogg, raw FLAC,
MP4) are in `tier2` and `full` and come out as tracks with the codecs `opus`, `flac` and `vorbis` when
`PLAYER_AUDIO_FORMATS=1` is in `env.txt`, and the browser's `canPlayType` answers for them follow the same
switch and the set. Off, a file's Opus track is one that isn't played, as before. Matroska is in `vod`
and `full`, for `.mkv` files through `File` with H.264 and the audio the set decodes, and
`window.wiiu.capabilities.matroska` says whether the app's set has it. WebM isn't played. A MediaSource still answers no for Opus and FLAC, since MSE feeds `Fmp4Demuxer`'s
AAC and AC-3 path only. The checks cover MP4, fragmented MP4, MPEG-TS, Ogg and FLAC files.

Their licenses are in `docs/sdk/licensing.md`.

## What only the console shows

- Hardware H.264: Cemu and the Mac checks don't have the decoder. The Mac checks run it against a
  fake that checks the calls and the slots.
- The release and return around HOME with video on.
- Real decode times and how many pictures `present()` passes over at 60 Hz.

## Log lines

`File::open` logs `BiscottiMedia: opened <path>: <tracks>, <duration> s`. An address shows with no user name or
password and nothing after `?` or `#`. The video decoder logs
`BiscottiMedia: video decoder set up for 1280x720 h264, hardware` (or `software`) at each setup and
`BiscottiMedia: video stopped for a foreground release, waiting for a keyframe` once it sees a
release. `HardwareH264` and `DecodeStats` add their own lines.

## License

FFmpeg is LGPL 2.1 or later, built without `--enable-gpl`, `--enable-version3` and
`--enable-nonfree`, and `check-ffmpeg-license.py` fails the build on those and on any
`--enable-lib*`. Keeping FFmpeg out of this header doesn't change what an app owes: it links FFmpeg
statically, so the relink rule in [licensing](licensing.md) applies to it.

## Checks

`make media-unit-test` runs `biscotti-media-test`: AAC 5.1 and AC-3 files to PCM, seeks, the same
file through a `Fetcher`, and a missing file. With `SAMPLES=<dir>` it also plays a fragmented MP4
and an MPEG-TS file through the fake console decoder, with a release in the middle.
