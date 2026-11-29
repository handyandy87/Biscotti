#include "config.h"
#include "ExecutableAllocator.h"

#if OS(WIIU) && ENABLE(YARR_JIT)

#include "PPCAssembler.h"
#include "RegExpJITWiiU.h"
#include <atomic>
#include <coreinit/cache.h>
#include <coreinit/codegen.h>
#include <coreinit/core.h>
#include <coreinit/debug.h>
#include <coreinit/thread.h>
#include <coreinit/time.h>
#include <wiiucompat.h>
#include <wtf/Function.h>
#include <wtf/MainThread.h>
#include <wtf/MetaAllocator.h>
#include <wtf/StdLibExtras.h>
#include <wtf/Vector.h>

namespace JSC {

// How much of the codegen area the pool takes, from its start. A compiled regexp is a few hundred
// bytes per mode. The baseline JIT's thunks and functions share the pool, so that build takes
// more of the area.
#if ENABLE(JIT)
static constexpr size_t poolBytes = 16 * MB;
#else
static constexpr size_t poolBytes = 2 * MB;
#endif

// The end of the pool only takes allocations that must succeed: the JIT's thunks, which JSC
// crashes without. Functions, inline caches and regexps can fail, and stop short of it.
#if ENABLE(JIT)
static constexpr size_t mustSucceedReserve = 2 * MB;
#else
static constexpr size_t mustSucceedReserve = 0;
#endif
static constexpr size_t canFailLimit = poolBytes - mustSucceedReserve;

// What the notes say the OS gives an Aroma app: 32 MiB at 0x01800000, codegen on core 1, with the
// core id in the low bits of OSGetCodegenCore's value (cos.xml has 0x80000001). The codegen probe
// hasn't confirmed any of it on the console yet, so these only decide which log line says so; the
// pool uses what the OS returns.
static constexpr uintptr_t expectedAreaStart = 0x01800000;
static constexpr uint32_t expectedAreaSize = 32 * MB;
static constexpr uint32_t codegenCoreIdMask = 0x3;
static constexpr uint32_t expectedCodegenCoreId = 1;

// The first few windows log how long the two switches and the flush took.
static constexpr unsigned timedWindows = 3;

namespace {

class CodegenPool final : public WTF::MetaAllocator {
public:
    CodegenPool(Lock& lock, void* start, size_t size)
        : MetaAllocator(lock, jitAllocationGranule)
    {
        addFreshFreeSpace(start, size);
    }

private:
    // The pool never grows past what the constructor gave it; allocate() returns null instead.
    FreeSpacePtr allocateNewSpace(size_t&) final { return { }; }
    // The area is mapped for the life of the process, so there's nothing to commit.
    void notifyNeedPage(void*, size_t) final { }
    void notifyPageIsFree(void*, size_t) final { }
};

struct Pool {
    // setupLock guards the one-time setup. lock is the MetaAllocator's, which takes it itself, so
    // it's never held around a MetaAllocator call: WTF::Lock isn't recursive.
    Lock setupLock;
    Lock lock;
    CodegenPool* allocator { nullptr };
    uint8_t* start { nullptr };
    uint8_t* end { nullptr };
    uint32_t coreId { 0 };
    // The thread that set the pool up, set before valid.
    std::atomic<OSThread*> owner { nullptr };
    // Set by claimPoolForThisThread(): the owner may be a thread WTF doesn't call the main thread.
    std::atomic<bool> ownerClaimed { false };
    bool tried { false };
    std::atomic<bool> valid { false };
    std::atomic<bool> fullLogged { false };
    std::atomic<bool> reserveLogged { false };
    std::atomic<bool> offThreadLogged { false };

    // The write window. Only the thread that opened it writes, and nothing runs from the area while
    // it's open.
    std::atomic<bool> writing { false };
    OSThread* writer { nullptr };
    const uint8_t* windowStart { nullptr };
    const uint8_t* windowEnd { nullptr };
    OSTime windowOpened { 0 };
    unsigned windows { 0 };
};

Pool& pool()
{
    static NeverDestroyed<Pool> p;
    return p;
}

std::atomic<bool> refusalLogged[5];

#if !ENABLE(DFG_JIT)
// Whether env.txt set a switch to something other than off.
bool switchAsked(const char* name)
{
    const char* v = getenv(name);
    return v && strcmp(v, "0");
}
#endif

#if ENABLE(JIT)
// What env.txt has a switch at for a log line about it being off. Unset is on, so an off switch has
// a value.
const char* switchValue(const char* name)
{
    const char* v = getenv(name);
    return v ? v : "0";
}
#endif

// One line with the interpreter this build has and what each JIT came to, once per start, in the
// app's log.txt and the system log. A JIT only runs with the pool up, and the DFG only with the
// baseline JIT.
void logTiers(const Pool& p)
{
    static std::atomic<bool> logged { false };
    if (logged.exchange(true))
        return;
    bool up = p.valid.load();
    auto state = [up](RegExpJITWiiU::Mode m) -> const char* {
        if (!up || m == RegExpJITWiiU::Mode::Off)
            return "off";
        return m == RegExpJITWiiU::Mode::Debug ? "debug" : "on";
    };
#if ENABLE(JIT)
    const char* baseline = state(RegExpJITWiiU::baselineJITMode());
#else
    const char* baseline = "not built";
#endif
#if ENABLE(DFG_JIT)
    const char* dfg = RegExpJITWiiU::baselineJITRequested() ? state(RegExpJITWiiU::dfgJITMode()) : "off";
#else
    const char* dfg = "not built";
#endif
#if ENABLE(C_LOOP)
    const char* interpreter = "cloop";
#else
    const char* interpreter = "llint asm";
#endif
    wiiu_diag_line(WIIU_LOG_INFO, "js tiers: %s, baseline jit %s, dfg jit %s, regexp jit %s", interpreter, baseline,
        dfg, state(RegExpJITWiiU::mode()));
}

} // namespace

static void setUpPool(Pool& p)
{
    // A build without the baseline JIT or the DFG ignores their switches, and says so once when
    // env.txt sets one.
#if !ENABLE(JIT)
    if (switchAsked("WEBKIT_JIT") || switchAsked("WEBKIT_DFG"))
        OSReport("baseline jit: not in this build, WEBKIT_JIT and WEBKIT_DFG do nothing\n");
#elif !ENABLE(DFG_JIT)
    if (switchAsked("WEBKIT_DFG"))
        OSReport("dfg jit: not in this build, WEBKIT_DFG does nothing\n");
#endif

    void* base = nullptr;
    uint32_t size = 0;
    OSGetCodegenVirtAddrRange(&base, &size);
    uint32_t core = OSGetCodegenCore();
    OSReport("regexp jit: codegen area %p size 0x%08x core 0x%08x mode %u sec mode %u\n",
        base, static_cast<unsigned>(size), static_cast<unsigned>(core),
        static_cast<unsigned>(OSGetCodegenMode()), static_cast<unsigned>(OSGetSecCodeGenMode()));
    if (reinterpret_cast<uintptr_t>(base) != expectedAreaStart || size != expectedAreaSize || (core & codegenCoreIdMask) != expectedCodegenCoreId)
        OSReport("regexp jit: the area or core isn't the 0x%08x, 0x%08x, core %u the notes have\n",
            static_cast<unsigned>(expectedAreaStart), static_cast<unsigned>(expectedAreaSize), static_cast<unsigned>(expectedCodegenCoreId));
    if (!base || size < poolBytes) {
        OSReport("regexp jit: no codegen area, interpreting\n");
        return;
    }
    // The OS only lets the codegen core switch the area, and another core writing to it faults the
    // console. The thread has to be pinned there too, or it could move between the check and the
    // switch.
    uint32_t coreId = core & codegenCoreIdMask;
    uint32_t affinity = OSGetThreadAffinity(OSGetCurrentThread()) & OS_THREAD_ATTRIB_AFFINITY_ANY;
    if (OSGetCoreId() != coreId || affinity != (1u << coreId)) {
        OSReport("regexp jit: set up on core %u with affinity 0x%x, not pinned to the codegen core %u, interpreting\n",
            static_cast<unsigned>(OSGetCoreId()), static_cast<unsigned>(affinity), static_cast<unsigned>(coreId));
        return;
    }

    // The pool starts executable: nothing gets written outside a window.
    if (!OSSwitchSecCodeGenMode(CODEGEN_R_X)) {
        OSReport("regexp jit: switch to R-X refused, interpreting\n");
        return;
    }

    p.start = static_cast<uint8_t*>(base);
    p.end = p.start + poolBytes;
    p.coreId = coreId;
    p.allocator = new CodegenPool(p.lock, base, poolBytes);
    p.owner.store(OSGetCurrentThread());
    p.valid.store(true);
    OSReport("regexp jit: pool %p-%p on core %u, mode %s\n", p.start, p.end, static_cast<unsigned>(p.coreId),
        RegExpJITWiiU::debug() ? "debug" : "on");
#if ENABLE(JIT)
    if (RegExpJITWiiU::baselineJITRequested())
        OSReport("baseline jit: %s, compiling on core %u, %u KiB of the pool for functions\n",
            RegExpJITWiiU::baselineJITMode() == RegExpJITWiiU::Mode::Debug ? "debug" : "on",
            static_cast<unsigned>(p.coreId), static_cast<unsigned>(canFailLimit / KB));
    else
        OSReport("baseline jit: off, WEBKIT_JIT=%s\n", switchValue("WEBKIT_JIT"));
#endif
#if ENABLE(DFG_JIT)
    if (!RegExpJITWiiU::dfgJITRequested())
        OSReport("dfg jit: off, WEBKIT_DFG=%s\n", switchValue("WEBKIT_DFG"));
    else if (!RegExpJITWiiU::baselineJITRequested())
        OSReport("dfg jit: off, it needs the baseline JIT and WEBKIT_JIT=%s turned that off\n", switchValue("WEBKIT_JIT"));
    else
        OSReport("dfg jit: %s, compiling on core %u with the baseline JIT, no compile thread\n",
            RegExpJITWiiU::dfgJITMode() == RegExpJITWiiU::Mode::Debug ? "debug" : "on", static_cast<unsigned>(p.coreId));
#endif
}

void ExecutableAllocator::initializeUnderlyingAllocator()
{
    Pool& p = pool();
    Locker locker { p.setupLock };
    if (p.tried)
        return;
    p.tried = true;
    setUpPool(p);
    logTiers(p);
}

bool ExecutableAllocator::isValid() const
{
    return pool().valid.load();
}

RefPtr<ExecutableMemoryHandle> ExecutableAllocator::allocate(size_t sizeInBytes, JITCompilationEffort effort)
{
    Pool& p = pool();
    if (!p.valid.load())
        return nullptr;
    // Every compile and thunk off the pool's thread is turned away before it gets here.
    if (p.owner.load() != OSGetCurrentThread()) {
        if (!p.offThreadLogged.exchange(true))
            OSReport("jit: %u bytes asked for on thread %p, not the pool's, refused\n", static_cast<unsigned>(sizeInBytes), OSGetCurrentThread());
        return nullptr;
    }
    if (effort == JITCompilationCanFail && mustSucceedReserve && p.allocator->bytesAllocated() + sizeInBytes > canFailLimit) {
        if (!p.reserveLogged.exchange(true))
            OSReport("jit: pool at %u KiB, %u asked, the last %u KiB stay for thunks, interpreting what doesn't fit\n",
                static_cast<unsigned>(p.allocator->bytesAllocated() / KB), static_cast<unsigned>(sizeInBytes),
                static_cast<unsigned>(mustSucceedReserve / KB));
        return nullptr;
    }
    auto result = p.allocator->allocate(sizeInBytes);
    if (!result && !p.fullLogged.exchange(true))
        OSReport("regexp jit: pool full (%u bytes in use, %u asked), interpreting what doesn't fit\n",
            static_cast<unsigned>(p.allocator->bytesAllocated()), static_cast<unsigned>(sizeInBytes));
    return result;
}

bool ExecutableAllocator::isValidExecutableMemory(const AbstractLocker& locker, void* address)
{
    Pool& p = pool();
    return p.valid.load() && p.allocator->isInAllocatedMemory(locker, address);
}

size_t ExecutableAllocator::committedByteCount()
{
    Pool& p = pool();
    return p.valid.load() ? p.allocator->bytesAllocated() : 0;
}

bool ExecutableAllocator::startWriting(const void* start, size_t sizeInBytes)
{
    Pool& p = pool();
    auto* s = static_cast<const uint8_t*>(start);
    RELEASE_ASSERT(p.valid.load());
    RELEASE_ASSERT(s >= p.start && s <= p.end && sizeInBytes <= static_cast<size_t>(p.end - s));
    // One window at a time, on the pool's thread and the codegen core. canCompileHere() and
    // baselineJITOnThisThread() already sent other threads to the interpreter.
    if (p.owner.load() != OSGetCurrentThread())
        WTFLogAlwaysAndCrash("jit: write window at %p asked for on thread %p, not the pool's", start, OSGetCurrentThread());
    RELEASE_ASSERT(!p.writing.load());
    RELEASE_ASSERT(OSGetCoreId() == p.coreId);

    OSTime t0 = OSGetSystemTime();
    if (!OSSwitchSecCodeGenMode(CODEGEN_RW_)) {
        OSReport("regexp jit: switch to RW- refused, interpreting this one\n");
        return false;
    }
    p.writer = OSGetCurrentThread();
    p.windowStart = s;
    p.windowEnd = s + sizeInBytes;
    p.windowOpened = t0;
    p.writing.store(true);
    return true;
}

void ExecutableAllocator::finishWriting(const void* start, size_t sizeInBytes)
{
    Pool& p = pool();
    RELEASE_ASSERT(p.writing.load() && p.writer == OSGetCurrentThread());
    RELEASE_ASSERT(static_cast<const uint8_t*>(start) == p.windowStart);

    DCStoreRange(const_cast<void*>(start), sizeInBytes);
    // The area is never left writable once this returns: if the OS refuses, stop here.
    if (!OSSwitchSecCodeGenMode(CODEGEN_R_X))
        WTFLogAlwaysAndCrash("regexp jit: switch back to R-X refused");
    p.writing.store(false);
    p.writer = nullptr;

    if (p.windows < timedWindows) {
        ++p.windows;
        OSReport("regexp jit: window %u, %u bytes, %u us\n", p.windows, static_cast<unsigned>(sizeInBytes),
            static_cast<unsigned>(OSTicksToMicroseconds(OSGetSystemTime() - p.windowOpened)));
    }
}

bool ExecutableAllocator::isWriting()
{
    return pool().writing.load();
}

void ExecutableAllocator::checkWrite(const void* dst, size_t n)
{
    Pool& p = pool();
    auto* d = static_cast<const uint8_t*>(dst);
    if (!p.writing.load() || p.writer != OSGetCurrentThread() || d < p.windowStart || d > p.windowEnd || n > static_cast<size_t>(p.windowEnd - d))
        WTFLogAlwaysAndCrash("regexp jit: write to %p outside the open window", dst);
}

bool isJITPC(void* pc)
{
    Pool& p = pool();
    auto* a = static_cast<uint8_t*>(pc);
    return p.valid.load() && a >= p.start && a < p.end;
}

namespace {

// Repatches asked for off the pool's thread, in the order they came. running is only touched on
// the pool's thread.
struct RepatchQueue {
    Lock lock;
    Vector<Function<void()>> repatches WTF_GUARDED_BY_LOCK(lock);
    std::atomic<unsigned> size { 0 };
    bool running { false };
    unsigned runs { 0 };
    std::atomic<bool> queuedLogged { false };
    bool lateLogged { false };
};

RepatchQueue& repatchQueue()
{
    static NeverDestroyed<RepatchQueue> q;
    return q;
}

bool repatchDebug()
{
    bool debug = false;
#if ENABLE(JIT)
    debug = RegExpJITWiiU::baselineJITMode() == RegExpJITWiiU::Mode::Debug;
#endif
#if ENABLE(DFG_JIT)
    debug = debug || RegExpJITWiiU::dfgJITMode() == RegExpJITWiiU::Mode::Debug;
#endif
    return debug;
}

// A drain anywhere but a collection's finalize means the old code may have run after the repatch
// was asked for.
void runQueue(bool atFinalize)
{
    RepatchQueue& q = repatchQueue();
    if (!q.size.load() || repatchOffPoolThread() || q.running)
        return;
    // A queued repatch comes back through here on its way to the write, and must not run the rest
    // of the queue out of order.
    q.running = true;
    unsigned ran = 0;
    for (;;) {
        Vector<Function<void()>> repatches;
        {
            Locker locker { q.lock };
            repatches = std::exchange(q.repatches, { });
            q.size.store(0);
        }
        if (repatches.isEmpty())
            break;
        for (auto& repatch : repatches)
            repatch();
        ran += repatches.size();
    }
    q.running = false;
    bool debug = repatchDebug();
    if (!q.runs++ || debug)
        OSReport("jit: ran %u repatches queued off the pool's thread, run %u\n", ran, q.runs);
    if (!atFinalize && ran && (!q.lateLogged || debug)) {
        q.lateLogged = true;
        OSReport("jit: %u queued repatches ran at a repatch, not at a collection's finalize\n", ran);
    }
}

} // namespace

bool repatchOffPoolThread()
{
    Pool& p = pool();
    return p.valid.load() && p.owner.load() != OSGetCurrentThread();
}

void queueRepatch(Function<void()>&& repatch)
{
    RepatchQueue& q = repatchQueue();
    {
        Locker locker { q.lock };
        q.repatches.append(WTFMove(repatch));
        q.size.store(q.repatches.size());
    }
    if (!q.queuedLogged.exchange(true)) {
        OSThread* thread = OSGetCurrentThread();
        const char* name = OSGetThreadName(thread);
        OSReport("jit: repatch asked for on thread %p (%s), not the pool's, queued for the pool's thread\n", thread, name ? name : "no name");
    }
}

void runQueuedRepatches()
{
    runQueue(false);
}

void runQueuedRepatchesAtFinalize()
{
    runQueue(true);
}

namespace RegExpJITWiiU {

bool onPoolThread()
{
    OSThread* owner = pool().owner.load();
    return !owner || owner == OSGetCurrentThread();
}

bool claimPoolForThisThread()
{
    bool wanted = mode() != Mode::Off;
#if ENABLE(JIT)
    wanted = wanted || baselineJITRequested();
#endif
    if (!wanted) {
        logTiers(pool());
        return false;
    }
    Pool& p = pool();
    {
        Locker locker { p.setupLock };
        if (p.tried)
            return p.valid.load() && p.owner.load() == OSGetCurrentThread() && p.ownerClaimed.load();
        p.ownerClaimed.store(true);
    }
    ExecutableAllocator::initializeUnderlyingAllocator();
    return p.valid.load() && p.owner.load() == OSGetCurrentThread();
}

bool allowed()
{
    if (mode() == Mode::Off)
        return false;
    Pool& p = pool();
    return !p.tried || p.valid.load();
}

Refusal canCompileHere()
{
    Refusal r = Refusal::None;
    Pool& p = pool();
    if (!allowed())
        r = Refusal::Off;
    else if (!p.valid.load())
        r = Refusal::Area;
    else if ((!isMainThread() && !p.ownerClaimed.load()) || !onPoolThread())
        r = Refusal::Thread;
    else if (OSGetCoreId() != p.coreId || (OSGetThreadAffinity(OSGetCurrentThread()) & OS_THREAD_ATTRIB_AFFINITY_ANY) != (1u << p.coreId))
        r = Refusal::Core;
    if (r != Refusal::None && r != Refusal::Off && !refusalLogged[static_cast<unsigned>(r)].exchange(true))
        OSReport("regexp jit: %s refused on core %u, interpreting there\n", refusalName(r), static_cast<unsigned>(OSGetCoreId()));
    return r;
}

const char* refusalName(Refusal r)
{
    switch (r) {
    case Refusal::None: return "none";
    case Refusal::Off: return "off";
    case Refusal::Thread: return "thread";
    case Refusal::Core: return "core";
    case Refusal::Area: return "area";
    }
    return "?";
}

#if ENABLE(JIT)
// A function stops getting compiled this far short of the reserve line, so its code has room.
static constexpr size_t baselineHeadroom = 256 * KB;

bool canCompileBaselineHere()
{
    static std::atomic<bool> threadLogged { false };
    static std::atomic<bool> coreLogged { false };
    static std::atomic<bool> fullLogged { false };
    Pool& p = pool();
    if (!p.valid.load())
        return false;
    if (p.allocator->bytesAllocated() + baselineHeadroom > canFailLimit) {
        if (!fullLogged.exchange(true))
            OSReport("baseline jit: pool at %u KiB of %u, new functions stay on the LLInt\n",
                static_cast<unsigned>(p.allocator->bytesAllocated() / KB), static_cast<unsigned>(canFailLimit / KB));
        return false;
    }
    if ((!isMainThread() && !p.ownerClaimed.load()) || !onPoolThread()) {
        if (!threadLogged.exchange(true))
            OSReport("baseline jit: refused off the main thread, staying on the LLInt there\n");
        return false;
    }
    if (OSGetCoreId() != p.coreId || (OSGetThreadAffinity(OSGetCurrentThread()) & OS_THREAD_ATTRIB_AFFINITY_ANY) != (1u << p.coreId)) {
        if (!coreLogged.exchange(true))
            OSReport("baseline jit: refused on core %u, staying on the LLInt there\n", static_cast<unsigned>(OSGetCoreId()));
        return false;
    }
    return true;
}

bool baselineJITOnThisThread()
{
    static std::atomic<bool> logged { false };
    if (onPoolThread())
        return true;
    if (!logged.exchange(true))
        OSReport("baseline jit: a VM on thread %p, not the pool's, runs on the LLInt with no thunks\n", OSGetCurrentThread());
    return false;
}

void noteBaselineCompile(const char* nameWithHash, const void* start, size_t size)
{
    static unsigned count;
    if (baselineJITMode() != Mode::Debug)
        return;
    OSReport("baseline jit: %u %s %p-%p %u bytes, pool %u KiB\n", ++count, nameWithHash, start,
        static_cast<const uint8_t*>(start) + size, static_cast<unsigned>(size),
        static_cast<unsigned>(pool().allocator->bytesAllocated() / KB));
}
#endif

#if ENABLE(DFG_JIT)
namespace {
struct DFGTally {
    unsigned compiles { 0 };
    unsigned failed { 0 };
    uint64_t totalMicroseconds { 0 };
    uint64_t maxMicroseconds { 0 };
    uint64_t codeBytes { 0 };
};
}

static DFGTally& dfgTally()
{
    static DFGTally tally;
    return tally;
}

void noteDFGCompile(const char* nameWithHash, unsigned bytecodeIndex, const void* start, size_t size, uint64_t microseconds)
{
    DFGTally& t = dfgTally();
    ++t.compiles;
    t.totalMicroseconds += microseconds;
    if (microseconds > t.maxMicroseconds)
        t.maxMicroseconds = microseconds;
    if (start)
        t.codeBytes += size;
    else
        ++t.failed;
    if (dfgJITMode() == Mode::Debug) {
        unsigned ms = static_cast<unsigned>(microseconds / 1000);
        unsigned hundredths = static_cast<unsigned>(microseconds % 1000 / 10);
        if (start)
            OSReport("dfg jit: %u %s bc#%u %p-%p %u bytes, compile %u.%02u ms, pool %u KiB\n", t.compiles, nameWithHash,
                bytecodeIndex, start, static_cast<const uint8_t*>(start) + size, static_cast<unsigned>(size), ms, hundredths,
                static_cast<unsigned>(pool().allocator->bytesAllocated() / KB));
        else
            OSReport("dfg jit: %u %s bc#%u failed, compile %u.%02u ms, pool %u KiB\n", t.compiles, nameWithHash, bytecodeIndex,
                ms, hundredths, static_cast<unsigned>(pool().allocator->bytesAllocated() / KB));
    }
    if (!(t.compiles % 64))
        logDFGSummary();
}

void noteDFGExit(const char* nameWithHash, const char* kind, unsigned bytecodeIndex)
{
    static unsigned count;
    if (dfgJITMode() == Mode::Debug)
        OSReport("dfg exit: %u %s at bc#%u in %s\n", ++count, kind, bytecodeIndex, nameWithHash);
}

void noteDFGOSREntry(const char* nameWithHash, unsigned bytecodeIndex)
{
    static unsigned count;
    if (dfgJITMode() == Mode::Debug)
        OSReport("dfg osr entry: %u %s at bc#%u\n", ++count, nameWithHash, bytecodeIndex);
}

unsigned successfulDFGCompiles()
{
    DFGTally& t = dfgTally();
    return t.compiles - t.failed;
}

void logDFGSummary()
{
    DFGTally& t = dfgTally();
    if (!t.compiles) {
        if (dfgJITRequested())
            OSReport("dfg jit: no functions compiled\n");
        return;
    }
    uint64_t mean = t.totalMicroseconds / t.compiles;
    OSReport("dfg jit: %u compiles (%u failed), mean %u.%02u ms, max %u.%02u ms, total %u ms, %u KiB of code\n",
        t.compiles, t.failed, static_cast<unsigned>(mean / 1000), static_cast<unsigned>(mean % 1000 / 10),
        static_cast<unsigned>(t.maxMicroseconds / 1000), static_cast<unsigned>(t.maxMicroseconds % 1000 / 10),
        static_cast<unsigned>(t.totalMicroseconds / 1000), static_cast<unsigned>(t.codeBytes / KB));
}
#endif

} // namespace RegExpJITWiiU

} // namespace JSC

#endif
