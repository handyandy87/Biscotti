# Building and ICU data

## Building

devkitPPC, wut and devkitPro's ppc-zlib, plus cmake, ninja, meson, pkg-config, perl, python3 and
ruby on the Mac, and ccache if you have it.

    make fetch      # webkitty, ICU and the libraries into src/, port applied
    make native     # build/jsc-native/bin/jsc, CLoop on the Mac, for comparison
    make deps       # the libraries, cross-built into build/deps-wiiu
    make jsctest    # ICU and JavaScriptCore for the console, then build/jsctest/jsctest.wuhb
    make webtest    # WebCore and WebKitLegacy too, then build/webtest/webtest.wuhb

`JSC_LLINT_ASM=1` on any of the console targets builds JavaScriptCore with the asm LLInt in place
of CLoop, from the PowerPC offlineasm backend, with no JIT. That engine goes in build/jsc-wiiu-llint
and the apps in build/jsctest-llint and build/webtest-llint, so the CLoop builds next to them stay as
they are. CLoop and the asm LLInt can't be in one engine, since JavaScriptCore picks one when it's
compiled. The asm LLInt is also under every `JSC_JIT=1` and `JSC_DFG=1` build, the apps' default, and
`WEBKIT_JIT=0` in env.txt runs it there alone. The engine logs which interpreter and JITs run once at
start, in log.txt and the system log, as "js tiers: llint asm, baseline jit on, dfg jit on, regexp jit
on" (`cloop` for the interpreter in a CLoop build, `not built` for a JIT a build doesn't have).

    make jsctest JSC_LLINT_ASM=1

WebCore is most of the build. GCC takes up to a gigabyte for each of its unified sources, so
the build runs one job per performance core and keeps only line tables for debug info, which is
enough for addr2line. WebCore and WebKitLegacy are built with -Os, since all of an app's code
has to fit the loader's 64 MiB code area. Everything is built with -mstrict-align: WTF,
JavaScriptCore, WebCore, WebKitLegacy, ICU and the libraries. Espresso can't load or store a float
or double at an address that isn't a multiple of its size, Cafe OS stops the app when one tries,
and GCC otherwise turns a memcpy of a float out of a byte buffer into exactly that. Starshot's
first layout died that way, reading an SVG path.

Every compile for the console assembles through `espresso/as`, which GCC finds ahead of its own
through -B. Espresso's cores only keep lwarx/stwcx. atomic between them when the reserved block is
flushed with dcbst right before the stwcx., and GCC never puts one there, so the script adds
`dcbst rA,rB` in front of every `stwcx. rS,rA,rB`, inline assembly's included, before devkitPPC's
assembler runs. GCC has sized its conditional branches by then, and in JavaScriptCore's biggest
functions those four bytes a stwcx. put some out of their 32 KiB reach. A file the assembler turns
down for that goes again with each stwcx. swapped for a b of the same size to a stub past the end
of its section's code, which does the dcbst and the stwcx. and branches back, so nothing GCC laid
out moves. Each app's link writes a map with -Map and runs `check-stwcx.py` on the ELF and the
map, which deletes the ELF when a stwcx. anywhere in it has no dcbst on the same address right
before it. devkitPPC's libstdc++ and libsupc++ come compiled already, so a site the map places in
a member of one of those two archives gets counted and let through. The same function linked from
any other object fails, weak ones like `std::_Sp_counted_base<2>::_M_release()` included.
`--write-allowlist FILE` writes what got let through, per archive member and function with its
site count, and `--allowlist FILE` fails on a member or function the file doesn't have or on a
count that grew, so an archive copy winning the link over the engine's fixed one shows up there.
`--let-through-object NAME` counts and lets through the sites from an object called NAME, which
only atomictest uses, for its races and its soak's plain arm.
`test-check-stwcx.py` tests the map parsing and the decisions on a hand-built ELF and map, with
no toolchain. ccache hashes `espresso/as` along with every compile, so changing it compiles
everything again.

Each app's link also runs `check-codearea.py`, which prints the loader's code area in use out of
64 MiB: the text, rounded the way elf2rpl rounds it, plus the relocation sections as elf2rpl writes
them, each R_PPC_REL32 split in two and each section deflated. That's the buffer the loader
allocates. It warns past 58 MiB and deletes the ELF past 62 MiB. An app with a budget in its
CMakeLists gets a second line, `budget: X MiB, Y left`, and the ELF goes past that too. Given an
RPX, it reads the same numbers out of the file and only measures. `check-codearea-test.py` covers
its arithmetic.

`app-types.txt` holds a ceiling per app type and flavor (base, baseline JIT, DFG): `native` 12 MiB,
`web` 51.2, 52.2 and 56.0, `engine` 52.0, 53.2 and 56.8. An app sets `CODEAREA_TYPE` next to its
budgets, `ffmpeg_set` passes the type to `check-codearea.py --type`, and the check prints
`type: web (dfg), ceiling 56 MiB` ahead of the budget line. A budget past its type's ceiling fails
the link, and DEPS_TRIM=0 and JSC_COLD_OS=OFF add to the ceiling what they add to the budget.
`check-codearea-test.py` also reads every CMakeLists in the tree: a budget with no type, or one
past its ceiling, fails it.

A `native` app also runs `check-no-webkit.py`, which reads the ELF's symbol table and deletes the
ELF when a WebCore, WebKit, WebKitLegacy, JSC or WTF symbol is defined in it. One stray reference
from native code to the engine pulls an object in, and the chain behind it. It prints `no WebKit: 0
symbols in WebCore, WebKitLegacy, WebKit, JSC, WTF`. `check-no-webkit-test.py` covers the name
matching and, when the stage folder has ELFs, checks native ones come out clean and webtest's is
caught.

Before those checks, the link runs `drop-branch-relocs.py`, which takes out every R_PPC_REL24 whose
symbol sits in the same section as the branch, and prints `branch relocations: dropped N of M in
.rela.text`. Both ends of such a branch move together, so the loader would only write back the
displacement the linker already wrote. In Biscotti Web that's about 4.3 MiB of the code area.
`drop-branch-relocs-test.py` checks that the loader's rules place the same text with them or
without them.

Nothing for the console is built with unwind tables: no C++ exception is caught anywhere in the
console code, WebKit is built with -fno-exceptions, and the abort handler walks the stack by its
back chain. They'd cost about 2 MiB of code area and 8 MiB of data in Biscotti Web. ICU and harfbuzz build
without exceptions for the same reason, since GCC keeps `.eh_frame` for C++ built with them whatever
the unwind flags say. A make with `UNWIND_TABLES` off checks ICU's `libicuuc.a` and the deps'
`libcrypto.a` with `deps/eh-frame-bytes.sh`, and when either still has `.eh_frame`, from a checkout
built before this, it prints `unwind tables: ICU or the deps still have them, building those again`
and does.

The deps leave out what the engine never calls. `deps/openssl-cuts.txt` takes CMS, TS, CMP, SRP,
DTLS, SRTP, DSA, DH, binary curves, ML-DSA, SLH-DSA, the legacy provider and the ciphers and hashes
nothing offers out of OpenSSL, and `deps/sqlite-cuts.txt` takes UTF-16, JSON, tracing, the progress
callback, shared cache and the deprecated calls out of SQLite. Together that's about 0.6 MiB of
text. OCSP, CT, zlib certificate compression, 3DES, ChaCha20 and ML-KEM stay, since the shaped
hello offers them. `make openssl-trim-test` builds OpenSSL for the Mac with and without the cuts
and checks the shaped hellos are the same and still finish a verified handshake (see
tests-browser.md). `make sqlite-trim-test` runs every SQLite call the engine makes against the cut
build, then the cookie jar and web storage tests on it.

JSC's inspector, tools, debugger, profiler and disassembler directories and its bytecode dumper
build at -Os, about 0.33 MiB less text. They only run for the console API, error stacks and
debugging. API/ stays at -O2, since the GamePad binding calls into it on every input.

| App | Code area budget, JSC_DFG=1 | without the DFG | JSC_JIT=0 |
| --- | --- | --- | --- |
| Biscotti Web | 56.8 | 53.2 | 52.0 |
| Connect | 56.0 | 51.4 | 51.2 |
| LitefinU, RedditU | 55.5 | 52.2 | 51.2 |
| Twitch | 55.4 | 52.2 | 51.2 |
| webtest | 55.8 | 51.8 | 51.2 |
| browsertest | | | 50.8 |
| texmaptest | | | 50.6 |

A budget gets 0.6 MiB back with `DEPS_TRIM=0` and 0.4 with `JSC_COLD_OS=OFF`, read at an app's
first configure.

Every app also links `espresso/launchtime.c`, which wraps `__init_wut` and `__eabi` and prints one
line before main's body runs:

    launch: entry 81234 ms after boot, wut init 12 ms, static constructors 340 ms

The loader's own inflate and relocation come before the entry, and nothing tells the app how long
they took.

| Switch | Default | What it does |
| --- | --- | --- |
| `UNWIND_TABLES=1` | 0 | Builds the engine, ICU, the libraries and the app with unwind tables. Set it for `make`; the apps read it at their first configure. Changing it rebuilds ICU and the libraries. |
| `BRANCH_RELOCS=1` | 0 | Keeps the same-section branch relocations. No per-app budget applies then. Read at an app's first configure. |
| `DEPS_TRIM=0` | 1 | Builds OpenSSL and SQLite without the cuts in `deps/openssl-cuts.txt` and `deps/sqlite-cuts.txt`. Changing it rebuilds the deps. |
| `JSC_COLD_OS=OFF` | ON | Builds JSC's cold directories at -O2 like the rest. |
| `ICU_DATA_LEAN=OFF` | ON | Connect and RedditU pack the full ICU data. A CMake option of those two apps. |
| `LAUNCH_TIMES=0` | 1 | Leaves `launchtime.c` and its wrappers out. Read at an app's first configure. |
| `BISCOTTI_OLV_IMPORT=OFF` | ON | Builds an app that calls `biscotti_olv_import` without nn_olv.rpl as a launch import, so its Miiverse posts keep Nintendo's host. A CMake option of TwitchU, RedditU, Spotify ConnectU and LitefinU. |

After `elf2rpl`, each app's build runs `slim-rpx.py` (`slim-rpx.cmake`'s `slim_rpx`), which zeroes the
symbol names in the RPX's `.strtab`. The section keeps its size, since `.symtab` points into it by offset,
but it compresses from 5 MB to about 60 KB, so the loader reads that much less from the SD card. A name
stays when its symbol isn't in `.text`, `.rodata`, `.data`, `.bss` or `.eh_frame`: imports, exports and
the special symbols. The sections after it move down in the file, and `.strtab`'s CRC is redone. The file
`elf2rpl` wrote is kept as `<app>.full.rpx` next to the slimmed one, and the wuhb packs the slimmed one.
Crash addresses come from the ELF, not the RPX. `-DSLIM_RPX=OFF` skips the step. `slim-rpx-test.py`
covers it on small hand-built RPX files.

`make wiiu WEBKIT_COLD_OS=1` builds the WebCore code in `cold-dirs.txt` with `-Os` instead of `-O2`, to take
the size of the loader's read and of the code area down. The make puts `cold-os.sh` in front of the engine's
compiles (not ICU's or the deps'), and it adds `-Os` last to a compile whose file, or every file in a unified
source, is under one of the listed folders. JavaScriptCore and the rest of WebCore keep `-O2`. The default
is off. `COLD_OS_LOG=/path` writes a `cold` or `hot` line per WebCore compile, to see what the list caught.
Switching it rebuilds the engine, and ccache keeps the files that didn't change. `cold-os-test.sh` runs the
script against fake compiles. To compare: build both ways, then read each app's `check-codearea.py` line and
the RPX size, and time the same page load and the first frames on the console with each. Adding a folder to
the list needs a profile that shows nothing in it running in a page load.

Each app's link also runs `check-malloc-lock.py`. Every malloc and free takes wut's `sMallocSpinLock`, so
it has to keep its 32-byte granule to itself. The check lists the symbols in that granule and fails the
link on any besides `sHeapHandle`, `sHeapBase` and `sHeapMaxSize`, which are only written at init and
exit. `sSyncSpinLock`, wut's other spin lock, is not allowed. `crt-order.ld`, which `espresso/espresso.cmake`
passes to every app's link, puts the lock's `.bss.sMallocSpinLock` section at the start of a granule and
pads the rest, so nothing lands next to it whatever the app's objects or wut's layout. The check also fails
a link where the lock doesn't start a granule. `check-malloc-lock-test.py` covers it.

With ccache on PATH, every compile goes through it: the engine, the test apps, ICU and the
libraries. Paths inside the checkout get hashed relative to it and the build folder stays out of
the hash, so a new checkout's first build takes whatever another checkout already compiled from
the same sources with the same flags. FFmpeg writes its configure line, install prefix and all,
into a header all of its files include, so it compiles in full in every checkout. `make CCACHE=`
builds without it. The Makefile sets `WK_USE_CCACHE=NO` too: WebKit's CMake otherwise puts a bare
ccache in front of its own compiles, and those settings never reach them.
Line tables in an object that came out of the cache name the folders of the checkout that
compiled it first. Turning ccache on or off in a checkout that has a build already compiles
everything once more, since every compile command changes. ccache keeps up to 5 GB by default,
a few builds of everything.

`deps/build.sh` builds cairo, pixman, fontconfig, freetype, harfbuzz with its ICU part, libpng,
libjpeg-turbo, libwebp, libxml2, sqlite, OpenSSL, libpsl, nghttp2, curl and FFmpeg with the decoders, demuxers and
parsers of the full set in `deps/ffmpeg-sets.txt`, the h264_mp4toannexb and aac_adtstoasc bitstream filters and
swresample, no protocols and no GPL parts, all static, with the flags devkitPro's own Wii U libraries use. `deps/build.sh curl` rebuilds just one. First it builds
`libwiiucompat`, which fills in what wut leaves out for all of them and the engine: the 8-byte
atomics GCC calls into libatomic for, the pthread key hooks, `posix_memalign`, the syscall behind
`getentropy` that OpenSSL seeds from, and a few more.

FFmpeg keeps every decoder, demuxer and parser its registration lists point at, so a codec an app
never uses still costs it code area. `deps/ffmpeg-sets.txt` names the sets: `web` (AAC and MP3),
`today` (web plus AC-3 and E-AC-3), `tier2` (today plus MPEG-2 video, the program and transport stream
demuxers, and Opus, FLAC and Vorbis with the Ogg and FLAC demuxers), `vod` (today plus the transport stream and Matroska demuxers, for a media server's direct play of `.ts` and `.mkv` files;
LitefinU's), `connect` (Ogg Vorbis only, audioprobe's) and `full`, which has all of them and is the one the build enables. Per
set, `build_ffmpeg` compiles FFmpeg's `allcodecs.o`, `parsers.o` and `allformats.o` again with
only that set in their lists, into `build/deps-wiiu/lib/ffmpeg-sets/<set>/`. An app that links
those three objects ahead of the libraries registers only its set. One that doesn't registers
the full set. The Mac's FFmpeg takes the full set from the same file, so `media-test` covers every
codec an app could link. Connect and RedditU link `web`, since Connect decodes Vorbis itself and Reddit sends H.264 and AAC. Opus, FLAC and Vorbis in `tier2` (Biscotti Web's) and `full` cost about 170 KB of code area together, and the Matroska demuxer is 49 KB more, in `vod` and `full` for a media server's `.mkv` files. `check-notice-sets.py` checks that each app's NOTICE names the decoders and demuxers of the set its CMakeLists links. `check-ffmpeg-license.py` fails on `--enable-gpl`, `--enable-version3`, `--enable-nonfree` and any `--enable-lib*`, in `build_ffmpeg`'s configure call, in the flags `deps/ffmpeg-sets.sh` prints and, when `build_ffmpeg` runs, in the configured tree's `config.h` (a `CONFIG_GPL`, `CONFIG_VERSION3`, `CONFIG_NONFREE` or `CONFIG_LIB*` set to 1). Its test is `check-ffmpeg-license-test.py`; CI runs both.

Cafe OS gives an app no entropy source, so libwiiucompat's `getentropy` times short runs of
scattered memory writes against the time base and folds 64 of those timings into every byte, and
both OpenSSL and `RandomDevice` take their randomness from it. NIST's SP 800-90B
assessment of entropytest's samples gave at least 0.53 bits a timing on every core, about 34 bits
for each byte handed out, 4.2 times the 8 OpenSSL counts on. `getentropy`
checks the timings as it goes, and fails with EIO rather than hand out bytes once they stop
varying, with a `getentropy: gave up` line in the system log the first time. OpenSSL only refers to
`getentropy` weakly, which pulls nothing out of an archive, so every app that links libcrypto links
with `-Wl,--require-defined=getentropy`; without it OpenSSL never gets seeded and curl fails every
HTTPS request with "Insufficient randomness". `make entropy-test` runs the checks on the Mac, fed
durations drawn from what entropytest measured.

The console's clock keeps local time, and wut's `gettimeofday` and `clock_gettime(CLOCK_REALTIME)`
hand it out as UTC. libwiiucompat's `clock.c` replaces both and takes the console's offset off, so
`time()`, `WallTime`, OpenSSL's certificate dates, curl's cookies and WebKit's cache all get UTC.
The offset is `WEBKIT_UTC_OFFSET_MIN` from env.txt when it's set, minutes from UTC (`-300` for
UTC-5), or else the one for nn::act's time zone, or else the offset nn::act keeps for the account,
or else none. act's offset is one number all year, from the time zone list the account was set up
with: `-360` for US Central in July too, while the console's clock shows daylight saving time. So
when act's time zone id (`America/Chicago`) has a daylight saving rule in `clockzones.c` and act's
offset is one of its two, the rule picks the one in effect at the console's clock when the offset's
decided. `clockzones.py` writes `clockzones.c` from a zoneinfo folder, the Mac's by default.

Responses over verified HTTPS connections then check the clock against their `Date:`. The first one
more than a minute ahead of the clock and less than 14 hours moves it up by the difference. Any
other move, back or up, needs two hosts whose `Date:` agree within 5 s on a difference that's whole
hours, 14 at most, and a minute since the last move, since that's what a wrong offset looks like
and one host can't move it alone. If that first move wasn't whole hours, two hosts can take it back
by any difference. The moves never add up to more than 14 hours either way. Once a `Date:` agrees with the clock the rest go unchecked, and
with `WEBKIT_UTC_OFFSET_MIN` set the `Date:` only gets logged. The system log has a `clock: UTC
offset <n> min from <source>` line when the offset's decided and `clock: Date from <host> ...` lines
for the checks. `Biscotti::initialize` gives JavaScript the same offset as its time
zone, `GMT-05:00` for `-300`, so `Date`'s local times show the console's clock. A move by whole
hours means the offset was wrong, so JavaScript's zone moves with it, less those hours, with a
`clock: JavaScript time zone now <zone>` line, and pages see it on their next call into JavaScript.
`malloc.c` keeps
`clock.c` in every app's link, ahead of libwut. `make clock-test` covers the arithmetic on the Mac.

dlmalloc's setup calls `time()` inside the process's first `malloc`, so reading the clock never
locks or allocates. A newlib lock would: wut allocates each one's mutex the first time it's taken.
The offset's one word, and readers only load it. The first read after malloc is set up, with
interrupts on, decides the offset, which runs `getenv` and nn::act, both of which can allocate or
block. wut's malloc lock keeps interrupts off while it's held. Any other read before that, one
from inside the decision and one on another thread while it runs get the clock with no offset yet,
and never wait. `wiiu_clock_start` and the `Date:` check wait for a decision in progress, then
make theirs.

libwiiucompat is also every app's malloc: dlmalloc 2.8.6, by Doug Lea and public domain (CC0),
which `fetch.sh` gets, in place of newlib's, over the heap wut hands sbrk. wut points coreinit's
default heap at the same malloc. newlib's walks a list of free chunks to find one that fits, and on
the console a malloc and free of up to 1 KiB went from 0.55 us on a fresh heap to 5.7 us with 10,000
holes and 85 us with 60,000. dlmalloc keeps the bigger free chunks in trees by size and stayed
under 0.9 us with 60,000. The lock is still wut's, which keeps interrupts off on the calling core
while any other core that calls in spins, so code that allocates with interrupts off keeps working.
dlmalloc keeps what it does under it short, and copies for realloc with the lock released.

A slow malloc, free or realloc holds up every core that allocates meanwhile, not just its own
thread. An app linked with `-Wl,--wrap=malloc,--wrap=free,--wrap=realloc,--wrap=calloc,--wrap=memalign`
gets every one of those calls timed by libwiiucompat, WebKit's and wut's default heap's included,
and `wiiu_malloc_window` in `wiiucompat.h` hands back the slowest of each kind, what it asked for
and how many took over a millisecond since the last time it was asked.

wut's file device won't seek past a file's end, which POSIX allows, and SQLite does it on every new
database when it reads the change counter at offset 24 of the still empty file. So libwiiucompat
goes in front of the device: a seek past the end leaves the file at its end and keeps the position
it was given, a read from there gets nothing, and a write fills the gap with zeros first.
`ftruncate` grows a file the same way. An app gets this by calling `lseek` at all, which links it
in. `WEBKIT_INDEXEDDB_EXTEND=0` in env.txt turns it off, and every new SQLite database fails with
it. The first seek past an end logs `files: a seek past a file's end parks it there, a write fills
the gap with zeros`, or `files: a seek past a file's end fails, WEBKIT_INDEXEDDB_EXTEND=0`.
`make files-test` checks it over a fake of wut's device with SQLite on it.

FreeType gets `deps/freetype/ftsystem.c` in place of its stdio layer. FreeType seeks and reads a
font file a few bytes at a time for every glyph it loads, which on the SD card is a round trip to
IOSU each time, so this one reads a font into memory whole, once, and takes fonts that are in
memory already, the console's own among them, without reading anything.

The engine's start writes each of the console's four system fonts to the app's `fonts` folder, because
fontconfig lists that folder and cairo won't use a face whose file isn't there. FreeType reads the real
bytes from memory, so the file is only a stub, 17 bytes. The full copies are 25 MB per app and about 2 s
of the first start. A full copy that's already there is rewritten as a stub, which gives the SD card its space back.
`WEBKIT_FONT_STUBS=0` in `env.txt` writes the full copies again. The startup line says `stub written`,
`already there` or `NNNN KiB written` for each font.

curl is built without `HAVE_FCNTL`. With it, curl sets close-on-exec on every socket it opens
and gives up on the connection when that fails, and wut's `fcntl` fails it for every socket.
Nothing on the console can exec, and curl makes sockets non-blocking with its own separate check.

After changing anything in `src/webkitty`, `make port` saves it back into `port/` and
`webkitty.patch`. A new file there goes to `port/`, an edit to one of webkitty's goes to the patch.

`make lay` goes the other way, for a checkout that already has `src/` and is now on another
branch. It lays that branch's `port/` and `webkitty.patch` over `src/webkitty` the way `fetch.sh`
does, but writes only the files whose content changes and deletes port files the branch doesn't
have, so the next build compiles what changed rather than everything. `./lay-port.sh -n` says
what it would write. Before it writes anything, `src/` as it was goes to `refs/lay-port/before` in
src/webkitty's repo, and `git -C src/webkitty restore -s refs/lay-port/before -- <path>` brings a
file back from there. It won't lay over edits in `src/` that the last lay didn't write unless it's
run with `-f`. It also says when `deps/`, `icu/` or `fetch.sh` changed since the last lay, since
make only runs their build scripts when a library is missing, and when `build/jsc-wiiu` has an
option cached at a value that isn't the port's default.

`make webtest WEBKIT_GRANULE_PAD=ON` (any app, or `make wiiu`) builds with the lock words that
threads on other cores share kept off each other's 32-byte reservation granules. Espresso reserves
32 bytes for `lwarx`, and a store from another core anywhere in them makes the `stwcx.` fail and
retry. It's OFF by default, and OFF builds what the source says with no padding at all. ON pads
RunLoop's two locks to 64-byte blocks of their own, CurlRequestScheduler's two locks and its task
queue, CurlStreamScheduler's lock and queue and CurlRequest's status lock to 32, puts 32 bytes
ahead of each ParkingLot bucket's lock, and patches Cairo's `freed_pool_t` to 64-byte alignment and
128 bytes. RunLoop, CurlRequestScheduler and CurlRequest get a class `operator new` that asks
`posix_memalign` for the class's alignment, since WebKit's fast allocation takes memory from malloc
8-byte aligned whatever the class asks for. Changing the value recompiles the engine, since it's in
`cmakeconfig.h`, and rebuilds Cairo. `make granule-alloc-test` checks the layouts and the allocation
on the Mac, both ways.

A checkout that built the engine while it was in `twitchtv/engine` keeps its `src/` and `build/`
there after it takes a branch with `webkit/`, since git leaves ignored files where they are. From
the checkout's top:

    mv twitchtv/engine/src twitchtv/engine/build webkit/
    rmdir twitchtv/engine
    (cd webkit/build && rm -rf jsc-wiiu jsc-native webtest browsertest browsertest-test jsctest \
        entropytest sockettest playertest vodtest screentest texmaptest atomictest media-test)
    rm -rf twitchtv/build biscottiweb/build
    old=$PWD/twitchtv/engine new=$PWD/webkit
    grep -rlI "$old" webkit/build | xargs sed -i '' "s|$old|$new|g"
    make -C webkit lay

`rmdir` stops if anything untracked is left in `twitchtv/engine`, a `__pycache__` say. CMake won't
run in a build folder that moved, and the apps' own build folders keep the old `ENGINE_DIR` in
their cache, so those go. The libraries in `build/` stay, and the last line points
their pkg-config, libtool and fontconfig files and ICU's host build at the new folder. That first
lay lists every file in `deps/`, `icu/` and `fetch.sh` as changed, since the last lay's commit had
them under `twitchtv/engine`. The move itself changed none of them. After that, make builds no
library again, and the engine and each app compile in full, since every compile command names the
new folder. With ccache on nearly all of it comes out of the cache, as paths are hashed relative
to the checkout.

## ICU data

ICU's data is one file, `icudt70b.dat`, that every app loads from its resource folder at start and keeps
in memory. `icu/filter.json` cuts it from 28,775 KiB to 5,884 KiB (6,026,000 bytes). `fetch.sh` gets
ICU's data sources next to its code, `icu/build.sh host` builds the data from them through the filter, and
`icu/build.sh wiiu` packs that build's archive as the big-endian file. A tree that fetched ICU before the data sources went in needs `make fetch` again. Changing the filter means
`rm -rf build/icu-host build/icu-host-install build/icu-wiiu build/icu-wiiu-install`, then `make icu-wiiu`,
since make only checks `libicuuc.a`. The apps take the new file the next time they build, and the startup
log line reads `ICU data: 5884 KiB, U_ZERO_ERROR, read on a thread in 340 ms, waited 12`.

`icu/build.sh wiiu` also writes `icudt70b-lean.dat` next to it, without the trees in `icu/lean.txt`:
currency, language, region and unit display names and spelled-out numbers. That's 4,536 KiB. Connect
and RedditU pack it, since their pages use no `Intl`, and their line reads `ICU data: 4536 KiB`.
Their `ICU_DATA_LEAN=OFF` packs the full one. `make icu-api-test` runs against both.

The read runs on a thread that starts at the top of the engine's start, while the fonts, fontconfig, the
network and the audio start, and the engine joins it before the clock step and WebKit, the first
steps that can use ICU. The step's time in the `launch:` line is only the wait. `WEBKIT_ICU_PRELOAD=0` in
`env.txt` reads it in line as before, and the line then ends `read in line`.

What's in: every Unicode property, every break rule, Thai word and line breaks, NFC and NFKC, UTS 46 for
URLs, plural rules, time zone rules and likely subtags for every language, and every encoding WebKit
decodes except EUC-TW. Full locale data (dates, numbers, currencies, units, zone names, sorting, display
names, relative time, lists, spelled-out numbers) for the Wii U's 11 system languages: English, Japanese,
French, German, Italian, Spanish, Chinese (simplified and traditional), Korean, Dutch, Portuguese and Russian,
with their regions.

What's out:

- Locale data for every other language. `Intl` in Polish, Swedish, Thai and the rest formats the way en-US
  does, and sorting uses the root order (Swedish ö sorts with o, not after z). Plural rules stay right.
- The CJK word dictionary. Double-click selection, word-by-word caret movement and `Intl.Segmenter` word
  mode treat a run of kanji, kana or hanzi as one word. Line wrapping of CJK text doesn't use it.
- The Lao, Khmer and Burmese dictionaries, so those only wrap at spaces. Thai stays.
- EUC-TW, which no other browser decodes. Such a page comes up empty.
- The zhuyin, unihan, big5han and gb2312han collations (Chinese falls back to pinyin) and Korean searchjl.
- Transliteration, character names, spoof checks, stringprep and NFKC_Casefold. Nothing calls them.

To add a language, put its code in `localeFilter.includelist` in `icu/filter.json`. It costs 70 KB on average
and more for the big ones. To bring back the CJK word dictionary, add `"cjdict"` to the
`brkitr_dictionaries` list and delete the three `-/dictionaries/Hani`, `Hira` and `Kana` rules from
`brkitr_tree`. That file is 8,029,648 bytes, about 2 MB more. Each start reads the file off the SD card at
about 17.6 KiB per millisecond, so every 1,000 KiB costs about 57 ms of startup and 1,000 KiB of heap.

`make icu-api-test` runs `icu/apitest.cpp` against the host build's data. It runs the ICU calls WebKit and
JavaScriptCore make and marks each check kept or dropped: 120 kept checks pass and 27 dropped ones fail as
expected. It needs the host ICU, so CI doesn't run it. Run it after any change to the filter, and add a check
for anything a change to the engine starts calling.

`make icu-zone-test` runs `icu/zonetest.cpp` against the same data: the zone lookup WEBKIT_IANA_TIME_ZONE uses,
the offsets of a zone without daylight saving, a northern and a southern one and their change days, then the
zones where ICU's tzdata and `clockzones.c`'s give 2026 different offsets. `ICU_HOST=<install>` points it at
another host build. `make zones-jsc-test` runs `icu/zones.js`, the same matrix through Date and Intl, on
`build/jsc-native`, or on another jsc given as `ZONES_JSC`.
