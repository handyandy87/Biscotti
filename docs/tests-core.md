# Test apps: core services

## atomictest

What lwarx/stwcx. do across Espresso's three cores, where a dcbst has to go for them to hold, and
what it costs. Espresso only keeps them atomic between cores when the reserved block gets a dcbst
before the stwcx., and GCC doesn't put one there. coreinit's add, and, or, xor and swap put it
right after the lwarx, and its compare-and-swap right before the stwcx. Each race runs with
lwarx/stwcx. the way GCC writes them ("plain"), with the dcbst right before the stwcx. ("late"),
right after the lwarx ("early") or before the lwarx ("outside"), with coreinit's own atomics
("os"), and as GCC compiles them through espresso/as, which puts the dcbst right before the
stwcx. like the engine's ("gcc"):

- counter: three threads, one on each core, adding 1 to one word a million times each
- lock: three threads taking a CAS lock like WTF::Lock's around a plain counter
- neighbor: a byte of a word bumped atomically on core 0 while core 2 stores the next byte and
  core 1 the next word of the block, each checking its last store is still there
- displaced: the neighbor race with a whole word added to on core 0 and the plain stores moved to
  +4, +32, +64 and +128 bytes from it, core 2 at the displacement and core 1 four bytes past it,
  for plain, late, os and gcc, with the neighbor race's count, deadline and rounds
- pingpong: cores 0 and 2 taking turns adding 1 to one word
- castout: core 0 takes a reservation and loses the block from its caches, through 64 reads that
  land in the same cache sets or with dcbf, and core 2 adds 1 to the word before core 0's stwcx.
  That stwcx. has to fail, so each one that stores is the erratum. Two rows have core 2 add
  through coreinit instead, or with a plain store.

Every race gives up at a deadline, so a lost update or a broken lock shows up as a round that got
stuck rather than a hang. First a thread on each core reads the time base as fast as it can for
5 s and logs every gap over half a millisecond when something else had its core, once with the
app's own screen left alone and once with it redrawn every 50 ms, with the redraws timed. Before
the races it times each sequence on its own on each core, which says what the dcbst costs, and
counts the stwcx. attempts an add takes. After them it times malloc and free, which go to newlib's
malloc, and so does coreinit's default heap once wut points it there, alone and from all three
cores at once, on a fresh heap and on one with thousands of holes. Then it logs where coreinit's atomics, spinlocks, mutexes
and heap functions are, and with an empty `sd:/wiiu/atomictest/dump-code` their first 64 words
too, read straight out of coreinit's code. Last come the result lines and "done", and 5 s later it
goes back to the menu.

    make atomictest
    sd:/wiiu/apps/atomictest.wuhb
    sd:/wiiu/atomictest/results.txt    what it logs, which the system log gets too

With an empty `sd:/wiiu/atomictest/displaced-only` it runs the displaced race and nothing else,
which takes under three minutes. Either way the displaced race ends in one result line per
displacement, each sequence's two rounds in thousands of adds a second, with "stuck" after a
round that ran out of time:

    result displaced +32: plain ...k/s ...k/s; late ...; os ...; gcc ...

The last result line reads `result: erratum seen; late held; early held; outside held; os held;
cycles plain / late / early: ...`, with "not seen" when the plain sequences came through every
race and "FAILED" for a sequence that lost an update, let two threads hold the lock, clobbered a
neighbor or stored after a castout. The neighbor race can starve a sequence with a dcbst in it,
which shows up as stuck rounds, not as FAILED. The cycles are each core's cost of an add and of a
lock and unlock, plain, late and early.

### The soak

With `ATOMIC_SOAK_MIN=<minutes>` in `sd:/wiiu/atomictest/env.txt` it runs the soak for that many
minutes instead of everything above. It's off without the line, and 0 turns it off too. Three
threads, one on each core, go round the same five shapes as fast as they can:

- a counter everyone adds 1 to, relaxed
- a ticket counter taken with compare-and-swap, each thread summing the tickets it won and their
  squares, which have to come to the sums of 0 to the final ticket
- WTF's `Lock` around a plain counter, in the same 64 bytes, the way WTF objects keep a lock next
  to its fields
- WTF's `WordLock` the same way
- a `ThreadSafeRefCounted` count, one ref and one deref, which must never reach zero

The locks and the refcount are ported from the pinned webkitty's `Lock.h`, `LockAlgorithm.h`,
`LockAlgorithmInlines.h`, `WordLock.h`, `WordLock.cpp` and `ThreadSafeRefCounted.h` line for line,
fast and slow paths, rather than linked, since atomictest doesn't link WTF. `ParkingLot` is cut
down to one bucket with the same protocol and fairness timer. Each minute runs them 30 s through
the rewritten atomics, the std::atomic calls WTF makes as espresso/as fixes them
(`soak-rewritten.cpp`, which `check-stwcx.py` checks), then 30 s through the same sequences
with stwcx. as a raw word and no dcbst (`soak-plain.cpp`). Each half ends in a line:

    soak minute 3/30 rewritten: counter N of N, tickets N of N checksum ok, lock N of N, wordlock N of N,
    refcount 1 after N refs; 0 lost, 0 checksum failures, 0 two holders, 0 deref to zero;
    worst wait lock ... ms wordlock ... ms; 30.0 s; so far 0 lost, 0 checksum failures; 3.0 min in

Anything wrong in the rewritten arm ends the soak at that minute with `soak dump` lines of every
word and every thread's totals. The same in the plain arm is the erratum: it gets its dump lines
and the soak goes on. Threads that don't come back 10 s after their half end it. The last line is

    soak result: PASS after 30 min; rewritten 30 halves, ...; plain 30 halves, ...; erratum not seen

with FAIL when the rewritten arm got something wrong and CUT SHORT for HOME or stuck plain threads.
`make atomictest-soak-test` checks the bookkeeping on the Mac and runs the shapes on three threads
for 10 s, with and without an arm that drops updates on purpose.

## entropytest

How much randomness the console really gives libwiiucompat's `getentropy`, which times short runs
of scattered memory writes against the time base and folds 64 of them into every byte it hands
OpenSSL and WTF's `RandomDevice`. It writes raw samples to the SD card:

- `timeloop-core0.bin` to `timeloop-core2.bin`: the loop's durations, 1,048,576 on each core with
  the others idle, and `timeloop-core1-busy.bin` on core 1 with cores 0 and 2 copying memory
- `ipc.bin`: how long a round trip to IOSU takes, `MCP_GetSystemVersion` 20,000 times
- `sleep.bin`: how long a 100 us sleep really takes, 5,000 times
- `gamepad.bin`: 5 s of the GamePad's accelerometer, gyro and magnetometer
- `uuid.bin`: 16 answers from `nn::act::GenerateUuid`, which IOSU makes

`results.txt` and the system log get the range of each set and the share of its commonest value.
`entropytest/analyze.py <folder>` does the real measuring on the Mac: for each set, the most common
value's share and how well a lag predictor and a Markov predictor guess the next sample, each as
bits of min-entropy per sample, and the lowest of the three is the one to count on. It goes back to
the menu 5 s after "done".

    make entropytest
    sd:/wiiu/apps/entropytest.wuhb
    sd:/wiiu/entropytest/    what it writes, about 8 MB

## entropytest-v2

How `getentropy` and OpenSSL's `RAND_bytes` hold up on each core, quiet and with the other cores
busy, through the real `getentropy` and its checks, with each check's trips counted. In order:

- `rand-coreN`: after 2 s with every thread waiting, `RAND_status` and `RAND_bytes` the way curl
  calls them, 1,000 times 32 bytes, then 100 `RAND_poll` reseeds. The first is the app's first, so
  OpenSSL seeds from `getentropy` there, as it does at an app's first handshake.
- `quiet-coreN`: `getentropy`'s loop, 1,048,576 durations through its checks with nothing else
  running, to `quiet-coreN.u16.bin`
- `source-NAME-coreN`: other timing sources, 262,144 samples each through the same checks: the loop
  with 16, 64 and 256 writes over 64 KiB and with 64 over 4 MiB, `OSYieldThread`, the shortest
  `OSSleepTicks`, and `OSGetTime` against the system tick, each with bits of min-entropy per
  microsecond
- `calls-COND-coreN`: `getentropy` 100,000 times 32 bytes on each core, with the other two cores
  idle (`quiet`), spinning on arithmetic (`spin`), waking every 100 us (`sleep`) and copying 4 MiB
  buffers (`copy`), with failures, the slowest call and the checks' trips

It takes about half an hour, most of it the 1.2 million `getentropy` calls. `entropytest/analyze.py`
reads the `.u16.bin` files too.

`sd:/wiiu/entropytest-v2/env.txt` adds capture modes, all off by default:
`ENTROPY_DUMP_MIB=<n>` writes n MiB (0 to 16) of `getentropy` output per core, in 256-byte calls, to
`getentropy-coreN.bin`. `ENTROPY_RESTARTS=<n>` runs n restart sets per core (up to 10000), each of
`ENTROPY_RESTART_SAMPLES=<n>` samples (1000 by default, up to 100000), to `restart-coreN.u16.bin`.
`ENTROPY_ONLY=1` skips the tests above and runs only the modes that are on.

    make entropytest-v2
    sd:/wiiu/apps/entropytest-v2.wuhb
    sd:/wiiu/entropytest-v2/    what it writes, about 17 MB

## clocktest

What each of the console's time sources says, and what libwiiucompat's clock makes of them, a line
each: the console's clock from `OSGetTime` as a calendar, the same read as UTC the way wut's
`gettimeofday` has it, nn::act's UTC offset and time zone id for the account and each occupied
slot, `wiiu_clock_start`'s offset and its source, then `time()`, `gettimeofday` and both
`clock_gettime` clocks, and `TZ` with what `localtime_r` makes of the time. `env.txt` in its folder
takes `WEBKIT_UTC_OFFSET_MIN` like the engine's. It goes back to the menu 10 s after `done`.

    make clocktest
    sd:/wiiu/apps/clocktest.wuhb
    sd:/wiiu/clocktest/results.txt

## clockdst

Where the console could keep its time zone and daylight saving, a line each: the console's clock
from `OSGetTime` as a calendar and as UTC, `OSGetSystemTime` and the timer rate, nn::act's UTC offset
and time zone id for the account and each occupied slot, the rule `clockzones.c` has for that id and
its offset now, a few system config items a time zone or daylight saving flag could be under and
what `/vol/storage_mlc01/sys/config` lists, then `wiiu_clock_start`'s offset and its source and
`time()`, `gettimeofday` and `clock_gettime(CLOCK_REALTIME)`. `env.txt` in its folder takes
`WEBKIT_UTC_OFFSET_MIN`. It goes back to the menu 10 s after `done`.

    make clockdst
    sd:/wiiu/apps/clockdst.wuhb
    sd:/wiiu/clockdst/results.txt

## clockmalloc

The wall clock where it gets read first. It takes the place of wut's `__preinit_user`, so its own
`malloc` is the process's first, and dlmalloc's setup calls `time()` inside it. It logs whether
malloc was set up before and after, and whether that `time()` decided the offset, which it mustn't.
Then `env.txt` in its folder gets read, and the main thread and one on core 2 each call `time()`
twice, `gettimeofday` and `clock_gettime(CLOCK_REALTIME)` at the same moment, so one makes the
first decision while the other reads. Each reading is either the console's clock less the offset or,
while the other thread is still deciding, the console's clock as it is, never the second after the
first. It logs the offset and its source, then `result: pass` or what failed, and goes back to the
menu 10 s later.

    make clockmalloc
    sd:/wiiu/apps/clockmalloc.wuhb
    sd:/wiiu/clockmalloc/results.txt

## sockettest

What the socket library takes for a TCP socket's receive buffer, and how fast a download goes with
it. A new socket reads back an 8 KB receive buffer, and TCP brings in no more than that in a round
trip. One launch runs one variant, every option set after `socket()` and before `connect()`:

- a: `SO_WINSCALE`, `SO_TCPSACK`, `SO_RCVBUF` 131072
- b: the same with `SO_RCVBUF` 262144
- c: 3 MiB handed to the library with `somemopt` first, flags NONE, from a thread of its own, then
  `SO_WINSCALE`, `SO_TCPSACK`, `SO_RUSRBUF`, `SO_RCVBUF` 262144
- d: c with `SOMEMOPT_FLAGS_BIG_BUFFERS`

Each setsockopt gets logged with errno and the raw nsysnet code from `socketlasterr`, since wut
turns several of those codes into errno 22. `SO_RCVBUF` gets read back before, after setting, after
`connect()` and after the download. Then it downloads 32 MiB from `server.py` on the Mac and logs
Mbit/s from the request and over the second half, with `FIONREAD`, the bytes waiting to be read,
every 4 MiB. somemopt's bytes in use get logged at start, and for c and d before the pool goes over,
10 ms after and after `WAIT_FOR_INIT`. With `sockets=<n>` it then opens up to n more sockets to the
server without reading them, logging errno and the raw code when `socket()` fails, and closes them.
`tail=open` leaves 3 open when it goes back to the menu, which says whether the title still closes
with sockets open; "leaving main" in the system log is when it tried.

The line before "done" in the system log and `results-<variant>.txt` starts with `summary`, then
key=value pairs a script can pick out: what each option did (`ok`, or errno/code like `22/11`), what `SO_RCVBUF`
read back, the Mbit/s, the most `FIONREAD` saw, somemopt's bytes in use, and how many sockets
opened. It goes back to the menu 5 s after "done". A download with nothing read for 15 s gets cut.

    make sockettest
    sockettest/server.py 8080                  on the Mac, the console reaches it on its LAN address
    sd:/wiiu/apps/sockettest.wuhb
    sd:/wiiu/sockettest/config.txt             the run, one key=value to a line
    sd:/wiiu/sockettest/results-<variant>.txt  what it logs, which the system log gets too

    server=192.168.1.10:8080   the Mac running server.py, a name or an address
    variant=a                   a, b, c or d, a when it's left out
    sockets=40                  sockets to open after the download, none when it's left out
    tail=closed                 open leaves 3 sockets open at the end, closed closes them all

A pool stays with the library until the app quits, so c and d each want a fresh launch, and so does
a check that bytes in use starts at 0.

## fstest

What SD card file calls cost against the number of entries in a folder, for a disk cache's layout.
An entry is a 600 byte `.header` and a 2 KB `.content` named by 32 hex characters. The folders grow
to 100, 200, 400, 800, 1600 and 3200 entries (twice that in files), in one flat folder and spread
over 16 and over 256 subfolders named by the name's first hex digits. At each count, through POSIX
(wut's devoptab), FSA directly (`FSAGetStat`, `FSAOpenFileEx`, `FSAReadDir` and the rest) and
`std::filesystem` with `fopen`, it times readdir of the whole tree, stat and open+read of every
file, open+write+fsync of a new entry's content, a rename and a remove of it, and a 31 KB index save
the way the SD card writer does one (a synced `.new`, the old one removed, a rename). Stat and read
passes get 3 s each and the others 2 s or 5 tries, so the 10 minute cap reaches every layout and
API; a pass cut short visits a spread of the folder's files. The API that goes first moves at each
step.

Each op gives an `op` line with the median, the worst, the calls, the total in microseconds and the
failures, in the system log and `results.txt` as soon as it's done. A call in flight for more than
3 s gets a "in flight" line in the system log every 2 s until it returns. Everything it makes is
under `sd:/wiiu/fstest/work`, deleted at the end, or at the next start when the run didn't finish.
It goes back to the menu 5 s after "done".

    make fstest
    sd:/wiiu/apps/fstest.wuhb
    sd:/wiiu/fstest/results.txt
    fstest/results-table.py results.txt   the tables, results.txt or a system log
    make fstest-table-test                results-table.py on fstest/test/sample-results.txt

## posixprobe

One check per row of [the POSIX status page](sdk/posix.md), on the console, in Cemu and, for the logic,
on the Mac. Files: open, write and read back, stat, mkdir and readdir, truncating open, seek past EOF,
`ftruncate` to grow, rename over an existing file, `fsync`, an unaligned buffer, `statvfs`, unlink, `pread` and `pwrite` leaving the position alone.
Threads: create and join, a stack size, keys with destructors, a mutex under four threads, a timed
condition wait, a signaled wait, `pthread_once`. Time: realtime, monotonic, an unknown clock id,
`localtime`, and 20 sleeps each of 1 ms and 100 us with `nanosleep`. Sockets: loopback TCP and
UDP, `select` and `poll` on low handles, opening up to 70 sockets and asking `select` and `poll`
about the highest handle, `getaddrinfo` for a literal address, `fcntl` for non-blocking and
close-on-exec. Entropy: `getentropy`. Then a `link.<call>` row for each call in `calls.txt`, which
says whether a program that names the call links against wut and libwiiucompat.

Every row logs one line to the system log, the screen and `results.txt`:

    posixprobe: <row> <pass|fail|skip> <detail>

A pass is what POSIX says, so a row that fails on the console records what the platform does
instead. A `link.` row is a pass when the call is there and a skip, `missing at link`, when it
isn't. The last lines are `summary` with the counts and `done`; 5 s after `done` it goes back to
the menu, and `results.txt` is closed by then. Every wait has a deadline.

`sd:/wiiu/posixprobe/skip.txt` lists rows that don't run, one name or several to a line. A row on
the list logs a skip with "on the skip list". Cemu needs it for `sockets.tcp_loopback` and
`sockets.count`, which end the emulator.

    make posixprobe
    make posixprobe-test                       the rows against the Mac's libc, compared with expected/mac.txt
    sd:/wiiu/apps/posixprobe.wuhb
    posixprobe/compare.py results.txt posixprobe/expected/cemu.txt

`expected/mac.txt`, `expected/cemu.txt` and `expected/console.txt` hold row and status for each
host, and `compare.py` prints the rows that differ. The console file stays empty until a run
fills it.

## miifiles

Whether an app can read what the browser draws a Mii with, and the user's Mii. It reads
`preload.oma` in the browser's title folder (the US one, and just the size of the JP and EU ones),
inflates it and counts the SARC entries and the BFRES files in it, then opens `FFLResMiddle.dat` and
`FFLResHigh.dat` in the Mii Maker title's content folder and the browser's
`ffl/shaders/cafe/FFLDefaultShader.gsh`. Last, `nn::act::GetMiiEx` for the default account, logging
its result, gender, favorite color, height and build, and nothing that names the Mii. System files
are opened through libmocha's `Mocha_UnlockFSClient`. It never reads past a file's first 4 MiB
except the US `preload.oma`, which it refuses past 64 MiB, and writes nothing but its own log. It
goes back to the menu 5 s after "done".

A pack is one zlib stream, but what's inside isn't one archive. The files lie end to end, and
`OmaReader.h` carves them by magic: a SARC by `SARC` and its header, a BFRES by `FRES` with its size
at +12. The BFRES names are at the end of the blob, in the same order.

    make miifiles
    sd:/wiiu/apps/miifiles.wuhb
    sd:/wiiu/miifiles/results.txt
    make miifiles-oma-test                OmaReader.h against a small archive, on the Mac
