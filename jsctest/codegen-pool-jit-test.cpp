// Mac test for the codegen pool in a JSC_JIT=1 build (port/.../jit/ExecutableAllocatorWiiU.cpp with
// ENABLE(JIT)): a VM made on a second thread, the way a Web Worker's is, gets no thunks, takes no
// pool memory and opens no write window, while the VM on the pool's thread still gets its thunks
// and compiles. Built against the same coreinit and WTF stand-ins as codegen-pool-test, with real
// threads. Each case runs in its own process, since the pool is set up once per process.

#include "ExecutableAllocator.h"
#include "PPCAssembler.h"
#include "RegExpJITWiiU.h"
#include "wiiucompat.h"
#include <coreinit/stand-in.h>
#include <cstdarg>
#include <cstring>
#include <mutex>
#include <signal.h>
#include <string>
#include <sys/wait.h>
#include <condition_variable>
#include <mutex>
#include <thread>
#include <vector>

static std::mutex reportsLock;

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
    std::lock_guard<std::mutex> locker(reportsLock);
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

static size_t reported(const std::string& line)
{
    size_t n = 0;
    for (auto& r : console().reports)
        n += r == line;
    return n;
}

static std::string format(const char* f, const void* p)
{
    char line[256];
    snprintf(line, sizeof(line), f, p);
    return line;
}

static void dumpReports()
{
    for (auto& r : console().reports)
        fprintf(stderr, "  report: %s\n", r.c_str());
}

using namespace JSC;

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

// Options::useJITOnThisThread() in webkitty.patch, with WEBKIT_JIT not 0 leaving useJIT on.
static bool useJITOnThisThread()
{
    return RegExpJITWiiU::baselineJITRequested() && RegExpJITWiiU::baselineJITOnThisThread();
}

// What a code generator does through LinkBuffer: room in the pool, then a window over it.
static bool emit(size_t bytes, JITCompilationEffort effort)
{
    auto handle = allocator().allocate(bytes, effort);
    if (!handle)
        return false;
    if (!allocator().startWriting(handle->start(), bytes))
        return false;
    ExecutableAllocator::checkWrite(handle->start(), bytes);
    allocator().finishWriting(handle->start(), bytes);
    return true;
}

// The parts of a VM that reach the pool. The constructor makes the JIT's thunks when
// useJITOnThisThread() says yes, as VM::VM does with JITThunks; otherwise every entry point, host
// function and exception handler is the LLInt's own. A function that gets hot compiles only if
// canCompileBaselineHere() agrees, as jitCompileAndSetHeuristics does.
struct StandInVM {
    bool jit { useJITOnThisThread() };
    bool thunks { jit && emit(4 * KB, JITCompilationMustSucceed) };

    bool compileHotFunction()
    {
        if (!jit || !RegExpJITWiiU::canCompileBaselineHere())
            return false;
        return emit(2 * KB, JITCompilationCanFail);
    }
};

static void setup()
{
    ExecutableAllocator::initializeUnderlyingAllocator();
    CHECK(reported("regexp jit: pool 0x1800000-0x2800000 on core 1, mode on") == 1);
    CHECK(reported("baseline jit: on, compiling on core 1, 14336 KiB of the pool for functions") == 1);
#if ENABLE(DFG_JIT)
    CHECK(reported("dfg jit: on, compiling on core 1 with the baseline JIT, no compile thread") == 1);
    CHECK(reported("js tiers: llint asm, baseline jit on, dfg jit on, regexp jit on") == 1);
#else
    CHECK(reported("js tiers: llint asm, baseline jit on, dfg jit not built, regexp jit on") == 1);
#endif
    CHECK(allocator().isValid());
    CHECK(console().switches.size() == 1);
}

static void mainThreadVM()
{
    setup();
    StandInVM vm;
    CHECK(vm.jit);
    CHECK(vm.thunks);
    CHECK(vm.compileHotFunction());
    CHECK(ExecutableAllocator::committedByteCount() == 6 * KB);
    CHECK(console().switches.size() == 5);
    CHECK(!ExecutableAllocator::isWriting());
}

// A worker's VM is made on its own thread while the main thread's VM runs. Nothing it does may
// take pool memory or switch the area.
static void workerVM()
{
    setup();
    StandInVM mainVM;
    CHECK(mainVM.thunks);
    size_t committed = ExecutableAllocator::committedByteCount();
    size_t switches = console().switches.size();

    const void* workerThread = nullptr;
    bool jit = true, thunks = true, compiled = true;
    std::thread([&] {
        workerThread = OSGetCurrentThread();
        StandInVM vm;
        jit = vm.jit;
        thunks = vm.thunks;
        compiled = vm.compileHotFunction();
    }).join();
    CHECK(!jit);
    CHECK(!thunks);
    CHECK(!compiled);
    CHECK(ExecutableAllocator::committedByteCount() == committed);
    CHECK(console().switches.size() == switches);
    CHECK(reported(format("baseline jit: a VM on thread %p, not the pool's, runs on the LLInt with no thunks", workerThread)) == 1);

    // The main thread's VM still compiles after the worker started.
    CHECK(mainVM.compileHotFunction());
    CHECK(console().switches.size() == switches + 2);
}

// Something that skipped the VM's check still gets no pool memory off the pool's thread.
static void allocationOffThePoolThread()
{
    setup();
    const void* workerThread = nullptr;
    bool got = true;
    std::thread([&] {
        workerThread = OSGetCurrentThread();
        got = !!allocator().allocate(64, JITCompilationMustSucceed);
        got = got || allocator().allocate(64, JITCompilationCanFail);
    }).join();
    CHECK(!got);
    CHECK(ExecutableAllocator::committedByteCount() == 0);
    CHECK(reported(format("jit: 64 bytes asked for on thread %p, not the pool's, refused", workerThread)) == 1);
}

// The regexp JIT on a worker's thread interprets, even with WTF calling it the main thread.
static void regexpOffThePoolThread()
{
    setenv("WEBKIT_REGEXP_JIT", "1", 1);
    setup();
    RegExpJITWiiU::Refusal refusal = RegExpJITWiiU::Refusal::None;
    std::thread([&] { refusal = RegExpJITWiiU::canCompileHere(); }).join();
    CHECK(refusal == RegExpJITWiiU::Refusal::Thread);
    CHECK(RegExpJITWiiU::canCompileHere() == RegExpJITWiiU::Refusal::None);
}

#if ENABLE(DFG_JIT)
// successfulDFGCompiles() counts the compiles that gave code, not the failed ones.
static void dfgCompileCount()
{
    setup();
    static const uint32_t code[4] {};
    CHECK(RegExpJITWiiU::successfulDFGCompiles() == 0);
    RegExpJITWiiU::noteDFGCompile("f#a", 3, nullptr, 0, 10);
    CHECK(RegExpJITWiiU::successfulDFGCompiles() == 0);
    RegExpJITWiiU::noteDFGCompile("g#b", 5, code, sizeof code, 20);
    RegExpJITWiiU::noteDFGCompile("h#c", 7, code, sizeof code, 30);
    CHECK(RegExpJITWiiU::successfulDFGCompiles() == 2);
}
#endif

// A window opened off the pool's thread ends the process instead of switching the area under the
// thread that runs code from it.
static void windowOffThePoolThread()
{
    setup();
    auto handle = allocator().allocate(64, JITCompilationCanFail);
    std::thread([&] { allocator().startWriting(handle->start(), 64); }).join();
}

// A window asked for past the pool's end ends the process.
static void windowPastThePool()
{
    setup();
    auto handle = allocator().allocate(64, JITCompilationCanFail);
    allocator().startWriting(static_cast<uint8_t*>(handle->start()) + 0x2000000, 16);
}

// A write past the open window's end ends the process.
static void writePastTheWindow()
{
    setup();
    auto handle = allocator().allocate(64, JITCompilationCanFail);
    CHECK(allocator().startWriting(handle->start(), 64));
    ExecutableAllocator::checkWrite(static_cast<uint8_t*>(handle->start()) + 128, 4);
}

// A repatch asked for off the pool's thread waits on a queue, and the pool's thread runs it, in
// order, the next time it runs the queue. Running the queue off the pool's thread does nothing.
static void repatchOffThePoolThread()
{
    setup();
    std::vector<int> ran;
    const void* workerThread = nullptr;
    bool off = false;
    std::thread([&] {
        workerThread = OSGetCurrentThread();
        off = repatchOffPoolThread();
        queueRepatch([&] { ran.push_back(1); });
        queueRepatch([&] { ran.push_back(2); });
        runQueuedRepatches();
    }).join();
    CHECK(off);
    CHECK(ran.empty());
    CHECK(!repatchOffPoolThread());
    runQueuedRepatches();
    CHECK(ran == std::vector<int>({ 1, 2 }));
    runQueuedRepatches();
    CHECK(ran.size() == 2);
    CHECK(reported(format("jit: repatch asked for on thread %p (no name), not the pool's, queued for the pool's thread", workerThread)) == 1);
    CHECK(reported("jit: ran 2 repatches queued off the pool's thread, run 1") == 1);
    CHECK(reported("jit: 2 queued repatches ran at a repatch, not at a collection's finalize") == 1);
}

static size_t lateDrains()
{
    size_t n = 0;
    for (auto& r : console().reports)
        n += r.find("queued repatches ran at a repatch, not at a collection's finalize") != std::string::npos;
    return n;
}

static void queueOffThePoolThread(std::vector<int>& ran, int value)
{
    std::thread([&] {
        queueRepatch([&ran, value] { ran.push_back(value); });
        runQueuedRepatchesAtFinalize();
    }).join();
}

// The heap's finalize runs the queue without the late line. A drain at a repatch after that logs
// once, and every time in debug mode.
static void repatchAtFinalize()
{
    setup();
    std::vector<int> ran;
    queueOffThePoolThread(ran, 1);
    queueOffThePoolThread(ran, 2);
    CHECK(ran.empty());
    runQueuedRepatchesAtFinalize();
    CHECK(ran == std::vector<int>({ 1, 2 }));
    CHECK(reported("jit: ran 2 repatches queued off the pool's thread, run 1") == 1);
    CHECK(!lateDrains());
    queueOffThePoolThread(ran, 3);
    runQueuedRepatches();
    queueOffThePoolThread(ran, 4);
    runQueuedRepatches();
    CHECK(ran == std::vector<int>({ 1, 2, 3, 4 }));
    CHECK(reported("jit: 1 queued repatches ran at a repatch, not at a collection's finalize") == 1);
    CHECK(lateDrains() == 1);
}

static void repatchAtFinalizeDebug()
{
    setenv("WEBKIT_JIT", "debug", 1);
    ExecutableAllocator::initializeUnderlyingAllocator();
    CHECK(allocator().isValid());
    std::vector<int> ran;
    for (int i = 1; i <= 2; ++i) {
        queueOffThePoolThread(ran, i);
        runQueuedRepatches();
    }
    queueOffThePoolThread(ran, 3);
    runQueuedRepatchesAtFinalize();
    CHECK(ran == std::vector<int>({ 1, 2, 3 }));
    CHECK(reported("jit: ran 1 repatches queued off the pool's thread, run 3") == 1);
    CHECK(lateDrains() == 2);
}

// A repatch queued while the queue runs goes after the ones already taken, and a drain asked for
// from inside a queued repatch does nothing.
static void repatchQueuedWhileRunning()
{
    setup();
    std::vector<int> ran;
    std::thread([&] {
        queueRepatch([&] {
            queueOffThePoolThread(ran, 3);
            runQueuedRepatches();
            ran.push_back(1);
        });
        queueRepatch([&] { ran.push_back(2); });
    }).join();
    runQueuedRepatchesAtFinalize();
    CHECK(ran == std::vector<int>({ 1, 2, 3 }));
    CHECK(reported("jit: ran 3 repatches queued off the pool's thread, run 1") == 1);
    CHECK(!lateDrains());
}

// Before the pool is set up every thread counts as its thread, so JSC's own setup reads useJIT as
// env.txt has it.
static void beforeSetup()
{
    bool here = RegExpJITWiiU::onPoolThread();
    bool there = false;
    std::thread([&] { there = RegExpJITWiiU::onPoolThread(); }).join();
    CHECK(here);
    CHECK(there);
    CHECK(useJITOnThisThread());
    CHECK(console().reports.empty());
}

// jsctest's JSC thread isn't WTF's main thread. It claims the pool before its VM, and then thunks
// and compiles happen there while a second thread's VM is still turned away.
static void claimedByTheJSCThread()
{
    standInIsMainThread() = false;
    bool claimed = false, jit = false, thunks = false, compiled = false;
    bool jscReady = false, other = false;
    std::mutex lock;
    std::condition_variable changed;
    size_t committed = 0;
    bool otherJit = true, otherCompiled = true;
    const void* otherThread = nullptr;

    // The JSC thread stays alive while the second one runs, so the two can't share an address.
    std::thread jsc([&] {
        claimed = RegExpJITWiiU::claimPoolForThisThread();
        StandInVM vm;
        jit = vm.jit;
        thunks = vm.thunks;
        compiled = vm.compileHotFunction();
        committed = ExecutableAllocator::committedByteCount();
        std::unique_lock<std::mutex> l(lock);
        jscReady = true;
        changed.notify_all();
        changed.wait(l, [&] { return other; });
    });
    {
        std::unique_lock<std::mutex> l(lock);
        changed.wait(l, [&] { return jscReady; });
    }
    std::thread([&] {
        otherThread = OSGetCurrentThread();
        StandInVM vm;
        otherJit = vm.jit;
        otherCompiled = vm.compileHotFunction();
    }).join();
    {
        std::unique_lock<std::mutex> l(lock);
        other = true;
        changed.notify_all();
    }
    jsc.join();
    CHECK(claimed);
    CHECK(jit);
    CHECK(thunks);
    CHECK(compiled);
    CHECK(reported("regexp jit: pool 0x1800000-0x2800000 on core 1, mode on") == 1);
    CHECK(committed == 6 * KB);
    CHECK(!otherJit);
    CHECK(!otherCompiled);
    CHECK(ExecutableAllocator::committedByteCount() == committed);
    CHECK(reported(format("baseline jit: a VM on thread %p, not the pool's, runs on the LLInt with no thunks", otherThread)) == 1);
}

// The same thread without the claim is turned away: it's not WTF's main thread.
static void unclaimedNonMainThread()
{
    standInIsMainThread() = false;
    bool thunks = true, compiled = true;
    std::thread([&] {
        ExecutableAllocator::initializeUnderlyingAllocator();
        StandInVM vm;
        thunks = vm.thunks;
        compiled = vm.compileHotFunction();
    }).join();
    CHECK(thunks);
    CHECK(!compiled);
}

// With the regexp JIT and the baseline JIT both off the claim sets nothing up, and only the tier
// line comes.
static void claimWithSwitchesOff()
{
    setenv("WEBKIT_JIT", "0", 1);
    setenv("WEBKIT_REGEXP_JIT", "0", 1);
    CHECK(!RegExpJITWiiU::claimPoolForThisThread());
    CHECK(reported(std::string("js tiers: llint asm, baseline jit off, dfg jit ") + (ENABLE(DFG_JIT) ? "off" : "not built")
        + ", regexp jit off") == 1);
    CHECK(console().reports.size() == 1);
    CHECK(console().switches.empty());
    CHECK(!allocator().isValid());
}

// With the regexp JIT off and the baseline JIT unset the claim still sets the pool up and owns it.
static void claimWithRegexpJITOff()
{
    unsetenv("WEBKIT_JIT");
    setenv("WEBKIT_REGEXP_JIT", "0", 1);
    CHECK(RegExpJITWiiU::claimPoolForThisThread());
    CHECK(allocator().isValid());
    CHECK(!RegExpJITWiiU::allowed());
}

// With every switch unset the claim sets the pool up and owns it.
static void claimWithSwitchesUnset()
{
    unsetenv("WEBKIT_JIT");
    unsetenv("WEBKIT_REGEXP_JIT");
    CHECK(RegExpJITWiiU::claimPoolForThisThread());
    CHECK(allocator().isValid());
    CHECK(RegExpJITWiiU::allowed());
}

// WEBKIT_JIT and WEBKIT_DFG each way: unset and 1 are on, 0 and anything else off, debug on with
// the extra logging. The DFG's own switch is read the same way with the baseline JIT off, and the
// pool setup says what each came to.
struct ModeCase {
    const char* jit;
    const char* dfg;
    RegExpJITWiiU::Mode wantJit;
    RegExpJITWiiU::Mode wantDfg;
};

static const ModeCase modeCases[] = {
    { nullptr, nullptr, RegExpJITWiiU::Mode::On, RegExpJITWiiU::Mode::On },
    { "1", "1", RegExpJITWiiU::Mode::On, RegExpJITWiiU::Mode::On },
    { "0", "0", RegExpJITWiiU::Mode::Off, RegExpJITWiiU::Mode::Off },
    { "debug", "debug", RegExpJITWiiU::Mode::Debug, RegExpJITWiiU::Mode::Debug },
    { "2", "2", RegExpJITWiiU::Mode::Off, RegExpJITWiiU::Mode::Off },
    { "0", nullptr, RegExpJITWiiU::Mode::Off, RegExpJITWiiU::Mode::On },
    { nullptr, "0", RegExpJITWiiU::Mode::On, RegExpJITWiiU::Mode::Off },
    { "debug", "1", RegExpJITWiiU::Mode::Debug, RegExpJITWiiU::Mode::On },
    { "1", "debug", RegExpJITWiiU::Mode::On, RegExpJITWiiU::Mode::Debug },
};

static const ModeCase* currentModeCase;

static const char* modeName(RegExpJITWiiU::Mode m)
{
    return m == RegExpJITWiiU::Mode::Debug ? "debug" : "on";
}

static void modes()
{
    const ModeCase& c = *currentModeCase;
    if (c.jit)
        setenv("WEBKIT_JIT", c.jit, 1);
    else
        unsetenv("WEBKIT_JIT");
    if (c.dfg)
        setenv("WEBKIT_DFG", c.dfg, 1);
    else
        unsetenv("WEBKIT_DFG");
    unsetenv("WEBKIT_REGEXP_JIT");

    CHECK(RegExpJITWiiU::baselineJITMode() == c.wantJit);
    CHECK(RegExpJITWiiU::baselineJITRequested() == (c.wantJit != RegExpJITWiiU::Mode::Off));
#if ENABLE(DFG_JIT)
    CHECK(RegExpJITWiiU::dfgJITMode() == c.wantDfg);
    CHECK(RegExpJITWiiU::dfgJITRequested() == (c.wantDfg != RegExpJITWiiU::Mode::Off));
#endif

    ExecutableAllocator::initializeUnderlyingAllocator();
    CHECK(allocator().isValid());
    std::string baseline = c.wantJit == RegExpJITWiiU::Mode::Off
        ? std::string("baseline jit: off, WEBKIT_JIT=") + c.jit
        : std::string("baseline jit: ") + modeName(c.wantJit) + ", compiling on core 1, 14336 KiB of the pool for functions";
    CHECK(reported(baseline) == 1);
#if ENABLE(DFG_JIT)
    std::string dfg;
    if (c.wantDfg == RegExpJITWiiU::Mode::Off)
        dfg = std::string("dfg jit: off, WEBKIT_DFG=") + c.dfg;
    else if (c.wantJit == RegExpJITWiiU::Mode::Off)
        dfg = std::string("dfg jit: off, it needs the baseline JIT and WEBKIT_JIT=") + c.jit + " turned that off";
    else
        dfg = std::string("dfg jit: ") + modeName(c.wantDfg) + ", compiling on core 1 with the baseline JIT, no compile thread";
    CHECK(reported(dfg) == 1);
#else
    // No DFG in this build: WEBKIT_DFG set to anything but 0 gets one line saying it does nothing.
    CHECK(reported("dfg jit: not in this build, WEBKIT_DFG does nothing") == (c.dfg && strcmp(c.dfg, "0") ? 1u : 0u));
#endif
    // The tier line says the same in one line: the DFG is off whenever the baseline JIT is.
    auto tierName = [](RegExpJITWiiU::Mode m) { return m == RegExpJITWiiU::Mode::Off ? "off" : modeName(m); };
    std::string tiers = std::string("js tiers: llint asm, baseline jit ") + tierName(c.wantJit) + ", dfg jit "
        + (ENABLE(DFG_JIT) ? (c.wantJit == RegExpJITWiiU::Mode::Off ? "off" : tierName(c.wantDfg)) : "not built")
        + ", regexp jit on";
    CHECK(reported(tiers) == 1);
    // A VM gets the thunks only with the baseline JIT on.
    StandInVM vm;
    CHECK(vm.jit == (c.wantJit != RegExpJITWiiU::Mode::Off));
    CHECK(vm.thunks == vm.jit);
    CHECK(vm.compileHotFunction() == vm.jit);
}

// With every switch at its default and no pool to be had, the pool setup says why once, the VM
// gets no thunks and nothing compiles: the baseline JIT, the DFG and the regexps all stay on the
// interpreters, and nothing crashes. Options::useJIT follows the pool, as VM::canUseAssembler does.
static void checkNoPool(const char* reason)
{
    CHECK(reported(reason) == 1);
    CHECK(!allocator().isValid());
    CHECK(console().switches.empty());
    CHECK(!RegExpJITWiiU::allowed());
    CHECK(!RegExpJITWiiU::canCompileBaselineHere());
    CHECK(!allocator().allocate(64, JITCompilationCanFail));
    CHECK(!allocator().allocate(64, JITCompilationMustSucceed));
    CHECK(reported("baseline jit: on, compiling on core 1, 14336 KiB of the pool for functions") == 0);
    CHECK(reported("dfg jit: on, compiling on core 1 with the baseline JIT, no compile thread") == 0);
    CHECK(reported(std::string("js tiers: llint asm, baseline jit off, dfg jit ") + (ENABLE(DFG_JIT) ? "off" : "not built")
        + ", regexp jit off") == 1);
}

static void noAreaWithDefaults()
{
    console().areaStart = nullptr;
    console().areaSize = 0;
    ExecutableAllocator::initializeUnderlyingAllocator();
    checkNoPool("regexp jit: no codegen area, interpreting");
}

static void wrongCoreWithDefaults()
{
    console().coreId = 0;
    console().affinity = 1u << 0;
    ExecutableAllocator::initializeUnderlyingAllocator();
    checkNoPool("regexp jit: set up on core 0 with affinity 0x1, not pinned to the codegen core 1, interpreting");
}

static void unpinnedWithDefaults()
{
    console().affinity = OS_THREAD_ATTRIB_AFFINITY_ANY;
    ExecutableAllocator::initializeUnderlyingAllocator();
    checkNoPool("regexp jit: set up on core 1 with affinity 0x7, not pinned to the codegen core 1, interpreting");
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
    // The cases below run with every switch unset, which is the default: all three JITs on.
    unsetenv("WEBKIT_JIT");
    unsetenv("WEBKIT_DFG");
    unsetenv("WEBKIT_REGEXP_JIT");
    int failed = 0;
    failed += run("VM on the pool's thread", mainThreadVM);
    failed += run("VM on a worker's thread", workerVM);
    failed += run("allocation off the pool's thread", allocationOffThePoolThread);
    failed += run("regexp off the pool's thread", regexpOffThePoolThread);
#if ENABLE(DFG_JIT)
    failed += run("DFG compiles that gave code", dfgCompileCount);
#endif
    failed += run("window off the pool's thread", windowOffThePoolThread, SIGABRT);
    failed += run("window past the pool's end", windowPastThePool, SIGABRT);
    failed += run("write past the open window", writePastTheWindow, SIGABRT);
    failed += run("repatch off the pool's thread", repatchOffThePoolThread);
    failed += run("repatches run at the heap's finalize", repatchAtFinalize);
    failed += run("repatches run at the heap's finalize, debug", repatchAtFinalizeDebug);
    failed += run("repatch queued while the queue runs", repatchQueuedWhileRunning);
    failed += run("before setup", beforeSetup);
    failed += run("pool claimed by a thread WTF doesn't call main", claimedByTheJSCThread);
    failed += run("pool set up by a thread WTF doesn't call main", unclaimedNonMainThread);
    failed += run("claim with the regexp JIT off", claimWithSwitchesOff);
    failed += run("claim with the switches unset", claimWithSwitchesUnset);
    failed += run("claim with only the regexp JIT off", claimWithRegexpJITOff);
    failed += run("no codegen area, every switch at its default", noAreaWithDefaults);
    failed += run("setup off the codegen core, every switch at its default", wrongCoreWithDefaults);
    failed += run("setup unpinned, every switch at its default", unpinnedWithDefaults);
    for (const ModeCase& c : modeCases) {
        currentModeCase = &c;
        std::string name = std::string("WEBKIT_JIT=") + (c.jit ? c.jit : "(unset)") + " WEBKIT_DFG=" + (c.dfg ? c.dfg : "(unset)");
        failed += run(name.c_str(), modes);
    }
    if (failed) {
        fprintf(stderr, "codegen-pool-jit-test: %d failed\n", failed);
        return 1;
    }
    printf("codegen-pool-jit-test: all passed\n");
    return 0;
}
