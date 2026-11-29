/*
 * BiscottiLog.h on the Mac: the C++ calls reach log.txt with their levels, the level filter and the
 * name parser, the page console's level map and its lines, and a second start's log.prev.txt.
 */

#include "BiscottiLog.h"
#include "MemoryWatchdog.h"

#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <string>
#include <unistd.h>

static int failures;

#define CHECK(condition, ...)                                        \
    do {                                                             \
        if (!(condition)) {                                          \
            fprintf(stderr, "FAIL %s:%d: ", __FILE__, __LINE__);     \
            fprintf(stderr, __VA_ARGS__);                            \
            fputc('\n', stderr);                                     \
            ++failures;                                              \
        }                                                            \
    } while (0)

static std::string directory;

static void forward(Biscotti::Log::Level level, const char* format, ...)
{
    va_list args;
    va_start(args, format);
    Biscotti::Log::vwrite(level, format, args);
    va_end(args);
}

static std::string readLog(const char* name)
{
    std::string path = directory + "/" + name;
    FILE* file = fopen(path.c_str(), "rb");
    if (!file)
        return "";
    std::string text;
    char buffer[4096];
    size_t got;
    while ((got = fread(buffer, 1, sizeof(buffer), file)) > 0)
        text.append(buffer, got);
    fclose(file);
    return text;
}

static bool has(const std::string& text, const char* needle)
{
    return text.find(needle) != std::string::npos;
}

int main()
{
    std::string base = getenv("TMPDIR") ? getenv("TMPDIR") : "/tmp";
    char pattern[512];
    snprintf(pattern, sizeof(pattern), "%s/biscotti-log-test-XXXXXX", base.c_str());
    if (!mkdtemp(pattern)) {
        perror("mkdtemp");
        return 1;
    }
    directory = pattern;

    using namespace Biscotti;
    CHECK(Log::level() == Log::Level::Debug, "the default level isn't debug");
    CHECK(Log::maxKB() == 0, "the default cap isn't unlimited");
    for (auto level : { Log::Level::Error, Log::Level::Warning, Log::Level::Info, Log::Level::Debug }) {
        Log::setLevel(level);
        bool debug = level == Log::Level::Debug;
        CHECK(!!wiiu_diag_trace_enabled(nullptr) == debug, "unset trace must follow the effective level");
        setenv("KEYBOARD_TRACE", "0", 1);
        CHECK(!wiiu_diag_trace_enabled(getenv("KEYBOARD_TRACE")), "explicit trace off must win at every level");
        setenv("KEYBOARD_TRACE", "1", 1);
        CHECK(wiiu_diag_trace_enabled(getenv("KEYBOARD_TRACE")), "explicit trace on must win at every level");
        auto absent = [](const char*) -> const char* { return nullptr; };
        CHECK(MemoryWatchdogConfig::read(absent, wiiu_diag_trace_enabled(nullptr)).logSeconds == (debug ? 10u : 0u), "memory interval default");
        auto gc = CollectionLogConfig::read(absent, wiiu_diag_trace_enabled(nullptr));
        CHECK(gc.logs(20) == debug && !gc.logs(19), "GC trace default");
        auto breakdown = MemoryBreakdownConfig::read(absent, wiiu_diag_trace_enabled(nullptr));
        CHECK(breakdown.events == debug && !breakdown.periodic, "memory breakdown default");
    }
    unsetenv("KEYBOARD_TRACE");
    Log::setLevel(Log::Level::Debug);

    Log::start("logtest", directory.c_str());
    Log::error("error %d", 1);
    Log::warning("warning %s", "two");
    Log::info("info");
    Log::debug("debug");
    Log::write(Log::Level::Info, "through write %u", 3u);
    forward(Log::Level::Warning, "through vwrite %s", "four");
    Log::setLevel(Log::Level::Warning);
    CHECK(Log::level() == Log::Level::Warning, "setLevel didn't stick");
    Log::info("info dropped");
    Log::debug("debug dropped");
    Log::warning("warning kept");
    Log::setLevel(Log::Level::Debug);
    Log::console("https://page.example/a.js?key=1", 7, Log::consoleLevel(2), "Error: broke at https://page.example/b?x=y");
    Log::console("", 0, Log::consoleLevel(0), "console.log stays out of the file at the default mode");
    CHECK(Log::milliseconds() < 60000, "the stamp clock is off");
    Log::stop();

    std::string text = readLog("log.txt");
    CHECK(has(text, "] E error 1\n") && has(text, "] W warning two\n") && has(text, "] I info\n") && has(text, "] D debug\n"),
        "a call's level is wrong:\n%s", text.c_str());
    CHECK(has(text, "] I through write 3\n"), "write is wrong");
    CHECK(has(text, "] W through vwrite four\n"), "vwrite is wrong");
    CHECK(has(text, "] W warning kept\n") && !has(text, "dropped"), "the filter is wrong:\n%s", text.c_str());
    CHECK(has(text, "] E console https://page.example/a.js?...:7 Error: broke at https://page.example/b?...\n"), "console error line wrong:\n%s", text.c_str());
    CHECK(!has(text, "console.log stays out"), "an info console line reached log.txt at mode 1");

    CHECK(Log::consoleLevel(0) == Log::Level::Info && Log::consoleLevel(1) == Log::Level::Warning && Log::consoleLevel(2) == Log::Level::Error
            && Log::consoleLevel(3) == Log::Level::Debug && Log::consoleLevel(4) == Log::Level::Info && Log::consoleLevel(99) == Log::Level::Info,
        "the console level map is wrong");

    Log::Level parsed = Log::Level::Info;
    CHECK(Log::levelFromName("Debug", parsed) && parsed == Log::Level::Debug, "debug name");
    CHECK(Log::levelFromName("warn", parsed) && parsed == Log::Level::Warning, "warn name");
    parsed = Log::Level::Error;
    CHECK(!Log::levelFromName("loud", parsed) && parsed == Log::Level::Error, "a bad name changed the level");

    Log::start("logtest", directory.c_str());
    Log::info("second run");
    Log::stop();
    std::string now = readLog("log.txt");
    std::string prev = readLog("log.prev.txt");
    CHECK(has(now, "second run") && !has(now, "error 1"), "the second log kept the first's lines");
    CHECK(has(prev, "] E error 1\n") && !has(prev, "second run"), "log.prev.txt isn't the first run");

    for (const char* level : { "info", "debug" }) {
        Log::setLevel(Log::Level::Warning);
        Log::setMaxKB(1024);
        Log::start("quiettest", directory.c_str());
        Log::info("quiet info dropped");
        std::string env = std::string("LOG_LEVEL=") + level + "\nLOG_MAX_KB=0\n";
        wiiu_env_apply(env.data(), env.size());
        CHECK(!!wiiu_diag_trace_enabled(nullptr) == (std::string(level) == "debug"), "trace default must use the env override");
        Log::info("raised info");
        Log::debug("raised debug");
        CHECK(Log::maxKB() == 0, "env didn't override the app cap");
        Log::stop();
        text = readLog("log.txt");
        CHECK(has(text, "log: t0") && has(text, "sd: writable") && has(text, "LOG_MAX_KB=1024"), "quiet startup missing");
        CHECK(!has(text, "quiet info") && has(text, "raised info"), "env didn't raise the app's default");
        CHECK(has(text, "raised debug") == (std::string(level) == "debug"), "debug override wrong");
    }
    unsetenv("LOG_LEVEL");
    unsetenv("LOG_MAX_KB");

    std::string command = "rm -rf '" + directory + "'";
    if (system(command.c_str()))
        fprintf(stderr, "couldn't remove %s\n", directory.c_str());
    if (failures) {
        fprintf(stderr, "%d failures\n", failures);
        return 1;
    }
    printf("biscotti-log-test passed\n");
    return 0;
}
