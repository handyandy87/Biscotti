# The runtime

## Threads

WebKit's script threads and JavaScriptCore's collector thread run on core 1 only, with the thread
the app drives the engine from, which the app has to keep on core 1 too. curl's two network threads
run on core 0 and have to stay off core 1: the HOME menu doesn't come up while one waits in
`select` there. wut's `pthread_create` makes every thread for any core, and `OSSetThreadAffinity`
refuses a thread that asks for itself, so WTF makes its own threads with the core set before they
start, and names them so `cos threads` shows which is which.

Every thread the apps start takes its core and priority from one table, the rows in
`deps/compat/threads.c`, by the Console facts under Threads and cores:

| Row | Threads | Core | Priority | Before the table |
| --- | --- | --- | --- | --- |
| MAIN | main | 1 | 16 | the same |
| ENGINE | engine | 1 | 17 | the same |
| WEBKIT_SCRIPT | JSC Heap Collector Thread, suspend check, WebCore: AudioWorklet | 1 | 16 | the same |
| NETWORK | curlThread, curlStreamThread | 0 | 16 | any core |
| WEBKIT | WebKit's other threads | 0 | 16 | any core |
| STORAGE | disk cache reader, LocalStorage, IndexedDB, WebCore: Database, IndexedDB server | 0 | 16 | any core |
| SD_WRITER | SD writer, wiimotetest results | 2 | 20 | the same |
| SOCKET_MEMORY | Socket memory | 2 | 16 | any core |
| PAINT_1, PAINT_2 | Paint worker 1, 2 | 0, 2 | 26, 27 | the same |
| STREAM | HLS stream | 0 | 18 | the same |
| PROBE | Media probe | 0 | 18 | any core |
| VOD_FILE | VOD file | 0 | 18 | the same |
| DECODE | Video decode, VOD decode | 2 | 15 | the same |
| AUDIO | Audio feed, VOD audio | 0 | 14 | the same |
| WEB_AUDIO | Web Audio | 0 | 13 | any core, 16 |
| TRACE | Player trace | 0 | 20 | core 2 |
| THREAD_WATCH | Thread watch | 0 | 12 | core 2 |
| WATCHDOG | watchdog | 0 | 1 | the same |
| GAMEPAD_LOG | GamePad log | 0 | 25 | core 2 |
| WIIMOTE_INPUT | Wii Remote input | 1 | 15 | the same |
| WIIMOTE_INFO | Wii Remote info | 2 | 21 | the same |
| WIIMOTE_SPEAKER | Wii Remote speaker | 0 | 13 | the same |
| CONNECT_AP | ap sign-in | 0 | 17 | the same |
| CONNECT_CATALOG | catalog | 0 | 15 | the same |
| HEARTBEAT | Heartbeat 0, 1, 2 | each its own | 1 | the same |

Core 1 is the engine's. Core 2 is decode's while video plays, and the only one that runs while HOME
has the foreground, so what waits long in a file call or IPC goes there and the rest stays off it.
The SD card writer stays on core 2 but makes a pass at most every 15 s instead of 3 s while
pictures come out, since each file call it makes runs ContentRedirection's thread for core 2 above
every app thread. The decode thread stamps the time of every frame, and video counts as playing
until a second after the last. While HOME has the foreground nothing decodes, so the writer is back
to 3 s.

In `env.txt`, `THREAD_CORE_<row>=0|1|2|any|inherit` and `THREAD_PRIORITY_<row>=0..31` change a row,
and `THREAD_PLACEMENT=0` puts every row back where it was before the table. `inherit` starts the
thread with no core, so it takes its creator's. MAIN, ENGINE, WEBKIT_SCRIPT, WATCHDOG and GAMEPAD_LOG
are fixed: the first three because the collector needs them on core 1, the last two because webtest
starts them before it reads `env.txt`. `PLAYER_AUDIO_CORE` and `PLAYER_STREAM_PRIORITY` still work,
for AUDIO's and WEB_AUDIO's core and STREAM's priority. STORAGE is WEBKIT's threads that make file
calls, picked by name, so `THREAD_CORE_STORAGE=2` takes them off the audio feed's core alone. `make threads-test` checks the switches on the Mac. At
startup the system log gets the table, a line a row, with what set each one and what it was before:

    threads: placement on, 19 rows
    threads: NETWORK "curlThread, curlStreamThread" core 0 priority 16, table, was core any priority 16

and a line for each thread WebKit starts:

    threads: WebKit's "curlThread" started, NETWORK row, core 0 priority 16

The collector stops the other threads that use a VM while it copies their registers and stacks.
`OSSuspendThread` doesn't stop a thread until that thread gets to `OSTestThreadCancel`, which only
its mutex and spinlock calls make, so a thread parked until the collection is over never stops.
WTF turns interrupts off on core 1 instead, so none of those threads can run, reads each one's
registers from the `OSContext` Cafe OS saved when it last switched away from it, and turns
interrupts back on after the last one. A thread that could run on another core, or is running,
takes the app down with a line in the system log saying which.

Big still images decode on one image decode thread, on core 0 at priority 28, under the player's
threads and the paint workers. A frame of 100,000 px or more goes there whether it's in view or
not, and the engine thread draws it on the paint after it comes back, so until then its box shows
what's under it. Smaller ones, icons and most avatars, decode where they're drawn, and so does
anything animated, anything with `decoding="sync"` and every snapshot. WebKit's own path makes a
thread for each image instead, at priority 16 on any core, and only for images out of view or on a
layer's first paint. The decoder hands back the whole frame whatever size was asked for, so a frame
from the thread serves every later draw of that image without another decode. libjpeg-turbo and
libpng keep all their state per image, with no writable globals in either archive, libwebp sets up
its function tables once under a pthread mutex, WebCore's decoders take a lock of their own for
every call, and malloc is libwiiucompat's, which the paint workers already call from other cores. The engine
thread stops it before WebCore shuts down, dropping what's queued and giving the running decode up to
half a second. `WEBKIT_IMAGE_DECODE_THREAD=0` in `env.txt` turns it off, and the startup log says
which with an `engine: image decode thread` line.

At debug, every 10 s with something to report, an `images:` line in the system log counts loads, decodes,
clients told a decode finished and whether they drew it. Frames that decoded where they're drawn,
under the thread's size line, are counted too, in `decodes in line: 31 (4.2 Mpx) took 120 ms,
longest 18 ms, 3 over 8 ms`: how many, their pixels, the time they kept the engine thread, the
longest, and how many took 8 ms or more. Each failed or canceled load and each
dead-looking event gets a line of its own, 8 per 10 s at most. A data URL in one of those lines
shows as its media type, `data:image/png`, and none of its payload. `WEBKIT_IMAGE_TRACE=0` in `env.txt`
turns all of it off, and `WEBKIT_IMAGE_TRACE=1` logs every event's line with no cap.
Below debug it defaults off; any other explicit value enables the capped reports.
`WEBKIT_BROWSING_LOG=1` (any value) sends failed loads and the script time limit to the system log.

On this port the collector thread seldom gets a collection. WebCore's main thread keeps the heap,
so collections run on it, and JavaScriptCore turns its concurrent collector off on PowerPC.

Threads on different cores share WTF's locks and reference counts, and the player's stream thread
on core 0 shares OpenSSL's with WebKit's network thread. What keeps them atomic between the cores
is the dcbst `espresso/as` puts in front of every stwcx., see Building.

`WEBKIT_THREAD_TIMES` (see Memory) says how much of each core these threads took.

## Launch lines

Two lines in the system log say where an engine app's start went, with no switch, since they cost
a clock read per step. When the engine's start ends:

    launch: engine start took 2535 ms: ICU data 341, font file 2070, WebKit 120

Each step's time in milliseconds, in order, with steps under 5 ms left out and any past the 24th
added up as `other`. The first main frame load to finish then adds

    launch: first page finished loading 1450 ms after the engine start, 3985 ms after it began

The loader's part of a launch, from the HOME menu to the app's first line, happens before the
engine runs and shows only in the console's own log. With the two lines and that log, a launch
splits into the system's part, the engine's start, and the first page.

## Console facts

What Cafe OS and the hardware do that code here can break. "Measured" means a run on the console.
Everything else comes from the system's headers and code, or from how the hardware is built, and
hasn't been checked on the console.

**Atomics**

- Every `stwcx.` needs a `dcbst` on the same address right before it. `espresso/as` puts one in
  front of everything the engine compiles, and `check-stwcx.py` refuses a link with one missing.
  Assembly that doesn't go through it, and prebuilt libraries, have to write it themselves.
- The fix isn't validated on hardware. atomictest has never caught a plain lwarx/stwcx. losing an
  update, so the dcbst is placed where coreinit's compare-and-swap puts it, not because a failing
  test called for it.
- A plain store into the same 32-byte reservation granule as an atomic makes the dcbst sequence
  starve. Measured: a million adds to one word took about 3 s with a neighbor storing next to it and
  no dcbst, and 5 s got 80,000 to 110,000 with one, coreinit's own atomics included. Any store to
  the granule kills the reservation, and after a dcbst the line has to come back over the bus every
  time. Three cores adding to one word with nothing else stored there are fine, 3 million adds in
  about 0.1 s. atomictest's displaced race says how far a store has to be to stop hurting, which
  hasn't run on the console yet.
- The rule for code here: a word is hot when threads on more than one core take it with
  lwarx/stwcx. (a `fetch_add`, `exchange` or compare-and-swap on a `std::atomic`, a `WTF::Lock`, an
  `OSFastMutex` or spinlock) often enough to matter, and something else in its 32 bytes gets stored
  to from another core. A hot word gets 64 bytes of its own: `alignas(64)` on a struct around it,
  which pads the size to 64 too, and a `static_assert` on the size. 32 bytes is the reservation
  granule and L1 line, and 64 keeps it out of the L2's second sector too, which is a guess. Plain
  loads and stores of a `std::atomic` take no reservation, so a word that only ever gets those
  needs nothing, and neither does cold data, since the padding is memory only.
- A `std::mutex` holds only a pointer. wut makes the `OSFastMutex` behind it from the default heap
  the first time it's locked, so its lock word sits wherever malloc put those 44 bytes, and
  padding the object that holds the `std::mutex` doesn't move it. An `OSMutex` or `OSCondition`
  takes no reservation of its own: coreinit changes them under its scheduler lock.
- Code that switches contexts by hand has to clear the reservation before it resumes a thread, with
  a `stwcx.` to a scratch word, dcbst first. A `stwcx.` in the resumed thread can otherwise succeed
  against a reservation from before the switch. Nothing here switches contexts by hand: the
  collector only reads saved `OSContext`s. Not tried on the console.
- Each core's instruction cache is separate from the others'. Code that writes code needs `icbi` on
  every core that will run it. The JITs write code, so this applies to them.

**The SD card and FSA**

- A seek past the end of a file fails. Through stdio it returns -1 with errno 22 (measured), and
  through the `FS*` API it is fatal and stops the console. Through newlib's calls libwiiucompat
  makes it work, see [building](building.md). Growing a file takes a write.
- One FSA client serves every thread, since wut's file device makes one. Under Aroma every FSA call
  also goes through ContentRedirection's queue for the calling core, which holds 64 messages, and a
  full one stops the app. A global lock is held while it checks whether a path is redirected. That's
  from the module's code, not measured. Measured: an `FSARemove` took 18.9 s in the curl cache
  cleanup, and an open waited 23.8 s behind a log fsync.
- Reads and writes go up to 1 MiB and 256 KiB a call. A pointer that isn't 64-byte aligned or a size
  that isn't a multiple of 64 gets split into up to three calls, a bounce read of the head, the
  whole blocks, and a bounce read of the tail. Use 64-byte aligned buffers and sizes for anything
  hot. Creating a file with `O_CREAT` and no `O_TRUNC` takes three calls, an existing one two.
- `fsync` is `FSAFlushFile`. `fflush` never reaches FSA and `O_SYNC` is ignored. Without a flush,
  data and size can be lost on a power-off.
- Renaming over an existing file is refused (measured). Write the new file, remove the old, rename,
  and have startup pick up a lone new file. `unlink` and `rmdir` are both `FSARemove`. FSA positions
  are 32-bit, so a file stays under 4 GiB.
- Keep `fsync`, deletes and bulk writes on one background thread on core 2, and don't do them from
  a thread the frame waits on. Don't read `/vol/content` while running: each read holds the
  redirection lock.
- Big reads ran at about 17.6 MB/s (measured).

**Writing to the SD card**

The facts above come down to one rule, and libwiiucompat carries it out (`wiiucompat.h`):

- The SD card writer, one thread on core 2, does every fsync, remove, whole-file save and log write.
  It runs what it's handed in the order it came in, in passes at most every 3 s from the start of the
  last one, or 0.5 s once 32 jobs are waiting, and 15 s from the end of the last one while video
  plays. A pass that has run less than 250 ms also takes what came in while it ran. A save of a path
  that already has one queued drops the queued one, and the new one keeps its own place in the
  queue. Nothing waits for it
  but the disk cache's flush at exit (`wiiu_writer_flush_for`, 5 s), a close of a file whose deferred sync is under way, and any
  call on a file while the writer syncs it: wut holds the file's own mutex for the whole FSA call
  in fsync, read, write, seek, ftruncate and close. The engine starts it in
  `Biscotti::initialize` and stops it last in the engine's shutdown. `WIIU_SD_WRITER=0` in env.txt
  runs every job on the thread that asks. A job queued with
  `wiiu_writer_call_droppable` is only a cache fill: the first step of the engine's exit
  (`wiiu_writer_drop_cache`) and the writer's stop take the queued ones out unrun and refuse new
  ones, so the saves behind them don't each wait for a card write. When a stop gives up on a job
  still running, the thread starts none after it, and what is left stays queued for the next stop on
  the caller's thread.
- The engine thread calls `wiiu_files_defer_syncs`, so its fsyncs go to the writer's next pass and
  return at once. Web storage syncs on its own thread and keeps its fsyncs. `WIIU_DEFER_SYNCS=0` in
  env.txt keeps them on the engine thread, and the startup log's `SD card writer:` line says which.
- The cookie jar lives in memory. Every request and every `document.cookie` asks it, on the engine
  thread, so it never reads the card after start. More under "The cookie jar" below.
- A log is `wiiu_log_open`, `wiiu_log_write` and `wiiu_log_close`. Lines stay in memory, up to 1 MiB
  between passes, and the writer writes and syncs them. `wiiu_log_write_now` is for a crash path:
  no locks, no allocation, straight to the card.
  A file with something in it is moved to `name.prev.txt` when it is opened, so the run before a
  crash keeps its log. A failed save is tried once more on the next pass. `wiiu_sd_failures` counts
  failed saves and log writes with the last error number of each, the writer's 10 s lines and the logs
  say so when the count moves, and `wiiu_sd_health` writes and reads back a small file and says how much
  room the card has.
- `wiiu_diag_start`, `wiiu_diag_line` and `wiiu_diag_stop` are the log every app shares: `log.txt`
  in the app's folder with `[sec.ms] L ` in front of each line (L is I, W, E or D, the seconds count
  from the start of the program), a t0 line that gives the console's uptime and local time at zero,
  and the SD health line. `abort.c` supplies `__wrap_abort` to any app linked with
  `-Wl,--wrap=abort`: the call stack goes to the system log and, through `wiiu_diag_crash` (no lock,
  no allocation), to `log.txt`. `make diag-test` checks the stamps, the previous log, the crash
  write and the env reader. `BiscottiLog.h` wraps these calls as `Biscotti::Log` for apps, adds
  `LOG_LEVEL` and the page console's route into the log (`wiiu_diag_console`, `CONSOLE_LOG`), and
  `make biscotti-log-test` checks it.
- `wiiu_env_read` and `wiiu_env_apply` read env.txt for every app. They set each line, log it, flag a
  name that no source reads and no README shows (`envnames.h`, generated by
  `check-env-docs.py --write-names`, with the unset values from `env-defaults.txt`), skip a line over
  1023 bytes, and log `env: N lines, M unknown, K equal to the default`. A value under a name with
  KEY, TOKEN, SECRET, PASS, COOKIE, AUTH, CRED, SESSION or SIGN in it, or a value over 32
  characters, is logged as `<N chars>`. `wiiu_env_logged` gives the same text to an app that reads
  its own env.txt, as webtest does.
- `crash.c` is the fault handler. `wiiu_crash_context_start` sets a callback on every core for DSI (a
  bad data address), ISI (a jump to a bad address) and program exceptions (a trap or a bad
  instruction). The callback copies the faulting context and sends the thread on to a plain function,
  on its own stack below the fault or on a 32 KiB spare one when its stack is spent, with interrupts
  on so the card's requests can finish. That function writes a line with the kind, thread name, core,
  pc, lr, dar, dsisr, sp and msr, the 32 registers, ctr, cr and xer, and up to 32 return addresses
  from the stack, built by hand with no lock and no allocation, to the system log and through
  `wiiu_diag_crash` to `log.txt`. Then OSFatal puts the kind, the pc and where the log is on the
  screen. A second fault while it writes, or one inside it, goes to Cafe OS's own handler. A kind
  that already has someone else's callback keeps it. `wiiu_diag_now` writes a block of lines to
  `log.txt` at once, each stamped, through the same no-wait write; the heartbeat's stall records use
  it. `make diag-test` checks the fault text against a fake stack (walk end outside the stack, on a
  loop, on an unmapped sp) and the record write.
- The five apps also start the heartbeat (`present/Heartbeat.h`) in its stall-only mode: no lines
  while all is well, and the main and engine loops are watched by a count they add one to each pass,
  with the heartbeat's threads reading the clock once a second. A loop that stops past its limit, or a
  core whose heartbeat is late, gets the `watchdog from core N:` lines and every thread's state, pc,
  lr and up to six return addresses off its saved stack (`stack a b c`) written to `log.txt` at once through `wiiu_diag_now`, again every 15 s while it lasts, and a
  `runs again` line when it's back. The list starts with `listThreads at A`, the rpx's own address
  of that function on this run, so the stack addresses can be lined up with the elf's symbols. The heartbeat threads take row `HEARTBEAT`'s priority; its core
  `any` puts one on each core, and a core number puts a single one there, which costs less but can't
  report that core's own hang. While HOME has the foreground the watch waits.
- `present/OutOfMemory.h` is the memory guard's handler for the apps with one fixed page (LitefinU,
  RedditU, TwitchU, Connect). When the guard stops the page's script, the app logs
  `memory: the page ran out (N this run), its script was stopped; malloc in use X KiB of Y KiB; ...`
  and puts its error page up, where A loads the start page again. Connect loads its page again
  right away. Biscotti Web has its own dialog.

| Switch | Values | Default | What it does |
|---|---|---|---|
| `CRASH_CONTEXT` | 0 or 1 | 1 | 0 leaves DSI, ISI and program exceptions to Cafe OS, with no record in `log.txt` |
| `CRASH_CONTEXT_TEST` | dsi, isi or trap | unset | Faults on purpose at startup, right after the handler is set, to check it. Take it out of env.txt after |
| `HEARTBEAT` | 0 or 1 | 1 | 0 starts no heartbeat, so no stall records |
| `HEARTBEAT_MAIN_STALL_MS` | ms, 500 or more | 3000 | How long the main thread's loop may go without a pass before a record |
| `HEARTBEAT_ENGINE_STALL_MS` | ms, 500 or more | 10000 | The same for the engine thread's loop; a long page script counts |
| `HEARTBEAT_LATE_MS` | ms, 500 or more | 3000 | How late a core's heartbeat may be before a record |

- A whole-file save is `wiiu_writer_save`, or `wiiu_save_file` on a thread that may wait. It writes
  `path.new` and syncs it, removes `path`, and renames. A first save puts an empty `path` down first,
  so a lone `path.new` only ever means the old file went after the new one was whole.
  `wiiu_recover_file` at startup, before the file is read, renames a lone `path.new` and drops one
  that has its `path` beside it. `make sdwrite-test` stops a save after each of its file calls in a
  child process and checks what recovery leaves.
- The disk cache's entry files, its index and its cleanup all go through the writer, so an entry's
  file is made after any remove of an old one with the same name. An entry serves nothing until its
  writes are on the card. An entry has one job queued at a time: the chunks curl hands over between
  passes, its headers, and its file's making and closing all go out in that one job, and an entry
  dropped before its job runs writes nothing. An answer with `Cache-Control: no-cache` gets stored
  like any other, and only `no-store` or no ETag and no Last-Modified keeps one out, as does a
  request with `no-store` of its own or fetch's `cache: 'no-store'`. A 304's stored body is read
  when the 304 comes in, before its headers go to the entry. One that won't read drops the entry and
  the load goes out again once without validators, as a miss. A 304 to the page's own validators
  goes on to the page without the body. A body lost again after that one new load fails it. Each of
  these logs `disk cache: 304 for <host><path> with no body to serve, <why>; <what it does>`. The cleanup
  opens or removes one folder a turn, reads up to 32 names, or deletes up to 8 files, and removes
  nothing while a folder is open for reading. The ad filter's parsed cache is saved the same way.
- A read or write of up to 64 KiB from a buffer that isn't 64-byte aligned goes through an aligned
  one of libwiiucompat's, so wut makes one FSA call for it instead of up to three. Buffers that get
  written whole, a log's or a save's, come from `memalign(0x40)`.
- The engine reads `/vol/content` at startup only: ICU's data, WebCore's images, which
  `WebProcess::initialize` reads into memory, and the CA bundle, which curl reads for the first
  connection and keeps for a day (`CURLOPT_CA_CACHE_TIMEOUT`'s default).

A new writer joins by handing its work over: `wiiu_writer_call` for anything that touches the card,
or `wiiu_writer_call_as` to count it under a name of its own,
`wiiu_writer_remove`, `wiiu_writer_save` with `wiiu_recover_file` where it loads, or a log. Work
handed over runs after everything handed over before it, so a remove and a later write of the same
name land in that order. A job that can wait for the next run checks `wiiu_writer_stopping` and
skips its card work once the app is on its way out. Every 10 s the system log gets

    writer: queue Q, peak P, J jobs, worst delay D ms, worst job T ms KIND, logs L KiB, dropped X KiB, aligned copies A

with what's still queued, the most that was, the jobs run, the longest one waited, the longest one
took and what kind it was, the log bytes written and dropped, and the reads and writes that went
through an aligned buffer since the start. When jobs ran, a second line follows:

    writer: jobs cache C (waited up to W ms), sync S (...), ..., longest pass P ms with N jobs, X superseded saves dropped

with the jobs of each kind and the longest any of them waited: `cache` is the disk cache's entries,
`cache cleanup` and `cache move` its cleanup and moving an old folder aside, `sync` the engine thread's deferred fsyncs, `save` and `remove` whole-file saves
and removes, and `call` everything else. Once anything has asked, a third says how many font file
checks there have been since the start and how many of them went to the card. A job that takes a
second or more gets a line as it finishes, with the file for a save or a remove:

    writer: slow job, KIND took T ms after waiting W ms for PATH

cairo checks a font's file is there every time it makes a face from a fontconfig pattern, which on
a page that falls back to other fonts is many times a second, and each check is a round trip to the
card. `deps/cairo/font-file-check.patch` sends that check to libwiiucompat's `wiiu_access_kept`,
which keeps the first answer for each path, a no included, for the rest of the run. The engine puts
the console's four fonts in at startup, having just written or found them, so those never go to the
card at all. `make access-test` replays 5,000 face lookups against a counting stand-in for
`access()`.
The disk cache's exit save says `disk cache: exit save took N ms, the writer's queue included, E
entries, L still loading dropped, U unwritten dropped`. It lets the entries' own writes go out
before it builds the index, and an entry whose write failed or is still queued then goes, so
index.dat never lists a body that isn't on the card.

**The cookie jar**

WebKit's `CookieJarDB` keeps cookies in SQLite and asks it on every request and every
`document.cookie`, on the engine thread. On the card that was most of a page load: on the page mix
the jar's SQLite was 28 s of Bing's 45 s, 29 s of Wikipedia's and 12 s of w3schools', and the file
grows with use. So SQLite runs on `:memory:` with WebKit's own schema and queries, and
the profile's `cookie.jar.db` is only read at start and written whole behind the engine thread
(`CookieJarMemoryWiiU.h`):

- At start the file is read in one go, after `wiiu_recover_file`, and its cookies are copied in. A
  rollback journal beside it means SQLite last wrote the file and may have stopped mid-commit, so
  SQLite opens it to roll that back first. A file that isn't a whole cookie database starts the jar
  empty. One that's there but can't be read keeps the run's cookies in memory and isn't written
  over. The jar reads it again 2 s later, then 4, 8, 16, 32 and 60 s apart, 8 reads in all. Once
  one works, the file's cookies join the run's (the run's win where both have one) and saves
  start. "Delete cookies" while the file couldn't be read leaves the file's out, and clearing a
  host leaves out the file's cookies for it and its subdomains (past 64 hosts, all of the file's).
  Deleting one cookie in that time doesn't, so it can come back from the file.
- With `WEBKIT_COOKIE_JAR_SEAL=1` (RedditU sets it) the file is sealed (`CookieJarSealWiiU.h`): the
  whole image under AES-256-GCM, the key from HKDF-SHA256 over the console's serial and product
  code (MCP), a fresh salt and nonce at every save, and the save time in the authenticated header.
  A plain file opens as before and the next save seals it; a sealed file opens with the switch off
  and the next save is plain. Each start saves a sealed jar again, so its time says when the app
  last ran, and one older than `WEBKIT_COOKIE_JAR_UNUSED_DAYS` (30) opens empty. A file that fails
  to open (changed, cut, another console's) starts the jar empty and is written over. With no
  console key, or no memory for the key or the cipher, a sealed file is left alone and the run's
  cookies stay in memory. It keeps a copied
  card from working on a computer or another console. It doesn't stop someone holding this console
  and its card, since no console-only secret is reachable from an app.
- What the file keeps: persistent cookies that haven't expired, at most 80 a domain (the most
  `searchCookies` hands back) and 3000 in all (RFC 6265's floor), dropping the least recently set.
  Session and expired cookies are dropped at load and never written. Load writes the file again
  when it dropped any, so it can't grow without bound. A full jar's file is about 380 KiB.
- A change that touches a kept cookie starts a 3 s timer, and changes in that time go in the same
  save. The save sweeps expired cookies from memory, builds a new database with the jar's schema
  and the kept cookies in memory, and hands it to the writer, which saves it with
  `wiiu_save_file`, so a power cut leaves the old file or the new one, whole. One save waits on the
  writer at a time, and one identical to the last isn't written. The jar looks 5 s after it hands
  one over, and a save the writer couldn't finish, which the `F failed` count shows, goes again
  2 s later, and twice as long after each one in a row that fails, up to a minute, for as long as
  the app runs. A save that finishes starts the wait over. At exit the jar queues a last save before
  the writer stops. A crash loses at most the last few seconds of cookie changes.
- `WEBKIT_COOKIES_IN_MEMORY=0` in env.txt goes back to SQLite on the file.

`make cookiejar-test` runs it on the Mac with the host's SQLite: sets, reads, deletes and expiry
with CookieJarDB's statements, the caps, a junk file, a hot journal, every stop point of a save
direct and through the writer, the waits after failed saves, a file read late into a jar that
already has cookies, and SQLite's own file calls per search (none after load). At start
the system log says

    cookies: loaded N cookies in M ms, dropped D expired or over the caps, file B bytes

and every 10 s with anything going on

    cookies: N in memory, Q writes queued, last write took T ms, S searches took X ms, C sets, V saves (last K cookies), F failed

A save the writer couldn't finish says

    cookies: the last save didn't finish, saving again in W s (R failed in a row)

and a file that couldn't be read at start says

    cookies: can't read PATH, keeping cookies in memory and reading it again in 2 s
    cookies: still can't read PATH, reading it again in W s (try T of 8)
    cookies: read PATH on try T, took K of its N cookies, saving to it from now on
    cookies: gave up on PATH after 8 tries, this run's cookies stay in memory only

**Web storage**

Each profile has a 64 MiB combined launch budget for IndexedDB, AppCache and CacheStorage,
controlled by `STORAGE_BUDGET_MB` (0 disables eviction and runtime quotas). The engine purges cache
trash and evicts whole origin groups before opening stores. The default runtime limits are 32 MiB
of IndexedDB estimates shared by all profile origins, with a 32 MiB per-origin cap, and 32 MiB global
for AppCache, with a 32 MiB default AppCache
origin quota. IndexedDB opens and reads always pass admission, even above the runtime share.
Successful rollbacks release reservations; other completed estimates reconcile with disk size on
growth requests at most once every five seconds across all profile origins. Index backfill reserves
each generated entry and aborts the upgrade on quota denial. Puts reserve referenced blob file
lengths before persistence; missing sizes and overflowing sums reject the put. Native CacheStorage
is compiled out.
SQLite overhead and the separate AppCache and retained CacheStorage allocations can exceed the
combined launch budget during a run. localStorage keeps
its separate quota. See
[storage](sdk/storage.md) for grouping, saved totals, profile counts and runtime limits.

A page's `localStorage` holds 64 MiB per origin, set once when the first page is made. `WEBKIT_LOCALSTORAGE_MB=<MiB>`
in `env.txt` changes it (WebKit's own is 5). It takes whole MiB from 0 to 2047; a sign, a fraction, trailing text or a larger number is ignored and the quota stays 64. The log says `web: localStorage quota`.
An origin's area is read whole into the JS heap, so a big one costs heap and first-use time.

`localStorage` lives in `data/WebStorage`, one SQLite file per origin. `setItem` only changes
WebKit's map in memory, and a 1 s timer hands the changes to the storage thread, which commits them
to the file. Each commit is a few writes and fsyncs, and the engine thread waits on that thread when
a page first uses storage and at exit. So each origin's database runs on `:memory:` too
(`WebStorageMemoryWiiU.h`):

- The first use reads the file whole, after `wiiu_recover_file`, the same way the cookie jar does,
  and a hot journal gets rolled back first. A save the writer still holds wins over the file. A file
  that isn't a whole database starts empty and the next save writes over it. One that can't be read
  stays in memory only for the run.
- After each commit the whole database goes to the writer, which saves it with `wiiu_save_file`. A
  newer save of the same origin replaces one still waiting and frees its image, and one identical to
  the last isn't queued unless the last one failed to write. When an origin's table empties, its
  file goes. A count of the table that fails queues nothing.
- A power cut or crash loses the last second of changes plus whatever the writer hadn't saved yet,
  which is at most one writer pass (3 s, 15 s while video plays). The file is the old one or the new
  one, whole. At exit the last commit is queued before the writer stops.
- `WEBKIT_STORAGE_IN_MEMORY=0` in env.txt goes back to SQLite on the file.

`make webstorage-test` runs it on the Mac with the host's SQLite and StorageAreaSync's statements:
30 commits of 5 items make about 1,100 SQLite file calls on the file and none on memory, and the test
covers superseded saves, removal, a pending save read back, a hot journal and a junk file. The
system log says, as each origin opens,

    local storage: PATH loaded, B bytes, in M ms

and every 10 s with saves going on

    local storage: Q saves queued, W written, R files removed, S superseded, F failed (last errno E), last write took T ms

A save into a folder that's gone makes the folder first (the tracker takes `data/WebStorage` with the last
origin it holds). A write that fails stays the newest image for its file, which a load reads, and is tried
again 3 s later, up to five writes.

IndexedDB lives in `data/Cache/IndexedDB`, a folder per origin, with SQLite on the file. browsertest's
`indexeddbfile` check stores a record after every check that deletes site data, logs
`indexeddbfile: N files, B bytes under data/Cache/IndexedDB` and fails when nothing is there. At the
next start `indexeddbrestart` logs the same count and reads the record back, the way `cookierestart`
does for a cookie.

The tracker (`StorageTracker.db`) stays on the file, on the storage thread. IndexedDB
(`data/Cache/IndexedDB`) runs on its own work queue, and every `SQLiteDatabase` already sets
`temp_store=MEMORY` and on the console `journal_mode=TRUNCATE`.

A disk cache entry that's still fresh serves with no request at all. Its lifetime is its
`max-age`, or else `Expires` less `Date`, and its age counts from when its answer came in or last
got a 304, plus the `Age` header or how far the server's `Date` was behind the console's clock, so
a console clock that's off by hours only makes entries older. The lifetime is capped at 30 days,
so a wrong header can't keep a file from ever being checked again. `immutable` counts as any other
`max-age`. Everything else asks the server with the entry's ETag and Last-Modified, as it did
before: an entry past its lifetime or with none, one with `no-cache` or `must-revalidate`, a `Vary`
on anything besides Accept-Encoding, a reload, a request with its own `no-cache`, `max-age=0` or
`Pragma: no-cache`, a Range request, anything but a GET, and a clock that went back past the stored
time. A 304 takes the answer's new headers into the entry and starts its age over; an `Age` or
`Date` the 304 doesn't have goes, so the first answer's age doesn't count twice. An answer that
came after a redirect isn't kept, since the first URL's entry would serve it with no request and no
redirect, and the first URL's old entry goes. A 304 after a redirect serves the last URL's entry.
The index keeps
each entry's stored time in a fourth column, and an older index without it revalidates each entry
once. `WEBKIT_DISK_CACHE_FRESH=0` in `env.txt` turns this off, and every use revalidates again.

A new answer's lifetime counts from the time the index keeps, or now, rather than the entry file's
time on the card, so taking an answer in makes no file call on the engine thread.

The cache folder, `data/Cache` in the app's folder, holds `index.dat` and 16 bucket folders, `0` to
`F`. Each entry is one file with an 8.3 name, `F/0A1B2C3D.0`: the folder and the eight hex digits
come from the SHA-1 of the URL, and the digit after the dot tells apart URLs that would get the
same name. A FAT folder is a plain list that every open, create and stat reads through, and a long
name takes a slot for every 13 characters plus one, so the old layout's two 40-character names per
entry cost 10 slots in one folder where this costs one slot in a folder of about a sixteenth the
entries. A bucket folder gets made with its first entry. The file starts with `CCE1` and the length
of its header area, 4 bytes big-endian; the area holds the response's `Name: value` lines padded
out with newlines, 256 bytes over the header rounded up to 512, and the body follows it. A 304
writes the new headers over the area and leaves the body alone. Headers that outgrow the area get
the whole file written again under a `.T` name that takes the entry's name once it's whole, and the
log says `disk cache: a 304's headers grew <host><path>'s header area by N bytes, the writer moves
its body`. The entry's length counts the bigger area from then on, so the 304's body is read
before its headers go in.

The cache keeps at most 32 MiB, what the apps ask for, and 150 entries. On the console a cache
folder of 205 files loaded and saved fast and one of 640 to 705 took seconds for every SD call, and
150 entries is 150 files, about 10 in each bucket. Past either limit the least recently used entry
goes, with one remove on the writer. `WEBKIT_DISK_CACHE_ENTRIES=<n>` in `env.txt` sets the entry
limit, 16 to 65,536, and `WEBKIT_DISK_CACHE_MB=<n>` the byte limit in place of the app's, up to
1,024; `WEBKIT_DISK_CACHE_MB=0` turns the disk cache off. `WEBKIT_DISK_CACHE_BUCKETS=<n>` sets how
many folders new entries spread over: 16, 256, or 1 for the cache folder itself. Entries already on
the card keep their folder, since the index has each one's name.

Once the whole body is in, an 8-byte end mark goes after it, `CCEE` and the body's length. A body
read checks the file is the size `index.dat` has plus the mark, and that the mark is there for the
body it holds, so a file cut short by a crash, or written again for a new answer after the last
index save, reads as no entry: a fresh entry's load goes to the network as if it had never been
there.

`index.dat` starts with `cache3 closed` or `cache3 open`, then a line per entry, most recently used
first: URL, size, expiry, stored time and file name. Closed means every file in the folder is
listed. A save says open while an entry is still loading or a sweep is due, and the first new entry
of a run saves the index open before its file is made, so a run that ends in a crash leaves it open.
It's saved at most every 20 s when something changed, and at exit, after the entries still loading
have gone. The start reads the index up to the entry limit, and nothing gets deleted or listed on
the card. The startup log's `disk cache: N entries, K KiB loaded from index.dat (open or closed, L
left out) in T ms, F folders, limits ...` line says what it took.

A line can carry two more fields, the entry's header area length and its headers with backslash,
newline, carriage return and tab escaped, so an entry from an earlier run knows its headers without
opening its file. The most recently used entries' headers go in, up to 4 KiB for one and 512 KiB in
all; the rest, and lines from an index without them, read the file's header area on first use as
before. A fresh entry's body comes off the card on the disk cache's reader thread, and the response
goes to WebKit once the body is in, so a file that won't read drops the entry and the load goes to
the network as if the entry had never been there. The file keeps its name while it's being read,
even when its entry goes, so a new entry can't take that name until the read is done. A 304's body
is still read on the engine thread. `WEBKIT_DISK_CACHE_READER=0` in `env.txt` reads fresh bodies on
the engine thread again. With every index save the log says

    disk cache: headers from index.dat H, from the card C; bodies read off the engine thread B (F failed, longest L ms), on it E

The engine purges `data/Cache-trash` before the index loads. 30 s after the start the cleanup begins
on the writer. It retries any cache trash that remains, and
when the index was open, or lines were left out because the limits came down, it sweeps the
buckets for files the index doesn't list. `disk cache: cleanup done in S s, M ms of it on the card
over N turns, worst W ms: ...` says what it did. An index from an older build, or none, means the
folder can't say what its files are, so the cache starts empty and the writer sweeps the HTTP files
in place. IndexedDB, AppCache and CacheStorage stay in their directories. This creates no new
cache trash. The cleanup deletes unlisted HTTP files a few at a time.

Every 60 s that the cache did anything, and at exit, the log says what it did in that stretch:

    disk cache: last 60 s: F fresh, R revalidated, C changed, M missed, L lost, S stored (P in packs); evicted E for the entry limit, B for bytes, T by pack turnover; N entries (K in packs), Z KiB; hosts www.reddit.com 2/10/0/30, ...

Fresh served with no request, revalidated got a 304, changed had an entry and got a new answer,
missed had none. Lost had an entry whose body wasn't whole on the card, a file missing or cut
short, so the entry went and the load went to the server with no validators. The hosts are the four with the most loads, each with the same four counts in
that order. Evictions for the entry limit while pages still miss mean 150 files is too few for
them.

`WEBKIT_DISK_CACHE_PACK=1` in `env.txt` puts small entries in pack files. A new entry keeps its
body in memory while it loads, and once it's whole, if it's 64 KiB or less with its headers, it
goes on the end of a pack in the cache folder, `PK000001.DAT`, as the same bytes its own file would
hold. `index.dat` names it by its pack and offset, `PK000001.DAT@4096`, and packed entries don't
count toward the entry limit, only the byte limit. One that grows past 64 KiB gets its own file
after all. A pack takes records up to 4 MiB, then the next one starts, and when a fifth starts the
oldest goes with every entry in it: `disk cache: PK000001.DAT dropped with N entries for a new
pack`. Space an entry leaves in a pack only comes back that way, and a sweep removes packs older
than the oldest one kept. A 304 whose headers outgrow a
packed entry's header area drops the entry, and its next load makes a new one. A pack the writer
finds shorter than the next record's offset, after a crash, makes the next record start a new one.
The start says `disk cache: packs on, N entries in packs, newest PK000003.DAT at K KiB, ...`.
Entries already in packs still serve with the setting off. Off is the default.

`make disk-cache-limits-test` checks the settings and the limits on the Mac, and `make
disk-cache-pack-test` the pack names, the ring, records read back at their offsets, the index and
the sweep with packs, and the 60 s line. `make
disk-cache-layout-test` the names, the entry file's header area, the index, moving a 705-entry old
cache aside and the cleanup's turns, against a real folder. `make disk-cache-reader-test` checks the
headers on index lines and counts the file calls a fresh entry's use makes on each thread.
`make disk-cache-fresh-test` checks the arithmetic and the decisions on the Mac.

**Threads and cores**

- `OSCreateThread` priorities run 0 (highest) to 31. The raw priority a thread runs at is that
  plus 64 for an app thread, 32 for an I/O thread and 0 for a driver thread, so system threads
  always outrank the app. The engine thread at 17 runs at 0x51, `main` at 0x50, and a priority 1
  watchdog at 0x41 (measured). The bands are from an emulator's sources.
- System threads on each core, raw priority (from my thread dumps): alarm and heartbeat 0x00, IPC
  0x0F, the driver and ProcUI threads 0x10, the alarm callback and thread terminator threads 0x21,
  and the driver's app I/O thread 0x30, which runs async `FS*` completions and callbacks. Cores 0
  and 2 have a cache thread at 0x0C. Core 1 also has the system manager and the debug shell at
  0x00, the GX2 interrupt thread at 0x0D to 0x0F, and AX's two at 0x0E and 0x30 (seen in the
  HOME menu's dumps). ContentRedirection's per-core I/O thread runs at raw 0x40, above every app
  thread but a priority 0 one.
- `main` is pinned to core 1, which has the big L2 (core 1 has 2 MiB, cores 0 and 2 512 KiB each,
  from reverse engineers' statements, not measured). Only core 2 keeps running while HOME has the
  foreground. On release, user threads on cores 0 and 1 get suspended, and a thread that doesn't
  reach a suspend point holds the release up: a core 1 thread waiting in `select` stopped it
  (measured). So a thread that blocks for long, in `select`, `fsync` or a cache
  cleanup, goes on core 2.
- A thread created with no core in its attributes takes its creator's (an emulator's code, not
  measured). A thread can't move once it runs: `OSSetThreadAffinity` on the calling thread returns
  FALSE (measured). Set the core in `OSCreateThread`'s attributes.
- Equal-priority threads on a core don't share it unless they have a run quantum. wut gives its
  pthreads 1 ms. A raw `OSCreateThread` thread has none until `OSSetThreadRunQuantum` sets one, so
  a busy thread runs until it blocks or something of higher priority wakes.
- `OSUninterruptibleSpinLock`, which is wut's malloc lock, turns interrupts and thread
  cancellation off on the holder's core and raises it to priority 0, while other cores spin. No
  blocking call, FS call or IPC inside it: the holder gets switched out and the lock stays held. The
  core's own IPC replies and alarms wait for the release, so a long hold delays that core's file
  I/O. No `malloc` from an interrupt handler either. That's from an emulator's code and how it
  models the lock, not measured.

**Sockets**

- A process gets about 32 socket handles, and wut's `poll` and `select` refuse any handle number of
  32 or more with EINVAL, and curl polls. Keep the total under about 24, curl's idle connections
  included. The `poll` and `select` limit is in wut's headers and code. The 32 handles for a process
  is an emulator's number, not measured.
- A socket reads back an 8 KB receive buffer. Set `SO_WINSCALE` first, then `SO_RCVBUF`, both
  before `connect`, since the window scale goes out in the SYN, and read the buffer back to see
  what took. Whether the order matters isn't known. Measured: a 262144 request made before
  `SO_WINSCALE`, with `SO_RUSRBUF` set first and a 3 MB pool handed to somemopt, was refused with
  errno 22 and the socket read back 8192. 128 KiB with window scaling on hasn't been measured.
- Close every socket before `main` returns. `socket_lib_finish` waits for open sockets, and an app
  that exits with some open can be left loaded.

**The video decoder**

- Every call into the decoder has to happen while the app has the foreground. Measured: an `End`
  after the app gave up the foreground stopped the app with a DSI on a write to a UVD ring pointer
  register, so that register is presumably out of reach then. `End` and `Close` run in ProcUI's
  release callback, before it returns, and nothing decodes again until the acquire callback. No
  crash since.
- Profiles 66, 77 and 100 only, 4:2:0, 8 bits. The decoder is sized for level 4.2, the practical
  maximum. A stream above it isn't known to decode.
- 1080p60 High takes 17.8 ms a picture on the console (measured), 7% more than 60 a second allows,
  and a keyframe takes up to twice that. 720p60 (8.4 ms a picture) and 1080p30 are the ceiling, and
  `Options::maxPixelRate` keeps the rest out of the picker.
- The work memory is `0x480000 + MaxDpbMbs(level) * 1024 + 1023` bytes, and the decoder's DPB lives
  inside it, so the pictures a stream references cost nothing outside it. For level 4.2 that's
  0x26803FF, which is what `decode.c` passes. The level terms are from an emulator's code and the
  formula isn't checked against the console for any other level. The block has to pass
  `H264DECCheckMemSegmentation`, which returned -1 for memory it refused (measured).
  Every block that passed sat in the first 256 MB of the heap, so it is reserved early.
- The output is NV12 with rows padded to 256 bytes and heights to 16, so 1080p comes back as 1088
  rows. Size the textures with `GX2CalcSurfaceSizeAndAlignment` and don't compute the pitch.

**Input**

- The GamePad's default read mode keeps only the latest button state, so a press that comes and goes
  between two reads never shows up. Call `VPADSetButtonProcMode(VPAD_CHAN_0, 1)` and read 16
  samples each time, newest first, taking edges from `hold` oldest to newest. 16 is all it keeps, so
  a read gap of more than about 90 ms can lose a press. wut 1.9.1's header has only
  `VPADGetButtonProcMode`, so the setter has to be declared by hand. That's from the library's
  header comments and how other programs use it, not measured here.

**GX2**

- Take every surface's size, pitch and alignment from `GX2CalcSurfaceSizeAndAlignment`. The rules
  it applies: linear pads a pitch to at least 64 elements (256 for an 8-bit format) with a base at
  256 bytes, 1D tiled uses 8x8 tiles, and 2D tiled pads to a 32x16 element macro tile (128x16 for
  8-bit) with a base at 2 KiB and up, heights padding to 16. `GX2_TILE_MODE_DEFAULT` turns a
  surface smaller than one macro tile into 1D tiled. A compressed format counts in 4x4 blocks. The
  largest texture is 8192x8192.
- BC formats are textures only, never render targets. Their data has to be tiled to the mode the
  descriptor says, so art in them gets tiled before it ships.
- A CPU write to texture memory needs `DCFlushRange` on the range, then `GX2Invalidate` for the
  texture before the draw that reads it. `GX2_INVALIDATE_MODE_CPU_TEXTURE` does both. After a GPU
  draw into a texture that gets sampled, invalidate for the color buffer and the texture. Nothing
  the CPU writes may still be read by a draw that's been submitted, so wait on the draw's
  timestamp first.
- Pass `GX2Invalidate` a base aligned to 256 bytes and a size that reaches the last byte. It
  works in 256-byte units, and both emulators truncate the base.
- A GPU copy, `GX2CopySurface`, is a draw. It disturbs the bound state, so set the context state
  again after it.
- Until the console measures a real one, a 60 fps frame's budget is 1,500 draws and 2 ms of the
  CPU's time sending them. `GX2SetContextState` makes the GPU load all its state again, so a few a
  frame at most.
- Emulators can't check these: a partial rectangle in `GX2CopySurfaceEx` (Cemu ignores every
  rectangle but the whole surface, and the console honors them, which screentest checks), cache
  flushes and invalidates, or timing. A surface that draws right in Cemu can still be wrong on the
  console.

**Memory**

- MEM1 is 32 MiB.
- The loader's code area is 64 MiB, and it holds the app's text and a buffer the size of its
  compressed relocations while it loads, which spans every non-allocated section but the import,
  CRC and file info sections. The symbol tables don't count. Past 32 MiB of text,
  `crt-order.ld` and the check scripts are what keep the constructors and the save helpers working.

## Memory

Every app that runs the engine (webtest, Biscotti Web, TwitchU) and jsctest starts a memory
watchdog: a thread on core 2 (the `MEMORY` row of the thread table) that reads what malloc has
handed out once a second. That count is kept as allocations come and go, so reading it costs one
load, where `mallinfo` walks the whole heap with interrupts off. Every `WEBKIT_MEMORY_LOG_S` seconds
(default 10 at debug, 0 otherwise; explicit 0 turns the line off) the system log gets

    memory: in use 212.4 MiB, MEM2 free 700.1 MiB, JS heap 40.0 MiB, collections 12, peak 231.0 MiB, soft 0, hard 0, last freed 0.0 MiB, check 35 us

MEM2 free is what's left of the block wut's sbrk takes from MEM2 for malloc. The JS heap is its size
after the last collection, and collections counts them. Peak is the most in use the watchdog has
seen. Check is the slowest check since the line before.

A line from the engine thread says what holds the memory by owner, from counters the owners keep,
so no heap walk. It goes out 3 s after the engine starts, when the watchdog's reading first crosses
the soft or hard line (with `WEBKIT_MEMORY_PRESSURE` off), and after each release, and before
a soft one (with it on). `WEBKIT_MEMORY_BREAKDOWN=1` adds one at the memory line's period, and `WEBKIT_MEMORY_BREAKDOWN=0`
turns them all off. These event reports default off below debug; explicit `1` enables them at any
level, with periodic reports only when the memory interval is nonzero. The line ends with `why:`, the reason it went out: `after start`, `soft line
crossed`, `hard line crossed`, `before a release`, `after a release` or `periodic`.

    memory: by kind: malloc 612.3 MiB; JS cells 290.0 MiB (144.5 after the last collection, 140.2 after the last full one), 3.1 MiB outside the JS heap; block pool 312.0 MiB in slabs, 20.3 MiB of it free; memory cache 30.1 MiB, images 40 of 25.0 MiB, 18.2 MiB of it decoded; back/forward 1 pages; layers' GPU memory 40.2 MiB; JIT code 9.3 MiB

JS cells is what JavaScriptCore's blocks and big single cells take now, which grows between
collections, where the watchdog's JS heap is the size after the last one. Outside the JS heap is
what its objects hold elsewhere: array buffers and what DOM wrappers report. The block pool's slabs
count in malloc whole, free blocks and all. The memory cache counts every resource WebKit keeps,
live or dead, and images' size includes what's decoded. Layers' GPU memory is the compositor's
textures and buffers. The periodic line is off with `WEBKIT_MEMORY_LOG_S=0`. Each line walks the
memory cache's resource list on the engine thread, which is why it isn't on every period by default.

JavaScriptCore lets its heap grow by a share of itself before it collects again: double under a
quarter of the RAM it plans for, 1.5 times under half, 1.24 times past that. `WEBKIT_JS_RAM_MIB`
is that RAM, 256 unless set, so past a 128 MiB heap it collects every 24 percent of growth. `0`
plans for all of MEM2, where a 144 MiB heap takes another 144 MiB first. An app that sets
`JSC_forceRAMSize` keeps its own. The start-up line says which:

    memory: JavaScript collections planned for 256 MiB, every 24 percent of growth past a 128 MiB heap, WEBKIT_JS_RAM_MIB=0 for all of MEM2

At debug, each collection that held the script for 20 ms or longer logs a line from the thread that ran it:

    gc: full collection took 1125 ms, JS heap 190.0 -> 40.0 MiB, malloc 412.3 MiB, collection 12, 1480 ms in all

The kind is `full` or `eden`. The heap sizes are before and after, malloc is what's in use after,
the collection number is the watchdog's count, and the last figure is every collection's time so
far. The cost is two clock reads per collection. `WEBKIT_GC_LOG_MS` sets the line: `0` logs every
collection, a large number such as `99999999` turns the lines off.
Below debug the lines default off; an explicit threshold enables them at any level.

`WEBKIT_THREAD_TIMES=<seconds>` (off by default; 10 is a good period) has the watchdog's thread read
every thread's consumed core time from coreinit's active thread list at that period and log

    threads: busy over 10000 ms: core 0 10.0%, core 1 82.0%, core 2 1.5%, any core 3.0%; 41 threads; most: "engine" core 1 71.4%, "curlThread" core 0 9.8%

Each core's share is the time of the threads tied to that core, as a share of the period, and "any
core" is the threads allowed on all three. The names are the OSThread names, `unnamed` when a
thread has none, and a thread under 2 percent isn't listed. The first pass only takes the baseline.
coreinit adds a thread's time when it stops running, so a thread that runs the whole period
without being switched out shows low until it is. The list isn't locked, so each link is followed
only to an address that holds a thread's tag, and a pass ends after 96 threads. It runs on the
watchdog's thread on core 2 and costs a read of each thread's record.

With `WEBKIT_MEMORY_PRESSURE=1` (Biscotti Web sets it unless env.txt does) it also releases memory at two lines under a budget,
`WEBKIT_MEMORY_BUDGET_MIB` (default 600, which leaves MEM2's other 337 MiB to video, layers and the
system):

- soft at `WEBKIT_MEMORY_SOFT_MIB`, default 60 percent of the budget (360 MiB): WebCore's
  pressure release without its critical part (dead resources, font, style and glyph caches),
  decoded images not painted in the last second, and a full collection
- hard at `WEBKIT_MEMORY_HARD_MIB`, default 85 percent (510 MiB): the critical release, which adds
  the back/forward cache, every live resource's decoded data, all compiled code and a synchronous
  full collection

The release runs on the engine thread between frames and logs

    memory: soft pressure at 362.0 MiB, freed 41.3 MiB, 180 ms

A level is entered at its line and left 2 percent of the budget under it. While entered, its
release runs again every 30 s, and nothing soft runs within 30 s of a hard one. When a hard
release leaves the app over the hard line the log says `memory: exhausted` and the app's handler
from `Biscotti::setMemoryExhaustedHandler` runs, if it set one. jsctest's releases are a full
collection only, since its scripts are on the stack when they run, and
`JSCTEST_MEMORY_STRESS=1` runs a script that allocates through both lines.

`MEMORY_STATS_WALK=1` adds a `memory: heap` line after each memory line, from a walk of malloc's
chunks: arena size, free bytes and chunk count, free bytes in chunks under 32 KiB, how many holes of
15 to 17 KiB, the largest free chunk, and the block pool's slabs. The walk holds malloc's lock with
interrupts off on core 1 for tens of milliseconds a time, which starves audio, touch reads and
alarms, so it's for diagnosis runs only. Off by default. It's the one switch for every heap walk in
the engine and the apps (see "No heap walks" below).

`WEBKIT_EXIT_GC=1` runs a last garbage collection when the engine shuts down. It's off by default:
the process ends right after, the OS takes the memory back, and a collection after a big page took
over a second. The shutdown log says `exit: final collection skipped` when it's off. Turn it on to
see finalizers run. The `exit: threads N at the start, M left` line says how long the engine waited
for its threads and how many stay for the life of the process.

`WEBKIT_BLOCK_POOL` is on unless it's `0`. Malloc carves the JS heap's 16 KiB aligned blocks out of
1 MiB slabs. Without the pool every aligned block leaves a 16 KiB hole beside it, and
`memalign(16 KiB, 16 KiB)` can fail with half the heap free. A slab with one live block stays in
use, so the worst case is 1 MiB of slack per live block; slabs whose blocks are all free go back to
malloc when an allocation fails. Only blocks taken after `Biscotti::initialize` reads the switch are
pooled. The start-up line says `memory: block pool on (WEBKIT_BLOCK_POOL=0 turns it off)` or
`memory: block pool off`. Apps that never call `Biscotti::initialize` (jsctest, vodtest, screentest,
jitgrouptest, playertest) run with the pool off.

### No heap walks

`mallinfo`, `malloc_stats` and `malloc_info` walk every chunk of malloc's heap while holding wut's
malloc lock, an uninterruptible spin lock. Core 1 has interrupts off for the whole walk, about 0.25
ms per MiB of heap, so 60 to 110 ms at 300 MiB, and every audio frame, touch read and alarm on that
core waits behind it. No app or engine source calls them. For what's in use, read
`wiiu_malloc_in_use()`, and for what malloc has taken from the system, `wiiu_malloc_arena()`, both
in `wiiucompat.h`. Each is one load, takes no lock and is safe from any thread. What's free is the
arena less what's in use.

The only walk is `wiiu_malloc_survey()`, and it does nothing unless `MEMORY_STATS_WALK=1` is in
`env.txt`. With it set the first walk logs `malloc: MEMORY_STATS_WALK=1, walking the heap with
interrupts off, which distorts audio`, and these gain what needs the walk:

- the `memory: heap` line after each `memory:` line (arena, free bytes, free chunk count, holes,
  block pool)
- Litefinu's `memory:` line, which ends `in N free chunks`
- the player trace's `heap:` line and playertest's `memory ...:` lines, which lead with `N free chunks`

Without it those lines carry the bytes only (`heap: 12.0 MB free, 300.0 MB in use, 312.0 MB in all`).
Turn it on for a diagnosis run, never for one where sound or touch matters. `check-heap-walks.py`
fails the build when a source outside the tests calls a whole-heap function, and
`make malloc-count-test` compares the counters with `mallinfo` on the Mac.

dlmalloc aborts on a free of something that isn't an allocated chunk, or of one whose neighbors'
headers are broken. Once an app is exiting (`Biscotti::shutdown` and Connect's main loop end call
`wiiu_malloc_exiting`), it logs `malloc: bad free at <chunk>, the last free() from <caller>, the app
is exiting, so it leaks this and every later free` and carries on, and every free after it leaks,
since the system takes the heap back anyway. The shutdown ends with `malloc: N bad frees or broken
heap chunks during the exit, leaked` when there were any. Before the exit it still aborts.
`malloc-count-test exit` checks a double free after the call.
### Running out

JavaScriptCore can't get past a cell allocation that fails, and `fastMalloc` crashes on a null, so
a page that runs malloc out aborts the app and leaves the console hung. The memory guard stops the
page's script first. It's on unless `WEBKIT_MEMORY_GUARD=0`, in every app with the watchdog.

| Switch | Default | What it does |
| --- | --- | --- |
| `WEBKIT_MEMORY_GUARD` | on | `0` turns the guard and the reserve off |
| `WEBKIT_MEMORY_GUARD_MIB` | 48 | how far under the end of malloc's heap the guard line sits |
| `WEBKIT_MEMORY_RESERVE_MIB` | 16 | memory malloc holds back for a request that would fail, `0` for none |

A thread checks malloc's count every 100 ms. At the line (826.5 MiB of webtest's 874.5 MiB heap),
or when a request took the reserve, it asks JavaScriptCore to end the running script, which happens
at the script's next loop or call. The engine thread then runs the hard release, takes the reserve
again and calls the app's handler from `Biscotti::setMemoryExhaustedHandler`. The log says

    memory: guard at 826.5 MiB in use (heap 874.5 MiB less 48), reserve 16 MiB, WEBKIT_MEMORY_GUARD=0 turns it off
    memory: guard stopping the script at 827.1 MiB, over the line
    memory: guard stop 1 (line at 827.1 MiB): freed 102.4 MiB in 310 ms, 724.7 MiB in use, reserve held

After a stop the line only counts again once the app is 16 MiB under it, so a page that keeps what
it has isn't stopped over and over; a request that takes the reserve still stops it. Biscotti Web
asks the console browser's question over the page, "Because of the size of this page, not all of the
page could be displayed. Try reloading the page?", with Cancel and Reload. webtest logs `webtest:
out of memory` and goes back to the menu. `JSCTEST_MEMORY_GROW=1` runs a jsctest script that keeps
memory until the guard stops it.

What still aborts: one request bigger than the reserve and everything else that's free, a page
that allocates faster than about 300 MiB/s (past the line and the reserve inside one check), and
any allocation that fails with the reserve already gone before the engine thread took it again.
