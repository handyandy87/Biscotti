/*
 * Where every thread the apps start runs: one row a thread, its core and priority. Cafe OS can't
 * move a thread once it runs, so each one's creator asks here first.
 *
 * - main has core 1 and its big L2, and so do the engine thread and WebKit's script and collector
 *   threads, since the collector stops the threads it scans by keeping core 1 to itself.
 * - Only core 2 keeps running while HOME has the foreground, and cores 0 and 1 get suspended at
 *   release. A thread that waits long in select, fsync or a file call goes on core 2, or on core 0
 *   with a short timeout, never on core 1.
 * - The player's decode thread has core 2 while video plays, so the rest stays off it where it can.
 *   The SD card writer stays, but holds its passes back while pictures come out.
 * - Priorities run 0 (first) to 31, app threads only.
 *
 * THREAD_CORE_<key>=0|1|2|any|inherit and THREAD_PRIORITY_<key>=0..31 in the environment change a
 * row that isn't fixed, and THREAD_PLACEMENT=0 puts every row that isn't fixed back where it was
 * before the table. Fixed rows are ones a move would break, or that start before env.txt is read.
 *
 * Builds on the Mac too, for the SD card writer's test.
 */

#include "wiiucompat.h"

#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#ifdef __WIIU__
#include <coreinit/debug.h>
#include <coreinit/thread.h>
#include <coreinit/time.h>
#define report(...) OSReport(__VA_ARGS__)
static uint32_t nowMs(void) { return (uint32_t)OSTicksToMilliseconds(OSGetSystemTime()); }
#else
#include <time.h>
#define report(...) fprintf(stderr, __VA_ARGS__)
static uint32_t nowMs(void)
{
    struct timespec now;
    clock_gettime(CLOCK_MONOTONIC, &now);
    return (uint32_t)(now.tv_sec * 1000 + now.tv_nsec / 1000000);
}
#endif

// How long after the last decoded picture video still counts as playing.
#define VIDEO_HOLD_MS 1000

struct row {
    const char* key;
    const char* names;
    int fixed;
    // With THREAD_PLACEMENT=0.
    int oldCore;
    int oldPriority;
    int core;
    int priority;
    // An older switch that sets the same thing, or NULL.
    const char* oldCoreSwitch;
    const char* oldPrioritySwitch;
};

#define ANY WIIU_CORE_ANY
#define INHERIT WIIU_CORE_INHERIT

static const struct row rows[] = {
    { "MAIN", "main", 1, 1, 16, 1, 16, NULL, NULL },
    { "ENGINE", "engine", 1, 1, 17, 1, 17, NULL, NULL },
    { "WEBKIT_SCRIPT", "JSC Heap Collector Thread, suspend check, WebCore: AudioWorklet", 1, 1, 16, 1, 16, NULL, NULL },
    // curl's poll in curlThread times out every 10 ms and curlStreamThread's select every 20 ms,
    // short enough for core 0.
    { "NETWORK", "curlThread, curlStreamThread", 0, ANY, 16, 0, 16, NULL, NULL },
    { "WEBKIT", "WebKit's other threads", 0, ANY, 16, 0, 16, NULL, NULL },
    // Each file call runs ContentRedirection's thread for the caller's core above every app thread.
    // The calls are short, so core 0, where the audio feed keeps a third of a second in AX.
    { "STORAGE", "disk cache reader, LocalStorage, IndexedDB, WebCore: Database, IndexedDB server", 0, ANY, 16, 0, 16, NULL,
        NULL },
    { "SD_WRITER", "SD writer, wiimotetest results", 0, 2, 20, 2, 20, NULL, NULL },
    // Waits in somemopt for as long as the process has sockets.
    { "SOCKET_MEMORY", "Socket memory", 0, ANY, 16, 2, 16, NULL, NULL },
    { "PAINT_1", "Paint worker 1", 0, 0, 26, 0, 26, NULL, NULL },
    { "PAINT_2", "Paint worker 2", 0, 2, 27, 2, 27, NULL, NULL },
    // Fetch and demux.
    { "STREAM", "HLS stream", 0, 0, 18, 0, 18, NULL, "PLAYER_STREAM_PRIORITY" },
    { "PROBE", "Media probe", 0, ANY, 18, 0, 18, NULL, NULL },
    { "VOD_FILE", "VOD file", 0, 0, 18, 0, 18, NULL, NULL },
    { "DECODE", "Video decode, VOD decode", 0, 2, 15, 2, 15, NULL, NULL },
    { "AUDIO", "Audio feed, VOD audio", 0, 0, 14, 0, 14, "PLAYER_AUDIO_CORE", NULL },
    { "WEB_AUDIO", "Web Audio", 0, ANY, 16, 0, 13, "PLAYER_AUDIO_CORE", NULL },
    { "TRACE", "Player trace", 0, 2, 20, 0, 20, NULL, NULL },
    // Above what it samples, so on core 2 it shows decode as ready whenever decode was running.
    { "THREAD_WATCH", "Thread watch", 0, 2, 12, 0, 12, NULL, NULL },
    { "MEMORY", "Memory watchdog", 0, 2, 20, 2, 20, NULL, NULL },
    { "WATCHDOG", "watchdog", 1, 0, 1, 0, 1, NULL, NULL },
    { "GAMEPAD_LOG", "GamePad log", 1, 2, 25, 0, 25, NULL, NULL },
    // Reads KPAD every 5 ms and only sleeps otherwise, so it sits above the engine on core 1 and
    // is suspended with it at HOME.
    { "WIIMOTE_INPUT", "Wii Remote input", 0, 1, 15, 1, 15, NULL, NULL },
    // WPADGetInfo waits 170 to 420 ms on the IOS, which never goes on core 1.
    { "WIIMOTE_INFO", "Wii Remote info", 0, 2, 21, 2, 21, NULL, NULL },
    // Wakes every 3 ms for a packet or two of padscore calls, above the audio feed so a remote's
    // packet is never late behind it. Off the engine's core 1, and on core 0, which stops with the
    // app at HOME after the release callback has turned the speakers off.
    { "WIIMOTE_SPEAKER", "Wii Remote speaker", 0, 0, 13, 0, 13, NULL, NULL },
    // Connect's access point sign-in: a TCP connect, the handshake and the login, which wait on the
    // socket for up to 25 s. Below the network thread it keeps answering beside.
    { "CONNECT_AP", "ap sign-in", 0, 0, 17, 0, 17, NULL, NULL },
    // Connect's catalog calls: each waits on spclient for up to 10 s. Below the network thread, so a
    // pause or next is never behind a search.
    { "CONNECT_CATALOG", "catalog", 0, 0, 15, 0, 15, NULL, NULL },
    // One pinned to each core, so the core column is never used. Above every app thread, so only a
    // core that stopped scheduling stops its beat; it sleeps between beats.
    { "HEARTBEAT", "Heartbeat 0, 1, 2", 0, ANY, 1, ANY, 1, NULL, NULL },
};

#define ROWS (sizeof(rows) / sizeof(rows[0]))

static int placementOff(void)
{
    const char* value = getenv("THREAD_PLACEMENT");
    return value && !strcmp(value, "0");
}

static int parseCore(const char* value, int* core)
{
    if (!value || !*value)
        return 0;
    if (!strcmp(value, "any")) {
        *core = WIIU_CORE_ANY;
        return 1;
    }
    if (!strcmp(value, "inherit")) {
        *core = WIIU_CORE_INHERIT;
        return 1;
    }
    if (value[0] >= '0' && value[0] <= '2' && !value[1]) {
        *core = value[0] - '0';
        return 1;
    }
    return 0;
}

static int parsePriority(const char* value, int* priority)
{
    if (!value || !*value)
        return 0;
    char* end;
    long number = strtol(value, &end, 10);
    if (*end || number < 0 || number > 31)
        return 0;
    *priority = (int)number;
    return 1;
}

static const struct row* find(const char* key)
{
    for (size_t i = 0; i < ROWS; ++i) {
        if (!strcmp(rows[i].key, key))
            return &rows[i];
    }
    return NULL;
}

// Where from goes: "table", "before the table", or the switch that set the core or priority.
static void place(const struct row* row, int* core, int* priority, char* from, size_t fromSize)
{
    int off = placementOff() && !row->fixed;
    *core = off ? row->oldCore : row->core;
    *priority = off ? row->oldPriority : row->priority;
    snprintf(from, fromSize, "%s", off ? "before the table (THREAD_PLACEMENT=0)" : "table");
    if (row->fixed)
        return;
    char name[64];
    snprintf(name, sizeof(name), "THREAD_CORE_%s", row->key);
    if (parseCore(getenv(name), core) || (row->oldCoreSwitch && parseCore(getenv(row->oldCoreSwitch), core)))
        snprintf(from, fromSize, "%s", getenv(name) ? name : row->oldCoreSwitch);
    snprintf(name, sizeof(name), "THREAD_PRIORITY_%s", row->key);
    const char* setBy = NULL;
    if (parsePriority(getenv(name), priority))
        setBy = name;
    else if (row->oldPrioritySwitch && parsePriority(getenv(row->oldPrioritySwitch), priority))
        setBy = row->oldPrioritySwitch;
    if (setBy) {
        size_t used = strlen(from);
        if (!strcmp(from, "table") || !strncmp(from, "before", 6))
            used = 0;
        snprintf(from + used, fromSize - used, "%s%s", used ? " and " : "", setBy);
    }
}

int wiiu_thread_place(const char* key, int* core, int* priority)
{
    const struct row* row = find(key);
    if (!row)
        return 0;
    char from[96];
    place(row, core, priority, from, sizeof(from));
    return 1;
}

unsigned wiiu_thread_affinity(int core)
{
#ifdef __WIIU__
    switch (core) {
    case 0:
        return OS_THREAD_ATTRIB_AFFINITY_CPU0;
    case 1:
        return OS_THREAD_ATTRIB_AFFINITY_CPU1;
    case 2:
        return OS_THREAD_ATTRIB_AFFINITY_CPU2;
    case WIIU_CORE_INHERIT:
        return 0;
    default:
        return OS_THREAD_ATTRIB_AFFINITY_ANY;
    }
#else
    (void)core;
    return 0;
#endif
}

static const char* coreText(int core, char* text, size_t size)
{
    if (core == WIIU_CORE_ANY)
        return "any";
    if (core == WIIU_CORE_INHERIT)
        return "the creator's";
    snprintf(text, size, "%d", core);
    return text;
}

static int reported;

void wiiu_threads_report(void)
{
    if (reported)
        return;
    reported = 1;
    report("threads: placement %s, %u rows\n", placementOff() ? "off (THREAD_PLACEMENT=0)" : "on", (unsigned)ROWS);
    for (size_t i = 0; i < ROWS; ++i) {
        const struct row* row = &rows[i];
        int core, priority;
        char from[96], coreBuffer[8], oldCoreBuffer[8];
        place(row, &core, &priority, from, sizeof(from));
        report("threads: %s \"%s\" core %s priority %d, %s%s, was core %s priority %d\n", row->key, row->names,
            coreText(core, coreBuffer, sizeof(coreBuffer)), priority, from, row->fixed ? ", fixed" : "",
            coreText(row->oldCore, oldCoreBuffer, sizeof(oldCoreBuffer)), row->oldPriority);
    }
}

// A plain word on its own 64 bytes: one writer, and a torn read can't happen on a 32-bit load.
static volatile uint32_t lastPicture[16] __attribute__((aligned(64)));

void wiiu_threads_video_picture(void)
{
    uint32_t now = nowMs();
    // 0 means no picture yet.
    lastPicture[0] = now ? now : 1;
}

int wiiu_threads_video_playing(void)
{
    uint32_t last = lastPicture[0];
    return last && (int32_t)(nowMs() - last) < VIDEO_HOLD_MS;
}
