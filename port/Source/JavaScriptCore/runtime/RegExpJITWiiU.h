#pragma once

// The three JIT switches, WEBKIT_REGEXP_JIT, WEBKIT_JIT and WEBKIT_DFG in env.txt, all read the
// same way: unset or 1 is on, 0 is off, debug is on with extra logging. Any other value is off.
// WEBKIT_JIT and WEBKIT_DFG only do something in a build that has the baseline JIT or the DFG; in
// one that doesn't, the pool setup logs that once. WEBKIT_DFG needs the baseline JIT on too.
//
// WEBKIT_REGEXP_JIT: on compiles the regexps the 32-bit YARR JIT takes into the codegen area, off
// interprets every regexp, debug does what on does and also runs the interpreter on every JIT
// match and logs any difference. With no codegen area, or a thread that isn't pinned to the
// codegen core, the regexps run on the interpreter either way. Only WTF's main thread, the one
// that initialized WebCore (or the thread that claimed the pool), compiles, and only while it's
// pinned to the codegen core and is the thread that set the pool up; any other thread interprets.
// A VM's regexps run on the thread that owns the VM, so JIT code runs where it was compiled.

#include "JSExportMacros.h"
#include <atomic>
#include <cstdlib>
#include <cstring>
#include <wtf/Compiler.h>
#include <wtf/Platform.h>

#if OS(WIIU) && ENABLE(YARR_JIT)

namespace JSC {
namespace RegExpJITWiiU {

enum class Mode : int8_t { Off, On, Debug };

// Why a regexp ran on the interpreter when the JIT is on. The YARR JIT's own reasons
// (JITFailureReason) come on top of these.
enum class Refusal : uint8_t { None, Off, Thread, Core, Area };

inline std::atomic<int8_t>& modeState()
{
    static std::atomic<int8_t> s { -1 };
    return s;
}

// A switch's mode from its value in the environment.
inline Mode modeOf(const char* v)
{
    if (!v)
        return Mode::On;
    if (!strcmp(v, "debug"))
        return Mode::Debug;
    return !strcmp(v, "1") ? Mode::On : Mode::Off;
}

NEVER_INLINE inline Mode readMode()
{
    Mode m = modeOf(getenv("WEBKIT_REGEXP_JIT"));
    modeState().store(static_cast<int8_t>(m), std::memory_order_relaxed);
    return m;
}

ALWAYS_INLINE Mode mode()
{
    int8_t s = modeState().load(std::memory_order_relaxed);
    if (s >= 0) [[likely]]
        return static_cast<Mode>(s);
    return readMode();
}

ALWAYS_INLINE bool debug()
{
    return mode() == Mode::Debug;
}

// Sets the pool up on this thread, which then owns it even if WTF doesn't call it the main thread.
// For an app that runs JavaScript on its own thread: call it there, pinned to the codegen core,
// before the first VM. Does nothing with WEBKIT_REGEXP_JIT=0 and WEBKIT_JIT=0, and returns
// whether this thread owns the pool.
JS_EXPORT_PRIVATE bool claimPoolForThisThread();

// The switch is on and the codegen area hasn't failed. Options::useRegExpJIT follows this.
JS_EXPORT_PRIVATE bool allowed();

// Whether this thread may compile a regexp now. Logs the first refusal of each kind.
JS_EXPORT_PRIVATE Refusal canCompileHere();

JS_EXPORT_PRIVATE const char* refusalName(Refusal);

// Whether this is the thread that set the codegen pool up, or no thread has yet. Only that thread
// allocates from the pool or opens a write window.
JS_EXPORT_PRIVATE bool onPoolThread();

#if ENABLE(JIT)
// WEBKIT_JIT in env.txt: unset or 1 runs the baseline JIT in a build that has it, 0 keeps every
// function on the LLInt, debug does what 1 does and also validates bytecode as it's generated and
// logs every function it compiles with its code's address range. Its code goes in the same pool
// under the same thread and core rule, and WEBKIT_REGEXP_JIT still decides regexps on its own.
// With no codegen area or the wrong core, the pool setup logs why and everything stays on the
// LLInt and the regexp interpreter.
NEVER_INLINE inline Mode baselineJITMode()
{
    static std::atomic<int8_t> s { -1 };
    int8_t v = s.load(std::memory_order_relaxed);
    if (v < 0) {
        v = static_cast<int8_t>(modeOf(getenv("WEBKIT_JIT")));
        s.store(v, std::memory_order_relaxed);
    }
    return static_cast<Mode>(v);
}

inline bool baselineJITRequested()
{
    return baselineJITMode() != Mode::Off;
}

// Whether this thread may compile a function with the baseline JIT now. Logs the first refusal of
// each kind. Past the pool's reserve line it refuses too, so a function isn't compiled only to find
// no room for its code.
JS_EXPORT_PRIVATE bool canCompileBaselineHere();

// Whether a VM on this thread gets the baseline JIT when WEBKIT_JIT asks for it: only on the pool's
// thread. A VM's code runs on the thread that owns it, so any other thread's VM, a worker's or a
// worklet's, gets no thunks and runs on the LLInt. Logs the first time it says no.
JS_EXPORT_PRIVATE bool baselineJITOnThisThread();

// With WEBKIT_JIT=debug, logs a function the baseline JIT just compiled: its name and hash, where
// its code went and how full the pool is, so a crash PC in the pool names the function.
JS_EXPORT_PRIVATE void noteBaselineCompile(const char* nameWithHash, const void* start, size_t size);
#endif

#if ENABLE(DFG_JIT)
// WEBKIT_DFG in env.txt: unset or 1 lets functions the baseline JIT runs tier up to the DFG JIT in
// a build that has it, 0 keeps them on the baseline JIT, debug does what 1 does and also logs every
// DFG compile, OSR exit and OSR entry. It needs WEBKIT_JIT on too. The DFG compiles on the thread
// the baseline JIT compiles on, under the same thread and core rule, into the same pool, and never
// on a thread of its own.
NEVER_INLINE inline Mode dfgJITMode()
{
    static std::atomic<int8_t> s { -1 };
    int8_t v = s.load(std::memory_order_relaxed);
    if (v < 0) {
        v = static_cast<int8_t>(modeOf(getenv("WEBKIT_DFG")));
        s.store(v, std::memory_order_relaxed);
    }
    return static_cast<Mode>(v);
}

inline bool dfgJITRequested()
{
    return dfgJITMode() != Mode::Off;
}

// Counts a DFG compile and its time. With WEBKIT_DFG=debug, logs it with its code's size and the
// pool's use. start is null for a compile that failed.
JS_EXPORT_PRIVATE void noteDFGCompile(const char* nameWithHash, unsigned bytecodeIndex, const void* start, size_t size, uint64_t microseconds);

// With WEBKIT_DFG=debug, logs an OSR exit the first time it's taken, and an OSR entry into DFG code
// from a loop.
JS_EXPORT_PRIVATE void noteDFGExit(const char* nameWithHash, const char* kind, unsigned bytecodeIndex);
JS_EXPORT_PRIVATE void noteDFGOSREntry(const char* nameWithHash, unsigned bytecodeIndex);

// Logs the DFG's compile count, mean and longest compile time and its code's total size. Every
// 64th compile logs it too.
JS_EXPORT_PRIVATE void logDFGSummary();

// The DFG compiles that produced code so far.
JS_EXPORT_PRIVATE unsigned successfulDFGCompiles();
#endif

} // namespace RegExpJITWiiU
} // namespace JSC

#endif
