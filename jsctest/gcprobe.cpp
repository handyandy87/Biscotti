// JavaScriptCore's private headers want the build's config first, the way its own sources get it.
#include <cmakeconfig.h>
#include <wtf/ExportMacros.h>
#include <JavaScriptCore/JSExportMacros.h>
#include <wtf/FastMalloc.h>

#include "gcprobe.h"

#include <JavaScriptCore/APICast.h>
#include <JavaScriptCore/Heap.h>
#include <JavaScriptCore/HeapObserver.h>
#include <JavaScriptCore/JSCInlines.h>
#include <JavaScriptCore/JSLock.h>
#include <JavaScriptCore/VM.h>
#include <wtf/wiiu/MemoryWatchdog.h>

#include <coreinit/time.h>

#include <cstdio>
#include <mutex>

// Exported by JavaScriptCore for debugging: a full collection on the calling thread.
extern "C" void JSSynchronousGarbageCollectForDebugging(JSContextRef);
// libwiiucompat's malloc: bytes in use, read without walking the heap.
extern "C" size_t wiiu_malloc_in_use(void);

namespace jsctest {

namespace {

double nowMs()
{
    return OSTicksToMicroseconds(OSGetSystemTime()) / 1000.0;
}

// Counts collections from the heap's own hooks. The hooks run on whichever thread is stopping or
// resuming the world, so the numbers sit behind a lock.
class Probe final : public JSC::HeapObserver {
public:
    struct Snapshot {
        unsigned started, eden, full;
        double lastMs, totalMs;
    };

    void willGarbageCollect() override
    {
        std::lock_guard<std::mutex> lock(m_lock);
        m_snapshot.started++;
        m_startMs = nowMs();
    }

    void didGarbageCollect(JSC::CollectionScope scope) override
    {
        {
            std::lock_guard<std::mutex> lock(m_lock);
            m_snapshot.lastMs = nowMs() - m_startMs;
            m_snapshot.totalMs += m_snapshot.lastMs;
            (scope == JSC::CollectionScope::Full ? m_snapshot.full : m_snapshot.eden)++;
        }
        if (m_vm) {
            auto& heap = m_vm->heap;
            Biscotti::memoryWatchdogCollected(scope == JSC::CollectionScope::Full ? heap.sizeAfterLastFullCollection() : heap.sizeAfterLastEdenCollection());
        }
    }

    void setVM(JSC::VM* vm) { m_vm = vm; }

    Snapshot snapshot()
    {
        std::lock_guard<std::mutex> lock(m_lock);
        return m_snapshot;
    }

private:
    std::mutex m_lock;
    Snapshot m_snapshot { 0, 0, 0, 0, 0 };
    double m_startMs { 0 };
    JSC::VM* m_vm { nullptr };
};

Probe& probe()
{
    static Probe instance;
    return instance;
}

JSValueRef hostGC(JSContextRef context, JSObjectRef, JSObjectRef, size_t, const JSValueRef[], JSValueRef*)
{
    JSSynchronousGarbageCollectForDebugging(context);
    return JSValueMakeUndefined(context);
}

JSValueRef hostGCCount(JSContextRef context, JSObjectRef, JSObjectRef, size_t, const JSValueRef[], JSValueRef*)
{
    return JSValueMakeNumber(context, probe().snapshot().started);
}

JSValueRef hostGCStats(JSContextRef context, JSObjectRef, JSObjectRef, size_t, const JSValueRef[], JSValueRef*)
{
    Probe::Snapshot now = probe().snapshot();
    char text[160];
    snprintf(text, sizeof text, "gc %u (eden %u, full %u) last %.1f ms total %.1f ms", now.started, now.eden, now.full, now.lastMs, now.totalMs);
    JSStringRef string = JSStringCreateWithUTF8CString(text);
    JSValueRef value = JSValueMakeString(context, string);
    JSStringRelease(string);
    return value;
}

JSGlobalContextRef watchedContext;

// Both levels are a full collection: a release runs from memoryPoll() with the script on the stack,
// or between scripts, and compiled code can't go while a script is running.
void releaseForWatchdog(Biscotti::MemoryLevel)
{
    JSSynchronousGarbageCollectForDebugging(watchedContext);
}

// "<soft releases> <hard releases> <exhausted 0 or 1> <malloc in use in KiB>", after running any
// release the watchdog asked for.
JSValueRef hostMemoryPoll(JSContextRef context, JSObjectRef, JSObjectRef, size_t, const JSValueRef[], JSValueRef*)
{
    Biscotti::memoryWatchdogService();
    char text[64];
    snprintf(text, sizeof text, "%u %u %u %u", static_cast<unsigned>(Biscotti::memoryWatchdogReleases(Biscotti::MemoryLevel::Soft)),
        static_cast<unsigned>(Biscotti::memoryWatchdogReleases(Biscotti::MemoryLevel::Hard)), Biscotti::memoryWatchdogExhausted() ? 1u : 0u,
        static_cast<unsigned>(wiiu_malloc_in_use() / 1024));
    JSStringRef string = JSStringCreateWithUTF8CString(text);
    JSValueRef value = JSValueMakeString(context, string);
    JSStringRelease(string);
    return value;
}

void addFunction(JSGlobalContextRef context, const char* name, JSObjectCallAsFunctionCallback callback)
{
    JSStringRef jsName = JSStringCreateWithUTF8CString(name);
    JSObjectRef function = JSObjectMakeFunctionWithCallback(context, jsName, callback);
    JSObjectSetProperty(context, JSContextGetGlobalObject(context), jsName, function, kJSPropertyAttributeNone, nullptr);
    JSStringRelease(jsName);
}

} // namespace

void installGCProbe(JSGlobalContextRef context)
{
    JSC::JSGlobalObject* globalObject = toJS(context);
    JSC::VM& vm = globalObject->vm();
    {
        JSC::JSLockHolder locker(vm);
        vm.heap.addObserver(&probe());
    }
    probe().setVM(&vm);
    addFunction(context, "gc", hostGC);
    addFunction(context, "gcCount", hostGCCount);
    addFunction(context, "gcStats", hostGCStats);
}

// The memory guard's stop, from its thread: a termination request, only while script runs.
void stopForGuard()
{
    JSC::VM& vm = toJS(watchedContext)->vm();
    if (vm.isEntered())
        vm.notifyNeedTermination();
}

void startMemoryWatchdog(JSGlobalContextRef context)
{
    watchedContext = context;
    Biscotti::memoryGuardSetStop(stopForGuard);
    Biscotti::memoryWatchdogStart(releaseForWatchdog);
    addFunction(context, "memoryPoll", hostMemoryPoll);
}

void serviceMemoryWatchdog()
{
    Biscotti::memoryWatchdogService();
}

} // namespace jsctest
