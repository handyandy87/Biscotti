/*
 * What libwiiucompat offers an app beyond the standard calls it fills in.
 *
 * Provisional.
 */

#pragma once

#include <stdarg.h>
#include <stddef.h>
#include <stdint.h>

#ifdef __cplusplus
extern "C" {
#endif

enum {
    WIIU_MALLOC,
    WIIU_FREE,
    WIIU_REALLOC,
    WIIU_CALLOC,
    WIIU_MEMALIGN,
    WIIU_MALLOC_KINDS
};

// Every call timed since the window before, indexed by the kinds above.
struct wiiu_malloc_window {
    // How long the window was. 0 for the first one.
    uint32_t window_ms;
    uint32_t calls;
    // The slowest call of each kind, and the bytes it asked for; free asks for none.
    uint32_t worst_us[WIIU_MALLOC_KINDS];
    uint32_t worst_bytes[WIIU_MALLOC_KINDS];
    uint32_t over_1ms[WIIU_MALLOC_KINDS];
};

// Fills window in and starts the next one. Only there when the app links with
// -Wl,--wrap=malloc,--wrap=free,--wrap=realloc,--wrap=calloc,--wrap=memalign, which is what
// pulls the timing in, so a caller that can do without it declares it weak.
void wiiu_malloc_window(struct wiiu_malloc_window* window);

// The app is exiting: from here on a bad free or a broken heap logs a "malloc:" line and leaks instead
// of aborting, and every free after the first one leaks. Before it, both abort. From any thread.
void wiiu_malloc_exiting(void);
// Bad frees and broken heaps seen, which only an exiting app lives through. One load.
size_t wiiu_malloc_heap_errors(void);

// Bytes in malloc's allocated chunks, headers included, kept as they change, so reading it costs one
// load and takes no lock. From any thread.
size_t wiiu_malloc_in_use(void);
// Bytes malloc has taken from the system (the sbrk block's used part), kept by dlmalloc as it grows and
// shrinks, so reading it costs one load and takes no lock. What's free is this less what's in use.
size_t wiiu_malloc_arena(void);
// Where malloc's heap starts, the block wut's sbrk takes from MEM2, or NULL before the first
// allocation.
void* wiiu_malloc_heap_start(void);

// Switches the 16 KiB block pool: with it on, memalign(16 KiB, 16 KiB) takes blocks from 1 MiB slabs,
// so back to back blocks don't leave a 16 KiB hole each. Off until called. Blocks taken before it's on
// stay as they are, and free() sends them to dlmalloc. Switching it off leaves pooled blocks in the pool.
void wiiu_malloc_block_pool(int on);
// Gives every pool slab with all its blocks free back to dlmalloc, as a failed malloc does, and
// returns the bytes that took off wiiu_malloc_in_use. Free slabs stay counted in use until then.
size_t wiiu_malloc_pool_trim(void);

// The reserve: bytes malloc holds back and gives to the heap when a request fails with nothing else
// to free, before that request runs once more. Takes bytes as the reserve when none is held, or lets
// the held one go with 0. 1 if a reserve is held after. Not counted in wiiu_malloc_in_use.
int wiiu_malloc_reserve(size_t bytes);
// How many times a failed request took the reserve. One load, from any thread.
size_t wiiu_malloc_reserve_releases(void);

// What the heap holds, counted by walking it under malloc's lock with interrupts off on the calling
// core for tens of milliseconds, which distorts audio. It only walks when MEMORY_STATS_WALK=1 is set,
// logs a line the first time it does, and returns 0 with a zeroed survey when it didn't. It's the one
// walk apps and the engine may have; use wiiu_malloc_in_use and wiiu_malloc_arena for the totals.
// Sizes are chunk sizes in bytes. arena is what malloc has taken from the system, top the unused end
// of it, and holes16K the free chunks between 15 and 17 KiB, which is what a 16 KiB aligned block
// leaves behind.
struct wiiu_malloc_survey {
    size_t arena;
    size_t top;
    size_t freeChunks;
    size_t freeBytes;
    size_t largest;
    size_t freeUnder32K;
    size_t holes16K;
    size_t poolSlabs;
    size_t poolFree;
};
int wiiu_malloc_survey(struct wiiu_malloc_survey* survey);

// fsync from the calling thread from now on is left to the SD card writer's next pass, and returns
// at once. For the engine and screen threads, which must never wait on the card.
void wiiu_files_defer_syncs(void);
// fsync that syncs before it returns, from a thread that defers too. For a save that replaces a file.
int wiiu_files_fsync_here(int fd);
// Reads and writes that went through an aligned buffer so wut wouldn't split them, since the start.
uint32_t wiiu_files_bounced(void);

// Lists one folder with the metadata wut already gets from FSAReadDir, without a stat per entry.
// visit returns 0 to continue. Returns -1 on an error, or visit's first nonzero result.
struct stat;
int wiiu_files_list(const char* path, int (*visit)(void*, const char*, const struct stat*), void* context);
// Watches profile writes so totals saved at exit cannot survive a later storage write. Start before
// stores open; read a generation before counting, then seal after saving. A failed seal removes totals.
void wiiu_files_watch_storage(const char* profile);
uint64_t wiiu_files_storage_generation(void);
int wiiu_files_seal_storage_totals(uint64_t generation);

// The SD card writer, one thread on core 2 for the file work a frame shouldn't wait on. Jobs run in
// the order they come in, in passes every 3 s, 0.5 s once 32 are queued, or 15 s while video plays,
// and a `writer:` line every 10 s gives the queue, the worst wait and the slowest job. A save drops
// any save of the same path still queued. Until wiiu_writer_start, jobs wait in the queue.
// WIIU_SD_WRITER=0 in the environment when it starts runs every job on the thread that asks.
void wiiu_writer_start(void);
// Runs everything queued so far and waits for it, with no bound. Never from a ProcUI release.
void wiiu_writer_flush(void);
// Asks for a pass now and returns at once: the writer runs everything queued as soon as it can.
void wiiu_writer_nudge(void);
// wiiu_writer_flush that waits at most ms. 1 once the pass is done, 0 when it's still going. With
// no thread it runs the pass here and starts no job past ms; 0 when some are left queued.
int wiiu_writer_flush_for(unsigned ms);
// Runs everything queued, ends the thread, and runs later jobs on the thread that asks. For exit.
// Gives the thread 3 s; past that it logs what the writer is busy with and leaves the thread to end
// after that job, starting none after it. Droppable jobs are dropped at the start.
void wiiu_writer_stop(void);
// wiiu_writer_stop with the bound in ms. 1 once the thread has ended, 0 when it gave up. No job
// starts past the bound: what's left stays queued and runs with the next job asked for or flush.
int wiiu_writer_stop_for(unsigned ms);
// Passes started and passes finished since the start.
void wiiu_writer_passes(uint64_t* started, uint64_t* done);
// How long the running job has had so far, or 0 when none runs.
uint32_t wiiu_writer_job_ms(void);
// What the writer is doing right now, or NULL. For slow-frame lines.
const char* wiiu_writer_busy(void);
// A count that goes up as each job starts and again as it ends: odd while one runs. Two reads that
// differ, or an odd first one, mean the writer worked on the card in between.
uint32_t wiiu_writer_steps(void);
// Milliseconds the writer has spent on jobs and log writes, the running one's so far included. The
// difference between two reads is how long it had the card in between.
uint32_t wiiu_writer_busy_ms(void);
void wiiu_writer_call(void (*work)(void*), void* context);
// The same, counted under name in the writer's 10 s lines. name must be a string that stays put.
void wiiu_writer_call_as(const char* name, void (*work)(void*), void* context);
// A call that is only a cache fill: a stop and wiiu_writer_drop_cache skip it without running, and
// they don't free its context. Answers 0 when it was refused because the app is ending, and the
// caller frees the context then.
int wiiu_writer_call_droppable(const char* name, void (*work)(void*), void* context);
// Drops the droppable jobs still queued and refuses new ones, for the start of an exit. A job
// already running finishes. Answers how many it dropped.
unsigned wiiu_writer_drop_cache(void);
// check says whether the calling thread must never wait on the writer. A call such a thread asks for
// with no memory for its job runs where it is instead of waiting for a spare one. NULL for none.
void wiiu_writer_no_wait_check(int (*check)(void));
// A call that joins the queue delayMs from now, so it can't hold up the writer or the card before
// then. It's dropped without running if the writer stops first, so context must not own anything.
// With the writer off it runs at once, on the caller.
void wiiu_writer_call_after(const char* name, unsigned delayMs, void (*work)(void*), void* context);
// How long after the start the free space count waits. The first one after a boot takes seconds on a
// big card, and the card answers nothing else while it counts.
#define WIIU_SD_SPACE_DELAY_MS 60000u
// The delay wiiu_diag_start uses for it, WIIU_SD_SPACE_DELAY_MS unless a test sets another.
extern unsigned wiiu_diag_space_delay_ms;
// Whether wiiu_writer_stop has begun: a job that can wait for a later run checks it and skips.
int wiiu_writer_stopping(void);
// A call or remove that can't get memory for its job takes one of a few kept spare ones, so it
// still runs in order. Past those a call runs on the caller.
void wiiu_writer_remove(const char* path);
// Copies data and saves it with wiiu_save_file. Without memory for the copy it saves on the caller,
// after taking out older queued saves and removes of the path, or drops the save and counts it as
// failed when a pass doesn't end within 250 ms.
void wiiu_writer_save(const char* path, const void* data, size_t length);

// A log whose lines stay in memory until the writer writes and syncs them. Up to 8 at once and
// 1 MiB each between passes; past that, lines are dropped and counted. Returns -1 when none is free.
// A file with something in it is moved to name.prev.txt first (path.prev when the name doesn't end
// in .txt), replacing the one before.
int wiiu_log_open(const char* path);
void wiiu_log_write(int log, const char* text, size_t length);
// Writes out what's left at the next pass and closes the file.
void wiiu_log_close(int log);
// For a crash path: no waits and no allocation. Writes what the log still holds, then text, straight
// to the file on the calling thread, and syncs it. While the writer thread has the log's lines or
// its file open under way, text alone goes out, and only to a file already open.
void wiiu_log_write_now(int log, const char* text, size_t length);

// Failed saves and failed log writes since the start, with the errno of the last of each. A failed
// save is tried once more on the next pass before it counts as lost. Returns the two counts added.
unsigned wiiu_sd_failures(unsigned* saves, unsigned* logWrites, int* saveErrno, int* logErrno);
// Writes a small file in directory, reads it back and removes it, then fills line with
// "sd: writable" or "sd: can't write <directory>, errno N (text)". Returns 0 when the card took the
// write. On the calling thread, for startup.
int wiiu_sd_health(const char* directory, char* line, size_t size);
// statvfs on directory: fills line with "sd: N MiB free" and returns 0, or "sd: free space unknown,
// errno N" and -1. On the console that's FSA's free space count, which can take seconds on a big
// card and holds up every other call on it, so keep it off a thread that draws or runs pages.
int wiiu_sd_space(const char* directory, char* line, size_t size);

// The log every app shares, in the app's folder as log.txt: each line gets "[sec.ms] L " in front,
// the seconds counting from the start of the program and L the level, and goes to the system log
// too. Lines are cut at 1000 bytes with "..." in place of the rest. Callable from any thread.
enum { WIIU_LOG_ERROR, WIIU_LOG_WARN, WIIU_LOG_INFO, WIIU_LOG_DEBUG };
// Opens directory/log.txt (the folder is made when it's missing; the previous log stays as
// log.prev.txt) and writes the t0 line, "log: t0 is console uptime X s, local time Y, UTC+Z min",
// and the SD health line from wiiu_sd_health. app is the name the system log lines start with.
// The free space line from wiiu_sd_space is not part of the start: LOG_SD_SPACE=1 in env.txt asks
// for it, from the SD card writer wiiu_diag_space_delay_ms after wiiu_diag_apply_env, and it is
// skipped when the writer is stopping first.
void wiiu_diag_start(const char* app, const char* directory);
void wiiu_diag_line(int level, const char* format, ...) __attribute__((format(printf, 2, 3)));
void wiiu_diag_vline(int level, const char* format, va_list args);
// Writes out what's left and closes the log.
void wiiu_diag_stop(void);
// Milliseconds since the program started, the number in a log line's stamp.
uint64_t wiiu_diag_ms(void);
const char* wiiu_diag_app(void);
// The folder wiiu_diag_start was given, or "" before it ran.
const char* wiiu_diag_directory(void);
// For a crash path: no lock and no allocation. text goes to log.txt with a stamp and an E, after
// the lines the log still holds, and is synced. __wrap_abort in abort.c calls it with the stack.
void wiiu_diag_crash(const char* text, size_t length);
// "[sec.ms] L text\n" into out, the text cut with "..." to fit size. Returns the length.
size_t wiiu_diag_format(char* out, size_t size, uint64_t ms, int level, const char* text);
// Writes text to log.txt now, through wiiu_log_write_now, each line with a stamp and the level, and
// syncs it: for a record that has to be on the card even when the writer thread is stuck. Takes no
// lock; a second caller while one writes gets its text written without the stamps.
// Obeys the log level and LOG_MAX_KB; the caller also sends the record to the system log.
void wiiu_diag_now(int level, const char* text, size_t length);
// The lowest priority kept: a line with a level past it, in the order of the enum, is dropped before
// it reaches the system log or log.txt. The default is WIIU_LOG_DEBUG, which keeps every line.
// wiiu_diag_level_from_name takes error, warning (or warn), info or debug in any case and gives -1 for
// anything else.
void wiiu_diag_set_level(int level);
int wiiu_diag_level(void);
// An unset trace follows the effective log level; an explicit value is on unless it is exactly 0.
static inline int wiiu_diag_trace_enabled(const char* value)
{
    return value ? !(value[0] == '0' && !value[1]) : wiiu_diag_level() == WIIU_LOG_DEBUG;
}
int wiiu_diag_level_from_name(const char* name);
// The log.txt byte budget per run, including its one cap notice. 0 (the default) is
// unlimited. Set an app's default before start and env.txt; only crash and abort traces bypass it.
void wiiu_diag_set_max_kb(unsigned kb);
unsigned wiiu_diag_max_kb(void);
// What the page's console does, mode 0 nothing, 1 (the default) every message to the system log and
// warnings and errors to log.txt too, 2 every message to both. log.txt takes 200 console lines a run.
void wiiu_diag_set_console(int mode);
int wiiu_diag_console_mode(void);
// Reads LOG_LEVEL, LOG_MAX_KB and CONSOLE_LOG from the environment, and logs what it set. wiiu_env_apply calls it
// once the lines of env.txt are in.
void wiiu_diag_apply_env(void);
// A console message as one line, "console source:line text" ("console: text" without a source), with
// every address in it cut by wiiu_diag_cut_addresses. The level is a WIIU_LOG_ one.
void wiiu_diag_console(int level, const char* source, unsigned line, const char* text);
// text in out with each address (anything around "://") cut to what a log can show: no user name or
// password, and nothing after ? or #, which shows as ?... or #.... Returns the length.
size_t wiiu_diag_cut_addresses(char* out, size_t size, const char* text);

// The fault handler in crash.c. A DSI, ISI or program exception on any thread writes the thread's
// name, core, pc, lr, dar, all 32 registers and up to WIIU_CRASH_FRAMES return addresses to the
// system log and log.txt, then shows where the log is with OSFatal. After wiiu_diag_start and
// env.txt; CRASH_CONTEXT=0 leaves the faults to Cafe OS. A kind that already has a callback keeps
// it. Returns how many of the three kinds it took.
int wiiu_crash_context_start(void);
enum { WIIU_CRASH_DSI, WIIU_CRASH_ISI, WIIU_CRASH_PROGRAM };
#define WIIU_CRASH_FRAMES 32
struct wiiu_crash_info {
    int type;
    const char* thread;
    int core;
    uint32_t gpr[32];
    uint32_t pc, lr, ctr, cr, xer, msr, dar, dsisr;
    // The thread's stack: a frame outside it ends the walk.
    uint32_t stackLow, stackHigh;
};
// Reads the word at address into value, or returns 0 when the address isn't mapped.
typedef int (*wiiu_crash_read)(uint32_t address, uint32_t* value, void* context);
// The text the fault handler writes, built by hand into out with no allocation. Returns the length.
size_t wiiu_crash_text(char* out, size_t size, const struct wiiu_crash_info* info, wiiu_crash_read read, void* context);

// Reads the env.txt switches. Each line is NAME=VALUE with an optional " #" comment after the value;
// blank lines and lines starting with # are skipped. A line goes in the environment and in the
// log as "NAME=VALUE" (or "NAME=<N chars>" when the name has KEY, TOKEN, SECRET, PASS, COOKIE, AUTH, CRED, SESSION or
// SIGN in it, or the value is over 32 characters). A line over 1023 bytes is skipped whole and logged. Then one line sums up:
// "env: N lines, M unknown, K equal to the default". An unknown name is a name no source reads and
// no README lists, and is logged as a warning with the nearest known name when one is close.
// Returns the number of lines applied; path may be missing.
int wiiu_env_read(const char* path);
// The same for text already in memory, such as env.txt read through the app's own storage.
int wiiu_env_apply(const char* text, size_t length);
// Writes the log text for one env.txt line into out: "NAME=VALUE", or "NAME=<N chars>" for a
// secret. For apps that read env.txt themselves. Returns what snprintf does.
int wiiu_env_logged(const char* name, const char* value, char* out, size_t size);
// Whether the name is one the code reads, for the test.
int wiiu_env_known(const char* name);

// Saves data as path in a way a power cut at any point can't leave half done: path.new is written
// whole and synced, then path is removed and path.new renamed, since the card won't rename over a
// file. Returns 0 when path has the new contents.
int wiiu_save_file(const char* path, const void* data, size_t length);
// At startup, before path is read: finishes or undoes a save that was cut off. Returns 0 when there
// was nothing to do, 1 when an unfinished path.new was dropped, 2 when path.new became path, and
// -1 when a remove or rename failed.
int wiiu_recover_file(const char* path);
// Called after every file call a save makes. For the test that stops a save at each of them.
void wiiu_save_file_step_hook(void (*hook)(void));

// access() for a file that doesn't come and go while the app runs, a font's: the first answer for a
// path and mode is kept, a no included, and later checks don't touch the card.
int wiiu_access_kept(const char* path, int mode);
// Puts an answer in without asking the card, for files the app just wrote or found. result is what
// access() would return.
void wiiu_access_keep(const char* path, int mode, int result);
// Checks asked for and how many of them went to the card, since the start.
void wiiu_access_counts(uint32_t* asked, uint32_t* checked);
// What wiiu_access_kept asks in place of access(), or access() again for NULL. For the test.
void wiiu_access_hook(int (*check)(const char* path, int mode));

// The thread placement table in threads.c: the core and priority each thread the apps start gets.
enum {
    // Any of the three, for Cafe OS to pick.
    WIIU_CORE_ANY = -1,
    // No core in the attributes, so the thread takes its creator's.
    WIIU_CORE_INHERIT = -2,
};
// Sets core to 0, 1, 2 or one of the two above, and priority to 0..31, for the row key names, with
// the environment's THREAD_CORE_<key>, THREAD_PRIORITY_<key> and THREAD_PLACEMENT applied. Returns
// 0 and leaves both alone when there's no such row.
int wiiu_thread_place(const char* key, int* core, int* priority);
// OSCreateThread's affinity attribute bits for a core from wiiu_thread_place.
unsigned wiiu_thread_affinity(int core);
// Logs the table, a `threads:` line a row, once. After env.txt is read.
void wiiu_threads_report(void);
// The decode thread calls this for every picture it gets out. Until a second after the last one,
// video counts as playing, and the SD card writer holds its passes back to leave core 2 to decode.
void wiiu_threads_video_picture(void);
int wiiu_threads_video_playing(void);

// What getentropy and wiiu_entropy_fill have done since the start or the last reset.
struct wiiu_entropy_counts {
    uint32_t calls;
    // Calls that gave up with EIO.
    uint32_t failed_calls;
    // Durations taken, 64 for each byte tried.
    uint32_t rounds;
    uint32_t repetition_trips;
    uint32_t proportion_trips;
    // Bytes started over after a trip.
    uint32_t retried_bytes;
};

// Fills buffer the way getentropy does, through the same checks, with sample in place of the timed
// loop: every byte folds 64 of its answers, and sample gets a seed from the running state. Returns
// 0, or -1 with errno EIO after 9 bytes in a row failed a check. For entropytest and the Mac test.
int wiiu_entropy_fill(void* buffer, size_t length, uint32_t (*sample)(uint32_t seed), uint64_t seed);
void wiiu_entropy_get_counts(struct wiiu_entropy_counts* counts);
// Starts the checks and the counts over.
void wiiu_entropy_reset(void);

// The wall clock in clock.c: the console's local clock, less its UTC offset, for gettimeofday,
// time and clock_gettime(CLOCK_REALTIME).
struct timespec;
// Decides the offset again, after env.txt is read, and logs it. Sets minutes to the console's
// offset from UTC right now, -300 for UTC-5, and returns where it came from:
// "WEBKIT_UTC_OFFSET_MIN", "zone" (act's time zone and its daylight saving rule), "act" or "none".
const char* wiiu_clock_start(int* minutes);
// The Date: of a response that came over a verified TLS connection, as Unix seconds. Calls stop
// counting once one agrees with the clock.
void wiiu_clock_server_date(int64_t server_utc, const char* host);
// The offset the console's clock shows, in minutes: the offset less the whole hours that Date:
// moves took the clock.
int wiiu_clock_zone_minutes(void);
// The same offset days from now, by the daylight saving rule the clock took, if it took one.
int wiiu_clock_zone_minutes_later(int days);
// Copies act's time zone id, America/Chicago or the like, as the clock decided it. Returns 0 and an
// empty output when there's no id or it doesn't fit. Not for inside the allocator, since deciding
// can allocate.
int wiiu_clock_copy_zone(char* output, size_t size);
// JavaScript's named time zone, for WEBKIT_IANA_TIME_ZONE. lookup gives an id's canonical
// system zone id and its offsets in minutes now and WIIU_ZONE_LATER_DAYS on, and returns 0 for
// anything that isn't a system zone.
#define WIIU_ZONE_LATER_DAYS 182
typedef int (*wiiu_clock_zone_lookup)(const char* id, char* canonical, size_t size, int minutes[2]);
enum {
    WIIU_ZONE_FIXED,
    WIIU_ZONE_OVERRIDE,
    WIIU_ZONE_CONSOLE,
    WIIU_ZONE_REFUSED,
    WIIU_ZONE_ENV_OFFSET,
    WIIU_ZONE_NO_ID,
    WIIU_ZONE_DISAGREES,
};
// enabled and override are WEBKIT_IANA_TIME_ZONE and WEBKIT_TIME_ZONE, source what
// wiiu_clock_start gave, clock_minutes wiiu_clock_zone_minutes and wiiu_clock_zone_minutes_later.
// With the switch on, an override wins, a bad one gets WIIU_ZONE_REFUSED. Without one, the
// console's id is taken only when WEBKIT_UTC_OFFSET_MIN didn't set the clock and both of the id's
// offsets are the clock's, so a zone whose daylight saving changed after ICU's data was made is
// refused in either half of the year. Fills zone for WIIU_ZONE_OVERRIDE and WIIU_ZONE_CONSOLE, and
// zone and zone_minutes for WIIU_ZONE_DISAGREES. Any other result keeps the fixed offset.
int wiiu_clock_pick_zone(const char* enabled, const char* override, const char* source, const char* console_id,
    const int clock_minutes[2], wiiu_clock_zone_lookup lookup, char* zone, size_t size, int zone_minutes[2]);
// Calls moved with that offset after each Date: move, on the thread that handed in the Date:, with
// no lock of the clock's held.
void wiiu_clock_on_move(void (*moved)(int minutes));
void wiiu_clock_realtime(struct timespec* time);
// The offset as decided so far, without deciding it: where it came from, or NULL before the first
// decision. Sets minutes when it isn't NULL.
const char* wiiu_clock_decided(int* minutes);
// The pieces, for the Mac test. Each of the first two returns 1 and sets minutes when its input
// is an offset within 14 hours.
int wiiu_clock_offset_from_env(const char* text, int* minutes);
int wiiu_clock_offset_from_act(int64_t raw, int* minutes);
enum {
    WIIU_CLOCK_SKEW_AGREES,
    WIIU_CLOCK_SKEW_APPLY,
    WIIU_CLOCK_SKEW_BEHIND,
    WIIU_CLOCK_SKEW_TOO_FAR,
};
// Sets skew to server_utc less clock_utc and says what to do with it.
int wiiu_clock_judge_skew(int64_t server_utc, int64_t clock_utc, int64_t* skew);
// Console ticks since 2000-01-01 at hz a second, plus shift seconds, as Unix time.
void wiiu_clock_split(uint64_t ticks, uint32_t hz, int64_t shift, struct timespec* time);

// A daylight saving rule the way a POSIX TZ string has it: offsets in minutes east of UTC, and
// each change on the given weekday (0 Sunday) of the given week (5 the last) of the month, at
// seconds past that day's midnight in the time that was in effect up to it.
struct wiiu_clock_change {
    uint8_t month;
    uint8_t week;
    uint8_t weekday;
    int32_t seconds;
};
struct wiiu_clock_rule {
    int16_t standard;
    int16_t daylight;
    struct wiiu_clock_change start;
    struct wiiu_clock_change end;
};
struct wiiu_clock_zone {
    const char* id;
    const struct wiiu_clock_rule* rule;
};
// clockzones.c's table, sorted by id: every IANA zone with daylight saving.
extern const struct wiiu_clock_zone wiiu_clock_zones[];
extern const unsigned wiiu_clock_zone_count;
// The rule for an IANA id, or NULL when the zone has no daylight saving or isn't known.
const struct wiiu_clock_rule* wiiu_clock_zone_rule(const char* id);
// The rule's offset in minutes at a local wall time, given as Unix seconds the way the console's
// clock reads as UTC. A local time in the repeated hour counts as daylight saving.
int wiiu_clock_rule_offset(const struct wiiu_clock_rule* rule, int64_t local);
// act's time zone id with act's offset: returns the zone's rule when act's minutes are the zone's
// standard or daylight offset, else NULL, since a zone and offset that disagree can't both hold.
const struct wiiu_clock_rule* wiiu_clock_offset_from_zone(const char* id, int act_minutes);
// Whether a Date: skew that goes back, or a second one ahead, may move the clock: whole hours
// within 5 minutes, at most 14 of them.
int wiiu_clock_whole_hours(int64_t skew);

#ifdef __cplusplus
}
#endif
