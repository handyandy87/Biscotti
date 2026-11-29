# Test apps: media and audio

## playertest

The player's pieces on the console with nothing else around them. It sets the decoder's memory
aside the way the player does. With a dump of what webtest's player fed its decoder ("dump" in
webtest's `player.txt` writes `sd:/wiiu/webtest/units.bin`), it replays every unit through the
decoder the way the player feeds them, first with only the NAL units that make pictures and then
whole, and logs each unit that fails with the NAL units it held. That tells a unit the decoder
can't take apart from the app around it.

With `PLAYER_CLIP=name[,name...]` in `sd:/wiiu/playertest/env.txt`, none of that runs. Each name is a
raw H.264 file or an MP4 in `sd:/wiiu/playertest/streams`, or `all` for every .h264, .264, .jvt, .avc,
.26l, .bit and .mp4 there in name order. Each goes through the console's decoder once, timed, with its
SPS flags, slice structure, decode result, pictures and frames, and whether the output has its two
fields woven into rows. A decode that doesn't come back in 15 s ends the run. It's off without the line.

Before the replays it times the ciphers a TLS 1.3 stream can come in, AES-128-GCM, AES-256-GCM and
ChaCha20-Poly1305: 8 MB through each in 16 KB records the way TLS takes them in, the key set up once
and every tag checked. The engine's OpenSSL is built without assembly and Espresso has no AES
instructions, so that's the most a stream can come in at, as far as TLS goes.

Then come the streams: each folder under `sd:/wiiu/playertest/streams`, in name order, with a media
playlist of MPEG-TS segments captured from Twitch next to it. playertest times a stream's first 600
video frames through the decoder as fast as it goes, which says what a frame costs at that size and
profile, and puts every 15th picture up on the screens meanwhile, so the timing shows as the stream
going by fast. Then it plays the stream through `StreamPlayer` itself as live, with the player's
trace on and each picture it picks drawn on the TV and the GamePad. That's the whole player, audio
and threads and picking, with no network and no page. `ReplayFetcher` stands in for curl and
answers the playlist with a window of the last six segments and no ENDLIST, starting with the first
three the way a stream that just went live looks, so the player starts at the clip's first segment.
Each new segment comes in its own length of wall clock after the one before it, MEDIA-SEQUENCE
moves with the window, and ENDLIST comes once the last one is in, so the stream ends the way a live
one does. A segment the clip titles as an ad stays one, so the player marks its breaks the way it
does live. `make replay-test` checks it on the Mac through HlsStream with a five-segment clip it
makes itself, and CI runs that too. `media/test/tools/ad-fixture-streams.py
media/test/fixtures/ads <folder>` makes streams from the MPEG-TS stitched-ad fixtures, a pre-roll
and a mid-roll pod of two on a 1080p source rung, to copy into the streams folder.

With no streams, it reads fragmented MP4, times every video frame through the hardware decoder three
times over with nothing drawn, and loops the clip on the TV and the GamePad for 30 seconds with its
audio, each frame picked the way the player picks them. Every five seconds of playing it logs the
frames shown, dropped and repeated, how far each one was from the audio, and audio underruns, to
`sd:/wiiu/playertest/results.txt` and the system log.

    sd:/wiiu/apps/playertest.wuhb
    sd:/wiiu/playertest/units.bin                   a dump from webtest, replayed first when it's there
    sd:/wiiu/playertest/streams/<name>/stream.m3u8  a stream to time and play, its segments beside it
    sd:/wiiu/playertest/order.txt                   the files to play, one to a line, the init segment first
    sd:/wiiu/playertest/*.mp4                       the init segment and the media segments after it

When the run is over it logs `done, HOME to leave`, draws black for half a second and then draws
nothing until it's closed. HOME closes it, and B does too. When HOME gets no release from the
system within 2 s, the app asks for the menu itself. A thread on each core watches that last loop:
if the loop or a core goes quiet for 2 s it logs an `end watch:` line saying what the loop was
about to do and how long each core has been quiet, and after 5 s it asks for the menu. vodtest ends
the same way.

## vodtest

FfmpegBackend on the console with nothing else around it: HLS VOD, seeks and files over HTTP Range.
It takes the decoder from HardwareH264 the way StreamPlayer does. It plays the same
MPEG-TS clips playertest does, each folder under `sd:/wiiu/playertest/streams`, as VOD from the SD
card, then whatever `sd:/wiiu/vodtest/config.txt` names: `file=` a progressive MP4 over HTTP, read
with Range requests, and `vod=` a Twitch VOD's usher URL. `VIDEO_DOWNSCALE=0` there draws the
picture with one tap, the way `env.txt` does for the apps. The picture goes over both screens
through the screen's shaders, the way the apps show it.

Each one loads and plays 10 s, seeks to 0, 35, 12, 60 and a second before its end, skipping any
past its duration, with 5 s of playing after each, then plays to Ended and gets play() again. It
logs the time from the load or seek to the first picture, where playing started against where the
seek asked (a pass is within 0.1 s), the duration against the sum of the playlist's EXTINFs, Ended
at the duration and a start near 0 after it. Every five seconds it logs the pictures shown, dropped
and repeated, how far each new one was from the audio clock and the audio underruns, playertest's
numbers for the same things, then pictures out of order, how many screen calls each one stayed up
for and the units left out of the decoder to catch up. The decoder logs its own `h264_wiiu:` line
every five seconds too: the units that went in by picture type with the average and worst decode
call, how long a picture took from going in to coming out, and pictures that came out earlier in
time than the one before them. `sd:/wiiu/vodtest/env.txt` takes NAME=value lines for the player's
switches, like `PLAYER_CATCH_UP=0`. After the first item's second seek both screens go blue: press HOME,
then close the HOME menu, and it checks that currentTime, the pictures and the audio clock move
again. Each check is a PASS or FAIL line and a summary ends the log, in
`sd:/wiiu/vodtest/results.txt` and the system log. The steps are in `vodtest/Runner.cpp`, which
`make media-test` also checks on the Mac against a backend that plays in simulated time.

`vodtest/tools/range-server.py <folder>` serves a folder on the LAN with Range requests, for
`file=`. `vodtest/tools/vod-url.py <VOD id> <config.txt>` writes a fresh `vod=` line through the
proxy `ALL_PROXY` names, mode 0600, and never prints the URL. The URL is short-lived, so it runs
right before the console does.

    sd:/wiiu/apps/vodtest.wuhb
    sd:/wiiu/playertest/streams/<name>/stream.m3u8  a clip to play as VOD, its segments beside it
    sd:/wiiu/vodtest/config.txt                     file=<http URL>, vod=<usher URL> and VIDEO_DOWNSCALE=0, all optional

## audioprobe

The audio path of a music app that streams Ogg Vorbis, run on the console. Two generated 30 s clips
at 44.1 kHz stereo, 160 kb/s (600 KB) and 320 kb/s (1.2 MB), are linked into the app and held in
memory encrypted with AES-128-CTR. A decode thread on core 2 at the DECODE row's priority decrypts
128 KiB at a time, demuxes with FFmpeg's Ogg demuxer, decodes with its Vorbis decoder, resamples to
48 kHz with swresample and fills a ring. A feed thread on core 0 at the AUDIO row's priority moves
the ring into `Media::AudioOutput`, which plays to the TV and the GamePad. A monitor thread on core 2
logs once a second the ring fill, the played time, the decode cost per second of audio, underruns,
each core's busy percent from `ThreadWatch`'s counting threads, and whether a heartbeat thread on each
core ran, so the log shows which cores run while HOME has the foreground.

Parts, in order, with `AUDIOPROBE_PARTS` in `sd:/wiiu/audioprobe/env.txt` as a comma list to pick some:
`chunk` (AES on 128 KiB chunks alone on core 2), `play160` and `play320` (the clip held encrypted and
decoded as it plays, ring of 4 s), `starve` (a thread on core 2 above the decode thread holds the core
`AUDIOPROBE_STARVE_MS` of every second, 300 by default, and the decode stalls once for 2.5 s),
`pcm160` and `pcm320` (the whole clip decoded into a 30 s ring first, then played with the decode
thread idle) and `home` (the 160 clip on repeat, decode at twice real time into a 30 s ring, until
HOME has been pressed and the app brought back, or `AUDIOPROBE_HOME_WAIT_S` runs out, 120 by default).
`AUDIOPROBE_RESAMPLE=ax` opens the output at 44.1 kHz and leaves the rate change to AX's voices.
`AUDIOPROBE_RECOVER=loop` lets a dry ring play over old samples instead of pausing the output until
the ring holds 1 s again. Lines made while the app is in the background are kept and written to the
file and the screen when it's back. It goes back to the menu 5 s after "done".

    make audioprobe
    sd:/wiiu/apps/audioprobe.wuhb
    sd:/wiiu/audioprobe/results.txt
    clips: audioprobe/make-clips.py --ffmpeg <ffmpeg with libvorbis> writes both
    make audioprobe-test                  the ring, rebuffer rule and CTR counter on the Mac

Linking it needs the `connect` FFmpeg set, so the deps have to be rebuilt once with this file's
`deps/ffmpeg-sets.txt`.
