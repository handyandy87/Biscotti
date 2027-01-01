/*
 * diag.c and env.c on the Mac: the stamp and level on each line, the t0 and SD health lines, the
 * previous log and its rotation, the crash write, the stamped record write, the fault text, the
 * env reader's counts, long lines and unknown names, the level filter, and the page console's
 * modes, cap and address cutting.
 */

#include "wiiucompat.h"

#include <pthread.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/stat.h>
#include <sys/statvfs.h>
#include <sys/time.h>
#include <sys/wait.h>
#include <unistd.h>

static int failures;
int wiiu_diag_writer_note(const char* text);

#define CHECK(condition, ...)                          \
    do {                                               \
        if (!(condition)) {                            \
            fprintf(stderr, "FAIL %s:%d: ", __FILE__, __LINE__); \
            fprintf(stderr, __VA_ARGS__);              \
            fputc('\n', stderr);                       \
            ++failures;                                \
        }                                              \
    } while (0)

static char directory[256];

static char* readFile(const char* path)
{
    FILE* file = fopen(path, "rb");
    if (!file)
        return NULL;
    fseek(file, 0, SEEK_END);
    long size = ftell(file);
    fseek(file, 0, SEEK_SET);
    char* data = malloc(size + 1);
    size_t got = fread(data, 1, size, file);
    data[got] = 0;
    fclose(file);
    return data;
}

static char* readIn(const char* name)
{
    char path[512];
    snprintf(path, sizeof(path), "%s/%s", directory, name);
    return readFile(path);
}

// Whether every line of text starts with "[sec.ms] L ".
static int stamped(const char* text)
{
    int lines = 0;
    for (const char* at = text; *at; ++lines) {
        unsigned seconds, millis;
        char level;
        int used = 0;
        if (sscanf(at, "[%u.%03u] %c %n", &seconds, &millis, &level, &used) != 3 || !used || !strchr("EWID", level))
            return 0;
        at = strchr(at, '\n');
        if (!at)
            return 0;
        ++at;
    }
    return lines > 0;
}

static void testFormat(void)
{
    char out[64];
    size_t length = wiiu_diag_format(out, sizeof(out), 12345, WIIU_LOG_WARN, "hello");
    CHECK(!strcmp(out, "[12.345] W hello\n") && length == strlen(out), "format gave %s", out);
    wiiu_diag_format(out, sizeof(out), 7, WIIU_LOG_ERROR, "x");
    CHECK(!strcmp(out, "[0.007] E x\n"), "format gave %s", out);
    length = wiiu_diag_format(out, 24, 1000, WIIU_LOG_INFO, "0123456789012345678901234567890");
    CHECK(out[length - 1] == '\n' && !strcmp(out + length - 4, "...\n"), "a long line wasn't cut with dots: %s", out);
    memset(out, 'Z', sizeof(out));
    length = wiiu_diag_format(out, 11, 7, WIIU_LOG_INFO, "x");
    CHECK(length == 0 && out[11] == 'Z' && out[12] == 'Z', "a buffer with no room for the line was written past: %zu", length);
    printf("format: stamp, level letter, cut with dots\n");
}

static void testLog(void)
{
    char path[512], prev[512];
    snprintf(path, sizeof(path), "%s/log.txt", directory);
    snprintf(prev, sizeof(prev), "%s/log.prev.txt", directory);
    FILE* old = fopen(path, "wb");
    fputs("last run\n", old);
    fclose(old);

    wiiu_diag_start("testapp", directory);
    wiiu_diag_line(WIIU_LOG_INFO, "plain %d", 1);
    wiiu_diag_line(WIIU_LOG_WARN, "careful");
    wiiu_diag_line(WIIU_LOG_ERROR, "broken");
    wiiu_diag_stop();

    char* text = readIn("log.txt");
    CHECK(text && stamped(text), "log.txt lines aren't all stamped:\n%s", text ? text : "(none)");
    CHECK(text && strstr(text, "log: t0 is console uptime ") && strstr(text, "local time "), "no t0 line");
    CHECK(text && strstr(text, "] I sd: writable\n"), "no SD health line");
    CHECK(text && !strstr(text, " MiB free"), "the start asked for the SD free space, which holds up every SD call for seconds");
    CHECK(text && strstr(text, "] I plain 1\n") && strstr(text, "] W careful\n") && strstr(text, "] E broken\n"), "levels wrong");
    free(text);
    text = readIn("log.prev.txt");
    CHECK(text && !strcmp(text, "last run\n"), "log.prev.txt has %s", text ? text : "nothing");
    free(text);
    (void)prev;
    printf("log: t0 line, SD health line, stamps, levels, previous log\n");
}

static void testCrash(void)
{
    wiiu_diag_start("testapp", directory);
    wiiu_diag_line(WIIU_LOG_INFO, "before the crash");
    static const char trace[] = "abort called from 0x01020304\n  from 0x0a0b0c0d\n";
    wiiu_diag_crash(trace, sizeof(trace) - 1);
    // No stop: the file has to be whole already.
    char* text = readIn("log.txt");
    CHECK(text && strstr(text, "before the crash\n") && strstr(text, "] E abort called from 0x01020304\n  from 0x0a0b0c0d\n"),
        "crash trace missing:\n%s", text ? text : "(none)");
    CHECK(text && strstr(text, "before the crash") < strstr(text, "abort called"), "crash lines out of order");
    free(text);
    wiiu_diag_stop();
    printf("crash: pending lines then the stamped trace, on disk without a stop\n");
}


static void testNow(void)
{
    wiiu_diag_start("testapp", directory);
    wiiu_diag_line(WIIU_LOG_INFO, "before the record");
    static const char record[] = "watchdog from core 0: Engine on core 1 stopped 12000 ms ago\nwatchdog from core 0: thread Main: state 2";
    wiiu_diag_now(WIIU_LOG_WARN, record, sizeof(record) - 1);
    char* text = readIn("log.txt");
    CHECK(text && strstr(text, "] W watchdog from core 0: Engine on core 1 stopped 12000 ms ago\n["), "first record line missing:\n%s",
        text ? text : "(none)");
    CHECK(text && strstr(text, "] W watchdog from core 0: thread Main: state 2\n"), "second record line not stamped:\n%s", text ? text : "(none)");
    CHECK(text && strstr(text, "before the record") < strstr(text, "watchdog"), "record lines out of order");
    free(text);
    wiiu_diag_stop();
    printf("now: pending lines, then each record line stamped, on disk without a stop\n");
}

// A stack of three frames at 0x1000 in a fake memory, the way PowerPC's ABI lays them out.
static uint32_t fakeStack[64];

static int readFake(uint32_t address, uint32_t* value, void* context)
{
    (void)context;
    if (address < 0x1000 || address + 4 > 0x1000 + sizeof(fakeStack))
        return 0;
    *value = fakeStack[(address - 0x1000) / 4];
    return 1;
}

static void testCrashText(void)
{
    memset(fakeStack, 0, sizeof(fakeStack));
    // sp 0x1000 -> 0x1020 -> 0x1040 -> 0x1080, which is outside the stack and ends the walk.
    fakeStack[0] = 0x1020;
    fakeStack[8] = 0x1040;
    fakeStack[9] = 0x02001234;
    fakeStack[16] = 0x10f0;
    fakeStack[17] = 0x02005678;
    struct wiiu_crash_info info;
    memset(&info, 0, sizeof(info));
    info.type = WIIU_CRASH_DSI;
    info.thread = "Engine";
    info.core = 1;
    for (int index = 0; index < 32; ++index)
        info.gpr[index] = 0x100 + index;
    info.gpr[1] = 0x1000;
    info.pc = 0x0200aaaa;
    info.lr = 0x0200bbbb;
    info.dar = 0;
    info.dsisr = 0x42000000;
    info.msr = 0xb032;
    info.stackLow = 0x1000;
    info.stackHigh = 0x1080;
    char text[3072];
    size_t length = wiiu_crash_text(text, sizeof(text), &info, readFake, NULL);
    CHECK(length == strlen(text), "length %zu, text %zu", length, strlen(text));
    CHECK(strstr(text, "DSI (bad data address) on thread Engine, core 1: pc 0x0200aaaa, lr 0x0200bbbb, dar 0x00000000, dsisr 0x42000000, "
                       "sp 0x00001000, msr 0x0000b032\n") == text,
        "head line:\n%s", text);
    CHECK(strstr(text, "\n  r0  00000100 00001000 00000102"), "r0 row:\n%s", text);
    CHECK(strstr(text, "\n  r24 00000118 00000119"), "r24 row:\n%s", text);
    CHECK(strstr(text, "  from 02001234\n  from 02005678\n") && !strstr(text, "from 00000000"), "walk:\n%s", text);
    CHECK(!strstr(text, "interrupts were off"), "msr has EE on");

    info.type = WIIU_CRASH_PROGRAM;
    info.msr = 0x20000;
    info.gpr[1] = 0x5000;
    length = wiiu_crash_text(text, sizeof(text), &info, readFake, NULL);
    CHECK(strstr(text, "program exception (trap) on thread Engine") == text && !strstr(text, "dar"), "program head:\n%s", text);
    CHECK(strstr(text, "interrupts were off") && strstr(text, "  no stack to walk\n"), "unmapped sp:\n%s", text);

    // A loop in the frames ends the walk too.
    info.gpr[1] = 0x1000;
    fakeStack[8] = 0x1000;
    length = wiiu_crash_text(text, sizeof(text), &info, readFake, NULL);
    CHECK(strstr(text, "  from ") && !strstr(strstr(text, "  from ") + 1, "  from "), "a looping stack gave more than one frame:\n%s", text);

    // Cut to fit, and still ended.
    char small[64];
    length = wiiu_crash_text(small, sizeof(small), &info, readFake, NULL);
    CHECK(length == sizeof(small) - 1 && small[length] == 0, "small buffer: %zu", length);
    printf("crash text: head line, registers, walk ends outside the stack, on a loop and on an unmapped sp, cut to fit\n");
}

static void testEnv(void)
{
    wiiu_diag_start("testapp", directory);
    // Names in variables, so the env docs check doesn't count them as switches the code reads.
    const char* madeUp = "TOTALLY_MADE_UP";
    const char* lastLine = "LAST_LINE";
    unsetenv("WIIU_SD_WRITER");
    unsetenv("AUDIO_AX_CORE");
    char big[1500];
    memset(big, 'a', sizeof(big) - 1);
    big[sizeof(big) - 1] = 0;
    char text[4096];
    snprintf(text, sizeof(text),
        "# comment\n"
        "\n"
        "WIIU_SD_WRITER=1 # on\n"
        "AUDIO_AX_CORE=2\r\n"
        "AUDIO_AX_COER=1\n"
        "JSC_useJIT=0\n"
        "TOTALLY_MADE_UP=%s\n"
        "SPACED = yes\n"
        "no equals sign\n"
        "SOME_TOKEN=abc123\n"
        "api_session=zz9\n"
        "LONG_NOTE=bbbbbbbbbbbbbbbbbbbbbbbbbbbbbbbbbbbbbbbb\n"
        "LAST_LINE=1",
        big);
    int applied = wiiu_env_apply(text, strlen(text));
    CHECK(applied == 9, "applied %d lines", applied);
    CHECK(getenv("WIIU_SD_WRITER") && !strcmp(getenv("WIIU_SD_WRITER"), "1"), "comment after the value kept");
    CHECK(getenv("AUDIO_AX_CORE") && !strcmp(getenv("AUDIO_AX_CORE"), "2"), "CRLF line not trimmed");
    CHECK(getenv("SPACED") && !strcmp(getenv("SPACED"), "yes"), "blanks around = not trimmed");
    CHECK(!getenv(madeUp), "a long line was set");
    CHECK(getenv(lastLine) && !strcmp(getenv(lastLine), "1"), "the line after a long one was lost");
    wiiu_diag_stop();

    char* log = readIn("log.txt");
    CHECK(log && strstr(log, "] I AUDIO_AX_CORE=2\n"), "env line not logged");
    CHECK(log && strstr(log, "] W env: AUDIO_AX_COER isn't read anywhere, did you mean AUDIO_AX_CORE?"), "typo not flagged");
    CHECK(log && strstr(log, "] W env: SPACED isn't read anywhere"), "unknown name not flagged");
    CHECK(log && !strstr(log, "JSC_useJIT isn't"), "a JSC_ name was flagged");
    CHECK(log && strstr(log, "SOME_TOKEN=<6 chars>") && !strstr(log, "abc123"), "a token value was logged");
    CHECK(log && strstr(log, "api_session=<3 chars>") && !strstr(log, "zz9"), "a lowercase session value was logged");
    CHECK(log && strstr(log, "LONG_NOTE=<40 chars>"), "a long value was logged whole");
    CHECK(log && strstr(log, "] W env: line 7 is 1515 bytes, over the 1023"), "long line not reported:\n%s", log ? log : "");
    CHECK(log && strstr(log, "] I env: 10 lines, 6 unknown, 1 equal to the default\n"), "summary wrong:\n%s", log ? log : "");
    free(log);

    char shown[128];
    wiiu_env_logged("HOST_MAP", "a=b", shown, sizeof(shown));
    CHECK(!strcmp(shown, "HOST_MAP=a=b"), "a plain line was changed: %s", shown);
    wiiu_env_logged("Oauth_Token", "abc123", shown, sizeof(shown));
    CHECK(!strcmp(shown, "Oauth_Token=<6 chars>"), "a secret line was shown: %s", shown);
    wiiu_env_logged("http_proxy", "http://u:p@proxy:8080", shown, sizeof(shown));
    CHECK(!strcmp(shown, "http_proxy=http://<hidden>@proxy:8080"), "a proxy password was shown: %s", shown);
    wiiu_env_logged("HTTPS_PROXY", "me:pw@me@10.0.0.2:3128/x@y", shown, sizeof(shown));
    CHECK(!strcmp(shown, "HTTPS_PROXY=<hidden>@y"), "a schemeless proxy password was shown: %s", shown);
    wiiu_env_logged("WEBKIT_PROXY", "http://proxy:8080/a@b", shown, sizeof(shown));
    CHECK(!strcmp(shown, "WEBKIT_PROXY=http://<hidden>@b"), "an @ in a proxy path wasn't hidden: %s", shown);
    const char* marks[] = { "?", "/", "#" };
    for (size_t i = 0; i < sizeof(marks) / sizeof(marks[0]); ++i) {
        char value[64];
        snprintf(value, sizeof(value), "http://user:pa%sss@proxy.example", marks[i]);
        wiiu_env_logged("http_proxy", value, shown, sizeof(shown));
        CHECK(!strcmp(shown, "http_proxy=http://<hidden>@proxy.example"), "a password with %s was shown: %s", marks[i], shown);
    }
    CHECK(wiiu_env_known("WIIU_SD_WRITER") && !wiiu_env_known("WIIU_SD_WRITTER"), "known names wrong");
    CHECK(wiiu_env_read("/no/such/env.txt") == -1, "a missing file wasn't reported");
    printf("env: counts, long line skipped, typo with a suggestion, token hidden, comments and CRLF\n");
}

static unsigned countOf(const char* text, const char* needle)
{
    unsigned count = 0;
    for (const char* at = text; (at = strstr(at, needle)); at += strlen(needle))
        ++count;
    return count;
}

static void testLevels(void)
{
    CHECK(wiiu_diag_level() == WIIU_LOG_DEBUG, "the default keeps less than everything");
    CHECK(wiiu_diag_level_from_name("Warning") == WIIU_LOG_WARN && wiiu_diag_level_from_name("warn") == WIIU_LOG_WARN, "warning names");
    CHECK(wiiu_diag_level_from_name("ERROR") == WIIU_LOG_ERROR && wiiu_diag_level_from_name("info") == WIIU_LOG_INFO, "level names");
    CHECK(wiiu_diag_level_from_name("loud") == -1 && wiiu_diag_level_from_name("") == -1 && wiiu_diag_level_from_name(NULL) == -1, "bad names");

    wiiu_diag_start("testapp", directory);
    wiiu_diag_line(WIIU_LOG_DEBUG, "debug kept");
    wiiu_diag_set_level(WIIU_LOG_WARN);
    wiiu_diag_line(WIIU_LOG_DEBUG, "debug dropped");
    wiiu_diag_line(WIIU_LOG_INFO, "info dropped");
    wiiu_diag_line(WIIU_LOG_WARN, "warning kept");
    wiiu_diag_line(WIIU_LOG_ERROR, "error kept");
    wiiu_diag_set_level(99);
    CHECK(wiiu_diag_level() == WIIU_LOG_DEBUG, "a level past debug wasn't clamped");
    wiiu_diag_set_level(-5);
    CHECK(wiiu_diag_level() == WIIU_LOG_ERROR, "a level below error wasn't clamped");
    wiiu_diag_line(WIIU_LOG_WARN, "warning dropped at error");
    wiiu_diag_set_level(WIIU_LOG_INFO);
    wiiu_diag_line(WIIU_LOG_DEBUG, "debug dropped at info");
    wiiu_diag_line(WIIU_LOG_INFO, "info kept");
    wiiu_diag_set_level(WIIU_LOG_DEBUG);
    wiiu_diag_stop();

    char* text = readIn("log.txt");
    CHECK(text && stamped(text), "levels: lines not stamped");
    CHECK(text && strstr(text, "] D debug kept\n") && strstr(text, "] W warning kept\n") && strstr(text, "] E error kept\n")
            && strstr(text, "] I info kept\n"),
        "levels: a kept line is missing:\n%s", text ? text : "(none)");
    CHECK(text && !strstr(text, "dropped"), "levels: a line below the level got through:\n%s", text ? text : "(none)");
    free(text);
    printf("levels: names, clamping, lines below the level dropped from log.txt\n");
}

static void testRotation(void)
{
    char path[512];
    snprintf(path, sizeof(path), "%s/log.txt", directory);
    unlink(path);
    snprintf(path, sizeof(path), "%s/log.prev.txt", directory);
    unlink(path);
    for (int run = 1; run <= 3; ++run) {
        wiiu_diag_start("testapp", directory);
        wiiu_diag_line(WIIU_LOG_INFO, "this is run %d", run);
        wiiu_diag_stop();
    }
    char* now = readIn("log.txt");
    char* prev = readIn("log.prev.txt");
    CHECK(now && strstr(now, "this is run 3\n") && !strstr(now, "run 2"), "log.txt isn't the third run:\n%s", now ? now : "(none)");
    CHECK(prev && strstr(prev, "this is run 2\n") && !strstr(prev, "run 1") && !strstr(prev, "run 3"), "log.prev.txt isn't the second run:\n%s",
        prev ? prev : "(none)");
    free(now);
    free(prev);
    printf("rotation: three runs leave the third in log.txt and the second in log.prev.txt\n");
}

static void testAddresses(void)
{
    char out[256];
    wiiu_diag_cut_addresses(out, sizeof(out), "see https://user:pw@host.example/path?api_key=SECRET#frag and ftp://a.b/c.");
    CHECK(!strcmp(out, "see https://host.example/path?... and ftp://a.b/c."), "cut gave: %s", out);
    wiiu_diag_cut_addresses(out, sizeof(out), "https://h/a#top then http://h2?q=1");
    CHECK(!strcmp(out, "https://h/a#... then http://h2?..."), "cut gave: %s", out);
    wiiu_diag_cut_addresses(out, sizeof(out), "mail me at a@b.c, no scheme");
    CHECK(!strcmp(out, "mail me at a@b.c, no scheme"), "plain text changed: %s", out);
    wiiu_diag_cut_addresses(out, sizeof(out), "http://h?mail=a@b is a query, not a user");
    CHECK(!strcmp(out, "http://h?... is a query, not a user"), "cut gave: %s", out);
    char small[12];
    size_t length = wiiu_diag_cut_addresses(small, sizeof(small), "https://example.org/a/long/path?x=1");
    CHECK(length == strlen(small) && length == sizeof(small) - 1, "a short buffer: %zu", length);
    CHECK(wiiu_diag_cut_addresses(out, 0, "x") == 0, "a zero-size buffer");
    printf("addresses: user and password, query and fragment cut; plain text left alone; short buffers\n");
}

static void testConsole(void)
{
    wiiu_diag_set_console(1);
    wiiu_diag_start("testapp", directory);
    wiiu_diag_console(WIIU_LOG_INFO, "https://x.example/app.js?token=abc", 12, "plain log line");
    wiiu_diag_console(WIIU_LOG_WARN, "https://x.example/app.js", 13, "a warning for https://u:p@y.example/z?k=v");
    wiiu_diag_console(WIIU_LOG_ERROR, "", 0, "an error without a source");
    wiiu_diag_console(WIIU_LOG_DEBUG, "s.js", 1, "debug line");
    wiiu_diag_stop();
    char* text = readIn("log.txt");
    CHECK(text && !strstr(text, "plain log line") && !strstr(text, "debug line"), "mode 1 put an info or debug line in log.txt:\n%s", text ? text : "");
    CHECK(text && strstr(text, "] W console https://x.example/app.js:13 a warning for https://y.example/z?...\n"), "warning line wrong:\n%s", text ? text : "");
    CHECK(text && strstr(text, "] E console: an error without a source\n"), "error line wrong");
    CHECK(text && !strstr(text, "token=") && !strstr(text, "u:p"), "an address wasn't cut");
    free(text);

    wiiu_diag_set_console(2);
    wiiu_diag_start("testapp", directory);
    wiiu_diag_console(WIIU_LOG_INFO, "a.js", 5, "now in the file");
    wiiu_diag_stop();
    text = readIn("log.txt");
    CHECK(text && strstr(text, "] I console a.js:5 now in the file\n"), "mode 2 left an info line out");
    free(text);

    wiiu_diag_set_console(0);
    wiiu_diag_start("testapp", directory);
    wiiu_diag_console(WIIU_LOG_ERROR, "a.js", 5, "off");
    wiiu_diag_stop();
    text = readIn("log.txt");
    CHECK(text && !strstr(text, "console a.js"), "mode 0 wrote a line");
    free(text);

    wiiu_diag_set_console(1);
    wiiu_diag_set_level(WIIU_LOG_ERROR);
    wiiu_diag_start("testapp", directory);
    wiiu_diag_console(WIIU_LOG_WARN, "a.js", 5, "below the level");
    wiiu_diag_console(WIIU_LOG_ERROR, "a.js", 6, "at the level");
    wiiu_diag_stop();
    wiiu_diag_set_level(WIIU_LOG_DEBUG);
    text = readIn("log.txt");
    CHECK(text && !strstr(text, "below the level") && strstr(text, "at the level"), "the level didn't apply to the console");
    free(text);
    printf("console: modes 0, 1 and 2, addresses cut, no source, the level applies\n");
}

static void testConsoleCap(void)
{
    // The count is per run of the program, so this has to be the last test that writes console lines to the file.
    wiiu_diag_set_console(2);
    wiiu_diag_start("testapp", directory);
    for (int i = 0; i < 500; ++i)
        wiiu_diag_console(WIIU_LOG_ERROR, "loop.js", 1, "again");
    wiiu_diag_line(WIIU_LOG_INFO, "after the flood");
    wiiu_diag_stop();
    wiiu_diag_set_console(1);
    char* text = readIn("log.txt");
    CHECK(text && stamped(text), "cap: lines not stamped");
    // The earlier tests wrote a few console lines of their own, so the file holds the cap less those.
    unsigned lines = text ? countOf(text, "console loop.js:1 again\n") : 0;
    CHECK(lines > 150 && lines < 200, "cap: %u flood lines in log.txt", lines);
    CHECK(text && countOf(text, "has its share of the page's lines") == 1, "cap: the notice isn't there exactly once");
    CHECK(text && strstr(text, "] I after the flood\n"), "cap: other lines were lost");
    free(text);
    printf("console cap: 500 messages leave at most 200 in log.txt, one notice, other lines untouched\n");
}

static void testSpaceOnRequest(void)
{
    const char* space = "LOG_SD_SPACE";
    unsetenv(space);
    wiiu_diag_start("testapp", directory);
    wiiu_diag_apply_env();
    wiiu_writer_start();
    wiiu_writer_flush();
    wiiu_diag_stop();
    char* text = readIn("log.txt");
    CHECK(text && !strstr(text, " MiB free"), "free space logged with no LOG_SD_SPACE:\n%s", text ? text : "");
    free(text);
    setenv(space, "1", 1);
    unsigned keepDelay = wiiu_diag_space_delay_ms;
    wiiu_diag_space_delay_ms = 50;
    wiiu_diag_start("testapp", directory);
    wiiu_diag_apply_env();
    usleep(300000);
    wiiu_diag_space_delay_ms = keepDelay;
    wiiu_writer_flush();
    wiiu_diag_stop();
    unsetenv(space);
    text = readIn("log.txt");
    CHECK(text && strstr(text, "] I sd: ") && strstr(text, " MiB free\n"), "no free space line with LOG_SD_SPACE=1:\n%s", text ? text : "");
    free(text);
    printf("sd space: not at start, logged with LOG_SD_SPACE=1\n");
}

static void testEnvLevels(void)
{
    const char* level = "LOG_LEVEL";
    const char* mode = "CONSOLE_LOG";
    setenv(level, "warning", 1);
    setenv(mode, "2", 1);
    wiiu_diag_start("testapp", directory);
    wiiu_diag_apply_env();
    CHECK(wiiu_diag_level() == WIIU_LOG_WARN && wiiu_diag_console_mode() == 2, "env not applied");
    setenv(level, "loud", 1);
    setenv(mode, "7", 1);
    wiiu_diag_apply_env();
    CHECK(wiiu_diag_level() == WIIU_LOG_WARN && wiiu_diag_console_mode() == 2, "a bad value changed the settings");
    unsetenv(level);
    unsetenv(mode);
    wiiu_diag_set_level(WIIU_LOG_DEBUG);
    wiiu_diag_set_console(1);
    wiiu_diag_stop();
    char* text = readIn("log.txt");
    CHECK(text && strstr(text, "] I log: keeping warning and above, page console to both, LOG_MAX_KB=0"), "no settings line:\n%s", text ? text : "");
    CHECK(text && strstr(text, "] W log: LOG_LEVEL=loud isn't error, warning, info or debug, so it stays warning\n"), "no bad level line");
    CHECK(text && strstr(text, "] W log: CONSOLE_LOG=7 isn't 0, 1 or 2, so it stays 2\n"), "no bad console line");
    free(text);
    printf("env: LOG_LEVEL and CONSOLE_LOG applied, bad values warned and ignored\n");
}

static void* floodLog(void* context)
{
    (void)context;
    for (int i = 0; i < 1000; ++i)
        wiiu_diag_line(WIIU_LOG_WARN, "flood line %d: enough text to fill the log", i);
    return NULL;
}

static void testFileCap(void)
{
    CHECK(wiiu_diag_max_kb() == 0, "the shared default isn't unlimited");
    wiiu_diag_set_level(WIIU_LOG_WARN);
    wiiu_diag_set_max_kb(1024);
    wiiu_diag_start("testapp", directory);
    static const char capped[] = "LOG_MAX_KB=1\n";
    wiiu_env_apply(capped, sizeof(capped) - 1);
    CHECK(wiiu_diag_max_kb() == 1, "a positive LOG_MAX_KB didn't override the app default");
    wiiu_diag_line(WIIU_LOG_INFO, "quiet info dropped");
    wiiu_diag_now(WIIU_LOG_INFO, "quiet immediate info dropped", 28);
    pthread_t threads[4];
    for (unsigned i = 0; i < 4; ++i)
        pthread_create(&threads[i], NULL, floodLog, NULL);
    for (unsigned i = 0; i < 4; ++i)
        pthread_join(threads[i], NULL);
    wiiu_diag_console(WIIU_LOG_ERROR, "capped.js", 1, "console after byte cap");
    wiiu_diag_writer_note("sd failure note after byte cap\n");
    wiiu_writer_flush();
    char* text = readIn("log.txt");
    CHECK(text && strlen(text) <= 1024 && countOf(text, "reached its byte cap") == 1, "cap size or notice wrong");
    CHECK(text && strstr(text, "log: t0") && strstr(text, "sd: writable") && !strstr(text, "quiet info") && !strstr(text, "quiet immediate"), "quiet startup lines wrong");
    CHECK(text && !strstr(text, "console after byte cap") && !strstr(text, "sd failure note after byte cap"), "console or writer bypassed byte cap");
    free(text);
    static const char trace[] = "abort called after cap\n"
        "  from 0x01020304\n  from 0x01020304\n  from 0x01020304\n  from 0x01020304\n"
        "  from 0x01020304\n  from 0x01020304\n  from 0x01020304\n  from 0x01020304\n"
        "  from 0x01020304\n  from 0x01020304\n  from 0x01020304\n  from 0x01020304\n";
    wiiu_diag_crash(trace, sizeof(trace) - 1);
    wiiu_diag_now(WIIU_LOG_WARN, "watchdog after cap", 18);
    text = readIn("log.txt");
    CHECK(text && strlen(text) > 1024 && strstr(text, trace) && !strstr(text, "watchdog after cap"), "crash trace lost or watchdog bypassed cap");
    free(text);
    wiiu_diag_stop();

    wiiu_diag_start("testapp", directory);
    wiiu_diag_line(WIIU_LOG_WARN, "next run has a fresh budget");
    const char* max = "LOG_MAX_KB";
    const char* bad[] = { "bad", "-1", "", "1kb", " 1", "999999999999999999999999999999" };
    for (unsigned i = 0; i < sizeof(bad) / sizeof(bad[0]); ++i) {
        setenv(max, bad[i], 1);
        wiiu_diag_apply_env();
        CHECK(wiiu_diag_max_kb() == 1, "bad LOG_MAX_KB changed the setting: %s", bad[i]);
    }
    wiiu_diag_stop();
    text = readIn("log.txt");
    CHECK(text && strstr(text, "next run has a fresh budget") && strstr(text, "] W log: LOG_MAX_KB=bad isn't"), "reset or invalid-value warning missing");
    free(text);

    wiiu_diag_start("testapp", directory);
    static const char env[] = "LOG_LEVEL=info\nLOG_MAX_KB=0\n";
    wiiu_env_apply(env, sizeof(env) - 1);
    CHECK(wiiu_diag_level() == WIIU_LOG_INFO && wiiu_diag_max_kb() == 0, "env didn't override the app defaults");
    for (int i = 0; i < 1000; ++i)
        wiiu_diag_line(WIIU_LOG_INFO, "unlimited line %d", i);
    wiiu_diag_stop();
    text = readIn("log.txt");
    CHECK(text && strlen(text) > 1024 && !strstr(text, "reached its byte cap") && strstr(text, "unlimited line 999"), "LOG_MAX_KB=0 still capped");
    CHECK(text && strstr(text, "] W LOG_LEVEL=info\n") && strstr(text, "] W LOG_MAX_KB=0\n") && strstr(text, "] W env: 2 lines"), "quiet env values or summary lost");
    free(text);
    unsetenv(max);
    unsetenv("LOG_LEVEL");
    wiiu_diag_set_level(WIIU_LOG_DEBUG);

    wiiu_diag_set_max_kb(1);
    wiiu_diag_start("testapp", directory);
    char record[1500];
    memset(record, 'x', sizeof(record));
    wiiu_diag_now(WIIU_LOG_WARN, record, sizeof(record));
    wiiu_diag_line(WIIU_LOG_WARN, "after immediate cap");
    text = readIn("log.txt");
    CHECK(text && strlen(text) <= 1024 && countOf(text, "reached its byte cap") == 1 && !strstr(text, "after immediate cap"),
        "immediate cap notice wasn't written at once inside the budget");
    free(text);
    wiiu_diag_stop();
    wiiu_diag_set_max_kb(0);
    CHECK(wiiu_env_known("LOG_MAX_KB"), "LOG_MAX_KB isn't in the env names table");
    printf("file cap: concurrent flood, one notice inside budget, direct traces after cap, reset, invalid values, env override and unlimited\n");
}

// statvfs stands in for the console's free space count, which took 12 s on the first ask after a boot.
static volatile int spaceCalls;
static unsigned spaceDelayUs;
static volatile int spaceDone;

int statvfs(const char* path, struct statvfs* buffer)
{
    (void)path;
    ++spaceCalls;
    usleep(spaceDelayUs);
    spaceDone = 1;
    memset(buffer, 0, sizeof(*buffer));
    buffer->f_frsize = 4096;
    buffer->f_bavail = 3 * 1024 * 256;
    return 0;
}

static uint64_t clockMs(void)
{
    struct timeval now;
    gettimeofday(&now, NULL);
    return (uint64_t)now.tv_sec * 1000 + now.tv_usec / 1000;
}

// The free space count stays out of the start: starting the log doesn't ask for it, the app's own file
// calls and log lines go on while it runs, and the line lands in log.txt when it's done. The delay and
// the count take 4 s each and the limits are 3 s, so a slow machine passes and a wait for either fails.
static void testSlowSpace(void)
{
    pid_t child = fork();
    if (!child) {
        int ok = 1;
        wiiu_diag_space_delay_ms = 4000;
        spaceDelayUs = 4000000;
        setenv("LOG_SD_SPACE", "1", 1);
        wiiu_writer_start();
        uint64_t begin = clockMs();
        wiiu_diag_start("testapp", directory);
        wiiu_diag_apply_env();
        char made[600];
        snprintf(made, sizeof(made), "%s/engine-data", directory);
        mkdir(made, 0777);
        wiiu_diag_line(WIIU_LOG_INFO, "engine up");
        ok = ok && clockMs() - begin < 3000 && !spaceCalls;
        uint64_t waited = clockMs();
        while (spaceCalls < 1 && clockMs() - waited < 20000)
            usleep(5000);
        ok = ok && spaceCalls == 1 && clockMs() - begin >= 4000;
        // The count is running now, and the log line from this thread doesn't wait for it.
        uint64_t before = clockMs();
        wiiu_diag_line(WIIU_LOG_INFO, "while it counts");
        mkdir(made, 0777);
        ok = ok && clockMs() - before < 3000;
        waited = clockMs();
        while (!spaceDone && clockMs() - waited < 20000)
            usleep(5000);
        usleep(1000000);
        wiiu_diag_stop();
        char* text = readIn("log.txt");
        ok = ok && text && strstr(text, "] I sd: 3072 MiB free\n") && strstr(text, "while it counts");
        _exit(ok ? 0 : 1);
    }
    int status = 0;
    waitpid(child, &status, 0);
    CHECK(WIFEXITED(status) && !WEXITSTATUS(status), "the free space count held up the start or never landed");
    printf("space: a 4 s count starts after the delay, doesn't hold the start or the log, and lands in log.txt\n");
}

static void testWriterCap(void)
{
    wiiu_diag_set_max_kb(1);
    wiiu_diag_start("testapp", directory);
    floodLog(NULL);
    char otherPath[512], failedPath[512];
    snprintf(otherPath, sizeof(otherPath), "%s/other.txt", directory);
    snprintf(failedPath, sizeof(failedPath), "%s/missing/save.txt", directory);
    int other = wiiu_log_open(otherPath);
    wiiu_log_write(other, "other log\n", 10);
    wiiu_writer_save(failedPath, "x", 1);
    uint64_t began = clockMs();
    char* text = NULL;
    do {
        free(text);
        usleep(100000);
        wiiu_writer_flush();
        text = readFile(otherPath);
    } while ((!text || !strstr(text, "log writes failed so far")) && clockMs() - began < 12000);
    CHECK(text && strstr(text, "log writes failed so far"), "writer failure counts didn't reach its other log");
    free(text);
    wiiu_log_close(other);
    wiiu_diag_stop();
    wiiu_diag_set_max_kb(0);
    text = readIn("log.txt");
    CHECK(text && strlen(text) <= 1024 && countOf(text, "reached its byte cap") == 1 && !strstr(text, "log writes failed so far"),
        "the writer's failure counts bypassed the shared cap");
    free(text);
    printf("writer cap: failure counts stop at the shared budget and still reach other logs\n");
}

int main(void)
{
    snprintf(directory, sizeof(directory), "%s/diag-test-XXXXXX", getenv("TMPDIR") ? getenv("TMPDIR") : "/tmp");
    if (!mkdtemp(directory)) {
        perror("mkdtemp");
        return 1;
    }
    testFormat();
    testLog();
    testCrash();
    testNow();
    testCrashText();
    testEnv();
    testLevels();
    testRotation();
    testAddresses();
    testConsole();
    testEnvLevels();
    testFileCap();
    testConsoleCap();
    testSlowSpace();
    testSpaceOnRequest();
    testWriterCap();
    char command[600];
    snprintf(command, sizeof(command), "rm -rf '%s'", directory);
    if (system(command))
        fprintf(stderr, "couldn't remove %s\n", directory);
    if (failures) {
        fprintf(stderr, "%d failures\n", failures);
        return 1;
    }
    printf("diag-test passed\n");
    return 0;
}
