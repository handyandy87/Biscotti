// jsctest: JavaScriptCore on CLoop, timed on the console.
//
// Runs the benchmark suite built into the RPX, then evaluates every script listed in
// sd:/wiiu/jsctest/scripts/order.txt (or every .js and .json there, sorted), timing each one.
// .json files go through JSON.parse. Results go to the screen and to sd:/wiiu/jsctest/results.txt.
// With JSCTEST_BYTECODE_CACHE=1 in sd:/wiiu/jsctest/env.txt, the .js files go through JSC's bytecode
// cache in sd:/wiiu/jsctest/jscache (bytecodecache.h).
// An env.txt in the wuhb's content folder works the same and sets defaults: the SD's wins on a name
// both have, and the log marks the content lines.
// With JSCTEST_REGEXP_CASES=1 it runs the regexp cases built into the RPX (regexp/) instead of the
// suite and the scripts, and compares the offsets with the reference results (regexp-compare.h).
// With JSCTEST_JS_CORPUS=1 it runs the JS cases built into the RPX (jscases/) instead, each script on
// its own and then hot, and compares each one's value with the reference (jscases-compare.h). A jit
// or dfg run also fails when the JIT couldn't compile on the JSC thread, or the DFG never gave code.
// JSCTEST_JS_CASE=<substring>[,<substring>...] with it runs only the scripts whose names have one of
// them, and writes each one's value in full, one item to a line, next to the expected value when
// the build carries jscases/expected.txt (JSCASES_EXPECTED_TEXT).
// The JSC thread logs its FPSCR first. JSCTEST_FP_IEEE=1 clears the FPSCR's non-IEEE bit (NI) and
// sets round to nearest on it first, so results too small for a normal double come out subnormal
// instead of 0.
// With JSCTEST_EXCEPTIONS=1 it runs exceptions.js (built into the RPX) instead, which throws and
// catches in many shapes, plus a few throws that reach the API, and logs one line per case and a total.
// With JSCTEST_MEMORY_GROW=1 it runs a script that keeps memory until the memory guard stops it, then
// lets it go and logs malloc's total.
// JSCTEST_APP_HEAP=1 sets the heap up the way an app's is (appheap.h): malloc's block pool and
// JSC_forceRAMSize from WEBKIT_BLOCK_POOL and WEBKIT_JS_RAM_MIB, before the first context.
// With JSCTEST_MEMORY_STRESS=1 it runs memorystress.js (built into the RPX) instead, which keeps
// allocating until the memory watchdog's soft and hard releases and its exhausted line (set
// WEBKIT_MEMORY_PRESSURE=1 and a low WEBKIT_MEMORY_BUDGET_MIB). The watchdog's `memory:` lines go to
// the system log in every mode.
// JSCTEST_REGEXP_JIT=1 is reserved for the regexp JIT and only logs that it isn't built in.
// JSCTEST_WATCHDOG=1 starts hangwatch.h's watchdog on core 2 and logs each step of the end of the run
// to the system log, then the last six lines. JSCTEST_GC_FINAL=0 skips the last JSGarbageCollect.
// If sd:/wiiu/jsctest/icudt70b.dat is there, ICU gets its data from it; without it Intl can't
// format anything, which none of this needs.
//
// JSC runs on its own thread with a 4 MiB stack, on the main core (the one with the 2 MiB L2), with
// one GC marker, so nothing in it touches another core. Cafe OS doesn't time-slice threads of the
// same priority, so it runs one below the main thread, which still gets in to draw and to answer
// HOME.

#include "appheap.h"
#include "bytecodecache.h"
#include "gcprobe.h"
#include "jscases-compare.h"
#include "jscases-scripts.h"
#include "envfile.h"
#include "fpscr.h"
#include "hangwatch.h"
#include "regexp-compare.h"

#include <JavaScriptCore/JavaScript.h>
#include <wtf/wiiu/MemoryWatchdog.h>

#include <coreinit/core.h>
#include <coreinit/debug.h>
#include <coreinit/memory.h>
#include <coreinit/thread.h>
#include <coreinit/time.h>
#include <unicode/putil.h>
#include <unicode/udata.h>
#include <whb/log.h>
#include <whb/log_console.h>
#include <whb/proc.h>

#include <algorithm>
#include <atomic>
#include <cstdarg>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <dirent.h>
#include <malloc.h>
#include <memory>
#include <mutex>
#include <pthread.h>
#include <string>
#include <vector>

// malloc's in-use count from libwiiucompat, kept as allocations come and go.
extern "C" size_t wiiu_malloc_in_use(void);
// Malloc's 16 KiB block pool, which an app turns on at start (JSCTEST_APP_HEAP).
extern "C" void wiiu_malloc_block_pool(int on);

extern const char kSuiteJS[];
extern const char kRunnerJS[];
extern const char kRegexpsJSONL[];
extern const char kReferenceTXT[];
extern const char kExceptionsJS[];
extern const char kMemoryStressJS[];
// JSCTEST_MEMORY_GROW: keeps 1 MiB typed arrays and 16,384 small objects a step until something
// stops it, logging every 32 steps.
const char kMemoryGrowJS[] = "var kept = []; for (var step = 1; ; step++) {"
    " var bytes = new Uint8Array(1024 * 1024); for (var j = 0; j < bytes.length; j += 4096) bytes[j] = step & 255;"
    " var objects = []; for (var k = 0; k < 16384; k++) objects.push({ step: step, k: k });"
    " kept.push(bytes, objects);"
    " if (step % 32 == 0) print('memory grow: ' + step + ' steps'); }";

namespace JSC::RegExpJITWiiU {
__attribute__((weak)) bool claimPoolForThisThread();
__attribute__((weak)) bool canCompileBaselineHere();
__attribute__((weak)) void logDFGSummary();
__attribute__((weak)) unsigned successfulDFGCompiles();
}

namespace {

const char* const kDir = "fs:/vol/external01/wiiu/jsctest";
// The wuhb's content folder, where an env.txt can ship inside the app.
const char* const kContentDir = "fs:/vol/content";
constexpr uint32_t kStackSize = 4 * 1024 * 1024;
// The first lines go to the system log too, so a crash before results.txt is read still shows how
// far the run got.
constexpr unsigned kReportedLines = 64;

std::mutex logLock;
std::vector<std::string> pendingLines;
FILE* resultsFile;
std::atomic<bool> finished { false };
unsigned reportedLines;
// JSCTEST_WATCHDOG=1: the end of the run says each step it gets to.
bool endSteps;

// toSystemLog sends the line to the system log even past the first lines.
void writeLine(const std::string& line, bool toSystemLog)
{
    std::lock_guard<std::mutex> locker(logLock);
    pendingLines.push_back(line);
    jsctest::hangwatch::noteLine(line.c_str());
    if (reportedLines < kReportedLines || toSystemLog) {
        reportedLines++;
        OSReport("jsctest: %s\n", line.c_str());
    }
    if (resultsFile) {
        fputs(line.c_str(), resultsFile);
        fputc('\n', resultsFile);
        fflush(resultsFile);
    }
}

void logLine(const std::string& line)
{
    writeLine(line, false);
}

// The same, and to the system log every time.
void reportLine(const std::string& line)
{
    writeLine(line, true);
}

std::string format(const char* fmt, ...) __attribute__((format(printf, 1, 2)));
std::string format(const char* fmt, ...)
{
    char buffer[512];
    va_list args;
    va_start(args, fmt);
    vsnprintf(buffer, sizeof(buffer), fmt, args);
    va_end(args);
    return buffer;
}

double nowMs()
{
    return OSTicksToMicroseconds(OSGetSystemTime()) / 1000.0;
}

// wut gives newlib's malloc all of MEM2 up front, so what's in use comes from malloc itself.
uint32_t usedHeap()
{
    return static_cast<uint32_t>(wiiu_malloc_in_use());
}

uint32_t mem2Size()
{
    uint32_t address = 0, size = 0;
    OSGetMemBound(OS_MEM2, &address, &size);
    return size;
}

bool readFile(const std::string& path, std::string& out)
{
    FILE* file = fopen(path.c_str(), "rb");
    if (!file)
        return false;
    fseek(file, 0, SEEK_END);
    long size = ftell(file);
    fseek(file, 0, SEEK_SET);
    out.resize(size > 0 ? size : 0);
    bool ok = size <= 0 || fread(out.data(), 1, size, file) == static_cast<size_t>(size);
    fclose(file);
    return ok;
}

std::string toStdString(JSContextRef context, JSValueRef value)
{
    JSStringRef string = JSValueToStringCopy(context, value, nullptr);
    if (!string)
        return "(no string)";
    size_t max = JSStringGetMaximumUTF8CStringSize(string);
    std::string out(max, '\0');
    size_t used = JSStringGetUTF8CString(string, out.data(), max);
    out.resize(used ? used - 1 : 0);
    JSStringRelease(string);
    return out;
}

JSValueRef hostNow(JSContextRef context, JSObjectRef, JSObjectRef, size_t, const JSValueRef[], JSValueRef*)
{
    return JSValueMakeNumber(context, nowMs());
}

JSValueRef hostPrint(JSContextRef context, JSObjectRef, JSObjectRef, size_t count, const JSValueRef arguments[], JSValueRef*)
{
    logLine(count ? toStdString(context, arguments[0]) : std::string());
    return JSValueMakeUndefined(context);
}

void addFunction(JSGlobalContextRef context, const char* name, JSObjectCallAsFunctionCallback callback)
{
    JSStringRef jsName = JSStringCreateWithUTF8CString(name);
    JSObjectRef function = JSObjectMakeFunctionWithCallback(context, jsName, callback);
    JSObjectSetProperty(context, JSContextGetGlobalObject(context), jsName, function, kJSPropertyAttributeNone, nullptr);
    JSStringRelease(jsName);
}

// Evaluates source and returns how long it took, or a negative number if it threw.
double evaluate(JSGlobalContextRef context, const std::string& source, const std::string& name)
{
    JSStringRef script = JSStringCreateWithUTF8CString(source.c_str());
    JSStringRef url = JSStringCreateWithUTF8CString(name.c_str());
    JSValueRef exception = nullptr;
    double start = nowMs();
    JSEvaluateScript(context, script, nullptr, url, 1, &exception);
    double elapsed = nowMs() - start;
    JSStringRelease(script);
    JSStringRelease(url);
    if (exception) {
        logLine("  threw: " + toStdString(context, exception));
        return -elapsed;
    }
    return elapsed;
}

// The same through the bytecode cache.
double evaluateCached(jsctest::BytecodeCache& cache, JSGlobalContextRef context, const std::string& source, const std::string& name)
{
    JSValueRef exception = nullptr;
    double ms = cache.evaluate(context, source, name, &exception);
    if (exception)
        logLine("  threw: " + toStdString(context, exception));
    return ms;
}

// The lines that apply, in order: env.txt in the wuhb's content folder, then the SD's, which wins
// where both set a name. A content line the SD overrides is left out.
std::vector<browsertest::EnvironmentLine> environmentLines()
{
    std::string content;
    std::string sd;
    readFile(kContentDir + std::string("/env.txt"), content);
    readFile(std::string(kDir) + "/env.txt", sd);
    return browsertest::layerEnvironment(content, sd);
}

// A switch's value in env.txt, empty when it isn't there.
std::string switchValue(const char* name)
{
    std::string found;
    for (const auto& line : environmentLines()) {
        if (!line.overridden && line.key == name)
            found = line.value;
    }
    return found;
}

// A switch in env.txt: on when it's 1, off when it's missing or anything else.
bool switchOn(const char* name)
{
    return switchValue(name) == "1";
}

void endStep(const char* step)
{
    if (endSteps)
        reportLine(std::string("end: ") + step);
}

// The last collection, unless JSCTEST_GC_FINAL=0.
void collectAtEnd(JSGlobalContextRef context)
{
    if (switchValue("JSCTEST_GC_FINAL") == "0") {
        endStep("final JSGarbageCollect skipped");
        return;
    }
    endStep("before JSGarbageCollect");
    JSGarbageCollect(context);
    endStep("after JSGarbageCollect");
}

// The done line. With JSCTEST_WATCHDOG=1 the last six lines go to the system log first.
void logDone();

void finishRun()
{
    if (endSteps) {
        char lines[jsctest::hangwatch::kTailLines][jsctest::hangwatch::kTailSize];
        unsigned count = jsctest::hangwatch::copyTail(lines);
        for (unsigned i = 0; i < count; ++i)
            reportLine(format("end: last %u: %s", count - i, lines[i]));
    }
    endStep("before the done line");
    logDone();
    finished = true;
}

// Puts every env.txt line in the environment, where the engine's switches (WEBKIT_JIT,
// WEBKIT_DFG, WEBKIT_REGEXP_JIT) and JSC's own options (JSC_ and the option's name) are read. The wuhb's
// content env.txt goes first and the SD's wins; the log says which file a line came from. Has to
// run before the first context, which is when JSC reads them.
void exportEnvironment()
{
    for (const auto& line : environmentLines()) {
        std::string source = line.fromContent ? (line.overridden ? " (content, overridden by the SD)" : " (content)") : "";
        if (!line.overridden)
            setenv(line.key.c_str(), line.value.c_str(), 1);
        logLine("env.txt sets " + line.key + "=" + line.value + source);
    }
}

// JSCTEST_APP_HEAP=1: the block pool and the RAM JavaScriptCore plans for, as an app gets them. Has
// to run before the first context, which takes the JS heap's first block. One marker and no
// concurrent GC stay as they are.
void applyAppHeap()
{
    jsctest::appheap::Plan plan = jsctest::appheap::plan(getenv("WEBKIT_BLOCK_POOL"), getenv("WEBKIT_JS_RAM_MIB"));
    wiiu_malloc_block_pool(plan.blockPool);
    std::string bytes = jsctest::appheap::forceRAMSize(plan);
    if (!bytes.empty())
        setenv("JSC_forceRAMSize", bytes.c_str(), 0);
    const char* force = getenv("JSC_forceRAMSize");
    logLine(format("app heap: block pool %s, JSC_forceRAMSize %s", plan.blockPool ? "on" : "off", force ? force : "unset, all of MEM2"));
}

// Runs regexp/runner.js over the cases and logs how each pattern did against the reference.
void runRegexpJSCases(JSGlobalContextRef context)
{
    logLine("regexp cases: on");
    if (evaluate(context, kRunnerJS, "runner.js") < 0)
        return;
    JSStringRef name = JSStringCreateWithUTF8CString("runRegexps");
    JSValueRef found = JSObjectGetProperty(context, JSContextGetGlobalObject(context), name, nullptr);
    JSStringRelease(name);
    JSObjectRef function = JSValueToObject(context, found, nullptr);
    if (!function || !JSObjectIsFunction(context, function)) {
        logLine("regexp cases: runRegexps is missing");
        return;
    }
    JSStringRef cases = JSStringCreateWithUTF8CString(kRegexpsJSONL);
    JSValueRef argument = JSValueMakeString(context, cases);
    JSStringRelease(cases);
    JSValueRef exception = nullptr;
    double start = nowMs();
    JSValueRef result = JSObjectCallAsFunction(context, function, nullptr, 1, &argument, &exception);
    double ms = nowMs() - start;
    if (exception || !result) {
        logLine("  threw: " + (exception ? toStdString(context, exception) : std::string("no result")));
        return;
    }
    auto report = RegExpCompare::compare(kReferenceTXT, toStdString(context, result));
    for (const auto& line : report.lines)
        logLine(line);
    logLine(format("regexp cases: %.1f ms, %s", ms, report.ok() ? "all PASS" : "MISMATCH"));
}

JSValueRef globalProperty(JSContextRef context, const char* name)
{
    JSStringRef jsName = JSStringCreateWithUTF8CString(name);
    JSValueRef value = JSObjectGetProperty(context, JSContextGetGlobalObject(context), jsName, nullptr);
    JSStringRelease(jsName);
    return value;
}

JSValueRef makeString(JSContextRef context, const char* text)
{
    JSStringRef string = JSStringCreateWithUTF8CString(text);
    JSValueRef value = JSValueMakeString(context, string);
    JSStringRelease(string);
    return value;
}

// The FPSCR as mffs reads it.
uint32_t readFPSCR()
{
    double image;
    __asm__ volatile("mffs %0" : "=f"(image));
    uint64_t bits;
    memcpy(&bits, &image, sizeof bits);
    return static_cast<uint32_t>(bits);
}

// The DFG's compile totals, in a flavor that has it, then the last line.
void logDone()
{
    if (JSC::RegExpJITWiiU::logDFGSummary)
        JSC::RegExpJITWiiU::logDFGSummary();
    logLine("done, HOME to quit");
}

// Runs each JS case script through jscases/runner.js and logs how it did against the reference as soon
// as it's done, so a crash leaves the scripts before it in results.txt.
void runJSJSCases(JSGlobalContextRef context)
{
    JSCasesCompare::Tally tally;
    // The weak symbols are there only in a flavor with the baseline JIT or the DFG.
    tally.tier = JSCasesCompare::tierName(getenv("WEBKIT_JIT"), getenv("WEBKIT_DFG"),
        !!JSC::RegExpJITWiiU::canCompileBaselineHere, !!JSC::RegExpJITWiiU::logDFGSummary);
    // Asked before the scripts, which can fill the pool by the end.
    bool couldCompile = JSC::RegExpJITWiiU::canCompileBaselineHere && JSC::RegExpJITWiiU::canCompileBaselineHere();
    const char* only = getenv("JSCTEST_JS_CASE");
    std::string filter = only ? only : "";
    reportLine(format("js cases: on, tier %s, %u scripts%s", tally.tier.c_str(), kJSCasesScriptCount, filter.empty() ? "" : (", only " + filter).c_str()));
    if (evaluate(context, kJSCasesRunnerJS, "jscases/runner.js") < 0)
        return;
    JSObjectRef function = JSValueToObject(context, globalProperty(context, "runJSCasesSource"), nullptr);
    if (!function || !JSObjectIsFunction(context, function)) {
        reportLine("js cases: runJSCasesSource is missing");
        return;
    }
    JSCasesCompare::Reference reference = JSCasesCompare::parse(kJSCasesReferenceTXT);
    JSCasesCompare::Reference expected = JSCasesCompare::parse(kJSCasesExpectedTXT);
    if (!filter.empty())
        std::erase_if(reference.names, [&](const std::string& name) { return !JSCasesCompare::selected(filter, name); });
    std::vector<std::pair<double, const char*>> times;
    double start = nowMs();
    for (unsigned i = 0; i < kJSCasesScriptCount; ++i) {
        const JSCasesScript& script = kJSCasesScripts[i];
        if (!filter.empty() && !JSCasesCompare::selected(filter, script.name))
            continue;
        JSValueRef arguments[] = { makeString(context, script.name), makeString(context, script.source) };
        JSValueRef exception = nullptr;
        JSObjectCallAsFunction(context, function, nullptr, 2, arguments, &exception);
        // An async test has settled by now: the call above drained the microtasks when it dropped
        // the API lock.
        std::string record = exception ? std::string(script.name) + " runner threw " + toStdString(context, exception) : toStdString(context, globalProperty(context, "jsCasesRecord"));
        if (record.empty())
            record = std::string(script.name) + " (never settled)";
        std::string line = JSCasesCompare::check(reference, record, tally);
        bool mismatch = line.compare(0, 4, "PASS") != 0;
        if (mismatch)
            reportLine(line);
        else
            logLine(line);
        if (!filter.empty() && !exception) {
            std::string full = toStdString(context, globalProperty(context, "jsCasesFull"));
            std::string got = full.substr(std::min(full.size(), strlen(script.name) + 1));
            auto want = expected.values.find(script.name);
            for (const auto& caseLine : JSCasesCompare::caseLines(script.name, got, want == expected.values.end() ? nullptr : &want->second))
                logLine(caseLine);
        } else if (mismatch && !exception)
            logLine("  run gave: " + toStdString(context, globalProperty(context, "jsCasesFull")).substr(0, 2000));
        times.emplace_back(JSValueToNumber(context, globalProperty(context, "jsCasesMs"), nullptr), script.name);
    }
    double ms = nowMs() - start;
    unsigned dfgCompiles = JSC::RegExpJITWiiU::successfulDFGCompiles ? JSC::RegExpJITWiiU::successfulDFGCompiles() : 0;
    JSCasesCompare::checkTier(tally, couldCompile, dfgCompiles, filter.empty());
    reportLine(format("js cases tier check: jit %s at the start, %u DFG compiles gave code", couldCompile ? "could compile" : "couldn't compile", dfgCompiles));
    for (const auto& line : JSCasesCompare::finish(reference, tally))
        reportLine(line);
    std::sort(times.begin(), times.end(), [](const auto& a, const auto& b) { return a.first > b.first; });
    std::string slowest = "js cases slowest:";
    for (size_t i = 0; i < times.size() && i < 5; ++i)
        slowest += format(" %s %.0f ms", times[i].second, times[i].first);
    reportLine(slowest);
    reportLine(format("js cases %s: %.1f s, %s", tally.tier.c_str(), ms / 1000, tally.ok() ? "all PASS" : "MISMATCH"));
}

JSValueRef hostThrow(JSContextRef context, JSObjectRef, JSObjectRef, size_t, const JSValueRef[], JSValueRef* exception)
{
    JSStringRef message = JSStringCreateWithUTF8CString("from the host");
    JSValueRef argument = JSValueMakeString(context, message);
    JSStringRelease(message);
    *exception = JSObjectMakeError(context, 1, &argument, nullptr);
    return JSValueMakeUndefined(context);
}

// Runs exceptions.js, then throws that end in the API: uncaught at the top of a script, from deep
// in one, and from a host function, caught in JS and not.
void runExceptionCases(JSGlobalContextRef context)
{
    logLine("exceptions: on");
    addFunction(context, "hostThrow", hostThrow);
    double ms = evaluate(context, kExceptionsJS, "exceptions.js");
    logLine(format("exceptions.js: %.1f ms%s", ms < 0 ? -ms : ms, ms < 0 ? " (threw)" : ""));

    // The async cases settle when the evaluate above drops the API lock.
    JSStringRef doneName = JSStringCreateWithUTF8CString("exceptionsDone");
    JSValueRef done = JSObjectGetProperty(context, JSContextGetGlobalObject(context), doneName, nullptr);
    JSStringRelease(doneName);
    if (!JSValueToBoolean(context, done))
        logLine("exceptions: the async cases never settled");

    struct ApiCase {
        const char* name;
        const char* source;
        bool shouldThrow;
    };
    const ApiCase apiCases[] = {
        { "api uncaught at top", "throw new Error('top')", true },
        { "api uncaught 200 frames down", "nested(200, 'deep')", true },
        { "api uncaught in map", "[1, 2].map(function () { JSON.parse('{'); })", true },
        { "api host throw uncaught", "hostThrow()", true },
        { "api host throw caught", "try { hostThrow(); throw 0; } catch (e) { if (!(e instanceof Error)) throw e; }", false },
        { "api host throw through map", "try { [1].map(hostThrow); throw 0; } catch (e) { if (!(e instanceof Error)) throw e; }", false },
        { "api after the throws", "nested(5, 'x')", true },
    };
    unsigned passed = 0, failed = 0;
    for (const auto& apiCase : apiCases) {
        bool threw = evaluate(context, apiCase.source, apiCase.name) < 0;
        bool ok = threw == apiCase.shouldThrow;
        ++(ok ? passed : failed);
        logLine(format("exc %s %s", apiCase.name, ok ? "ok" : "FAIL"));
    }
    logLine(format("exceptions api: %u cases, %u passed, %u failed", passed + failed, passed, failed));
}

double parseJSON(JSGlobalContextRef context, const std::string& source)
{
    JSStringRef text = JSStringCreateWithUTF8CString(source.c_str());
    double start = nowMs();
    JSValueRef value = JSValueMakeFromJSONString(context, text);
    double elapsed = nowMs() - start;
    JSStringRelease(text);
    return value ? elapsed : -elapsed;
}

std::vector<std::string> scriptList()
{
    std::string scripts = std::string(kDir) + "/scripts";
    std::vector<std::string> names;
    std::string order;
    if (readFile(scripts + "/order.txt", order)) {
        size_t start = 0;
        while (start < order.size()) {
            size_t end = order.find('\n', start);
            if (end == std::string::npos)
                end = order.size();
            std::string line = order.substr(start, end - start);
            if (!line.empty() && line.back() == '\r')
                line.pop_back();
            if (!line.empty() && line[0] != '#')
                names.push_back(line);
            start = end + 1;
        }
        return names;
    }
    if (DIR* dir = opendir(scripts.c_str())) {
        while (dirent* entry = readdir(dir)) {
            std::string name = entry->d_name;
            if (name.size() > 3 && (name.ends_with(".js") || name.ends_with(".json")))
                names.push_back(name);
        }
        closedir(dir);
    }
    std::sort(names.begin(), names.end());
    return names;
}

int runTests(int, const char**)
{
    logLine(format("JSC thread on core %u, MEM2 %u KiB, malloc in use %u KiB", OSGetCoreId(), mem2Size() / 1024, usedHeap() / 1024));

    // WTF keeps its per-thread state in pthread keys, which wut only has through the port's hooks.
    // A key made after one is deleted gets its index, and has to read null there, or WTF takes the
    // old value for its Thread.
    pthread_key_t key;
    int keyError = pthread_key_create(&key, nullptr);
    if (!keyError)
        keyError = pthread_setspecific(key, &key);
    bool keyWorks = !keyError && pthread_getspecific(key) == &key;
    if (!keyError)
        pthread_key_delete(key);
    pthread_key_t reused;
    if (!keyError && !pthread_key_create(&reused, nullptr)) {
        keyWorks = keyWorks && !pthread_getspecific(reused);
        pthread_key_delete(reused);
    }
    logLine(format("pthread keys: %s", keyError ? "broken" : keyWorks ? "ok" : "wrong value"));

    std::string icuData;
    if (readFile(std::string(kDir) + "/icudt70b.dat", icuData)) {
        // ICU keeps the pointer, so the copy has to live as long as the app does.
        void* data = memalign(16, icuData.size());
        memcpy(data, icuData.data(), icuData.size());
        UErrorCode error = U_ZERO_ERROR;
        udata_setCommonData(data, &error);
        logLine(format("ICU data: %u bytes, %s", static_cast<unsigned>(icuData.size()), u_errorName(error)));
        icuData.clear();
        icuData.shrink_to_fit();
    } else
        logLine("ICU data: none on the SD card");

    exportEnvironment();
    if (switchOn("JSCTEST_APP_HEAP"))
        applyAppHeap();
    // One marker and no concurrent GC keep JSC on this thread.
    setenv("JSC_numberOfGCMarkers", "1", 1);
    setenv("JSC_useConcurrentGC", "false", 1);

    // The pool's thread is the only one that gets the JIT, and this isn't WTF's main thread, so it
    // claims the pool before the first VM. The engine's JIT isn't in every flavor, hence weak.
    if (JSC::RegExpJITWiiU::claimPoolForThisThread && JSC::RegExpJITWiiU::claimPoolForThisThread())
        logLine(format("JIT pool owned by the JSC thread on core %u", OSGetCoreId()));

    logLine(jsctest::fpscr::describe(readFPSCR()));
    if (switchOn("JSCTEST_FP_IEEE")) {
        // NI is FPSCR bit 29; with it set the FPU puts 0 where a subnormal result belongs. RN, bits
        // 30 and 31, cleared is round to nearest.
        __asm__ volatile("mtfsb0 29\n\tmtfsb0 30\n\tmtfsb0 31" ::: "memory");
        uint32_t after = readFPSCR();
        logLine(jsctest::fpscr::describe(after) + " after JSCTEST_FP_IEEE, " + (jsctest::fpscr::readyForJavaScript(after) ? "IEEE" : "still not IEEE"));
    }

    logLine("creating the context");
    uint32_t heapBefore = usedHeap();
    double start = nowMs();
    JSGlobalContextRef context = JSGlobalContextCreate(nullptr);
    logLine(format("context: %.1f ms, heap +%u KiB", nowMs() - start, (usedHeap() - heapBefore) / 1024));

    addFunction(context, "now", hostNow);
    addFunction(context, "print", hostPrint);
    jsctest::installGCProbe(context);
    jsctest::startMemoryWatchdog(context);
    evaluate(context, "var self = this; var window = this;", "globals");

    if (switchOn("JSCTEST_REGEXP_JIT"))
        logLine("regexp JIT: not built in");
    if (switchOn("JSCTEST_EXCEPTIONS")) {
        runExceptionCases(context);
        collectAtEnd(context);
        finishRun();
        return 0;
    }
    if (switchOn("JSCTEST_MEMORY_GROW")) {
        double ms = evaluate(context, kMemoryGrowJS, "memory grow");
        logLine(format("memory grow: %s after %.1f ms, guard stops %u", ms < 0 ? "stopped" : "finished", ms < 0 ? -ms : ms,
            static_cast<unsigned>(Biscotti::memoryGuardStops())));
        evaluate(context, "kept = null;", "let go");
        jsctest::serviceMemoryWatchdog();
        JSGarbageCollect(context);
        logLine(format("malloc in use after GC: %u KiB", usedHeap() / 1024));
        logLine("done, HOME to quit");
        finished = true;
        return 0;
    }
    if (switchOn("JSCTEST_MEMORY_STRESS")) {
        double ms = evaluate(context, kMemoryStressJS, "memorystress.js");
        logLine(format("memorystress.js: %.1f ms%s", ms < 0 ? -ms : ms, ms < 0 ? " (threw)" : ""));
        JSGarbageCollect(context);
        logLine(format("malloc in use after GC: %u KiB", usedHeap() / 1024));
        logLine("done, HOME to quit");
        finished = true;
        return 0;
    }
    if (switchOn("JSCTEST_JS_CORPUS")) {
        runJSJSCases(context);
        finishRun();
        return 0;
    }
    if (switchOn("JSCTEST_REGEXP_CASES")) {
        runRegexpJSCases(context);
        finishRun();
        return 0;
    }

    logLine("suite, scale 1:");
    double suite = evaluate(context, kSuiteJS, "suite.js");
    if (suite >= 0)
        evaluate(context, "var r = runSuite(1), t = 0; for (var i = 0; i < r.length; i++) t += r[i].ms; print('suite total ' + t.toFixed(1) + ' ms');", "run");

    std::vector<std::string> names = scriptList();
    std::unique_ptr<jsctest::BytecodeCache> cache;
    if (switchOn("JSCTEST_BYTECODE_CACHE")) {
        cache = std::make_unique<jsctest::BytecodeCache>(std::string(kDir) + "/jscache", logLine);
        logLine("bytecode cache: on, " + std::string(kDir) + "/jscache");
    } else
        logLine("bytecode cache: off");
    double total = 0;
    for (auto& name : names) {
        std::string source;
        logLine("loading " + name);
        if (!readFile(std::string(kDir) + "/scripts/" + name, source)) {
            logLine("missing: " + name);
            continue;
        }
        logLine(format("  read %u bytes, malloc in use %u KiB", static_cast<unsigned>(source.size()), usedHeap() / 1024));
        if (!name.ends_with(".json")) {
            // Parsing on its own first says whether a crash is in the parser or in running the code.
            JSStringRef script = JSStringCreateWithUTF8CString(source.c_str());
            JSValueRef exception = nullptr;
            double parseStart = nowMs();
            bool parsed = JSCheckScriptSyntax(context, script, nullptr, 1, &exception);
            logLine(format("  syntax %s %.1f ms", parsed ? "ok" : "error", nowMs() - parseStart));
            JSStringRelease(script);
        }
        double ms = name.ends_with(".json") ? parseJSON(context, source) : cache ? evaluateCached(*cache, context, source, name) : evaluate(context, source, name);
        total += ms < 0 ? -ms : ms;
        logLine(format("load %s %.1f ms%s", name.c_str(), ms < 0 ? -ms : ms, ms < 0 ? " (failed)" : ""));
        jsctest::serviceMemoryWatchdog();
    }
    if (!names.empty())
        logLine(format("load total %.1f ms", total));
    if (cache) {
        endStep("before the bytecode cache's finish");
        cache->finish();
        endStep("after the bytecode cache's finish");
    }

    collectAtEnd(context);
    logLine(format("malloc in use after GC: %u KiB", usedHeap() / 1024));
    finishRun();
    return 0;
}

} // namespace

// Every RELEASE_ASSERT and CRASH() in this build of WTF and JavaScriptCore ends in abort(), and so
// does libstdc++'s terminate, but wut's abort only puts "Abort called" on the screen. The link wraps
// abort (-Wl,--wrap=abort) so the call stack gets into results.txt first. Most asserts inline down
// to a call to abort at the assert itself, so the first address is the assert. The addresses are
// where the loader put the RPX, and the __wrap_abort one lines them up with the ELF.
extern "C" [[noreturn]] void __real_abort();
extern "C" [[noreturn]] void __wrap_abort()
{
    // No locks and no allocation: the abort can come from a failed allocation or with the log
    // lock held.
    if (FILE* file = resultsFile) {
        fprintf(file, "abort called from %p, __wrap_abort at %p\n", __builtin_return_address(0), reinterpret_cast<void*>(&__wrap_abort));
        OSThread* thread = OSGetCurrentThread();
        auto low = reinterpret_cast<uintptr_t>(thread->stackEnd);
        auto high = reinterpret_cast<uintptr_t>(thread->stackStart);
        // A frame starts with the caller's stack pointer, and a function saves its return address
        // one word into its caller's frame.
        auto* frame = static_cast<uintptr_t*>(__builtin_frame_address(0));
        for (unsigned depth = 0; depth < 64; ++depth) {
            uintptr_t next = frame[0];
            if (next <= reinterpret_cast<uintptr_t>(frame) || next < low || next + 8 > high)
                break;
            frame = reinterpret_cast<uintptr_t*>(next);
            fprintf(file, "  from %08x\n", static_cast<unsigned>(frame[1]));
        }
        fflush(file);
    }
    __real_abort();
}

int main(int, char**)
{
    WHBProcInit();
    WHBLogConsoleInit();

    std::string dir = kDir;
    resultsFile = fopen((dir + "/results.txt").c_str(), "w");
    logLine(resultsFile ? "writing " + dir + "/results.txt" : "can't write " + dir + "/results.txt");
    // libstdc++'s terminate says what was thrown on stderr, and JavaScriptCore logs there too.
    if (freopen((dir + "/stderr.txt").c_str(), "w", stderr))
        setvbuf(stderr, nullptr, _IONBF, 0);

    bool watchdog = switchOn("JSCTEST_WATCHDOG");
    endSteps = watchdog;

    static OSThread thread;
    void* stack = memalign(16, kStackSize);
    bool started = stack && OSCreateThread(&thread, runTests, 0, nullptr, static_cast<uint8_t*>(stack) + kStackSize, kStackSize, 17, OS_THREAD_ATTRIB_AFFINITY_CPU1);
    if (watchdog) {
        bool watching = jsctest::hangwatch::start(started ? &thread : nullptr, OSGetCurrentThread());
        reportLine(format("watchdog: %s, alarm on core %u, malloc lock at %08x, WTF stoppedThreadCount at %08x", watching ? "on" : "couldn't start",
            OSGetCoreId(), static_cast<unsigned>(jsctest::hangwatch::mallocLockAddress()), static_cast<unsigned>(jsctest::hangwatch::stoppedThreadCountAddress())));
    }
    if (started)
        OSResumeThread(&thread);
    else
        logLine("couldn't start the JSC thread");

    unsigned idle = 0;
    while (WHBProcIsRunning()) {
        jsctest::hangwatch::mainLoopPass();
        bool changed = false;
        {
            std::lock_guard<std::mutex> locker(logLock);
            for (auto& line : pendingLines)
                WHBLogPrint(line.c_str());
            changed = !pendingLines.empty();
            pendingLines.clear();
        }
        // Drawing only when there's something new, and once a second to come back from HOME, keeps
        // the main thread off the core JSC is timed on.
        if (changed || !(idle++ % 20))
            WHBLogConsoleDraw();
        OSSleepTicks(OSMillisecondsToTicks(50));
    }
    jsctest::hangwatch::stop();

    if (started && finished)
        OSJoinThread(&thread, nullptr);
    if (resultsFile)
        fclose(resultsFile);
    WHBLogConsoleFree();
    WHBProcShutdown();
    return 0;
}
