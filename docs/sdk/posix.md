# POSIX status

What a C or C++ program gets from newlib, wut and `libwiiucompat` on Cafe OS, by family. Static
link only. A call that no library defines fails at link time, which is the honest failure for it.

## How to read the table

Status:

- Works: the call does what POSIX says for the cases an app meets.
- Partial: it works with a limit, named in the notes.
- Missing: no library defines it, so the link fails.
- Cannot be supported: the OS has no way to deliver it.

Basis:

- Measured: a test in this tree or a log line proves the row. The Mac tests build the compat C
  files on the Mac with pthreads and a fake hook, so they prove the logic and not the toolchain's
  behavior. The console apps prove the behavior on hardware.
- Symbol only: the symbol links, or a library calls it in every run, and nothing in this tree
  checks what it does. Treat the notes on these rows as what the sources say.

Cemu allows things the console refuses, seek past EOF the main one. A Cemu run doesn't count as
measured for a file row.

## Files and directories

| Call | Status | Basis | Evidence and notes |
|---|---|---|---|
| `open`, `read`, `write`, `close`, `stat`, `mkdir`, `rmdir`, `unlink`, `rename`, `opendir`, `readdir` | Works | Measured | `fstest/main.cpp` times each through POSIX on the console. wut's file device under libsysbase. `rename` over an existing file goes through `deps/compat/fileops.c`, below. |
| `lseek` past EOF, `ftruncate` to grow | Works | Measured | `deps/compat/files.c` wraps the file device and fills the gap with zeros, since FSA refuses it with EINVAL. `deps/compat/test/files-test.c` runs SQLite on it in each rollback journal mode, and the posix module's rows below pass on the console. `WEBKIT_INDEXEDDB_EXTEND=0` turns it off. |
| `open` with a flag mix FSA has no mode for (`O_RDWR \| O_TRUNC`, `O_WRONLY` alone, `O_RDONLY \| O_CREAT`, `O_TRUNC \| O_APPEND`) | Works | Measured | `deps/compat/fileops.c` checks for the file and opens it again with `O_CREAT`, or makes it empty first. `O_EXCL` is checked before the open, so another thread can make the file in between. `deps/compat/test/fileops-test.c`. |
| `rename` over an existing file | Works | Measured | `fileops.c` moves the target to the first free name of `<target>~old`, `<target>~old1` up to `~old99`, renames, and removes that backup. A file already at one of those names is left alone. The target's name points at nothing between the two renames; power lost there leaves the old file at the backup name, and nothing removes it, since it can't be told from a file of the app's own at that name. With all 100 names taken, a rename over that target fails with `EEXIST`. A folder target has to be empty. `fileops-test.c`. |
| `fopen`, `fclose` and the rest of `FILE*` | Partial | Symbol only | newlib's. Every `fopen` and `fclose` in the program takes one lock, and devkitPPC's `_fclose_r` holds it across the flush and the file's close, so one slow close on the SD card stalls every `fopen` on every thread. Use descriptors for card files while other threads use the card ([storage](storage.md)). wut's `fstat` reports 512-byte blocks, so a `FILE*` reads and writes the card 512 bytes at a time. |
| `truncate` | Works | Symbol only | `files.c` opens `O_WRONLY`, calls `ftruncate` and closes. |
| `statvfs` | Works | Measured | wut answers ENOSYS on the SD card. `fileops.c` asks FSA for the free space of the path, then of its volume root, and the size from FSA's device info, through wut's own FSA client. `fileops-test.c` with a fake FSA. |
| Reads and writes from unaligned buffers | Works | Symbol only | `files.c` bounces them through an aligned buffer. |
| `fsync` | Works | Symbol only | `files.c` defers it to the SD writer on threads that asked (`wiiu_files_defer_syncs`). |
| SD writer for logs and saves | Works | Measured | `deps/compat/test/sdwrite-test.c` on the Mac. |
| `access` | Works | Measured | `deps/compat/access.c` keeps results; `deps/compat/test/access-test.c`. |
| `getcwd`, `chdir`, `realpath` | Works | Symbol only | The working directory starts at `fs:/vol/external01`. |
| `lstat`, `readlink`, `symlink`, `utimes`, `scandir`, `fnmatch` | Partial | Symbol only | Symbols exist; FAT has no links, so expect failures. |
| `readv`, `writev`, `openat`, `fstatat`, `flock`, `fdatasync`, `mkfifo`, `glob`, `nftw`, `futimes`, `pipe` | Missing | Symbol only | Not defined in `deps/compat`; no use in the tree. |
| `pread`, `pwrite` | Works | Measured | `deps/compat/posixcalls.c` seeks, reads or writes, and seeks back, under one lock shared by all of them. A plain `read` or `write` on the same descriptor from another thread in between sees the moved position. A failed seek back returns -1 with its errno. `deps/compat/test/posixcalls-test.c` on the Mac; `files.pread_pwrite` in Cemu. |
| `fchown` | Works | Symbol only | `deps/compat/posix.c` returns 0. Files on the SD card have no owner. |
| `getuid`, `geteuid`, `getgid`, `getegid` | Works | Symbol only | `posix.c` returns 0. OpenSSL and SQLite only ask. |

## Paths

| Path form | Status | Basis | Notes |
|---|---|---|---|
| `/vol/external01/...` | Works | Measured | The SD card. Use it for anything a library tests for a leading `/`. `fstest` and every app's `sd:/wiiu/<app>/` use it. |
| `fs:/vol/external01/...` | Works | Symbol only | What wut's `fopen` default resolves to. |
| `/vol/storage_mlc01/...` | Partial | Symbol only | Reads only on the system's paths; `clockdst` lists `/vol/storage_mlc01/sys/config`. |
| Biscotti storage | Works | Symbol only | An app keeps its files in `/vol/external01/wiiu/<app>/`. See [developing](developing.md#sd-layout). No mapping layer sits between a POSIX path and it. |
| Writes outside `/vol/external01/wiiu` | Avoid | n/a | Nothing enforces it; keep to the app folder. |

## Sockets and name lookup

| Call | Status | Basis | Notes |
|---|---|---|---|
| `socket`, `bind`, `listen`, `accept`, `connect`, `send*`, `recv*`, `shutdown`, `getsockopt`, `setsockopt` | Partial | Symbol only | wut's socket library. About 32 sockets per process. The default receive buffer is 8 KB. curl, the engine and the Connect code run on them. |
| `fcntl(F_SETFL, O_NONBLOCK)` on a socket | Works | Symbol only | curl keeps it (`HAVE_FCNTL_O_NONBLOCK` in `deps/build.sh`). |
| `fcntl(F_GETFD)`, `fcntl(F_SETFD)` on any descriptor | Works | Measured | `deps/compat/posixcalls.c` keeps `FD_CLOEXEC` per descriptor (the first 1024) and reads it back. Nothing execs, so it does nothing else. `posixcalls-test.c`. |
| `poll`, `select` | Partial | Symbol only | Both reject a handle of 32 or more with EINVAL, from wut's source. Keep the sockets few and the handles low. |
| `getaddrinfo`, `getnameinfo` | Partial | Symbol only | IPv4. curl is built `--disable-ipv6 --disable-threaded-resolver`. |
| `socketpair`, `sendmsg`, `recvmsg`, `accept4`, `pselect`, `ppoll`, `getifaddrs`, `if_nametoindex` | Missing | Symbol only | Not defined by wut or `deps/compat`. |
| `epoll`, `eventfd`, `inotify`, `kqueue` | Missing | Symbol only | No use in the tree. |
| Unix domain sockets | Cannot be supported | Symbol only | curl is built `--disable-unix-sockets`. |

## Threads

| Call | Status | Basis | Notes |
|---|---|---|---|
| `pthread_create`, `join`, `detach`, mutexes, condition variables, `pthread_once` | Works | Symbol only | devkitPro's pthread over wut's thread, lock and condition calls. WTF, OpenSSL and the media layer use them every run. |
| Thread keys | Works | Symbol only | `deps/compat/threadkeys.c`: 128 keys, 4 rounds of destructors, coreinit slot 13. Without it every key fails with ENOSYS. Don't use slot 13 for anything else. |
| Stack size attribute | Works | Symbol only | |
| Core and priority | Partial | Measured | Only through `OSCreateThread` and the table in `deps/compat/threads.c`, `wiiu_thread_place`; `deps/compat/test/threads-test.c`. A thread can't move once it runs. |
| `pthread_setaffinity_np`, `pthread_setname_np`, `pthread_setschedparam`, `pthread_spin_lock`, `pthread_kill`, `pthread_sigmask` | Missing | Symbol only | |
| `pthread_mutex_timedlock` | Works | Measured | `posixcalls.c` polls `pthread_mutex_trylock` every millisecond, so it wakes up to 1 ms after the mutex frees. `posixcalls-test.c` on the Mac. |
| `pthread_rwlock_*`, `pthread_barrier_*`, `sem_*`, `sem_timedwait` | Works | Symbol only | Symbols link; no user in the tree. |
| `pthread_cancel` | Partial | Symbol only | Cafe OS suspend waits for the target to test for cancel. Don't use it. |
| 8-byte atomics across cores | Works | Symbol only | `deps/compat/atomic.c` passes them to coreinit's 64-bit atomics and drops the memory order, so the order is whatever coreinit gives. `atomictest`'s wide rounds (add, compare-and-swap and release/acquire publication on three cores) check it; no console result yet. `check-stwcx.py` gates the link. |

## Time

| Call | Status | Basis | Notes |
|---|---|---|---|
| `time`, `gettimeofday`, `clock_gettime` with `CLOCK_REALTIME` | Works | Measured | `deps/compat/clock.c` makes UTC from the console's local clock and its zone. `deps/compat/test/clock-test.c`; `clocktest` and `clockdst` on the console. |
| `clock_gettime` with `CLOCK_MONOTONIC` | Works | Measured | Same files. |
| `clock_gettime` with any other clock | Works as an error | Measured | `clock.c` returns -1 with errno EINVAL. `clock-test.c`. |
| `localtime`, `TZ` | Works | Measured | Daylight saving from act's zone id and `clockzones.c`. |
| `nanosleep`, `usleep`, `sleep` | Works, `rem` may be NULL | Symbol only | Accuracy of short sleeps isn't measured. `entropytest` times a 100 us `OSSleepTicks`, not these. |
| `clock_nanosleep` | Works | Measured | `posixcalls.c` for `CLOCK_REALTIME` and `CLOCK_MONOTONIC`, relative and `TIMER_ABSTIME`, through `nanosleep` with a real remainder. Returns the error number. `posixcalls-test.c` on the Mac. |
| `timer_create`, `setitimer`, `alarm` | Missing | Symbol only | |

## Memory

| Call | Status | Basis | Notes |
|---|---|---|---|
| `malloc`, `free`, `realloc`, `calloc` | Works | Measured | dlmalloc in `deps/compat/malloc.c`; `deps/compat/test/malloc-count-test.c`. |
| `posix_memalign`, `memalign`, `aligned_alloc` | Works | Symbol only | `deps/compat/posix.c` and dlmalloc. |
| Anonymous `mmap`, `munmap`, `mprotect`, `madvise` | Missing | Symbol only | Deliberately. dlmalloc is built with `HAVE_MMAP 0` and `HAVE_MORECORE 1` (`malloc.c:47`), and SQLite with `SQLITE_MAX_MMAP_SIZE=0`. A second allocator path would compete with the heap's blocks. |
| File-backed `mmap` | Cannot be supported | Symbol only | The file device has no mapping, and there is no virtual memory to map into. |
| `sysconf` | Partial | Measured | `posixcalls.c` answers `_SC_PAGESIZE` (4096), `_SC_NPROCESSORS_CONF` and `_SC_NPROCESSORS_ONLN` (3) and `_SC_CLK_TCK` (100). Any other name fails with EINVAL. |
| `getpagesize`, `getrlimit`, `getrusage`, `uname` | Missing | Symbol only | Only dlmalloc has a private page size (4096). |

## Close-on-exec, signals, processes

| Call | Status | Basis | Notes |
|---|---|---|---|
| `fcntl(F_SETFD, FD_CLOEXEC)` on a file | Works | Measured | Same as on a socket: kept and read back, and nothing can exec. |
| `signal`, `raise` | Partial | Symbol only | newlib stubs. Nothing delivers a signal. |
| `sigaction`, `sigsetjmp`, `kill` | Missing | Symbol only | |
| `fork`, `exec*`, `system`, `popen`, `waitpid` | Cannot be supported | Symbol only | Stubs or absent. One app per console. |
| `dlopen`, `dlsym` | Cannot be supported | Symbol only | Static link only. |

## Entropy and environment

| Call | Status | Basis | Notes |
|---|---|---|---|
| `getentropy` | Works | Measured | `deps/compat/entropy.c` times scattered memory writes against the time base and fails with EIO when its running checks trip. `entropytest` samples it on every core; `deps/compat/test/entropy-test.c` on the Mac. Link with `-Wl,--require-defined=getentropy` when OpenSSL is in the app. |
| `arc4random` | Works | Symbol only | Rides on `getentropy`. |
| `getrandom`, `/dev/urandom` | Missing | Symbol only | |
| `getenv`, `setenv` | Works | Symbol only | `env.txt` in the app's folder fills the environment at start (`deps/compat/env.c`); see [env-switches](env-switches.md). |
| `initstate`, `setstate` | Works | Symbol only | `posix.c`; one shared state. |

## The rule for unsupported calls

A call the platform can't do fails with an errno that says so (EINVAL, ENOSYS or EIO) when a
symbol exists, and fails at link when it doesn't. A stub returns success only where the call has no
meaning here: `fchown` and the uid calls. A new compat call follows the same rule and gets a
Mac test.

## What a port should avoid

- Configure the gap out rather than shimming it: no `fcntl` close-on-exec, no threaded resolver,
  no IPv6, no `socketpair`, no WAL or mmap in SQLite.
- Keep the sockets under 32 and the handles passed to `select` and `poll` under 32.
- Use `/vol/external01/...` paths for any library that checks the first character.
- Don't seek past EOF in code that must also run unmodified on hardware without `libwiiucompat`.
- Don't use `FILE*` for SD card files on threads that run while others use the card. `open`,
  `read`, `write` and `close` skip stdio's shared lock.
- Don't rely on signals, `fork`, `exec`, `dlopen` or file-backed `mmap`.
- Don't take thread-key slot 13 from `threadkeys.c`.
- Don't claim a row works from a Cemu run.

## Probe results

`posixprobe` (see [tests-core](../tests-core.md#posixprobe)) runs one check per row of this page. A pass is
what POSIX says. These are the first runs: the Mac against its own libc, and Cemu 2.6 (arm64
nightly) with two socket rows left out because they end the emulator, and the console from the Test
Client's posix module (5.5.6U, Aroma, 2026-10-05). The console expects `posixprobe/expected/console.txt`.

| Row | Mac | Cemu | Console |
|---|---|---|---|
| `files.open_write_read` | pass | pass | pass |
| `files.stat` | pass | pass | pass |
| `files.mkdir_readdir` | pass | pass | pass |
| `files.open_trunc_rdwr` | pass | fail | fail, libwiiucompat takes it now |
| `files.seek_past_eof` | pass | pass | pass |
| `files.ftruncate_grow` | pass | pass | pass |
| `files.rename_over` | pass | pass | fail, libwiiucompat takes it now |
| `files.fsync` | pass | pass | pass |
| `files.unaligned_buffer` | pass | pass | pass |
| `files.statvfs` | pass | fail | fail, libwiiucompat takes it now |
| `files.unlink` | pass | pass | fail, libwiiucompat takes it now |
| `threads.create_join` | pass | pass | pass |
| `threads.stack_attr` | pass | pass | pass |
| `threads.keys` | pass | pass | pass |
| `threads.mutex` | pass | pass | pass |
| `threads.cond_timedwait` | pass | pass | pass |
| `threads.cond_signal` | pass | pass | pass |
| `threads.once` | pass | pass | pass |
| `time.realtime` | pass | pass | pass |
| `time.monotonic` | pass | pass | pass |
| `time.unknown_clock` | pass | fail | fail, libwiiucompat takes it now |
| `time.localtime` | pass | pass | pass |
| `time.nanosleep_1ms` | pass | pass | pass |
| `time.nanosleep_100us` | pass | pass | pass |
| `time.nanosleep_null_rem` | pass | pass | pass |
| `sockets.tcp_loopback` | pass | skip | pass |
| `sockets.udp_loopback` | pass | pass | pass |
| `sockets.select_low` | pass | pass | pass |
| `sockets.poll_low` | pass | pass | pass |
| `sockets.count` | pass | skip | fail, libwiiucompat takes it now |
| `sockets.select_high` | pass | skip | skip |
| `sockets.poll_many` | pass | skip | pass |
| `sockets.getaddrinfo_literal` | pass | pass | pass |
| `fcntl.socket_nonblock` | pass | pass | pass |
| `fcntl.socket_cloexec` | pass | fail | fail, libwiiucompat takes it now |
| `entropy.getentropy` | pass | pass | pass |

What Cemu showed that the tables above don't say:

- `nanosleep(&request, NULL)` crashed. wut's `nanosleep` stores through its second argument without
  checking it. `posixcalls.c` replaces it and takes a null `rem`; the `time.nanosleep_null_rem` row
  covers it. I haven't run that row on the console or Cemu yet.
- `clock_gettime` with an unknown clock id returned 22 with errno unset. `clock.c` returns -1 with
  EINVAL now.
- `open(path, O_TRUNC | O_RDWR)` without `O_CREAT` on an existing file failed with EINVAL.
  `fileops.c` opens it now.
- Seek past EOF and `ftruncate` to grow pass, so `files.c` is linked and fills the gap. The console
  passes both too.
- `statvfs` returned a block size of 0. `fileops.c` answers it from FSA now.
- `fcntl(F_SETFD, FD_CLOEXEC)` on a socket failed with errno 95. `posixcalls.c` takes it now.
- `arc4random` doesn't link, though its row above says it works. `kill` links (a newlib stub), and `posix_memalign` does.
- Loopback TCP (`connect` to a listener on 127.0.0.1) and opening 70 UDP sockets each end Cemu.
  The console has to show them.

Calls that link here (`link.` rows, the program names the call and links against wut and
libwiiucompat): `pthread_mutex_timedlock`, `pread`, `pwrite`, `sysconf`, `clock_nanosleep`, `pthread_rwlock_rdlock`, `pthread_barrier_wait`, `sem_timedwait`, `kill`, `posix_memalign`. These don't link: `readv`, `writev`, `openat`, `fstatat`, `flock`, `fdatasync`, `mkfifo`, `glob`, `nftw`, `futimes`, `pipe`, `getpagesize`, `getrlimit`, `getrusage`, `uname`, `pthread_setaffinity_np`, `pthread_setname_np`, `pthread_setschedparam`, `pthread_spin_lock`, `pthread_kill`, `pthread_sigmask`, `socketpair`, `sendmsg`, `recvmsg`, `accept4`, `pselect`, `ppoll`, `getifaddrs`, `if_nametoindex`, `timer_create`, `setitimer`, `alarm`, `sigaction`, `getrandom`, `epoll_create`, `eventfd`, `arc4random`, `mmap`.

## Not yet measured

On the console: the rows libwiiucompat takes now (the truncating open, rename over an existing file,
`statvfs`, the unknown clock id, `F_SETFD`), and `select` at a handle of 32 or more, which the
socket cap keeps out of reach. `sockets.count` passes on a clean EMFILE: the console caps a process
at 32 sockets, the app's own included.
