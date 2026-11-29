// Mac test for the regexp JIT's codegen pool (port/.../jit/ExecutableAllocatorWiiU.cpp): setup,
// the fallbacks to the interpreter and the write window, built against stand-ins for coreinit and
// WTF. The stand-in lock ends the test if a thread takes it twice. Each case runs in its own
// process, since the pool is set up once per process.

#include "ExecutableAllocator.h"
#include "RegExpJITWiiU.h"
#include "wiiucompat.h"
#include <coreinit/stand-in.h>
#include <cstdarg>
#include <cstring>
#include <signal.h>
#include <string>
#include <sys/wait.h>
#include <thread>

Console& console()
{
    static Console c;
    return c;
}

bool& standInIsMainThread()
{
    static bool main = true;
    return main;
}

void OSReport(const char* format, ...)
{
    char line[512];
    va_list args;
    va_start(args, format);
    vsnprintf(line, sizeof(line), format, args);
    va_end(args);
    std::string s(line);
    if (!s.empty() && s.back() == '\n')
        s.pop_back();
    console().reports.push_back(s);
}

// The app log's lines land in the same list.
void wiiu_diag_line(int, const char* format, ...)
{
    char line[512];
    va_list args;
    va_start(args, format);
    vsnprintf(line, sizeof(line), format, args);
    va_end(args);
    OSReport("%s", line);
}

void WTFLogAlwaysAndCrash(const char* format, ...)
{
    va_list args;
    va_start(args, format);
    vfprintf(stderr, format, args);
    va_end(args);
    fputc('\n', stderr);
    abort();
}

static int failures;

#define CHECK(cond) do { if (!(cond)) { fprintf(stderr, "line %d: %s\n", __LINE__, #cond); failures++; } } while (0)

static size_t reported(const char* line)
{
    size_t n = 0;
    for (auto& r : console().reports)
        n += r == line;
    return n;
}

static size_t reported(const std::string& line) { return reported(line.c_str()); }

static void dumpReports()
{
    for (auto& r : console().reports)
        fprintf(stderr, "  report: %s\n", r.c_str());
}

using namespace JSC;
using RegExpJITWiiU::Refusal;

namespace JSC {
struct CodegenPoolTest {
    static ExecutableAllocator& allocator()
    {
        static ExecutableAllocator a;
        return a;
    }
};
}

static ExecutableAllocator& allocator() { return CodegenPoolTest::allocator(); }

// The start's tier line in this build, with the regexp JIT at regexp.
static std::string tiers(const char* regexp)
{
    return std::string("js tiers: ") + (ENABLE(C_LOOP) ? "cloop" : "llint asm")
        + ", baseline jit not built, dfg jit not built, regexp jit " + regexp;
}

static void setupOnCodegenCore()
{
    ExecutableAllocator::initializeUnderlyingAllocator();
    CHECK(reported("regexp jit: codegen area 0x1800000 size 0x02000000 core 0x00000001 mode 2147483648 sec mode 0") == 1);
    CHECK(reported("regexp jit: pool 0x1800000-0x1a00000 on core 1, mode debug") == 1);
    CHECK(reported(tiers("debug")) == 1);
    CHECK(console().reports.size() == 3);
    CHECK(allocator().isValid());
    CHECK(console().secMode == CODEGEN_R_X);
    CHECK(RegExpJITWiiU::allowed());
    CHECK(RegExpJITWiiU::canCompileHere() == Refusal::None);

    // A second call is a no-op, and doesn't take any lock this thread holds.
    ExecutableAllocator::initializeUnderlyingAllocator();
    CHECK(console().reports.size() == 3);
    CHECK(console().switches.size() == 1);
}

static void setupWithNoArea()
{
    console().areaStart = nullptr;
    console().areaSize = 0;
    ExecutableAllocator::initializeUnderlyingAllocator();
    CHECK(reported("regexp jit: no codegen area, interpreting") == 1);
    CHECK(reported(tiers("off")) == 1);
    CHECK(!allocator().isValid());
    CHECK(console().switches.empty());
    CHECK(!RegExpJITWiiU::allowed());
    CHECK(RegExpJITWiiU::canCompileHere() == Refusal::Off);
    CHECK(!allocator().allocate(64, JITCompilationCanFail));
}

static void setupOffTheCodegenCore()
{
    console().coreId = 0;
    console().affinity = 1u << 0;
    ExecutableAllocator::initializeUnderlyingAllocator();
    CHECK(reported("regexp jit: set up on core 0 with affinity 0x1, not pinned to the codegen core 1, interpreting") == 1);
    CHECK(console().switches.empty());
    CHECK(!allocator().isValid());
    CHECK(!RegExpJITWiiU::allowed());
}

static void setupUnpinned()
{
    console().affinity = OS_THREAD_ATTRIB_AFFINITY_ANY;
    ExecutableAllocator::initializeUnderlyingAllocator();
    CHECK(reported("regexp jit: set up on core 1 with affinity 0x7, not pinned to the codegen core 1, interpreting") == 1);
    CHECK(console().switches.empty());
    CHECK(!RegExpJITWiiU::allowed());
}

static void setupRXRefused()
{
    console().refuseRX = true;
    ExecutableAllocator::initializeUnderlyingAllocator();
    CHECK(reported("regexp jit: switch to R-X refused, interpreting") == 1);
    CHECK(!allocator().isValid());
    CHECK(!RegExpJITWiiU::allowed());
}

static void refusals()
{
    ExecutableAllocator::initializeUnderlyingAllocator();
    size_t before = console().reports.size();

    standInIsMainThread() = false;
    CHECK(RegExpJITWiiU::canCompileHere() == Refusal::Thread);
    CHECK(RegExpJITWiiU::canCompileHere() == Refusal::Thread);
    CHECK(reported("regexp jit: thread refused on core 1, interpreting there") == 1);

    standInIsMainThread() = true;
    console().coreId = 0;
    CHECK(RegExpJITWiiU::canCompileHere() == Refusal::Core);
    console().coreId = 1;
    console().affinity = OS_THREAD_ATTRIB_AFFINITY_ANY;
    CHECK(RegExpJITWiiU::canCompileHere() == Refusal::Core);
    CHECK(reported("regexp jit: core refused on core 0, interpreting there") == 1);
    CHECK(console().reports.size() == before + 2);

    console().affinity = 1u << 1;
    CHECK(RegExpJITWiiU::canCompileHere() == Refusal::None);
}

// Unset, 1 and debug turn the switch on. Any value besides those, a typo or a trailing tab
// included, is off.
static void switchValues()
{
    using RegExpJITWiiU::Mode;
    const struct { const char* value; Mode mode; } cases[] = {
        { "1", Mode::On }, { "debug", Mode::Debug }, { "0", Mode::Off }, { "", Mode::Off },
        { "off", Mode::Off }, { "false", Mode::Off }, { "no", Mode::Off }, { "0\t", Mode::Off },
    };
    for (auto& c : cases) {
        setenv("WEBKIT_REGEXP_JIT", c.value, 1);
        RegExpJITWiiU::modeState().store(-1);
        CHECK(RegExpJITWiiU::mode() == c.mode);
    }
    unsetenv("WEBKIT_REGEXP_JIT");
    RegExpJITWiiU::modeState().store(-1);
    CHECK(RegExpJITWiiU::mode() == Mode::On);
    CHECK(!RegExpJITWiiU::debug());
}

// What the switch does to a pool that sets up fine: unset and 1 compile, 0 never does.
static void switchDecides(const char* value, bool compiles)
{
    if (value)
        setenv("WEBKIT_REGEXP_JIT", value, 1);
    else
        unsetenv("WEBKIT_REGEXP_JIT");
    RegExpJITWiiU::modeState().store(-1);
    ExecutableAllocator::initializeUnderlyingAllocator();
    CHECK(RegExpJITWiiU::allowed() == compiles);
    CHECK(RegExpJITWiiU::canCompileHere() == (compiles ? Refusal::None : Refusal::Off));
    CHECK(reported(tiers(!compiles ? "off" : value && !strcmp(value, "debug") ? "debug" : "on")) == 1);
}

// With the regexp JIT off and no baseline JIT in the build nothing sets the pool up, and the tier
// line still comes once.
static void tiersWithNothingWanted()
{
    setenv("WEBKIT_REGEXP_JIT", "0", 1);
    RegExpJITWiiU::modeState().store(-1);
    CHECK(!RegExpJITWiiU::claimPoolForThisThread());
    CHECK(!RegExpJITWiiU::claimPoolForThisThread());
    CHECK(reported(tiers("off")) == 1);
    CHECK(console().reports.size() == 1);
}

static void switchUnset() { switchDecides(nullptr, true); }
static void switchOne() { switchDecides("1", true); }
static void switchDebug() { switchDecides("debug", true); }
static void switchZero() { switchDecides("0", false); }

// A build with no baseline JIT or DFG ignores WEBKIT_JIT and WEBKIT_DFG, and the pool setup says so
// once when either is set to anything but 0. Unset and 0 stay quiet.
static const char* const notInBuild = "baseline jit: not in this build, WEBKIT_JIT and WEBKIT_DFG do nothing";

static void switchesIgnoredUnset()
{
    unsetenv("WEBKIT_JIT");
    unsetenv("WEBKIT_DFG");
    ExecutableAllocator::initializeUnderlyingAllocator();
    CHECK(reported(notInBuild) == 0);
}

static void switchesIgnoredOff()
{
    setenv("WEBKIT_JIT", "0", 1);
    setenv("WEBKIT_DFG", "0", 1);
    ExecutableAllocator::initializeUnderlyingAllocator();
    CHECK(reported(notInBuild) == 0);
}

static void switchesIgnoredJIT()
{
    setenv("WEBKIT_JIT", "1", 1);
    unsetenv("WEBKIT_DFG");
    ExecutableAllocator::initializeUnderlyingAllocator();
    ExecutableAllocator::initializeUnderlyingAllocator();
    CHECK(reported(notInBuild) == 1);
    CHECK(allocator().isValid());
}

static void switchesIgnoredDFG()
{
    unsetenv("WEBKIT_JIT");
    setenv("WEBKIT_DFG", "debug", 1);
    ExecutableAllocator::initializeUnderlyingAllocator();
    CHECK(reported(notInBuild) == 1);
}

static void writeWindow()
{
    ExecutableAllocator::initializeUnderlyingAllocator();
    auto handle = allocator().allocate(412, JITCompilationCanFail);
    CHECK(handle);
    if (!handle)
        return;
    uint8_t* start = handle->start();
    CHECK(start == reinterpret_cast<uint8_t*>(0x01800000));
    CHECK(isJITPC(start));
    CHECK(!isJITPC(reinterpret_cast<uint8_t*>(0x01a00000)));
    CHECK(ExecutableAllocator::committedByteCount() == 416);

    CHECK(allocator().startWriting(start, 412));
    CHECK(ExecutableAllocator::isWriting());
    CHECK(console().secMode == CODEGEN_RW_);
    ExecutableAllocator::checkWrite(start, 412);
    ExecutableAllocator::checkWrite(start + 408, 4);
    allocator().finishWriting(start, 412);
    CHECK(!ExecutableAllocator::isWriting());
    CHECK(console().secMode == CODEGEN_R_X);
    CHECK(console().storedBytes == 412);
    CHECK(reported("regexp jit: window 1, 412 bytes, 0 us") == 1);
    CHECK(console().switches.size() == 3);
}

static void rwRefused()
{
    ExecutableAllocator::initializeUnderlyingAllocator();
    auto handle = allocator().allocate(64, JITCompilationCanFail);
    console().refuseRW = true;
    CHECK(!allocator().startWriting(handle->start(), 64));
    CHECK(reported("regexp jit: switch to RW- refused, interpreting this one") == 1);
    CHECK(!ExecutableAllocator::isWriting());
    CHECK(console().secMode == CODEGEN_R_X);
}

static void poolFull()
{
    ExecutableAllocator::initializeUnderlyingAllocator();
    CHECK(!allocator().allocate(3 * MB, JITCompilationCanFail));
    CHECK(!allocator().allocate(3 * MB, JITCompilationCanFail));
    CHECK(reported("regexp jit: pool full (0 bytes in use, 3145728 asked), interpreting what doesn't fit") == 1);
    CHECK(allocator().allocate(64, JITCompilationCanFail));
}

static void writePastTheWindow()
{
    ExecutableAllocator::initializeUnderlyingAllocator();
    auto handle = allocator().allocate(64, JITCompilationCanFail);
    CHECK(allocator().startWriting(handle->start(), 64));
    ExecutableAllocator::checkWrite(handle->start() + 64, 4);
}

static void writeFromAnotherThread()
{
    ExecutableAllocator::initializeUnderlyingAllocator();
    auto handle = allocator().allocate(64, JITCompilationCanFail);
    CHECK(allocator().startWriting(handle->start(), 64));
    std::thread([&] { ExecutableAllocator::checkWrite(handle->start(), 4); }).join();
}

static void writeWithNoWindow()
{
    ExecutableAllocator::initializeUnderlyingAllocator();
    auto handle = allocator().allocate(64, JITCompilationCanFail);
    ExecutableAllocator::checkWrite(handle->start(), 4);
}

static int run(const char* name, void (*test)(), int wantSignal = 0)
{
    fflush(stderr);
    pid_t pid = fork();
    if (!pid) {
        alarm(10);
        if (wantSignal)
            if (!freopen("/dev/null", "w", stderr))
                _exit(2);
        test();
        if (failures)
            dumpReports();
        _exit(failures ? 1 : 0);
    }
    int status = 0;
    waitpid(pid, &status, 0);
    bool ok = wantSignal ? WIFSIGNALED(status) && WTERMSIG(status) == wantSignal : WIFEXITED(status) && !WEXITSTATUS(status);
    if (!ok) {
        if (WIFSIGNALED(status))
            fprintf(stderr, "%s: failed, signal %d\n", name, WTERMSIG(status));
        else
            fprintf(stderr, "%s: failed, exit %d\n", name, WEXITSTATUS(status));
    }
    return ok ? 0 : 1;
}

int main()
{
    setenv("WEBKIT_REGEXP_JIT", "debug", 1);
    int failed = 0;
    failed += run("setup on the codegen core", setupOnCodegenCore);
    failed += run("setup with no area", setupWithNoArea);
    failed += run("setup off the codegen core", setupOffTheCodegenCore);
    failed += run("setup unpinned", setupUnpinned);
    failed += run("setup with R-X refused", setupRXRefused);
    failed += run("compile refusals", refusals);
    failed += run("switch values", switchValues);
    failed += run("switch unset compiles", switchUnset);
    failed += run("switch 1 compiles", switchOne);
    failed += run("switch debug compiles", switchDebug);
    failed += run("switch 0 interprets", switchZero);
    failed += run("tier line with nothing wanted", tiersWithNothingWanted);
    failed += run("WEBKIT_JIT and WEBKIT_DFG unset in a build without them", switchesIgnoredUnset);
    failed += run("WEBKIT_JIT and WEBKIT_DFG 0 in a build without them", switchesIgnoredOff);
    failed += run("WEBKIT_JIT=1 in a build without it", switchesIgnoredJIT);
    failed += run("WEBKIT_DFG=debug in a build without it", switchesIgnoredDFG);
    failed += run("write window", writeWindow);
    failed += run("RW- refused", rwRefused);
    failed += run("pool full", poolFull);
    failed += run("write past the window", writePastTheWindow, SIGABRT);
    failed += run("write from another thread", writeFromAnotherThread, SIGABRT);
    failed += run("write with no window", writeWithNoWindow, SIGABRT);
    if (failed) {
        fprintf(stderr, "codegen-pool-test: %d failed\n", failed);
        return 1;
    }
    printf("codegen-pool-test: all passed\n");
    return 0;
}
