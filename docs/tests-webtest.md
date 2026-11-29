# Test apps: webtest

## webtest

The engine in an app: it loads one page, puts it on the TV through the screen above, and logs how
long startup, the load and each of the first frames took to `sd:/wiiu/webtest/results.txt`. The
GamePad shows the same log, drawn with FreeType in the console's own font, or the TV's picture with
"mirror" in `gamepad.txt`. A thread of its own on core 2 draws the log once a second, under the
player's threads there, since drawing it on core 1 came out of the page's time, and the main thread
only puts frames up. The engine thread paints straight into the screen's page, or with "composite"
in `compositing.txt` composites the page on the GPU and hands the screen each texture through a
ComposedPage. Then the first five frames' lines split their time into the update (layout, the
rendering update and the layers taking what changed), painting the layers that changed and drawing
them, with the tiles and pixels painted, the texture writes that waited for the GPU, and the layers
drawn, how many paint content and the biggest. Every 10 s a "composite:" line gives the frames
drawn, each part's average, the longest paint, the tiles and pixels painted in all, the last frame's
layers and the GPU memory compositing holds, now and at most. A second line takes the slowest paint
apart: the layers painted, how many of them whole and how many new or at a new size, and the biggest
single paint with its layer's size and the name WebCore gave that layer, its renderer and the
element's id or class. A row that slides without being painted again shows up as paint near 0
through it. "composite scroll" in `compositing.txt` also scrolls the page the same way each run: 12
s after the first frame, Down 12 times 700 ms apart, then Up 12 times. With `WEBKIT_PAINT_SPLIT=1`
or `record` in `env.txt`, a line after those takes the slowest paint apart, and a "paint split:"
line sums the same parts over the 10 s: the tiles' buffers, walking and painting or recording and
replaying with the replay's glyph runs, the texture writes' wait, copy and flush, what's left of the
paint, and the operations recorded. The startup lines say whether painting in place and visible
tiles first are on. The first five frames' lines and the paint split lines count the tiles painted
in place and through a buffer, in the view, near it, and left waiting for a later frame, and every
10 s a "composite, tiles:" line gives the same counts for the slowest paint and for all the frames.
Image layers' uploads count as neither in place nor through a buffer, and a tile counts as in the
view when it meets the view, with visible tiles first on or off. `WEBKIT_REPAINT_TRACE=1` in
`env.txt` logs what marks layers bigger than a tile dirty: each chain of return addresses a dirty
rect came through, once, for addr2line against the ELF, and for each paint of half such a layer or
more, how many rects made it, how much of it they cover between them and which chains they came
from. `WEBKIT_REGEXP_PROFILE=1` in `env.txt` times every regexp compile and run in the Yarr
interpreter (0 or unset leaves it off, one check per regexp run) and logs, every 10 s and once more
when the main frame finishes loading, a "regexp interval:" or "regexp total:" line with the compiles
and their milliseconds, the runs and theirs, the share that matched, and the regexp cache's hits and
misses. A "regexp interval jit:" line splits the run time by whether the 32-bit Yarr JIT would take
the pattern: `accept` is what it would compile, and the fallback counts are the runs on patterns it
hands back to the interpreter, by reason: `unicode` (u or v flag), `backref`, `lookbehind` and
`quantgroup` (a group quantified other than `?`, unless it's a non-capturing group ending the
pattern). Runs of a pattern the profile never saw compile are `unknown`. Up to five `regexp top`
lines follow, the patterns with the most run time so far, with the first 60 printable ASCII
characters of the source and its flags; subject strings are never logged. Against a profile, the
regexp milliseconds over the same span are the share of JS time a regexp JIT could shrink, and
`accept` is the part a 32-bit JIT could reach. `make regexp-profile-test` runs the counting and the
line formats on the Mac. The regexp JIT is on by default, and so are the baseline JIT and the DFG
below, in a build that has them. All three read their `env.txt` switch the same way: unset or `1` is
on, `0` is off, `debug` is on with extra logging, and any other value is off. `WEBKIT_REGEXP_JIT=0`
in `env.txt` interprets every regexp, unset or `1` compiles the patterns the 32-bit Yarr JIT takes
into the codegen area, and `debug` does that and also runs the interpreter after every JIT run and
logs a "regexp jit: mismatch" line, for the first 100, when the two disagree. Only the main thread
compiles and runs JIT code, and only while it's on the codegen core and is the thread that set the
pool up; workers interpret. The startup line "regexp jit: codegen area" gives what the OS handed
out, "regexp jit: pool" says the JIT is on, and "no codegen area", "not pinned to the codegen core"
or "switch to R-X refused" say it isn't, and every regexp then runs on the interpreter. The pool is
set up when the first VM is made, on the engine thread in webtest, Biscotti Web, TwitchU and
LitefinU (core 1, which is the codegen core) and on the pinned JavaScript thread in jsctest. A VM
made on a thread that isn't pinned to core 1 sets nothing up and interprets. The setup is a handful
of OS calls, one small allocation and its log lines. `make codegen-pool-test` runs the pool's setup,
those fallbacks and the write window on the Mac. The area is never writable and executable at once:
it's switched to writable only while a compiled regexp is copied in, and back before anything runs.
With the profile on as well, a "regexp interval ran:" line splits run time between the JIT and the
interpreter, with the interpreter's runs by reason: `thread` and `core` (compiled somewhere the JIT
can't run), `area` (no codegen area), `pool` (its 2 MiB are full), `pattern` (the JIT handed the
pattern back) and `stack` (compiled, but the JIT gave that run back, which it does when it runs out
of room for its backtracking state). The `regexp top` lines add `ran=` with the same reasons.

A `-jit` build (`JSC_JIT=1`) has JSC's baseline JIT next to the asm LLInt, and it runs by default.
`WEBKIT_JIT=0` in `env.txt` keeps every function on the LLInt, the same as a `JSC_LLINT_ASM=1`
build, and `WEBKIT_REGEXP_JIT` still decides regexps on its own. In a build with no JIT `WEBKIT_JIT`
does nothing, and the pool setup logs "baseline jit: not in this build, WEBKIT_JIT and WEBKIT_DFG do
nothing" once if `env.txt` sets either to anything but 0. With no codegen area, or a thread that isn't
pinned to the codegen core, the pool setup logs why and every function stays on the LLInt: the pool is
set up in `JSC::initialize()`, before the first VM, so a failed setup is known before any VM decides
about thunks. "baseline jit: off, WEBKIT_JIT=0" says the switch turned it off. After the setup, however
it ends, one line in log.txt and the system log sums it up: "js tiers: <cloop|llint asm>, baseline jit
<on|debug|off|not built>, dfg jit <same>, regexp jit <on|debug|off>". A JIT reads off there when the pool
didn't come up, and the DFG whenever the baseline JIT is off. `WEBKIT_JIT=debug` also validates
bytecode as it's generated and logs every function it compiles with its code's address range and the
pool's use, so a crash PC in the pool names a function. JSC's own options go in `env.txt` too, as
`JSC_` and the option's name: `JSC_thresholdForJITAfterWarmUp=10` and `JSC_thresholdForJITSoon=10`
compile functions much earlier than the defaults (500 and 100), which runs more of the JIT's code
sooner. jsctest, webtest, Biscotti Web and TwitchU all put `env.txt` in the environment before JSC
starts.

The JIT's code shares the regexp JIT's pool, 16 MiB of the 32 MiB codegen area in this build. The
last 2 MiB only take code that has to succeed, the JIT's thunks. Functions, inline caches and
regexps stop short of it, and a function stops getting compiled 256 KiB before that, so a full
pool leaves new code on the LLInt and the interpreter instead of crashing. The same thread rule as
the regexp JIT applies: only the main thread compiles, and only while it's on the codegen core. A
function that gets hot anywhere else stays on the LLInt. There's no concurrent compiler.
"baseline jit: on" (or "debug") at startup says it's on. "baseline jit: refused off the main
thread", "refused on core" and "pool at ... new functions stay on the LLInt" are logged the first
time a function stays on the LLInt for that reason.

Only the thread that set the pool up, the engine thread, gets the JIT at all. A VM made on any
other thread, a Web Worker's or an audio worklet's, gets no thunks, enters every function through
the LLInt's own entry points, and never takes pool memory or opens a write window, the same as a
build with the JIT off. The LLInt's default call path is its own trampoline in every VM, so a
worker never runs code from the pool either, which keeps a write window on the engine thread from
pulling the area out from under it. "baseline jit: a VM on thread X, not the pool's, runs on the
LLInt with no thunks" is logged for the first such VM. Behind that, the pool refuses memory on any
other thread ("jit: N bytes asked for on thread X, not the pool's, refused") and a write window
opened off it ends the app. `make codegen-pool-jit-test` builds the pool with the JIT on and runs a
stand-in VM on a second thread on the Mac.

Biscotti Web's, Twitch's and LitefinU's Makefiles build the `-dfg` flavor by default, into
`build-dfg/`. `JSC_DFG=0 JSC_JIT=1` builds the `-jit` flavor into `build-jit/` and `JSC_DFG=0` the
one with no JIT into `build/`. webtest and jsctest build the flavor their own targets name and
default to the one with no JIT.

A `-dfg` build (`JSC_DFG=1`) adds JSC's DFG JIT, the optimizing tier above the baseline JIT. It runs
by default, with `WEBKIT_DFG=0` in `env.txt` to turn it off, and it only runs with the baseline JIT on
too. With `WEBKIT_DFG=0` the build behaves like a `-jit` one. In a build without the DFG `WEBKIT_DFG`
does nothing, and the pool setup logs "dfg jit: not in this build, WEBKIT_DFG does nothing" once if
`env.txt` sets it to anything but 0. The DFG follows the baseline JIT's rules: it
compiles in place on the pool's thread while that thread is on the codegen core, never on a thread
of its own, and its code comes out of the same pool. A function that gets hot anywhere else stays
on the baseline JIT. "dfg jit: on, compiling on core N with the baseline JIT, no compile thread" at
startup says it's on, "dfg jit: off, WEBKIT_DFG=0" says the switch turned it off, and "dfg jit: off, it
needs the baseline JIT and WEBKIT_JIT=0 turned that off" says the baseline JIT is off.

`WEBKIT_DFG=debug` also logs every compile, every OSR exit the first time it's taken and every OSR
entry:

    dfg jit: <n> <function>#<hash> bc#<i> <start>-<end> <bytes> bytes, compile <ms> ms, pool <KiB> KiB
    dfg exit: <n> <kind> at bc#<i> in <function>#<hash>
    dfg osr entry: <n> <function>#<hash> at bc#<i>

`bc#0` is a compile for a call and anything else is one for a loop. "dfg jit: <n> compiles (<f>
failed), mean <ms> ms, max <ms> ms, total <ms> ms, <KiB> KiB of code" is logged every 64th compile
and when jsctest finishes, in both modes. JSC's options that tune the DFG go in `env.txt` the same
way: `JSC_thresholdForOptimizeAfterWarmUp`, `JSC_thresholdForOptimizeAfterLongWarmUp` and
`JSC_thresholdForOptimizeSoon` (1000 each) set how hot a function gets before the DFG takes it,
`JSC_osrExitCountForReoptimization` (100) and `JSC_osrExitCountForReoptimizationFromLoop` (5) how
many exits throw a compile away, `JSC_useOSREntryToDFG=false` keeps loops from entering DFG code,
`JSC_forceOSRExitToLLInt=true` sends every exit to the LLInt instead of the baseline JIT, and
`JSC_useOSRExitFuzz=true` with `JSC_fireOSRExitFuzzAtOrAfter=<n>` forces exits from the nth check
on. `JSC_useDFGJIT=false` turns the tier off too.

Throwing DFG code away repatches the calls into it, and the collector thread does that when it
finalizes a collection. The pool only takes writes from its own thread, so a repatch asked for on
any other thread waits on a queue with the old code left in place, and the pool's thread runs the
queue when the heap finalizes the collection, before any JS runs again. The first queued repatch
logs "jit: repatch asked for on thread <t> (<name>), not the pool's, queued for the pool's thread",
and the first run of the queue "jit: ran <n> repatches queued off the pool's thread, run <r>" (every
run with `WEBKIT_JIT=debug` or `WEBKIT_DFG=debug`). "jit: <n> queued repatches ran at a repatch, not
at a collection's finalize" is logged once if the queue ever ran anywhere else, which means the old
code may have run after the repatch was asked for.

A text field taking focus brings up the keyboard on the GamePad. OK types the text in and presses
Enter a loop later, once the page has had the text, except in fields that take new lines; A on a
focused field brings the keyboard back. What gets typed stays out of the log.

    sd:/wiiu/apps/webtest.wuhb
    sd:/wiiu/webtest/index.html        the test page, from webtest/sd
    sd:/wiiu/webtest/gc.html           optional, a page that keeps the garbage collector busy
    sd:/wiiu/webtest/start.txt         optional, a URL to load instead, on its first line
    sd:/wiiu/webtest/jsc.txt           optional, JavaScriptCore options, one name=value to a line
    sd:/wiiu/webtest/env.txt           optional, environment variables, one name=value to a line
    sd:/wiiu/webtest/hosts.txt         optional, "name address" lines, each sending a name elsewhere
    sd:/wiiu/webtest/profile.txt       optional, turns the profiler on
    sd:/wiiu/webtest/player.txt        optional, "standin", "fail <status>" or "dump", for the player
    sd:/wiiu/webtest/gamepad.txt       optional, "mirror" puts the TV's picture on the GamePad
    sd:/wiiu/webtest/compositing.txt   optional, "composite" composites the page on the GPU, "composite scroll" scrolls it too

webtest and jsctest also read `env.txt` (webtest `jsc.txt`, `start.txt` and `hosts.txt` too) from the
wuhb's own `/vol/content` as defaults under the SD's files. On a name both set, the SD wins, and the log
marks each content line with `(content)`, or `(content, overridden by the SD)` when the SD's line won. A
run can repack the wuhb with the lines it needs and upload it by wiiload, with nothing written to the SD first.

On the GamePad the D-pad and left stick send arrow keys, A Enter, B Escape, ZL and ZR page up and
down, + MediaPlayPause, L and R MediaRewind and MediaFastForward, Y BrowserSearch and X BrowserHome,
the keys Starshot's build for this engine listens for, as rows over `GamePadPage`'s default table
(see window.wiiu.gamepad). The right stick scrolls the page. Touching the GamePad's screen clicks the page
where the TV shows it. The main thread reads the GamePad at every frame through `GamePadInput`, or
its own thread in tight mode (see The screen), so a press made while the engine thread is busy
arrives late but arrives, and the system log says when one waited longer than 250 ms. The engine starts the console's audio when it initializes, which also
ends the launch music the system plays on the GamePad until an app does.

The engine runs on its own thread with an 8 MiB stack on core 1, where WebKit keeps its script and
collector threads too, and JavaScriptCore runs one GC marker. Caches, cookies and web storage go under `sd:/wiiu/webtest/data`. Fonts come from the
console: its standard system font gets written to `data/fonts` the first time and handed to
fontconfig from there, since fontconfig and cairo only take fonts they can find as files, while
FreeType reads it from the system's copy in memory. ICU's data, the images WebCore asks for by
name and the root certificates for HTTPS are in the app's content folder.

The engine's roots are the Mac's `/etc/ssl/cert.pem`, shipped as `ca-bundle.crt`. PEM files in
`EXTRA_ROOTS` ship as `extra-roots.crt`, one configure away:

    cmake -S webtest -B build/webtest -DEXTRA_ROOTS=revival-root.crt

and webtest hands them to `Biscotti::addTrustRoots` at startup. The engine writes its own roots
and those into `data/trust-roots.crt`, only when the file doesn't hold them already, and curl checks
against that from then on, the player's transfers too through `trustRootsFile`. Without
`EXTRA_ROOTS` there's no `extra-roots.crt` and curl checks against `ca-bundle.crt` alone.

`HOST_MAP` in `env.txt` sends names elsewhere, one or more `name=address` pairs split by spaces or
commas, `HOST_MAP=www.example.com=192.0.2.1` for one. It's empty unless `env.txt` sets it, so webtest
maps nothing by default, and a `hosts.txt` line does the same for one name. A name in both goes where
`HOST_MAP` says. With a mapping and the root its server's certificate comes from, webtest loads a
page the way the app loads Starshot: the name goes to the server that has it, SNI and the Host
header keep the name, and its certificate checks out against that root. One line at startup,
`HOST_MAP ...; extra roots ...`, says what went in and where the start page's host goes, and there's
no such line when neither is set. `Biscotti::mapHost` does the sending, with curl's
`CURLOPT_CONNECT_TO`, for every port. Before the page, webtest connects to each of those addresses
itself on port 443, once the way curl does, non-blocking, and once blocking, and logs what every
call returned. `WEBKIT_CURL_VERBOSE=1` in `env.txt` sends curl's own account of each request to
the system log, and a failed load says what curl said.

A socket on the console gets 8 KB to receive into unless it asks for more, and TCP brings in no more
than that a round trip, about 2.6 Mbit/s at 25 ms. So every socket curl opens, the page's and the
player's, gets set up before it connects (`SocketSetupWiiU.h`): window scaling and selective
acknowledgment, then the receive buffer, read back after. The socket library's own buffers take up
to 128 KB that way. Pages' sockets ask for 64 KB and the player's for 128 KB. A size the library
refuses gets stepped down once, to 96, 64, 48, 32 or 16 KB, and the size that took caps every socket
after it. The system log gets each refusal with errno and the library's own code, since wut turns
several of its codes into errno 22, and, once for each different outcome, how a page's socket got
set up. `WEBKIT_RECEIVE_BUFFER=<bytes>` in `env.txt` changes what pages' sockets ask for.

A process gets about 32 sockets, and wut's `poll`, which curl uses, refuses any past the 32nd. So
pages keep 10 connections open at most, idle ones included (see "Connections"), and never more than
20, whatever `WEBKIT_CURL_MAX_TOTAL_CONNECTIONS` says. curl queues the transfers that don't fit.
WebSockets take up to 4 more and the player one or two. The system
log gets a `sockets:` line each time more are open at once than ever before, and one at shutdown
with how many are still open, which should be 0: the socket library's shutdown after `main` waits on
any socket left open, and the app doesn't unload.

`WEBKIT_LOAD_TIMING=1` gives each load that goes out to the network a `load:` line in the system
log when it ends. In order: its type and priority, the status, the HTTP version and curl's
connection number, new or reused, how long WebKit kept it waiting for its host and for one of the 8
slots, and how many loads that host had going and waiting when it joined, how long until curl's thread took it, how long curl
held it for its own connection limits, DNS, connect and TLS on a new connection, the first byte,
how long the response sat before the engine thread took it, since curl pauses the transfer until
then, the body, how long the finish sat, how long the disk cache's work for it kept the engine
thread, the bytes, and the total. "from the disk cache" after the bytes means a 304 and the cached
copy. Then what the disk cache did: `cache miss` when it had no entry and the request went without
validators, `cache revalidated 304` when the validators got a 304 and the entry's body, `cache
changed` when they got anything else, `cache 304 without its entry` when the entry was gone by the
time the 304 came, and `cache skipped` for a reload or a request WebCore revalidates itself. The
validators sent follow in brackets, and `, stored` means the answer became a new entry. A fresh
entry that served with no request says `cache fresh (age A s of L s)`, with `, immutable` when
its answer said so, and its line has no HTTP version, connection or curl times, only the queue,
the disk cache's time, the bytes and the total. A load that
fails or gets canceled says so. Each image frame
decode gets a `decode:` line with its size, how long it took and which thread ran it. One from the
image decode thread (see "Threads") also says how long it sat in that thread's queue and how many
were still waiting behind it. A size of 0x0 is a decode that failed. Every
10 s a `loads:` line gives the most loads running at once and the most sockets open in that time (see
"Connections").

Pages from the start page's origin get `window.wiiu.player` (see "The page's player"), played by
`StreamPlayer`, with its video under the page's see-through box. The engine thread makes it once
the engine is up, since the engine sets up the network and AX it uses, and ends it before the
engine shuts AX down. It logs the size of each decoder it sets up, anything that fails, and every
10 s while playing the pictures shown and dropped, units left out to catch up, keyframe skips,
stalls, audio gaps filled, underruns, how far ahead it holds, and frame to audio: how far each
picture it put up was from the audio clock then, on average and at worst. Nothing it logs has a URL in it,
since usher's carry the playback token.

When a picture comes out of the decoder more than 50 ms behind the audio clock, the player leaves
the next picture nothing refers to (nal_ref_idc 0, a B picture in most streams) out of the decoder,
with at least two units decoded between two it leaves out. The pictures after it decode the same,
since none of them are predicted from it. Only when video still falls a second behind does it jump
to the next keyframe. `PLAYER_CATCH_UP=0` in `env.txt` turns the leaving out off. The VOD player
does the same, and on a seek it also leaves out such pictures from before where playing starts.

A VOD seek ahead to a time the player has already demuxed, with a keyframe queued at or before it,
keeps the source reading where it is and drops what's queued before that keyframe, with no new
request: `seek from 2.0 s to 12.0 s within what's queued: ...` in the log. `PLAYER_SEEK_QUEUED=0`
turns that off. A file's reading thread stays up across seeks: a seek stops the read it's waiting on
and the thread moves to the newest time, so a burst of seeks (a slider, a few skips) costs one move,
and a seek while the file is still opening leaves the open going. `PLAYER_SEEK_RETARGET=0` stops and
starts the thread for every seek instead. An HLS VOD (a playlist with ENDLIST) seeks past what's
queued the same way: the stream's thread stays up, the segment fetch it's waiting on stops, and it
goes on from the segment holding the new time with the playlists it already has and the init it
already fetched, logging `seek to 300.0 s: the stream goes on from segment 30 at 300.0 s with the
playlists it has` (plus `, a fetch stopped partway` when one did). A quality the page picks partway
goes on in that variant from where it plays, on the same thread, with only that variant's playlist
fetched: `seek to 410.0 s: the stream goes on in 480p from segment 41 at 410.0 s, its playlist
fetched`. An audio track picked partway does the same with the new rendition's playlist. After the
last segment the thread waits for a seek, so a seek or play() after the end goes on from the
playlist it kept too. `HLS_SEEK_RESTART=1` (or `PLAYER_SEEK_STREAM=0`) restarts the stream's thread
for all of these instead. A live or still-growing playlist always restarts. Each seek the page asks
for logs how long it took to play again: `seek to 12.0 s landed after 840 ms, from what's queued`,
`the file moved on its thread`, `the stream moved on its thread` or `restarted`, with `the last of 4`
when more seeks came before it landed.

`PLAYER_FAKE_VIDEO=1` in `env.txt` sends H.264 to a fake software decoder instead of the console's
decoder. It draws a moving gray ramp with colored bands for each unit's time, puts pictures out in
time order, and runs them through the software picture path: a pool of 10 pictures sized from the
stream, each picture copied into the slot its unit came with. It's off (0) by default, and leaving it
out or setting it to 0 keeps the hardware decoder. While it plays the player log has a line every
5 s starting `software video fake:` with the decode time per picture type, the pictures left out and
the copy time, the 10 s player line ends with how many B pictures were left out, and paint runs on
core 0 only. Software pictures aren't drawn yet, the screen only draws the hardware decoder's NV12.

An H.264 `.ts` file plays in an app whose set has the transport stream demuxer (`vod`, `tier2` or
`full`). `canPlayType` says yes to `video/mp2t` with an `avc1` codec in the sets that have MPEG-2
too (`tier2`, `full`); in `vod` it still says no, and LitefinU's own profile offers TS instead. MP2
or MP3 sound in a TS file plays through `mp3float`. A track the file has that doesn't play, like
Opus or DTS, gets a `demux: stream N: <codec> isn't played` line. The build has no H.264 parser, so `FfmpegDemuxer` takes each PES packet as one picture in
Annex B, a keyframe is one with an IDR slice whatever the container flags, the first SPS and PPS
stand in for the avcC, and the picture size comes from the SPS. avformat looks at one second of
the file for its streams, not its 5 MB limit.

MPEG-2 video plays through the same software picture path with FFmpeg's `mpeg2video`, in an app
whose FFmpeg set has it (`tier2` or `full`; Biscotti Web is on `tier2`). A `.mpg`, `.vob` or `.ts`
file opens through avformat's program stream and transport stream demuxers, and a TS segment in HLS
goes through `TsDemuxer`, which reads stream type 0x02 and takes one picture to a PES packet.
`Mpeg2` reads the sequence header's size and each picture header's type, so a B picture is a unit
nothing refers to and the catch-up leaves it out before the decoder sees it, the same as H.264's
`nal_ref_idc` 0, and an I picture is a keyframe. The decoder gives YUV 4:2:0 only, with the
picture's `interlaced_frame` and top field first flags carried to the slot for the shader's bob;
4:2:2 is refused. MP2 sound plays through `mp3float`, which every set with MP3 has. When the log
says `decoding WxH MPEG-2 in software with MPEG-2` the software path has it, and the lines starting
`software video MPEG-2:` carry the decode time per picture type every 5 s. An app without the
decoder logs `no decoder for MPEG-2 video` and fails the load, and the answers say no.
`PLAYER_MPEG2=0` in `env.txt` does the same in an app that has it. It's on by default.

Opus, FLAC and Vorbis files, in Ogg, as raw FLAC and in MP4, play in an app whose FFmpeg set has them
(Biscotti Web) when `PLAYER_AUDIO_FORMATS=1` is in `env.txt`. It's off by default. The first
`supportsType` line in the log then says `opus yes, flac yes, vorbis yes`, a page's `canPlayType('audio/ogg;
codecs=opus')` answers `probably`, and an opened file logs `audio opus 48000 Hz 1 ch`, `audio flac ...` or
`audio vorbis ...` with a `decoder open` line from `Opus`, `FLAC` or `Vorbis`. Off, the same line says `no` for all
three and a file logs `isn't played` for its stream. An app whose set leaves them out says `no` whatever the
switch says.

`PLAYER_TRACE=1` in `env.txt` has the player log more. Each playlist and segment fetch gets a line
with its size, the first byte, the total and the rate, and on a new connection when it connected,
when TLS was done and the receive buffer the system gave the socket. A segment's line also says how
long it took to demux and how far ahead the player was then. Each stall gets a line when it starts,
saying whether the stream was at the live edge and how far ahead it waits for, and one when it's
over, with how far ahead it got. Every 10 s it adds the screen's
calls for a picture that came more than 50 ms apart, and the heap's free and used bytes (`heap:`
line). Every malloc, WebKit's too, costs more the more free chunks there are, and runs with
interrupts off on its core, since wut takes newlib's malloc lock as an uninterruptible spinlock.
The `heap:` line leads with the free chunk count only with `MEMORY_STATS_WALK=1`, since counting
them walks the heap.
When the app links with libwiiucompat's malloc timing, its `--wrap` flags, the report also gives
the calls in those 10 s, and for each of malloc, free, realloc, calloc and memalign the slowest,
the bytes it asked for, and how many took over 1 ms. The player's trace owns that window: nothing
else may read it. `PLAYER_THREAD_WATCH=1` adds `ThreadWatch`'s sampling,
a thread at priority 12 on core 0 that looks every 10 ms at how the stream, engine, screen, decode
and audio threads spend the time: running, ready and waiting for their core, waiting for a mutex
and whose, or waiting on anything else. A thread on the watch's own core can't be seen running,
since each look takes the core from it, so its running time shows up as ready: on core 2 that hid
decode, and on core 0 it hides the audio feed and the stream. `THREAD_CORE_THREAD_WATCH` moves it. Each of these lines starts with the seconds since the
player started, in brackets, and waits in a queue for a thread of the player's own at low priority
to write it. So the app's log, which webtest fsyncs line by line, never holds up a thread the trace
is watching.

`PLAYER_OPEN_STALL=<seconds>` sets how long a file can open with nothing coming in, 15 by default, 0
for no limit. `PLAYER_SPS_RESTART=0` stops a live stream's keyframe with an SPS of its own from setting
the decoder up again when the picture size is the same. It's on by default.

`PLAYER_CPU_METER=1`, with the trace on, adds a `cpu:` line to the 10 s report with each core's
busy percent over the interval, and one `cpu meter:` line with its calibration. It runs a thread
at priority 31, Cafe OS's lowest, on each core that only reads the time base, so it gets a core
only when nothing else wants it. Two close reads are idle time; a gap past its threshold is time
something else had the core, another thread of the app, an interrupt or the system. The threshold
is 16 of its loop's shortest steps, measured over its first 4096, and at least 1 us. It yields
every millisecond so another thread at priority 31 still gets its turn, which reads a little
busy. Off, there's no line and no thread. There's no per-thread figure: `OSThread`'s
`coreTimeConsumedNs` doesn't move for the app's threads on the console. webtest's link sends malloc, free, realloc, calloc and memalign through
libwiiucompat's timing wrappers whenever the libwiiucompat in the deps build has them, which gives
the trace the slowest allocations too; `-DMALLOC_TIMING=OFF` leaves them out. With the trace on, a
fetch's line also says how many bytes sat in the socket's receive buffer as each piece of the body
came in, the most and the average, from `ioctl(FIONREAD)`. Near the receive buffer means the player
reads too slowly, near 0 that the network is what holds it back.

`PLAYER_RECEIVE_BUFFER=<bytes>` changes the receive buffer the player's sockets ask for, the
live player's and the range reads of a file or a VOD alike, and 0 leaves them the system's 8 KB
with nothing set up. With the trace on, each new connection gets a line saying which socket options
took and which sizes the library refused.
A file's range reads start at 256 KB, then ask for 3 s of the file at its bitrate, 1 MB to 3 MB.
Playback of a file waits for `PLAYER_FILE_START_AHEAD` seconds read ahead (2 by default, 0.1 to 8)
before the first picture, and after each stall for that much again times the stalls so far, up to
8 s. The log says `file reads:` with the bitrate, the range size and both figures once the file
opens, then `stalled at` and `stall over after` around each stall.
`PLAYER_SOCKET_MEMORY=<bytes>` hands the socket library that much memory of the app's for the
player's sockets to receive into, 128 KB to 3 MB, with `somemopt`. It's off unless set, and pages
never use it. It goes over once, from a thread that waits inside `somemopt` until the library shuts
down, and the player's sockets then set `SO_RUSRBUF` and ask for 256 KB.
`PLAYER_SOCKET_POOL_FLAGS=big` has the library split that memory half big buffers, half small,
rather than 20 to 80. The system log says how many bytes of it the library uses before the handover,
once it has taken it and when its `somemopt` call comes back.
`PLAYER_STREAM_PRIORITY=<n>` gives the stream thread that priority, 18 otherwise, the same as
`THREAD_PRIORITY_STREAM` (see Threads).
`PLAYER_AUDIO_CORE=<0|1|2>` starts the audio feed thread on that core, 0 otherwise, the same as
`THREAD_CORE_AUDIO`, and the trace's start-up line says which. The engine thread runs on core 1, and AX's initialization on core 2 unless `AUDIO_AX_CORE` says otherwise. So
one session can try each of them without a rebuild.
`PLAYER_TEXTURE_WAIT=<s>` is how long the decode thread waits for a texture with every one full and
no call from the screen, 15 by default. Then it gives the decoder back, logs `the decode thread
waited ... s for a texture with no call from the screen`, and the load fails. 0 waits on. A page
left for the back/forward cache cancels its players' loads, so none keeps the decoder that way.
`PLAYER_EDGE_CUSHION=0` has a stall at the live edge play again with 1 s ahead, like any other.
Otherwise it waits for what a fresh start three segments back holds, about 6 s, or for as long as
that takes to play, whichever comes first, since at the edge segments come only as fast as they
play and 1 s ahead stalls again at the next late one. The trace's start-up line says which.
That's three segments even when the stream started two back, so after a stall the player sits at
the safer depth.
`PLAYER_LIVE_START=<n>` starts a live stream n segments back from the end of its playlist. Unset or
0, it's two when the last stream the app played had its segments come at twice the variant's
bandwidth or more, and three otherwise, so the first stream after a start is always three back.
Each live start logs `live: starts <n> segments back, <why>`.
`PLAYER_LIVE_RECONNECT=<seconds>` is how long a live stream keeps polling when neither its playlist
nor its master answers, or both answer with a server error, 60 by default. Polls go 2, 4, then 8 s
apart, and the page sees `player.reconnecting` true until one answers. The log says
`live: reconnecting, ...`, then `live: reconnected after <s> s`, or `live: gave up reconnecting
after <s> s` with the error the page gets. 0 ends the stream after three polls and the master. A live segment that gets no answer waits for the next reload and is tried once
more before it's skipped.

With "standin" in `player.txt` a stand-in that plays nothing (`webtest/standin.h`) takes its
place. It logs every call the page makes, without query strings, spends 1.5 s loading, then goes
ready, then playing once the page asks, and makes up a five-rung ladder like Twitch's. On the TV its
state shows as a flat color in the page's see-through box: gray loading or buffering, blue ready or
paused, green playing, amber playing an ad, red failed. "fail <status>" there brings the stand-in
too, with every load failing with that HTTP status. "ad <at> <seconds> [<ads>]" brings it with an ad
break in every live load: that many ads (1 when left out), each that long, from <at> seconds in, a
pre-roll at 0 and a mid-roll after, for checking a page's `player.ad` handling.

Aborts get logged the way jsctest logs them, to results.txt and `sd:/wiiu/webtest/stderr.txt`.
Every log line and abort backtrace also goes to OSReport, so it shows up in the system log, and so
does the watchdog's report when the main loop or the engine loop stops for three seconds. The
report takes the log's place on the GamePad while the log's thread still runs. The page's console
goes to results.txt for its first 20 lines and to the system log only after that, since each line
of results.txt costs the engine thread a write to the SD card.

At startup webtest stops a waiting script thread and a ready one the way the collector does and
logs what came back. 10 s in it hands three collections to the collector thread, which has to stop
the engine thread for each, and every 10 s it logs how many times threads have been stopped and the
longest core 1 had interrupts off for it. I got 6 stops from the three collections,
16 microseconds at most.

With `profile.txt` there, even empty, webtest profiles the engine thread from its start to the end
of frame 5, then writes `sd:/wiiu/webtest/profile.bin`. The sampler is a periodic alarm. Cafe OS
runs an alarm's callback on its alarm thread for that core, which outranks every app thread, and
hands it the context of whatever it interrupted. The engine thread only runs on core 1, so by then
it's switched out, running or not, with its registers in its own `OSContext`. Each sample gets its
PC, LR and return addresses, whether it was running, waiting or ready, what ran in its place and
the step it was on, so waits count as much as work. The file's lines are name=value: `interval` in
microseconds (500), `frames` (5), `seconds` (30, 60 at most) and `megabytes` for the samples (16).

    webtest/profile.py profile.bin build/webtest/webtest.elf --span frame:2 --tree

says what ran on the core during frame 2, how long the engine thread spent running and waiting,
which functions it was in and which were on its stack, and shows the calls as a tree. It needs the
ELF from the same build. Code outside webtest gets the names Cafe OS has for it, when the loader
lists its modules, which it does under Aroma.

webtest has more than 32 MiB of code, which is further than the `bl` in `__init` and `__fini` can
reach their constructor and destructor runners. The linker then puts a long-branch stub right where
the runner returns to, and the runner starts over each time it finishes: the static constructors
run until the heap is gone. `crt-order.ld` keeps both runners at the start of the code, and
`check-crt-calls.py` deletes the ELF when either call goes through a stub again.

The same distance breaks libgcc's register save helpers. A prologue GCC builds for size copies CR
into r12, calls `_savegpr_N` or `_savefpr_N` and stores r12 afterwards, and the long-branch stub in
front of a far helper loads its own target into r12. Every such function then returns with cr2-cr4
set from the helper's address, so a condition its caller held there comes back wrong: WebCore read
through a null pointer in `RenderBlockFlow::layoutBlockChild` on the first layout with content.
`crt-order.ld` also puts the helpers straight after WebCore, in the middle of the code where every
caller reaches them directly, and `check-savres-calls.py` deletes the ELF if a stub ever leads to
one.
