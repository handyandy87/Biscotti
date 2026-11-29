#pragma once

// WEBKIT_REGEXP_PROFILE=1 in env.txt times every regexp compile and execution and logs a summary
// every 10 s. With the switch off each hook is one relaxed load and a branch.

#include "RegExpProfileStats.h"
#include <atomic>
#include <cstdlib>
#include <cstring>
#include <wtf/Compiler.h>
#include <wtf/text/WTFString.h>

#if OS(WIIU)
#include <coreinit/debug.h>
#include <coreinit/time.h>
#else
#include <chrono>
#endif

namespace JSC {
namespace RegExpProfile {

inline uint64_t now()
{
#if OS(WIIU)
    return OSGetSystemTime();
#else
    return std::chrono::steady_clock::now().time_since_epoch().count();
#endif
}

inline uint64_t ticksPerSecond()
{
#if OS(WIIU)
    return OSSecondsToTicks(1);
#else
    return std::chrono::steady_clock::period::den / std::chrono::steady_clock::period::num;
#endif
}

inline RegExpStats::Table& table()
{
    static RegExpStats::Table t(ticksPerSecond());
    return t;
}

inline void print(const std::vector<std::string>& lines)
{
    for (auto& line : lines) {
#if OS(WIIU)
        OSReport("%s\n", line.c_str());
#else
        fprintf(stderr, "%s\n", line.c_str());
#endif
    }
}

// Prints the running total; the page-finished hook calls it.
inline void printTotal()
{
    print(table().lines(false));
}

inline std::atomic<int8_t>& state()
{
    static std::atomic<int8_t> s { -1 };
    return s;
}

NEVER_INLINE inline bool initialize()
{
    const char* v = getenv("WEBKIT_REGEXP_PROFILE");
    bool on = v && *v && strcmp(v, "0");
    state().store(on, std::memory_order_relaxed);
    return on;
}

ALWAYS_INLINE bool enabled()
{
    int8_t s = state().load(std::memory_order_relaxed);
    if (__builtin_expect(s >= 0, 1))
        return s;
    return initialize();
}

// Distinguishes a pattern by its string's address and flags; compile keeps the text to match.
inline uint64_t idFor(const String& pattern, unsigned flags)
{
    return (static_cast<uint64_t>(reinterpret_cast<uintptr_t>(pattern.impl())) << 16) | (flags & 0xffff);
}

inline void tick()
{
    if (table().due(now()))
        print(table().lines(true));
}

inline void recordExec(const String& pattern, unsigned flags, uint64_t t0, bool matched, bool jit)
{
    table().noteExec(idFor(pattern, flags), now() - t0, matched, jit);
    tick();
}

inline void recordCacheLookup(bool hit)
{
    table().noteCache(hit);
}

// Times one compile. note() gives the pattern and verdict once the pattern has parsed.
class CompileScope {
public:
    CompileScope()
        : m_on(enabled())
        , m_start(m_on ? now() : 0)
    {
    }

    ~CompileScope()
    {
        if (!m_on)
            return;
        uint64_t elapsed = now() - m_start;
        if (m_noted)
            table().noteCompile(m_id, m_source.c_str(), m_source.size(), m_flags.c_str(), m_verdict, elapsed, m_ran);
        else
            table().noteCompile(0, "", 0, "", RegExpStats::Verdict::Unknown, elapsed);
        tick();
    }

    bool on() const { return m_on; }

    void note(const String& pattern, unsigned flagBits, const char* flagText, RegExpStats::Verdict verdict)
    {
        m_noted = true;
        m_id = idFor(pattern, flagBits);
        m_source = pattern.left(RegExpStats::Table::sourceLimit).utf8().data();
        m_flags = flagText;
        m_verdict = verdict;
    }

    // Where the compiled pattern will run, once the regexp JIT has had its say.
    void ran(RegExpStats::Ran ran) { m_ran = ran; }

private:
    bool m_on;
    bool m_noted { false };
    uint64_t m_start;
    uint64_t m_id { 0 };
    std::string m_source;
    std::string m_flags;
    RegExpStats::Verdict m_verdict { RegExpStats::Verdict::Unknown };
    RegExpStats::Ran m_ran { RegExpStats::Ran::Unknown };
};

// Times one execution.
class ExecScope {
public:
    ExecScope(const String& pattern, unsigned flags)
        : m_on(enabled())
        , m_pattern(pattern)
        , m_flags(flags)
        , m_start(m_on ? now() : 0)
    {
    }

    ~ExecScope()
    {
        if (m_on)
            recordExec(m_pattern, m_flags, m_start, m_matched, m_jit);
    }

    void matched(bool m) { m_matched = m; }
    void ranOnJIT() { m_jit = true; }

private:
    bool m_on;
    bool m_matched { false };
    bool m_jit { false };
    const String& m_pattern;
    unsigned m_flags;
    uint64_t m_start;
};

} // namespace RegExpProfile
} // namespace JSC
