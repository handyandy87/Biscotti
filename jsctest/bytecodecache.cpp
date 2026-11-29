// JavaScriptCore's private headers want the build's config first, the way its own sources get it.
#include <cmakeconfig.h>
#include <wtf/ExportMacros.h>
#include <JavaScriptCore/JSExportMacros.h>
#include <wtf/FastMalloc.h>

#include "bytecodecache.h"

#include "cachefile.h"

#include <JavaScriptCore/APICast.h>
#include <JavaScriptCore/BytecodeCacheError.h>
#include <JavaScriptCore/CachedBytecode.h>
#include <JavaScriptCore/CachedTypes.h>
#include <JavaScriptCore/Completion.h>
#include <JavaScriptCore/Exception.h>
#include <JavaScriptCore/JSCInlines.h>
#include <JavaScriptCore/JSLock.h>
#include <JavaScriptCore/SourceProvider.h>
#include <JavaScriptCore/UnlinkedFunctionExecutable.h>

#include <coreinit/time.h>

#include <cerrno>
#include <cstdarg>
#include <cstdio>
#include <sys/stat.h>
#include <vector>

namespace jsctest {

namespace {

double nowMs()
{
    return OSTicksToMicroseconds(OSGetSystemTime()) / 1000.0;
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

// ShellSourceProvider's hooks, with the file work left to BytecodeCache. cachedBytecode() hands
// JSC what was read from the SD. When JSC has nothing it can use, it compiles the script and calls
// cacheBytecode(), and every function compiled after that comes through updateCache(). Both go
// into a fresh CachedBytecode, so its global update lands at offset 0 of the new file.
class CachingProvider final : public JSC::StringSourceProvider {
public:
    static Ref<CachingProvider> create(const String& source, const URL& url, RefPtr<JSC::CachedBytecode>&& loaded)
    {
        return adoptRef(*new CachingProvider(source, url, WTFMove(loaded)));
    }

    RefPtr<JSC::CachedBytecode> cachedBytecode() const final
    {
        return m_loaded;
    }

    void cacheBytecode(const JSC::BytecodeCacheGenerator& generator) const final
    {
        double start = nowMs();
        m_writer = JSC::CachedBytecode::create();
        if (auto update = generator())
            m_writer->addGlobalUpdate(*update);
        m_encodeMs += nowMs() - start;
    }

    void updateCache(const JSC::UnlinkedFunctionExecutable* executable, const JSC::SourceCode&, JSC::CodeSpecializationKind kind, const JSC::UnlinkedFunctionCodeBlock* codeBlock) const final
    {
        // addFunctionUpdate needs the function's place in the global update.
        if (!m_writer || !m_writer->leafExecutables().contains(executable))
            return;
        double start = nowMs();
        JSC::BytecodeCacheError error;
        RefPtr<JSC::CachedBytecode> function = JSC::encodeFunctionCodeBlock(executable->vm(), codeBlock, error);
        if (function && !error.isValid())
            m_writer->addFunctionUpdate(executable, kind, *function);
        m_encodeMs += nowMs() - start;
    }

    // BytecodeCache writes the file once every script has run.
    void commitCachedBytecode() const final { }

    bool offered() const { return !!m_loaded; }
    JSC::CachedBytecode* writer() const { return m_writer.get(); }
    double encodeMs() const { return m_encodeMs; }

private:
    CachingProvider(const String& source, const URL& url, RefPtr<JSC::CachedBytecode>&& loaded)
        : StringSourceProvider(source, JSC::SourceOrigin { url }, JSC::SourceTaintedOrigin::Untainted, String(url.string()), TextPosition(), JSC::SourceProviderSourceType::Program)
        , m_loaded(WTFMove(loaded))
    {
    }

    RefPtr<JSC::CachedBytecode> m_loaded;
    mutable RefPtr<JSC::CachedBytecode> m_writer;
    mutable double m_encodeMs { 0 };
};

struct Pending {
    std::string name;
    std::string path;
    Ref<CachingProvider> provider;
    CacheHeader header;
    double coldMs;
};

} // namespace

struct BytecodeCache::State {
    std::string dir;
    std::function<void(const std::string&)> log;
    std::vector<Pending> pending;
    CacheTotals totals;
};

BytecodeCache::BytecodeCache(std::string dir, std::function<void(const std::string&)> log)
    : m_state(std::make_unique<State>())
{
    if (mkdir(dir.c_str(), 0777) && errno != EEXIST)
        log("cache: can't make " + dir);
    m_state->dir = std::move(dir);
    m_state->log = std::move(log);
}

BytecodeCache::~BytecodeCache() = default;

double BytecodeCache::evaluate(JSGlobalContextRef context, const std::string& source, const std::string& name, JSValueRef* exception)
{
    State& state = *m_state;
    String string = String::fromUTF8(std::span<const char>(source.data(), source.size()));
    std::string path = state.dir + "/" + cacheFileName(name);

    // The read is everything the cached run pays that the plain one doesn't: hashing the script,
    // the header, the malloc and the copy off the SD.
    double readStart = nowMs();
    uint32_t sourceHash = hashSource(source.data(), source.size());
    CacheHeader header;
    MallocSpan<uint8_t, JSC::VMMalloc> payload;
    CacheRead read = readCacheFile(path, source.size(), sourceHash, header, [&](size_t size) -> uint8_t* {
        payload = MallocSpan<uint8_t, JSC::VMMalloc>::tryMalloc(size);
        return payload.mutableSpan().data();
    });
    RefPtr<JSC::CachedBytecode> loaded;
    if (read == CacheRead::Ok)
        loaded = JSC::CachedBytecode::create(WTFMove(payload), { });
    double readMs = nowMs() - readStart;
    if (read != CacheRead::Ok)
        state.log(format("cache %s: %s, encoding it", name.c_str(), describe(read)));

    JSC::JSGlobalObject* globalObject = toJS(context);
    JSC::VM& vm = globalObject->vm();
    JSC::JSLockHolder locker(vm);
    Ref<CachingProvider> provider = CachingProvider::create(string, URL({ }, String::fromUTF8(name.c_str())), WTFMove(loaded));
    NakedPtr<JSC::Exception> thrown;
    double start = nowMs();
    JSC::evaluate(globalObject, JSC::SourceCode(provider.copyRef()), JSC::JSValue(), thrown);
    double elapsed = nowMs() - start;
    if (thrown && exception)
        *exception = toRef(globalObject, thrown->value());

    if (provider->offered() && !provider->writer()) {
        CacheHit hit { toMs(header.coldMicros), readMs, elapsed, header.payloadBytes };
        state.totals.add(hit);
        state.log(format("cache %s hit: read %.1f ms, decode+register %.1f ms, %u bytes; parse+register without it %.1f ms (run 1), net saving %.1f ms",
            name.c_str(), hit.readMs, hit.warmMs, static_cast<unsigned>(hit.bytes), hit.coldMs, hit.netMs()));
    } else if (provider->writer()) {
        if (provider->offered())
            state.log(format("cache %s: JSC didn't take the cached bytecode, encoding it again", name.c_str()));
        double coldMs = elapsed - provider->encodeMs();
        CacheHeader fresh;
        fresh.sourceBytes = source.size();
        fresh.sourceHash = sourceHash;
        fresh.coldMicros = toMicros(coldMs);
        fresh.encodeMicros = toMicros(provider->encodeMs());
        state.pending.push_back({ name, path, WTFMove(provider), fresh, coldMs });
    } else
        state.log(format("cache %s: JSC asked for nothing and encoded nothing", name.c_str()));

    return thrown ? -elapsed : elapsed;
}

void BytecodeCache::finish()
{
    State& state = *m_state;
    for (auto& script : state.pending) {
        JSC::CachedBytecode& bytecode = *script.provider->writer();
        double start = nowMs();
        UpdateImage image(bytecode.sizeForUpdate());
        bytecode.commitUpdates([&](off_t offset, std::span<const uint8_t> data) {
            image.place(offset, data.data(), data.size());
        });
        bool written = image.complete() && writeCacheFile(script.path, script.header, image.bytes().data(), image.bytes().size());
        double writeMs = nowMs() - start;
        if (!written) {
            state.log(format("cache %s: %s", script.name.c_str(), image.complete() ? "couldn't write the file" : "the updates didn't fill the file"));
            continue;
        }
        CacheWrite write { script.coldMs, toMs(script.header.encodeMicros), writeMs, static_cast<uint32_t>(image.bytes().size()) };
        state.totals.add(write);
        state.log(format("cache %s written: parse+register %.1f ms, encode %.1f ms, write %.1f ms, %u bytes",
            script.name.c_str(), write.coldMs, write.encodeMs, write.writeMs, static_cast<unsigned>(write.bytes)));
    }
    state.pending.clear();

    const CacheTotals& totals = state.totals;
    if (totals.writes)
        state.log(format("cache total written: %u scripts, parse+register %.1f ms, encode %.1f ms, write %.1f ms, %llu bytes",
            totals.writes, totals.writeColdMs, totals.encodeMs, totals.writeMs, static_cast<unsigned long long>(totals.writeBytes)));
    if (totals.hits)
        state.log(format("cache total read: %u scripts, read %.1f ms, decode+register %.1f ms, %llu bytes; parse+register without it %.1f ms, net saving %.1f ms",
            totals.hits, totals.readMs, totals.warmMs, static_cast<unsigned long long>(totals.hitBytes), totals.hitColdMs, totals.netMs()));
}

} // namespace jsctest
