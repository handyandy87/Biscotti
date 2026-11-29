/*
 * The log every app shares: log.txt in the app's folder on the SD card, a "[sec.ms] L " stamp and
 * level letter in front of each line, and the same line in the system log. The seconds count from
 * the start of the program, so a line can be matched to the system log through the t0 line, which
 * says the console's uptime and local time at zero. The previous run's log stays as log.prev.txt.
 *
 * Builds on the Mac too, for the test in compat/test.
 */

#include "wiiucompat.h"

#include <ctype.h>
#include <errno.h>
#include <limits.h>
#include <stdarg.h>
#include <stdlib.h>
#include <stdio.h>
#include <string.h>
#include <strings.h>
#include <sys/stat.h>
#include <time.h>

#ifdef __WIIU__
#include <coreinit/debug.h>
#include <coreinit/time.h>
static uint64_t uptimeMs(void) { return OSTicksToMilliseconds(OSGetSystemTime()); }
#define echo(...) OSReport(__VA_ARGS__)
#else
static uint64_t uptimeMs(void)
{
    struct timespec now;
    clock_gettime(CLOCK_MONOTONIC, &now);
    return (uint64_t)now.tv_sec * 1000 + now.tv_nsec / 1000000;
}
static void echo(const char* format, ...) { (void)format; }
#endif

// A line is cut here, with "..." where the rest went.
#define LINE_MAX_BYTES 1000

// The page's console puts this many lines in log.txt in a run, then goes to the system log only.
#define CONSOLE_FILE_LINES 200

static uint64_t startMs;
static volatile int logFile = -1;
static char appName[40] = "app";
static char dirName[256] = "";
// The lowest priority kept: a line with a level past this one goes nowhere. Debug keeps every line.
static volatile int keepLevel = WIIU_LOG_DEBUG;
static volatile int consoleMode = 1;
static volatile unsigned consoleFileLines;
static volatile unsigned fileMaxKB;
static volatile unsigned fileBytes;
static volatile int fileCapped;

// Kept inside the byte cap for the stamped notice, including the longest uptime.
#define CAP_NOTICE_BYTES 160

static void logSettings(int level, int console);
static size_t stampNow(char* stamp, int level);

__attribute__((constructor)) static void markStart(void)
{
    startMs = uptimeMs();
}

uint64_t wiiu_diag_ms(void)
{
    return uptimeMs() - startMs;
}

static char levelLetter(int level)
{
    switch (level) {
    case WIIU_LOG_ERROR:
        return 'E';
    case WIIU_LOG_WARN:
        return 'W';
    case WIIU_LOG_DEBUG:
        return 'D';
    default:
        return 'I';
    }
}

size_t wiiu_diag_format(char* out, size_t size, uint64_t ms, int level, const char* text)
{
    int head = snprintf(out, size, "[%llu.%03u] %c ", (unsigned long long)(ms / 1000), (unsigned)(ms % 1000), levelLetter(level));
    if (head < 0 || (size_t)head + 2 > size)
        return 0;
    size_t room = size - head - 2;
    size_t length = strlen(text);
    int cut = length > room;
    if (cut)
        length = room;
    memcpy(out + head, text, length);
    if (cut && length >= 3)
        memcpy(out + head + length - 3, "...", 3);
    out[head + length] = '\n';
    out[head + length + 1] = 0;
    return head + length + 1;
}

// Reserves bytes without a lock, including for an immediate record from a watchdog thread.
static int reserveFile(int file, size_t length, int immediate)
{
    if (file < 0 || !length)
        return 0;
    void (*write)(int, const char*, size_t) = immediate ? wiiu_log_write_now : wiiu_log_write;
    unsigned used;
    unsigned limit = fileMaxKB * 1024;
    do {
        used = fileBytes;
        if (limit && fileCapped)
            return 0;
        if (limit && (used >= limit || length + CAP_NOTICE_BYTES > limit - used)) {
            if (__sync_bool_compare_and_swap(&fileCapped, 0, 1)) {
                static const char notice[] = "log: log.txt reached its byte cap for this run, further lines go to the system log only\n";
                char line[CAP_NOTICE_BYTES];
                size_t at = stampNow(line, WIIU_LOG_WARN);
                memcpy(line + at, notice, sizeof(notice) - 1);
                echo("%s: %s", appName, notice);
                write(file, line, at + sizeof(notice) - 1);
            }
            return 0;
        }
    } while (!__sync_bool_compare_and_swap(&fileBytes, used, length > UINT_MAX - used ? UINT_MAX : used + (unsigned)length));
    return 1;
}

static void writeFile(int file, const char* text, size_t length, int immediate)
{
    if (reserveFile(file, length, immediate)) {
        if (immediate)
            wiiu_log_write_now(file, text, length);
        else
            wiiu_log_write(file, text, length);
    }
}

// text to the system log, and to log.txt when toFile.
static void emit(int level, const char* text, int toFile)
{
    echo("%s: %s\n", appName, text);
    if (!toFile)
        return;
    char line[LINE_MAX_BYTES + 32];
    size_t length = wiiu_diag_format(line, sizeof(line), wiiu_diag_ms(), level, text);
    writeFile(logFile, line, length, 0);
}

// The writer's failure counts share the budget. Returns the log slot to skip when it is full;
// a cap notice writes directly, since the writer may hold its pass lock.
int wiiu_diag_writer_note(const char* text)
{
    int file = logFile;
    return reserveFile(file, strlen(text), 1) ? -1 : file;
}

void wiiu_diag_vline(int level, const char* format, va_list args)
{
    if (level > keepLevel)
        return;
    char text[LINE_MAX_BYTES + 1];
    vsnprintf(text, sizeof(text), format, args);
    emit(level, text, 1);
}

void wiiu_diag_line(int level, const char* format, ...)
{
    va_list args;
    va_start(args, format);
    wiiu_diag_vline(level, format, args);
    va_end(args);
}

// How long after the log starts the free space job joins the writer's queue.
unsigned wiiu_diag_space_delay_ms = WIIU_SD_SPACE_DELAY_MS;

// The free space line, on the writer since the count can take seconds.
static void logSpace(void* context)
{
    (void)context;
    if (wiiu_writer_stopping())
        return;
    char line[200];
    int failed = wiiu_sd_space(dirName, line, sizeof(line));
    wiiu_diag_line(failed ? WIIU_LOG_WARN : WIIU_LOG_INFO, "%s", line);
}

void wiiu_diag_start(const char* app, const char* directory)
{
    fileBytes = 0;
    fileCapped = 0;
    snprintf(appName, sizeof(appName), "%s", app);
    snprintf(dirName, sizeof(dirName), "%s", directory);
    mkdir(directory, 0777);
    char path[512];
    snprintf(path, sizeof(path), "%s/log.txt", directory);
    logFile = wiiu_log_open(path);

    uint64_t uptime = startMs;
    struct timespec now;
    wiiu_clock_realtime(&now);
    int minutes = wiiu_clock_zone_minutes();
    time_t local = now.tv_sec + (time_t)minutes * 60;
    struct tm parts;
    char origin[256];
    if (gmtime_r(&local, &parts))
        snprintf(origin, sizeof(origin), "log: t0 is console uptime %llu.%03u s, local time %04d-%02d-%02d %02d:%02d:%02d, UTC%+d min",
            (unsigned long long)(uptime / 1000), (unsigned)(uptime % 1000), parts.tm_year + 1900, parts.tm_mon + 1, parts.tm_mday,
            parts.tm_hour, parts.tm_min, parts.tm_sec, minutes);
    else
        snprintf(origin, sizeof(origin), "log: t0 is console uptime %llu.%03u s", (unsigned long long)(uptime / 1000), (unsigned)(uptime % 1000));
    emit(WIIU_LOG_INFO, origin, 1);

    char health[200];
    int ok = wiiu_sd_health(directory, health, sizeof(health));
    emit(ok ? WIIU_LOG_ERROR : WIIU_LOG_INFO, health, 1);
    if (keepLevel != WIIU_LOG_DEBUG || fileMaxKB)
        logSettings(keepLevel, consoleMode);
}

void wiiu_diag_stop(void)
{
    int file = logFile;
    logFile = -1;
    wiiu_log_close(file);
    // The program ends next, so the last lines go out now, unless the writer is stuck on something.
    if (!wiiu_writer_flush_for(3000)) {
        const char* busy = wiiu_writer_busy();
        echo("log: the last lines are still with the SD card writer after 3000 ms, busy with %s for %u ms\n",
            busy ? busy : "nothing", (unsigned)wiiu_writer_job_ms());
    }
}

const char* wiiu_diag_app(void)
{
    return appName;
}

const char* wiiu_diag_directory(void)
{
    return dirName;
}

// "[sec.ms] L " into stamp, built by hand: the crash writes run where nothing may allocate or take
// a lock. stamp needs 40 bytes.
static size_t stampNow(char* stamp, int level)
{
    uint64_t ms = wiiu_diag_ms();
    size_t at = 0;
    char digits[24];
    size_t count = 0;
    uint64_t seconds = ms / 1000;
    do {
        digits[count++] = (char)('0' + seconds % 10);
        seconds /= 10;
    } while (seconds && count < sizeof(digits));
    stamp[at++] = '[';
    while (count)
        stamp[at++] = digits[--count];
    stamp[at++] = '.';
    stamp[at++] = (char)('0' + (ms / 100) % 10);
    stamp[at++] = (char)('0' + (ms / 10) % 10);
    stamp[at++] = (char)('0' + ms % 10);
    stamp[at++] = ']';
    stamp[at++] = ' ';
    stamp[at++] = levelLetter(level);
    stamp[at++] = ' ';
    return at;
}

void wiiu_diag_crash(const char* text, size_t length)
{
    int file = logFile;
    if (file < 0 || !length)
        return;
    char stamp[40];
    size_t at = stampNow(stamp, WIIU_LOG_ERROR);
    wiiu_log_write_now(file, stamp, at);
    wiiu_log_write_now(file, text, length);
}

void wiiu_diag_now(int level, const char* text, size_t length)
{
    static char record[8192];
    static volatile int busy;
    if (level > keepLevel)
        return;
    int file = logFile;
    if (file < 0 || !length)
        return;
    if (!__sync_bool_compare_and_swap(&busy, 0, 1)) {
        writeFile(file, text, length, 1);
        return;
    }
    char stamp[40];
    size_t stampLength = stampNow(stamp, level);
    size_t at = 0;
    size_t start = 0;
    while (start < length) {
        size_t stop = start;
        while (stop < length && text[stop] != '\n')
            ++stop;
        size_t line = stop - start;
        if (at + stampLength + line + 1 > sizeof(record)) {
            writeFile(file, record, at, 1);
            at = 0;
            if (stampLength + line + 1 > sizeof(record))
                line = sizeof(record) - stampLength - 1;
        }
        memcpy(record + at, stamp, stampLength);
        at += stampLength;
        memcpy(record + at, text + start, line);
        at += line;
        record[at++] = '\n';
        start = stop + 1;
    }
    writeFile(file, record, at, 1);
    __sync_lock_release(&busy);
}

void wiiu_diag_set_level(int level)
{
    keepLevel = level < WIIU_LOG_ERROR ? WIIU_LOG_ERROR : level > WIIU_LOG_DEBUG ? WIIU_LOG_DEBUG : level;
}

int wiiu_diag_level(void)
{
    return keepLevel;
}

void wiiu_diag_set_max_kb(unsigned kb)
{
    fileMaxKB = kb > UINT_MAX / 1024 ? UINT_MAX / 1024 : kb;
}

unsigned wiiu_diag_max_kb(void)
{
    return fileMaxKB;
}

int wiiu_diag_level_from_name(const char* name)
{
    static const struct {
        const char* name;
        int level;
    } names[] = { { "error", WIIU_LOG_ERROR }, { "warning", WIIU_LOG_WARN }, { "warn", WIIU_LOG_WARN }, { "info", WIIU_LOG_INFO },
        { "debug", WIIU_LOG_DEBUG } };
    for (size_t i = 0; name && i < sizeof(names) / sizeof(names[0]); ++i) {
        if (!strcasecmp(name, names[i].name))
            return names[i].level;
    }
    return -1;
}

static const char* levelName(int level)
{
    return level == WIIU_LOG_ERROR ? "error" : level == WIIU_LOG_WARN ? "warning" : level == WIIU_LOG_DEBUG ? "debug" : "info";
}

void wiiu_diag_set_console(int mode)
{
    consoleMode = mode < 0 ? 0 : mode > 2 ? 2 : mode;
}

int wiiu_diag_console_mode(void)
{
    return consoleMode;
}

static void logSettings(int level, int console)
{
    char text[256];
    snprintf(text, sizeof(text), "log: keeping %s and above, page console %s, LOG_MAX_KB=%u (0 is unlimited)", levelName(level),
        console == 0 ? "off" : console == 1 ? "to the system log, warnings and errors to log.txt" : "to both", fileMaxKB);
    emit(WIIU_LOG_INFO, text, 1);
}

void wiiu_diag_apply_env(void)
{
    // FSA's free space count holds up every other SD call for the 10 to 17 seconds it takes on a big
    // card, so it only runs when asked for, and then after the delay.
    const char* space = getenv("LOG_SD_SPACE");
    if (space && !strcmp(space, "1") && logFile >= 0)
        wiiu_writer_call_after("sd space", wiiu_diag_space_delay_ms, logSpace, NULL);
    const char* name = getenv("LOG_LEVEL");
    int level = name ? wiiu_diag_level_from_name(name) : -1;
    const char* mode = getenv("CONSOLE_LOG");
    int console = mode && *mode >= '0' && *mode <= '2' && !mode[1] ? *mode - '0' : -1;
    const char* max = getenv("LOG_MAX_KB");
    if (max) {
        char* end;
        errno = 0;
        unsigned long kb = strtoul(max, &end, 10);
        if (*max < '0' || *max > '9' || *end || errno == ERANGE || kb > UINT_MAX / 1024)
            wiiu_diag_line(WIIU_LOG_WARN, "log: LOG_MAX_KB=%s isn't 0 to %u, so it stays %u", max, UINT_MAX / 1024, fileMaxKB);
        else
            wiiu_diag_set_max_kb((unsigned)kb);
    }
    if (name && level < 0)
        wiiu_diag_line(WIIU_LOG_WARN, "log: LOG_LEVEL=%s isn't error, warning, info or debug, so it stays %s", name, levelName(keepLevel));
    if (mode && console < 0)
        wiiu_diag_line(WIIU_LOG_WARN, "log: CONSOLE_LOG=%s isn't 0, 1 or 2, so it stays %d", mode, consoleMode);
    if (level < 0 && console < 0 && !max)
        return;
    int newLevel = level >= 0 ? level : keepLevel;
    int newConsole = console >= 0 ? console : consoleMode;
    logSettings(newLevel, newConsole);
    keepLevel = newLevel;
    consoleMode = newConsole;
}

size_t wiiu_diag_cut_addresses(char* out, size_t size, const char* text)
{
    size_t at = 0;
    const char* in = text;
    if (!size)
        return 0;
#define PUT(c) do { if (at + 1 < size) out[at] = (c); ++at; } while (0)
    while (*in) {
        const char* scheme = strstr(in, "://");
        if (!scheme) {
            while (*in)
                PUT(*in++);
            break;
        }
        const char* start = scheme;
        while (start > in && (isalnum((unsigned char)start[-1]) || start[-1] == '+' || start[-1] == '-' || start[-1] == '.'))
            --start;
        const char* end = scheme + 3;
        while (*end && !strchr(" \t\r\n\"'<>()`", *end))
            ++end;
        while (in < start)
            PUT(*in++);
        // The address without a user name or password, and nothing after ? or #.
        const char* host = scheme + 3;
        const char* cut = end;
        char tail = 0;
        for (const char* c = host; c < end; ++c) {
            if (*c == '?' || *c == '#') {
                cut = c;
                tail = *c;
                break;
            }
        }
        const char* slash = host;
        while (slash < cut && *slash != '/')
            ++slash;
        const char* sign = memchr(host, '@', slash - host);
        for (const char* c = start; c < cut; ++c) {
            if (sign && c >= host && c <= sign)
                continue;
            PUT(*c);
        }
        if (tail) {
            PUT(tail);
            PUT('.');
            PUT('.');
            PUT('.');
        }
        in = end;
    }
#undef PUT
    out[at < size ? at : size - 1] = 0;
    return at < size ? at : size - 1;
}

void wiiu_diag_console(int level, const char* source, unsigned line, const char* text)
{
    if (level > keepLevel || consoleMode == 0)
        return;
    char cut[LINE_MAX_BYTES + 1];
    wiiu_diag_cut_addresses(cut, sizeof(cut), text);
    char where[300];
    if (source && *source) {
        char cutSource[256];
        wiiu_diag_cut_addresses(cutSource, sizeof(cutSource), source);
        snprintf(where, sizeof(where), "console %s:%u ", cutSource, line);
    } else
        snprintf(where, sizeof(where), "console: ");
    char full[LINE_MAX_BYTES + 1];
    snprintf(full, sizeof(full), "%s%s", where, cut);
    int toFile = consoleMode == 2 || level == WIIU_LOG_ERROR || level == WIIU_LOG_WARN;
    if (toFile) {
        unsigned count = __sync_add_and_fetch(&consoleFileLines, 1);
        if (count == CONSOLE_FILE_LINES + 1)
            emit(WIIU_LOG_INFO, "console: log.txt has its share of the page's lines for this run, the rest go to the system log only", 1);
        if (count > CONSOLE_FILE_LINES)
            toFile = 0;
    }
    emit(level, full, toFile);
}
