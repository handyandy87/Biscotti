# The engine the TwitchU app and Biscotti Web build on: WTF, JavaScriptCore on CLoop, WebCore and
# WebKitLegacy from webkitty.
#
#   make fetch     webkitty, ICU and the deps at their pinned versions into src/, port laid over
#   make native    the Mac baseline, build/jsc-native/bin/jsc
#   make deps      the libraries WebCore needs, cross-built into build/deps-wiiu
#   make wiiu      ICU, the deps, WTF and JavaScriptCore for the console, in build/
#   make webcore   WebCore on top of that
#   make webtest   WebKitLegacy too, then build/webtest/webtest.wuhb, the page test app
#   make browsertest   the same, then build/browsertest/browsertest.wuhb, the browsing API's checks
#   make jsctest   build/jsctest/jsctest.wuhb, the timing app
#   make candidate   the DFG flavor of webcore and jsctest, what a release candidate builds
#   make entropytest   build/entropytest/entropytest.wuhb, raw samples of what getentropy times
#   make entropytest-v2   build/entropytest-v2/entropytest-v2.wuhb, getentropy and RAND_bytes per core, quiet and loaded
#   make clocktest   build/clocktest/clocktest.wuhb, the console's time sources and libwiiucompat's UTC
#   make clockmalloc   build/clockmalloc/clockmalloc.wuhb, the wall clock read inside malloc's first call and from two cores
#   make clockdst   build/clockdst/clockdst.wuhb, the console's time zone and daylight saving sources
#   make sockettest   build/sockettest/sockettest.wuhb, receive buffers and download rates
#   make fstest   build/fstest/fstest.wuhb, SD card file calls timed against a folder's entry count
#   make fstest-table-test   fstest's results-table.py on a sample results.txt, on the Mac
#   make kpadtest   build/kpadtest/kpadtest.wuhb, what KPAD and WPAD give for Wii Remotes, extensions, the IR pointer and pairing
#   make audioprobe   build/audioprobe/audioprobe.wuhb, Ogg Vorbis decode on core 2 into AudioOutput, core loads, underruns and what HOME does
#   make audioprobe-test   audioprobe's ring, rebuffer rule and counter on the Mac
#   make posixprobe   build/posixprobe/posixprobe.wuhb, one log line per POSIX row of docs/sdk/posix.md
#   make posixprobe-test   posixprobe's rows against the Mac's libc, compared with posixprobe/expected/mac.txt, Mac only
#   make wiimotetest   build/wiimotetest/wiimotetest.wuhb, WiimoteInput run as an app would, events and state logged and drawn
#   make wiimote-input-test   WiimoteReader against a fake KPAD, on the Mac
#   make wiimote-rumble-test   the Wii Remote motor's pulses, gate and hover targets on a fake clock, on the Mac
#   make wiimote-speaker-test   the Wii Remote speaker's pump against a fake AX ring and padscore, on the Mac
#   make wiimote-keyboard-test   the keyboard's remote samples: every trigger and release since the last take, on the Mac
#   make wiimote-cursor-test   the remotes' hand cursors, MotionPlus pointer hold and tilt scroll on a fake clock, on the Mac
#   make wiimote-chain-test   synthetic KPAD samples through the logic and the page map to a fake View: clicks, drags, drops
#   make wiimote-syntax   the reader's console file and wiimotetest through devkitPPC, -fsyntax-only
#   make stability-check   the headers' public, provisional and internal marks against docs/sdk/stability.md
#   make stability-table   docs/sdk/stability.md written again from the marks
#   make wiiu-dts-check    docs/sdk/window-wiiu.d.ts against the bridge's version, capabilities, key map, sounds and patterns
#   make sdk-headers-syntax   Biscotti.h and BiscottiBrowsing.h on their own, public only too, on the Mac and through devkitPPC
#   make samples-syntax   each sample's main source through devkitPPC, -fsyntax-only, no deps needed
#   make apps-syntax   Biscotti Web, TwitchU, Litefin, Reddit and Connect through devkitPPC, -fsyntax-only (DEPS_PREFIX names the dependencies)
#   make biscottiprofile-test   the profiler session (profile.txt, frame and time limits, log lines) against a fake backend, on the Mac
#   make pass-timing-test   the engine thread's pass timing window (WEBKIT_LOAD_TIMING's engine: passes line), on the Mac
#   make heartbeat-test   the heartbeat board's lines and watchdog on a fake clock, on the Mac
#   make miifiles   build/miifiles/miifiles.wuhb, reads the browser's Mii body files and the user's Mii
#   make miifiles-oma-test   miifiles' pack and SARC reader against a small archive, on the Mac
#   make discoverytest   build/discoverytest/discoverytest.wuhb, looks for Jellyfin servers on the LAN for 15 s
#   make discovery-test   window.wiiu.discovery's service against fakes and a loopback responder, on the Mac
#   make trust-folder-test   which files in the data folder's trust/ go to addTrustRoots, on the Mac
#   make wake-test   window.wiiu.wake's magic packet, refusals and rate limit against fakes, on the Mac
#   make community-test   window.wiiu.community's service: refusals, the 60 s gap, outcomes and the environment against a fake backend, on the Mac
#   make community-format-test   the attachment formats: JPEG probe, screenshot pairs, memo and stamp TGAs, EXTB, on the Mac
#   make community-jump-test   the Miiverse app jump: the anchor, the payload's checks and the read back, on the Mac
#   make community-platform-test   capture permission, title context and revival helpers against stand-ins, on the Mac
#   make community-bridge-test   window.wiiu.community's page script against a stand-in for the engine's calls, on the Mac
#   make wake-host-test   the same through the Mac's own JavaScriptCore (Mac only)
#   make chip-roundtrip   the chip JPEG community-test makes, decoded by sips and Pillow (Mac only, not in CI)
#   make community-host-test   window.wiiu.community through the Mac's JavaScriptCore over the fake backend (Mac only)
#   make bridge-host-test   every Bridge.cpp installer through the Mac's JavaScriptCore against stand-ins for the app (Mac only)
#   make redditprobe   build/redditprobe/redditprobe.wuhb, redditprobe2.wuhb and redditprobe3.wuhb: the first fetches public Reddit feeds, comments and video playlists and saves what came back, the second tries header and cookie variants and measures the RSS feeds and their rate limit, the third replays the fetcher's steps after the old.reddit seed (listings, a thread, morechildren) and checks the video and image hosts
#   make redditprobe-test   redditprobe's JSON, playlist, segment, header, cookie, RSS, morechildren and scrubber checks on invented fixtures, on the Mac
#   make assetstest   build/assetstest/assetstest.wuhb, the browser title's art, sounds and files read by name
#   make native-assets-test   the native assets loader on archives built in the test, on the Mac
#   make native-assets-real-check TITLES=dir   the loader against a real copy of the browser title, on the Mac
#   make ui-sounds-test   the UI sounds' action table, switches, press logic, tail and voices over a fake AX, on the Mac
#   make playertest   build/playertest/playertest.wuhb, the player's pieces on their own
#   make vodtest   build/vodtest/vodtest.wuhb, the VOD backend on its own
#   make screentest   build/screentest/screentest.wuhb, the GX2 screen on its own, Cemu too
#   make texmaptest   build/texmaptest/texmaptest.wuhb, TextureMapper's checks on GX2, Cemu too
#   make codegentest   build/codegentest/codegentest.wuhb, the codegen area's modes, cores and costs
#   make audiotest   build/audiotest/audiotest.wuhb, the audio modes, AX rows, AC-3 cost and AX rate conversion
#   make atomictest   build/atomictest/atomictest.wuhb, lwarx/stwcx. across the three cores
#   make atomictest-soak-test   atomictest's soak bookkeeping and a 10 s soak on three threads, on the Mac
#   make atomictest-tally-test  atomictest's held / FAILED / inconclusive verdicts, on the Mac
#   make painttest   build/painttest/painttest.wuhb, Cairo and pixman painting tiles on one to three cores
#   make painttest-tsan   painttest's harness on the Mac under ThreadSanitizer, with the Mac's Cairo
#   make painttest-verdict   painttest's harness on the Mac, a clean run passes and a wrong pass fails
#   make gx2test   build/gx2test/gx2test.wuhb, GX2 experiments on their own, Cemu too
#   make port      save the port as it stands in src/webkitty into port/ and webkitty.patch
#   make lay       lay the port here over the src/webkitty already there, writing only what changed
#   make shaders   the screen's shaders compiled again from present/shaders with CafeGLSL
#   make glshaders   build/glshaders/shaders.bin, TextureMapper's programs for the GL layer
#   make media-test SAMPLES=dir PLAYLISTS=dir [CLIPS=dir]   the player's own checks, built and run on the Mac
#   make h264-test   the SPS parser's checks on the Mac, no samples needed
#   make clip-report-test   the interlaced clip report's checks on the Mac, FILES=clips to report on them
#   make audio-tap-tsan   the ring Web Audio reads an element's audio from, under ThreadSanitizer
#   make replay-test   ReplayFetcher through HlsStream on the Mac, with no captures
#   make ad-fixtures CAPTURES=dir   media/test/fixtures/ads made again from captured ad breaks
#   make stream-checks   build/media-test/hls-live and player-live, which play real streams
#   make ppc-assembler-test   the JIT's PowerPC encoder against golden.txt, on the Mac
#   make ppc-assembler-golden   ppcasmtest/golden.txt made again with devkitPPC's assembler
#   make ppc-macro-assembler-test   MacroAssemblerPPC's checks and emitted code against golden-manifest.txt
#   make ppc-macro-assembler-golden   ppcmasmtest/golden-manifest.txt made again
#   make ppc-macro-assembler-emulated-test   the emitted code run under Unicorn and QEMU, with mutants
#   make ppc-macro-assembler-unicorn-test   the same under Unicorn only, as CI runs it
#   make llint-ppc-test   the PPC offlineasm backend's lowered cases against ppcrbtest's listings
#   make llint-ppc-golden   ppcrbtest's lowered.s, golden.txt and golden-manifest.txt made again
#   make llint-ppc-emulated-test   the lowered cases run under Unicorn and QEMU, with mutants
#   make llint-ppc-assemble-check [CLOOP_BUILD=dir]   the whole LLInt lowered for PPC and assembled
#   make llint-ppc-entry-test [LLINT_ELF=elf]   a JSC_LLINT_ASM=1 elf's entry, first opcodes, calls
#       and throws run under Unicorn, after its engine build's offsets are checked against a probe
#   make jit-group-test   the baseline JIT's opcode groups and the DFG's callee slot reads and OSR
#       exit and entry thunks emitted on PPC into the codegen pool and run under Unicorn, against
#       a JSC_JIT=1 engine build, the math ICs' profile stores counted (none without the DFG), and
#       the property ICs' self hits run as JavaScript through the C API with a mutant that has to fail
#
# JSC_LLINT_ASM=1 on wiiu, webcore, webtest or jsctest swaps CLoop for the asm LLInt the PPC
# offlineasm backend makes. That engine builds in build/jsc-wiiu-llint and the apps in
# build/webtest-llint and build/jsctest-llint, so the CLoop builds stay as they are.
# JSC_JIT=1 builds the asm LLInt with the baseline JIT next to it, in build/jsc-wiiu-jit and the
# apps in build/webtest-jit and build/jsctest-jit. The JIT runs there unless env.txt sets
# WEBKIT_JIT=0.
# JSC_DFG=1 builds that with the DFG JIT in too, in build/jsc-wiiu-dfg and the apps in
# build/webtest-dfg and build/jsctest-dfg. The DFG runs there unless env.txt sets WEBKIT_DFG=0.
# JSC_WASM=1 with JSC_JIT=1 or JSC_DFG=1 builds WebAssembly in, the Wasm LLInt only (no BBQ or OMG),
# in build/jsc-wiiu-jit-wasm or build/jsc-wiiu-dfg-wasm. It doesn't build for the console yet: the
# Wasm LLInt has no ppc.rb lowering. It runs only with WEBKIT_WASM=1 and WEBKIT_TYPED_ARRAY_LE=1.
#
# fetch first. native uses macOS's own ICU; wiiu builds ICU twice, once for the Mac so the
# console build has its tools.

# Check for optional probe sources before building any prerequisites.
probe_dirs := assetstest atomictest audioprobe audiotest clockdst clockmalloc clocktest codegentest \
    discoverytest entropytest entropytest-v2 fstest gx2test kpadtest miifiles painttest playertest \
    redditprobe screentest sockettest testclient texmaptest wiimotetest

define require_probe
$(foreach goal,$(filter $(2),$(MAKECMDGOALS)),\
    $(if $(wildcard $(1)/.),,$(error $(goal) needs $(1)/, which is missing from this checkout)))
endef

$(foreach dir,$(probe_dirs),$(call require_probe,$(dir),$(dir) $(dir)-%))
$(call require_probe,wiimotetest,wiimote-chain-test wiimote-syntax)
$(call require_probe,storagetest,storage-test storage-budget-test storage-quota-test account-profile-test)
$(call require_probe,tlsedges,tls-edges-test)
$(call require_probe,tlstest,openssl-trim-test)
$(call require_probe,jitgrouptest,jit-group-test)
$(call require_probe,ppcasmtest,ppc-assembler-%)
$(call require_probe,ppcmasmtest,ppc-macro-assembler-%)
$(call require_probe,ppcrbtest,llint-ppc-%)
$(call require_probe,../wiiu,apps-syntax)
$(call require_probe,../wiiu,media-unit-test vod-file-test)
$(call require_probe,../reference,gamepad-golden-test)

DEVKITPRO ?= /opt/devkitpro
JOBS ?= 4
export JOBS

# In front of a ThreadSanitizer program. GCC 13's stops with "unexpected memory mapping" on a Linux
# kernel that randomizes addresses widely, so it runs without that where setarch can turn it off.
# A container may not allow it, and macOS has no setarch.
TSAN_RUN := $(shell setarch "$$(uname -m)" -R true 2>/dev/null && echo setarch "$$(uname -m)" -R)

# Espresso's cores only keep lwarx/stwcx. atomic between them with a dcbst in front of each
# stwcx., so every compile for the console assembles through espresso/as, which adds it. ccache
# hashes that script along with each compile, so a change to it compiles everything again.
ESPRESSO := $(abspath espresso)
export CCACHE_EXTRAFILES := $(ESPRESSO)/as

# ccache, when it's on PATH, in front of every compile, ICU's and deps/build.sh's included, since
# they take CCACHE from here. Paths inside the checkout get hashed relative to it and the build
# folder stays out of the hash, so another checkout's build of the same source with the same flags
# is a hit, and the line tables in a hit name the checkout that compiled it first. The launcher
# carries those settings, so ninja run by hand in a build folder shares too. CCACHE= turns it off;
# the launcher still goes to CMake, empty, or a build folder keeps the one it has cached.
CCACHE ?= $(shell command -v ccache 2>/dev/null)
export CCACHE
LAUNCH := $(if $(CCACHE),env;CCACHE_BASEDIR=$(abspath ..);CCACHE_NOHASHDIR=1;CCACHE_EXTRAFILES=$(ESPRESSO)/as;$(CCACHE))
LAUNCHER := -DCMAKE_C_COMPILER_LAUNCHER="$(LAUNCH)" -DCMAKE_CXX_COMPILER_LAUNCHER="$(LAUNCH)"
# WEBKIT_COLD_OS=1 puts cold-os.sh in front of the engine's compiles, which builds the WebCore code
# in cold-dirs.txt with -Os. It is for the engine build only; ICU and the deps keep LAUNCH. COLD_OS_LOG
# names a file that gets a cold or hot line per WebCore compile. Changing it rebuilds the engine, and
# ccache keeps the files it didn't change.
WEBKIT_COLD_OS ?= 0
COLD_LAUNCH := $(if $(filter 1,$(WEBKIT_COLD_OS)),$(abspath cold-os.sh);)
ENGINE_LAUNCHER := -DCMAKE_C_COMPILER_LAUNCHER="$(COLD_LAUNCH)$(LAUNCH)" -DCMAKE_CXX_COMPILER_LAUNCHER="$(COLD_LAUNCH)$(LAUNCH)"
# WebKit's CMake puts a bare ccache in front of its own compiles unless this is NO, and that shadows
# the launcher above.
export WK_USE_CCACHE := NO

TREE := src/webkitty
NATIVE := build/jsc-native
JSC_LLINT_ASM ?= 0
JSC_JIT ?= 0
JSC_DFG ?= 0
ifeq ($(JSC_DFG),1)
WIIU := build/jsc-wiiu-dfg
LLINT_SUFFIX := -dfg
LLINT_OPTIONS := -DENABLE_C_LOOP=OFF -DENABLE_JIT=ON -DENABLE_DFG_JIT=ON -DENABLE_FTL_JIT=OFF
else ifeq ($(JSC_JIT),1)
WIIU := build/jsc-wiiu-jit
LLINT_SUFFIX := -jit
LLINT_OPTIONS := -DENABLE_C_LOOP=OFF -DENABLE_JIT=ON -DENABLE_DFG_JIT=OFF -DENABLE_FTL_JIT=OFF
else ifeq ($(JSC_LLINT_ASM),1)
WIIU := build/jsc-wiiu-llint
LLINT_SUFFIX := -llint
LLINT_OPTIONS := -DENABLE_C_LOOP=OFF
else
WIIU := build/jsc-wiiu
LLINT_SUFFIX :=
LLINT_OPTIONS := -DENABLE_C_LOOP=ON
endif
JSC_WASM ?= 0
ifeq ($(JSC_WASM),1)
ifeq ($(filter 1,$(JSC_JIT) $(JSC_DFG)),)
$(error JSC_WASM=1 needs JSC_JIT=1 or JSC_DFG=1, since Wasm can't build next to CLoop)
endif
WIIU := $(WIIU)-wasm
LLINT_SUFFIX := $(LLINT_SUFFIX)-wasm
LLINT_OPTIONS += -DENABLE_WEBASSEMBLY=ON -DENABLE_WEBASSEMBLY_BBQJIT=OFF -DENABLE_WEBASSEMBLY_OMGJIT=OFF
endif
GLSHADERS := build/glshaders/shaders.bin

# CLoop with no JIT on both sides, so the Mac numbers compare with the console's. Stdlib
# assertions are off because they cost time the console build doesn't spend.
COMMON_OPTIONS := -DCMAKE_BUILD_TYPE=Release -DUSE_CXX_STDLIB_ASSERTIONS=OFF

NATIVE_OPTIONS := -DPORT=JSCOnly -DDEVELOPER_MODE=ON -DENABLE_STATIC_JSC=ON \
	-DENABLE_JIT=OFF -DENABLE_DFG_JIT=OFF -DENABLE_FTL_JIT=OFF -DENABLE_C_LOOP=ON \
	-DENABLE_SAMPLING_PROFILER=OFF -DENABLE_WEBASSEMBLY=OFF -DENABLE_WEBASSEMBLY_BBQJIT=OFF \
	-DENABLE_WEBASSEMBLY_OMGJIT=OFF -DUSE_SYSTEM_MALLOC=ON -DENABLE_REMOTE_INSPECTOR=OFF \
	-DENABLE_API_TESTS=OFF -DENABLE_TOOLS=OFF -DICU_INCLUDE_DIR=$(abspath $(TREE))/Source/WTF/icu \
	-DCMAKE_CXX_FLAGS=-DUSE_TZONE_MALLOC=0

# ON pads the lock words other cores take along with the engine thread off shared 32-byte
# reservation granules, in the engine and in cairo's freed pools. Changing it compiles the engine
# again and rebuilds cairo, and build/deps-wiiu keeps the cairo the last engine build asked for.
WEBKIT_GRANULE_PAD ?= OFF
export WEBKIT_GRANULE_PAD

# 1 keeps the unwind tables in the engine, ICU, the deps and the apps. They're off by default:
# nothing on the console unwinds through them (no C++ catch, no backtrace, and an abort walks the
# stack by its back chain), and .eh_frame's relocations take about 2 MiB of the loader's code area.
# The flags go in CMAKE_*_FLAGS_RELEASE, which come after the -fasynchronous-unwind-tables WebKit
# puts in its global flags. Changing it builds ICU and the deps again.
UNWIND_TABLES ?= 0
export UNWIND_TABLES
UNWIND_FLAGS := $(if $(filter 1,$(UNWIND_TABLES)),,-fno-asynchronous-unwind-tables -fno-unwind-tables)

# ON builds JavaScriptCore's cold directories (inspector/, tools/, debugger/, profiler/,
# disassembler/ and the bytecode dumper) with -Os, as port/Source/JavaScriptCore/PlatformWiiU.cmake
# lists. OFF builds them at -O2 like the rest. Changing it compiles those bundles again.
JSC_COLD_OS ?= ON
export JSC_COLD_OS

# Line tables only for the console: enough for addr2line on an abort backtrace, without the full
# debug info that makes the linked app several gigabytes. USE_WOFF2 is on the command line since
# CMake keeps an option's cached value over the port's default.
WIIU_OPTIONS := -DPORT=WiiU -DCMAKE_TOOLCHAIN_FILE=$(DEVKITPRO)/cmake/WiiU.cmake \
	-DCMAKE_C_FLAGS_RELEASE="-g1 -O2 -DNDEBUG -B$(ESPRESSO)/ $(UNWIND_FLAGS)" \
	-DCMAKE_CXX_FLAGS_RELEASE="-g1 -O2 -DNDEBUG -B$(ESPRESSO)/ $(UNWIND_FLAGS)" \
	-DICU_ROOT=$(abspath build/icu-wiiu-install) -DCMAKE_PREFIX_PATH=$(abspath build/deps-wiiu) \
	-DUSE_WOFF2=ON -DWIIU_SHADER_CACHE=$(abspath $(GLSHADERS)) -DWEBKIT_GRANULE_PAD=$(WEBKIT_GRANULE_PAD) \
	-DWIIU_JSC_COLD_OS=$(JSC_COLD_OS)

.PHONY: fetch native native-wasm wasm-cases-test wasm-jsc-test deps wiiu webcore webtest jsctest playertest vodtest screentest port lay icu-host icu-wiiu media-test \
	stream-checks h264-test captions-inband-test hls-subtitles-test clip-report-test shaders glshaders texmaptest atomictest painttest painttest-tsan painttest-verdict gx2test paint-policy-test \
	paint-policy-tsan decode-queue-test decode-queue-tsan image-trace-text-test typedarray-boundary-test load-summary-test launch-breakdown-test startup-files-test cold-os-test audio-tap-tsan gamepad-feeder-test gamepad-touch-test gamepad-controls-test gamepad-golden-test gamepad-gesture-test gamepad-replay yuv-test wiimote-logic-test wiimote-input-test wiimote-rumble-test wiimote-keyboard-test wiimote-cursor-test wiimote-speaker-test wiimote-page-test calibration-file-test card-file-test wiimote-chain-test wiimote-syntax heartbeat-test storage-test

fetch:
	./fetch.sh

icu-host: build/icu-host-install/lib/libicuuc.a
build/icu-host-install/lib/libicuuc.a: icu/filter.json
	icu/build.sh host

icu-wiiu: build/icu-wiiu-install/lib/libicuuc.a
build/icu-wiiu-install/lib/libicuuc.a: build/icu-host-install/lib/libicuuc.a build/unwind-tables.stamp icu/lean.txt
	DEVKITPRO=$(DEVKITPRO) icu/build.sh wiiu

# The ICU calls WebKit and JavaScriptCore make, run against the data the host ICU built (the
# console's icudt70b.dat in the Mac's byte order), then against it without the trees in
# icu/lean.txt. Needs the host ICU, so CI doesn't run it.
ICU_HOST := build/icu-host-install
ICU_PKG ?= build/icu-host/bin/icupkg
.PHONY: icu-api-test
icu-api-test: $(ICU_HOST)/lib/libicuuc.a icu/apitest.cpp port/Source/WebKitLegacy/wiiu/ICUData.h
	mkdir -p build/icu-test
	c++ -std=c++17 -O1 -Wno-deprecated-declarations -I$(ICU_HOST)/include -Iport/Source/WebKitLegacy/wiiu -o build/icu-test/apitest icu/apitest.cpp \
		$(ICU_HOST)/lib/libicui18n.a $(ICU_HOST)/lib/libicuuc.a $(ICU_HOST)/lib/libicudata.a
	build/icu-test/apitest $(ICU_HOST)/share/icu/70.1/icudt70l.dat
	$(ICU_PKG) -l $(ICU_HOST)/share/icu/70.1/icudt70l.dat | \
		grep -E "^($$(grep -v '^#' icu/lean.txt | paste -sd '|' -))/" > build/icu-test/lean-remove.txt
	mkdir -p build/icu-test/lean
	$(ICU_PKG) -r build/icu-test/lean-remove.txt $(ICU_HOST)/share/icu/70.1/icudt70l.dat \
		build/icu-test/lean/icudt70l.dat
	build/icu-test/apitest build/icu-test/lean/icudt70l.dat

# Cold ICU lookups make no file probes while stdio is busy and 83 writer jobs wait.
# Needs the host ICU; ICU_HOST can point at another host install.
.PHONY: icu-writer-test
icu-writer-test: $(ICU_HOST)/lib/libicuuc.a icu/writer-test.cpp port/Source/WebKitLegacy/wiiu/ICUData.h
	mkdir -p build/icu-test
	for f in sdwrite threads access; do \
		cc -std=gnu11 -O1 -Wall -Wextra -pthread -Ideps/compat -c -o build/icu-test/$$f.o deps/compat/$$f.c || exit 1; \
	done
	c++ -std=c++17 -O1 -Wall -Wextra -Werror -pthread -I$(ICU_HOST)/include -Iport/Source/WebKitLegacy/wiiu -Ideps/compat \
		-o build/icu-test/writer-test icu/writer-test.cpp build/icu-test/sdwrite.o build/icu-test/threads.o build/icu-test/access.o \
		$(ICU_HOST)/lib/libicui18n.a $(ICU_HOST)/lib/libicuuc.a $(ICU_HOST)/lib/libicudata.a
	build/icu-test/writer-test $(ICU_HOST)/share/icu/70.1/icudt70l.dat

# WEBKIT_IANA_TIME_ZONE's ICU lookup and the Date offsets for a fixed, a northern and a southern
# zone and their change days, against the host ICU's data, then where ICU's rules for 2026 and
# clockzones.c's differ. Needs the host ICU, so CI doesn't run it. ICU_HOST can point at another
# host install.
.PHONY: icu-zone-test
icu-zone-test: $(ICU_HOST)/lib/libicuuc.a icu/zonetest.cpp
	mkdir -p build/icu-test
	cc -std=gnu11 -O1 -c -Ideps/compat -o build/icu-test/clock.o deps/compat/clock.c
	cc -std=gnu11 -O1 -c -Ideps/compat -o build/icu-test/clockzones.o deps/compat/clockzones.c
	c++ -std=c++17 -O1 -Wall -Wextra -I$(ICU_HOST)/include -Iport/Source/WebKitLegacy/wiiu -Ideps/compat \
		-o build/icu-test/zonetest icu/zonetest.cpp build/icu-test/clock.o build/icu-test/clockzones.o \
		$(ICU_HOST)/lib/libicui18n.a $(ICU_HOST)/lib/libicuuc.a $(ICU_HOST)/lib/libicudata.a -pthread
	build/icu-test/zonetest $(ICU_HOST)/share/icu/70.1/icudt70l.dat

# WEBKIT_EMOJI_BLANK's emoji set and the widths it gives text with emoji no font has, against the
# host ICU and its data. Needs the host ICU, so CI doesn't run it. ICU_HOST can point at another host install.
.PHONY: emoji-blank-test
emoji-blank-test: $(ICU_HOST)/lib/libicuuc.a icu/emoji-blank-test.cpp port/Source/WebCore/platform/graphics/wiiu/EmojiBlankWiiU.h
	mkdir -p build/icu-test
	c++ -std=c++17 -O1 -Wall -Wextra -Werror -I$(ICU_HOST)/include -Iport/Source/WebCore/platform/graphics/wiiu \
		-o build/icu-test/emoji-blank-test icu/emoji-blank-test.cpp $(ICU_HOST)/lib/libicuuc.a $(ICU_HOST)/lib/libicudata.a
	env -u WEBKIT_EMOJI_BLANK build/icu-test/emoji-blank-test $(ICU_HOST)/share/icu/70.1/icudt70l.dat

# icu/zones.js on a jsc in a zone without daylight saving, a northern and a southern one and UTC,
# each with TZ set the way WEBKIT_TIME_ZONE sets the engine's. ZONES_JSC defaults to the Mac's
# CLoop jsc from make native; macOS's own jsc runs it on the system's ICU.
ZONES_JSC ?= $(NATIVE)/bin/jsc
.PHONY: zones-jsc-test
zones-jsc-test:
	for zone in Asia/Kolkata America/Chicago Australia/Sydney UTC; do \
		TZ=$$zone $(ZONES_JSC) icu/zones.js -- $$zone | tee /dev/stderr | grep -q "^zones: pass" || exit 1; \
	done

# The last library deps/build.sh builds stands in for all of them.
deps: build/deps-wiiu/lib/libavcodec.a
build/deps-wiiu/lib/libavcodec.a: build/icu-wiiu-install/lib/libicuuc.a build/deps-trim.stamp build/unwind-tables.stamp build/deps-inputs.stamp
	DEVKITPRO=$(DEVKITPRO) deps/build.sh

# The stamp changes only when a dependency input or build switch changes.
build/deps-inputs.stamp: FORCE
	@mkdir -p build
	@UNWIND_TABLES=$(UNWIND_TABLES) DEPS_TRIM=$(DEPS_TRIM) WEBKIT_GRANULE_PAD=$(WEBKIT_GRANULE_PAD) bash deps/inputs.sh > $@.new
	@cmp -s $@.new $@ && rm $@.new || mv $@.new $@

native:
	cmake -G Ninja -S $(TREE) -B $(NATIVE) $(COMMON_OPTIONS) $(NATIVE_OPTIONS) $(LAUNCHER)
	ninja -C $(NATIVE) -j$(JOBS) jsc

# The Mac's own jsc with the asm LLInt, the baseline JIT and WebAssembly on the Wasm LLInt, in
# build/jsc-native-wasm. Upstream's IPInt asm names three tier-up functions that only a BBQ build
# defines, so a stub object fills them in. WEBKIT_WASM=1 turns Wasm on.
NATIVE_WASM := build/jsc-native-wasm
NATIVE_WASM_OPTIONS := $(subst -DENABLE_JIT=OFF,-DENABLE_JIT=ON,$(subst -DENABLE_C_LOOP=ON,-DENABLE_C_LOOP=OFF,$(subst \
	-DENABLE_WEBASSEMBLY=OFF,-DENABLE_WEBASSEMBLY=ON,$(NATIVE_OPTIONS)))) -DDEVELOPER_MODE_FATAL_WARNINGS=OFF
native-wasm:
	mkdir -p build
	cc -c -O1 -o $(abspath build/wasm-osr-stubs.o) bench/wasm-osr-stubs.c
	cmake -G Ninja -S $(TREE) -B $(NATIVE_WASM) $(COMMON_OPTIONS) $(NATIVE_WASM_OPTIONS) $(LAUNCHER) \
		-DCMAKE_EXE_LINKER_FLAGS=$(abspath build/wasm-osr-stubs.o)
	ninja -C $(NATIVE_WASM) -j$(JOBS) jsc

# bench/wasm.js's hand-assembled modules, checked against node's own WebAssembly. Needs node 22 or
# later for the GC array cases, so it stays out of CI, where node is 20.
wasm-cases-test:
	node bench/wasm.js run 0.05

# The same cases on build/jsc-native-wasm: on with the flip off, refused with it on, and the
# memory cap. Mac only, after make native-wasm.
wasm-jsc-test:
	WEBKIT_WASM=1 $(NATIVE_WASM)/bin/jsc bench/wasm.js -- run 0.05 | tee build/wasm-jsc-test.txt
	grep -q "cases [0-9]* passed, 0 failed, typed arrays over memory little-endian" build/wasm-jsc-test.txt
	WEBKIT_WASM=1 WEBKIT_TYPED_ARRAY_LE=1 $(NATIVE_WASM)/bin/jsc bench/wasm.js -- run 0.05 2>&1 | tee build/wasm-jsc-test.txt
	grep -q "refused (WEBKIT_WASM=1): typed arrays are big-endian" build/wasm-jsc-test.txt
	grep -q "WebAssembly missing" build/wasm-jsc-test.txt
	$(NATIVE_WASM)/bin/jsc bench/wasm.js -- run 0.05 | grep -q "WebAssembly missing"
	WEBKIT_WASM=1 JSC_wasmMemoryCapMiB=2 $(NATIVE_WASM)/bin/jsc bench/wasm.js -- cap 2 | tee build/wasm-jsc-test.txt
	grep -q "grow to cap ok, grow past cap refused, new past cap refused" build/wasm-jsc-test.txt

# The stamp holds WEBKIT_GRANULE_PAD, so cairo builds again when it changes. A checkout with no
# stamp has an unpadded cairo, so a first OFF stamp is dated back and leaves it be.
build/granule-pad.stamp: FORCE
	@mkdir -p build
	@if [ ! -f $@ ] && [ '$(WEBKIT_GRANULE_PAD)' = OFF ]; then echo OFF > $@; touch -t 200001010000 $@; fi
	@echo '$(WEBKIT_GRANULE_PAD)' > $@.new
	@cmp -s $@.new $@ && rm $@.new || mv $@.new $@

# The stamp holds UNWIND_TABLES, so ICU and the deps build again when it changes. A checkout with
# no stamp built them with the tables, so a first stamp is dated back holding 1. With the tables
# off, an ICU or libcrypto that still carries some (copied in from another checkout, or left by a
# build that stopped) does the same, whatever the stamp says.
UNWIND_CHECKED := build/icu-wiiu-install/lib/libicuuc.a build/deps-wiiu/lib/libcrypto.a
build/unwind-tables.stamp: FORCE
	@mkdir -p build
	@if [ ! -f $@ ]; then echo 1 > $@; touch -t 200001010000 $@; fi
	@if [ '$(UNWIND_TABLES)' != 1 ] && [ "$$(DEVKITPRO=$(DEVKITPRO) sh deps/eh-frame-bytes.sh $(UNWIND_CHECKED))" != 0 ]; then \
		echo 'unwind tables: ICU or the deps still have them, building those again'; \
		echo 1 > $@; touch -t 200001010000 $@; fi
	@echo '$(UNWIND_TABLES)' > $@.new
	@cmp -s $@.new $@ && rm $@.new || mv $@.new $@

# 0 builds OpenSSL and sqlite with the features deps/build.sh cuts. The stamp holds it, so the
# deps build again when it changes; a checkout with no stamp has the full ones.
DEPS_TRIM ?= 1
export DEPS_TRIM
build/deps-trim.stamp: FORCE
	@mkdir -p build
	@if [ ! -f $@ ]; then echo 0 > $@; touch -t 200001010000 $@; fi
	@echo '$(DEPS_TRIM)' > $@.new
	@cmp -s $@.new $@ && rm $@.new || mv $@.new $@

build/deps-wiiu/lib/libcairo.a: build/granule-pad.stamp | build/deps-wiiu/lib/libavcodec.a
	DEVKITPRO=$(DEVKITPRO) deps/build.sh cairo

wiiu: icu-wiiu deps build/deps-wiiu/lib/libcairo.a $(GLSHADERS)
	cmake -G Ninja -S $(TREE) -B $(WIIU) $(COMMON_OPTIONS) $(WIIU_OPTIONS) $(LLINT_OPTIONS) $(ENGINE_LAUNCHER)
	ninja -C $(WIIU) -j$(JOBS) JavaScriptCore

webcore: wiiu
	ninja -C $(WIIU) -j$(JOBS) WebCore

# The release candidate's engine: the DFG flavor (JSC_JIT=1 JSC_DFG=1) of webcore, which the apps
# link against, and jsctest on it for the JS cases. The other targets default to CLoop.
.PHONY: candidate
candidate:
	$(MAKE) JSC_JIT=1 JSC_DFG=1 webcore jsctest

webtest: webcore
	ninja -C $(WIIU) -j$(JOBS) WebKitLegacy
	cmake -G Ninja -S webtest -B build/webtest$(LLINT_SUFFIX) -DCMAKE_TOOLCHAIN_FILE=$(DEVKITPRO)/cmake/WiiU.cmake \
		-DENGINE_BUILD=$(abspath $(WIIU)) $(LAUNCHER)
	ninja -C build/webtest$(LLINT_SUFFIX)

# Format strings passed to OSReport in the repo's sources, and the check's own tests.
.PHONY: osreport-format-check
osreport-format-check:
	python3 check-osreport-format-test.py
	python3 check-osreport-format.py

# thread_local, __thread and _Thread_local outside a Mac-only guard, which the console's link
# refuses, and the check's own tests.
.PHONY: thread-local-check
thread-local-check:
	python3 check-thread-local-test.py
	python3 check-thread-local.py

# The Biscotti core's components in core.cmake, none of whose files reaches the engine or a page
# binding, and the check's own tests.
.PHONY: core-includes-check
core-includes-check:
	python3 check-core-includes-test.py
	python3 check-core-includes.py

# The stability marks in the embedding headers and the headers apps include, the table
# docs/sdk/stability.md makes of them, and the check's own tests. stability-table writes it again.
.PHONY: sdk-headers-syntax
# The check reads this repo's apps, so the exported library has neither the script nor these targets.
ifneq ($(wildcard check-stability.py),)
.PHONY: stability-check stability-table
stability-check:
	python3 check-stability-test.py
	python3 check-stability.py

stability-table:
	python3 check-stability.py --write
endif

sdk-headers-syntax:
	sh sdkheaders/syntax.sh

# docs/sdk/window-wiiu.d.ts against the sources the bridge builds its members from, and the check's own tests.
.PHONY: wiiu-dts-check
wiiu-dts-check:
	python3 check-wiiu-dts-test.py
	python3 check-wiiu-dts.py

# The kept font file checks, counted against access() itself, on the Mac.
.PHONY: access-test
access-test:
	mkdir -p build/compat-test
	cc -std=gnu11 -O1 -Wall -Wextra -pthread -Ideps/compat -o build/compat-test/access-test deps/compat/test/access-test.c \
		deps/compat/access.c
	build/compat-test/access-test

# libwiiucompat's SD card writer and its saves, stopped after each file call, on the Mac. Then the
# writer's bounded flush and stop against a job that never ends, and a job queued in stop's last pass.
# Then the order of one path's jobs, with failed saves and allocations that fail.
.PHONY: sdwrite-test
sdwrite-test:
	mkdir -p build/compat-test
	cc -std=gnu11 -O1 -Wall -Wextra -pthread -Ideps/compat -o build/compat-test/sdwrite-test deps/compat/test/sdwrite-test.c \
		deps/compat/sdwrite.c deps/compat/threads.c deps/compat/access.c
	build/compat-test/sdwrite-test
	cc -std=gnu11 -O1 -Wall -Wextra -pthread -Ideps/compat -o build/compat-test/sdwrite-stuck-test deps/compat/test/sdwrite-stuck-test.c \
		deps/compat/sdwrite.c deps/compat/threads.c deps/compat/access.c
	build/compat-test/sdwrite-stuck-test
	cc -std=gnu11 -O1 -Wall -Wextra -pthread -Ideps/compat -o build/compat-test/sdwrite-drop-test deps/compat/test/sdwrite-drop-test.c \
		deps/compat/sdwrite.c deps/compat/threads.c deps/compat/access.c
	build/compat-test/sdwrite-drop-test
	cc -std=gnu11 -O1 -Wall -Wextra -pthread -Ideps/compat -o build/compat-test/sdwrite-abandon-test deps/compat/test/sdwrite-abandon-test.c \
		deps/compat/sdwrite.c deps/compat/threads.c deps/compat/access.c
	build/compat-test/sdwrite-abandon-test
	cc -std=gnu11 -O1 -Wall -Wextra -pthread -Ideps/compat -o build/compat-test/sdwrite-gap-test deps/compat/test/sdwrite-gap-test.c \
		deps/compat/sdwrite.c deps/compat/threads.c deps/compat/access.c
	build/compat-test/sdwrite-gap-test
	cc -std=gnu11 -O1 -Wall -Wextra -pthread -Ideps/compat -include deps/compat/test/sdwrite-failalloc.h -c \
		-o build/compat-test/sdwrite-failalloc.o deps/compat/sdwrite.c
	cc -std=gnu11 -O1 -Wall -Wextra -pthread -Ideps/compat -o build/compat-test/sdwrite-order-test deps/compat/test/sdwrite-order-test.c \
		build/compat-test/sdwrite-failalloc.o deps/compat/threads.c deps/compat/access.c
	build/compat-test/sdwrite-order-test

# libwiiucompat's shared log (stamps, levels, t0, SD health, crash and record writes), fault text and env.txt reader, on the Mac.
.PHONY: diag-test
diag-test:
	mkdir -p build/compat-test
	cc -std=gnu11 -O1 -Wall -Wextra -pthread -Ideps/compat -o build/compat-test/diag-test deps/compat/test/diag-test.c \
		deps/compat/diag.c deps/compat/crash.c deps/compat/env.c deps/compat/sdwrite.c deps/compat/threads.c deps/compat/access.c deps/compat/clock.c \
		deps/compat/clockzones.c
	build/compat-test/diag-test

# BiscottiLog.h, the app-facing wrapper over libwiiucompat's shared log, compiled as C++ against the same sources, on the Mac.
.PHONY: biscotti-log-test
biscotti-log-test:
	mkdir -p build/compat-test/biscotti-log
	for f in diag env sdwrite threads access clock clockzones; do \
		cc -std=gnu11 -O1 -Wall -Wextra -pthread -Ideps/compat -c -o build/compat-test/biscotti-log/$$f.o deps/compat/$$f.c || exit 1; \
	done
	c++ -std=c++20 -O1 -Wall -Wextra -pthread -Ideps/compat -Iport/Source/WebKitLegacy/wiiu -Iport/Source/WTF/wtf/wiiu -o build/compat-test/biscotti-log-test \
		deps/compat/test/biscotti-log-test.cpp build/compat-test/biscotti-log/*.o
	build/compat-test/biscotti-log-test

# libwiiucompat's malloc in-use and arena counts against mallinfo's walk, the survey's opt-in gate, and its 16 KiB block pool, on the Mac. Wants dlmalloc in src/
# (fetch.sh).
MALLOC_SRC ?= src/malloc-2.8.6.c
.PHONY: malloc-count-test
malloc-count-test:
	mkdir -p build/compat-test/malloc-count
	cp $(MALLOC_SRC) build/compat-test/malloc-count/malloc-2.8.6.c
	cc -std=gnu11 -O1 -w -Ideps/compat -Ideps/compat/test/malloc-count -Ibuild/compat-test/malloc-count -include malloc.h -DMORECORE=fake_morecore \
		-Dmalloc=t_malloc -Dfree=t_free -Dcalloc=t_calloc -Drealloc=t_realloc -Dmemalign=t_memalign -Dvalloc=t_valloc \
		-Dpvalloc=t_pvalloc -Dmallinfo=t_mallinfo -Dmalloc_usable_size=t_usable -Dmalloc_stats=t_stats -Dmallopt=t_mallopt \
		-Dmalloc_trim=t_trim -c deps/compat/malloc.c -o build/compat-test/malloc-count/malloc.o
	cc -std=gnu11 -O1 -Wall -Wextra -Ideps/compat -Ideps/compat/test/malloc-count -o build/compat-test/malloc-count-test \
		deps/compat/test/malloc-count-test.c build/compat-test/malloc-count/malloc.o
	build/compat-test/malloc-count-test
	build/compat-test/malloc-count-test plain
	build/compat-test/malloc-count-test pool
	build/compat-test/malloc-count-test trim
	build/compat-test/malloc-count-test exit
	build/compat-test/malloc-count-test lock
	build/compat-test/malloc-count-test switch
	build/compat-test/malloc-count-test gate
	build/compat-test/malloc-count-test reserve

# libwiiucompat's exp and pow against Decimal on the Mac: the special table, ties, the known bad inputs
# and millions of random ones, with the host's libm's differences each settled by Decimal, and the
# fast path's error against the bound its rounding test uses. Then a mutant with one ulp added to
# the exp reduction, which has to fail.
POWEXP_TEST := build/compat-test/powexp
POWEXP_RENAME := -Dpow=exactPow -Dexp=exactExp -D__ieee754_pow=exactIeeePow -D__ieee754_exp=exactIeeeExp
POWEXP_CC := cc -std=gnu11 -O2 -Wall -Wextra -Werror -Ideps/compat
POWEXP_COUNT ?= 4000000
.PHONY: powexp-test
powexp-test:
	mkdir -p $(POWEXP_TEST)
	$(POWEXP_CC) $(POWEXP_RENAME) -c -o $(POWEXP_TEST)/powexp.o deps/compat/powexp.c
	$(POWEXP_CC) -o $(POWEXP_TEST)/powexp-test deps/compat/test/powexp-test.c $(POWEXP_TEST)/powexp.o -lm
	$(POWEXP_TEST)/powexp-test $(POWEXP_COUNT) > $(POWEXP_TEST)/out.txt || { grep -v '^DIFF' $(POWEXP_TEST)/out.txt | tail -40; exit 1; }
	grep -v '^DIFF' $(POWEXP_TEST)/out.txt
	python3 deps/compat/test/powexp-ref.py selftest
	python3 deps/compat/test/powexp-ref.py $(POWEXP_TEST)/powexp-test $(POWEXP_TEST)/out.txt
	sed 's/double a = t.hi - kd \* LN2_1;/double a = t.hi - kd * LN2_1 + 0x1p-55;/' deps/compat/powexp.c > $(POWEXP_TEST)/powexp-mutant.c
	cmp -s deps/compat/powexp.c $(POWEXP_TEST)/powexp-mutant.c && { echo "the mutant line is gone"; exit 1; } || true
	$(POWEXP_CC) $(POWEXP_RENAME) -c -o $(POWEXP_TEST)/powexp-mutant.o $(POWEXP_TEST)/powexp-mutant.c
	$(POWEXP_CC) -o $(POWEXP_TEST)/powexp-mutant deps/compat/test/powexp-test.c $(POWEXP_TEST)/powexp-mutant.o -lm
	$(POWEXP_TEST)/powexp-mutant 200000 > $(POWEXP_TEST)/mutant-out.txt || true
	if python3 deps/compat/test/powexp-ref.py $(POWEXP_TEST)/powexp-mutant $(POWEXP_TEST)/mutant-out.txt 2000 > $(POWEXP_TEST)/mutant-ref.txt; then \
		echo "the mutant passed"; exit 1; \
	else grep -c 'MINE NOT NEAREST' $(POWEXP_TEST)/mutant-ref.txt | sed 's/$$/ answers the mutant got wrong, caught/'; fi

# libwiiucompat's sqrt for PPC under Unicorn, against the host's sqrt and newlib's, and a mutant
# without its last step. Wants devkitPPC and the unicorn Python module on PYTHONPATH.
SQRT_TEST := build/compat-test/sqrt
SQRT_PPC_CC := $(DEVKITPRO)/devkitPPC/bin/powerpc-eabi-gcc -mcpu=750 -meabi -mhard-float -O2 -std=gnu11 -Wall \
	-nostdlib -Wl,--build-id=none -Wl,-Ttext=0x01000000 -Wl,-e,sqrtRun
.PHONY: sqrt-test
sqrt-test:
	mkdir -p $(SQRT_TEST)
	cd $(SQRT_TEST) && $(DEVKITPRO)/devkitPPC/bin/powerpc-eabi-ar x $(DEVKITPRO)/devkitPPC/powerpc-eabi/lib/libm.a libm_a-e_sqrt.o
	$(DEVKITPRO)/devkitPPC/bin/powerpc-eabi-objcopy --redefine-sym __ieee754_sqrt=newlibSqrt $(SQRT_TEST)/libm_a-e_sqrt.o \
		$(SQRT_TEST)/newlib-sqrt.o
	sed '/fma(-y, y + ulp, m)/,/y -= ulp;/d' deps/compat/sqrt.c > $(SQRT_TEST)/sqrt-mutant.c
	$(SQRT_PPC_CC) -o $(SQRT_TEST)/sqrt.elf deps/compat/test/sqrt-driver.c deps/compat/sqrt.c $(SQRT_TEST)/newlib-sqrt.o -lgcc
	$(SQRT_PPC_CC) -o $(SQRT_TEST)/sqrt-mutant.elf deps/compat/test/sqrt-driver.c $(SQRT_TEST)/sqrt-mutant.c \
		$(SQRT_TEST)/newlib-sqrt.o -lgcc
	python3 deps/compat/test/sqrt-test.py $(SQRT_TEST)/sqrt.elf $(SQRT_TEST)/sqrt-mutant.elf

# The cookie jar and web storage tests link the host's SQLite unless SQLITE_LIB names another.
SQLITE_LIB ?= -lsqlite3
SQLITE_INCLUDE ?=

# The in-memory cookie jar on the host's SQLite: reads, saves stopped after each file call, caps,
# and that CookieJarDB::save in webkitty.patch keeps a jar it couldn't build or seal changed.
.PHONY: cookiejar-test
cookiejar-test:
	mkdir -p build/compat-test
	cc -std=gnu11 -O1 -Wall -Wextra -pthread -Ideps/compat -c deps/compat/sdwrite.c -o build/compat-test/sdwrite.o
	cc -std=gnu11 -O1 -Wall -Wextra -pthread -Ideps/compat -c deps/compat/threads.c -o build/compat-test/threads.o
	cc -std=gnu11 -O1 -Wall -Wextra -pthread -Ideps/compat -c deps/compat/access.c -o build/compat-test/access.o
	c++ -std=c++17 -O1 -Wall -Wextra -pthread -Ideps/compat $(SQLITE_INCLUDE) -o build/compat-test/cookiejar-test deps/compat/test/cookiejar-test.cpp \
		build/compat-test/sdwrite.o build/compat-test/threads.o build/compat-test/access.o $(SQLITE_LIB)
	build/compat-test/cookiejar-test webkitty.patch

# The sealed cookie jar on the host's SQLite and OpenSSL: round trip, a plain jar sealed, changed
# bytes, another key, no key, the unused timeout.
.PHONY: cookieseal-test
cookieseal-test:
	mkdir -p build/compat-test
	cc -std=gnu11 -O1 -Wall -Wextra -pthread -Ideps/compat -c deps/compat/sdwrite.c -o build/compat-test/sdwrite.o
	cc -std=gnu11 -O1 -Wall -Wextra -pthread -Ideps/compat -c deps/compat/threads.c -o build/compat-test/threads.o
	cc -std=gnu11 -O1 -Wall -Wextra -pthread -Ideps/compat -c deps/compat/access.c -o build/compat-test/access.o
	c++ -std=c++17 -O1 -Wall -Wextra -Wno-deprecated-declarations -pthread -Ideps/compat $(SQLITE_INCLUDE) $$(curl-config --cflags) \
		-o build/compat-test/cookieseal-test deps/compat/test/cookieseal-test.cpp \
		build/compat-test/sdwrite.o build/compat-test/threads.o build/compat-test/access.o $(SQLITE_LIB) $$(curl-config --libs) -lcrypto
	build/compat-test/cookieseal-test

# The names a signed-in session's host covers, clearHost's host check and WEBKIT_COOKIE_NO_STORE_HOSTS.
.PHONY: cache-shim-test
cache-shim-test:
	node webshared/cache-shim-test.mjs

# The emoji the apps strip from text and the symbols they keep.
.PHONY: emoji-test
emoji-test:
	node webshared/emoji-test.mjs

.PHONY: sessionhosts-test
sessionhosts-test:
	mkdir -p build/compat-test
	c++ -std=c++17 -O1 -Wall -Wextra -o build/compat-test/sessionhosts-test deps/compat/test/sessionhosts-test.cpp
	build/compat-test/sessionhosts-test

# Web storage on memory on the host's SQLite: SQLite's file calls per sync, saves, removal, rollback.
.PHONY: webstorage-test
webstorage-test:
	mkdir -p build/compat-test
	cc -std=gnu11 -O1 -Wall -Wextra -pthread -Ideps/compat -c deps/compat/sdwrite.c -o build/compat-test/sdwrite.o
	cc -std=gnu11 -O1 -Wall -Wextra -pthread -Ideps/compat -c deps/compat/threads.c -o build/compat-test/threads.o
	cc -std=gnu11 -O1 -Wall -Wextra -pthread -Ideps/compat -c deps/compat/access.c -o build/compat-test/access.o
	c++ -std=c++17 -O1 -Wall -Wextra -pthread -Ideps/compat $(SQLITE_INCLUDE) -o build/compat-test/webstorage-test deps/compat/test/webstorage-test.cpp \
		build/compat-test/sdwrite.o build/compat-test/threads.o build/compat-test/access.o $(SQLITE_LIB)
	build/compat-test/webstorage-test webkitty.patch port/Source/WebKitLegacy/wiiu/WebProcess.cpp

# The .eh_frame count the unwind tables stamp goes by, against objects devkitPPC builds.
# libcairo.a waits for the deps build instead of running beside it, under make -j.
.PHONY: deps-order-test
deps-order-test:
	@make -pn wiiu 2> /dev/null | grep -q '^build/deps-wiiu/lib/libcairo.a: .*| build/deps-wiiu/lib/libavcodec.a' \
		&& echo 'pass: libcairo.a waits for libavcodec.a' || { echo 'FAIL: libcairo.a has no order after libavcodec.a'; exit 1; }

# espresso/as on a plain stwcx., on a branch the dcbst pushes out of reach, and on a bad opcode.
.PHONY: as-test
as-test:
	DEVKITPRO=$(DEVKITPRO) sh espresso/as-test.sh build/as-test

.PHONY: eh-frame-bytes-test
eh-frame-bytes-test:
	DEVKITPRO=$(DEVKITPRO) sh deps/test/eh-frame-bytes-test.sh build/eh-frame-bytes-test

# OpenSSL with and without openssl-cuts.txt on the Mac: the shaped hello is the same and still
# Safari's, and a verified handshake with RSA and ECDSA servers works. Needs fetch.sh's tarball and
# openssl on PATH, so CI doesn't run it.
.PHONY: openssl-trim-test
openssl-trim-test:
	sh tlstest/trim-check.sh

# SQLite built from src/ the way deps/build.sh builds it, sqlite-cuts.txt included, on the Mac: the
# calls the engine makes, then the cookie jar and web storage tests on that build. Needs fetch.sh's
# tarball, so CI doesn't run it.
SQLITE_TRIM := build/sqlite-trim-test
.PHONY: sqlite-trim-test
sqlite-trim-test:
	rm -rf $(SQLITE_TRIM)
	mkdir -p $(SQLITE_TRIM)
	tar -xf src/sqlite-3.53.7.tar.gz -C $(SQLITE_TRIM) --strip-components=1
	$(MAKE) -C $(SQLITE_TRIM) -f Makefile.linux-generic -j$(JOBS) sqlite3.c
	cc -O1 -w -DSQLITE_THREADSAFE=1 -DSQLITE_OMIT_WAL -DSQLITE_MAX_MMAP_SIZE=0 -DSQLITE_OMIT_LOAD_EXTENSION \
		-DHAVE_USLEEP=1 $$(grep -v '^#' deps/sqlite-cuts.txt) -c $(SQLITE_TRIM)/sqlite3.c -o $(SQLITE_TRIM)/sqlite3.o
	mkdir -p $(SQLITE_TRIM)/include
	cp $(SQLITE_TRIM)/sqlite3.h $(SQLITE_TRIM)/include/
	cc -std=gnu11 -O1 -Wall -Wextra -I$(SQLITE_TRIM)/include -o $(SQLITE_TRIM)/calls deps/test/sqlite-trim-test.c \
		$(SQLITE_TRIM)/sqlite3.o -lpthread
	$(SQLITE_TRIM)/calls
	$(MAKE) cookiejar-test webstorage-test SQLITE_LIB=$(abspath $(SQLITE_TRIM))/sqlite3.o \
		SQLITE_INCLUDE=-I$(abspath $(SQLITE_TRIM))/include

# libwiiucompat's thread placement table and its switches, on the Mac.
.PHONY: threads-test
threads-test:
	mkdir -p build/compat-test
	cc -std=gnu11 -O1 -Wall -Wextra -Ideps/compat -o build/compat-test/threads-test deps/compat/test/threads-test.c \
		deps/compat/threads.c
	build/compat-test/threads-test

# libwiiucompat's pthread key hooks against a one-thread coreinit, on the Mac.
.PHONY: threadkeys-test
threadkeys-test:
	mkdir -p build/compat-test
	cc -std=gnu11 -O1 -Wall -Wextra -Ideps/compat/test/faketls -o build/compat-test/threadkeys-test \
		deps/compat/test/threadkeys-test.c deps/compat/threadkeys.c
	build/compat-test/threadkeys-test

# libwiiucompat's wall clock: the offsets, daylight saving, the console's ticks as Unix time and Date:, on the Mac.
.PHONY: clock-test
clock-test:
	mkdir -p build/compat-test
	cc -std=gnu11 -O1 -Wall -Wextra -pthread -Ideps/compat -o build/compat-test/clock-test deps/compat/test/clock-test.c \
		deps/compat/clock.c deps/compat/clockzones.c
	build/compat-test/clock-test

# libwiiucompat's pread, pwrite, timed mutex lock, sysconf and clock_nanosleep, on the Mac.
.PHONY: posixcalls-test
posixcalls-test:
	mkdir -p build/compat-test
	cc -std=gnu11 -O1 -Wall -Wextra -pthread -Ideps/compat -include deps/compat/test/posixcalls-failseek.h -c \
		-o build/compat-test/posixcalls-failseek.o deps/compat/posixcalls.c
	cc -std=gnu11 -O1 -Wall -Wextra -pthread -Ideps/compat -o build/compat-test/posixcalls-test deps/compat/test/posixcalls-test.c \
		build/compat-test/posixcalls-failseek.o
	build/compat-test/posixcalls-test

# libwiiucompat's opens, renames and statvfs over a fake of wut's file device and FSA, on the Mac.
.PHONY: fileops-test
fileops-test:
	mkdir -p build/compat-test
	cc -std=gnu11 -O1 -Wall -Wextra -Ideps/compat/test/fakefsa -o build/compat-test/fileops-test deps/compat/test/fileops-test.c \
		deps/compat/fileops.c
	build/compat-test/fileops-test

# libwiiucompat's seeks past a file's end over a fake of wut's file device, then the host's SQLite
# on it in each rollback journal mode, and the same with WEBKIT_INDEXEDDB_EXTEND=0.
.PHONY: files-test
files-test:
	mkdir -p build/compat-test
	cc -std=gnu11 -O1 -Wall -Wextra -pthread -Ideps/compat/test/fakefiles -Ideps/compat/test/fakefsa $(SQLITE_INCLUDE) \
		-o build/compat-test/files-test deps/compat/test/files-test.c $(SQLITE_LIB)
	build/compat-test/files-test
	WEBKIT_INDEXEDDB_EXTEND=0 build/compat-test/files-test off

# getentropy's health checks, fed durations drawn from the console's measurements, on the Mac.
.PHONY: entropy-test
entropy-test:
	mkdir -p build/compat-test
	cc -std=gnu11 -O1 -Wall -Wextra -Ideps/compat -o build/compat-test/entropy-test deps/compat/test/entropy-test.c \
		deps/compat/entropy.c
	build/compat-test/entropy-test
	c++ -std=c++17 -O1 -Wall -Wextra -Ientropytest-v2 -o build/compat-test/capture-test entropytest-v2/capture-test.cpp
	build/compat-test/capture-test

# atomictest's soak: its bookkeeping, and its shapes on three threads for 10 s, on the Mac.
.PHONY: atomictest-soak-test
atomictest-soak-test:
	mkdir -p build/atomictest-test
	c++ -std=c++17 -O2 -Wall -Wextra -pthread -Iatomictest -o build/atomictest-test/soak-test atomictest/soak-test.cpp \
		atomictest/soak.cpp
	build/atomictest-test/soak-test

# atomictest's verdicts (held, FAILED, inconclusive) from made-up tallies, on the Mac.
.PHONY: atomictest-tally-test
atomictest-tally-test:
	mkdir -p build/atomictest-test
	c++ -std=c++17 -O1 -Wall -Wextra -Iatomictest -o build/atomictest-test/tally-test atomictest/tally-test.cpp
	build/atomictest-test/tally-test

# WTF's granule padding macros and aligned allocator, with WEBKIT_GRANULE_PAD and without, on the Mac.
.PHONY: granule-alloc-test
granule-alloc-test:
	mkdir -p build/atomictest-test
	c++ -std=c++17 -O1 -Wall -Wextra -DWEBKIT_GRANULE_PAD -o build/atomictest-test/granule-padded atomictest/granule-alloc-test.cpp
	c++ -std=c++17 -O1 -Wall -Wextra -o build/atomictest-test/granule-unpadded atomictest/granule-alloc-test.cpp
	build/atomictest-test/granule-padded
	build/atomictest-test/granule-unpadded

# The JIT's PowerPC encoder, word for word against what devkitPPC's assembler gives, on the Mac.
PPC_ASSEMBLER := build/ppcasm
PPC_ASSEMBLER_HEADERS := port/Source/JavaScriptCore/assembler/PPCAssembler.h port/Source/JavaScriptCore/assembler/PPCRegisters.h
.PHONY: ppc-assembler-test ppc-assembler-golden
$(PPC_ASSEMBLER)/ppcasm-test: ppcasmtest/ppcasm-test.cpp $(PPC_ASSEMBLER_HEADERS) $(wildcard ppcasmtest/stand-in/*.h ppcasmtest/stand-in/wtf/*.h ppcasmtest/stand-in/wtf/text/*.h)
	mkdir -p $(PPC_ASSEMBLER)
	c++ -std=c++20 -O1 -Wall -Wextra -Ippcasmtest/stand-in -Iport/Source/JavaScriptCore/assembler -o $@ ppcasmtest/ppcasm-test.cpp
ppc-assembler-test: $(PPC_ASSEMBLER)/ppcasm-test
	$(PPC_ASSEMBLER)/ppcasm-test ppcasmtest/golden.txt
ppc-assembler-golden: $(PPC_ASSEMBLER)/ppcasm-test
	python3 ppcasmtest/gen-golden.py $(PPC_ASSEMBLER)/ppcasm-test ppcasmtest/golden.txt

# MacroAssemblerPPC on the Mac. The test target needs no emulator; the emulated one runs every
# case under Unicorn and QEMU and wants both, plus devkitPPC. The Unicorn one only wants Unicorn.
PPC_MACRO_ASSEMBLER := build/ppcmasm
.PHONY: ppc-macro-assembler-test ppc-macro-assembler-golden ppc-macro-assembler-emulated-test ppc-macro-assembler-unicorn-test
$(PPC_MACRO_ASSEMBLER)/ppcmasm-test: ppcmasmtest/ppcmasm-test.cpp port/Source/JavaScriptCore/assembler/MacroAssemblerPPC.h $(PPC_ASSEMBLER_HEADERS) $(wildcard ppcmasmtest/stand-in/*.h ppcasmtest/stand-in/*.h ppcasmtest/stand-in/wtf/*.h ppcasmtest/stand-in/wtf/text/*.h)
	mkdir -p $(PPC_MACRO_ASSEMBLER)
	c++ -std=c++20 -O1 -Wall -Wextra -Iport/Source/JavaScriptCore/assembler -Ippcmasmtest/stand-in -Ippcasmtest/stand-in -o $@ ppcmasmtest/ppcmasm-test.cpp
ppc-macro-assembler-test: $(PPC_MACRO_ASSEMBLER)/ppcmasm-test
	$(PPC_MACRO_ASSEMBLER)/ppcmasm-test check
	$(PPC_MACRO_ASSEMBLER)/ppcmasm-test manifest $(PPC_MACRO_ASSEMBLER)/manifest.txt
	diff ppcmasmtest/golden-manifest.txt $(PPC_MACRO_ASSEMBLER)/manifest.txt >/dev/null || { echo "emitted code changed: run make ppc-macro-assembler-emulated-test, then ppc-macro-assembler-golden"; exit 1; }
ppc-macro-assembler-golden: $(PPC_MACRO_ASSEMBLER)/ppcmasm-test
	$(PPC_MACRO_ASSEMBLER)/ppcmasm-test manifest ppcmasmtest/golden-manifest.txt
ppc-macro-assembler-emulated-test:
	ppcmasmtest/run-emulated-tests.sh
ppc-macro-assembler-unicorn-test:
	ppcmasmtest/run-emulated-tests.sh --unicorn-only

# The PPC offlineasm backend. The test target needs ruby and the pinned webkitty's offlineasm/ and
# llint/, which offlineasm.sh fetches when there's no src/webkitty; the golden and emulated ones
# want devkitPPC too, and the emulated one Unicorn and QEMU. The assemble check wants an engine
# build for its offsets.
LLINT_PPC := build/ppcrb
CLOOP_BUILD ?= build/jsc-wiiu
LLINT_ELF ?= build/jsctest-llint/jsctest.elf
.PHONY: llint-ppc-lower llint-ppc-test llint-ppc-golden llint-ppc-emulated-test llint-ppc-assemble-check llint-ppc-entry-test
llint-ppc-lower:
	ppcrbtest/offlineasm.sh $(LLINT_PPC)/pin
	python3 ppcrbtest/ppcrb.py asm $(LLINT_PPC)/cases.asm
	ruby ppcrbtest/lower.rb $(LLINT_PPC)/pin/Source/JavaScriptCore/offlineasm $(LLINT_PPC)/cases.asm $(LLINT_PPC)/lowered.s
llint-ppc-test: llint-ppc-lower
	diff ppcrbtest/lowered.s $(LLINT_PPC)/lowered.s >/dev/null || { echo "lowered code changed: run make llint-ppc-emulated-test, then llint-ppc-golden"; exit 1; }
	python3 ppcrbtest/ppcrb.py manifest ppcrbtest/golden.txt $(LLINT_PPC)/golden-manifest.txt
	diff ppcrbtest/golden-manifest.txt $(LLINT_PPC)/golden-manifest.txt >/dev/null || { echo "cases changed: run make llint-ppc-emulated-test, then llint-ppc-golden"; exit 1; }
llint-ppc-golden: llint-ppc-lower
	python3 ppcrbtest/ppcrb.py golden $(LLINT_PPC)/lowered.s $(LLINT_PPC)
	cp $(LLINT_PPC)/lowered.s $(LLINT_PPC)/golden.txt $(LLINT_PPC)/golden-manifest.txt ppcrbtest/
llint-ppc-emulated-test:
	ppcrbtest/run-emulated-tests.sh
llint-ppc-assemble-check:
	ppcrbtest/llint-assemble-check.sh $(CLOOP_BUILD)
llint-ppc-entry-test:
	ppcrbtest/llint-entry-test.sh build/jsc-wiiu-llint $(LLINT_ELF)

# jitgrouptest links a JSC_JIT=1 engine build, so make wiiu JSC_JIT=1 first. The run wants the
# unicorn Python module on PYTHONPATH.
JIT_GROUP_ENGINE ?= build/jsc-wiiu-jit
.PHONY: jit-group-test
jit-group-test:
	cmake -G Ninja -S jitgrouptest -B build/jitgrouptest -DCMAKE_TOOLCHAIN_FILE=$(DEVKITPRO)/cmake/WiiU.cmake \
		-DENGINE_BUILD=$(abspath $(JIT_GROUP_ENGINE)) $(LAUNCHER)
	ninja -C build/jitgrouptest
	python3 jitgrouptest/run-jitgroups.py build/jitgrouptest/jitgrouptest.elf

# The parser for browsertest's env.txt, on the Mac.
.PHONY: browsertest-env-test
browsertest-env-test:
	mkdir -p build/browsertest-test
	c++ -std=c++17 -O1 -Wall -Wextra -Ibrowsertest -o build/browsertest-test/envfile-test browsertest/envfile-test.cpp browsertest/envfile.cpp
	build/browsertest-test/envfile-test

# WEBKIT_WEB_PARITY's parsing and the table of switches against WebPage.cpp, on the Mac.
.PHONY: browsertest-parity-test
browsertest-parity-test:
	mkdir -p build/browsertest-test
	c++ -std=c++17 -O1 -Wall -Wextra -Iport/Source/WebKitLegacy/wiiu -o build/browsertest-test/parity-test browsertest/parity-test.cpp
	build/browsertest-test/parity-test port/Source/WebKitLegacy/wiiu/WebPage.cpp

# The watchdog's back-chain walks (stackwalk.h) on a fake PPC32 stack, on the Mac.
.PHONY: browsertest-stackwalk-test
browsertest-stackwalk-test:
	mkdir -p build/browsertest-test
	c++ -std=c++17 -O1 -Wall -Wextra -fsanitize=address,undefined -o build/browsertest-test/stackwalk-test browsertest/stackwalk-test.cpp
	build/browsertest-test/stackwalk-test

# Which local pages get universal access (LocalAccess.h), that the frame loader client asks, WebCore's
# grant with WebPage.cpp's setting, and that Biscotti.cpp gives "file://" window.wiiu by it, on the Mac. Document.cpp's line is checked when the tree
# is fetched.
.PHONY: browsertest-local-access-test
browsertest-local-access-test:
	mkdir -p build/browsertest-test
	c++ -std=c++17 -O1 -Wall -Wextra -Iport/Source/WebKitLegacy/wiiu -o build/browsertest-test/local-access-test browsertest/local-access-test.cpp
	build/browsertest-test/local-access-test port/Source/WebKitLegacy/wiiu/WebCoreSupport/WebFrameLoaderClient.cpp \
		port/Source/WebKitLegacy/wiiu/WebPage.cpp $(or $(wildcard $(TREE)/Source/WebCore/dom/Document.cpp),-) \
		port/Source/WebKitLegacy/wiiu/Biscotti.cpp

# WEBKIT_COMPAT_SHIMS's parsing and its line in WebPage.cpp. compat-shims-test also runs the shims in
# Playwright's WebKit, so it needs PLAYWRIGHT_DIR and is Mac only.
.PHONY: browsertest-compat-test compat-shims-test
browsertest-compat-test:
	mkdir -p build/browsertest-test
	c++ -std=c++17 -O1 -Wall -Wextra -Iport/Source/WebKitLegacy/wiiu -o build/browsertest-test/compat-test browsertest/compat-test.cpp
	build/browsertest-test/compat-test port/Source/WebKitLegacy/wiiu/WebPage.cpp
compat-shims-test: browsertest-compat-test
	@: "$${PLAYWRIGHT_DIR:?set PLAYWRIGHT_DIR to the folder holding node_modules/playwright-core}"
	node browsertest/compat-shims-test.mjs build/browsertest-test/compat-test

# The netcheck page (WebSocket, fetch streams, timeouts, EventSource) against its own server in
# Playwright's WebKit. Mac only, needs PLAYWRIGHT_DIR. `node browsertest/netcheck/server.mjs` serves
# the same page for the console.
.PHONY: netcheck-test
netcheck-test:
	@: "$${PLAYWRIGHT_DIR:?set PLAYWRIGHT_DIR to the folder holding node_modules/playwright-core}"
	node browsertest/netcheck/netcheck-test.mjs

# Biscotti's storage paths and free space (StoragePaths.h) against a fake volume and a scratch folder, on the Mac.
.PHONY: storage-test
storage-test:
	mkdir -p build/storage-test
	c++ -std=c++17 -O1 -Wall -Wextra -Iport/Source/WebKitLegacy/wiiu -o build/storage-test/storage-test storagetest/storage-test.cpp
	build/storage-test/storage-test build/storage-test/scratch

# Each Wii U account's web profile and the take-over of the shared one (AccountProfile.h), against a
# scratch folder, on the Mac.
.PHONY: account-profile-test
account-profile-test:
	mkdir -p build/storage-test
	c++ -std=c++17 -O1 -Wall -Wextra -Iport/Source/WebKitLegacy/wiiu -o build/storage-test/account-profile-test storagetest/account-profile-test.cpp
	build/storage-test/account-profile-test build/storage-test/account-scratch port/Source/WebKitLegacy/wiiu/Biscotti.cpp env-defaults.txt

# The profile's storage budget, whole-origin eviction, trash and saved totals, on the Mac.
.PHONY: storage-budget-test
storage-budget-test:
	mkdir -p build/storage-test
	c++ -std=c++17 -O1 -Wall -Wextra -Iport/Source/WebKitLegacy/wiiu -o build/storage-test/storage-budget-test storagetest/storage-budget-test.cpp
	build/storage-test/storage-budget-test

# Runtime storage shares and IndexedDB space requests against native SQLite, on the Mac.
.PHONY: storage-quota-test
storage-quota-test:
	mkdir -p build/storage-test
	c++ -std=c++17 -O1 -Wall -Wextra -pthread -Iport/Source/WebKitLegacy/wiiu -Iport/Source/WebCore/platform/wiiu $(SQLITE_INCLUDE) -o build/storage-test/storage-quota-test storagetest/storage-quota-test.cpp $(SQLITE_LIB)
	build/storage-test/storage-quota-test

# How browsertest counts the disk cache's entries in the bucket folders, on the Mac.
.PHONY: browsertest-cacheentries-test
browsertest-cacheentries-test:
	mkdir -p build/browsertest-test
	c++ -std=c++17 -O1 -Wall -Wextra -Ibrowsertest -o build/browsertest-test/cacheentries-test browsertest/cacheentries-test.cpp
	build/browsertest-test/cacheentries-test build/browsertest-test/cacheentries-scratch

# The regexp profile's bookkeeping and log lines, on the Mac.
.PHONY: regexp-profile-test
regexp-profile-test:
	mkdir -p build/regexp-profile-test
	c++ -std=c++17 -O1 -Wall -Wextra -Iport/Source/JavaScriptCore/runtime -o build/regexp-profile-test/test jsctest/regexp-profile-test.cpp
	build/regexp-profile-test/test

# The parser for webtest's HOST_MAP, on the Mac.
.PHONY: hostmap-test
hostmap-test:
	mkdir -p build/webtest-test
	c++ -std=c++17 -O1 -Wall -Wextra -Iwebtest -o build/webtest-test/hostmap-test webtest/hostmap-test.cpp
	build/webtest-test/hostmap-test

# The disk cache field on WEBKIT_LOAD_TIMING's load: line, on the Mac.
.PHONY: disk-cache-log-test
disk-cache-log-test:
	mkdir -p build/webtest-test
	c++ -std=c++17 -O1 -Wall -Wextra -Iport/Source/WebCore/platform/wiiu -o build/webtest-test/disk-cache-log-test \
		webtest/disk-cache-log-test.cpp
	build/webtest-test/disk-cache-log-test

# The launch: lines' text, on the Mac.
.PHONY: launch-breakdown-test
launch-breakdown-test:
	mkdir -p build/webtest-test
	c++ -std=c++17 -O1 -Wall -Wextra -Iport/Source/WebKitLegacy/wiiu -o build/webtest-test/launch-breakdown-test \
		webtest/launch-breakdown-test.cpp
	build/webtest-test/launch-breakdown-test

# cold-os.sh's choice of -Os against fake compiles, on the Mac.
.PHONY: cold-os-test
cold-os-test:
	sh cold-os-test.sh

# The engine start's ICU read and font stub files, on the Mac.
.PHONY: startup-files-test
startup-files-test:
	mkdir -p build/webtest-test
	c++ -std=c++17 -O1 -Wall -Wextra -pthread -Iport/Source/WebKitLegacy/wiiu -o build/webtest-test/startup-files-test \
		webtest/startup-files-test.cpp
	build/webtest-test/startup-files-test

# WEBKIT_LOAD_TIMING's summary line, on the Mac.
.PHONY: load-summary-test
load-summary-test:
	mkdir -p build/webtest-test
	c++ -std=c++17 -O1 -Wall -Wextra -Iport/Source/WebCore/platform/wiiu -o build/webtest-test/load-summary-test \
		webtest/load-summary-test.cpp
	build/webtest-test/load-summary-test

# The disk cache's size settings and when it drops an entry, on the Mac.
.PHONY: disk-cache-limits-test
disk-cache-limits-test:
	mkdir -p build/webtest-test
	c++ -std=c++17 -O1 -Wall -Wextra -Iport/Source/WebCore/platform/wiiu -o build/webtest-test/disk-cache-limits-test \
		webtest/disk-cache-limits-test.cpp
	build/webtest-test/disk-cache-limits-test

# What the curl thread sleeps on while nothing runs, with a thread of its own, on the Mac.
.PHONY: curl-idle-gate-test
curl-idle-gate-test:
	mkdir -p build/webtest-test
	c++ -std=c++17 -O1 -Wall -Wextra -pthread -Iport/Source/WebCore/platform/wiiu -o build/webtest-test/curl-idle-gate-test \
		webtest/curl-idle-gate-test.cpp
	build/webtest-test/curl-idle-gate-test

# The WebSocket stream counts and the lines they give, on the Mac.
.PHONY: curl-stream-stats-test
curl-stream-stats-test:
	mkdir -p build/webtest-test
	c++ -std=c++17 -O1 -Wall -Wextra -pthread -Iport/Source/WebCore/platform/wiiu -o build/webtest-test/curl-stream-stats-test \
		webtest/curl-stream-stats-test.cpp
	build/webtest-test/curl-stream-stats-test

# The stream drain loop against a fake TLS socket that holds records back, on the Mac.
.PHONY: curl-stream-drain-test
curl-stream-drain-test:
	mkdir -p build/webtest-test
	c++ -std=c++17 -O1 -Wall -Wextra -pthread -Iport/Source/WebCore/platform/wiiu -o build/webtest-test/curl-stream-drain-test \
		webtest/curl-stream-drain-test.cpp
	build/webtest-test/curl-stream-drain-test

# A TLS server's three records in one segment against a client that reads once per wakeup and one
# that reads until it would block, on the Mac's OpenSSL.
.PHONY: tls-record-drain-test
tls-record-drain-test:
	python3 webtest/tls-record-drain-test.py

# The disk cache's names, entry files, index, and moving and cleaning folders, on the Mac.
.PHONY: disk-cache-layout-test
disk-cache-layout-test:
	mkdir -p build/webtest-test
	c++ -std=c++17 -O1 -Wall -Wextra -Iport/Source/WebCore/platform/wiiu -o build/webtest-test/disk-cache-layout-test \
		webtest/disk-cache-layout-test.cpp
	build/webtest-test/disk-cache-layout-test

# The disk cache's pack files, the ring and the "last 60 s" line, on the Mac.
.PHONY: disk-cache-pack-test
disk-cache-pack-test:
	mkdir -p build/webtest-test
	c++ -std=c++17 -O1 -Wall -Wextra -Iport/Source/WebCore/platform/wiiu -o build/webtest-test/disk-cache-pack-test \
		webtest/disk-cache-pack-test.cpp
	build/webtest-test/disk-cache-pack-test

# The disk cache's headers in index.dat and its body reads off the engine thread, counted, on the Mac.
.PHONY: disk-cache-reader-test
disk-cache-reader-test:
	mkdir -p build/webtest-test
	c++ -std=c++17 -O1 -Wall -Wextra -pthread -Iport/Source/WebCore/platform/wiiu -o build/webtest-test/disk-cache-reader-test \
		webtest/disk-cache-reader-test.cpp
	build/webtest-test/disk-cache-reader-test

# Which disk cache entries serve with no request, and their age and lifetime, on the Mac.
.PHONY: disk-cache-fresh-test
disk-cache-fresh-test:
	mkdir -p build/webtest-test
	c++ -std=c++17 -O1 -Wall -Wextra -Iport/Source/WebCore/platform/wiiu -o build/webtest-test/disk-cache-fresh-test \
		webtest/disk-cache-fresh-test.cpp
	build/webtest-test/disk-cache-fresh-test

# The engine's AIA intermediate fetching and HSTS cache against local servers, on the Mac or any
# host with libcurl and OpenSSL development files, openssl and python3. On the Mac libcurl and
# OpenSSL come from MacPorts: PATH has /opt/local/bin first, so curl-config is theirs.
.PHONY: tls-edges-test
tls-edges-test:
	mkdir -p build/tlsedges-test
	c++ -std=c++17 -O1 -Wall -Wextra -pthread -Iport/Source/WebCore/platform/wiiu $$(curl-config --cflags) \
		-o build/tlsedges-test/client tlsedges/client.cpp \
		port/Source/WebCore/platform/wiiu/TlsAiaWiiU.cpp port/Source/WebCore/platform/wiiu/HstsStoreWiiU.cpp \
		$$(curl-config --libs) -lssl -lcrypto
	python3 tlsedges/edges-test.py build/tlsedges-test/client

# Which Date: header sets the clock through a proxy, against the Mac's own curl and a local proxy
# and HTTPS host, which need python3 and openssl.
.PHONY: proxy-date-test
proxy-date-test:
	mkdir -p build/webtest-test
	c++ -std=c++17 -O1 -Wall -Wextra -Iport/Source/WebCore/platform/wiiu -o build/webtest-test/proxy-date-test \
		webtest/proxy-date-test.cpp -lcurl
	build/webtest-test/proxy-date-test webtest/proxy-date-servers.py build/webtest-test

# What window.wiiu.capabilities gets built from, on the Mac.
.PHONY: bridge-test
bridge-test:
	mkdir -p build/browsertest-test
	c++ -std=c++17 -O1 -Wall -Wextra -Iport/Source/WebKitLegacy/wiiu -o build/browsertest-test/bridge-test browsertest/bridge-test.cpp
	build/browsertest-test/bridge-test
	c++ -std=c++17 -O1 -Wall -Wextra -Iport/Source/WebKitLegacy/wiiu -o build/browsertest-test/sound-script browsertest/sound-script.cpp
	build/browsertest-test/sound-script build/browsertest-test/sound.js
	node browsertest/sound-test.js build/browsertest-test/sound.js
	c++ -std=c++17 -O1 -Wall -Wextra -Iport/Source/WebKitLegacy/wiiu -o build/browsertest-test/input-script browsertest/input-script.cpp
	build/browsertest-test/input-script build/browsertest-test/input.js
	node browsertest/input-test.js build/browsertest-test/input.js
	c++ -std=c++17 -O1 -Wall -Wextra -Iport/Source/WebKitLegacy/wiiu -o build/browsertest-test/idle-script browsertest/idle-script.cpp
	build/browsertest-test/idle-script build/browsertest-test/idle.js
	node browsertest/idle-test.js build/browsertest-test/idle.js
	c++ -std=c++17 -O1 -Wall -Wextra -Iport/Source/WebKitLegacy/wiiu -o build/browsertest-test/media-session-script browsertest/media-session-script.cpp
	build/browsertest-test/media-session-script build/browsertest-test/media-session.js
	node browsertest/media-session-test.js build/browsertest-test/media-session.js

# Pressable.h, which pressableAt() runs on what's under a tap for the apps' tap sounds.
.PHONY: pressable-test
pressable-test:
	mkdir -p build/browsertest-test
	c++ -std=c++17 -O1 -Wall -Wextra -Iport/Source/WebKitLegacy/wiiu -o build/browsertest-test/pressable-test browsertest/pressable-test.cpp
	build/browsertest-test/pressable-test

# CompatLog.h, the sanitizer and ring behind compat.log.
.PHONY: compatlog-test
compatlog-test:
	mkdir -p build/browsertest-test
	c++ -std=c++17 -O1 -Wall -Wextra -Iport/Source/WebKitLegacy/wiiu -o build/browsertest-test/compatlog-test browsertest/compatlog-test.cpp
	build/browsertest-test/compatlog-test

# window.wiiu.gamepad's script under node.
.PHONY: gamepad-script-test
gamepad-script-test:
	node browsertest/gamepad-script-test.mjs port/Source/WebKitLegacy/wiiu/GamePadScript.h

# The script that gives window.wiiu foreground, its event and exit(), run on the Mac against a
# stand-in page. Needs node.
# window.wiiu.app's script, run on the Mac against a stand-in document and window, after its key
# map is checked against the GamePad's table.
.PHONY: chat-bridge-test
chat-bridge-test:
	mkdir -p build/browsertest-test
	c++ -std=c++17 -O1 -Wall -Wextra -Iport/Source/WebKitLegacy/wiiu -o build/browsertest-test/chat-script browsertest/chat-script.cpp
	build/browsertest-test/chat-script build/browsertest-test/chat.js build/browsertest-test/chat-limits.json
	node browsertest/chat-test.js build/browsertest-test/chat.js build/browsertest-test/chat-limits.json

.PHONY: trailer-bridge-test
trailer-bridge-test:
	mkdir -p build/browsertest-test
	c++ -std=c++17 -O1 -Wall -Wextra -Iport/Source/WebKitLegacy/wiiu -o build/browsertest-test/trailer-script browsertest/trailer-script.cpp
	node browsertest/trailer-test.js build/browsertest-test/trailer.js $$(build/browsertest-test/trailer-script build/browsertest-test/trailer.js)

.PHONY: app-test
app-test:
	mkdir -p build/browsertest-test
	c++ -std=c++17 -O1 -Wall -Wextra -Iport/Source/WebKitLegacy/wiiu -Ipresent -o build/browsertest-test/app-script browsertest/app-script.cpp
	build/browsertest-test/app-script build/browsertest-test/app.js build/browsertest-test/app-keys.json
	node browsertest/app-test.js build/browsertest-test/app.js build/browsertest-test/app-keys.json

.PHONY: lifecycle-test
lifecycle-test:
	mkdir -p build/browsertest-test
	c++ -std=c++17 -O1 -Wall -Wextra -Iport/Source/WebKitLegacy/wiiu -o build/browsertest-test/lifecycle-script browsertest/lifecycle-script.cpp
	build/browsertest-test/lifecycle-script build/browsertest-test/lifecycle.js
	node browsertest/lifecycle-test.js build/browsertest-test/lifecycle.js
# The script that gives window.wiiu its videoplayer, run on the Mac against a stand-in for the app's
# native function. Needs node.
.PHONY: videomode-test
videomode-test:
	mkdir -p build/browsertest-test
	c++ -std=c++17 -O1 -Wall -Wextra -Iport/Source/WebKitLegacy/wiiu -o build/browsertest-test/videomode-script browsertest/videomode-script.cpp
	build/browsertest-test/videomode-script build/browsertest-test/videomode.js
	node browsertest/videomode-test.js build/browsertest-test/videomode.js

# window.wiiu.discovery's service on the Mac: fakes for the run loop and a loopback responder.
.PHONY: discovery-test
discovery-test:
	mkdir -p build/browsertest-test
	c++ -std=c++17 -O1 -Wall -Wextra -pthread -Iport/Source/WebKitLegacy/wiiu -o build/browsertest-test/discovery-test \
		browsertest/discovery-test.cpp port/Source/WebKitLegacy/wiiu/Discovery.cpp
	build/browsertest-test/discovery-test

.PHONY: trust-folder-test
trust-folder-test:
	mkdir -p build/browsertest-test
	c++ -std=c++17 -O1 -Wall -Wextra -Iport/Source/WebKitLegacy/wiiu -o build/browsertest-test/trust-folder-test browsertest/trust-folder-test.cpp
	build/browsertest-test/trust-folder-test

.PHONY: wake-bridge-test
wake-bridge-test:
	mkdir -p build/browsertest-test
	c++ -std=c++17 -O1 -Wall -Wextra -Iport/Source/WebKitLegacy/wiiu -o build/browsertest-test/wake-script browsertest/wake-script.cpp
	build/browsertest-test/wake-script build/browsertest-test/wake.js
	node browsertest/wake-test.js build/browsertest-test/wake.js

.PHONY: community-bridge-test
community-bridge-test:
	mkdir -p build/browsertest-test
	c++ -std=c++17 -O1 -Wall -Wextra -Iport/Source/WebKitLegacy/wiiu -o build/browsertest-test/community-script browsertest/community-script.cpp
	build/browsertest-test/community-script build/browsertest-test/community.js
	node browsertest/community-bridge-test.js build/browsertest-test/community.js

.PHONY: wake-host-test
# Mac only: Bridge.cpp, less its WebKit.h include, against the Mac's own JavaScriptCore.
wake-host-test:
	mkdir -p build/browsertest-test
	grep -v '#include "WebKit.h"' port/Source/WebKitLegacy/wiiu/Bridge.cpp > build/browsertest-test/BridgeHost.cpp
	c++ -std=c++17 -O1 -Wall -Wextra -Iport/Source/WebKitLegacy/wiiu -Ibrowsertest -o build/browsertest-test/wake-host-test \
		browsertest/wake-host-test.cpp build/browsertest-test/BridgeHost.cpp port/Source/WebKitLegacy/wiiu/Wake.cpp \
		port/Source/WebKitLegacy/wiiu/Community.cpp port/Source/WebKitLegacy/wiiu/CommunityJpeg.cpp port/Source/WebKitLegacy/wiiu/CommunityFormat.cpp port/Source/WebKitLegacy/wiiu/Discovery.cpp -pthread -framework JavaScriptCore -framework CoreFoundation
	build/browsertest-test/wake-host-test

.PHONY: community-host-test
# Mac only: the same, with window.wiiu.community over the fake backend.
community-host-test:
	mkdir -p build/browsertest-test
	grep -v '#include "WebKit.h"' port/Source/WebKitLegacy/wiiu/Bridge.cpp > build/browsertest-test/BridgeHost.cpp
	c++ -std=c++17 -O1 -Wall -Wextra -Iport/Source/WebKitLegacy/wiiu -Ibrowsertest -o build/browsertest-test/community-host-test \
		browsertest/community-host-test.cpp build/browsertest-test/BridgeHost.cpp port/Source/WebKitLegacy/wiiu/Wake.cpp \
		port/Source/WebKitLegacy/wiiu/Community.cpp port/Source/WebKitLegacy/wiiu/CommunityJpeg.cpp port/Source/WebKitLegacy/wiiu/CommunityFormat.cpp port/Source/WebKitLegacy/wiiu/Discovery.cpp -pthread -lz -framework JavaScriptCore -framework CoreFoundation
	build/browsertest-test/community-host-test

.PHONY: bridge-host-test
bridge-host-test:
	mkdir -p build/browsertest-test
	grep -v '#include "WebKit.h"' port/Source/WebKitLegacy/wiiu/Bridge.cpp > build/browsertest-test/BridgeHost.cpp
	c++ -std=c++17 -O1 -Wall -Wextra -Iport/Source/WebKitLegacy/wiiu -Ibrowsertest -o build/browsertest-test/bridge-host-test \
		browsertest/bridge-host-test.cpp build/browsertest-test/BridgeHost.cpp port/Source/WebKitLegacy/wiiu/Wake.cpp \
		port/Source/WebKitLegacy/wiiu/Community.cpp port/Source/WebKitLegacy/wiiu/CommunityJpeg.cpp port/Source/WebKitLegacy/wiiu/CommunityFormat.cpp port/Source/WebKitLegacy/wiiu/Discovery.cpp -pthread -framework JavaScriptCore -framework CoreFoundation
	build/browsertest-test/bridge-host-test

.PHONY: gamepad-host-test
# Mac only: GamePadBinding.cpp, less its WebKit.h include, against the Mac's own JavaScriptCore.
gamepad-host-test:
	mkdir -p build/browsertest-test
	grep -v '#include "WebKit.h"' port/Source/WebKitLegacy/wiiu/GamePadBinding.cpp > build/browsertest-test/GamePadBindingHost.cpp
	c++ -std=c++17 -O1 -Wall -Wextra -Iport/Source/WebKitLegacy/wiiu -Ibrowsertest/host-stand-in -o build/browsertest-test/gamepad-host-test \
		browsertest/gamepad-host-test.cpp build/browsertest-test/GamePadBindingHost.cpp -framework JavaScriptCore -framework CoreFoundation
	build/browsertest-test/gamepad-host-test

.PHONY: wake-test
wake-test:
	mkdir -p build/browsertest-test
	c++ -std=c++17 -O1 -Wall -Wextra -pthread -Iport/Source/WebKitLegacy/wiiu -Ibrowsertest -o build/browsertest-test/wake-test \
		browsertest/wake-test.cpp port/Source/WebKitLegacy/wiiu/Wake.cpp port/Source/WebKitLegacy/wiiu/Discovery.cpp
	build/browsertest-test/wake-test

# window.wiiu.community's service against the fake backend, a fake clock and the environment, on the Mac.
.PHONY: community-test
community-test:
	mkdir -p build/browsertest-test
	c++ -std=c++17 -O1 -g -Wall -Wextra -Wshadow -fsanitize=address,undefined -pthread -Iport/Source/WebKitLegacy/wiiu -Ipresent -o build/browsertest-test/community-test \
		browsertest/community-test.cpp port/Source/WebKitLegacy/wiiu/Community.cpp port/Source/WebKitLegacy/wiiu/CommunityJpeg.cpp port/Source/WebKitLegacy/wiiu/CommunityFormat.cpp -lz
	LSAN_OPTIONS=suppressions=browsertest/community-test.lsan build/browsertest-test/community-test

# CommunityFormat's probes and builders, with the chip encoder's output and the system zlib, on the Mac.
.PHONY: community-format-test
community-format-test:
	mkdir -p build/browsertest-test
	c++ -std=c++17 -O1 -g -Wall -Wextra -Wshadow -fsanitize=address,undefined -Iport/Source/WebKitLegacy/wiiu -o build/browsertest-test/community-format-test \
		browsertest/community-format-test.cpp port/Source/WebKitLegacy/wiiu/CommunityFormat.cpp port/Source/WebKitLegacy/wiiu/CommunityJpeg.cpp -lz
	build/browsertest-test/community-format-test

# CommunityOlvJump's checks on a made-up payload and its read back through stand-in getters, on the Mac.
.PHONY: community-jump-test
community-jump-test:
	mkdir -p build/browsertest-test
	c++ -std=c++17 -O1 -g -Wall -Wextra -Wshadow -fsanitize=address,undefined -Iport/Source/WebKitLegacy/wiiu -o build/browsertest-test/community-jump-test \
		browsertest/community-jump-test.cpp
	build/browsertest-test/community-jump-test

# CommunityPlatform's capture permission, title context and revival helpers through stand-ins for
# coreinit's word and the title adapter, on the Mac.
.PHONY: community-platform-test
community-platform-test:
	mkdir -p build/browsertest-test
	c++ -std=c++17 -O1 -g -Wall -Wextra -Wshadow -fsanitize=address,undefined -Iport/Source/WebKitLegacy/wiiu -Ipresent -o build/browsertest-test/community-platform-test \
		browsertest/community-platform-test.cpp
	build/browsertest-test/community-platform-test

# Mac only: the chip JPEG community-test makes, decoded by sips and Pillow and set beside libjpeg's.
.PHONY: chip-roundtrip
chip-roundtrip: community-test
	mkdir -p build/browsertest-test/chip
	build/browsertest-test/community-test build/browsertest-test/chip >/dev/null
	python3 browsertest/chip-roundtrip.py build/browsertest-test/chip

.PHONY: browsertest
browsertest: webcore
	ninja -C $(WIIU) -j$(JOBS) WebKitLegacy
	cmake -G Ninja -S browsertest -B build/browsertest$(LLINT_SUFFIX) -DCMAKE_TOOLCHAIN_FILE=$(DEVKITPRO)/cmake/WiiU.cmake \
		-DENGINE_BUILD=$(abspath $(WIIU)) $(LAUNCHER)
	ninja -C build/browsertest$(LLINT_SUFFIX)

jsctest: wiiu
	ninja -C $(WIIU) -j$(JOBS) JavaScriptCore_CopyPrivateHeaders
	cmake -G Ninja -S jsctest -B build/jsctest$(LLINT_SUFFIX) -DCMAKE_TOOLCHAIN_FILE=$(DEVKITPRO)/cmake/WiiU.cmake \
		-DENGINE_BUILD=$(abspath $(WIIU)) -DJSCASES_EXPECTED_TEXT=$(if $(JSCASES_EXPECTED_TEXT),ON,OFF) $(LAUNCHER)
	ninja -C build/jsctest$(LLINT_SUFFIX)

# wut and FFmpeg from the deps, so it needs none of the engine built.
.PHONY: audiotest
audiotest:
	cmake -G Ninja -S audiotest -B build/audiotest -DCMAKE_TOOLCHAIN_FILE=$(DEVKITPRO)/cmake/WiiU.cmake $(LAUNCHER)
	ninja -C build/audiotest

# jsctest's bytecode cache files and sums, on the Mac.
.PHONY: jsctest-cache-test
jsctest-cache-test:
	mkdir -p build/jsctest-test
	c++ -std=c++17 -O1 -Wall -Wextra -Ijsctest -o build/jsctest-test/cachefile-test jsctest/cachefile-test.cpp jsctest/cachefile.cpp
	build/jsctest-test/cachefile-test

# The regexp JIT's codegen pool: setup, the tier line, the fallbacks to the interpreter and the write window, on
# the Mac, as a CLoop build and as an asm LLInt build.
.PHONY: codegen-pool-test
codegen-pool-test:
	mkdir -p build/codegen-pool-test
	c++ -std=c++20 -O1 -Wall -Wextra -pthread -DENABLE_C_LOOP=1 -Ijsctest/codegen-pool-stand-in -Iport/Source/JavaScriptCore/runtime -o build/codegen-pool-test/test jsctest/codegen-pool-test.cpp port/Source/JavaScriptCore/jit/ExecutableAllocatorWiiU.cpp
	build/codegen-pool-test/test
	c++ -std=c++20 -O1 -Wall -Wextra -pthread -Ijsctest/codegen-pool-stand-in -Iport/Source/JavaScriptCore/runtime -o build/codegen-pool-test/test-llint jsctest/codegen-pool-test.cpp port/Source/JavaScriptCore/jit/ExecutableAllocatorWiiU.cpp
	build/codegen-pool-test/test-llint

# The same pool in a JSC_JIT=1 build and in a JSC_DFG=1 build, with a VM on a second thread the way a
# Web Worker's is, and WEBKIT_JIT and WEBKIT_DFG each way.
.PHONY: codegen-pool-jit-test
codegen-pool-jit-test:
	mkdir -p build/codegen-pool-jit-test
	c++ -std=c++20 -O1 -Wall -Wextra -pthread -DENABLE_JIT=1 -Ijsctest/codegen-pool-stand-in -Iport/Source/JavaScriptCore/runtime -o build/codegen-pool-jit-test/test jsctest/codegen-pool-jit-test.cpp port/Source/JavaScriptCore/jit/ExecutableAllocatorWiiU.cpp
	build/codegen-pool-jit-test/test
	c++ -std=c++20 -O1 -Wall -Wextra -pthread -DENABLE_JIT=1 -DENABLE_DFG_JIT=1 -Ijsctest/codegen-pool-stand-in -Iport/Source/JavaScriptCore/runtime -o build/codegen-pool-jit-test/test-dfg jsctest/codegen-pool-jit-test.cpp port/Source/JavaScriptCore/jit/ExecutableAllocatorWiiU.cpp
	build/codegen-pool-jit-test/test-dfg

# jsctest's JSCTEST_APP_HEAP plan from WEBKIT_BLOCK_POOL and WEBKIT_JS_RAM_MIB, on the Mac.
.PHONY: jsctest-appheap-test
jsctest-appheap-test:
	mkdir -p build/jsctest-test
	c++ -std=c++17 -O1 -Wall -Wextra -Ijsctest -o build/jsctest-test/appheap-test jsctest/appheap-test.cpp
	build/jsctest-test/appheap-test

# jsctest's FPSCR lines and its IEEE verdict, on the Mac.
.PHONY: jsctest-fpscr-test
jsctest-fpscr-test:
	mkdir -p build/jsctest-test
	c++ -std=c++17 -O1 -Wall -Wextra -Ijsctest -o build/jsctest-test/fpscr-test jsctest/fpscr-test.cpp
	build/jsctest-test/fpscr-test

# jsctest's regexp cases comparison and its report lines, on the Mac.
.PHONY: jsctest-regexp-test
jsctest-regexp-test:
	mkdir -p build/jsctest-test
	c++ -std=c++17 -O1 -Wall -Wextra -Ijsctest -o build/jsctest-test/regexp-compare-test jsctest/regexp-compare-test.cpp
	build/jsctest-test/regexp-compare-test

# The cases through macOS's own jsc (regexp JIT) against the reference, a wrong reference failing,
# and its interpreter failing on the case-insensitive U+017F, U+0130 and U+0131 patterns. Needs a Mac.
.PHONY: jsctest-regexp-mac
jsctest-regexp-mac:
	jsctest/regexp/run-mac.sh

# The language features behind JavaScriptCore options, through the CLoop jsc that `make native`
# builds, with the engine's defaults and with the env.txt opt-ins. Needs a Mac and that build.
.PHONY: jsctest-features-mac
jsctest-features-mac:
	jsctest/features-mac.sh $(NATIVE)/bin/jsc

# jsctest's JS cases comparison and its report lines, and the cases as the build embeds it, on the
# Mac.
.PHONY: jsctest-jscases-test
jsctest-jscases-test:
	mkdir -p build/jsctest-test
	c++ -std=c++17 -O1 -Wall -Wextra -Ijsctest -o build/jsctest-test/jscases-compare-test jsctest/jscases-compare-test.cpp
	build/jsctest-test/jscases-compare-test
	cmake -DJSCASES_CPP=build/jsctest-test/js-cases.cpp -P jsctest/jscases/embed.cmake
	c++ -std=c++17 -O1 -Wall -Wextra -Ijsctest -o build/jsctest-test/jscases-embed-test jsctest/jscases-embed-test.cpp build/jsctest-test/js-cases.cpp
	build/jsctest-test/jscases-embed-test jsctest/jscases

# The watchdog's reading of where a static variable is from the code that uses it, on the Mac.
.PHONY: jsctest-anchor-test
jsctest-anchor-test:
	mkdir -p build/jsctest-test
	c++ -std=c++17 -O1 -Wall -Wextra -Ijsctest -o build/jsctest-test/codeanchor-test jsctest/codeanchor-test.cpp
	build/jsctest-test/codeanchor-test

# The cases through macOS's own jsc with the JIT off, on and at low thresholds against the
# reference, and a wrong reference failing. Needs a Mac.
.PHONY: jsctest-jscases-mac
jsctest-jscases-mac:
	jsctest/jscases/run-mac.sh

# wut and nothing else, so it needs none of the engine built.
.PHONY: codegentest
codegentest:
	cmake -G Ninja -S codegentest -B build/codegentest -DCMAKE_TOOLCHAIN_FILE=$(DEVKITPRO)/cmake/WiiU.cmake $(LAUNCHER)
	ninja -C build/codegentest

# wut and nothing else, so it needs none of the engine built.
.PHONY: entropytest
entropytest:
	cmake -G Ninja -S entropytest -B build/entropytest -DCMAKE_TOOLCHAIN_FILE=$(DEVKITPRO)/cmake/WiiU.cmake $(LAUNCHER)
	ninja -C build/entropytest

.PHONY: clocktest
clocktest: deps
	cmake -G Ninja -S clocktest -B build/clocktest -DCMAKE_TOOLCHAIN_FILE=$(DEVKITPRO)/cmake/WiiU.cmake $(LAUNCHER)
	ninja -C build/clocktest

.PHONY: clockdst
clockdst: deps
	cmake -G Ninja -S clockdst -B build/clockdst -DCMAKE_TOOLCHAIN_FILE=$(DEVKITPRO)/cmake/WiiU.cmake $(LAUNCHER)
	ninja -C build/clockdst

.PHONY: clockmalloc
clockmalloc: deps
	cmake -G Ninja -S clockmalloc -B build/clockmalloc -DCMAKE_TOOLCHAIN_FILE=$(DEVKITPRO)/cmake/WiiU.cmake $(LAUNCHER)
	ninja -C build/clockmalloc

.PHONY: entropytest-v2
entropytest-v2: deps
	cmake -G Ninja -S entropytest-v2 -B build/entropytest-v2 -DCMAKE_TOOLCHAIN_FILE=$(DEVKITPRO)/cmake/WiiU.cmake $(LAUNCHER)
	ninja -C build/entropytest-v2

# wut and nothing else, so it needs none of the engine built.
.PHONY: sockettest
sockettest:
	cmake -G Ninja -S sockettest -B build/sockettest -DCMAKE_TOOLCHAIN_FILE=$(DEVKITPRO)/cmake/WiiU.cmake $(LAUNCHER)
	ninja -C build/sockettest

# wut and nothing else, so it needs none of the engine built.
.PHONY: fstest
fstest:
	cmake -G Ninja -S fstest -B build/fstest -DCMAKE_TOOLCHAIN_FILE=$(DEVKITPRO)/cmake/WiiU.cmake $(LAUNCHER)
	ninja -C build/fstest

# wut and nothing else, so it needs none of the engine built.
.PHONY: kpadtest
kpadtest:
	cmake -G Ninja -S kpadtest -B build/kpadtest -DCMAKE_TOOLCHAIN_FILE=$(DEVKITPRO)/cmake/WiiU.cmake $(LAUNCHER)
	ninja -C build/kpadtest

# FFmpeg's Vorbis decoder from build/deps-wiiu and the media layer's AudioOutput and ThreadWatch.
.PHONY: audioprobe
audioprobe:
	cmake -G Ninja -S audioprobe -B build/audioprobe -DCMAKE_TOOLCHAIN_FILE=$(DEVKITPRO)/cmake/WiiU.cmake $(LAUNCHER)
	ninja -C build/audioprobe

# audioprobe's ring, rebuffer rule, statistics and AES-CTR counter, on the Mac.
AUDIOPROBE := build/audioprobe-test

.PHONY: audioprobe-test
audioprobe-test: audioprobe/probe-test.cpp audioprobe/Probe.h
	mkdir -p $(AUDIOPROBE)
	c++ -std=c++17 -O1 -Wall -Wextra -Iaudioprobe -o $(AUDIOPROBE)/probe-test audioprobe/probe-test.cpp
	$(AUDIOPROBE)/probe-test

# wut and libwiiucompat, one log line per row of the POSIX status page.
.PHONY: posixprobe
posixprobe: deps
	cmake -G Ninja -S posixprobe -B build/posixprobe -DCMAKE_TOOLCHAIN_FILE=$(DEVKITPRO)/cmake/WiiU.cmake $(LAUNCHER)
	ninja -C build/posixprobe

# posixprobe's rows against the Mac's libc. Compares row and status with expected/mac.txt.
POSIXPROBE := build/posixprobe-test

.PHONY: posixprobe-test
posixprobe-test: posixprobe/Rows.cpp posixprobe/calls.txt posixprobe/mac-main.cpp posixprobe/Probe.h posixprobe/compare.py posixprobe/expected/mac.txt
	rm -rf $(POSIXPROBE)
	mkdir -p $(POSIXPROBE)
	grep '^[a-z]' posixprobe/calls.txt | awk 'BEGIN { print "struct LinkEntry { const char* name; const void* present; };" } { print "extern void " $$1 "() __attribute__((weak_import));" } END { print "const struct LinkEntry posixprobeLinkTable[] = {" } ' > $(POSIXPROBE)/Link.c
	grep '^[a-z]' posixprobe/calls.txt | awk '{ print "    { \"" $$1 "\", (const void*)&" $$1 " }," } END { print "    { 0, 0 }\n};" }' >> $(POSIXPROBE)/Link.c
	cc -O1 -Wall -Wextra -c -o $(POSIXPROBE)/Link.o $(POSIXPROBE)/Link.c
	c++ -std=c++17 -O1 -Wall -Wextra -pthread -Wl,-undefined,dynamic_lookup -Iposixprobe -o $(POSIXPROBE)/posixprobe-mac posixprobe/Rows.cpp posixprobe/mac-main.cpp $(POSIXPROBE)/Link.o
	$(POSIXPROBE)/posixprobe-mac $(POSIXPROBE)/work $(POSIXPROBE)/results.txt > /dev/null
	python3 posixprobe/compare.py $(POSIXPROBE)/results.txt posixprobe/expected/mac.txt

# wut and present/WiimoteInput.cpp, nothing else.
.PHONY: wiimotetest
wiimotetest:
	cmake -G Ninja -S wiimotetest -B build/wiimotetest -DCMAKE_TOOLCHAIN_FILE=$(DEVKITPRO)/cmake/WiiU.cmake $(LAUNCHER)
	ninja -C build/wiimotetest

# wut and libmocha, nothing else.
.PHONY: miifiles
miifiles:
	cmake -G Ninja -S miifiles -B build/miifiles -DCMAKE_TOOLCHAIN_FILE=$(DEVKITPRO)/cmake/WiiU.cmake $(LAUNCHER)
	ninja -C build/miifiles

# wut and the Discovery service, nothing else.
# redditprobe's analysis code on the Mac, over fixtures written from the formats.
.PHONY: redditprobe-test
redditprobe-test:
	mkdir -p build/browsertest-test
	c++ -std=c++17 -O1 -Wall -Wextra -o build/browsertest-test/redditprobe-test \
		redditprobe/analysis-test.cpp redditprobe/Analysis.cpp
	build/browsertest-test/redditprobe-test
	c++ -std=c++17 -O1 -Wall -Wextra -o build/browsertest-test/redditprobe-variants-test \
		redditprobe/variants-test.cpp redditprobe/Variants.cpp redditprobe/Analysis.cpp
	build/browsertest-test/redditprobe-variants-test
	c++ -std=c++17 -O1 -Wall -Wextra -o build/browsertest-test/redditprobe-three-test \
		redditprobe/three-test.cpp redditprobe/Three.cpp redditprobe/Analysis.cpp
	build/browsertest-test/redditprobe-three-test

.PHONY: redditprobe
redditprobe:
	cmake -G Ninja -S redditprobe -B build/redditprobe -DCMAKE_TOOLCHAIN_FILE=$(DEVKITPRO)/cmake/WiiU.cmake $(LAUNCHER)
	ninja -C build/redditprobe

.PHONY: discoverytest
discoverytest:
	cmake -G Ninja -S discoverytest -B build/discoverytest -DCMAKE_TOOLCHAIN_FILE=$(DEVKITPRO)/cmake/WiiU.cmake $(LAUNCHER)
	ninja -C build/discoverytest

.PHONY: miifiles-oma-test
miifiles-oma-test:
	mkdir -p build/miifiles-test
	c++ -std=c++17 -O1 -g -Wall -Wextra -fsanitize=address,undefined -o build/miifiles-test/oma-test miifiles/oma-test.cpp -lz
	build/miifiles-test/oma-test

# wut, libmocha and zlib, the screen and the audio output, nothing of WebKit's.
.PHONY: assetstest
assetstest:
	cmake -G Ninja -S assetstest -B build/assetstest -DCMAKE_TOOLCHAIN_FILE=$(DEVKITPRO)/cmake/WiiU.cmake $(LAUNCHER)
	ninja -C build/assetstest

NATIVE_ASSETS_SOURCES := present/NativeAssets.cpp present/AssetPack.cpp present/SoundArchive.cpp

.PHONY: native-assets-test
native-assets-test:
	mkdir -p build/native-assets-test
	c++ -std=c++17 -O1 -g -Wall -Wextra -fsanitize=address,undefined -Ipresent -o build/native-assets-test/native-assets-test \
		present/native-assets-test.cpp $(NATIVE_ASSETS_SOURCES) -lz
	build/native-assets-test/native-assets-test

# Needs the title's files, so it stays out of CI. TITLES holds 1001210a/content the way the
# console's 00050030 folder does. The packed side is laid out from reference/ the way Biscotti Web's
# content is, with sounds.bin made by the kit's sound_pack.py.
NATIVE_ASSETS_CHECK := build/native-assets-check
KIT := ../reference/browser-ui
.PHONY: native-assets-real-check
native-assets-real-check:
	@test -n "$(TITLES)" || { echo "usage: make native-assets-real-check TITLES=<folder holding 1001210a/content>"; exit 2; }
	rm -rf $(NATIVE_ASSETS_CHECK)/packed
	mkdir -p $(NATIVE_ASSETS_CHECK)/packed/ui $(NATIVE_ASSETS_CHECK)/packed/browser $(NATIVE_ASSETS_CHECK)/packed/mediaplayer
	ln -s $(abspath $(KIT)/vendor/layouts) $(NATIVE_ASSETS_CHECK)/packed/ui/layouts
	cp $(KIT)/vendor/browser/Skin.dat $(KIT)/vendor/browser/UserCss.dat $(KIT)/vendor/browser/error.html $(NATIVE_ASSETS_CHECK)/packed/browser/
	cp "$(KIT)/vendor/layouts/BmStartPage/timg/DummyFavicon^o.png" $(NATIVE_ASSETS_CHECK)/packed/browser/DummyFavicon.png
	cp $(KIT)/../browser-player-ui/vendor/mediaplayer/AudioOnly.gtx $(NATIVE_ASSETS_CHECK)/packed/mediaplayer/
	python3 $(KIT)/tools/sound_pack.py $(KIT)/vendor/sound/wiiu_surf.bfsar $(NATIVE_ASSETS_CHECK)/packed/browser/sounds.bin
	c++ -std=c++17 -O1 -g -Wall -Wextra -fsanitize=address,undefined -Ipresent -o $(NATIVE_ASSETS_CHECK)/native-assets-check \
		present/native-assets-check.cpp $(NATIVE_ASSETS_SOURCES) -lz
	$(NATIVE_ASSETS_CHECK)/native-assets-check "$(TITLES)" $(NATIVE_ASSETS_CHECK)/packed

# fstest's tables from a sample results.txt, compared with the tables it should give, on the Mac.
.PHONY: fstest-table-test
fstest-table-test:
	python3 fstest/results-table.py --self-test

playertest: deps
	cmake -G Ninja -S playertest -B build/playertest -DCMAKE_TOOLCHAIN_FILE=$(DEVKITPRO)/cmake/WiiU.cmake $(LAUNCHER)
	ninja -C build/playertest

vodtest: deps
	cmake -G Ninja -S vodtest -B build/vodtest -DCMAKE_TOOLCHAIN_FILE=$(DEVKITPRO)/cmake/WiiU.cmake $(LAUNCHER)
	ninja -C build/vodtest

screentest: deps
	cmake -G Ninja -S screentest -B build/screentest -DCMAKE_TOOLCHAIN_FILE=$(DEVKITPRO)/cmake/WiiU.cmake $(LAUNCHER)
	ninja -C build/screentest

texmaptest: webcore
	ninja -C $(WIIU) -j$(JOBS) WebKitLegacy
	cmake -G Ninja -S texmaptest -B build/texmaptest -DCMAKE_TOOLCHAIN_FILE=$(DEVKITPRO)/cmake/WiiU.cmake $(LAUNCHER)
	ninja -C build/texmaptest

# wut and nothing else, so it needs none of the engine built.
atomictest:
	cmake -G Ninja -S atomictest -B build/atomictest -DCMAKE_TOOLCHAIN_FILE=$(DEVKITPRO)/cmake/WiiU.cmake $(LAUNCHER)
	ninja -C build/atomictest

# Links build/deps-wiiu and nothing of the engine, so it needs make deps or a copy of the prefix,
# and no engine build.
painttest:
	cmake -G Ninja -S painttest -B build/painttest -DCMAKE_TOOLCHAIN_FILE=$(DEVKITPRO)/cmake/WiiU.cmake $(LAUNCHER)
	ninja -C build/painttest

# The same main.cpp against the Cairo and FreeType pkg-config finds, pinning left out. It checks the
# harness and Cairo's locking, not Espresso.
painttest-tsan:
	mkdir -p build/painttest-tsan
	c++ -std=c++17 -O1 -g -fsanitize=thread -Wall $$(pkg-config --cflags cairo freetype2) -o build/painttest-tsan/painttest \
		painttest/main.cpp $$(pkg-config --libs cairo freetype2)
	cd build/painttest-tsan && $(TSAN_RUN) ./painttest

# painttest's harness on the Mac with its own verdict checked: a clean run exits 0, and a run with
# one tile wrong in a pass before the last exits 1 and names that pass.
painttest-verdict:
	mkdir -p build/painttest-verdict
	c++ -std=c++17 -O2 -Wall $$(pkg-config --cflags cairo freetype2) -o build/painttest-verdict/painttest \
		painttest/main.cpp $$(pkg-config --libs cairo freetype2)
	c++ -std=c++17 -O2 -Wall -DPAINTTEST_CORRUPT_PASS=1 $$(pkg-config --cflags cairo freetype2) -o build/painttest-verdict/painttest-corrupt \
		painttest/main.cpp $$(pkg-config --libs cairo freetype2)
	cd build/painttest-verdict && ./painttest > clean.txt
	cd build/painttest-verdict && if ./painttest-corrupt > corrupt.txt; then echo "painttest-verdict: a wrong pass exited 0"; exit 1; fi
	grep -q "(pass 1 tile 0)" build/painttest-verdict/painttest-results.txt
	@echo "painttest-verdict: ok"

# The paint workers' tuner, breaker and job queue with a fake clock, and the queue again under
# ThreadSanitizer. Plain C++, so CI runs the first.
PAINT_POLICY := build/paint-policy
PAINT_POLICY_SOURCES := texmaptest/policy-test.cpp port/Source/WebCore/platform/graphics/wiiu/PaintPolicyWiiU.h

paint-policy-test: $(PAINT_POLICY_SOURCES)
	mkdir -p $(PAINT_POLICY)
	c++ -std=c++17 -O1 -Wall -Wextra -Iport/Source/WebCore/platform/graphics/wiiu -o $(PAINT_POLICY)/policy-test \
		texmaptest/policy-test.cpp -lpthread
	$(PAINT_POLICY)/policy-test

paint-policy-tsan: $(PAINT_POLICY_SOURCES)
	mkdir -p $(PAINT_POLICY)
	c++ -std=c++17 -O1 -g -fsanitize=thread -Wall -Iport/Source/WebCore/platform/graphics/wiiu -o $(PAINT_POLICY)/policy-tsan \
		texmaptest/policy-test.cpp
	$(TSAN_RUN) $(PAINT_POLICY)/policy-tsan --queue

# The GamePad's tight mode feeder on the Mac, with recorded button sequences and touches, the touch
# track's filter and lift speed with synthetic stylus traces, the replay tool that runs a trace
# through all of it, and the gesture layer on the same traces.
GAMEPAD_FEEDER := build/gamepad-feeder
GAMEPAD_HEADERS := present/GamePadInput.h present/GamePadTouch.h present/TouchVelocity.h

gamepad-feeder-test: present/gamepad-feeder-test.cpp $(GAMEPAD_HEADERS)
	mkdir -p $(GAMEPAD_FEEDER)
	c++ -std=c++17 -O1 -Wall -Wextra -Ipresent -o $(GAMEPAD_FEEDER)/gamepad-feeder-test present/gamepad-feeder-test.cpp
	$(GAMEPAD_FEEDER)/gamepad-feeder-test

gamepad-touch-test: present/gamepad-touch-test.cpp present/TouchTraces.h $(GAMEPAD_HEADERS)
	mkdir -p $(GAMEPAD_FEEDER)
	c++ -std=c++17 -O1 -Wall -Wextra -Ipresent -o $(GAMEPAD_FEEDER)/gamepad-touch-test present/gamepad-touch-test.cpp
	$(GAMEPAD_FEEDER)/gamepad-touch-test

gamepad-controls-test: present/gamepad-controls-test.cpp present/GamePadControls.h $(GAMEPAD_HEADERS)
	mkdir -p $(GAMEPAD_FEEDER)
	c++ -std=c++17 -O1 -Wall -Wextra -Ipresent -o $(GAMEPAD_FEEDER)/gamepad-controls-test present/gamepad-controls-test.cpp
	$(GAMEPAD_FEEDER)/gamepad-controls-test

gamepad-golden-test: present/gamepad-golden-test.cpp present/TouchTraces.h ../reference/tools/gesture-battery/stock-release.csv $(GAMEPAD_HEADERS)
	mkdir -p $(GAMEPAD_FEEDER)
	c++ -std=c++17 -O1 -Wall -Wextra -Ipresent -o $(GAMEPAD_FEEDER)/gamepad-golden-test present/gamepad-golden-test.cpp
	$(GAMEPAD_FEEDER)/gamepad-golden-test ../reference/tools/gesture-battery/stock-release.csv

gamepad-gesture-test: present/gamepad-gesture-test.cpp present/GamePadGestures.h present/PageGestures.h present/TouchTraces.h $(GAMEPAD_HEADERS)
	mkdir -p $(GAMEPAD_FEEDER)
	c++ -std=c++17 -O1 -Wall -Wextra -Ipresent -Iport/Source/WebKitLegacy/wiiu -o $(GAMEPAD_FEEDER)/gamepad-gesture-test present/gamepad-gesture-test.cpp
	$(GAMEPAD_FEEDER)/gamepad-gesture-test

gamepad-replay: present/gamepad-replay.cpp present/TouchTraces.h $(GAMEPAD_HEADERS)
	mkdir -p $(GAMEPAD_FEEDER)
	c++ -std=c++17 -O1 -Wall -Wextra -Ipresent -o $(GAMEPAD_FEEDER)/gamepad-replay present/gamepad-replay.cpp
	$(GAMEPAD_FEEDER)/gamepad-replay --all --reps 5

# Wii Remotes, Nunchuks, Classic and Pro Controllers turned into actions, pointer and connection
# changes, from sample streams shaped like kpadtest's console runs.
WIIMOTE_LOGIC := build/wiimote-logic

wiimote-logic-test: present/wiimote-logic-test.cpp present/WiimoteLogic.h present/WiimoteMaps.h present/WiimoteRumble.h \
		present/WiimoteMotion.h
	mkdir -p $(WIIMOTE_LOGIC)
	c++ -std=c++17 -O1 -Wall -Wextra -Ipresent -o $(WIIMOTE_LOGIC)/wiimote-logic-test present/wiimote-logic-test.cpp
	$(WIIMOTE_LOGIC)/wiimote-logic-test

# The reader around that logic, against a fake KPAD behind WiimoteHardware.
WIIMOTE_INPUT := build/wiimote-input

wiimote-input-test: present/wiimote-input-test.cpp present/WiimoteReader.h present/WiimoteLogic.h present/WiimoteMaps.h \
		present/WiimoteRumble.h present/WiimoteMotion.h present/WiimoteCursor.h
	mkdir -p $(WIIMOTE_INPUT)
	c++ -std=c++17 -O1 -g -Wall -Wextra -Wshadow -pthread -fsanitize=address,undefined -Ipresent \
		-o $(WIIMOTE_INPUT)/wiimote-input-test present/wiimote-input-test.cpp
	$(WIIMOTE_INPUT)/wiimote-input-test

# The remote's motor: pulses, the gate and hover targets on a fake clock.
WIIMOTE_RUMBLE := build/wiimote-rumble

wiimote-keyboard-test: present/wiimote-keyboard-test.cpp present/WiimoteKeyboardSamples.h present/WiimoteMaps.h
	mkdir -p build/wiimote-keyboard
	c++ -std=c++17 -O1 -g -Wall -Wextra -Wshadow -fsanitize=address,undefined -Ipresent \
		-o build/wiimote-keyboard/wiimote-keyboard-test present/wiimote-keyboard-test.cpp
	build/wiimote-keyboard/wiimote-keyboard-test

wiimote-rumble-test: present/wiimote-rumble-test.cpp present/WiimoteRumble.h
	mkdir -p $(WIIMOTE_RUMBLE)
	c++ -std=c++17 -O1 -g -Wall -Wextra -Wshadow -fsanitize=address,undefined -Ipresent \
		-o $(WIIMOTE_RUMBLE)/wiimote-rumble-test present/wiimote-rumble-test.cpp
	$(WIIMOTE_RUMBLE)/wiimote-rumble-test

# The remote's speaker: turning on, the pump's packets, HOME, drops and mutes on a fake clock.
WIIMOTE_SPEAKER := build/wiimote-speaker

wiimote-speaker-test: present/wiimote-speaker-test.cpp present/WiimoteSpeaker.h present/page-remotes-test.cpp present/PageRemotes.h
	mkdir -p $(WIIMOTE_SPEAKER)
	c++ -std=c++17 -O1 -g -Wall -Wextra -Wshadow -fsanitize=address,undefined -Ipresent \
		-o $(WIIMOTE_SPEAKER)/wiimote-speaker-test present/wiimote-speaker-test.cpp
	$(WIIMOTE_SPEAKER)/wiimote-speaker-test
	c++ -std=c++17 -O1 -g -Wall -Wextra -Wshadow -fsanitize=address,undefined -Ipresent -Iport/Source/WebKitLegacy/wiiu \
		-o $(WIIMOTE_SPEAKER)/page-remotes-test present/page-remotes-test.cpp
	$(WIIMOTE_SPEAKER)/page-remotes-test
# The hand cursors' looks and pieces, the gyro pointer hold and tilt scrolling, on a fake clock.
WIIMOTE_CURSOR := build/wiimote-cursor

wiimote-cursor-test: present/wiimote-cursor-test.cpp present/WiimoteCursor.h present/WiimoteMotion.h present/WiimoteLogic.h \
		present/WiimoteMaps.h present/WiimoteRumble.h
	mkdir -p $(WIIMOTE_CURSOR)
	c++ -std=c++17 -O1 -g -Wall -Wextra -Wshadow -fsanitize=address,undefined -Ipresent \
		-o $(WIIMOTE_CURSOR)/wiimote-cursor-test present/wiimote-cursor-test.cpp
	$(WIIMOTE_CURSOR)/wiimote-cursor-test

# The remotes driving a page and the calibration screen's logic, over a stand-in View.
WIIMOTE_PAGE := build/wiimote-page

wiimote-page-test: present/wiimote-page-test.cpp present/WiimotePage.h present/WiimoteCalibrate.h present/WiimoteLogic.h \
		present/WiimoteMaps.h present/WiimoteRumble.h present/WiimoteMotion.h present/GamePadControls.h present/Idle.h
	mkdir -p $(WIIMOTE_PAGE)
	c++ -std=c++17 -O1 -g -Wall -Wextra -Wshadow -fsanitize=address,undefined -Ipresent -Iport/Source/WebKitLegacy/wiiu \
		-o $(WIIMOTE_PAGE)/wiimote-page-test present/wiimote-page-test.cpp
	$(WIIMOTE_PAGE)/wiimote-page-test

CALIBRATION_FILE := build/calibration-file

calibration-file-test: present/calibration-file-test.cpp present/CalibrationFile.h present/CardFile.h port/Source/WebKitLegacy/wiiu/ReplacementFiles.h
	mkdir -p $(CALIBRATION_FILE)
	c++ -std=c++17 -O1 -g -Wall -Wextra -Wshadow -fsanitize=address,undefined -Ipresent -Iport/Source/WebKitLegacy/wiiu \
		-o $(CALIBRATION_FILE)/calibration-file-test present/calibration-file-test.cpp
	$(CALIBRATION_FILE)/calibration-file-test

# CardFile.h on a temp folder. No sanitizers: the test puts its own read, write, fsync and FILE*
# calls in front of the C library's.
CARD_FILE := build/card-file

card-file-test: present/card-file-test.cpp present/CardFile.h port/Source/WebKitLegacy/wiiu/ReplacementFiles.h
	mkdir -p $(CARD_FILE)
	c++ -std=c++17 -O1 -g -Wall -Wextra -Wshadow -Werror -Ipresent -Iport/Source/WebKitLegacy/wiiu \
		-o $(CARD_FILE)/card-file-test present/card-file-test.cpp
	$(CARD_FILE)/card-file-test

WIIMOTE_CHAIN := build/wiimote-chain

wiimote-chain-test: present/wiimote-chain-test.cpp wiimotetest/PressPrompts.h present/WiimotePage.h present/WiimoteLogic.h present/WiimoteMaps.h \
		present/WiimoteRumble.h present/WiimoteMotion.h present/GamePadControls.h present/Idle.h
	mkdir -p $(WIIMOTE_CHAIN)
	c++ -std=c++17 -O1 -g -Wall -Wextra -Wshadow -fsanitize=address,undefined -Ipresent -Iwiimotetest -Iport/Source/WebKitLegacy/wiiu \
		-o $(WIIMOTE_CHAIN)/wiimote-chain-test present/wiimote-chain-test.cpp
	$(WIIMOTE_CHAIN)/wiimote-chain-test

# The heartbeat board: each core's line, late cores, stopped threads and HOME on a fake clock.
HEARTBEAT := build/heartbeat

heartbeat-test: present/heartbeat-test.cpp present/HeartbeatBoard.h
	mkdir -p $(HEARTBEAT)
	c++ -std=c++17 -O1 -g -Wall -Wextra -Wshadow -pthread -fsanitize=address,undefined -Ipresent \
		-o $(HEARTBEAT)/heartbeat-test present/heartbeat-test.cpp
	$(HEARTBEAT)/heartbeat-test

# The console files of the reader and its probe app through devkitPPC's compiler, -fsyntax-only.
wiimote-syntax:
	sh present/wiimote-syntax.sh

# ProcUI's release and acquire as the changes the engine thread takes, against a stand-in callback source.
FOREGROUND := build/foreground

foreground-test: present/foreground-test.cpp present/Foreground.h
	mkdir -p $(FOREGROUND)
	c++ -std=c++17 -O1 -g -Wall -Wextra -pthread -fsanitize=address,undefined -Ipresent -o $(FOREGROUND)/foreground-test present/foreground-test.cpp
	$(FOREGROUND)/foreground-test

foreground-tsan: present/foreground-test.cpp present/Foreground.h
	mkdir -p $(FOREGROUND)
	c++ -std=c++17 -O0 -g -Wall -Wextra -pthread -fsanitize=thread -Ipresent -o $(FOREGROUND)/foreground-tsan present/foreground-test.cpp
	$(TSAN_RUN) $(FOREGROUND)/foreground-tsan

# The gate the Wii Remote and GamePad reader threads wait on while HOME has the foreground.
PARKGATE := build/park-gate

park-gate-test: present/park-gate-test.cpp present/ParkGate.h
	mkdir -p $(PARKGATE)
	c++ -std=c++17 -O1 -Wall -Wextra -pthread -Ipresent -o $(PARKGATE)/park-gate-test present/park-gate-test.cpp
	$(PARKGATE)/park-gate-test

# The bounded waits Screen's release and the apps' exits use, against a lock another thread holds
# and a thread that doesn't end, plain and under AddressSanitizer and ThreadSanitizer.
BOUNDEDWAIT := build/bounded-wait

.PHONY: bounded-wait-test
bounded-wait-test: present/bounded-wait-test.cpp present/BoundedWait.h
	mkdir -p $(BOUNDEDWAIT)
	c++ -std=c++17 -O1 -Wall -Wextra -Werror -pthread -Ipresent -o $(BOUNDEDWAIT)/bounded-wait-test present/bounded-wait-test.cpp
	$(BOUNDEDWAIT)/bounded-wait-test
	c++ -std=c++17 -O1 -g -Wall -Wextra -Werror -pthread -fsanitize=address,undefined -Ipresent -o $(BOUNDEDWAIT)/bounded-wait-asan present/bounded-wait-test.cpp
	$(BOUNDEDWAIT)/bounded-wait-asan
	c++ -std=c++17 -O1 -g -Wall -Wextra -Werror -pthread -fsanitize=thread -Ipresent -o $(BOUNDEDWAIT)/bounded-wait-tsan present/bounded-wait-test.cpp
	$(TSAN_RUN) $(BOUNDEDWAIT)/bounded-wait-tsan
	python3 webtest/shutdown-test.py

# The env switch reader, the address cuts and the load line's repeat check the apps' engine threads share.
ENGINESUPPORT := build/engine-support

.PHONY: engine-support-test
engine-support-test: present/engine-support-test.cpp present/EngineSupport.h
	mkdir -p $(ENGINESUPPORT)
	c++ -std=c++17 -O1 -Wall -Wextra -Werror -Ipresent -o $(ENGINESUPPORT)/engine-support-test present/engine-support-test.cpp
	$(ENGINESUPPORT)/engine-support-test

# Whether an engine thread's pass paints and how long it sleeps (BISCOTTI_IDLE_SKIP), the mode line and the input-sliced sleep.
LOOPPACING := build/loop-pacing

.PHONY: loop-pacing-test
loop-pacing-test: present/loop-pacing-test.cpp present/LoopPacing.h
	mkdir -p $(LOOPPACING)
	c++ -std=c++17 -O1 -Wall -Wextra -Werror -Ipresent -o $(LOOPPACING)/loop-pacing-test present/loop-pacing-test.cpp
	$(LOOPPACING)/loop-pacing-test

# The TV buffer each scan mode and PRESENT_TV_1080P get, and the video box on 1280x720 and 1920x1080.
TVBUFFER := build/tv-buffer

.PHONY: tv-buffer-test
tv-buffer-test: present/tv-buffer-test.cpp present/TvBuffer.h
	mkdir -p $(TVBUFFER)
	c++ -std=c++17 -O1 -Wall -Wextra -Werror -Ipresent -o $(TVBUFFER)/tv-buffer-test present/tv-buffer-test.cpp
	$(TVBUFFER)/tv-buffer-test

TEXT_MEASURE := build/text-measure

.PHONY: text-measure-test
text-measure-test: present/text-measure-test.cpp present/TextMeasure.h
	mkdir -p $(TEXT_MEASURE)
	c++ -std=c++17 -O1 -Wall -Wextra -Werror -Ipresent -I/opt/local/include/cairo -o $(TEXT_MEASURE)/text-measure-test present/text-measure-test.cpp -L/opt/local/lib -lcairo
	$(TEXT_MEASURE)/text-measure-test

# Biscotti::App's loop against a stand-in ProcUI, then BiscottiApp.h through devkitPPC with wut's
# headers.
BISCOTTIAPP := build/biscottiapp

.PHONY: biscottiapp-test biscottiapp-syntax
biscottiapp-test: present/biscottiapp-test.cpp present/BiscottiApp.h present/BiscottiProfile.h present/Foreground.h port/Source/WebKitLegacy/wiiu/StorageSave.h
	mkdir -p $(BISCOTTIAPP)
	c++ -std=c++17 -O1 -Wall -Wextra -Werror -pthread -Ipresent -Iport/Source/WebKitLegacy/wiiu -Ideps/compat -o $(BISCOTTIAPP)/biscottiapp-test present/biscottiapp-test.cpp
	$(BISCOTTIAPP)/biscottiapp-test

# The HOME release's storage save: App's release, a stand-in engine thread and a cookie jar on the
# host's SQLite through the real SD card writer.
.PHONY: storage-save-test
storage-save-test: present/storage-save-test.cpp present/BiscottiApp.h port/Source/WebKitLegacy/wiiu/StorageSave.h
	mkdir -p $(BISCOTTIAPP)
	cc -std=gnu11 -O1 -Wall -Wextra -pthread -Ideps/compat -c deps/compat/sdwrite.c -o $(BISCOTTIAPP)/sdwrite.o
	cc -std=gnu11 -O1 -Wall -Wextra -pthread -Ideps/compat -c deps/compat/threads.c -o $(BISCOTTIAPP)/threads.o
	cc -std=gnu11 -O1 -Wall -Wextra -pthread -Ideps/compat -c deps/compat/access.c -o $(BISCOTTIAPP)/access.o
	c++ -std=c++17 -O1 -Wall -Wextra -Werror -pthread -Ipresent -Iport/Source/WebKitLegacy/wiiu -Iport/Source/WebCore/platform/wiiu \
		-Ideps/compat $(SQLITE_INCLUDE) -o $(BISCOTTIAPP)/storage-save-test present/storage-save-test.cpp \
		$(BISCOTTIAPP)/sdwrite.o $(BISCOTTIAPP)/threads.o $(BISCOTTIAPP)/access.o $(SQLITE_LIB)
	$(BISCOTTIAPP)/storage-save-test

# The engine thread's pass timing window (PassTiming.h) on a fake clock.
.PHONY: pass-timing-test
pass-timing-test: present/pass-timing-test.cpp port/Source/WebKitLegacy/wiiu/PassTiming.h
	mkdir -p $(BISCOTTIAPP)
	c++ -std=c++17 -O1 -Wall -Wextra -Werror -Iport/Source/WebKitLegacy/wiiu -o $(BISCOTTIAPP)/pass-timing-test present/pass-timing-test.cpp
	$(BISCOTTIAPP)/pass-timing-test

# The profiler's session (BiscottiProfile.h) against a fake backend.
.PHONY: biscottiprofile-test
biscottiprofile-test: present/biscottiprofile-test.cpp present/BiscottiProfile.h
	mkdir -p $(BISCOTTIAPP)
	c++ -std=c++17 -O1 -Wall -Wextra -Werror -Ipresent -o $(BISCOTTIAPP)/biscottiprofile-test present/biscottiprofile-test.cpp
	$(BISCOTTIAPP)/biscottiprofile-test

biscottiapp-syntax:
	sh present/biscottiapp-syntax.sh

.PHONY: samples-syntax
samples-syntax:
	sh samples/syntax.sh

# Each app's console files through devkitPPC, -fsyntax-only. DEPS_PREFIX names the built dependencies.
.PHONY: apps-syntax
apps-syntax:
	for app in wiiu/BiscottiWeb wiiu/TwitchU wiiu/RedditU wiiu/SpotifyConnectU; do sh ../$$app/syntax.sh || exit 1; done
	DEVKITPRO=$${DEVKITPRO:-/opt/devkitpro} $(MAKE) -C ../wiiu/LitefinU syntax

# The screensaver's idle manager on a fake clock with fake players.
IDLE := build/idle

idle-test: present/idle-test.cpp present/Idle.h
	mkdir -p $(IDLE)
	c++ -std=c++17 -O1 -Wall -Wextra -Ipresent -o $(IDLE)/idle-test present/idle-test.cpp
	$(IDLE)/idle-test

# When each screen comes on after the system's boot screen, through frame sequences of a launch.
BOOT_HOLD := build/boot-hold

.PHONY: boot-hold-test
boot-hold-test: present/boot-hold-test.cpp present/BootHold.h
	mkdir -p $(BOOT_HOLD)
	c++ -std=c++17 -O1 -Wall -Wextra -Ipresent -o $(BOOT_HOLD)/boot-hold-test present/boot-hold-test.cpp
	$(BOOT_HOLD)/boot-hold-test

# The screensaver's frames for each app drawn on the Mac into build/idle-render/png (IDLE_RENDER_DIR=dir changes
# it), with a labeled sheet per app in its sheets folder. Needs MacPorts' cairo.
# Not in CI.
IDLE_RENDER := build/idle-render
IDLE_RENDER_DIR ?= $(IDLE_RENDER)/png

idle-render: present/idle-render.cpp present/IdleCard.cpp present/IdleCard.h present/Idle.h
	mkdir -p $(IDLE_RENDER)
	c++ -std=c++17 -O1 -Wall -Wextra -Ipresent -I/opt/local/include/cairo -o $(IDLE_RENDER)/idle-render present/idle-render.cpp present/IdleCard.cpp -L/opt/local/lib -lcairo
	$(IDLE_RENDER)/idle-render $(IDLE_RENDER_DIR) ..

# IdleArt.h's decoder limits with MacPorts' cairo and libjpeg: a small JPEG and PNG that decode, headers
# that claim 65500 pixels a side that are refused unread, and files cut short or not pictures.
IDLE_ART := build/idle-art

.PHONY: idle-art-test
idle-art-test: present/idle-art-test.cpp present/IdleArt.h
	mkdir -p $(IDLE_ART)
	c++ -std=c++17 -O1 -g -fsanitize=address,undefined -Wall -Wextra -Ipresent -I/opt/local/include -I/opt/local/include/cairo \
		-o $(IDLE_ART)/idle-art-test present/idle-art-test.cpp -L/opt/local/lib -lcairo -ljpeg
	$(IDLE_ART)/idle-art-test

# Biscotti2D's dirty region and clip stack, with no cairo. BiscottiInput.h's model on the Mac: the
# button and stick mapping, the GamePad's presses, touches and gestures, and the remote slots
# through hot-plug sequences, with a stand-in source and the real WiimoteReader over a fake KPAD.
BISCOTTI_INPUT := build/biscotti-input
.PHONY: biscotti-input-test
biscotti-input-test: present/biscotti-input-test.cpp present/CallbackSlot.h present/BiscottiInput.h present/BiscottiInputModel.h present/GamePadGestures.h \
		present/WiimoteReader.h present/WiimoteLogic.h present/WiimoteMaps.h
	mkdir -p $(BISCOTTI_INPUT)
	c++ -std=c++17 -O1 -g -Wall -Wextra -Wshadow -fsanitize=address,undefined -Ipresent \
		-o $(BISCOTTI_INPUT)/biscotti-input-test present/biscotti-input-test.cpp
	$(BISCOTTI_INPUT)/biscotti-input-test

# BiscottiAudio.h on the Mac: the route, pull and sound rules, then streams, routing on the voices'
# mix, WAVs, sounds that end, a HOME release and the UI sound bank, over the fake AX and AudioOutput.
BISCOTTI_AUDIO := build/biscotti-audio
.PHONY: biscotti-audio-test
biscotti-audio-test: present/biscotti-audio-test.cpp present/BiscottiAudio.h present/BiscottiAudioModel.h present/BiscottiAudio.cpp \
		media/audio/Wav.cpp present/UiSoundBank.cpp
	mkdir -p $(BISCOTTI_AUDIO)
	c++ -std=c++20 -O1 -g -Wall -Wextra -pthread -fsanitize=address,undefined -Ipresent -Imedia/test/fakes/include -Imedia/test/fakes -Imedia \
		-o $(BISCOTTI_AUDIO)/biscotti-audio-test present/biscotti-audio-test.cpp present/BiscottiAudio.cpp present/UiSoundBank.cpp $(NATIVE_ASSETS_SOURCES) \
		media/audio/Wav.cpp $(FAKE_AUDIO) -lz
	$(BISCOTTI_AUDIO)/biscotti-audio-test $(BISCOTTI_AUDIO)/files

# biscottiplayer's rules on the Mac: which files the list shows, the clock text, the seek step, the
# progress bar and the list's cursor.
BISCOTTIPLAYER := build/biscottiplayer-test
.PHONY: biscottiplayer-test
biscottiplayer-test: samples/biscottiplayer/player-model-test.cpp samples/biscottiplayer/PlayerModel.h
	mkdir -p $(BISCOTTIPLAYER)
	c++ -std=c++17 -O1 -g -Wall -Wextra -Wshadow -fsanitize=address,undefined -Isamples/biscottiplayer \
		-o $(BISCOTTIPLAYER)/biscottiplayer-test samples/biscottiplayer/player-model-test.cpp
	$(BISCOTTIPLAYER)/biscottiplayer-test

# The test client for the console, on the Biscotti core with no WebKit, deps from build/deps-wiiu.
.PHONY: testclient
testclient:
	cmake -G Ninja -S testclient -B build/testclient -DCMAKE_TOOLCHAIN_FILE=$(DEVKITPRO)/cmake/WiiU.cmake $(LAUNCHER)
	ninja -C build/testclient

# The same app with nn_olv.rpl as a launch import, build/testclient-olvimport/testclient-olvimport.wuhb.
.PHONY: testclient-olvimport
testclient-olvimport:
	cmake -G Ninja -S testclient -B build/testclient-olvimport -DCMAKE_TOOLCHAIN_FILE=$(DEVKITPRO)/cmake/WiiU.cmake \
		-DTESTCLIENT_OLV_IMPORT=ON $(LAUNCHER)
	ninja -C build/testclient-olvimport

# check-olv-import.py over small ELFs it builds itself.
.PHONY: testclient-olv-import-check-test
testclient-olv-import-check-test:
	python3 olv-import/check-olv-import-test.py

# The test client's runner and results on the Mac: plan filters, env switches, fake modules that
# pass, fail, throw, hang and run slow, resources held past a timeout, prompts, the results files
# and the crash marker, with the pure modules from testclient/modules linked in. picker-test drives
# the start screen, the picker, the done list, resume and the merged results with fake modules.
TESTCLIENT := build/testclient-test
TESTCLIENT_PURE_MODULES := testclient/modules/selftest-pass.cpp testclient/modules/selftest-skip.cpp \
	testclient/modules/confirm-screen.cpp
TESTCLIENT_CORE := testclient/core/Runner.cpp testclient/core/Results.cpp testclient/core/History.cpp \
	testclient/core/Picker.cpp
TESTCLIENT_FLAGS := -std=c++20 -O1 -g -Wall -Wextra -Wshadow -fsanitize=address,undefined -pthread -Itestclient/core
.PHONY: testclient-test
testclient-test: testclient/tests/runner-test.cpp testclient/tests/picker-test.cpp $(TESTCLIENT_CORE) \
		$(wildcard testclient/core/*.h) present/BiscottiInput.h $(TESTCLIENT_PURE_MODULES)
	mkdir -p $(TESTCLIENT)
	c++ $(TESTCLIENT_FLAGS) -Ipresent -o $(TESTCLIENT)/testclient-test testclient/tests/runner-test.cpp $(TESTCLIENT_CORE) \
		$(TESTCLIENT_PURE_MODULES)
	c++ $(TESTCLIENT_FLAGS) -Ipresent -o $(TESTCLIENT)/picker-test testclient/tests/picker-test.cpp $(TESTCLIENT_CORE)
	$(TESTCLIENT)/testclient-test
	$(TESTCLIENT)/picker-test

# The test client's screens drawn on the Mac with cairo, into PNGs to look at, with the touch boxes
# checked for size. TESTCLIENT_RENDER picks the folder.
TESTCLIENT_RENDER ?= $(TESTCLIENT)/render
.PHONY: testclient-render-test
testclient-render-test: testclient/tests/render-test.cpp testclient/ui/Screens.cpp testclient/ui/Screens.h $(TESTCLIENT_CORE) \
		present/Biscotti2D.cpp present/Biscotti2D.h
	mkdir -p $(TESTCLIENT) $(TESTCLIENT_RENDER)
	c++ $(TESTCLIENT_FLAGS) -Itestclient/ui -Ipresent -I/opt/local/include/cairo -I/opt/local/include/freetype2 \
		-o $(TESTCLIENT)/render-test testclient/tests/render-test.cpp testclient/ui/Screens.cpp $(TESTCLIENT_CORE) \
		present/Biscotti2D.cpp -L/opt/local/lib -lcairo -lfreetype
	$(TESTCLIENT)/render-test $(DRAW2D_FONT) $(TESTCLIENT_RENDER)

# The unattended modules' checks on the Mac: the net table, the net checks over a fake transport, a
# loopback transfer, the audio and media judgments, and the sd and posix modules run on a temporary
# folder. posix needs the Mac's libc for its link rows, so Linux builds it without.
TESTCLIENT_CHECKS_SOURCES := testclient/tests/checks-test.cpp testclient/checks/NetChecks.cpp testclient/checks/SdChecks.cpp \
	testclient/checks/JsTierChecks.cpp testclient/checks/KeepAliveChecks.cpp testclient/checks/WriterChecks.cpp \
	testclient/modules/sd.cpp
TESTCLIENT_CHECKS_HEADERS := testclient/checks/NetChecks.h testclient/checks/SdChecks.h testclient/checks/Rates.h \
	testclient/checks/AudioStats.h testclient/checks/MediaChecks.h testclient/checks/PosixChecks.h testclient/checks/JsTierChecks.h \
	testclient/checks/HomeChecks.h testclient/checks/KeepAliveChecks.h testclient/checks/FormatChecks.h testclient/checks/PcmToneChecks.h \
	testclient/checks/WriterChecks.h testclient/checks/CalibrationChecks.h testclient/checks/TextChecks.h present/CalibrationFile.h present/CardFile.h \
	testclient/core/Context.h
.PHONY: testclient-checks-test
testclient-checks-test: $(TESTCLIENT_CHECKS_SOURCES) $(TESTCLIENT_CHECKS_HEADERS) testclient/checks/PosixChecks.cpp \
		testclient/modules/posix.cpp posixprobe/Rows.cpp posixprobe/calls.txt
	rm -rf $(TESTCLIENT)/checks-work
	mkdir -p $(TESTCLIENT)
ifeq ($(shell uname),Darwin)
	grep '^[a-z]' posixprobe/calls.txt | awk 'BEGIN { print "struct LinkEntry { const char* name; const void* present; };" } { print "extern void " $$1 "() __attribute__((weak_import));" } END { print "const struct LinkEntry posixprobeLinkTable[] = {" } ' > $(TESTCLIENT)/Link.c
	grep '^[a-z]' posixprobe/calls.txt | awk '{ print "    { \"" $$1 "\", (const void*)&" $$1 " }," } END { print "    { 0, 0 }\n};" }' >> $(TESTCLIENT)/Link.c
	cc -O1 -c -o $(TESTCLIENT)/Link.o $(TESTCLIENT)/Link.c
	c++ -std=c++20 -O1 -g -Wall -Wextra -Wshadow -fsanitize=address,undefined -pthread -Wl,-undefined,dynamic_lookup \
		-Itestclient/core -Itestclient/checks -Iposixprobe -Ipresent -Imedia -o $(TESTCLIENT)/checks-test $(TESTCLIENT_CHECKS_SOURCES) \
		testclient/checks/PosixChecks.cpp testclient/modules/posix.cpp posixprobe/Rows.cpp $(TESTCLIENT)/Link.o
else
	c++ -std=c++20 -O1 -g -Wall -Wextra -Wshadow -fsanitize=address,undefined -pthread -DTESTCLIENT_NO_POSIX \
		-Itestclient/core -Itestclient/checks -Ipresent -Imedia -o $(TESTCLIENT)/checks-test $(TESTCLIENT_CHECKS_SOURCES)
endif
	$(TESTCLIENT)/checks-test $(TESTCLIENT)/checks-work

# The network modules' logic (reddit-anon, twitch-public, spotify-reach) with a fake HTTP, resolver
# and TCP connect: the request lists, the budget and gap, the 429 stop, the status mapping and that
# no cookie or authorization value reaches a result. It reuses redditprobe's analysis code.
TESTCLIENT_PROBES := testclient/probes/RedditAnon.cpp testclient/probes/TwitchPublic.cpp testclient/probes/SpotifyReach.cpp \
	redditprobe/Analysis.cpp redditprobe/Variants.cpp redditprobe/Three.cpp
.PHONY: testclient-probes-test
testclient-probes-test: testclient/tests/probes-test.cpp testclient/probes/Probe.h testclient/probes/RedditAnon.h \
		testclient/probes/TwitchPublic.h testclient/probes/SpotifyReach.h testclient/core/Results.cpp testclient/core/History.cpp $(TESTCLIENT_PROBES)
	mkdir -p $(TESTCLIENT)
	c++ -std=c++20 -O1 -g -Wall -Wextra -Wshadow -fsanitize=address,undefined -pthread -Itestclient/core -Itestclient/probes \
		-Iredditprobe -o $(TESTCLIENT)/probes-test testclient/tests/probes-test.cpp testclient/core/Results.cpp \
		testclient/core/History.cpp $(TESTCLIENT_PROBES)
	$(TESTCLIENT)/probes-test

# The guided modules run whole against a fake guide with a fast clock and a thread answering the
# prompts: the trackers, the steps' skips and time limits, and each module's result.
TESTCLIENT_GUIDED_MODULES := testclient/modules/gamepad-touch.cpp testclient/modules/remote-input.cpp \
	testclient/modules/screen-check.cpp testclient/modules/keyboard-keys-only.cpp testclient/modules/keyboard-field-types.cpp \
	testclient/modules/sound-check.cpp testclient/modules/home-exit.cpp testclient/modules/home-roundtrip.cpp \
	testclient/modules/pcm-sound-check.cpp
.PHONY: testclient-guided-test
testclient-guided-test: testclient/tests/guided-test.cpp $(TESTCLIENT_CORE) $(wildcard testclient/core/*.h) \
		present/BiscottiInput.h $(TESTCLIENT_GUIDED_MODULES)
	mkdir -p $(TESTCLIENT)
	c++ $(TESTCLIENT_FLAGS) -Ipresent -Imedia -Itestclient/checks -o $(TESTCLIENT)/guided-test testclient/tests/guided-test.cpp $(TESTCLIENT_CORE) \
		$(TESTCLIENT_GUIDED_MODULES)
	$(TESTCLIENT)/guided-test

# The Test Client's console files through devkitPPC, -fsyntax-only. DEPS_PREFIX names the built dependencies.
.PHONY: testclient-syntax
testclient-syntax:
	DEVKITPRO=$${DEVKITPRO:-/opt/devkitpro} sh testclient/syntax.sh

# miiverse-probe's host matcher over fake memory, the settings number parser and the summary line.
.PHONY: testclient-miiverse-test
testclient-miiverse-test: testclient/tests/miiverse-test.cpp testclient/checks/MiiverseChecks.h port/Source/WebKitLegacy/wiiu/MiiverseHosts.h
	mkdir -p $(TESTCLIENT)
	c++ $(TESTCLIENT_FLAGS) -Itestclient/checks -Iport/Source/WebKitLegacy/wiiu -o $(TESTCLIENT)/miiverse-test testclient/tests/miiverse-test.cpp
	$(TESTCLIENT)/miiverse-test

# miiverse-handover's export line, community id parser, JPEG size reader over the shipped probe JPEG
# and the parameter block search.
.PHONY: testclient-miiverse-handover-test
testclient-miiverse-handover-test: testclient/tests/miiverse-handover-test.cpp testclient/checks/MiiverseHandoverChecks.h \
		testclient/clips/miiverse-probe.jpg
	mkdir -p $(TESTCLIENT)
	c++ $(TESTCLIENT_FLAGS) -Itestclient/checks -o $(TESTCLIENT)/miiverse-handover-test testclient/tests/miiverse-handover-test.cpp
	$(TESTCLIENT)/miiverse-handover-test testclient/clips/miiverse-probe.jpg

# miiverse-communities' missing exports line, its env.txt switches, names from UTF-16 text, the name
# match and the result line.
.PHONY: testclient-miiverse-communities-test
testclient-miiverse-communities-test: testclient/tests/miiverse-communities-test.cpp testclient/checks/MiiverseCommunityChecks.h
	mkdir -p $(TESTCLIENT)
	c++ $(TESTCLIENT_FLAGS) -Itestclient/checks -o $(TESTCLIENT)/miiverse-communities-test testclient/tests/miiverse-communities-test.cpp
	$(TESTCLIENT)/miiverse-communities-test

# Community dump's single-title rule, checkpoints, file names and text, partial results and page limits.
.PHONY: testclient-miiverse-community-dump-test
testclient-miiverse-community-dump-test: testclient/tests/miiverse-community-dump-test.cpp \
		testclient/checks/MiiverseCommunityDumpChecks.h testclient/checks/MiiverseCommunityChecks.h present/CardFile.h
	mkdir -p $(TESTCLIENT)
	c++ $(TESTCLIENT_FLAGS) -Itestclient/checks -Ipresent -o $(TESTCLIENT)/miiverse-community-dump-test testclient/tests/miiverse-community-dump-test.cpp
	$(TESTCLIENT)/miiverse-community-dump-test

# Community scan's id ranges, cap, rows, compressed summaries and timeout stop rule.
.PHONY: testclient-miiverse-community-scan-test
testclient-miiverse-community-scan-test: testclient/tests/miiverse-community-scan-test.cpp \
		testclient/checks/MiiverseCommunityScanChecks.h testclient/checks/MiiverseCommunityDumpChecks.h \
		testclient/checks/MiiverseCommunityChecks.h testclient/checks/MiiverseHandoverChecks.h present/CardFile.h
	mkdir -p $(TESTCLIENT)
	c++ $(TESTCLIENT_FLAGS) -Itestclient/checks -Ipresent -o $(TESTCLIENT)/miiverse-community-scan-test testclient/tests/miiverse-community-scan-test.cpp
	$(TESTCLIENT)/miiverse-community-scan-test

# Community names' retry rule, rows, UTF-16 limits, name matches and summaries.
.PHONY: testclient-miiverse-community-names-test
testclient-miiverse-community-names-test: testclient/tests/miiverse-community-names-test.cpp \
		testclient/checks/MiiverseCommunityNamesChecks.h testclient/checks/MiiverseCommunityScanChecks.h \
		testclient/checks/MiiverseCommunityDumpChecks.h testclient/checks/MiiverseCommunityChecks.h \
		testclient/checks/MiiverseHandoverChecks.h present/CardFile.h
	mkdir -p $(TESTCLIENT)
	c++ $(TESTCLIENT_FLAGS) -Itestclient/checks -Ipresent -o $(TESTCLIENT)/miiverse-community-names-test testclient/tests/miiverse-community-names-test.cpp
	$(TESTCLIENT)/miiverse-community-names-test

# Post community lookup's id parser, cap, rows, grouping and most common community.
.PHONY: testclient-miiverse-post-community-test
testclient-miiverse-post-community-test: testclient/tests/miiverse-post-community-test.cpp \
		testclient/checks/MiiversePostCommunityChecks.h testclient/checks/MiiverseCommunityScanChecks.h \
		testclient/checks/MiiverseCommunityDumpChecks.h testclient/checks/MiiverseCommunityChecks.h \
		testclient/checks/MiiverseHandoverChecks.h present/CardFile.h
	mkdir -p $(TESTCLIENT)
	c++ $(TESTCLIENT_FLAGS) -Itestclient/checks -Ipresent -o $(TESTCLIENT)/miiverse-post-community-test testclient/tests/miiverse-post-community-test.cpp
	$(TESTCLIENT)/miiverse-post-community-test

# Loaded nn_olv name strings, filters, limits, common member splitting and file headers.
.PHONY: testclient-miiverse-olv-exports-test
testclient-miiverse-olv-exports-test: testclient/tests/miiverse-olv-exports-test.cpp \
		testclient/checks/MiiverseOlvExportsChecks.h testclient/checks/MiiverseCommunityDumpChecks.h \
		testclient/checks/MiiverseCommunityChecks.h testclient/checks/OlvRangeChecks.h \
		testclient/checks/MiiverseChecks.h port/Source/WebKitLegacy/wiiu/MiiverseHosts.h present/CardFile.h
	mkdir -p $(TESTCLIENT)
	c++ $(TESTCLIENT_FLAGS) -Itestclient/checks -Ipresent -Iport/Source/WebKitLegacy/wiiu \
		-o $(TESTCLIENT)/miiverse-olv-exports-test testclient/tests/miiverse-olv-exports-test.cpp
	$(TESTCLIENT)/miiverse-olv-exports-test

# miiverse-post's cases, pictures and keys, each case through the engine's post sequence with
# stand-in setters, the shipped JPEG pairs, the post verdict and miiverse-stamp-archive's runs over a
# stand-in archive that deflates with the system zlib.
.PHONY: testclient-miiverse-post-test
testclient-miiverse-post-test: testclient/tests/miiverse-post-test.cpp testclient/checks/MiiversePostChecks.h \
		port/Source/WebKitLegacy/wiiu/CommunityOlvPost.h port/Source/WebKitLegacy/wiiu/CommunityFormat.cpp
	mkdir -p $(TESTCLIENT)
	c++ $(TESTCLIENT_FLAGS) -Itestclient/checks -Iport/Source/WebKitLegacy/wiiu -o $(TESTCLIENT)/miiverse-post-test \
		testclient/tests/miiverse-post-test.cpp port/Source/WebKitLegacy/wiiu/CommunityFormat.cpp -lz
	$(TESTCLIENT)/miiverse-post-test testclient/clips

# The loader gate the Miiverse modules take libraries through, over a fake loader that lists, loads
# or refuses and records every acquire.
.PHONY: testclient-olv-loader-test
testclient-olv-loader-test: testclient/tests/olv-loader-test.cpp testclient/checks/OlvLoaderChecks.h
	mkdir -p $(TESTCLIENT)
	c++ $(TESTCLIENT_FLAGS) -Itestclient/checks -o $(TESTCLIENT)/olv-loader-test testclient/tests/olv-loader-test.cpp
	$(TESTCLIENT)/olv-loader-test

# The per-range readout of the loaded nn_olv.rpl over fake ranges: per-host counts and first
# offsets, Nintendo's 39-byte slot, the range lines and the slot's hex line.
.PHONY: testclient-olv-range-test
testclient-olv-range-test: testclient/tests/olv-range-test.cpp testclient/checks/OlvRangeChecks.h \
		testclient/checks/MiiverseChecks.h port/Source/WebKitLegacy/wiiu/MiiverseHosts.h
	mkdir -p $(TESTCLIENT)
	c++ $(TESTCLIENT_FLAGS) -Itestclient/checks -Iport/Source/WebKitLegacy/wiiu -o $(TESTCLIENT)/olv-range-test testclient/tests/olv-range-test.cpp
	$(TESTCLIENT)/olv-range-test

# The stripe's position and step counts with a fake clock.
.PHONY: testclient-stripe-test
testclient-stripe-test: testclient/tests/stripe-test.cpp testclient/core/Stripe.h
	mkdir -p $(TESTCLIENT)
	c++ $(TESTCLIENT_FLAGS) -Ipresent -o $(TESTCLIENT)/stripe-test testclient/tests/stripe-test.cpp
	$(TESTCLIENT)/stripe-test

# tools/report.py over the fixture results folders, and fetch-results.sh against a fake menu state and fake curl.
.PHONY: testclient-report-test
testclient-report-test:
	python3 testclient/tools/report-test.py
	sh testclient/tools/fetch-results-test.sh

DRAW2D := build/draw2d-test

.PHONY: draw2d-region-test draw2d-canvas-test
draw2d-region-test: present/draw2d-region-test.cpp present/Draw2DRegion.h
	mkdir -p $(DRAW2D)
	c++ -std=c++17 -O1 -g -fsanitize=address,undefined -Wall -Wextra -Ipresent -o $(DRAW2D)/draw2d-region-test present/draw2d-region-test.cpp
	$(DRAW2D)/draw2d-region-test

# Biscotti::Canvas drawing with MacPorts' cairo and FreeType: dirty regions, clips, fills, PNGs and text
# measure, plus a sheet of everything in build/draw2d-test/sheet.png. DRAW2D_FONT picks the TTF.
# Not in CI.
DRAW2D_FONT ?= /System/Library/Fonts/Supplemental/Arial.ttf

draw2d-canvas-test: present/draw2d-canvas-test.cpp present/Biscotti2D.cpp present/Biscotti2D.h present/Draw2DRegion.h present/PngFile.h present/CardFile.h
	mkdir -p $(DRAW2D)
	c++ -std=c++17 -O1 -g -fsanitize=address,undefined -Wall -Wextra -Ipresent -I/opt/local/include -I/opt/local/include/cairo -I/opt/local/include/freetype2 \
		-o $(DRAW2D)/draw2d-canvas-test present/draw2d-canvas-test.cpp present/Biscotti2D.cpp -L/opt/local/lib -lcairo -lfreetype
	$(DRAW2D)/draw2d-canvas-test $(DRAW2D_FONT) samples/draw2d/content/wheel.png $(DRAW2D)/sheet.png

# The YUV420P shader's matrix and range numbers, and its field logic.
.PHONY: mediatest-test
mediatest-test:
	mkdir -p build/mediatest-test
	c++ -std=c++17 -O1 -g -Wall -Wextra -fsanitize=address,undefined -Imedia -Isamples/mediatest -o build/mediatest-test/clip-read-test samples/mediatest/clip-read-test.cpp
	build/mediatest-test/clip-read-test
	python3 samples/mediatest/frame-test.py

YUV := build/yuv

yuv-test: present/yuv-test.cpp present/Yuv.h
	mkdir -p $(YUV)
	c++ -std=c++17 -O1 -Wall -Wextra -Ipresent -o $(YUV)/yuv-test present/yuv-test.cpp
	$(YUV)/yuv-test

# The apps' UI sounds: the action table, UI_SOUNDS and UI_SOUNDS_VOLUME, the repeat gate, the press
# logic for buttons, page taps and keys, the tail, the drum roll's render, the routes to the Wii Remote speakers, and
# AppSounds over the media checks' fake AX.
UI_SOUNDS_TEST := build/ui-sounds-test

.PHONY: ui-sounds-test
ui-sounds-test:
	mkdir -p $(UI_SOUNDS_TEST)
	c++ -std=c++20 -O1 -Wall -Wextra -Ipresent -o $(UI_SOUNDS_TEST)/ui-sound-triggers-test present/ui-sound-triggers-test.cpp
	$(UI_SOUNDS_TEST)/ui-sound-triggers-test
	c++ -std=c++20 -O1 -Wall -Wextra -Ipresent -o $(UI_SOUNDS_TEST)/sound-tail-test present/sound-tail-test.cpp
	$(UI_SOUNDS_TEST)/sound-tail-test
	c++ -std=c++20 -O1 -Wall -Wextra -pthread -Ipresent -o $(UI_SOUNDS_TEST)/sound-trace-test present/sound-trace-test.cpp
	$(UI_SOUNDS_TEST)/sound-trace-test
	c++ -std=c++20 -O1 -g -Wall -Wextra -fsanitize=address,undefined -Ipresent -o $(UI_SOUNDS_TEST)/sound-roll-test present/sound-roll-test.cpp present/SoundArchive.cpp
	$(UI_SOUNDS_TEST)/sound-roll-test
	c++ -std=c++20 -O1 -Wall -Wextra -Ipresent -o $(UI_SOUNDS_TEST)/ui-sound-actions-test present/ui-sound-actions-test.cpp
	$(UI_SOUNDS_TEST)/ui-sound-actions-test
	c++ -std=c++20 -O1 -Wall -Wextra -Ipresent -o $(UI_SOUNDS_TEST)/ui-sound-routes-test present/ui-sound-routes-test.cpp
	$(UI_SOUNDS_TEST)/ui-sound-routes-test
	c++ -std=c++20 -O1 -g -Wall -Wextra -pthread -fsanitize=address,undefined -Ipresent -Imedia/test/fakes/include -Imedia/test/fakes -Imedia \
		-o $(UI_SOUNDS_TEST)/app-sounds-test present/app-sounds-test.cpp present/AppSounds.cpp present/UiSoundBank.cpp $(NATIVE_ASSETS_SOURCES) \
		media/test/fakes/AudioOutput.cpp media/test/fakes/ax.cpp media/audio/Voices.cpp media/audio/Output.cpp media/audio/HoldTrace.cpp media/audio/Layout.cpp media/audio/Loudness.cpp -lz
	$(UI_SOUNDS_TEST)/app-sounds-test $(UI_SOUNDS_TEST)/files
	python3 present/keyboard-taps-test.py ..

# The alarm's holds ring with its writer and reader at once, under ThreadSanitizer. Not in CI.
.PHONY: sound-trace-tsan
sound-trace-tsan:
	mkdir -p $(UI_SOUNDS_TEST)
	c++ -std=c++20 -O1 -g -fsanitize=thread -Wall -Wextra -Ipresent -o $(UI_SOUNDS_TEST)/sound-trace-tsan present/sound-trace-test.cpp
	$(TSAN_RUN) $(UI_SOUNDS_TEST)/sound-trace-tsan

# The keyboard's key taps are the console keyboard's own: nothing in the apps, the page switch or the
# playback hold reaches them.
.PHONY: keyboard-taps-test
keyboard-taps-test:
	python3 present/keyboard-taps-test.py ..

# The system keyboard's asks and answers against a stand-in swkbd.
KEYBOARD_FLOW := build/keyboard-flow

keyboard-flow-test: present/keyboard-flow-test.cpp present/KeyboardFlow.h present/KeyboardText.h present/SwkbdKeys.h present/TouchSplit.h
	mkdir -p $(KEYBOARD_FLOW)
	c++ -std=c++17 -O1 -Wall -Wextra -Ipresent -o $(KEYBOARD_FLOW)/keyboard-flow-test present/keyboard-flow-test.cpp
	$(KEYBOARD_FLOW)/keyboard-flow-test

# The touches split above the keys' edge, and ten minutes of samples on a fixed heap.
touch-split-test: present/touch-split-test.cpp present/TouchSplit.h present/KeyboardFlow.h present/KeyboardText.h
	mkdir -p $(KEYBOARD_FLOW)
	c++ -std=c++17 -O1 -Wall -Wextra -Ipresent -o $(KEYBOARD_FLOW)/touch-split-test present/touch-split-test.cpp
	$(KEYBOARD_FLOW)/touch-split-test

# The page keyboard's focus, reopen and OK rules against stand-in screen and view.
PAGE_KEYBOARD := build/page-keyboard

page-keyboard-test: present/page-keyboard-test.cpp present/PageKeyboard.h
	mkdir -p $(PAGE_KEYBOARD)
	c++ -std=c++17 -O1 -Wall -Wextra -Ipresent -o $(PAGE_KEYBOARD)/page-keyboard-test present/page-keyboard-test.cpp
	$(PAGE_KEYBOARD)/page-keyboard-test

# The shared error page's text and the retry state.
ERROR_PAGE := build/error-page

error-page-test: present/error-page-test.cpp present/ErrorPage.h
	mkdir -p $(ERROR_PAGE)
	c++ -std=c++17 -O1 -Wall -Wextra -Ipresent -o $(ERROR_PAGE)/error-page-test present/error-page-test.cpp
	$(ERROR_PAGE)/error-page-test

# The page scale and layout options, and the address the page reads them from.
UI_PAGE := build/ui-page

ui-page-test: present/ui-page-test.cpp present/UiPage.h
	mkdir -p $(UI_PAGE)
	c++ -std=c++17 -O1 -Wall -Wextra -Ipresent -o $(UI_PAGE)/ui-page-test present/ui-page-test.cpp
	$(UI_PAGE)/ui-page-test

# What goes to swkbd: control characters out, valid UTF-8, the field's length.
KEYBOARD_TEXT := build/keyboard-text

keyboard-text-test: present/keyboard-text-test.cpp present/KeyboardText.h
	mkdir -p $(KEYBOARD_TEXT)
	c++ -std=c++17 -O1 -Wall -Wextra -Ipresent -o $(KEYBOARD_TEXT)/keyboard-text-test present/keyboard-text-test.cpp
	$(KEYBOARD_TEXT)/keyboard-text-test

# The keyboard's language and region from env.txt.
KEYBOARD_LOCALE := build/keyboard-locale

keyboard-locale-test: present/keyboard-locale-test.cpp present/KeyboardLocale.h
	mkdir -p $(KEYBOARD_LOCALE)
	c++ -std=c++17 -O1 -Wall -Wextra -Ipresent -o $(KEYBOARD_LOCALE)/keyboard-locale-test present/keyboard-locale-test.cpp
	$(KEYBOARD_LOCALE)/keyboard-locale-test

# The keyboard's KEYBOARD_SRGB and KEYBOARD_ENTER_ON_OK switches, and which fields OK sends Enter to.
KEYBOARD_SWITCH := build/keyboard-switch

keyboard-switch-test: present/keyboard-switch-test.cpp present/KeyboardSwitch.h port/Source/WebKitLegacy/wiiu/KeyboardEnter.h
	mkdir -p $(KEYBOARD_SWITCH)
	c++ -std=c++17 -O1 -Wall -Wextra -Ipresent -Iport/Source/WebKitLegacy/wiiu -o $(KEYBOARD_SWITCH)/keyboard-switch-test present/keyboard-switch-test.cpp
	$(KEYBOARD_SWITCH)/keyboard-switch-test

# The painted page's tile damage and the scroll blit's move, against a full paint of a model page.
PAGE_DAMAGE := build/page-damage

.PHONY: page-damage-test
page-damage-test: present/page-damage-test.cpp port/Source/WebKitLegacy/wiiu/PageDamage.h
	mkdir -p $(PAGE_DAMAGE)
	c++ -std=c++17 -O1 -Wall -Wextra -Iport/Source/WebKitLegacy/wiiu -o $(PAGE_DAMAGE)/page-damage-test present/page-damage-test.cpp
	$(PAGE_DAMAGE)/page-damage-test

# Which clicks are a tap on the text field that already has focus.
FIELD_TAP := build/field-tap

field-tap-test: present/field-tap-test.cpp port/Source/WebKitLegacy/wiiu/FieldTap.h
	mkdir -p $(FIELD_TAP)
	c++ -std=c++17 -O1 -Wall -Wextra -Iport/Source/WebKitLegacy/wiiu -o $(FIELD_TAP)/field-tap-test present/field-tap-test.cpp
	$(FIELD_TAP)/field-tap-test

# The image decode thread's queue and size rule, and the queue again under ThreadSanitizer. Plain
# C++, so CI runs the first.
DECODE_QUEUE := build/decode-queue
DECODE_QUEUE_SOURCES := webtest/decode-queue-test.cpp port/Source/WebCore/platform/graphics/wiiu/ImageDecodeQueueWiiU.h

decode-queue-test: $(DECODE_QUEUE_SOURCES)
	mkdir -p $(DECODE_QUEUE)
	c++ -std=c++17 -O1 -Wall -Wextra -Iport/Source/WebCore/platform/graphics/wiiu -o $(DECODE_QUEUE)/decode-queue-test \
		webtest/decode-queue-test.cpp -lpthread
	$(DECODE_QUEUE)/decode-queue-test

# The images: line's data URL label and in-line decode totals. Plain C++.
image-trace-text-test: webtest/image-trace-text-test.cpp port/Source/WebCore/platform/graphics/wiiu/ImageTraceTextWiiU.h
	mkdir -p $(DECODE_QUEUE)
	c++ -std=c++17 -O1 -Wall -Wextra -Iport/Source/WebCore/platform/graphics/wiiu -o $(DECODE_QUEUE)/image-trace-text-test \
		webtest/image-trace-text-test.cpp
	$(DECODE_QUEUE)/image-trace-text-test

# The WebCore boundary copies for WEBKIT_TYPED_ARRAY_LE. Plain C++.
typedarray-boundary-test: webtest/typedarray-boundary-test.cpp port/Source/WebCore/platform/wiiu/TypedArrayStorageWiiU.h
	mkdir -p $(DECODE_QUEUE)
	c++ -std=c++20 -O1 -Wall -Wextra -Iport/Source/WebCore/platform/wiiu -o $(DECODE_QUEUE)/typedarray-boundary-test \
		webtest/typedarray-boundary-test.cpp
	$(DECODE_QUEUE)/typedarray-boundary-test

decode-queue-tsan: $(DECODE_QUEUE_SOURCES)
	mkdir -p $(DECODE_QUEUE)
	c++ -std=c++17 -O1 -g -fsanitize=thread -Wall -Iport/Source/WebCore/platform/graphics/wiiu -o $(DECODE_QUEUE)/decode-queue-tsan \
		webtest/decode-queue-test.cpp
	$(TSAN_RUN) $(DECODE_QUEUE)/decode-queue-tsan

# wut and the screen's quad shader, so it needs none of the engine built either.
gx2test:
	cmake -G Ninja -S gx2test -B build/gx2test -DCMAKE_TOOLCHAIN_FILE=$(DEVKITPRO)/cmake/WiiU.cmake $(LAUNCHER)
	ninja -C build/gx2test

port:
	./sync-port.sh

lay:
	./lay-port.sh

# The screen's shaders are GLSL in present/shaders, compiled to GX2's GFD format and kept next to
# them as headers. TextureMapper needs CafeGLSL to build its cache. The host compiler comes
# pinned by version and checksum into src/. macOS uses Homebrew or MacPorts for zstd.
CAFEGLSL_HOST ?= $(shell uname -sm)
ifeq ($(CAFEGLSL_HOST),Linux x86_64)
CAFEGLSL := cafeglsl-1.0.0-rc1-linux-x86_64
CAFEGLSL_SHA256 := fdbd561539080f1db74ec3f248edee4e1988d329a4d20f2273c72adf55015f97
else ifeq ($(CAFEGLSL_HOST),Darwin x86_64)
CAFEGLSL := cafeglsl-1.0.0-rc1-macos-x86_64
CAFEGLSL_SHA256 := f798cdfa7493508422d0e70854b65101a8a6594cb300f3f9163778160fc0ae6f
else ifeq ($(CAFEGLSL_HOST),Darwin arm64)
CAFEGLSL := cafeglsl-1.0.0-rc1-macos-arm64
CAFEGLSL_SHA256 := 8bfd253ff82a6cd268a0df4a24eabb1da2324444816df81c34a8aa3f0aa24002
else
CAFEGLSL := unsupported-host
CAFEGLSL_SHA256 :=
endif
GLSLC_BIN := env DYLD_FALLBACK_LIBRARY_PATH=/opt/homebrew/lib:/opt/local/lib src/$(CAFEGLSL)/bin/glslcompiler
GLSLC := $(GLSLC_BIN) --uniform-mode register

shaders: present/shaders/quad.h present/shaders/nv12.h present/shaders/nv12down.h present/shaders/yuv420p.h present/shaders/layer.h

src/$(CAFEGLSL)/bin/glslcompiler:
	@test -n "$(CAFEGLSL_SHA256)" || { echo "unsupported CafeGLSL host: $(CAFEGLSL_HOST)" >&2; exit 1; }
	mkdir -p src
	curl -fsSL -o src/$(CAFEGLSL).tar.xz https://github.com/Exzap/CafeGLSL/releases/download/v1.0.0-rc1/$(CAFEGLSL).tar.xz
	echo "$(CAFEGLSL_SHA256)  src/$(CAFEGLSL).tar.xz" | shasum -a 256 -c
	tar -xf src/$(CAFEGLSL).tar.xz -C src
	touch $@

present/shaders/quad.h: present/shaders/quad.vert present/shaders/quad.frag present/shaders/gsh2h.py src/$(CAFEGLSL)/bin/glslcompiler
	mkdir -p build/shaders
	$(GLSLC) -vs present/shaders/quad.vert -ps present/shaders/quad.frag -o build/shaders/quad.gsh
	python3 present/shaders/gsh2h.py build/shaders/quad.gsh quad_gsh "quad.vert and quad.frag" > $@

present/shaders/nv12.h: present/shaders/quad.vert present/shaders/nv12.frag present/shaders/gsh2h.py src/$(CAFEGLSL)/bin/glslcompiler
	mkdir -p build/shaders
	$(GLSLC) -vs present/shaders/quad.vert -ps present/shaders/nv12.frag -o build/shaders/nv12.gsh
	python3 present/shaders/gsh2h.py build/shaders/nv12.gsh nv12_gsh "quad.vert and nv12.frag" > $@

present/shaders/nv12down.h: present/shaders/quad.vert present/shaders/nv12down.frag present/shaders/gsh2h.py src/$(CAFEGLSL)/bin/glslcompiler
	mkdir -p build/shaders
	$(GLSLC) -vs present/shaders/quad.vert -ps present/shaders/nv12down.frag -o build/shaders/nv12down.gsh
	python3 present/shaders/gsh2h.py build/shaders/nv12down.gsh nv12down_gsh "quad.vert and nv12down.frag" > $@

present/shaders/yuv420p.h: present/shaders/quad.vert present/shaders/yuv420p.frag present/shaders/gsh2h.py src/$(CAFEGLSL)/bin/glslcompiler
	mkdir -p build/shaders
	$(GLSLC) -vs present/shaders/quad.vert -ps present/shaders/yuv420p.frag -o build/shaders/yuv420p.gsh
	python3 present/shaders/gsh2h.py build/shaders/yuv420p.gsh yuv420p_gsh "quad.vert and yuv420p.frag" > $@

present/shaders/layer.h: present/shaders/layer.vert present/shaders/layer.frag present/shaders/gsh2h.py src/$(CAFEGLSL)/bin/glslcompiler
	mkdir -p build/shaders
	$(GLSLC) -vs present/shaders/layer.vert -ps present/shaders/layer.frag -o build/shaders/layer.gsh
	python3 present/shaders/gsh2h.py build/shaders/layer.gsh layer_gsh "layer.vert and layer.frag" > $@

# TextureMapper writes its shaders at run time and the console has no compiler, so
# glshaders/build.py puts their sources together from the WebKit tree the way TextureMapper does
# and compiles every program its draws can ask for. WebCore embeds the result.
TEXMAP := $(TREE)/Source/WebCore/platform/graphics/texmap
glshaders: $(GLSHADERS)
$(GLSHADERS): glshaders/build.py glshaders/clear.vert glshaders/clear.frag glshaders/copy.vert glshaders/copy.frag \
		$(TEXMAP)/TextureMapperShaderProgram.cpp \
		$(TEXMAP)/TextureMapperShaderProgram.h src/$(CAFEGLSL)/bin/glslcompiler
	python3 glshaders/build.py $(TREE) "$(GLSLC_BIN)" $@

# SAMPLES is a folder of media captured from Twitch, which never goes in the repo: fragmented MP4,
# live-720p60-init.mp4 with the segments live-720p60-seg-a.mp4 and live-720p60-seg-b.mp4 that
# follow it, a VOD's vod-360p30-init.mp4 and vod-360p30-seg10.mp4, and MPEG-TS,
# live-720p60-ts-seg-a.ts and live-720p60-ts-seg-b.ts, two segments in a row. The demuxers read
# them whole and then 997 bytes at a time, which splits boxes and packets, and the audio the MP4
# demuxer pulls out goes through the engine's AAC decoder and through macOS's own, with afconvert,
# to compare. The FFmpeg demuxer has to give the same samples as the MP4 one, live and VOD.
# PLAYLISTS is a folder of captured playlists for hls-test, live and VOD masters and media
# playlists, each with its request above its #EXTM3U.
# DASH, when it's set, is a folder with the first files of the dash.js reference stream, Big Buck
# Bunny at 30 fps: bbb_30fps_640x360_800k_0.m4v to _2.m4v, bbb_30fps_1280x720_4000k_0.m4v and _3.m4v,
# and bbb_a64k_0.m4a to _3.m4a. The SourceBuffer parse step reads the video with a switch from 360p
# to 720p and the audio beside it, the way a page appends them.
# MSE_CLIP, when it's set, is a folder with a 120 s clip as separate fragmented MP4 streams:
# v720-init.mp4 and v720-0.m4s to v720-29.m4s, en-init.mp4 and en-0.m4s to en-30.m4s. The parse
# step reads each stream whole, the way a plain MSE player appends it to its own SourceBuffer, and
# every track's samples have to follow on in order and cover the same time as the other's.
# CLIPS, when it's set, is a folder with 1-720p60-0.ts and 2-1080p60-0.ts, the first 10 s of the
# 720p60 and 1080p60 clips vodtest plays. cadence-test plays them with the console's decode times
# for each picture type, with a decoder that puts pictures out in time order and one that puts them
# out as they went in, and seeks into the last second. At playbackRate 2 the 720p60 one caps at 1.25
# from its size, plays at 2 with a fast decoder and no size cap, and the 1080p60 one at the
# console's decode times and no size cap drops to 1 once the decoder falls behind. 0.5 shows
# every picture twice. --software runs the same clips through the
# software picture path with the fake codec, which copies each picture once more, so its untouched
# 720p run allows a few pictures never shown. It also has twitch-clip-720p60.mp4 and
# twitch-clip-480p30.mp4, whole Twitch clips as progressive MP4, which FfmpegBackend plays with
# vodtest's seeks, each one stopping a read partway, and then with seeks all over. The 720p60 one
# also goes through mp4-layouts.py, for moov at the end and an edit list that starts it late.
MEDIA_TEST := build/media-test
TAIL := $(MEDIA_TEST)/tail
CADENCE_1080 := --decode 37.6,20,16.6 --play 9
CADENCE_720 := --decode 17.0,8.44,8.44 --play 9
CADENCE_KEPT_UP := --expect lag=100,worst=250,order=0,jumps=0
CADENCE_UNTOUCHED := --expect lag=10,order=0,jumps=0,skips=0
CADENCE_SEEK := --seek 9.0 --play 3 --expect seek=2000,order=0
CADENCE_SOFTWARE_UNTOUCHED := --expect lag=10,order=0,jumps=0,skips=5
CADENCE_RATE_CAPPED := --rate 2 --expect rate=1.25,speed=1.25,order=0,jumps=0
CADENCE_RATE_FAST := --decode 2,2,2 --play 6 --rate 2 --no-pixel-cap --expect rate=2,speed=2,lag=20,order=0,jumps=0
CADENCE_RATE_1080 := --rate 2 --no-pixel-cap --expect rate=1,order=0
CADENCE_RATE_HALF := --rate 0.5 --expect speed=0.5,lag=10,order=0,jumps=0,skips=0
CADENCE_RATE_SEEK := --rate 2 --seek 7.0 --play 3 --expect seek=2000,order=0,rate=1.25
# AudioOutput for the Mac checks, over the real audio layer and a fake AX.
FAKE_AUDIO := media/test/fakes/AudioOutput.cpp media/test/fakes/ax.cpp media/audio/Voices.cpp media/audio/Output.cpp \
	media/audio/HoldTrace.cpp media/audio/Layout.cpp media/audio/Loudness.cpp
FFMPEG_HOST := build/ffmpeg-host
LIVE := $(addprefix $(SAMPLES)/live-720p60-,init.mp4 seg-a.mp4 seg-b.mp4)
LIVE_TS := $(addprefix $(SAMPLES)/live-720p60-ts-,seg-a.ts seg-b.ts)
VOD := $(addprefix $(SAMPLES)/vod-360p30-,init.mp4 seg10.mp4)
MSE_CLIP_FILES = $(MSE_CLIP)/v720-init.mp4 $(foreach n,$(shell seq 0 29),$(MSE_CLIP)/v720-$(n).m4s) \
	-- $(MSE_CLIP)/en-init.mp4 $(foreach n,$(shell seq 0 30),$(MSE_CLIP)/en-$(n).m4s)
DASH_FILES := $(addprefix $(DASH)/bbb_30fps_640x360_800k_,0.m4v 1.m4v 2.m4v) \
	$(addprefix $(DASH)/bbb_30fps_1280x720_4000k_,0.m4v 3.m4v) -- $(addprefix $(DASH)/bbb_a64k_,0.m4a 1.m4a 2.m4a 3.m4a)
FFMPEG_LIBS := $(FFMPEG_HOST)/lib/libavcodec.a $(FFMPEG_HOST)/lib/libswresample.a $(FFMPEG_HOST)/lib/libavutil.a

media-test: $(MEDIA_TEST)/fmp4-test $(MEDIA_TEST)/aac-test $(MEDIA_TEST)/audio-decode-test $(MEDIA_TEST)/ts-test \
		$(MEDIA_TEST)/hls-test $(MEDIA_TEST)/pick-test $(MEDIA_TEST)/frame-quality-test $(MEDIA_TEST)/h264-test $(MEDIA_TEST)/clip-report-test $(MEDIA_TEST)/audio-position-test \
		$(MEDIA_TEST)/router-test $(MEDIA_TEST)/element-test $(MEDIA_TEST)/replay-test $(MEDIA_TEST)/ffmpeg-demux-test $(MEDIA_TEST)/hardware-h264-test \
		$(MEDIA_TEST)/range-fetch-test \
		$(MEDIA_TEST)/ffmpeg-backend-test $(MEDIA_TEST)/vodtest-runner-test $(MEDIA_TEST)/vod-progressive.mp4 \
		$(MEDIA_TEST)/audio-hole-test $(MEDIA_TEST)/video-tail-test $(TAIL)/tail.m3u8 $(MEDIA_TEST)/switch-test $(MEDIA_TEST)/ad-fixtures-test $(MEDIA_TEST)/load-budget-test $(MEDIA_TEST)/release-policy-test \
		$(MEDIA_TEST)/script-timing-test $(MEDIA_TEST)/audio-layers-test $(MEDIA_TEST)/level-test $(MEDIA_TEST)/player-live $(MEDIA_TEST)/player-health-test $(MEDIA_TEST)/core-load-test $(MEDIA_TEST)/end-of-run-test $(MEDIA_TEST)/sample-sink-test \
		$(MEDIA_TEST)/audio-file-test $(MEDIA_TEST)/append-parser-test $(MEDIA_TEST)/cadence-test $(MEDIA_TEST)/mpeg2-test $(MEDIA_TEST)/biscotti-media-test \
		$(MEDIA_TEST)/audio-formats-test
	$(if $(SAMPLES),,$(error SAMPLES has to name the folder with the captured samples))
	$(if $(PLAYLISTS),,$(error PLAYLISTS has to name the folder with the captured playlists))
	$(MEDIA_TEST)/biscotti-media-test media/test/five-one.m4a media/test/ac3-tone.m4a $(MEDIA_TEST) \
		$(if $(SAMPLES),$(addprefix $(SAMPLES)/,live-720p60-init.mp4 live-720p60-seg-a.mp4 live-720p60-ts-seg-a.ts)) \
		--codecs media/test/codecs $(if $(MPEG2_CLIPS),--mpeg2 $(MPEG2_CLIPS)/sizes.ts)
	$(MEDIA_TEST)/fmp4-test --adts $(MEDIA_TEST)/live.aac $(LIVE)
	$(MEDIA_TEST)/fmp4-test --chunk 997 $(LIVE)
	afconvert -f WAVE -d LEI16 $(MEDIA_TEST)/live.aac $(MEDIA_TEST)/live-apple.wav
	$(MEDIA_TEST)/aac-test --reference $(MEDIA_TEST)/live-apple.wav $(LIVE)
	$(MEDIA_TEST)/audio-decode-test --five-one media/test/five-one.m4a $(LIVE)
	$(MEDIA_TEST)/audio-decode-test --five-one media/test/five-one.eac3 --center-lfe media/test/center-lfe.ac3 $(LIVE)
	$(MEDIA_TEST)/audio-decode-test --clips media/test/clips
	$(MEDIA_TEST)/level-test media/test/levels
	if $(MEDIA_TEST)/audio-decode-test --clips media/test/clips --swap-channels >/dev/null; then echo 'swapped channels passed'; exit 1; fi
	$(MEDIA_TEST)/audio-file-test $(AUDIO_FILES)
	$(MEDIA_TEST)/ts-test $(LIVE_TS)
	$(MEDIA_TEST)/ts-test --sync media/test/tone.ac3 media/test/five-one.eac3 ac3 48000 2 media/test/fixtures/ac3/ac3-preroll-0.ts \
		ac3 48000 2 media/test/fixtures/ac3/ac3-preroll-1.ts eac3 48000 6 media/test/fixtures/ac3/ac3-preroll-2.ts
	$(MEDIA_TEST)/ffmpeg-demux-test $(LIVE)
	$(MEDIA_TEST)/ffmpeg-demux-test $(VOD)
	$(MEDIA_TEST)/ffmpeg-demux-test media/test/eac3-five-one-init.mp4 media/test/eac3-five-one-seg-a.mp4 media/test/eac3-five-one-seg-b.mp4
	$(MEDIA_TEST)/ffmpeg-demux-test --sets-on-keyframes media/test/fixtures/annexb/sets-on-first-keyframe.ts
	$(MEDIA_TEST)/audio-formats-test media/test/codecs
	$(foreach codec,opus flac,PLAYER_AUDIO_FORMATS=1 $(MEDIA_TEST)/ffmpeg-demux-test $(addprefix media/test/codecs/tone-$(codec)-hls-,init.mp4 seg-a.mp4 seg-b.mp4) &&) true
	$(MEDIA_TEST)/append-parser-test -- $(LIVE) -- $(VOD)
	$(if $(DASH),$(MEDIA_TEST)/append-parser-test -- $(DASH_FILES))
	$(if $(MSE_CLIP),$(MEDIA_TEST)/append-parser-test --times -- $(MSE_CLIP_FILES))
	$(MEDIA_TEST)/hls-test $(PLAYLISTS)
	$(MEDIA_TEST)/pick-test
	$(MEDIA_TEST)/frame-quality-test
	$(MEDIA_TEST)/h264-test
	$(MEDIA_TEST)/mpeg2-test $(MPEG2_CLIPS)
	$(MEDIA_TEST)/clip-report-test
	$(MEDIA_TEST)/audio-position-test
	$(MEDIA_TEST)/router-test
	$(MEDIA_TEST)/element-test
	$(MEDIA_TEST)/replay-test
	$(MEDIA_TEST)/vodtest-runner-test
	$(MEDIA_TEST)/hardware-h264-test
	$(MEDIA_TEST)/range-fetch-test $(MEDIA_TEST)/vod-progressive.mp4
	$(if $(CLIPS),python3 media/test/tools/mp4-layouts.py $(CLIPS)/twitch-clip-720p60.mp4 $(MEDIA_TEST)/layouts)
	$(MEDIA_TEST)/ffmpeg-backend-test $(PLAYLISTS) $(VOD) $(MEDIA_TEST)/vod-progressive.mp4 \
		$(if $(CLIPS),$(CLIPS)/twitch-clip-720p60.mp4 $(CLIPS)/twitch-clip-480p30.mp4 \
			$(addprefix $(MEDIA_TEST)/layouts/twitch-clip-720p60-,moov-end.mp4 late-start.mp4))
	$(MEDIA_TEST)/ffmpeg-backend-test --audio aac media/test/tone.aac mp3 ../leanback/bamboo-0a0d8c75/sound/cross-back.mp3 \
		mp3 media/test/cross-back-mp3.m4a ac3 media/test/ac3-tone.m4a ac3 media/test/tone.ac3 eac3 media/test/five-one.eac3
	PLAYER_AUDIO_FORMATS=1 $(MEDIA_TEST)/ffmpeg-backend-test --audio opus media/test/codecs/tone-opus.ogg vorbis media/test/codecs/tone-vorbis.ogg \
		flac media/test/codecs/tone.flac opus media/test/codecs/tone-opus.mp4 flac media/test/codecs/tone-flac.mp4
	$(MEDIA_TEST)/sample-sink-test $(VOD) $(LIVE)
	$(MEDIA_TEST)/audio-hole-test media/test/tone.aac
	$(MEDIA_TEST)/ffmpeg-backend-test --made $(TAIL)/video-tail.mp4 $(TAIL)/long-gop.mp4
	$(MEDIA_TEST)/video-tail-test $(TAIL)
	$(MEDIA_TEST)/audio-hole-test --tap media/test/tone.aac
	$(MEDIA_TEST)/audio-hole-test --vod --tap media/test/tone.aac
	$(MEDIA_TEST)/audio-hole-test --rate 2 media/test/tone.aac
	$(MEDIA_TEST)/audio-hole-test --rate 0.5 --tap media/test/tone.aac
	$(MEDIA_TEST)/player-live --fixtures media/test/fixtures/ads ts-preroll 8 2 1 1
	$(MEDIA_TEST)/player-live --fixtures media/test/fixtures/ads ts-midroll-source 12 3 2 3
	$(MEDIA_TEST)/player-live --fixtures media/test/fixtures/ads fmp4-preroll 10 2 1 1
	$(MEDIA_TEST)/player-live --fixtures media/test/fixtures/ads ts-midroll-source 12 4 2 3 3:home:3 3.5:acquire
	$(MEDIA_TEST)/player-live --fixtures media/test/fixtures/ac3 ac3-preroll 8 2 1 1 --sound AC-3,E-AC-3
	$(MEDIA_TEST)/switch-test $(LIVE) $(VOD)
	$(MEDIA_TEST)/ad-fixtures-test
	$(MEDIA_TEST)/load-budget-test
	$(MEDIA_TEST)/release-policy-test
	$(MEDIA_TEST)/script-timing-test
	$(MEDIA_TEST)/audio-layers-test
	$(MEDIA_TEST)/player-health-test
	$(MEDIA_TEST)/core-load-test
	$(MEDIA_TEST)/end-of-run-test
	$(if $(CLIPS),$(MEDIA_TEST)/cadence-test $(CADENCE_1080) --reorder 1 $(CADENCE_KEPT_UP) $(CLIPS)/2-1080p60-0.ts 10)
	$(if $(CLIPS),$(MEDIA_TEST)/cadence-test $(CADENCE_1080) --reorder 0 $(CADENCE_KEPT_UP) $(CLIPS)/2-1080p60-0.ts 10)
	$(if $(CLIPS),$(MEDIA_TEST)/cadence-test $(CADENCE_720) --reorder 1 $(CADENCE_UNTOUCHED) $(CLIPS)/1-720p60-0.ts 10)
	$(if $(CLIPS),$(MEDIA_TEST)/cadence-test $(CADENCE_1080) --reorder 1 $(CADENCE_SEEK) $(CLIPS)/2-1080p60-0.ts 10)
	$(if $(CLIPS),$(MEDIA_TEST)/cadence-test --software $(CADENCE_1080) --reorder 1 $(CADENCE_KEPT_UP) --expect bdrops=1 $(CLIPS)/2-1080p60-0.ts 10)
	$(if $(CLIPS),$(MEDIA_TEST)/cadence-test --software $(CADENCE_720) --reorder 1 $(CADENCE_SOFTWARE_UNTOUCHED) $(CLIPS)/1-720p60-0.ts 10)
	$(if $(CLIPS),$(MEDIA_TEST)/cadence-test --software $(CADENCE_1080) --reorder 1 $(CADENCE_SEEK) $(CLIPS)/2-1080p60-0.ts 10)
	$(if $(CLIPS),$(MEDIA_TEST)/cadence-test $(CADENCE_720) --reorder 1 $(CADENCE_RATE_CAPPED) $(CLIPS)/1-720p60-0.ts 10)
	$(if $(CLIPS),$(MEDIA_TEST)/cadence-test --reorder 1 $(CADENCE_RATE_FAST) $(CLIPS)/1-720p60-0.ts 10)
	$(if $(CLIPS),$(MEDIA_TEST)/cadence-test $(CADENCE_1080) --reorder 1 $(CADENCE_RATE_1080) $(CLIPS)/2-1080p60-0.ts 10)
	$(if $(CLIPS),$(MEDIA_TEST)/cadence-test $(CADENCE_720) --reorder 1 $(CADENCE_RATE_HALF) $(CLIPS)/1-720p60-0.ts 10)
	$(if $(CLIPS),$(MEDIA_TEST)/cadence-test $(CADENCE_720) --reorder 1 $(CADENCE_RATE_SEEK) $(CLIPS)/1-720p60-0.ts 10)

# The audio layer's owner and voice allocator, with AudioOutput on them, over the fake AX.
# The real AudioOutput.cpp over the fake AX, under the sanitizers.
REAL_AUDIO := media/AudioOutput.cpp media/test/fakes/ax.cpp media/audio/Voices.cpp media/audio/Output.cpp \
	media/audio/HoldTrace.cpp media/audio/Layout.cpp
REAL_AUDIO_DEPS := media/test/audio-output-test.cpp $(REAL_AUDIO) $(wildcard media/audio/*.h) media/AudioOutput.h \
	media/AudioPosition.h media/AudioHandoff.h media/Thread.h media/test/fakes/FakeAx.h $(wildcard media/test/fakes/include/*/*.h)

$(MEDIA_TEST)/audio-output-test: $(REAL_AUDIO_DEPS)
	mkdir -p $(MEDIA_TEST)
	c++ -std=c++17 -O1 -g -Wall -Wextra -pthread -fsanitize=address,undefined -fno-omit-frame-pointer $(PLAYER_FLAGS) \
		-Imedia/test/fakes/include -Imedia/test/fakes -Imedia -o $@ media/test/audio-output-test.cpp $(REAL_AUDIO)

$(MEDIA_TEST)/audio-output-tsan: $(REAL_AUDIO_DEPS)
	mkdir -p $(MEDIA_TEST)
	c++ -std=c++17 -O1 -g -Wall -Wextra -pthread -fsanitize=thread $(PLAYER_FLAGS) \
		-Imedia/test/fakes/include -Imedia/test/fakes -Imedia -o $@ media/test/audio-output-test.cpp $(REAL_AUDIO)

$(MEDIA_TEST)/end-trace-test: media/test/end-trace-test.cpp media/EndTrace.h
	mkdir -p $(MEDIA_TEST)
	c++ -std=c++17 -O1 -g -Wall -Wextra -fsanitize=address,undefined -fno-omit-frame-pointer -Imedia -o $@ media/test/end-trace-test.cpp

$(MEDIA_TEST)/audio-feed-test: media/test/audio-feed-test.cpp media/AudioFeed.h media/PlayerTuning.h
	mkdir -p $(MEDIA_TEST)
	c++ -std=c++17 -O1 -g -Wall -Wextra -fsanitize=address,undefined -fno-omit-frame-pointer -Imedia -o $@ media/test/audio-feed-test.cpp

$(MEDIA_TEST)/audio-layers-test: media/test/audio-layers-test.cpp $(FAKE_AUDIO) $(wildcard media/audio/*.h) media/AudioOutput.h \
		media/AudioPosition.h media/test/fakes/FakeAx.h media/test/fakes/FakeAudio.h $(wildcard media/test/fakes/include/*/*.h)
	mkdir -p $(MEDIA_TEST)
	c++ -std=c++17 -O1 -Wall -Wextra -pthread $(PLAYER_FLAGS) -Imedia/test/fakes/include -Imedia/test/fakes -Imedia -o $@ \
		media/test/audio-layers-test.cpp $(FAKE_AUDIO)

# The ring guard on a looping voice with a fake clock, and the feed's and AX frames' watches.
$(MEDIA_TEST)/audio-load-test: media/test/audio-load-test.cpp media/audio/RingGuard.h media/audio/FrameWatch.h media/FeedWatch.h
	mkdir -p $(MEDIA_TEST)
	c++ -std=c++17 -O1 -Wall -Wextra -Imedia -o $@ media/test/audio-load-test.cpp

# The SPS and slice checks need no captured samples.
# WebVTT subtitle segments and 608 captions in built access units, on the Mac.
captions-inband-test: $(MEDIA_TEST)/captions-inband-test
	$(MEDIA_TEST)/captions-inband-test

$(MEDIA_TEST)/captions-inband-test: media/test/captions-inband-test.cpp media/WebVtt.cpp media/WebVtt.h media/Cea608.cpp \
		media/Cea608.h media/TextTracks.h
	mkdir -p $(MEDIA_TEST)
	c++ -std=c++17 -O1 -g -fsanitize=address,undefined -Wall -Wextra -Imedia -o $@ media/test/captions-inband-test.cpp \
		media/WebVtt.cpp media/Cea608.cpp

# HlsSubtitles following a WebVTT rendition from a fake fetcher, on the Mac.
hls-subtitles-test: $(MEDIA_TEST)/hls-subtitles-test
	$(MEDIA_TEST)/hls-subtitles-test

$(MEDIA_TEST)/hls-subtitles-test: media/test/hls-subtitles-test.cpp media/HlsSubtitles.cpp media/HlsSubtitles.h media/WebVtt.cpp \
		media/WebVtt.h media/Hls.cpp media/Hls.h media/Fetcher.h media/Thread.h media/TextTracks.h
	mkdir -p $(MEDIA_TEST)
	c++ -std=c++17 -O1 -g -fsanitize=address,undefined -Wall -Wextra -Imedia -o $@ media/test/hls-subtitles-test.cpp \
		media/HlsSubtitles.cpp media/WebVtt.cpp media/Hls.cpp

h264-test: $(MEDIA_TEST)/h264-test
	$(MEDIA_TEST)/h264-test

$(MEDIA_TEST)/h264-test: media/test/h264-test.cpp media/H264.cpp media/H264.h
	mkdir -p $(MEDIA_TEST)
	c++ -std=c++17 -O1 -Wall -Wextra -fsanitize=undefined -fno-sanitize-recover=undefined -Imedia -o $@ media/test/h264-test.cpp media/H264.cpp

# Built from syntax, so it needs no clips. FILES adds a report on each clip named.
clip-report-test: $(MEDIA_TEST)/clip-report-test
	$(MEDIA_TEST)/clip-report-test $(FILES)

$(MEDIA_TEST)/clip-report-test: media/test/clip-report-test.cpp media/ClipReport.cpp media/ClipReport.h media/BigEndian.h media/H264.cpp media/H264.h
	mkdir -p $(MEDIA_TEST)
	c++ -std=c++17 -O1 -Wall -Wextra -Imedia -o $@ media/test/clip-report-test.cpp media/ClipReport.cpp media/H264.cpp

$(MEDIA_TEST)/fmp4-test: media/test/fmp4-test.cpp media/Fmp4Demuxer.cpp media/Fmp4Demuxer.h media/BigEndian.h
	mkdir -p $(MEDIA_TEST)
	c++ -std=c++17 -O1 -Wall -Wextra -Imedia -o $@ media/test/fmp4-test.cpp media/Fmp4Demuxer.cpp

$(MEDIA_TEST)/aac-test: media/test/aac-test.cpp media/AacDecoder.cpp media/AacDecoder.h media/Fmp4Demuxer.cpp \
		media/Fmp4Demuxer.h media/BigEndian.h $(FFMPEG_HOST)/lib/libavcodec.a
	mkdir -p $(MEDIA_TEST)
	c++ -std=c++17 -O2 -Wall -Wextra -Imedia -I$(FFMPEG_HOST)/include -o $@ media/test/aac-test.cpp \
		media/AacDecoder.cpp media/Fmp4Demuxer.cpp $(FFMPEG_HOST)/lib/libavcodec.a $(FFMPEG_HOST)/lib/libswresample.a \
		$(FFMPEG_HOST)/lib/libavutil.a

$(MEDIA_TEST)/audio-decode-test: media/test/audio-decode-test.cpp media/AudioDecoder.cpp media/AudioDecoder.h \
		media/audio/Layout.cpp media/audio/Loudness.cpp media/audio/Layout.h media/AacDecoder.cpp media/AacDecoder.h media/Fmp4Demuxer.cpp media/Fmp4Demuxer.h media/BigEndian.h $(FFMPEG_HOST)/lib/libavcodec.a
	mkdir -p $(MEDIA_TEST)
	c++ -std=c++17 -O2 -Wall -Wextra -Imedia -I$(FFMPEG_HOST)/include -o $@ media/test/audio-decode-test.cpp \
		media/AudioDecoder.cpp media/audio/Layout.cpp media/audio/Loudness.cpp media/AacDecoder.cpp media/Fmp4Demuxer.cpp $(FFMPEG_HOST)/lib/libavformat.a \
		$(FFMPEG_HOST)/lib/libavcodec.a $(FFMPEG_HOST)/lib/libswresample.a $(FFMPEG_HOST)/lib/libavutil.a

# AC-3 5.1 against AAC stereo at the TV and the GamePad, before and after the level stage, with the
# clips make-level-clips.py made. make level-test runs it without the captures.
$(MEDIA_TEST)/level-test: media/test/level-test.cpp media/AudioDecoder.cpp media/AudioDecoder.h media/audio/Layout.cpp \
		media/audio/Layout.h media/audio/Loudness.cpp media/audio/Loudness.h $(FFMPEG_HOST)/lib/libavcodec.a
	mkdir -p $(MEDIA_TEST)
	c++ -std=c++17 -O2 -Wall -Wextra -Imedia -I$(FFMPEG_HOST)/include -o $@ media/test/level-test.cpp media/AudioDecoder.cpp \
		media/audio/Layout.cpp media/audio/Loudness.cpp $(FFMPEG_HOST)/lib/libavformat.a $(FFMPEG_HOST)/lib/libavcodec.a \
		$(FFMPEG_HOST)/lib/libswresample.a $(FFMPEG_HOST)/lib/libavutil.a

.PHONY: level-test
level-test: $(MEDIA_TEST)/level-test
	$(MEDIA_TEST)/level-test media/test/levels

# decodeAudioData's decoding against FFmpeg's own, with an M4A, a checked-in MP3 and the WAV it
# was made from. make audio-file-test runs it without the captures.
AUDIO_FILES := media/test/five-one.m4a ../leanback/bamboo-0a0d8c75/sound/cross-enter.mp3 \
	../leanback/bamboo-0a0d8c75/sound/cross-enter.wav
$(MEDIA_TEST)/audio-file-test: media/test/audio-file-test.cpp media/AudioFile.cpp media/AudioFile.h media/AudioDecoder.cpp \
		media/AudioDecoder.h media/audio/Layout.cpp media/audio/Loudness.cpp media/audio/Layout.h media/FfmpegDemuxer.cpp media/FfmpegDemuxer.h media/BigEndian.h media/Demuxer.h \
		$(FFMPEG_HOST)/lib/libavcodec.a
	mkdir -p $(MEDIA_TEST)
	c++ -std=c++17 -O1 -Wall -Wextra -Imedia -I$(FFMPEG_HOST)/include -o $@ media/test/audio-file-test.cpp \
		media/AudioFile.cpp media/AudioDecoder.cpp media/audio/Layout.cpp media/audio/Loudness.cpp media/FfmpegDemuxer.cpp $(FFMPEG_HOST)/lib/libavformat.a \
		$(FFMPEG_HOST)/lib/libavcodec.a $(FFMPEG_HOST)/lib/libswresample.a $(FFMPEG_HOST)/lib/libavutil.a

.PHONY: audio-file-test
audio-file-test: $(MEDIA_TEST)/audio-file-test
	$(MEDIA_TEST)/audio-file-test $(AUDIO_FILES)

$(MEDIA_TEST)/ts-test: media/test/ts-test.cpp media/TsDemuxer.cpp media/TsDemuxer.h media/BigEndian.h media/Demuxer.h media/H264.cpp media/H264.h \
		media/Mpeg2.cpp media/Mpeg2.h
	mkdir -p $(MEDIA_TEST)
	c++ -std=c++17 -O1 -Wall -Wextra -Imedia -o $@ media/test/ts-test.cpp media/TsDemuxer.cpp media/H264.cpp media/Mpeg2.cpp

$(MEDIA_TEST)/ffmpeg-demux-test: media/test/ffmpeg-demux-test.cpp media/FfmpegDemuxer.cpp media/FfmpegDemuxer.h \
		media/Fmp4Demuxer.cpp media/Fmp4Demuxer.h media/BigEndian.h media/Demuxer.h $(FFMPEG_HOST)/lib/libavcodec.a
	mkdir -p $(MEDIA_TEST)
	c++ -std=c++17 -O1 -Wall -Wextra -Imedia -I$(FFMPEG_HOST)/include -o $@ media/test/ffmpeg-demux-test.cpp \
		media/FfmpegDemuxer.cpp media/Fmp4Demuxer.cpp $(FFMPEG_HOST)/lib/libavformat.a $(FFMPEG_LIBS)

$(MEDIA_TEST)/audio-formats-test: media/test/audio-formats-test.cpp media/FfmpegDemuxer.cpp media/FfmpegDemuxer.h media/BigEndian.h media/AudioDecoder.cpp \
		media/AudioDecoder.h media/audio/Layout.cpp media/audio/Loudness.cpp media/Demuxer.h $(FFMPEG_HOST)/lib/libavcodec.a
	mkdir -p $(MEDIA_TEST)
	c++ -std=c++17 -O1 -Wall -Wextra -Imedia -I$(FFMPEG_HOST)/include -o $@ media/test/audio-formats-test.cpp media/FfmpegDemuxer.cpp \
		media/AudioDecoder.cpp media/audio/Layout.cpp media/audio/Loudness.cpp $(FFMPEG_HOST)/lib/libavformat.a $(FFMPEG_LIBS)

$(MEDIA_TEST)/pick-test: media/test/pick-test.cpp media/Picker.h
	mkdir -p $(MEDIA_TEST)
	c++ -std=c++17 -O1 -Wall -Wextra -Imedia -o $@ media/test/pick-test.cpp

$(MEDIA_TEST)/frame-quality-test: media/test/frame-quality-test.cpp media/FrameQuality.h
	mkdir -p $(MEDIA_TEST)
	c++ -std=c++17 -O1 -Wall -Wextra -Imedia -o $@ media/test/frame-quality-test.cpp

$(MEDIA_TEST)/load-budget-test: media/test/load-budget-test.cpp port/Source/WebKitLegacy/wiiu/LoadBudget.h
	mkdir -p $(MEDIA_TEST)
	c++ -std=c++17 -O1 -Wall -Wextra -Iport/Source/WebKitLegacy/wiiu -o $@ media/test/load-budget-test.cpp

$(MEDIA_TEST)/release-policy-test: media/test/release-policy-test.cpp port/Source/WebKitLegacy/wiiu/ReleasePolicy.h
	mkdir -p $(MEDIA_TEST)
	c++ -std=c++17 -O1 -Wall -Wextra -Iport/Source/WebKitLegacy/wiiu -o $@ media/test/release-policy-test.cpp

$(MEDIA_TEST)/script-timing-test: media/test/script-timing-test.cpp port/Source/WTF/wtf/wiiu/ScriptTiming.h
	mkdir -p $(MEDIA_TEST)
	c++ -std=c++17 -O1 -Wall -Wextra -Iport/Source/WTF/wtf/wiiu -o $@ media/test/script-timing-test.cpp

$(MEDIA_TEST)/memory-watchdog-test: media/test/memory-watchdog-test.cpp port/Source/WTF/wtf/wiiu/MemoryWatchdog.h
	mkdir -p $(MEDIA_TEST)
	c++ -std=c++17 -O1 -Wall -Wextra -Iport/Source/WTF/wtf/wiiu -o $@ media/test/memory-watchdog-test.cpp

$(MEDIA_TEST)/thread-times-test: media/test/thread-times-test.cpp port/Source/WTF/wtf/wiiu/ThreadTimes.h
	mkdir -p $(MEDIA_TEST)
	c++ -std=c++17 -O1 -Wall -Wextra -Iport/Source/WTF/wtf/wiiu -o $@ media/test/thread-times-test.cpp

$(MEDIA_TEST)/locale-language-test: media/test/locale-language-test.cpp port/Source/WTF/wtf/wiiu/LocaleLanguage.h
	mkdir -p $(MEDIA_TEST)
	c++ -std=c++17 -O1 -Wall -Wextra -Iport/Source/WTF/wtf/wiiu -o $@ media/test/locale-language-test.cpp

$(MEDIA_TEST)/player-health-test: media/test/player-health-test.cpp media/PlayerHealth.h port/Source/WebKitLegacy/wiiu/BiscottiInternal.h
	mkdir -p $(MEDIA_TEST)
	c++ -std=c++17 -O1 -Wall -Wextra -Imedia -Iport/Source/WebKitLegacy/wiiu -o $@ media/test/player-health-test.cpp

# The CPU meter's arithmetic: idle gaps, calibration and each core's busy percent.
$(MEDIA_TEST)/core-load-test: media/test/core-load-test.cpp media/CoreLoad.h
	mkdir -p $(MEDIA_TEST)
	c++ -std=c++17 -O1 -Wall -Wextra -Imedia -o $@ media/test/core-load-test.cpp

# A test app's last loop once its run is over, and the watch on it.
$(MEDIA_TEST)/end-of-run-test: media/test/end-of-run-test.cpp media/EndOfRun.h
	mkdir -p $(MEDIA_TEST)
	c++ -std=c++17 -O1 -Wall -Wextra -Imedia -o $@ media/test/end-of-run-test.cpp

$(MEDIA_TEST)/pcm-convert-test: media/test/pcm-convert-test.cpp media/PcmConvert.h
	mkdir -p $(MEDIA_TEST)
	c++ -std=c++17 -O1 -Wall -Wextra -fsanitize=address,undefined -Imedia -o $@ media/test/pcm-convert-test.cpp

$(MEDIA_TEST)/url-log-test: media/test/url-log-test.cpp media/UrlLog.h
	mkdir -p $(MEDIA_TEST)
	c++ -std=c++17 -O1 -Wall -Wextra -fsanitize=address,undefined -Imedia -o $@ media/test/url-log-test.cpp

# Byte ranges past 64 bits, a whole answer cut to one, and ID3 extended headers past their tag,
# under ASan and UBSan.
$(MEDIA_TEST)/media-bounds-test: media/test/media-bounds-test.cpp media/Fetcher.h media/Hls.cpp media/Hls.h media/TsDemuxer.cpp \
		media/TsDemuxer.h media/BigEndian.h media/Demuxer.h media/H264.cpp media/Mpeg2.cpp
	mkdir -p $(MEDIA_TEST)
	c++ -std=c++17 -O1 -g -Wall -Wextra -fsanitize=address,undefined -fno-sanitize-recover=all -Imedia -o $@ media/test/media-bounds-test.cpp \
		media/Hls.cpp media/TsDemuxer.cpp media/H264.cpp media/Mpeg2.cpp

$(MEDIA_TEST)/probe-fetcher-test: media/test/probe-fetcher-test.cpp media/ProbeFetcher.h media/CurlFetcher.h media/Fetcher.h
	mkdir -p $(MEDIA_TEST)
	c++ -std=c++17 -O1 -Wall -Wextra -Imedia -o $@ media/test/probe-fetcher-test.cpp

$(MEDIA_TEST)/playback-rate-test: media/test/playback-rate-test.cpp media/PlaybackRate.h
	mkdir -p $(MEDIA_TEST)
	c++ -std=c++17 -O1 -Wall -Wextra -fsanitize=address,undefined -Imedia -o $@ media/test/playback-rate-test.cpp

$(MEDIA_TEST)/audio-position-test: media/test/audio-position-test.cpp media/AudioPosition.h media/AudioOutput.h \
		$(FAKE_AUDIO) media/test/fakes/FakeAudio.h $(wildcard media/test/fakes/include/*/*.h)
	mkdir -p $(MEDIA_TEST)
	c++ -std=c++17 -O1 -Wall -Wextra -pthread -Imedia -Imedia/test/fakes -Imedia/test/fakes/include -o $@ \
		media/test/audio-position-test.cpp $(FAKE_AUDIO)

$(MEDIA_TEST)/quality-step-test: media/test/quality-step-test.cpp media/QualityStep.h port/Source/WebKitLegacy/wiiu/Biscotti.h
	mkdir -p $(MEDIA_TEST)
	c++ -std=c++17 -O1 -Wall -Wextra -Imedia -Iport/Source/WebKitLegacy/wiiu -o $@ media/test/quality-step-test.cpp

$(MEDIA_TEST)/vod-units-test: media/test/vod-units-test.cpp media/VodReader.h media/ClipRung.h
	mkdir -p $(MEDIA_TEST)
	c++ -std=c++17 -O1 -Wall -Wextra -Imedia -Iport/Source/WebKitLegacy/wiiu -o $@ media/test/vod-units-test.cpp

$(MEDIA_TEST)/decoder-fit-test: media/test/decoder-fit-test.cpp media/DecoderFit.h
	mkdir -p $(MEDIA_TEST)
	c++ -std=c++17 -O1 -Wall -Wextra -Imedia -o $@ media/test/decoder-fit-test.cpp

$(MEDIA_TEST)/clip-rung-test: media/test/clip-rung-test.cpp media/ClipRung.h media/H264.cpp media/H264.h
	mkdir -p $(MEDIA_TEST)
	c++ -std=c++17 -O1 -Wall -Wextra -Imedia -o $@ media/test/clip-rung-test.cpp media/H264.cpp

$(MEDIA_TEST)/router-test: media/test/router-test.cpp media/Router.cpp media/Router.h media/Backend.h media/SampleSink.h media/Hls.cpp media/Hls.h \
		media/Fetcher.h media/Thread.h media/ScreenWake.h media/test/fakes/FakeBackend.h
	mkdir -p $(MEDIA_TEST)
	c++ -std=c++17 -O1 -Wall -Wextra -pthread -Imedia/test/fakes/include -Imedia/test/fakes -Imedia -Ipresent \
		-Iport/Source/WebKitLegacy/wiiu -o $@ media/test/router-test.cpp media/Router.cpp media/Hls.cpp

$(MEDIA_TEST)/element-test: media/test/element-test.cpp media/ElementRouter.cpp media/ElementRouter.h media/ElementPlayer.h \
		media/Router.cpp media/Router.h media/Backend.h media/SampleSink.h media/Hls.cpp media/Hls.h media/Fetcher.h \
		media/Thread.h media/StartRule.h media/ScreenOwner.h media/test/fakes/FakeBackend.h
	mkdir -p $(MEDIA_TEST)
	c++ -std=c++17 -O1 -Wall -Wextra -pthread -Imedia/test/fakes/include -Imedia/test/fakes -Imedia -Ipresent \
		-Iport/Source/WebKitLegacy/wiiu -o $@ media/test/element-test.cpp media/ElementRouter.cpp media/Router.cpp \
		media/Hls.cpp

# The engine's SourceBuffer parse step over captured fragmented MP4, DASH and HLS alike.
$(MEDIA_TEST)/append-parser-test: media/test/append-parser-test.cpp media/AppendParser.cpp media/AppendParser.h \
		media/Fmp4Demuxer.cpp media/Fmp4Demuxer.h media/BigEndian.h media/Demuxer.h
	mkdir -p $(MEDIA_TEST)
	c++ -std=c++17 -O1 -Wall -Wextra -Imedia -o $@ media/test/append-parser-test.cpp media/AppendParser.cpp media/Fmp4Demuxer.cpp

# The controls an app draws over a <video>, from recorded runs of element states.
$(MEDIA_TEST)/media-controls-test: media/test/media-controls-test.cpp present/MediaControls.h \
		port/Source/WebKitLegacy/wiiu/BiscottiBrowsing.h port/Source/WebKitLegacy/wiiu/Biscotti.h
	mkdir -p $(MEDIA_TEST)
	c++ -std=c++17 -O1 -Wall -Wextra -Ipresent -Iport/Source/WebKitLegacy/wiiu -o $@ media/test/media-controls-test.cpp

# The full-screen player's GamePad bar, from recorded runs of element states and input.
$(MEDIA_TEST)/media-toolbar-test: media/test/media-toolbar-test.cpp present/MediaToolbar.h present/MediaControls.h present/GamePadGestures.h \
		port/Source/WebKitLegacy/wiiu/BiscottiBrowsing.h port/Source/WebKitLegacy/wiiu/Biscotti.h
	mkdir -p $(MEDIA_TEST)
	c++ -std=c++20 -O1 -Wall -Wextra -Ipresent -Iport/Source/WebKitLegacy/wiiu -o $@ media/test/media-toolbar-test.cpp

# Subtitles and captions: a cue's text read into styled lines and the cues placed over a picture.
$(MEDIA_TEST)/captions-test: media/test/captions-test.cpp present/Captions.h port/Source/WebKitLegacy/wiiu/BiscottiBrowsing.h \
		port/Source/WebKitLegacy/wiiu/Biscotti.h
	mkdir -p $(MEDIA_TEST)
	c++ -std=c++20 -O1 -Wall -Wextra -Ipresent -Iport/Source/WebKitLegacy/wiiu -o $@ media/test/captions-test.cpp

# vodtest's steps, against a backend that plays in simulated time.
$(MEDIA_TEST)/vodtest-runner-test: media/test/vodtest-runner-test.cpp vodtest/Runner.cpp vodtest/Runner.h media/Backend.h \
		media/test/fakes/FakeBackend.h
	mkdir -p $(MEDIA_TEST)
	c++ -std=c++17 -O1 -Wall -Wextra -pthread -Imedia/test/fakes/include -Imedia/test/fakes -Imedia -Ipresent \
		-Iport/Source/WebKitLegacy/wiiu -o $@ media/test/vodtest-runner-test.cpp vodtest/Runner.cpp

# CurlFetcher's body limit and total time, against a server on the loopback.
$(MEDIA_TEST)/curl-fetcher-test: media/test/curl-fetcher-test.cpp media/CurlFetcher.cpp media/CurlFetcher.h media/RedirectHeaders.h media/ConsoleProxy.h media/Fetcher.h
	mkdir -p $(MEDIA_TEST)
	c++ -std=c++17 -O1 -Wall -Wextra -pthread -Imedia -o $@ media/test/curl-fetcher-test.cpp media/CurlFetcher.cpp -lcurl

# RedirectHeaders' rule, then CurlFetcher's use of it against a loopback server that redirects from
# 127.0.0.1 to localhost.
$(MEDIA_TEST)/redirect-headers-test: media/test/redirect-headers-test.cpp media/RedirectHeaders.h
	mkdir -p $(MEDIA_TEST)
	c++ -std=c++17 -O1 -Wall -Wextra -Imedia -o $@ media/test/redirect-headers-test.cpp

$(MEDIA_TEST)/curl-redirect-test: media/test/curl-redirect-test.cpp media/CurlFetcher.cpp media/CurlFetcher.h media/RedirectHeaders.h media/ConsoleProxy.h media/Fetcher.h \
		media/CurlRangeFetcher.cpp media/CurlRangeFetcher.h media/RangeFetcher.h
	mkdir -p $(MEDIA_TEST)
	c++ -std=c++17 -O1 -Wall -Wextra -pthread -Imedia -o $@ media/test/curl-redirect-test.cpp media/CurlFetcher.cpp media/CurlRangeFetcher.cpp -lcurl

# CurlFetcher's connection pool and default console proxy, against servers on the loopback that count
# connections and requests.
$(MEDIA_TEST)/curl-pool-test: media/test/curl-pool-test.cpp media/CurlFetcher.cpp media/CurlFetcher.h media/ConsoleProxy.h media/Fetcher.h
	mkdir -p $(MEDIA_TEST)
	c++ -std=c++17 -O1 -Wall -Wextra -pthread -Imedia -o $@ media/test/curl-pool-test.cpp media/CurlFetcher.cpp -lcurl

# The console proxy getter with fake console settings.
$(MEDIA_TEST)/console-proxy-test: media/test/console-proxy-test.cpp media/ConsoleProxy.h
	mkdir -p $(MEDIA_TEST)
	c++ -std=c++17 -O1 -Wall -Wextra -Imedia -o $@ media/test/console-proxy-test.cpp

# BiscottiNet.h: the link wait, socket tuning, GET and discovery, against a server on the loopback.
$(MEDIA_TEST)/biscotti-net-test: media/test/biscotti-net-test.cpp media/BiscottiNet.cpp media/BiscottiNet.h media/CurlFetcher.cpp media/CurlFetcher.h media/ConsoleProxy.h media/Fetcher.h \
		port/Source/WebKitLegacy/wiiu/Discovery.cpp port/Source/WebKitLegacy/wiiu/Discovery.h
	mkdir -p $(MEDIA_TEST)
	c++ -std=c++17 -O1 -Wall -Wextra -pthread -Imedia -Iport/Source/WebKitLegacy/wiiu -o $@ media/test/biscotti-net-test.cpp media/BiscottiNet.cpp \
		media/CurlFetcher.cpp port/Source/WebKitLegacy/wiiu/Discovery.cpp -lcurl

# The media checks that need no captured media and no FFmpeg, which CI runs.
.PHONY: media-unit-test
media-unit-test: $(MEDIA_TEST)/curl-fetcher-test $(MEDIA_TEST)/redirect-headers-test $(MEDIA_TEST)/curl-redirect-test $(MEDIA_TEST)/curl-pool-test $(MEDIA_TEST)/console-proxy-test $(MEDIA_TEST)/biscotti-net-test $(MEDIA_TEST)/pick-test $(MEDIA_TEST)/frame-quality-test $(MEDIA_TEST)/router-test $(MEDIA_TEST)/element-test \
		$(MEDIA_TEST)/hardware-h264-test $(MEDIA_TEST)/hls-test $(MEDIA_TEST)/jellyfin-hls-test $(MEDIA_TEST)/reddit-hls-test $(MEDIA_TEST)/alt-audio-test $(MEDIA_TEST)/ad-fixtures-test $(MEDIA_TEST)/load-budget-test $(MEDIA_TEST)/release-policy-test $(MEDIA_TEST)/script-timing-test $(MEDIA_TEST)/audio-layers-test $(MEDIA_TEST)/audio-load-test \
		$(MEDIA_TEST)/memory-watchdog-test $(MEDIA_TEST)/thread-times-test $(MEDIA_TEST)/locale-language-test $(MEDIA_TEST)/player-health-test $(MEDIA_TEST)/media-controls-test $(MEDIA_TEST)/media-toolbar-test $(MEDIA_TEST)/captions-test $(MEDIA_TEST)/captions-inband-test $(MEDIA_TEST)/hls-subtitles-test $(MEDIA_TEST)/audio-tap-test $(MEDIA_TEST)/h264-test \
		$(MEDIA_TEST)/wav-test $(MEDIA_TEST)/support-answer-test $(MEDIA_TEST)/capabilities-answer-test $(MEDIA_TEST)/fmp4-refuse-test $(MEDIA_TEST)/core-load-test $(MEDIA_TEST)/end-of-run-test \
		$(MEDIA_TEST)/layout-test $(MEDIA_TEST)/software-video-test $(MEDIA_TEST)/quality-step-test $(MEDIA_TEST)/vod-units-test $(MEDIA_TEST)/clip-rung-test $(MEDIA_TEST)/decoder-fit-test \
		$(MEDIA_TEST)/hold-trace-test $(MEDIA_TEST)/audio-output-test $(MEDIA_TEST)/audio-output-tsan $(MEDIA_TEST)/audio-feed-test $(MEDIA_TEST)/end-trace-test $(MEDIA_TEST)/playback-rate-test $(MEDIA_TEST)/url-log-test $(MEDIA_TEST)/media-bounds-test $(MEDIA_TEST)/pcm-convert-test $(MEDIA_TEST)/probe-fetcher-test \
		$(MEDIA_TEST)/video-sync-test $(MEDIA_TEST)/read-ahead-test
	$(MEDIA_TEST)/curl-fetcher-test
	$(MEDIA_TEST)/redirect-headers-test
	$(MEDIA_TEST)/curl-redirect-test
	$(MEDIA_TEST)/curl-pool-test
	$(MEDIA_TEST)/console-proxy-test
	$(MEDIA_TEST)/biscotti-net-test
	$(MEDIA_TEST)/playback-rate-test
	$(MEDIA_TEST)/url-log-test
	$(MEDIA_TEST)/media-bounds-test
	$(MEDIA_TEST)/pcm-convert-test
	$(MEDIA_TEST)/probe-fetcher-test
	$(MEDIA_TEST)/hold-trace-test
	python3 ../reference/tools/hold-trace/test_holdsyms.py
	$(MEDIA_TEST)/quality-step-test
	$(MEDIA_TEST)/vod-units-test
	$(MEDIA_TEST)/clip-rung-test $(wildcard $(CLIPS)/twitch-clip-*.mp4)
	$(MEDIA_TEST)/decoder-fit-test
	$(MEDIA_TEST)/pick-test
	$(MEDIA_TEST)/frame-quality-test
	$(MEDIA_TEST)/software-video-test
	$(MEDIA_TEST)/router-test
	$(MEDIA_TEST)/element-test
	$(MEDIA_TEST)/video-sync-test
	$(MEDIA_TEST)/media-controls-test
	$(MEDIA_TEST)/media-toolbar-test
	$(MEDIA_TEST)/captions-test
	$(MEDIA_TEST)/captions-inband-test
	$(MEDIA_TEST)/hls-subtitles-test
	$(MEDIA_TEST)/hardware-h264-test
	$(MEDIA_TEST)/hls-test --tags
	$(MEDIA_TEST)/read-ahead-test
	$(MEDIA_TEST)/jellyfin-hls-test
	$(MEDIA_TEST)/reddit-hls-test
	$(MEDIA_TEST)/alt-audio-test
	$(MEDIA_TEST)/ad-fixtures-test
	$(MEDIA_TEST)/load-budget-test
	$(MEDIA_TEST)/release-policy-test
	$(MEDIA_TEST)/script-timing-test
	$(MEDIA_TEST)/memory-watchdog-test
	$(MEDIA_TEST)/thread-times-test
	$(MEDIA_TEST)/locale-language-test port/Source/WTF/wtf/PlatformWiiU.cmake
	$(MEDIA_TEST)/audio-layers-test
	$(MEDIA_TEST)/audio-output-test
	$(MEDIA_TEST)/audio-feed-test
	$(MEDIA_TEST)/end-trace-test
	$(TSAN_RUN) $(MEDIA_TEST)/audio-output-tsan
	$(MEDIA_TEST)/audio-load-test
	$(MEDIA_TEST)/player-health-test
	$(MEDIA_TEST)/core-load-test
	$(MEDIA_TEST)/end-of-run-test
	$(MEDIA_TEST)/audio-tap-test
	$(MEDIA_TEST)/h264-test
	$(MEDIA_TEST)/wav-test ../wiiu/TwitchU/branding/boot.wav 4.55
	$(MEDIA_TEST)/support-answer-test
	$(MEDIA_TEST)/capabilities-answer-test
	$(MEDIA_TEST)/fmp4-refuse-test
	$(MEDIA_TEST)/layout-test
	if $(MEDIA_TEST)/layout-test --swap-channels >/dev/null; then echo 'swapped rows passed'; exit 1; fi

# The software picture pool and queue with the fake codec, the queue's pictures through Picker on a
# fake audio clock, and the B pictures a slow decoder leaves out.
$(MEDIA_TEST)/software-video-test: media/test/software-video-test.cpp media/SoftwareVideo.cpp media/SoftwareVideo.h \
		media/FakeVideo.cpp media/FakeVideo.h media/VideoDecoder.h media/DecodeStats.h media/PictureKind.h media/Picker.h \
		media/H264.cpp media/H264.h
	mkdir -p $(MEDIA_TEST)
	c++ -std=c++17 -O1 -g -fsanitize=address,undefined -Wall -Wextra -pthread -Imedia/test/fakes/include -Imedia \
		-Ipresent -Iport/Source/WebKitLegacy/wiiu -o $@ media/test/software-video-test.cpp media/SoftwareVideo.cpp \
		media/FakeVideo.cpp media/H264.cpp

# The mix rows each channel gets on the TV and the GamePad, and a swapped pair of rows that has to fail.
# AUDIO_HOLD_TRACE's beat, kept records and stack walks over a made-up PowerPC stack.
$(MEDIA_TEST)/hold-trace-test: media/test/hold-trace-test.cpp media/audio/HoldTrace.h
	mkdir -p $(MEDIA_TEST)
	c++ -std=c++17 -O1 -g -fsanitize=address,undefined -Wall -Wextra -Imedia -o $@ media/test/hold-trace-test.cpp

$(MEDIA_TEST)/layout-test: media/test/layout-test.cpp media/audio/Layout.cpp media/audio/Loudness.cpp media/audio/Layout.h \
		media/audio/Loudness.h
	mkdir -p $(MEDIA_TEST)
	c++ -std=c++17 -O1 -g -fsanitize=address,undefined -Wall -Wextra -Imedia -o $@ media/test/layout-test.cpp media/audio/Layout.cpp media/audio/Loudness.cpp

# The canPlayType and isTypeSupported table, and the demuxer turning away video that isn't H.264.
$(MEDIA_TEST)/support-answer-test: media/test/support-answer-test.cpp media/SupportAnswer.h media/Demuxer.h
	mkdir -p $(MEDIA_TEST)
	c++ -std=c++17 -O1 -Wall -Wextra -Imedia -o $@ media/test/support-answer-test.cpp

$(MEDIA_TEST)/capabilities-answer-test: media/test/capabilities-answer-test.cpp media/CapabilitiesAnswer.h media/DecoderFit.h media/SupportAnswer.h media/Demuxer.h
	mkdir -p $(MEDIA_TEST)
	c++ -std=c++17 -O1 -Wall -Wextra -Imedia -o $@ media/test/capabilities-answer-test.cpp

$(MEDIA_TEST)/fmp4-refuse-test: media/test/fmp4-refuse-test.cpp media/Fmp4Demuxer.cpp media/Fmp4Demuxer.h media/BigEndian.h
	mkdir -p $(MEDIA_TEST)
	c++ -std=c++17 -O1 -g -fsanitize=address,undefined -Wall -Wextra -Imedia -o $@ media/test/fmp4-refuse-test.cpp media/Fmp4Demuxer.cpp

# The WAV reader a voice's one-shot sound comes through, on WAVs it makes and on the TwitchU app's
# boot jingle.
$(MEDIA_TEST)/wav-test: media/test/wav-test.cpp media/audio/Wav.cpp media/audio/Wav.h
	mkdir -p $(MEDIA_TEST)
	c++ -std=c++17 -O1 -Wall -Wextra -Imedia -o $@ media/test/wav-test.cpp media/audio/Wav.cpp

# The ring a page's Web Audio graph reads an element's audio from, with a writer thread and a fake
# render thread, and the same under ThreadSanitizer.
$(MEDIA_TEST)/audio-tap-test: media/test/audio-tap-test.cpp media/AudioTap.h
	mkdir -p $(MEDIA_TEST)
	c++ -std=c++17 -O1 -g -Wall -Wextra -pthread -Imedia -o $@ media/test/audio-tap-test.cpp

audio-tap-tsan: media/test/audio-tap-test.cpp media/AudioTap.h
	mkdir -p $(MEDIA_TEST)
	c++ -std=c++17 -O1 -g -fsanitize=thread -Wall -Wextra -pthread -Imedia -o $(MEDIA_TEST)/audio-tap-tsan \
		media/test/audio-tap-test.cpp
	$(TSAN_RUN) $(MEDIA_TEST)/audio-tap-tsan

# The stitched-ad fixtures through Hls and the demuxers. They're checked in, so CI needs no captures.
$(MEDIA_TEST)/ad-fixtures-test: media/test/ad-fixtures-test.cpp media/Hls.cpp media/Hls.h media/TsDemuxer.cpp \
		media/TsDemuxer.h media/Fmp4Demuxer.cpp media/Fmp4Demuxer.h media/BigEndian.h media/Demuxer.h media/H264.cpp media/H264.h media/Mpeg2.cpp
	mkdir -p $(MEDIA_TEST)
	c++ -std=c++17 -O1 -Wall -Wextra -Imedia -o $@ media/test/ad-fixtures-test.cpp media/Hls.cpp media/TsDemuxer.cpp \
		media/Fmp4Demuxer.cpp media/H264.cpp media/Mpeg2.cpp

# CAPTURES is a folder of captured ad breaks, one folder per channel, which stays out of the repo.
# The fixtures come out the same every time, so after this git diff shows whether anything changed.
.PHONY: ad-fixtures
ad-fixtures:
	$(if $(CAPTURES),,$(error CAPTURES has to name the folder with the captured ad breaks))
	python3 media/test/tools/make-ad-fixtures.py $(CAPTURES) media/test/fixtures/ads

$(MEDIA_TEST)/hardware-h264-test: media/test/hardware-h264-test.cpp media/HardwareH264.cpp media/HardwareH264.h media/DecodePhase.h \
		media/moonlight/decode.h media/test/fakes/decode.cpp media/test/fakes/FakeDecoder.h media/H264.cpp media/H264.h \
		media/DecodeStats.h media/DecoderWatch.h media/DecoderFit.h
	mkdir -p $(MEDIA_TEST)
	c++ -std=c++17 -O1 -Wall -Wextra -pthread -Imedia/test/fakes/include -Imedia/test/fakes -Imedia -o $@ \
		media/test/hardware-h264-test.cpp media/HardwareH264.cpp media/test/fakes/decode.cpp media/H264.cpp

# The VOD's init and segment as one progressive MP4 with moov in front, the way a clip comes, which
# macOS's avconvert makes without decoding anything.
$(MEDIA_TEST)/vod-progressive.mp4: $(VOD)
	mkdir -p $(MEDIA_TEST)
	cat $(VOD) > $(MEDIA_TEST)/vod-fragmented.mp4
	avconvert --preset PresetPassthrough --source $(MEDIA_TEST)/vod-fragmented.mp4 --output $@ --replace > /dev/null

READER_SOURCES := media/VodReader.cpp media/CurlRangeFetcher.cpp media/CurlFetcher.cpp media/FfmpegDemuxer.cpp \
	media/Fmp4Demuxer.cpp media/TsDemuxer.cpp media/H264.cpp media/Mpeg2.cpp
BACKEND_SOURCES := media/FfmpegBackend.cpp media/HlsStream.cpp media/Hls.cpp media/HlsSubtitles.cpp media/WebVtt.cpp media/Cea608.cpp \
	media/HardwareH264.cpp media/ThreadWatch.cpp \
	media/SoftwareVideo.cpp media/FakeVideo.cpp media/FfmpegVideo.cpp \
	media/AudioDecoder.cpp media/AacDecoder.cpp $(READER_SOURCES)
BACKEND_LIBS := $(FFMPEG_HOST)/lib/libavformat.a $(FFMPEG_HOST)/lib/libavcodec.a $(FFMPEG_HOST)/lib/libswresample.a \
	$(FFMPEG_HOST)/lib/libavutil.a -lcurl

# MPEG-2 clips through the demuxers and FFmpeg's decoder into the software picture path, checked
# against the md5 of every picture FFmpeg decodes from the same clip. The header checks run without clips.
# MPEG2_CLIPS names a folder made by media/test/tools/make-mpeg2-clips.py with an
# FFmpeg that has the MPEG-2 encoder, for 480i, 720p60 and 1080i.
$(MEDIA_TEST)/mpeg2-test: media/test/mpeg2-test.cpp $(BACKEND_SOURCES) $(wildcard media/*.h) $(FFMPEG_HOST)/lib/libavcodec.a
	mkdir -p $(MEDIA_TEST)
	c++ -std=c++17 -O1 -g -fsanitize=address,undefined -Wall -Wextra -pthread -Imedia/test/fakes/include -Imedia/test/fakes -Imedia \
		-Ipresent -Iport/Source/WebKitLegacy/wiiu -I$(FFMPEG_HOST)/include -o $@ media/test/mpeg2-test.cpp \
		$(filter-out media/FfmpegBackend.cpp media/HlsStream.cpp media/Hls.cpp media/HlsSubtitles.cpp media/HardwareH264.cpp media/ThreadWatch.cpp media/FakeVideo.cpp, $(BACKEND_SOURCES)) \
		media/audio/Layout.cpp media/audio/Loudness.cpp $(BACKEND_LIBS)

$(MEDIA_TEST)/range-fetch-test: media/test/range-fetch-test.cpp $(READER_SOURCES) $(wildcard media/*.h) \
		$(FFMPEG_HOST)/lib/libavcodec.a
	mkdir -p $(MEDIA_TEST)
	c++ -std=c++17 -O1 -Wall -Wextra -pthread -Imedia -I$(FFMPEG_HOST)/include -o $@ media/test/range-fetch-test.cpp \
		$(READER_SOURCES) $(BACKEND_LIBS)

# PLAYER_FLAGS=-fsanitize=thread builds this one under ThreadSanitizer too.
# Separate audio renditions through FfmpegBackend, over media make-alt-audio-fixtures.sh makes with
# FFMPEG, an ffmpeg with libx264.
FFMPEG ?= ffmpeg
ALT_AUDIO := $(MEDIA_TEST)/alt-audio

$(ALT_AUDIO)/long/en.m3u8: media/test/make-alt-audio-fixtures.sh
	FFMPEG=$(FFMPEG) media/test/make-alt-audio-fixtures.sh $(ALT_AUDIO)

$(MEDIA_TEST)/alt-audio-backend-test: media/test/alt-audio-backend-test.cpp $(BACKEND_SOURCES) $(wildcard media/*.h) \
		$(wildcard media/test/fakes/*) $(wildcard media/audio/*) $(wildcard media/test/fakes/include/*/*.h) $(FFMPEG_HOST)/lib/libavcodec.a
	mkdir -p $(MEDIA_TEST)
	c++ -std=c++17 -O1 -g -Wall -Wextra -pthread $(PLAYER_FLAGS) -Imedia/test/fakes/include -Imedia/test/fakes -Imedia \
		-Ipresent -Iport/Source/WebKitLegacy/wiiu -I$(FFMPEG_HOST)/include -o $@ media/test/alt-audio-backend-test.cpp \
		$(BACKEND_SOURCES) $(FAKE_AUDIO) media/test/fakes/decode.cpp $(BACKEND_LIBS)

.PHONY: alt-audio-backend-test
alt-audio-backend-test: $(MEDIA_TEST)/alt-audio-backend-test $(ALT_AUDIO)/long/en.m3u8
	$(MEDIA_TEST)/alt-audio-backend-test $(ALT_AUDIO)

# Biscotti::Media over real files, with H.264 through the fake console decoder.
BISCOTTI_MEDIA_SOURCES := media/BiscottiMedia.cpp $(READER_SOURCES) media/AudioDecoder.cpp media/HardwareH264.cpp \
	media/SoftwareVideo.cpp media/FfmpegVideo.cpp media/audio/Layout.cpp media/audio/Loudness.cpp

$(MEDIA_TEST)/biscotti-media-test: media/test/biscotti-media-test.cpp $(BISCOTTI_MEDIA_SOURCES) $(wildcard media/*.h) \
		media/test/fakes/decode.cpp $(FFMPEG_HOST)/lib/libavcodec.a
	mkdir -p $(MEDIA_TEST)
	c++ -std=c++17 -O1 -g -Wall -Wextra -pthread -Imedia/test/fakes/include -Imedia/test/fakes -Imedia -Ipresent \
		-Iport/Source/WebKitLegacy/wiiu -I$(FFMPEG_HOST)/include -o $@ media/test/biscotti-media-test.cpp $(BISCOTTI_MEDIA_SOURCES) media/test/fakes/decode.cpp \
		$(BACKEND_LIBS)

# Files through VodReader: two audio tracks, H.264 in MPEG-TS against LitefinU's FFmpeg set, MPEG
# audio in TS, HLS packed audio, and Range sizes, over media make-vod-fixtures.sh makes with FFMPEG.
VOD_FILES := $(MEDIA_TEST)/vod-files

$(VOD_FILES)/six-mbit.mp4: media/test/make-vod-fixtures.sh
	FFMPEG=$(FFMPEG) media/test/make-vod-fixtures.sh $(VOD_FILES)

$(MEDIA_TEST)/vod-file-test: media/test/vod-file-test.cpp $(READER_SOURCES) media/AudioDecoder.cpp media/audio/Layout.cpp media/audio/Loudness.cpp \
		$(wildcard media/*.h) $(FFMPEG_HOST)/lib/libavcodec.a
	mkdir -p $(MEDIA_TEST)
	c++ -std=c++17 -O1 -g -Wall -Wextra -pthread -Imedia -I$(FFMPEG_HOST)/include -o $@ media/test/vod-file-test.cpp \
		$(READER_SOURCES) media/AudioDecoder.cpp media/audio/Layout.cpp media/audio/Loudness.cpp $(BACKEND_LIBS)

.PHONY: vod-file-test
vod-file-test: $(MEDIA_TEST)/vod-file-test $(VOD_FILES)/six-mbit.mp4
	$(MEDIA_TEST)/vod-file-test $(VOD_FILES) deps/ffmpeg-sets.txt ../wiiu/LitefinU/Makefile

# A Jellyfin server's own answers for one item, fetched by hand; the test's header says the layout.
JELLYFIN_HLS ?=

$(MEDIA_TEST)/jellyfin-hls-backend-test: media/test/jellyfin-hls-backend-test.cpp $(BACKEND_SOURCES) $(wildcard media/*.h) \
		$(wildcard media/test/fakes/*) $(wildcard media/audio/*) $(wildcard media/test/fakes/include/*/*.h) $(FFMPEG_HOST)/lib/libavcodec.a
	mkdir -p $(MEDIA_TEST)
	c++ -std=c++17 -O1 -g -Wall -Wextra -pthread $(PLAYER_FLAGS) -Imedia/test/fakes/include -Imedia/test/fakes -Imedia \
		-Ipresent -Iport/Source/WebKitLegacy/wiiu -I$(FFMPEG_HOST)/include -o $@ media/test/jellyfin-hls-backend-test.cpp \
		$(BACKEND_SOURCES) $(FAKE_AUDIO) media/test/fakes/decode.cpp $(BACKEND_LIBS)

.PHONY: jellyfin-hls-backend-test
jellyfin-hls-backend-test: $(MEDIA_TEST)/jellyfin-hls-backend-test
	@test -n "$(JELLYFIN_HLS)" || { echo "set JELLYFIN_HLS to a folder of Jellyfin answers"; exit 2; }
	$(MEDIA_TEST)/jellyfin-hls-backend-test $(JELLYFIN_HLS)

$(MEDIA_TEST)/ffmpeg-backend-test: media/test/ffmpeg-backend-test.cpp $(BACKEND_SOURCES) $(wildcard media/*.h) \
		$(wildcard media/test/fakes/*) $(wildcard media/audio/*) $(wildcard media/test/fakes/include/*/*.h) $(FFMPEG_HOST)/lib/libavcodec.a
	mkdir -p $(MEDIA_TEST)
	c++ -std=c++17 -O1 -g -Wall -Wextra -pthread -D_LIBCPP_HARDENING_MODE=_LIBCPP_HARDENING_MODE_FAST $(PLAYER_FLAGS) \
		-Imedia/test/fakes/include -Imedia/test/fakes -Imedia \
		-Ipresent -Iport/Source/WebKitLegacy/wiiu -I$(FFMPEG_HOST)/include -o $@ media/test/ffmpeg-backend-test.cpp \
		$(BACKEND_SOURCES) $(FAKE_AUDIO) media/test/fakes/decode.cpp $(BACKEND_LIBS)

# The pictures a real clip puts on a 60 Hz screen through FfmpegBackend, with the fake decoder
# taking the console's time over each picture by its type.
$(MEDIA_TEST)/cadence-test: media/test/cadence-test.cpp $(BACKEND_SOURCES) $(wildcard media/*.h) \
		$(wildcard media/test/fakes/*) $(wildcard media/audio/*) $(wildcard media/test/fakes/include/*/*.h) $(FFMPEG_HOST)/lib/libavcodec.a
	mkdir -p $(MEDIA_TEST)
	c++ -std=c++17 -O1 -g -Wall -Wextra -pthread $(PLAYER_FLAGS) -Imedia/test/fakes/include -Imedia/test/fakes -Imedia \
		-Ipresent -Iport/Source/WebKitLegacy/wiiu -I$(FFMPEG_HOST)/include -o $@ media/test/cadence-test.cpp \
		$(BACKEND_SOURCES) $(FAKE_AUDIO) media/test/fakes/decode.cpp $(BACKEND_LIBS)

# FfmpegBackend's pushed source over the same stand-ins, and PLAYER_FLAGS=-fsanitize=thread too.
$(MEDIA_TEST)/sample-sink-test: media/test/sample-sink-test.cpp $(BACKEND_SOURCES) $(wildcard media/*.h) \
		$(wildcard media/test/fakes/*) $(wildcard media/audio/*) $(wildcard media/test/fakes/include/*/*.h) $(FFMPEG_HOST)/lib/libavcodec.a
	mkdir -p $(MEDIA_TEST)
	c++ -std=c++17 -O1 -g -Wall -Wextra -pthread $(PLAYER_FLAGS) -Imedia/test/fakes/include -Imedia/test/fakes -Imedia \
		-Ipresent -Iport/Source/WebKitLegacy/wiiu -I$(FFMPEG_HOST)/include -o $@ media/test/sample-sink-test.cpp \
		$(BACKEND_SOURCES) $(FAKE_AUDIO) media/test/fakes/decode.cpp $(BACKEND_LIBS)

$(MEDIA_TEST)/alt-audio-test: media/test/alt-audio-test.cpp media/Hls.cpp media/Hls.h media/HlsStream.cpp media/HlsStream.h media/Fetcher.h \
		media/Thread.h media/Throughput.h
	mkdir -p $(MEDIA_TEST)
	c++ -std=c++17 -O1 -Wall -Wextra -pthread -Imedia -o $@ media/test/alt-audio-test.cpp media/Hls.cpp media/HlsStream.cpp

$(MEDIA_TEST)/jellyfin-hls-test: media/test/jellyfin-hls-test.cpp media/Hls.cpp media/Hls.h
	mkdir -p $(MEDIA_TEST)
	c++ -std=c++17 -O1 -Wall -Wextra -Imedia -o $@ media/test/jellyfin-hls-test.cpp media/Hls.cpp

$(MEDIA_TEST)/reddit-hls-test: media/test/reddit-hls-test.cpp media/Hls.cpp media/Hls.h
	mkdir -p $(MEDIA_TEST)
	c++ -std=c++17 -O1 -Wall -Wextra -Imedia -o $@ media/test/reddit-hls-test.cpp media/Hls.cpp

$(MEDIA_TEST)/video-sync-test: present/video-sync-test.cpp present/VideoSync.h
	mkdir -p $(MEDIA_TEST)
	c++ -std=c++17 -O1 -Wall -Wextra -Werror -Ipresent -o $@ present/video-sync-test.cpp

$(MEDIA_TEST)/hls-test: media/test/hls-test.cpp media/Hls.cpp media/Hls.h media/HlsStream.cpp media/HlsStream.h media/Fetcher.h \
		media/Thread.h media/Throughput.h media/Retry.h media/EdgeWait.h media/PixelRate.h media/DecoderFit.h media/PrimedFetcher.h
	mkdir -p $(MEDIA_TEST)
	c++ -std=c++17 -O1 -Wall -Wextra -pthread -Imedia -o $@ media/test/hls-test.cpp media/Hls.cpp media/HlsStream.cpp

$(MEDIA_TEST)/read-ahead-test: media/test/read-ahead-test.cpp media/Hls.cpp media/Hls.h media/HlsStream.cpp media/HlsStream.h \
		media/Fetcher.h media/ReadAhead.h media/Thread.h media/Throughput.h media/Retry.h media/EdgeWait.h
	mkdir -p $(MEDIA_TEST)
	c++ -std=c++17 -O1 -Wall -Wextra -pthread -Imedia -o $@ media/test/read-ahead-test.cpp media/Hls.cpp media/HlsStream.cpp

# ReplayFetcher through HlsStream with a clip it makes itself, so it needs no captures and CI runs it
# too.
.PHONY: replay-test
replay-test: $(MEDIA_TEST)/replay-test
	$(MEDIA_TEST)/replay-test

$(MEDIA_TEST)/replay-test: media/test/replay-test.cpp media/ReplayFetcher.cpp media/ReplayFetcher.h media/Hls.cpp media/Hls.h \
		media/HlsStream.cpp media/HlsStream.h media/Fetcher.h media/Thread.h media/Throughput.h
	mkdir -p $(MEDIA_TEST)
	c++ -std=c++17 -O1 -Wall -Wextra -pthread -Imedia -o $@ media/test/replay-test.cpp media/ReplayFetcher.cpp media/Hls.cpp \
		media/HlsStream.cpp

# The checks that play real streams, which don't run on their own. hls-live follows one through
# HlsStream, CurlFetcher and the demuxers, and player-live plays one through the whole player, with
# stand-ins from media/test/fakes for the console's decoder, AX and clock. Each reads its URL from
# a file and takes a proxy from the environment, the way curl does. PLAYER_FLAGS=-fsanitize=thread
# builds the player under ThreadSanitizer. player-live --fixtures plays the stitched-ad fixtures
# from the folder instead, with no network, and media-test runs it on each.
PLAYER_FLAGS ?=
STREAM_SOURCES := media/HlsStream.cpp media/Hls.cpp media/HlsSubtitles.cpp media/WebVtt.cpp media/Cea608.cpp media/CurlFetcher.cpp \
	media/TsDemuxer.cpp media/Fmp4Demuxer.cpp \
	media/H264.cpp media/Mpeg2.cpp media/AacDecoder.cpp

stream-checks: $(MEDIA_TEST)/hls-live $(MEDIA_TEST)/player-live $(MEDIA_TEST)/vod-live $(MEDIA_TEST)/router-live

$(MEDIA_TEST)/hls-live: media/test/hls-live.cpp $(STREAM_SOURCES) $(wildcard media/*.h) $(FFMPEG_HOST)/lib/libavcodec.a
	mkdir -p $(MEDIA_TEST)
	c++ -std=c++17 -O1 -Wall -Wextra -pthread -Imedia -I$(FFMPEG_HOST)/include -o $@ media/test/hls-live.cpp \
		$(STREAM_SOURCES) $(FFMPEG_LIBS) -lcurl

PLAYER_SOURCES := media/StreamPlayer.cpp media/ThreadWatch.cpp media/HardwareH264.cpp media/AudioDecoder.cpp

$(MEDIA_TEST)/player-live: media/test/player-live.cpp media/ReplayFetcher.cpp $(PLAYER_SOURCES) $(STREAM_SOURCES) $(wildcard media/*.h) \
		$(wildcard media/test/fakes/*) $(wildcard media/audio/*) $(wildcard media/test/fakes/include/*/*.h) $(FFMPEG_HOST)/lib/libavcodec.a
	mkdir -p $(MEDIA_TEST)
	c++ -std=c++17 -O1 -g -Wall -Wextra -pthread $(PLAYER_FLAGS) -Imedia/test/fakes/include -Imedia/test/fakes -Imedia \
		-Ipresent -Iport/Source/WebKitLegacy/wiiu -I$(FFMPEG_HOST)/include -o $@ media/test/player-live.cpp \
		$(PLAYER_SOURCES) $(STREAM_SOURCES) media/ReplayFetcher.cpp $(FAKE_AUDIO) media/test/fakes/decode.cpp \
		$(FFMPEG_HOST)/lib/libavcodec.a $(FFMPEG_HOST)/lib/libswresample.a $(FFMPEG_HOST)/lib/libavutil.a -lcurl

SWITCH_SOURCES := $(sort $(PLAYER_SOURCES) $(STREAM_SOURCES) $(BACKEND_SOURCES) media/ReplayFetcher.cpp)

# audio-hole-test plays a stream it makes from media/test/tone.aac, with holes in the audio's times,
# through the whole player and the same fakes, StreamPlayer or FfmpegBackend, and with an AudioTap
# read by a fake render thread. PLAYER_FLAGS=-fsanitize=thread builds it under ThreadSanitizer.
$(MEDIA_TEST)/audio-hole-test: media/test/audio-hole-test.cpp $(SWITCH_SOURCES) $(wildcard media/*.h) \
		$(wildcard media/test/fakes/*) $(wildcard media/audio/*) $(wildcard media/test/fakes/include/*/*.h) $(FFMPEG_HOST)/lib/libavcodec.a
	mkdir -p $(MEDIA_TEST)
	c++ -std=c++17 -O1 -g -Wall -Wextra -pthread $(PLAYER_FLAGS) -Imedia/test/fakes/include -Imedia/test/fakes -Imedia \
		-Ipresent -Iport/Source/WebKitLegacy/wiiu -I$(FFMPEG_HOST)/include -o $@ media/test/audio-hole-test.cpp \
		$(SWITCH_SOURCES) $(FAKE_AUDIO) media/test/fakes/decode.cpp $(BACKEND_LIBS)

# Files make-tail-fixtures.sh makes with FFMPEG: video past the sound's end, and one long group of
# pictures. video-tail-test plays the first through StreamPlayer and FfmpegBackend over HLS.
$(TAIL)/tail.m3u8: media/test/make-tail-fixtures.sh
	FFMPEG=$(FFMPEG) media/test/make-tail-fixtures.sh $(TAIL)

$(MEDIA_TEST)/video-tail-test: media/test/video-tail-test.cpp $(SWITCH_SOURCES) $(wildcard media/*.h) \
		$(wildcard media/test/fakes/*) $(wildcard media/audio/*) $(wildcard media/test/fakes/include/*/*.h) $(FFMPEG_HOST)/lib/libavcodec.a
	mkdir -p $(MEDIA_TEST)
	c++ -std=c++17 -O1 -g -Wall -Wextra -pthread $(PLAYER_FLAGS) -Imedia/test/fakes/include -Imedia/test/fakes -Imedia \
		-Ipresent -Iport/Source/WebKitLegacy/wiiu -I$(FFMPEG_HOST)/include -o $@ media/test/video-tail-test.cpp \
		$(SWITCH_SOURCES) $(FAKE_AUDIO) media/test/fakes/decode.cpp $(BACKEND_LIBS)

# switch-test hands the decoder from StreamPlayer to FfmpegBackend and back, with the same fakes.
# It builds under AddressSanitizer, since a load during setup reading a unit it cleared shows only
# there. PLAYER_FLAGS=-fsanitize=thread builds it under ThreadSanitizer instead.
$(MEDIA_TEST)/switch-test: media/test/switch-test.cpp media/test/switch-test-live.cpp $(SWITCH_SOURCES) $(wildcard media/*.h) $(wildcard media/test/fakes/*) $(wildcard media/audio/*) \
		$(wildcard media/test/fakes/include/*/*.h) $(FFMPEG_HOST)/lib/libavcodec.a
	mkdir -p $(MEDIA_TEST)
	c++ -std=c++17 -O1 -g -Wall -Wextra -pthread $(or $(PLAYER_FLAGS),-fsanitize=address) -Imedia/test/fakes/include -Imedia/test/fakes -Imedia \
		-Ipresent -Iport/Source/WebKitLegacy/wiiu -I$(FFMPEG_HOST)/include -o $@ media/test/switch-test.cpp \
		media/test/switch-test-live.cpp $(SWITCH_SOURCES) $(FAKE_AUDIO) media/test/fakes/decode.cpp $(BACKEND_LIBS)

# vod-live plays a VOD, and a clip's MP4 when given one, through FfmpegBackend with the same fakes.
$(MEDIA_TEST)/vod-live: media/test/vod-live.cpp $(BACKEND_SOURCES) $(wildcard media/*.h) $(wildcard media/test/fakes/*) $(wildcard media/audio/*) \
		$(wildcard media/test/fakes/include/*/*.h) $(FFMPEG_HOST)/lib/libavcodec.a
	mkdir -p $(MEDIA_TEST)
	c++ -std=c++17 -O1 -g -Wall -Wextra -pthread $(PLAYER_FLAGS) -Imedia/test/fakes/include -Imedia/test/fakes -Imedia \
		-Ipresent -Iport/Source/WebKitLegacy/wiiu -I$(FFMPEG_HOST)/include -o $@ media/test/vod-live.cpp \
		$(BACKEND_SOURCES) $(FAKE_AUDIO) media/test/fakes/decode.cpp $(BACKEND_LIBS)

# file-play plays a file at a URL to its end through FfmpegBackend with the same fakes, and says its
# stalls. With media/test/rangeserver.py --rate in front of a file it shows the reader on a slow link.
$(MEDIA_TEST)/file-play: media/test/file-play.cpp $(BACKEND_SOURCES) $(wildcard media/*.h) $(wildcard media/test/fakes/*) $(wildcard media/audio/*) \
		$(wildcard media/test/fakes/include/*/*.h) $(FFMPEG_HOST)/lib/libavcodec.a
	mkdir -p $(MEDIA_TEST)
	c++ -std=c++17 -O1 -g -Wall -Wextra -pthread $(PLAYER_FLAGS) -Imedia/test/fakes/include -Imedia/test/fakes -Imedia \
		-Ipresent -Iport/Source/WebKitLegacy/wiiu -I$(FFMPEG_HOST)/include -o $@ media/test/file-play.cpp \
		$(BACKEND_SOURCES) $(FAKE_AUDIO) media/test/fakes/decode.cpp $(BACKEND_LIBS)

# router-live plays live, a VOD and live again through the apps' PagePlayer, with the same fakes.
$(MEDIA_TEST)/router-live: media/test/router-live.cpp media/PagePlayer.cpp media/Router.cpp $(SWITCH_SOURCES) $(wildcard media/*.h) \
		$(wildcard media/test/fakes/*) $(wildcard media/audio/*) $(wildcard media/test/fakes/include/*/*.h) $(FFMPEG_HOST)/lib/libavcodec.a
	mkdir -p $(MEDIA_TEST)
	c++ -std=c++17 -O1 -g -Wall -Wextra -pthread $(PLAYER_FLAGS) -Imedia/test/fakes/include -Imedia/test/fakes -Imedia \
		-Ipresent -I$(TREE)/Source/WebKitLegacy/wiiu -I$(FFMPEG_HOST)/include -o $@ media/test/router-live.cpp \
		media/PagePlayer.cpp media/Router.cpp $(SWITCH_SOURCES) $(FAKE_AUDIO) media/test/fakes/decode.cpp \
		$(BACKEND_LIBS)

# Web Audio's FFT over av_tx against a DFT, on the Mac's FFmpeg.
.PHONY: fft-test
fft-test: webtest/fft-test.cpp port/Source/WebCore/platform/audio/wiiu/FFTWiiU.h $(FFMPEG_HOST)/lib/libavcodec.a
	mkdir -p build/fft-test
	c++ -std=c++17 -O1 -Wall -Wextra -Iport/Source/WebCore/platform/audio/wiiu -I$(FFMPEG_HOST)/include \
		-o build/fft-test/fft-test webtest/fft-test.cpp $(FFMPEG_HOST)/lib/libavutil.a
	build/fft-test/fft-test

# The same FFmpeg the console build takes, the full set's decoders, demuxers and parsers from
# deps/ffmpeg-sets.txt and the same filters, built for the Mac so the checks run the code the
# console will.
FFMPEG_HOST_SETS := $(shell sh deps/ffmpeg-sets.sh configure)
ifeq ($(FFMPEG_HOST_SETS),)
$(error deps/ffmpeg-sets.sh couldn't read deps/ffmpeg-sets.txt)
endif
FFMPEG_HOST_CONFIGURE := --optflags=-O2 --disable-everything \
	--disable-autodetect $(FFMPEG_HOST_SETS) \
	--enable-bsf=h264_mp4toannexb,aac_adtstoasc --disable-iamf --disable-programs \
	--disable-doc --disable-avdevice \
	--enable-avformat --disable-swscale --enable-swresample --disable-avfilter --disable-network \
	--disable-debug --enable-static --disable-shared

# The stamp holds the configure arguments, so the libraries rebuild when they change and not before.
# It sits outside the folder the library rule deletes.
build/ffmpeg-host.stamp: FORCE
	@mkdir -p build
	@echo '$(FFMPEG_HOST_CONFIGURE)' > $@.new
	@cmp -s $@.new $@ && rm $@.new || mv $@.new $@

FORCE:
.PHONY: FORCE

$(FFMPEG_HOST)/lib/libavcodec.a: src/ffmpeg-9.0.3.tar.xz build/ffmpeg-host.stamp
	rm -rf build/ffmpeg-host-src $(FFMPEG_HOST)
	mkdir -p build/ffmpeg-host-src
	tar -xf $< -C build/ffmpeg-host-src --strip-components=1
	cd build/ffmpeg-host-src && ./configure --prefix=$(abspath $(FFMPEG_HOST)) $(FFMPEG_HOST_CONFIGURE)
	$(MAKE) -C build/ffmpeg-host-src -j$(JOBS)
	$(MAKE) -C build/ffmpeg-host-src install
