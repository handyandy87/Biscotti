# Storage

Where an app's files go on the console, who owns each one, and how an app asks for the paths and
the free space on the card.

## The paths

`Biscotti::storagePaths(app)` in `port/Source/WebKitLegacy/wiiu/StoragePaths.h` returns the paths for an
app name, or nothing when the name isn't one plain folder (1 to 64 characters of letters, digits,
`-`, `_` and `.`, not starting with a dot). It only builds strings. It makes no folder and opens no
file, and it changes nothing an existing app does. The two roots can be passed in, so a Mac test
points them at a scratch folder.

| Field | Path | Notes |
|---|---|---|
| `appDirectory` | `/vol/external01/wiiu/<app>` | `sd:/wiiu/<app>/` |
| `dataDirectory` | `<app>/data` | What `Biscotti::initialize` takes as its data directory. Unless `WEBKIT_ACCOUNT_PROFILES=0`, the cookies, web storage and caches go in `<app>/data/accounts/<persistent id>`, one for each Wii U account. |
| `cacheDirectory` | `<app>/data/Cache` | Where the caches go with `WEBKIT_ACCOUNT_PROFILES=0`. With profiles on, the engine uses `<profile>/Cache`. |
| `logFile`, `logPreviousFile` | `<app>/log.txt`, `<app>/log.prev.txt` | The shared log. |
| `envFile` | `<app>/env.txt` | Read after the content one, and its lines win. |
| `packedDirectory` | `<app>/packed` | Loose assets an app may read from the card. |
| `contentDirectory` | `/vol/content` | What the `.wuhb` carries. Read only. |
| `contentEnvFile` | `/vol/content/env.txt` | Read first. |
| `resourceDirectory` | `/vol/content/resources` | What `Biscotti::initialize` takes as its resource directory. |

## Free space

`Biscotti::freeSpace(path)` is the free bytes on the volume `path` is on. It asks `statvfs` for the
folder and then for each parent down to the volume root, and the first answer above 0 wins, or
the root's 0 for a full card. A
second query can be passed as the fallback for each candidate, which is where the console's FSA
count goes, since `statvfs` answers 0 for some folders. Nothing comes back when no one answers.
`WebPage.cpp` keeps its own copy of that walk for `navigator.storage`. It uses the same
`VolumeSpace.h`.

`Biscotti::describe(paths, free)` is the one log line an app can write at start:
`storage: <app> at <app folder>, data <data folder>, <N MiB free>`, or `free space unknown`. The
free space comes from statvfs, which is FSA's count on the console and can take seconds on a big
card, so call it from the SD card writer (`wiiu_writer_call_as`), the way LitefinU does.

## Files an app writes

The SD writer thread on core 2 does the writes nobody waits for. A save goes to `<file>.new`
first and replaces the file once it's whole. If the canonical file is missing, that replacement
can be the only surviving copy and must remain available to recovery.

TwitchU writes each picture straight to its 8.3 file in `pictures/`, with no replacement: the
file carries its key and length, and one that doesn't match reads as missing and is fetched
again. The older `emotes/` folder is removed on the SD writer, a turn of up to 250 ms at a time.
With `WIIU_SD_WRITER=0` it's never removed. In the app folder,
startup recovers `emote-recent.txt.part` first. Its reader also accepts that replacement when
the canonical file cannot be opened. ConnectU runs `FileStorage::recover` for `credentials.bin`,
`settings.txt`, `device-id.txt` and `devices.txt`; it promotes a lone `.new` by presence, without
checking contents. Both apps also recover `wiimote-calibration.txt.new` and `compat.log.new`.
Calibration's reader accepts a lone `.new`; the SD writer promotes `compat.log.new` before its
next save. Startup promotes these lone regular-file replacements before cleanup, leaving them
in place if promotion fails. Cleanup only deletes replacements with a canonical file present.
Replacement-only bytes, even garbage, are retained for the owner to validate; cleanup has no
independent completeness check. The emote folder takes one listing; named replacements need
none. Other files and directories stay. One startup line counts removals, at warning when
nonzero so repeated interrupted writes appear in tester logs, otherwise at info.

`<profile>` is `<app>/data/accounts/<persistent id>`, the id as eight hex digits. It's `<app>/data`
with `WEBKIT_ACCOUNT_PROFILES=0`, or when the account isn't known or its folder can't be made.

| File | Owner | What it is |
|---|---|---|
| `<app>/env.txt` | the user | Environment switches. The app only reads it. |
| `<app>/log.txt`, `log.prev.txt` | `libwiiucompat` log | The current log and the one before it. The app gets a new `log.txt` each start. TwitchU and ConnectU cap ordinary lines at 1024 KiB per run (`LOG_MAX_KB`); crash and abort traces can append past it. See [logging](logging.md). |
| `<app>/health.tmp` | `libwiiucompat` | A probe file written, read back and removed at start. It exists only during that check. |
| `<profile>/cookie.jar.db` | engine | The cookie jar, saved through the SD writer. |
| `<profile>/hsts.txt` | engine | The HSTS cache. |
| `<profile>/trust-roots.crt` | engine | Roots added at run time. |
| `<app>/data/fonts/` | engine | Stand-ins for the system fonts' files. |
| `<profile>/LocalStorage/`, `WebStorage/` | engine | localStorage paths; the storage namespace uses `WebStorage`, one SQLite database per origin. Both are excluded from the launch budget. |
| `<profile>/Cache/` | engine | The disk cache, cache storage, application cache and IndexedDB. |
| `<profile>/storage-totals.txt` | engine | Totals from a clean exit, invalidated before stores open. An interrupted run forces a fresh scan. |
| `<profile>/Cache-trash/`, `Storage-trash/` | engine | Dead cache files and retired origin data, purged before stores open. |
| `<app>/packed/` | the user | Loose assets for apps that read them, such as the assets test. |
| `<app>/results.txt`, `shots/`, `watchdog.txt` | the test app | Written by the test apps that document them. |
| `<app>/start.txt`, `jsc.txt`, `hosts.txt` | the user | Read by webtest only. |
| `<app>/profile.txt`, `profile.bin` | the user, the profiler | The file turns the profiler on and the app writes the samples beside it ([profiling](profiling.md)). |

Everything under `data/` belongs to the engine. An app doesn't write there by hand, and deleting
the folder resets cookies, web storage and caches.

## Folder layout on the card

The SD card is FAT. Making a file or renaming one looks through the whole folder, and a long name
takes a slot for every 13 characters plus one for its short alias, so a folder of long names gets
slow fast. On my card, [`fstest`](../tests-core.md) on the console, median of up to five tries:

| Folder | Make, write, sync and close a file | Rename |
|---|---|---|
| 400 files, 8.3 names, flat | 15 ms | 10 ms |
| 400 files, 40-character names, flat | 235 ms | 299 ms |
| 800 files, 40-character names, flat (one try) | 452 ms | 587 ms |
| 800 files, 40-character names, 16 subfolders | 22 ms | 9 ms |

So, for files an app writes often:

- Keep the folders it writes into small, or spread the files over subfolders. A remove leaves its
  slots behind, so a folder that once held a lot stays slow until it's removed whole.
- Use 8.3 names: up to eight characters, a dot and up to three, in upper case. A name in lower
  case can still take a long-name slot.
- Skip the temp file and rename for small files written at a high rate, when the reader can tell
  a torn file: put the file's key and length at its front and treat one that doesn't match as
  missing. A rename costs a second folder lookup.
- Don't rely on the order a folder lists in. FAT gives back the slot order, which changes as files
  come and go.

TwitchU's `pictures/` folder does all of this: one `<8 hex>.PIC` file per picture
(`wiiu/TwitchU/src/EmoteFiles.h`), written in place with the key and length in front, and a fetch
again for one that doesn't match.

## Card I/O off stdio

newlib's `fopen` and `fclose` share one lock for the whole program, and `fclose` holds it across
the flush and the card's close. One slow close stalls every `fopen` on every thread, the engine's
included. So while a page plays media, or whenever other threads use the card, an app reads and
writes card files with `open`, `read`, `write` and `close`, from its own threads and its workers,
never through `FILE*` or the C++ streams over it. Descriptors skip that lock.

`present/CardFile.h`, namespace `Present`, has the calls. Each one opens, does its work and
closes, so no descriptor outlives the call:

- `readFile(path, out, most)` reads the whole file into a `std::string` or a byte vector, sized by
  `fstat`. It's false with `out` empty for a file that won't open (`ENOENT` when it isn't there),
  a folder (`EISDIR`), a file past `most` bytes (`EFBIG`, nothing read) and a short read (`EIO`).
- `readFileUpTo(path, buffer, most)` reads at most `most` bytes, one read per 64 KiB, and gives the
  count or -1.
- `writeFile(path, data, size)` writes in place. It's for a file its reader checks or fetches
  again, like TwitchU's pictures. A failed write removes the file.
- `writeFileAtomic(path, bytes, options)` writes `<path>.part` and renames it over the file.
  `AtomicOptions { ".new", true }` uses the `.new` name that startup recovery knows and syncs the
  bytes to the card before the rename, through `wiiu_files_fsync_here` when the app links the
  engine. With `WIIU_DEFER_SYNCS` on, a plain `fsync` on the engine thread returns at once and the
  close right after it drops the sync, so the bytes would never get one. With `sync` off nothing
  syncs them.
- `atomicReadPath(path, options)` is the file to read after a save that didn't finish.

A file that has to survive a power cut uses `writeFileAtomic` with a `.new` suffix and `sync` on,
reads through `atomicReadPath` with the same options, and lists `<name>.new` for
`Biscotti::recoverAndPurgeReplacementFiles` at start. Anything else on the same path goes through
these calls too, not `FILE*`. It's marked Internal while TwitchU is the one app that includes it.

Most of the engine's own card I/O is descriptor based. The SD writer thread and `Biscotti::Log`
write through descriptors, and ICU reads its data whole once at start, then opens no file. In
`present/`, the asset reads, `Audio::loadWav`, `Font::fromFile`, the pointer calibration and the
profiler's `profile.txt` and `profile.bin` use `CardFile.h`. So do the PNG loads, through
`present/PngFile.h`, which reads the file whole and decodes it from memory where cairo's own file
loader opens a `FILE*`: `Image::fromFile`, which an app can call while a video plays, the idle
screen's picture and card logo, and the boot pictures. These still go through `FILE*`:

- At start or exit: `env.txt`, ICU's data and the font stand-ins, the cookie jar, the account
  claim, the storage totals and the HSTS cache.
- While a page runs: a local media file, opened when it starts playing and read until it's
  closed (`media/BiscottiMedia.cpp`), and each font file the first time a page uses it (FreeType's
  `ftsystem.c`). Both can land during playback.

## Profile storage budget

Every engine app, including TwitchU, ConnectU, LitefinU and RedditU, gets a 64 MiB launch budget for
`<profile>/Cache/IndexedDB`, `Cache/Application` and `Cache/CacheStorage` combined. The profile is
`data/accounts/<persistent id>`, or `data` with account profiles off. No app opts out.
`STORAGE_BUDGET_MB` accepts whole decimal MiB from 0 to 2047; 0 disables eviction and runtime quotas.
An invalid value logs a warning and keeps 64. The HTTP cache keeps its separate 32 MiB and 150-entry limits.
localStorage stays at 64 MiB per origin. `WebStorage` holds localStorage here, rather than a separate
unbounded database store, so neither it nor `LocalStorage` is swept.

The engine runs the sweep before opening StorageTracker or loading the HTTP cache index. When the
three stores together exceed the budget, it retires whole origin groups oldest modified first until
they fit. An IndexedDB origin includes all databases and sidecars under its directory, with the same
origin in the direct, `v0` and `v1` layouts grouped together. Nested partitions stay with their parent
origin. AppCache uses a shared database, so its entire directory is one group. Each CacheStorage
hash directory holds one complete client origin and is one group; the shared `salt` file stays.
Unknown shared files in a CacheStorage root, or files directly in an IndexedDB root, keep that
store together as one group. These groups can discard more than one origin, but never remove part
of a database. The most recent modification in
a group determines its age; ties use path order. Each directory is renamed into `Storage-trash`
before any of its files are removed. A failed deletion leaves retired data for the next launch.

`Cache-trash` and `Storage-trash` are purged at every launch, even with a zero budget. HTTP caches
with an unreadable or missing index are swept in place by the cache writer, which only removes
HTTP files and buckets. It never moves the web stores into cache trash, and creates no new
`Cache-trash` data. Removal failures log a warning and can leave bytes above the budget.

Clean exits save the full profile size and the three stores' combined size in `storage-totals.txt`.
The next launch reads those small files and counts the account directories. It skips a deep walk of
an active profile whose saved total fits. Missing, corrupt or oversized totals require one metadata
walk, reused for eviction. The engine removes the active totals before opening stores, so a crash
forces a scan next time. Inactive profile totals are saved after their first scan. A cold scan uses
wut's directory metadata from FSAReadDir without a separate FSA stat per file; deletion uses the
paths already collected. The file wrapper rejects totals that overlap a profile mutation and removes
saved totals before a later write, truncate, rename or unlink. Tracking more than 256 writable
profile handles disables saved totals for that run. An exit with pending localStorage final syncs
saves no totals. After editing a profile's files outside the app, remove its `storage-totals.txt`
so the next launch counts them again. Sizes are file lengths, excluding the totals files and
filesystem allocation overhead.

## Runtime quotas

The two active stores split the configured budget equally. At the 64 MiB default:

| Store | Runtime limit | Engine hook |
|---|---|---|
| IndexedDB | 32 MiB shared by all origins in the profile, plus a 32 MiB cap per top origin including nested client partitions | `IDBServer::SpaceRequester`, supplied by the port's `Storage/InProcessIDBServer.cpp` |
| AppCache | 32 MiB global and a 32 MiB default for new origin records | `ApplicationCacheStorage::setMaximumSize` and `setDefaultOriginQuota` |
| CacheStorage | Compiled out | `HAS_CACHE_STORAGE=0`; page calls use a rejecting provider and `setCacheAPIEnabled(false)` |

IndexedDB opens, reads and deletions always pass quota admission, including an existing database
above its 32 MiB runtime share that survived the 64 MiB launch budget. The pinned
`UniqueIDBDatabase::performCurrentOpenOperation` charges 4 bytes when opening a backing store;
the Wii U overlay changes that call to zero. Its reads, deletions, commits and aborts already
request zero. Positive growth calls cover object-store creation and rename, index creation and
rename, `putOrAdd`, and generated index backfill entries. They carry the transaction identity.
`IDBServer::requestSpace` calls the requester and its completion synchronously, so the transaction
scope covers both admission and the backing-store operation. A 4-byte growth request is still
checked; its size does not identify an open.

`didGenerateIndexKeyForRecord` reserves each generated index entry before calling
`updateIndexRecordsWithIndexKey`. Its checked estimate includes the primary key, each valid
secondary key and the row's integer columns; every multiEntry row repeats the primary key.
Null and invalid keys write no rows. Denial reverts the index and reports `QuotaExceededError`
through `didCreateIndexAsyncForTransaction`; the pinned client's `didCreateIndexOnServer` then
aborts the upgrade transaction. Rollback removes the partial indexes and releases their reservations.

Before admitting a put, the Wii U overlay measures every `IDBValue::blobFilePaths` payload with
`FileSystem::fileSize`. Checked 64-bit addition includes those bytes along with serialized data,
key and index estimates, URL strings and path strings. An unknown size, mismatched URL/path count
or overflowing sum rejects the put with `QuotaExceededError`. Quota rejection deletes its temporary
blob copies. Each reference reserves its full payload, even if the backing store can reuse an
existing blob URL; the next size check reconciles that conservative estimate. Each put stats only
its referenced blobs, without walking the origin again.

The pinned client first calls `SerializedScriptValue::writeBlobsToDiskForIndexedDB`.
`BlobRegistryImpl::writeBlobsToTemporaryFilesForIndexedDB` writes the payloads to temporary files
before `IDBServer::putOrAdd` forwards their paths. `SQLiteIDBBackingStore::addRecord` records
`BlobRecords` and `BlobFiles`, then queues the temporary paths on the transaction. After SQLite
commits, `SQLiteIDBTransaction::moveBlobFilesIfNecessary` links or copies each file to `N.blob`
beside `IndexedDB.sqlite3` under `Cache/IndexedDB/v1/<origin>/<database hash>`, then removes the
temporary copy. These persistent payloads are included in both origin measurement and the launch
sweep. Deleting the last record reference queues the unused blob for deletion at commit; an abort
removes queued temporary copies. The quota admission happens after temporary staging, so it does
not prevent temporary disk usage before the put reaches the server.

The profile has one shared IndexedDB account across its persistent servers. A cold launch seeds it
from the sweep's retained IndexedDB files without another directory walk. Saved totals hold only
the combined store size, so that size seeds a conservative upper bound until the first growth
request measures all IndexedDB origins together. An unreadable measurement denies growth. Later
growth requests remeasure all origins at most once every five seconds for the entire profile,
including blobs, journals and nested partitions across the direct, `v0` and `v1` layouts. Unknown
files at the IndexedDB root also use profile space. The engine's `IDBServer::diskUsage` only counts
SQLite databases. Measured bytes, completed operation estimates and in-flight transaction
reservations are separate for both the profile and each origin. Admission must fit both accounts;
a new origin receives no new profile allocation.
The overlay notifies the quota after the backing store commits or aborts, before blocked
transactions resume. A successful rollback releases its reservations immediately; commits and
unsuccessful rollbacks keep estimates until the next measurement. Measurement replaces completed
estimates and retains every in-flight reservation, including those whose pages may already be
on disk. This conservatively counts spilled pages twice until that transaction finishes and the
next measurement runs.

Overwrites, handled write failures and deletion recover unused estimates on the next growth request
at least five seconds after the previous measurement, without a size walk per operation. Fast
turnover can temporarily exhaust the estimates until that check. Record deletion need not shrink
SQLite's allocated file; capacity tracks file lengths, rather than logical record sizes. Removing a
whole database restores its physical capacity at the next check. Missing origin directories count
as zero; unreadable origins cannot grow and failed measurements are retried on the same cadence.
Ephemeral servers stay in memory and bypass the disk quota.

AppCache applies its global limit to SQLite page allocation and flat-file resources. Its two quota
callbacks do not grant increases. Existing origin records keep their stored quota, while the global
limit applies to all origins. Setting the limit does not shrink files already on disk, and rollback
journals can add temporary bytes. A zero storage budget uses `ApplicationCacheStorage::noQuota()`
semantics, the maximum signed 64-bit value, rather than a zero-byte AppCache limit.

The excluded MorphOS CacheStorage implementation has `Engine::requestSpace`, but it grants all
requests on MorphOS and otherwise delegates to a network process's storage manager. The Wii U
target builds neither that engine nor that manager, so there is no active CacheStorage quota hook
to wire. Retained CacheStorage origin directories are covered by the launch sweep. The optional
`biscottiCaches` shim uses IndexedDB and receives its quota.

AppCache has a separate engine limit and cannot share IndexedDB reservations, so retained files
already above its limit and temporary SQLite journals can still exceed the combined budget during a run.
CacheStorage is compiled out and has no active runtime quota; retained files are bounded only by
the combined launch sweep and do not reduce IndexedDB's runtime allocation.

IndexedDB's operation estimates omit some SQLite allocation overhead, and quota-free opens can
create database metadata, so its runtime allocation is not an exact physical byte cap. The next
launch counts all store files and applies the combined budget.

At info level the engine logs `storage: N profile folders, B bytes combined` once per start. It
counts account directories and their full contents, including cookies, localStorage and HTTP
cache files; it never deletes a profile folder. With warning as the app's log level, this inventory
line is filtered out. A sweep that removes data logs one warning summary with the group and file
counts, before and after store bytes, and the budget. A sweep that removes nothing has no summary.

The separate Mac tests cover the layout, the refused names, the free space walk against
a fake volume and `statvfs` against a scratch folder. The budget test covers eviction,
whole origins, trash, profiles, zero and invalid budgets, saved totals and symlinks. `make files-test`
checks the directory metadata reader and totals guards against a native device stand-in.
The quota test covers the runtime split, blob and journal sizes, concurrent reservations,
SQLite overwrite and rollback loops, handled write failures, deletion recovery, a retained 40 MiB
database opening and reading, a shared three-origin allowance, launch seeding, unreadable data,
overflow and unlimited mode. Backfill tests populate multiEntry rows from large existing keys,
deny an over-budget entry and roll back the upgrade without losing records.
Blob tests use temporary inputs, SQLite blob-reference tables and origin-local `N.blob` files to
check rejection before persistence, small-payload admission, measured bytes and deletion recovery.
`python3 check-storage-patch.py <pinned source>` copies only patch-touched files from the pinned Git
objects into `build/`, overlays matching port files, dry-runs and applies the complete patch with
`patch -p1`, and compiles and runs the changed cache startup branch with native stand-ins.
