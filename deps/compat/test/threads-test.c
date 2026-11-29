/*
 * threads.c on the Mac: the table's rows, the environment's switches over them, fixed rows, and
 * how long video counts as playing after a picture.
 */

#include "wiiucompat.h"

#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <unistd.h>

static int failures;

#define CHECK(condition, ...)                          \
    do {                                               \
        if (!(condition)) {                            \
            fprintf(stderr, "FAIL %s:%d: ", __FILE__, __LINE__); \
            fprintf(stderr, __VA_ARGS__);              \
            fputc('\n', stderr);                       \
            ++failures;                                \
        }                                              \
    } while (0)

static void expect(const char* key, int core, int priority)
{
    int gotCore = 99, gotPriority = 99;
    CHECK(wiiu_thread_place(key, &gotCore, &gotPriority), "no row %s", key);
    CHECK(gotCore == core && gotPriority == priority, "%s: core %d priority %d, wanted core %d priority %d", key, gotCore,
        gotPriority, core, priority);
}

int main(void)
{
    int core = 7, priority = 7;
    CHECK(!wiiu_thread_place("NO_SUCH_THREAD", &core, &priority), "a row nobody wrote");
    CHECK(core == 7 && priority == 7, "a missing row changed its arguments");

    expect("DECODE", 2, 15);
    expect("AUDIO", 0, 14);
    expect("WEB_AUDIO", 0, 13);
    expect("NETWORK", 0, 16);
    expect("STORAGE", 0, 16);
    expect("TRACE", 0, 20);
    expect("SOCKET_MEMORY", 2, 16);
    expect("GAMEPAD_LOG", 0, 25);
    expect("WIIMOTE_INPUT", 1, 15);
    expect("WIIMOTE_INFO", 2, 21);
    expect("WIIMOTE_SPEAKER", 0, 13);
    expect("CONNECT_AP", 0, 17);
    expect("CONNECT_CATALOG", 0, 15);
    expect("HEARTBEAT", -1, 1);
    expect("ENGINE", 1, 17);

    setenv("THREAD_CORE_NETWORK", "2", 1);
    setenv("THREAD_PRIORITY_DECODE", "13", 1);
    setenv("THREAD_CORE_TRACE", "inherit", 1);
    setenv("THREAD_CORE_PROBE", "any", 1);
    setenv("THREAD_CORE_STREAM", "3", 1);
    setenv("THREAD_PRIORITY_STREAM", "32", 1);
    expect("NETWORK", 2, 16);
    expect("DECODE", 2, 13);
    expect("TRACE", WIIU_CORE_INHERIT, 20);
    expect("PROBE", WIIU_CORE_ANY, 18);
    expect("STREAM", 0, 18);
    // STORAGE moves on its own, and WEBKIT stays.
    setenv("THREAD_CORE_STORAGE", "2", 1);
    setenv("THREAD_PRIORITY_STORAGE", "21", 1);
    expect("STORAGE", 2, 21);
    expect("WEBKIT", 0, 16);
    unsetenv("THREAD_CORE_STORAGE");
    unsetenv("THREAD_PRIORITY_STORAGE");

    // The older switches, and the new names over them.
    setenv("PLAYER_AUDIO_CORE", "1", 1);
    setenv("PLAYER_STREAM_PRIORITY", "22", 1);
    expect("AUDIO", 1, 14);
    expect("WEB_AUDIO", 1, 13);
    expect("STREAM", 0, 22);
    setenv("THREAD_CORE_AUDIO", "2", 1);
    expect("AUDIO", 2, 14);

    // Fixed rows take nothing from the environment.
    setenv("THREAD_CORE_ENGINE", "0", 1);
    setenv("THREAD_CORE_GAMEPAD_LOG", "2", 1);
    expect("ENGINE", 1, 17);
    expect("GAMEPAD_LOG", 0, 25);

    unsetenv("THREAD_CORE_NETWORK");
    unsetenv("THREAD_PRIORITY_DECODE");
    unsetenv("THREAD_CORE_TRACE");
    unsetenv("THREAD_CORE_PROBE");
    unsetenv("THREAD_CORE_AUDIO");
    unsetenv("PLAYER_AUDIO_CORE");
    unsetenv("PLAYER_STREAM_PRIORITY");
    setenv("THREAD_PLACEMENT", "0", 1);
    expect("NETWORK", WIIU_CORE_ANY, 16);
    expect("STORAGE", WIIU_CORE_ANY, 16);
    expect("TRACE", 2, 20);
    expect("THREAD_WATCH", 2, 12);
    expect("MEMORY", 2, 20);
    expect("SOCKET_MEMORY", WIIU_CORE_ANY, 16);
    expect("GAMEPAD_LOG", 0, 25);
    // A switch for one row still counts with the table off.
    setenv("THREAD_CORE_TRACE", "1", 1);
    expect("TRACE", 1, 20);
    unsetenv("THREAD_CORE_TRACE");
    wiiu_threads_report();
    unsetenv("THREAD_PLACEMENT");

    CHECK(!wiiu_threads_video_playing(), "video before any picture");
    wiiu_threads_video_picture();
    CHECK(wiiu_threads_video_playing(), "no video right after a picture");
    usleep(1200 * 1000);
    CHECK(!wiiu_threads_video_playing(), "video 1.2 s after the last picture");

    if (failures) {
        fprintf(stderr, "threads-test: %d failures\n", failures);
        return 1;
    }
    printf("threads-test: passed\n");
    return 0;
}
