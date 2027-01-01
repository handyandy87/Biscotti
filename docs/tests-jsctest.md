# Test apps: jsctest

## jsctest

A timing app. It runs the benchmarks in `bench/suite.js`, then evaluates every script in
`sd:/wiiu/jsctest/scripts/`, timing each one, and writes what it sees to the screen and to
`sd:/wiiu/jsctest/results.txt`.

    sd:/wiiu/apps/jsctest.wuhb
    sd:/wiiu/jsctest/icudt70b.dat         optional, from build/icu-wiiu-install/share/icu/70.1
    sd:/wiiu/jsctest/scripts/order.txt    optional, the scripts to run in order, one per line
    sd:/wiiu/jsctest/scripts/*.js         evaluated
    sd:/wiiu/jsctest/scripts/*.json       run through JSON.parse

Without `order.txt` it runs every .js and .json in the folder, sorted. Webpack chunks evaluated
without their runtime only register their modules, so a bundle's chunks can be timed with no DOM
around. JavaScriptCore runs on one thread with a 4 MiB stack, on the main core, with one GC
marker.

Each benchmark returns a checksum. The console's should match the Mac's; a different one means
the engine computed something wrong.

The three typed array loops (`typed-int32`, `typed-float32`, `typed-float64`) also print one
`[bench] <name> <ms>` line each, so a run with `WEBKIT_TYPED_ARRAY_LE` off and a run with it on
compare by those lines.

Every RELEASE_ASSERT in WTF and JavaScriptCore ends in abort(), and jsctest wraps it: before the
console shows "Abort called", results.txt gets the address abort was called from and the return
addresses above it, and `sd:/wiiu/jsctest/stderr.txt` gets anything they logged. The loader
moves the RPX, so the logged `__wrap_abort` address against the ELF's gives the offset for
`powerpc-eabi-addr2line`.

The build runs `jsctest/check-alignment.py` on the ELF before elf2rpl. The Cafe OS loader only
aligns an RPX's data to 4 KiB and its text to 32 bytes, and refuses the whole file with error
160-2203 when a section asks for more, so the check deletes the ELF instead.

`bench/run-mac.sh <scripts folder>` does the same run on the Mac, on the CLoop build and on
macOS's own JavaScriptCore with and without its JIT.

### Bytecode cache mode

With `JSCTEST_BYTECODE_CACHE=1` in `sd:/wiiu/jsctest/env.txt` the .js files go through
JavaScriptCore's bytecode cache. It's off without that line. Each script gets a SourceProvider
with the cache hooks, the way the jsc shell's ShellSourceProvider has them, and its cache file
is `sd:/wiiu/jsctest/jscache/<script>.jsbc`.

It takes two runs:

- Run 1 finds no cache file, so JSC compiles each script and the provider encodes its
  bytecode, plus every function compiled after it. Once every script has run, it writes the
  files. Each script logs `cache <script> written:` with parse+register ms without the cache,
  encode ms, write ms and bytes, and then `cache total written:` sums them.
- Run 2 reads each file into a malloc'd buffer and JSC decodes from it. Each script logs
  `cache <script> hit:` with read ms, decode+register ms, bytes, run 1's parse+register ms and
  the net saving, and `cache total read:` sums them. The net saving is run 1's parse+register
  minus the read and the decode+register, so the SD read counts against the cache. A hit
  doesn't write its file again, so every run after the first measures the same file.

A script that changed since its file was written, or a file JSC refuses (every engine build
changes JSC's cache version), gets encoded and written again like run 1. The syntax check
before each script still runs, on both runs.

jsctest runs JavaScript on its own thread, pinned to core 1, which WTF doesn't call the main thread.
Unless `WEBKIT_REGEXP_JIT=0` and `WEBKIT_JIT=0`, that thread sets the codegen pool up before
the first VM (`RegExpJITWiiU::claimPoolForThisThread()`) and owns it, so the regexp JIT, the
baseline JIT and the DFG run there. The log says `jsctest: JIT pool owned by the JSC thread on core 1` once.
With both off nothing is set up. A VM on any other thread still gets no JIT.

### Regexp cases mode

With `JSCTEST_REGEXP_CASES=1` in `sd:/wiiu/jsctest/env.txt` jsctest runs the regexp cases in
`jsctest/regexp/` instead of the suite and the scripts. It's off without that line. The cases,
its runner (`runner.js`) and the reference results are built into the RPX, so nothing goes on the
SD card. Every pattern runs against every subject through `RegExp`, and each result (match
offsets, with the capture offsets after them) is compared with `reference.txt`. The log gets one
line per pattern, `PASS <index> <set> /<first 60 characters>/<flags>` or
`MISMATCH <index> <set> /<prefix>/<flags> subject <n> offset <k>: expected <result> got <result>`,
then `regexp cases: <patterns> patterns, <pass> PASS, <mismatch> MISMATCH, <cases> cases,
<differ> differ` and the run time. Subjects never reach the log, only their indices.

`JSCTEST_REGEXP_JIT=1` is held for the regexp JIT. Until it's built in, it logs
`regexp JIT: not built in` and changes nothing, so the same env.txt works after.

What is in the set, 944 patterns and 7,742 subjects:

- `u`: the cases in `upstream.data`, JavaScriptCore's own `RegExpTest.data` in testRegExp's format
- `x`: `extra.data`, also in testRegExp's format, from `handcases.py`: alternation, classes,
  greedy and lazy quantifiers, backtracking, captures and backreferences, anchors, lookahead,
  case folding, flags, 8-bit and 16-bit subjects, empty matches, and shapes from real pages
- `l`: long subjects, from `handcases.py`
- `s`: the regexp literals and `RegExp("...")` calls in Starshot's pages, only the pattern text
  and flags (`starshot-patterns.jsonl`, from `extract-regexps.py`), with subjects made up from
  each pattern: strings it matches, near misses and non-matches
- `e`: the regexps in JavaScriptCore's and WebCore's own built-in JS (`engine-patterns.jsonl`)

`reference.txt` is what macOS's `jsc` prints for `runner.js` over `regexps.jsonl` with
`--useBaselineJIT=false --useDFGJIT=false --useFTLJIT=false`, so its regexp JIT made it. Its Yarr
interpreter pairs a case-insensitive U+017F with S, U+0131 with I and U+0130 with i, where
ECMAScript keeps all three to themselves without the `u` flag (and folds only U+017F to s with it).
`webkitty.patch` fixes that in the console's interpreter. No build of the pinned tree's own Yarr
exists on the Mac. `gen-cases.py` rebuilds `extra.data`, `regexps.jsonl` and
`reference.txt` from the other files with a fixed seed.

On the Mac, `make jsctest-regexp-test` checks the comparison and its report lines, and
`make jsctest-regexp-mac` runs the cases through `jsc`'s regexp JIT against the reference and then
against a reference with one offset changed, which has to fail, then through `jsc`'s interpreter,
which has to fail on the U+017F, U+0130 and U+0131 patterns and nowhere else.

### Exceptions mode

With `JSCTEST_EXCEPTIONS=1` in `sd:/wiiu/jsctest/env.txt` jsctest runs `jsctest/exceptions.js`
instead of the suite and the scripts. It's off without that line. The script is built into the
RPX. It throws and catches in 44 shapes: nested frames, 500 frames down, finally, rethrow, native
frames in between (`map`, `forEach`, `reduce`, `sort`, `JSON.parse` and its reviver,
`String.prototype.replace`, `apply`, `Reflect.apply`), `eval` and `new Function`, getters,
`valueOf`, proxies, generators, a stack overflow `RangeError`, promises, `async` functions and
`for await`. Then seven scripts end in the API with a throw, uncaught or caught, some from a host
function. The log gets `exc <case> ok` or `exc <case> FAIL` for each, then
`exceptions: 44 cases, 44 passed, 0 failed` and `exceptions api: 7 cases, 7 passed, 0 failed`.

`jsc jsctest/exceptions.js` on the Mac prints the same 44 lines and total.

### Language features on the Mac

`jsctest/features.js` checks the language features JavaScriptCore keeps behind options and a few it
has on by its own default. Each row prints `features: <name> on`, `off` or `wrong`: on when the
feature is there and answers right, wrong when it's there and answers wrong. `make
jsctest-features-mac` runs it through the CLoop `jsc` from `make native` twice, once with
`JSC_useIteratorSequencing=1` as the engine sets it and once with `JSC_useTemporal=1` and
`JSC_useExplicitResourceManagement=1` added, and fails on a wrong row or a row in the wrong state. Both runs pass
`--useSharedArrayBuffer=false`, because the shell turns it on for itself and a page doesn't. It
isn't built into the RPX; on the console the same switches show in the engine's `js:` start line.

### JS cases mode

With `JSCTEST_JS_CORPUS=1` in `sd:/wiiu/jsctest/env.txt` jsctest runs the scripts in
`jsctest/jscases/scripts/` instead of the suite and the scripts on the SD card. It's off without that
line. The scripts, the runner (`jscases/runner.js`) and the reference results are built into the RPX
(`jscases/embed.cmake`), so nothing goes on the SD card. Each script declares `test()`, which returns
one value. The runner calls it once, then calls it again in a hot loop (2,000 times unless the
script sets `hot`), and every call's value has to equal the first's, so the same code runs on the
interpreter and then, past the JIT's thresholds, compiled. The first value goes in the record,
compared with `reference.txt`. The log gets one line per script, as soon as it ran:

    PASS <script>
    MISMATCH <script> <tier>: expected <value> got <value>
    MISMATCH <script> <tier>: hot call <n> gave <value>, the first gave the reference's <value>
    MISMATCH <script> <tier>: not in the run

A MISMATCH line is followed by `  run gave: <the run's whole record>`. Then
`js cases <tier>: <scripts> scripts, <pass> PASS, <mismatch> MISMATCH`, the five slowest scripts and
`js cases <tier>: <seconds> s, all PASS` (or `MISMATCH`). The MISMATCH lines, the summary and the
first lines go to the system log too. `<script>` is the file's path under `jscases/scripts/`, and
`<tier>` is from `WEBKIT_JIT` and `WEBKIT_DFG` and what the build has: `interp` with `WEBKIT_JIT=0` or
in a build with no JIT, `jit` or `jit-debug` with the JIT on, and `dfg` or `dfg-debug` when the DFG is on
too and in the build. Unset is on, as the engine reads it.
Before the summary, `js cases tier check: jit could compile at the start, <n> DFG compiles gave code`
says whether the run was on its tier. A `jit` or `dfg` run whose JIT couldn't compile on the JSC
thread when the cases started, and a `dfg` run of every script where no DFG compile gave code, get
`MISMATCH tier <tier>: ...` and end in MISMATCH even when every script passed. A run with
`JSCTEST_JS_CASE` isn't held to the DFG count.
Each tier's run writes its own results.txt, so a difference between tiers is a diff of two of them.
Values longer than 160 characters are recorded as `#<length>:<hash>`. A crash leaves the scripts
before it in results.txt, so the script it crashed in is the one after the last line, in
reference.txt's order.

`JSCTEST_JS_CASE=<names>` runs only the scripts whose path contains one of the comma-separated
names, and writes each one's whole value to results.txt, one item of its outer array to a line,
with anything but printable ASCII as `\uXXXX`:

    case <script>: <chars> chars, <items> items, expected <items> items, <n> differ
      = <i> <item>
      - <i> <expected item>
      + <i> <item the run gave>

An item that matches the reference is a `=` line, one that doesn't is a `-` and a `+` line. A value
over 64 KiB is cut there. The expected values live in `jscases/expected.txt`, which goes into the RPX
only with `make jsctest JSCASES_EXPECTED_TEXT=1`. Without it the head line says
`no expected text in this build` and every item is a `+` line.

jsctest logs the FPSCR before it creates the context, as `fpscr 0x<value>, non-IEEE mode on, rounding
nearest` (or `off`, and the rounding mode RN gives). The cases that differ on the console fit that
bit being set: every subnormal result comes out as 0. `JSCTEST_FP_IEEE=1` clears the bit and sets
round to nearest on the JS thread first, and logs the FPSCR again with `after JSCTEST_FP_IEEE, IEEE`
(or `still not IEEE`). `make jsctest-fpscr-test` checks those lines on the Mac.

The three runs, one `env.txt` each:

| run | env.txt |
| --- | --- |
| interpreter (the asm LLInt, or CLoop in a CLoop build) | `JSCTEST_JS_CORPUS=1`, and `WEBKIT_JIT=0` in a build that has the JIT |
| baseline JIT | `JSCTEST_JS_CORPUS=1`, `WEBKIT_JIT=1`, `WEBKIT_DFG=0` (in a `-dfg` build), `JSC_thresholdForJITAfterWarmUp=10`, `JSC_thresholdForJITSoon=10` |
| baseline JIT, debug | the same with `WEBKIT_JIT=debug` |
| DFG (a `-dfg` build) | the baseline JIT's without `WEBKIT_DFG=0`, plus `JSC_thresholdForOptimizeAfterWarmUp=20`, `JSC_thresholdForOptimizeAfterLongWarmUp=20`, `JSC_thresholdForOptimizeSoon=20` |

`JSCTEST_APP_HEAP=1` with any of them sets the heap up the way an app's is before the context:
malloc's 16 KiB block pool on unless `WEBKIT_BLOCK_POOL=0`, and `JSC_forceRAMSize` from
`WEBKIT_JS_RAM_MIB` (256 MiB unless set, `0` for all of MEM2), unless env.txt sets
`JSC_forceRAMSize` itself. It logs `app heap: block pool on, JSC_forceRAMSize 268435456`. One GC
marker and no concurrent GC stay as they are, so the run stays on the JSC thread. Without it the
pool is off and JavaScriptCore plans for all of MEM2. `make jsctest-appheap-test` checks the
switches' reading on the Mac.

What is in it, 332 scripts (162, 131 and 39):

- `a-semantics`: arithmetic edges (int32 overflow, -0, NaN, conversions, shifts, modulo, number
  formatting and parsing), strings, arrays, typed arrays of every kind through DataViews in both byte
  orders and punned with a view of another element size over the same buffer (the `-pun` scripts
  record the byte-order probe and the order each pun showed, so they match the reference only where
  storage is little-endian), objects and prototypes, closures and scope chains, exceptions across native frames,
  generators, promise ordering, classes, destructuring, BigInt, Proxy and Reflect, Symbol, Map and
  Set, Date in UTC, JSON, labeled loops and switch shapes
- `b-jit`: argument count mismatches, recursion to 10,000 and stack overflow, polymorphic and
  megamorphic sites (3, 5 and 12 shapes), accessors and prototypes changing under a hot loop, array
  shape transitions, overflow partway through a compiled loop, string building, try/catch in
  compiled code, `eval` and `new Function`, `arguments`, default and rest parameters, tagged templates
- `c-page`: page-shaped code with no DOM: module registries, a normalized store, a keyed virtual DOM
  diff, emitters and signals, reducers over big arrays, UTF-8, base64, an LZ-string style
  compressor, SHA-256, CRC32, a regexp tokenizer and similar

The `g-` scripts come from `jscases/gen_scripts.py`. `jscases/reference.txt` is what macOS's `jsc`
records with `--useJIT=false`. `jscases/gen-cases.py` writes the `g-` scripts, the reference and
`expected.txt` (every value in full) with a fixed seed, and fails when a script's record differs between `jsc`'s interpreter, its JIT and its
JIT at the low thresholds, when one threw or changed in the hot loop, or when the interpreter run
goes past 300 ms for a script or 25 s for all of them. The console runs jsc's interpreter about 14
times slower, so 25 s is about 6 minutes there.

On the Mac, `make jsctest-jscases-test` checks the comparison, its report lines and the embedded
scripts, and `make jsctest-jscases-mac` runs the cases through `jsc` in the three modes against the
reference and then against a reference with one value changed, which has to fail. One script on
its own, the way the console runs it:

    jsc jsctest/jscases/runner.js jsctest/jscases/mac-driver.js -- jsctest/jscases/scripts b-jit/<name>.js

The `-pun` scripts cover JavaScript's own element access. Where WebCore copies typed arrays to or
from its own code (Web Audio, DOMMatrix, stored values), `make typedarray-boundary-test` checks the
copies on the Mac against byte fixtures in the swapped order, and
`wiiu/BiscottiWeb/testpages/media/typedarray-boundary.html` runs each of those APIs on the console.

### Watchdog and the end of the run

`JSCTEST_WATCHDOG=1` in `sd:/wiiu/jsctest/env.txt` starts a thread on core 2, priority 1, that
wakes every 500 ms and reads two counters: one the main loop bumps on every pass and one a 100 ms
alarm made on core 1 bumps. When either has stood still for 3 s it logs `jsctest watchdog:` lines,
then again at most every 5 s while it stays still, and `core 1 moving again` when both move:

- how long each counter has stood still
- the JSC thread's and the main thread's state, priority, saved srr0, lr and r1, and the thread
  queue and mutex each waits on. The registers are the ones Cafe OS saved when it last switched away
  from the thread, so they're stale for one that's running
- the owner of wut's malloc spin lock, and WTF's count of threads stopped for the collector, which
  keeps core 1's interrupts off while it isn't 0
- the last six lines the run wrote

Both variables are static, so the watchdog reads their addresses out of `__syscall_malloc_lock` and
`WTF::Thread::resume` (`jsctest/codeanchor.h`) and logs them at the start, as `watchdog: on, alarm
on core 1, malloc lock at <address>, WTF stoppedThreadCount at <address>`. The report only reads
words: no lock, no allocation. `jsctest/check-watchdog.py` runs after the link and deletes the ELF
when either address read from the code isn't the one nm has, or when the report path calls anything
but `OSReport`, `OSSleepTicks`, `OSGetSystemTime` and libgcc's 64-bit division. It also says
whether the link has any of libwiiucompat's generic atomics, the only code that takes `atomic.c`'s
`genericLock`. `make jsctest-anchor-test` checks the address reading on the Mac.

The same switch logs each step at the end of the run through `reportLine`, so the steps get past
the 64-line cap: `end: before JSGarbageCollect`, `end: after JSGarbageCollect`, the bytecode
cache's finish when it's on, the last six lines as `end: last <n>: <line>`, and
`end: before the done line`.

`JSCTEST_GC_FINAL=0` skips the last `JSGarbageCollect` (`end: final JSGarbageCollect skipped` with
the watchdog on). `malloc in use after GC` still prints. Without either switch jsctest prints
what it did before.
