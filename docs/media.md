# Media

## The player

`media/` is the video player, and it stands on its own: no WebCore and nothing Twitch-specific.

- `Hls` reads master and media playlists. `HlsStream` follows a stream on a thread of its own and
  hands over its segments in order, only while the player holds less than 10 s it hasn't played. A
  file reads ahead the same way. Both also stop at 24 MB of demuxed units not yet decoded, counted
  as each unit's buffer at its capacity plus the unit, while 3 s or more is ahead; below 3 s the
  fetch goes on whatever is held, so a segment bigger than the cap still plays and the most held is
  the cap plus one segment. While loading or after a stall the floor rises to what the restart
  needs plus 1 s, so a high bitrate or a small cap can't hold it short of starting. The units kept
  since the last keyframe for a resume after HOME count toward the cap and are dropped past half of
  it, and a resume then waits for the next keyframe. The log says `media: read-ahead held <n> MB of 24, <s> s ahead` when the
  fetch waits on bytes, at most every 30 s. `PLAYER_READAHEAD_MB` in `env.txt` sets the cap in MB,
  and `0` leaves bytes out.
  A live playlist gets reloaded as it grows, a segment's length after the last load started, and
  playing starts three segments from its end, the way Twitch's player starts, or two when the last
  stream's segments came at twice the variant's bandwidth or more. When a live playlist and its
  master both stop answering, the stream keeps polling them, further apart each time, for up to a
  minute, and carries on from where it was once they answer. A 404 still ends it. For `FfmpegBackend`,
  a VOD starts at the segment holding the start time, and an event playlist, which is what a VOD of
  a broadcast still going is, starts like a VOD and gets reloaded like live until it ends. Variants come out video first,
  highest bandwidth first, then audio only, since usher lists them in a different order each time
  it's asked and an index has to mean the same variant after a seek. A request that gets no answer
  or a 5xx is tried again as [Network link](network.md#network-link) says. Variants the client can't play
  stay out of the list, but a stream never loses its last one with video.
- A segment behind `EXT-X-GAP` never gets fetched. The stream moves past it and the next segment
  comes after a discontinuity, at the time it would have had, and the log says `hls gap: skipped
  main|audio segment <n>, <s> s`. `EXT-X-PROGRAM-DATE-TIME` reads in UTC with a `Z` or with an
  offset (`+02:00`, `-0500`, `+00`). LL-HLS parts get no reading of their own, so a low-latency
  stream plays as plain HLS from its whole segments.
- `CurlFetcher` does the requests, one libcurl handle for all of them, so connections get reused.
- `TsDemuxer` reads MPEG-TS, which 7 of the 8 live channels I looked at send, and `Fmp4Demuxer`
  fragmented MP4, which the rest send. Both take chunks of any size and hand back H.264 samples as
  Annex B, with the SPS and PPS in front of every keyframe, and raw AAC frames or whole AC-3 and
  E-AC-3 sync frames, each with its decode and presentation time. In TS, AC-3 is stream type 0x81
  and E-AC-3 0x87, or either is 0x06 with DVB's descriptor or a registration descriptor. MPEG
  audio, 0x03 and 0x04, comes out as whole frames for FFmpeg's `mp3float`, which decodes Layers I,
  II and III, so DVB's Layer II needs no decoder of its own. A stream it doesn't play gets one
  `demux: pid N: stream type 0xNN isn't played` line in the player log. In MP4
  they're the ac-3 and ec-3 sample entries. `H264` finds a picture's size in its SPS, and its profile, constraint flags and level.
- Twitch's muxer carries the last bytes of about one picture in five into the next PES packet,
  ahead of that packet's access unit delimiter. So `TsDemuxer` starts a sample at a delimiter and
  gives the bytes in front of it back to the sample before. A PES packet taken as a picture would
  reach the decoder short, and H264DEC fails a short picture.
- HLS packed audio, segments of bare ADTS AAC, MP3, AC-3 or E-AC-3 frames behind an ID3 tag, goes
  through `TsDemuxer` too, live and VOD, and in an audio rendition. The tag's PRIV frame
  `com.apple.streaming.transportStreamTimestamp` gives the first frame's time on the TS clock, so
  it lines up with TS video. A segment with no time follows on from the one before. The log says
  `demux: packed audio (AAC): ID3 time 10.000 s` once, and `demux: packed audio (AAC): a segment
  with no ID3 time follows on at ...` the first time a segment has none. `PLAYER_PACKED_AUDIO=0`
  in `env.txt` turns it off, which leaves live packed audio failing with `media came before any
  init segment` and VOD read the old way. It's on by default.
- Gapless between audio-only files, the way a page plays an album by setting the next `src` at
  `ended`: when a file of 10 s or more has read to its end and less than 2 s of its sound is left to
  play, the rest gets decoded at once and the element ends, so the page loads the next file while
  the last of this one plays. When the load goes, its output and that sound get parked in
  `AudioHandoff`, which keeps writing and playing them. The next load whose sound has the same rate
  and layout takes the output over and writes its own sound after the tail, so no voice opens again
  and none runs dry between the two, and its clock waits at its start until the tail has played. A
  seek after an early end, which is how a looping element starts over, takes its own tail over the
  same way. A parked output nobody takes closes 1 s after its sound runs out, and the app's exit
  closes it before AX stops. A file with video, a stream and a load with a Web Audio tap never end
  early. The log says `gapless: ended <s> s early, <s> s of sound decoded to play out`, `gapless:
  parked the output with <s> s of sound to play` and `gapless: took over the last load's output, <s>
  s of its sound still to play`. `PLAYER_GAPLESS=0` in `env.txt` turns it off, and
  `PLAYER_GAPLESS_LEAD_MS` sets how early the element ends, 2000 by default, up to 5000.
  `PLAYER_GAPLESS_SHORTEST` sets the shortest file that ends early, in seconds, 10 by default, so a
  sound effect played again from 0 starts over rather than waiting behind its own tail. The
  element's `ended` and its time at the end come that much before the sound stops, which is what a
  page sees of it.
- A file whose picture no decoder takes, a codec the build has no decoder for or a size the
  decoder turns down, plays its sound alone when it has some, the way the stock browser plays one:
  the element reports no video, so its controls show the speaker picture, and the video units get
  left out from then on. The log says `sound only: the <w>x<h> <codec> picture can't decode, so the
  sound plays alone`. `PLAYER_SOUND_ONLY_FALLBACK=0` in `env.txt` fails the load with `the video
  decoder didn't start` instead. It's on by default. A decoder another player holds still fails
  the load, since that's a wait for the screen and not a picture that can't play. A video track
  FFmpeg reads but the engine doesn't (MPEG-4 Part 2, HEVC) never counts as video in the first
  place, so its sound plays the same way.
- `AacDecoder` turns AAC frames into 16-bit PCM through FFmpeg's decoder, for playertest.
- `AudioDecoder` does the same for any audio codec the build's FFmpeg has, opened from avformat's
  codec parameters or a codec id and its config, and gives planar float frames with their rate,
  channel count and PTS. More than two channels come out folded to stereo with `audio/Layout`'s
  rows, or in the decoder's own layout for a caller that asks, the players, whose voices fold it.
  Past 5.1 they come out downmixed to stereo through swresample either way.
  A sample's skip counts from the demuxer trim encoder delay and padding off MP3 and AAC.
- `AudioFile` decodes a whole WAV, M4A, MP3 or ADTS file in memory to float at any rate, for Web
  Audio's `decodeAudioData` and the HRTF data.
- `audio/Output` is AX's one owner. Whoever calls first starts AX at 48 kHz from its own core, the
  engine at startup and the player in an app without the engine, and the engine quits it at exit.
  It also sets a voice up to loop over a ring to the TV and the GamePad with a row of gains, one
  for each TV and GamePad channel, resampled by the voice's own SRC. An app that plays one stream
  can use it with `AudioDecoder` and take its own voice, with nothing else from here. It reads
  the TV's sound setting with `AVMGetTVAudioMode`: 0 mono, 1 and 2 stereo, 3 surround.
- `audio/Layout` is a stream's channels and their rows, up to 5.1. The stereo fold puts the center
  in both sides at the stream's center level and each surround in its side at the stream's
  surround level, from the decoder's `AVDownmixInfo` when it has one and -3 dB when it doesn't. A
  back center goes in both sides at -3 dB under the surround level, and the LFE stays out. The
  rows get scaled together when a side would add up past 1. A mono stream plays at -3 dB on both
  sides, with or without an LFE. With the TV on Mono both sides get the same mix, and on Surround
  it still gets the stereo fold. The GamePad gets what the TV does.
- `audio/Voices` hands out AX's voices: a source asks for the ones it needs, gets them at priority
  31 with a gain and a mute of its own, and gives them back. AX adds them up, so nothing mixes in
  software. A ProcUI release stops every source's voices and the acquire starts them again. The
  release stops them from ProcUI's thread at once, from a callback at priority 115 that runs ahead
  of the hardware decoder's (110), which can wait 2 s for a decode that's stuck, and the log says
  `audio: the release stopped N voices of M sources at once`. A voice left playing goes round its ring,
  so a late stop plays the last third of a second over and over. `AUDIO_RELEASE_STOP=0` in
  `env.txt` leaves the stop to each source's thread instead, the next time it calls in, and the
  release then waits up to 100 ms for it. The acquire only marks the change, and the source's
  thread starts its voices from where they stopped.
  A source's voices start and stop inside one `AXUserBegin`/`AXUserEnd`, so they do it on the
  same AX frame. A gain or mute change on a playing source ramps over 4 AX frames, 12 ms, from an
  AX frame callback that sets each voice's volume and its per-sample delta every frame, so a page's
  volume steps and mute toggles don't click. The callback is in AX only while a source is out, and
  the log says when it goes in and out: `audio: gain ramps on, frame callback registered` and
  `audio: no source left, frame callback deregistered`. A stopped source's gain is there at once.
  `AUDIO_GAIN_RAMP=0` in `env.txt` turns the ramps off, and every change steps.
- `AudioOutput` plays 16-bit PCM as one source on `Voices`, a voice to a channel looping over a
  ring buffer, and says how far it has played, which is the clock video keeps in step with. It
  takes up to six channels in a `Layout` and gives each voice its channel's row. A new rate or
  layout mid-stream waits for what's queued to play out before the output opens again. Each open
  logs the TV's sound setting, the layout and its levels, and every row. Each time the feed asks
  where the voices are, the output zeroes what they've played since, less 64 frames the resampler
  may look back at, so a voice that gets past what was written plays silence instead of the lap
  before. A feed that stops for longer than the ring, 341 ms, still hears the last lap come round.
  `AUDIO_RING_ZERO=0` turns the zeroing off. `AUDIO_RING_FRAMES` sets the ring, 4096 to 65536
  frames a channel in steps of 1024, 16384 by default; 32768 gives the feed 683 ms at 48 kHz for
  twice the memory, 64 KiB more a channel. The open logs `audio: N rings of F frames, M ms`. `audio-load-test` plays the ring on a fake clock
  through stalls and a release.

  Every call takes the output's lock, so a `close()` from one thread can't free a ring that the
  feed's `write()` or `played()` is in on another. `close()` gives the voices back to AX (which
  stops them), waits 10 ms, two AX frames and then some, so the DSP is done with the rings, and
  only then frees them. Open and close log the rings: `audio: open, rings 0x... 0x..., 32768 bytes
  each` and `audio: close, voices stopped, drained, freeing rings 0x... 0x..., 32768 bytes each`.
  `audio-output-test` and `audio-output-tsan` build the real `AudioOutput.cpp` over the fake AX,
  with the address and undefined behavior sanitizers and with the thread sanitizer, and run a feed
  thread against `close()` and `open()` from another thread, an output deleted while its feed
  still writes, a 44.1 kHz output through the converter, and 100 opens and closes, with a thread
  standing in for the DSP that reads every playing voice's ring.

  The player's feed logs `audio: feed late by N ms at the worst` once a second at most when a
  pass came over 20 ms after the last or the output ran dry, with how much was queued at the
  lowest. `AUDIO_FEED_WATCH=0` turns it off.

  The feed loop waits at most 5 ms between passes while a voice plays and 20 ms when nothing is
  queued. `AUDIO_FEED_BACKSTOP=<ms>` sets the playing wait.

  A call into the hardware video decoder that doesn't answer for 2 s with the app in the
  foreground fails the load, and the line names the call. `PLAYER_DECODE_WAIT=<seconds>` sets the
  bound, and 0 waits on.

  `WEBKIT_MEDIA_END_TRACE=1` logs a line every 250 ms for the last 3 s of a clip with a known
  length: the media time, the audio clock, the last picture shown and how long ago, the pictures
  ready, the audio ring in seconds, whether the end of the stream is in, and what the decode thread
  is doing. Off, it costs a flag read per pass. The file player only.

  AX starts on core 2 whoever asks first (the engine thread, the TwitchU boot jingle, LitefinU's
  boot sound, Biscotti Web's sound bank, the player, the Wii Remote speaker): `Output::start` makes
  a short thread on core 2 at priority 16, which calls `AXInitWithParams` and ends, and the caller
  waits for it. With AX on core 1 the frame watch showed 1 to 7 late frames every 5 s, and on core 2
  they stopped. The start logs `audio: AX core 2, the default (AUDIO_AX_CORE=0, 1, 2 or caller picks
  another)` and then `audio: AX started on core 2 for <who>`. Core 2 is the core that keeps running
  while HOME has the foreground. The release stops the voices from ProcUI's release callback with
  `AXSetVoiceState`, which doesn't depend on the core AX's frame callbacks run on, and a ramp
  waiting for its last frame only yields while the frame finishes on core 2. The start thread has no
  row in the thread table, since it ends within one AX call. Priority 16 puts it above the SD writer
  (20), the memory watchdog (20) and the paint worker (27) on core 2, and below video decode (15),
  which it waits behind for a few milliseconds at most. A frame callback stamps every AX frame, and
  an app's main loop logs `audio: AX frames late: N of M over 6 ms apart, the longest gap X ms, on
  core C` every 5 s at most when frames came late. Sounds played straight from memory, like the boot
  sounds and Biscotti Web's, go out through those frames too. `AUDIO_FRAME_WATCH=0` leaves the
  callback out. `AUDIO_AX_CORE=0`, `1` or `2` starts AX from a thread on that core. It's 2 when
  unset, and `AUDIO_AX_CORE=caller` (or `-1`) starts AX on the starting thread's own core, which is
  the old behavior (core 1 from the engine thread). Anything else logs a line and counts as 2. `make
  media-test` checks the parse (`audio-layers-test`); the thread itself runs only on the console.

  AX takes `AXQuit` only from the core that ran `AXInit`, and ignores it from any other with
  `WARNING ignoring AXQuit() called from core 1 (AXInit() was on core 2)`. `Output::stop`, the last
  step of the engine's shutdown, runs the quit on a short thread on the start core, the same way
  the start went, and logs `audio: AX quit on core 2, started on core 2, asked from core 1`.
  Connect stops its player's threads and closes its sink before the engine's shutdown, so no voice
  is out when AX quits, and logs `exit: player threads stopped, sink closed`.

  `AUDIO_LFE_MIX=1` in `env.txt` puts the LFE in the stereo fold, at the stream's LFE level or
  -3 dB. It's off otherwise. A voice at another rate than 48 kHz resamples on the DSP with its own
  SRC. A looping voice (the player, Connect, a looping UI sound) gets type 4, the 16 kHz tap
  filter, and a sound played once (boot sounds, UI sounds) gets 1, linear. `AUDIO_SRC_TYPE=<n>`
  picks one for both, 1 to 4; anything else counts as unset. The player's open logs which, as
  `audio: ..., 44100 Hz on 48000, src type 4, ...`. 0 isn't taken, since a voice with no SRC plays
  at the wrong speed:

  | n | `AX_VOICE_SRC_TYPE_` in wut's `sndcore2/voice.h` |
  |---|---|
  | 0 | `NONE` |
  | 1 | `LINEAR` |
  | 2 | `UNK0` |
  | 3 | `UNK1` |
  | 4 | `UNK2` |

  Cemu reads 2, 3 and 4 as tap filters for 8, 12 and 16 kHz sources. Nothing resamples in
  software. `AUDIO_SRC_TYPE=1` puts the player back on linear.

  With the TV set to stereo or mono, the players fold AC-3, E-AC-3 and any other stream with a
  center or surrounds to stereo in `AudioDecoder` and run it through a level stage
  (`audio/Loudness`). Stereo and mono streams, AAC stereo among them, never go through it and keep
  their level. A TV set to surround keeps every channel on its own voice with no stage, and the
  GamePad's fold beside it gets the stage on two planes of its own. The stage:

  - Makeup gain. The fold scales its gains down so no side adds up past full scale, which puts 3/2
    about 4 to 8 dB under the same channels in stereo. The makeup brings the louder side's sum of
    squared gains back to 1 (+4.65 dB at the standard -3 dB levels, +4.37 dB at FFmpeg's encoder
    levels), so pink noise at -20 dBFS in every channel folds to -20 dBFS a side.
  - Dialnorm. AC-3's dialnorm takes the dialog to -24 dBFS: -27 gets +3 dB, -20 gets -4 dB, held
    to -12 to +6 dB. -31, what encoders write when they don't measure, gets nothing.
  - A peak limiter at -1 dBFS with a 100 ms release, so the louder fold can't clip.
  - Bus trim. The GamePad plays a folded stream 3 dB louder than the TV: the GamePad sits at the
    makeup level and the TV 3 dB under it, in the voices' mix rows.

  On the console the player logs `audio: fold FL FR FC LFE SL SR to stereo, FL 0.477/0.000 ...,
  makeup +4.37 dB, dialnorm -27 to -24 +3.0 dB, DRC light, GamePad trim +3.0 dB (TV 0.708 GamePad
  1.000), limiter at -1.0 dBFS` once the output opens, and the `audio: rows` line after it shows the
  TV and GamePad gains. Each app reads these from its own `env.txt`, so an app gets its own levels:

  | Switch | Default | What it does |
  |---|---|---|
  | `AUDIO_FOLD_GAIN=0` | on | Leaves the stage out. Folds through the mix rows at the old level. |
  | `AUDIO_DRC=off\|light\|heavy` | `light` | The AC-3 decoder's dynamic range control: none, the stream's dynrng words, or its compr words (the heavier profile, dynrng where a stream has no compr). |
  | `AUDIO_DIALNORM_TARGET=<dB>` | `-24` | The dialog level dialnorm is taken to, -31 to 0. `off` or `0` leaves dialnorm out. |
  | `AUDIO_GAMEPAD_TRIM_DB=<dB>` | `3` | How much louder the GamePad plays a folded stream than the TV, -12 to 12. Negative puts the GamePad under the TV. |

  With the TV set to surround (System Settings, TV, TV Sound Output), a stream with more than stereo
  plays each channel on its own TV channel: FL and FR on L and R, FC on C, the LFE on Sub, side or
  back surrounds on Ls and Rs, a back center on both surrounds at -3 dB. The GamePad gets the
  stereo fold through the level stage, the same as beside a stereo TV: `AudioDecoder` adds the fold
  as two more planes, GL and GR, that only the GamePad plays, so a 5.1 stream takes 8 voices. The TV's
  channels never go through the stage. That open logs `audio: GamePad's own fold of FL FR FC LFE SL
  SR to stereo, ..., GamePad 1.000, the TV's channels untouched, limiter at -1.0 dBFS`.
  `AUDIO_FOLD_GAIN=0` leaves it out and the GamePad folds the TV's voices at the old level. Mono and
  stereo streams keep the rows they have on a stereo TV.
  The open logs `audio: TV mode 3 (surround) to its own channels, 6 voices for FL FR FC LFE SL SR,
  ..., LFE on Sub`, then `audio: TV order 012345 for L R Ls Rs C Sub` and the `audio: rows` line
  with each voice's slot (`FC TV C 1.000 GamePad ...`). A stereo fold on a surround TV says
  `as stereo, the stream has no more` or `as stereo, AUDIO_TV_SURROUND=0`.

  | Switch | Default | What it does |
  |---|---|---|
  | `AUDIO_TV_SURROUND=0` | on | Plays the stereo fold on a surround TV too, the way stereo and mono TVs get it. |
  | `AUDIO_TV_ORDER=<6 digits>` | `012345` | The AX TV channel L, R, Ls, Rs, C and Sub go out on, in that order, each digit 0 to 5 once. `014523` sends C to AX channel 2 and Ls to 4. Anything else is the default, and the order line says so. |

  `wiiu/BiscottiWeb/testpages/media/output.html` has the clips for the console: `channels-51.m4a` beeps
  once from FL up to six times from SR, one channel at a time, and `sweep-44k.m4a` is a 44.1 kHz
  sweep with buttons that step its volume and mute. Both come from
  `media/test/tools/make-output-clips.py`. If a count comes out of the wrong speaker, the order
  for `AUDIO_TV_ORDER` is, for each of L R Ls Rs C Sub, the AX channel that reached that speaker.

  `make level-test` plays AC-3 5.1 against AAC stereo through the decoder, the stage and the rows
  and prints RMS and integrated loudness at the TV and the GamePad. The `5.1 TV` and `5.1 GP` rows
  play the AC-3 to a surround TV without the GamePad's fold and with it, and it fails if the TV's six
  channels differ between them or the GamePad differs from the stereo TV's. The clips in
  `media/test/levels` come from `media/test/tools/make-level-clips.py`.
- `audio/HoldTrace` names whatever keeps a core from taking interrupts, which is what makes AX
  frames late. `AUDIO_HOLD_TRACE=1` in `env.txt` turns it on for any app that starts AX through
  `Output`, for holds over 4 ms; 2 to 100 sets the threshold in ms. It's off by default.
  `AUDIO_HOLD_TRACE_CORES` picks the cores it watches: every core when unset or `all`, `caller`
  for the core that starts AX alone, or digits like `0` or `02`. A 1 ms alarm on each watched
  core keeps a beat, and a sampler thread on the core after next from the one that starts AX, at
  app priority 0, looks every 0.5 ms. It can't run while its own core is held, so a hold there
  only gets the alarm's line. When a beat has stopped past the threshold the
  sampler takes the running thread on each other core, by `OSContext.upir`, and the deepest
  stack it finds by scanning that thread's stack for a whole back chain, since a running
  thread's saved registers are stale. The first few frames of a scan can be ones a call left
  behind. When the alarm comes back it takes the context it interrupted, its thread and 12 return
  addresses, plus the thread the tick before the hold saw. Once a second the sampler logs:

  | Line | What it is |
  |---|---|
  | `audio: hold trace on core 1, holds over 4 ms, ..., tick at 0x...` | Start, a line for each watched core. The address is the anchor for the symbolizer. |
  | `audio: hold N: core 1 held X ms, came back in "thread" ... callers ...; before it "thread"` | Where the core came back on. Not always the holder: a thread that blocks with interrupts off comes back as the next one. N counts each core's beats on its own. |
  | `audio: hold N: core H held, M ms in, core C ran "thread" ..., deepest frame 0x..., callers ...` | What ran while core H's hold N was still on. A thread on the held core here is the holder. |
  | `audio: hold names: 0x... coreinit.rpl\|...` | Cafe OS's name for a system or Aroma address, once each. |

  `reference/tools/hold-trace/holdsyms.py LOG ELF --lines` names our addresses from the ELF of
  the same build and counts the holds by thread and first frame of ours.
- `moonlight/` is moonlight-wiiu's video half, by GaryOderNichts, under GPL-3.0: the console's
  hardware H.264 decoder set up to decode into GX2 textures, and the presenter playertest and
  vodtest draw them with, on the screen's shaders. It's a port of Moonlight Embedded, GPL-3.0 as
  well. Each file says what it came from and what changed. An app that links the player is
  GPL-3.0; the screen draws with shaders of its own, so one that only uses the screen isn't.
- `StreamPlayer` puts them together as an app's `Biscotti::Player` and the screen's source of
  pictures for the video box.

In `StreamPlayer` the stream's thread fetches and demuxes on core 0, video decodes on core 2 and
audio feeds AX from core 0, so core 1 stays the page's. Audio goes through `AudioDecoder`, AAC,
AC-3 or E-AC-3 by what the demuxer says, and 5.1 gets mixed down to stereo. Audio is the clock. Each frame plays at
its own time, with silence in a gap and an overlap cut: one channel I looked at drops one frame in
about seven and leaves the hole in its timestamps, and filling it keeps the picture in step. The
screen gets the latest picture whose time has come. Video a second behind the clock skips to its
next keyframe, and a segment whose times jump more than a second from where the last one ended
gets moved to follow on, so a live stream that fell out of its window plays straight through.
Audio queued in AX that hasn't moved on for half a second while it plays has stopped, which holds
the clock and the picture still with no stall to show for it. The player then logs each voice as
AX sees it and starts the audio again on fresh voices, from the next frame it has.

Which picture goes up at each vsync is `Picker`'s call. It picks by a clock that follows the audio
clock smoothly, since AX's clock moves in 3 ms steps. It also locks out a repeat for two seconds
after a drop, and a drop after a repeat. 60 fps on the TV's 59.94 Hz has to lose a picture about
every 17 s. Picking straight off the audio clock, the console dropped and repeated back and forth
for seconds around each one. `pick-test` simulates two minutes of that: straight off the clock,
about 220 drops and 220 repeats, and through Picker, the 7 drops it has to make and nothing else.

The decoder's memory gets set aside once, when the player is made, while the heap is still in one
piece: the decoder's 38.5 MB of work memory, ten textures for pictures up to 1920x1088 and the
bitstream buffer, 72 MB in all, in one block that passes H264DEC's segmentation check. On the
console a decoder set up again from a heap WebKit had spread out failed that check every time.
Only the NAL units that make pictures go into the bitstream buffer: slices, SPS and PPS, with the
delimiter and SEI that start every unit of Twitch's MPEG-TS left out. The buffer is flushed out of
the CPU's cache before the decoder reads it.

The decoder keeps up with about 9 ns a pixel: playertest timed 720p60 at 8.4 ms a frame and
Twitch's 1080p60 source, High profile with B-frames, at 17.8 ms. So `StreamPlayer` offers the page
only variants of 70 million pixels a second or less, which leaves 1080p60 (124 million) out and
1080p30 (62 million) in, and its own pick stops at 720 lines.

The decoder only does H.264, and Twitch's newer masters also list HEVC and AV1 rungs and portrait
ones, in a different order each time. `HlsStream` leaves out every variant whose CODECS names a
video codec other than avc1 and every one that's taller than wide, with a master that has no CODECS
keeping all of its variants. Audio only stays last and selectable. If nothing with video is left,
the avc1 variant with the least bandwidth stays. The player logs one line for the master a stream
starts from, such as `3 of 8 left out: 2 hevc, 1 portrait`. A live master asked again goes through
the same filter without the line.

Within that, the stream's own pick follows the connection. Each segment's rate after its first
byte goes into a quick and a slow moving average, and `Throughput`'s estimate is the lower of the
two, so it drops within a segment or two and climbs back over a few. A segment that took longer
to come than it lasts brings it straight down. After each segment the stream takes the highest
variant whose segments would come in 85% of their length, first byte and all, or 70% for one
above the variant playing, and the switch comes in at the next segment without starting over. At
2.3 Mbit/s that's 480p, where 720p60 needs 3.4. The estimate carries over to the next load or
quality pick, so a new start begins at a variant the connection has carried. A variant the page picked
stays whatever the connection does. The log says when the stream switches and why, and its line
every 10 s gives the estimate. `PLAYER_RATE_LIMIT=<bits a second>` in `env.txt` caps each of the
player's requests, to try all this without a slow network.

`StreamPlayer` plays live only. `seek()` does nothing and the duration is Infinity, and seeking is
`FfmpegBackend`'s, which gets every VOD from the Router. A pick from the quality menu starts the
stream over near its live end with the time going on from where playing is, rather than play out
what's queued. Decoding starts at the last keyframe before that point, and the
pictures before it get decoded but never shown, so playing picks up on the right picture. The
decoder gets set up again, in the memory it already has, for each load and whenever a keyframe's
SPS gives a new size, which is what counts: one channel's "720p60" was 1920x1080 at 30 fps. Before the decoder's textures go, the
decode thread waits for the screen's next frame, since by then the frame that last drew one of
them has finished.

Once the app gives up the foreground, for the HOME menu or on its way out, the console won't let it
reach the decoder, and a decoder call then stops the app. Ending the decoder is one of those calls.
So the decoder has one owner, `HardwareH264`, which sets its memory aside once for the app's life
and takes ProcUI's release and acquire callbacks. A player takes a lease from it at the first
keyframe of a load and gives it back at the next load or unload, so `StreamPlayer` and
`FfmpegBackend` can take turns in one app. A release ends the decoder before it returns, nothing
decodes until the acquire, and the decoder sets up again at the next keyframe after it. A release
waits 2 s at most for a decode thread that stopped answering, the player's own wait included. A
decoder set up with no call in it gets ended by the release itself, and that End and Close aren't
under the 2 s. The
stream carries on meanwhile, and the audio's voices stop until the acquire, so the clock holds and
the picture comes back in step with the sound. A player waiting up to 2 s for the lease stops
waiting at its next load or unload. Whether the app has the foreground is a flag of its own, so
the audio thread never waits on the owner while H264DEC opens or ends. `switch-test`, in `make
media-test`, hands the decoder from `StreamPlayer` to `FfmpegBackend` and back on the Mac, with the
HOME menu taken during each, at five points right after a load starts, and while another holder
has the lease.

    make media-test SAMPLES=dir PLAYLISTS=dir

checks the demuxers, the AAC decoder, the playlists and the picking on the Mac against segments and
playlists captured from Twitch, which stay out of the repo. Every sample's times have to follow on from the
one before, across segments too, every keyframe has to carry its parameter sets, reading a stream
997 bytes at a time has to give the same samples, and the decoded audio has to match macOS's own
AAC decoder to within one step of 16-bit PCM. `AudioDecoder` has to give the same PCM as
`AacDecoder`, sample for sample, and turn media/test/five-one.m4a and five-one.eac3, one tone a
channel, into stereo with every tone in the channel it belongs in and the LFE left out. `ts-test
--sync` reads AC-3 and E-AC-3 from TS under every way a PMT can mark them, with E-AC-3 dependent
frames kept with the frame in front of them. Every video sample from MPEG-TS
has to start with a start code, and the video packed into PES packets again with the picture ends moved, a start code
cut in two among them, has to give the same samples byte for byte. HlsStream runs against a fake
server with a sliding live window, a master that lists its variants in a different order each
time, one that doesn't answer twice and one that says 404, and segments whose fetch times say they
came at 2.3 or 30 Mbit/s, which its own pick has to follow. `ffmpeg-backend-test` runs it against
a VOD and a growing VOD, the way `FfmpegBackend` follows them, sends a progressive file five seeks
back to back while a read waits (one open, one read stopped, the last lands), with
`PLAYER_SEEK_RETARGET=0` too, seeks a VOD playlist past its queue (no playlist or init fetched
again, a segment fetch stopped partway, a burst of three, the clock a second on, a quality picked
partway, a seek and play() after the end), with `HLS_SEEK_RESTART=1` and `PLAYER_SEEK_STREAM=0` too, checks `buffered` starts where reading did, and holds a
`preload=metadata` load after its first units until play(). With `--audio` it plays an ADTS
file, an MP3, MP3 in an M4A, AC-3 in an M4A, raw AC-3 and raw 5.1 E-AC-3 alone, whose sound all has to reach the voices. `alt-audio-test` follows masters whose audio has a playlist of its own (fMP4 and TS, a group entry with no URI, two languages, a 404, longer and shorter audio segments, discontinuities, audio that ends first, live windows on both, variant switches, seeks onto the other variant or another rendition and after the end on the same thread), AES-128 keys and byte ranges, all written from the spec. `make alt-audio-backend-test FFMPEG=<ffmpeg with libx264>` makes 4 s and 10 minute clips with `media/test/make-alt-audio-fixtures.sh` and plays them through `FfmpegBackend`, the 10 minutes at ten times speed with two variant switches and a seek, checking the pictures stay with the clock. It also cuts the TS clip's tone, which the script writes as bare ADTS, into packed audio segments behind ID3 timestamps, one run with a time on every segment and one with a segment that has none, and plays them beside the TS video to the end with the same checks. `sample-sink-test` pushes the
fragmented MP4 captures' samples into `FfmpegBackend` through its `SampleSink`, a moof at a time the
way MSE hands them over, and every unit that reaches the stand-in decoder has to match the file
path's byte for byte, through a seek, a flush, a second init at another size and the end. Each
track gets configured with its first sample, after readyForMore, the order WebCore goes in. A scripted
live server signs every URL again on each load and lists prefetch lines, which never get fetched,
jumps its window ahead and numbers it from 0 again, and ends with 404s, empty playlists or ENDLIST.
The stream has to hand each sequence once, skip to near the newest, poll three times 2 s apart
before asking the master once more, and shrug off a reset connection on every reload.
`audio-position-test` feeds the audio clock offsets past the end of the ring and loop counts that jump
or go back, and the clock has to leave them out and carry on from the last good read.

    make h264-test

builds SPS units from the H.264 syntax and checks that `H264` reads their profile, level and picture
size back, and needs no samples.

    make build/media-test/audio-layers-test

checks AX's owner and the voice allocator against a fake AX in `media/test/fakes`: one start from
the first caller's core, gains and mutes per source, voices back when a source goes, and a release
and acquire from another core that the source's own thread carries out, with `AudioOutput` on top.
A source's voices have to start in one `AXUserBegin` section, a gain change has to reach its level
in 4 AX frames with the delta back at 0, and a 5.1 output has to get six voices with their rows,
under every TV setting, a surround TV with each channel on its own AX channel, moved by
`AUDIO_TV_ORDER` and folded again with `AUDIO_TV_SURROUND=0`. It also checks the SRC type a loop
and a sound get. `layout-test` checks every AC-3 channel mode's rows, with and without the
LFE, on a surround TV too, `AUDIO_TV_ORDER`'s parse, and `audio-decode-test --clips media/test/clips` decodes a clip for each and mixes it the way
AX does with the rows, so every tone has to land on its side. Both fail with `--swap-channels`,
which swaps two channels, and `make media-unit-test` checks that they do.
It's in `make media-unit-test`.

    make stream-checks
    build/media-test/player-live <file with the URL> <seconds> [<at>:<what>[:<value>] ...]

builds two tools that play real streams on the Mac and take a proxy from the environment the way
curl does. `hls-live` follows one through HlsStream and the demuxers. `player-live` plays one
through all of StreamPlayer, with stand-ins from `media/test/fakes` for the console's decoder, AX
and clock, a screen that asks for a picture 60 times a second, and a script of pauses, seeks,
which have to leave live as it was, quality picks, loads, releases and acquires of the foreground,
and audio that stops moving. The fake
decoder puts pictures out two units late, the way B-frames come out, and flags a unit that doesn't
start with a start code, a setup that doesn't start on a keyframe, a texture handed to it that it
still holds, and any call between a release and the next acquire, the player's end included. The
screen flags a texture decoded into while it's up. On live channels it plays 0.7 to 1 s after the
load, its time runs at the wall clock's rate to four places over 40 s, and quality picks play again
within a second, with nothing from ThreadSanitizer (`PLAYER_FLAGS=-fsanitize=thread`).
`PLAYER_REPLAY=1` plays a `file://` clip as live through `ReplayFetcher`, the way playertest does,
and `PLAYER_DUMP=<file>` writes the units the decoder gets, so two builds' dumps of the same clip
can be compared with `cmp`.

    media/test/tools/replay-captures.py <capture folder> <URL file> [--from <seconds>] [--rungs p,s]

serves a local capture of a Twitch ad break over HTTP on 127.0.0.1 the way Twitch served it: each
media playlist the capture kept at the time it was current, counting from the first request, and
each segment after the time its fetch took. It writes the master's URL to the URL file for
`hls-live` and `player-live`, which then play the break's real bytes and playlist timing. Captures
stay out of the repo; the script says what folder layout it reads. With `player-live`, the status
poll logs each change to `status.ad` as `status: ad ...` and `status: live ...`.

## Web Audio

An `AudioContext` renders on a thread of its own, Web Audio in the table above, four quanta at a
time and about 40 ms ahead of AX. It writes 16-bit samples into an `AudioOutput` of its own at the
context's rate, one or two AX voices that play to the TV and the GamePad. With an `AudioWorklet` the
graph renders on the worklet's thread, on core 1 with the page's script, and the Web Audio thread
waits for it. `decodeAudioData` goes through `AudioFile`, and the HRTF data behind `PannerNode`'s
HRTF model is WebKit's Composite.wav, built into the engine.

A page gets four rendering contexts and eight playing `<audio>` elements. Each context plays
through voices of its own and AX mixes them, so a page with a game library's context and an ad
SDK's plays both. A context past that stays suspended and `resume()` fails, and an element past that has its `play()` refused with
NotAllowedError. Both need a user gesture to start, the way the engine's settings already say. The
limits count across the process, so in the browser they cover every tab.

In `env.txt`:

- `WEBKIT_WEB_AUDIO=0` turns Web Audio off.
- `WEB_AUDIO_OUTPUT=0` renders and drops the samples, with nothing through AX.
- `WEB_AUDIO_AHEAD_MS` sets how far ahead of AX a context writes, 40 by default.
- `WEB_AUDIO_CONTEXTS` sets how many contexts render at once, 4 by default, 0 for no limit.
- `MEDIA_AUDIO_ELEMENTS` sets how many `<audio>` elements play at once, 8 by default, 0 for no
  limit.
- `WEB_AUDIO_HRTF=0` leaves the HRTF data out, so HRTF panners put out silence.
- `WEB_AUDIO_ELEMENT_SOURCE=0` leaves an element on its own AX voices and a
  `MediaElementAudioSourceNode` silent. On by default, the node takes the element's sound and the
  element's own voices go quiet.

The system log gets a line when a context starts and stops, when AX runs out of what it wrote, and
every 30 s while one plays, and one for each `decodeAudioData`:

    web audio: a context plays at 48000 Hz, 2 channels, 1920 frames ahead, 2 AX voices out
    web audio: the graph takes 3.1% of the audio core, longest quantum 0.21 ms of 2.67, 0 underruns, 2 AX voices out
    web audio: decodeAudioData made 36048 frames of 2 channels at 48000 Hz from 19584 bytes in 12 ms

    make audio-file-test

decodes media/test/five-one.m4a and one of leanback's MP3 sounds through `AudioFile` and FFmpeg's
own demuxer and decoder and checks they match, at the file's rate and at 44.1 kHz, with the MP3 as
long as its WAV twin. It also reads made-up WAV files of every sample format, mixes to mono and turns
junk down. `make fft-test` checks the FFT Web Audio's analyser and convolver use.

## Media elements and Web Audio

ENABLE_VIDEO, ENABLE_MEDIA_SOURCE and ENABLE_WEB_AUDIO are on, with fullscreen, media capture and
EME off. `WEBKIT_MEDIA_SOURCE=0` and `WEBKIT_WEB_AUDIO=0` in the environment leave MediaSource and
AudioContext out of pages, and the first page logs `media: MSE on|off, Web Audio on|off`.

- `MediaPlayerPrivateWiiU` is the only media engine. It plays a URL through a `Media::ElementPlayer`
  the app makes, set with `Biscotti::setElementPlayers`. `Media::ElementPlayers` makes them, each
  an `ElementRouter` over a Router of its own, so an element plays what the page's player does: MP4
  files and HLS, H.264 and AAC. Without a factory every type reads as unsupported, and a source
  with no type to go by fails its load with a format error.
- `buffered` for a file or an HLS VOD runs from where the player last started reading, behind the
  playhead too, to what it has demuxed, so a page's buffer bar shows what's been read since the
  load or the last seek it had to read again for.
- `preload="metadata"` loads until the player knows the duration and has its first units (the
  first picture's too, for a video), then reads nothing more, and the element stays at
  HaveMetadata. play(), a seek or `preload="auto"` reads on. The log says `metadata only: holding
  the file after its first units` (or `the stream` for HLS) and `metadata only: reading on, for
  play` (or `a seek`, `preload`).
- `canPlayType` says "probably" for MP4 types (`video/mp4`, `audio/mp4`, `audio/x-m4a`,
  `audio/aac`, `video/x-m4v`) with codecs it takes: avc1 or avc3 in Baseline, Main or High up to
  level 4.2, and AAC-LC or HE-AAC, MPEG audio (`mp4a.40.34`, `mp4a.6B`, `mp4a.69`) when the app's
  FFmpeg has the MP3 decoder, and ac-3 or ec-3 in `audio/mp4`, for `video/mpeg` and `video/mp2t`
  with MPEG-2 video (`mp2v`, `mpeg2`, `mp4v.60`, `mp4v.61`) and sound the app's FFmpeg decodes, when
  its set has the MPEG-2 decoder, and for `audio/mpeg` with no codecs or `mp3`. "maybe" for the
  MP4 types without codecs, `video/mpeg` and `video/mp2t` without codecs, and for HLS
  (`application/vnd.apple.mpegurl`, `application/x-mpegurl`, `audio/mpegurl`, `audio/x-mpegurl`),
  and "" for the rest. The first 16 types a run asks about go to the log as `media: <type> is
  <answer>`, with "for MSE" after the type when a MediaSource asks.
- A MediaSource takes fragmented MP4, `video/mp4` and `audio/mp4` only, with the same codecs, so
  `MediaSource.isTypeSupported` is true for those and false for WebM, HLS, AC-3, E-AC-3, MPEG audio and the rest.
  `SourceBufferPrivateWiiU` reads what the page appends through `Media::AppendParser` (over
  `Fmp4Demuxer`), and what WebCore enqueues goes to the element player's `Media::SampleSink`. Every
  track gets an id no other SourceBuffer has, and keeps it across init segments, so a quality
  switch is the same track with a new setup. WebCore keeps up to 40 MiB buffered for a SourceBuffer
  and 6 MiB for an `audio/...` one, and the page evicts past that. The ready state WebCore works
  out from what's buffered holds at HaveMetadata until the player has a picture or sound to start
  with. A seek waits for its target to be buffered, then the player drops what it had queued and
  the SourceBuffers feed it from the sync sample before it. A video that gets the screen back
  loads again empty where it was, and the SourceBuffers feed it from there. The log says `media:
  an MSE load for a video|an audio element`, `media: MSE source buffer <n> for <type>`, `media:
  MSE init segment <n>, track <id>: video <w>x<h>|audio <rate> Hz, <n> channels`, `media: MSE
  feeds the player again from <n> s`, `media: MSE end of stream at <n> s` and `media: an MSE append
  failed: <why>`. An `endOfStream("decode")` or `("network")` pauses the player, which then
  reports the error until the page ends the stream cleanly or appends again, and the log says
  `media: MSE decode|network error, the player stops`. Edit lists aren't read, so a stream whose first picture comes after 0 starts
  within WebCore's time fudge of it.
- WebCore asks a SourceBuffer whether the player takes more before it hands a track's first
  sample over, and the track gets configured with that sample, so a track the player hasn't been
  configured with yet always takes more.
- `WEBKIT_MSE_TRACE=1` in `env.txt` traces each MediaSource, and the log says `media: MSE trace on
  (WEBKIT_MSE_TRACE)` once. Each append gets `media: MSE trace: buffer <n> append <n>: <bytes>
  bytes, [an init segment and ]<n> samples from <s> to <s> s, the first a keyframe|not a keyframe,
  timestampOffset <s>[, failed]`, or `no samples` for one with only part of a box or only boxes
  like sidx. A remove gets `buffer <n> remove <s> to <s> s at <s> s`. Once a second until the end
  of stream it logs `media: MSE trace: at <s> s, ready state <n>, duration <s> s`, then for each
  SourceBuffer `buffer <n> holds <ranges per track>, <n> appends, <n> samples read, <n> to the
  player, <n> times it was full[, no player]`. Samples read that never go to the player mean the
  player isn't taking them, and appends with no samples mean the page only appended init segments.
  The page's own requests are in `WEBKIT_LOAD_TIMING=1`'s `load:` lines, with the status, the bytes
  and the host and path without the query. Off by default.
- One `<video>` has the console's H.264 decoder and the video box at a time: the first to load
  while nobody has it, then the last one to play, and the one before pauses. One without it loads
  nothing and reads as ready, so its play() comes through. The picture shows through the page
  where the video's content box is, as the page's player does (below), and the app passes
  `View::videoRect()` to the screen. The log says `media: a video took the screen, loading at
  <n> s` and `media: a video gave the screen up at <n> s`.
- Up to eight `<audio>` elements load at once, and the ninth fails with a format error and logs
  `media: 8 audio elements are loaded already, so this one's load fails`. An `<audio>` element
  plays the sound alone: its Router sends every load, live ones too, to FfmpegBackend with
  `audioOnly`, which leaves the video packets unread, so it never takes the decoder or the video
  box, never pauses a `<video>`, and a file with video reads `videoWidth` 0.
- An element plays at its `playbackRate`, from 0.5 to 2, up to the most the media plays at. Live
  plays every rate at 1. A video's most comes from its size and frame rate against the decoder's
  70 million pixels a second: 1080p30 and 1080p60 play at 1, 720p60 up to 1.25, 720p30 and smaller
  up to 2. Sound alone goes up to 2. While a video plays past 1, the decoder's pictures are counted
  against the ones the clock needs over each 3 s, and under 90% of them the most drops to the
  quarter step below the rate times that share, never under 1, for the rest of the load. A rate
  under 0.5 plays at 0.5, and 0 or less at 1.
- The sound is resampled to the rate, so the pitch moves with it, and the audio stays the clock: the
  pictures follow it, so they come at the rate too. A change takes over from the sound already
  queued, a fraction of a second later. Seeks, pause and play keep the rate, and so do later loads.
- When the rate that plays is less than the page asked for, the element takes it as its
  `playbackRate` and fires `ratechange`, so the page reads what plays. `defaultPlaybackRate` is
  WebKit's own, which sets `playbackRate` at each load.
- `MediaElement::maxRate` is the most for the app's speed list, 0 when every rate plays at 1 (live,
  before a load, or `PLAYER_RATE=0`), and `MediaElement::rate` the element's `playbackRate`.
  Biscotti Web's full-screen player asks for 2 while R is held, or the most when that's less, and
  nothing for media that plays every rate at 1. Letting go goes back to the rate before
  (`MediaCommand::Rate`, logged as `media: command rate <n> element <id>`).
- The log says `rate: plays at <r>x, the page asked for <a>x, the most is <m>x` when the page's rate
  or the rate that plays changes, and `rate: the most is <m>x, <w>x<h> at <fps> fps` (or `sound
  alone`, `live`, `nothing loaded yet`) when the most changes while the page asks for a rate other
  than 1. A drop from the decoder ends with `the decoder put out <n>% of the pictures needed`.
  WebCore's side logs `media: playbackRate <a> plays at <r>, the most is <m>` at each change.
  `PLAYER_RATE=0` in `env.txt` plays every rate at 1.
- A `playbackRate` of 0 holds the media where it is: the backend is paused, the element stays
  playing (`paused` false, `currentTime` still), `MediaElement::rate` reads 0, and a rate above 0
  plays on from there. The log says `rate 0 holds the media where it is` and `rate <r> plays on from
  where it was held`. `PLAYER_RATE=0` leaves it out, so 0 plays at 1 as before.
- A seek that hasn't landed after 10 s logs `media: a seek to <n> s hasn't landed after 10 s`, and
  a failed load `media: a load failed: <why>`.
- There are no built-in controls. The render theme hands out no media controls script or style
  sheet, so `controls` draws nothing and the modern controls' JavaScript isn't in the app.
- An app draws its own: `Tab::mediaElements()` lists every element's state and
  `Tab::mediaCommand` plays, pauses or seeks one. On by default. `WEBKIT_MEDIA_CONTROLS=0` in
  `env.txt` leaves the list empty and the commands doing nothing, so the app has no controls to
  draw. The first call logs `media: element state for the app's controls on|off`.
  `MediaElement::qualityUp` says the stream has a variant above the one playing, and
  `MediaCommand::Quality` steps up to the next one by bandwidth (`HQ: variant 1 to 2 of 3 ...` in the
  log). A single file never has one.
- `MediaElement::audioInfo` lists the media's audio tracks by name and language when it has two or
  more, the audio renditions of an HLS master's group or a file's own tracks, with `audioTrack` the
  one playing. `MediaCommand::SetAudio` with an index plays that one from where the media is, the way
  a quality pick does (`audio: track <n> to <n> of <n>, <name> (<language>)` in the log). Both come
  from `Backend::tracks()` and `selectTrack()`, which `FfmpegBackend` answers from its HLS renditions
  or the file's tracks. The page's own `audioTracks` list doesn't change.
- `MediaElement::loop` is the element's `loop`, and `MediaCommand::Loop` sets it (1) or takes it
  off (0). `MediaElement::playlist` is the page's `data-wiiu-playlist` on the element, so an app can
  step through the elements that share one name.
- Pages get `navigator.mediaSession` and `MediaMetadata` from `MediaSessionBridge.h`, since this
  build leaves WebKit's MEDIA_SESSION out: `setActionHandler()` with WebKit's actions and its
  TypeErrors, `metadata`, `playbackState` and `setPositionState()`. `MediaElement::sessionPrevious` and
  `sessionNext` say the page has a `previoustrack` or `nexttrack` handler, and
  `MediaCommand::PreviousTrack` and `NextTrack` run it. `sessionSeekTo`, `sessionSeekBack` and
  `sessionSeekForward` say it has `seekto`, `seekbackward` and `seekforward`; `MediaCommand::SessionSeekTo`
  runs `seekto` with `seekTime` seconds, and `SessionSeekBy` runs `seekbackward` (negative seconds) or
  `seekforward` (positive) with `seekOffset` the size of seconds. They answer false when the page has
  no handler. `setPositionState()` is checked and kept for nothing. The log says `media session: handlers on
  <host> now <actions>`, `media session: nexttrack ran the page's handler` and `media session: the
  page's <action> handler threw: <error>`. Only the main frame gets it. `WEBKIT_MEDIA_SESSION=0` in
  `env.txt` leaves it out; it's on by default. `make bridge-test` checks the script on the Mac.
- `<track>` subtitles and captions are WebCore's own: it loads and parses WebVTT files, data: URLs
  included, keeps each track's `activeCues`, fires `cuechange`, and pages read and set `textTracks`
  and `mode` the standard way. WebCore draws cues through the controls script the render theme leaves
  out, so it draws none, and the app does. `MediaElement::captionTracks` counts an element's
  subtitles and captions tracks, `captionTrack` is the one showing, -1 for none, and `cues` holds that
  track's active cues with their text, tags and all, and their settings, as WebCore keeps them up to
  date. `MediaCommand::Captions` with a track's index shows it and disables the others of those kinds,
  and -1 turns them all off, the way a page's script would (`media: captions on|off on element <n>, <n>
  tracks` in the log). Every page's caption preference is automatic, so a `default` track shows from
  the start and nothing else does until the page or the app picks one; WebCore's own default shows
  only forced subtitles. `present/Captions.h` parses a cue's text into styled lines and places the
  cues over a picture by WebVTT's line, position, size and align, and `make build/media-test/captions-test`
  checks it on the Mac.
- The player makes in-band tracks of its own, which go through the same list. Each of an HLS
  master's SUBTITLES renditions is a subtitles track with the rendition's name, language, DEFAULT
  and FORCED. Once one shows, `media/HlsSubtitles.h` follows its media playlist on a thread of its
  own and reads WebVTT segments from 5 s behind the position to 30 s past it, timing cues by
  X-TIMESTAMP-MAP onto the video's timeline. VOD and EVENT streams through `FfmpegBackend` get them;
  live ones through `StreamPlayer` don't. CEA-608 captions in H.264 (A/53 user data SEI) come out
  as a captions track named CC1 once the first caption shows up, live and on-demand, from
  `media/Cea608.h`: CC1 only, pop-on, roll-up and paint-on, with no colors or italics. A pick
  stays across the Router's switches between backends. The log says `media: in-band subtitles|captions
  track <n>, <language>, "<label>"`, `media: in-band text track <n> picked`, `subtitles: following
  track <n>`, `subtitles: track <n>'s first segment, <n> cues, timed by ...` and `captions: 608 CC1
  in the video, first ...`. `HLS_SUBTITLES=0` in `env.txt` leaves the renditions out and
  `PLAYER_CAPTIONS=0` leaves 608 out; both are on by default. `make captions-inband-test` and `make
  hls-subtitles-test` check them on the Mac.
- With `Biscotti::setMediaNeedsGesture(true)`, which Biscotti Web sets, nothing starts without a
  touch or a button press the page is handling, muted or not (`media/StartRule.h`). A play or a load
  under one unlocks that element for good, so the page's own controls, a new source and autoplay
  work on it after. Until then the autoplay attribute, a MediaSource attach and play() from a timer
  or a callback find it locked. A timer or promise callback within a second of the gesture still
  counts. A fetch's answer counts only inside that second too, though WebKit hands the gesture on to
  it for 10 s. play() rejects with NotAllowedError and the element stays paused, with no event, and
  each refusal logs `media: play refused, no gesture (<video>|<audio>[, muted])`. One that plays
  keeps playing through WebKit's checks after. A media document, a file opened on its own, plays.
  Biscotti Web's `env.txt` can have `BISCOTTI_WEB_AUTOPLAY=1` for WebKit's own rule below. 0, or no
  line, keeps this one.
- A bare video or sound file, one a URL goes to straight, opens as a media document, a page of its
  own that plays it, once the app has set element players. On by default.
  `WEBKIT_MEDIA_DOCUMENTS=0` in `env.txt` sends it to the download question instead. The first
  `setElementPlayers` logs `media: a bare video or sound file opens as a page` or `goes to the
  download question`.
- Without it, which is the TwitchU app, WebKit's settings decide: a `<video>`, muted or not, and an
  `<audio>` with sound need a gesture, and a muted `<audio>` can start by itself. An AudioContext
  only starts rendering from a gesture either way.
- `make build/media-test/element-test` checks `ElementRouter` against a fake backend on the Mac: what readyState
  and networkState read at each Router state, the callbacks each poll asks for, seeks, one video
  on the screen, the audio limit, an `<audio>` over a file with video, pushed loads, and the start
  rule for each way a page starts an element, before and after a gesture unlocks it. `make
  media-test` runs `append-parser-test` on captured init segments and fragments, whole and in
  odd-sized pieces, and each track's samples have to come out in decode order. With `MSE_CLIP` set
  it also reads a 120 s clip's separate video and audio streams the way a plain MSE player appends
  them, and each track's samples have to follow on with no gap and cover the same time as the
  other's.
- The FFT behind analysers, convolvers, oscillators' wave tables and HRTF is FFmpeg's `av_tx`
  (`FFTWiiU.h`), so every app that links the engine links libavutil. `make fft-test` checks it
  against a DFT on the Mac, with the Mac's FFmpeg build.

## The page's player

Apart from the media elements (above), a page whose origin the app names in
`View::setPlayer` gets the app's `Biscotti::Player` as `window.wiiu.player`:

| member | what |
|---|---|
| `attach(element)`, `detach()` | the video shows in element's content box |
| `load(url, startTime)`, `unload()` | an HLS master or media playlist, or a file through the Router; startTime in seconds, for VOD |
| `play()`, `pause()`, `seek(seconds)` | |
| `setQuality(index)` | index into qualities, -1 for the player to pick |
| `volume`, `muted` | read and write |
| `state` | idle, loading, ready, playing, paused, buffering, ended, error |
| `paused`, `currentTime`, `duration`, `buffered` | duration is Infinity for live, buffered `[[start, end], ...]` |
| `qualities`, `quality`, `autoQuality` | `[{name, bandwidth, width, height, frameRate}]`, the index playing, whether the player picks |
| `videoWidth`, `videoHeight` | |
| `error` | `{status, url, body, message}` while the state is error, null otherwise |
| `reconnecting` | true while a live stream's playlist doesn't answer and the player keeps trying; "state" goes out when it changes |
| `ad` | `{rollType, podPosition, podLength, duration, startTime}` while a stitched ad plays, null otherwise |
| `caption` | `{text, startTime}` while a 608 caption shows, null otherwise; startTime is when it came up |
| `onevent` | set by the page, called with "state", "quality", "volume", "time", "ad" or "caption" |

The engine polls the player's status ten times a second and calls `onevent` for what changed,
"time" at most four times a second while the position moves. Calls go straight to the player,
and the getters read its status again right after one, but events only ever go out from the poll.
A new page in the main frame unloads the player, and the old page's object stops answering.

`ad` comes from the ad's cue in the playlist (Twitch's `twitch-stitched-ad` DATERANGE) and turns on
when the ad's first picture plays, not when it's fetched, and off when live's does. Each ad in a
break is its own: "ad" goes out again at the next one with the next `podPosition`. `rollType` is
preroll, midroll or postroll, empty when the playlist didn't say, and `podPosition` counts from 0
of `podLength`, 0 of 0 when it didn't. `duration` is that ad's length in seconds, 0 when unknown,
and `startTime` is where it started in `currentTime`'s seconds, so `currentTime - startTime` is how
long it has played. A player without the `player.ads` capability leaves `ad` null.

`caption` is CC1 of the 608 captions in the video, the rows showing joined with `\n`, for a page
that draws its own. It changes when the picture with the change plays, and a roll-up or paint-on
caption typed out a few letters a frame waits 0.3 s for the next letters before it goes out.
`startTime` is the `currentTime` it was read at. The first one logs `window.wiiu.player: first
caption at <n> s`. `PLAYER_CAPTIONS=0` in `env.txt` leaves it null.

The TwitchU app and webtest hand the page a `PagePlayer` (`media/PagePlayer.h`). Its `Router`
probes each load: a live HLS stream whose variant lists avc1 goes to `StreamPlayer`, and VODs,
EVENT playlists and files such as a clip's MP4, an MP3 or an ADTS AAC file go to `FfmpegBackend`,
with seeks, a duration and qualities. Each load's choice goes to the log as `router: <path> -> live|vod (<why>)`, the URL's
path only. `PLAYER_ROUTER=0` in `env.txt` leaves the Router out, and `StreamPlayer` plays every
load as live: a VOD plays through from where the load starts, with no seeking and no duration.

An HLS master can carry its audio apart from the video, in an `EXT-X-MEDIA` TYPE=AUDIO rendition
with a playlist of its own. `FfmpegBackend` plays those. `HlsStream` follows the rendition's
playlist beside the variant's and hands its segments (fMP4 or TS, AAC) after each video segment, up
to where the video got to, and a second demuxer reads them. The audio is the clock. The two line up
by the discontinuity sequence, which is the same in every rendition for the same media, so variant
switches and seeks keep them together. The rendition is the one with DEFAULT=YES, else the one in
`HLS_AUDIO_LANGUAGE`'s language (a code like `de`), else the first. One with no URI is in the
variant's segments and plays as before. A group whose CODECS has no audio codec that plays here is
left out, and so is a rendition whose playlist doesn't load; the variant then plays alone. Each
playlist follows its own live and ENDLIST rules, and a live pair ends when either one ends, since
the audio is the clock. The Router sends a live master with such a rendition to `FfmpegBackend`
too. `HLS_ALT_AUDIO=0` in `env.txt` turns it off and plays the variant alone. The log says
`hls audio: "English" (en), 2 ch of 2 in audio group "aac", DEFAULT=YES, from its own playlist`.

Segments under `EXT-X-KEY:METHOD=AES-128` get decrypted as AES-128-CBC with the IV from the tag or
the segment's sequence number. Each key is fetched once per URI and never logged. `SAMPLE-AES`
and keys in other KEYFORMATs are refused, and so is the stream. `HLS_AES128=0` turns decryption
off, and an encrypted stream then fails with `AES-128 segments with AES-128 off`. Live encrypted
streams go to `FfmpegBackend` too. `EXT-X-BYTERANGE` segments and a MAP's BYTERANGE are fetched as
HTTP ranges.

The app tells the system what the videos are doing the way the stock browser does (`media/ScreenWake.h`).
Each Router reports its state, and every 500 ms a poll checks them. While one is preparing, playing,
buffering or seeking, `IMStartAPDVideoMode` runs once, so auto power-down is 4 h instead of its default
1 h, and `AVMEnableTVDimming(0)` and `AVMEnableDRCDimming(0)` keep both screens from dimming. Once none is
active and one has been paused for more than 20 frames, has ended or has failed, `IMEndAPDVideoMode` runs and
both screens may dim again (one 5 minute timer for both, the TV to about 25 percent and the GamePad to
about 30). Each change of dimming mode is followed by `IMDisableDim` and `IMEnableDim`, which restart the
dim timer. The calls only happen while `IMIsAPDEnabled` or `IMIsDimEnabled` says the setting is on, and
`IMDisableAPD` is never called here. The screensaver's own hold with `IMDisableAPD` (audio playing under it) leaves
`IMIsAPDEnabled` saying off, so while it holds, the setting counts as on and video mode still starts. A Router that unloads or goes away ends video mode at once, as does
the app's exit, so every start has an end. HOME makes no calls of its own; the videos it stops pause, and
the poll ends video mode after 20 frames. Every app that plays through a Router gets it, `<audio>` elements
included; `PLAYER_ROUTER=0` has no Router and so no video mode. `MEDIA_KEEP_SCREEN_ON=0` in `env.txt` turns the
system calls off, and it's on by default. `PLAYER_KEEP_AWAKE=0` does the same. The log says `screen wake: playing, video mode on` and
`screen wake: stopped, normal timers back`.

When the app loses the foreground to HOME, an on-demand video's audio stops with the app's voices, and when the app comes back the Router pauses the video where it was, so it never plays by itself and a press on play goes on from there. There's no seek: the decoder picks up again from the last keyframe, and the page never sees a position the video wasn't at, so a page that reports progress (Jellyfin's resume point in LitefinU) keeps the real one. A live load is left as it was. `PLAYER_HOME_PAUSE=0` in `env.txt` turns the pause off. `PLAYER_HOME_REWIND=1` also sends it back to 0:00, as the stock browser does. The log says `router: back from HOME, paused at 754.2 s`, or `router: back from HOME, paused at 0:00` with the rewind. Biscotti Web also closes its full-screen player on the release.

The attached element's content box paints see-through, after its own background and border and
before anything the page draws in front of it, so the page's controls and gradients still land on
the video. `View::videoRect` says where the box is in view pixels, for the app to draw video under
the page there. Only blocks clear. A box inside a transparency layer (opacity under 1, a filter or
a blend mode) only clears that layer.

A page with the player can have it fetch any URL, and a failed load hands the page the start of
the answer, so `setPlayer` should only name origins the app trusts.
