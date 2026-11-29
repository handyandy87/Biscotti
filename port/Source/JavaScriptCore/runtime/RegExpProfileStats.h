#pragma once

// Bookkeeping and text for the regexp profile (WEBKIT_REGEXP_PROFILE=1). Plain C++ with no
// JavaScriptCore types so the Mac test builds it alone. Times are ticks; the caller says how many
// make a second. Every call takes the table's spin lock, which is only ever used when the switch is on.

#include <algorithm>
#include <atomic>
#include <cstdint>
#include <cstdio>
#include <string>
#include <unordered_map>
#include <vector>

namespace RegExpStats {

// Why the 32-bit YARR JIT would or wouldn't take a pattern. Accepted is the only one it compiles.
enum class Verdict : uint8_t { Unknown, Accepted, Unicode, BackReference, Lookbehind, QuantifiedGroup, Count };

inline const char* verdictName(Verdict v)
{
    switch (v) {
    case Verdict::Accepted: return "accept";
    case Verdict::Unicode: return "unicode";
    case Verdict::BackReference: return "backref";
    case Verdict::Lookbehind: return "lookbehind";
    case Verdict::QuantifiedGroup: return "quantgroup";
    default: return "unknown";
    }
}

// Where a pattern's runs went once WEBKIT_REGEXP_JIT is on: the JIT, or the interpreter because
// this thread or core may not compile, the codegen area failed, the pool was full, the JIT didn't
// take the pattern, or the JIT code gave the run back. Unknown is everything with the JIT off.
enum class Ran : uint8_t { Unknown, Jit, Thread, Core, Area, Pool, Pattern, Stack, Count };

inline const char* ranName(Ran r)
{
    switch (r) {
    case Ran::Jit: return "jit";
    case Ran::Thread: return "thread";
    case Ran::Core: return "core";
    case Ran::Area: return "area";
    case Ran::Pool: return "pool";
    case Ran::Pattern: return "pattern";
    case Ran::Stack: return "stack";
    default: return "unknown";
    }
}

struct Totals {
    uint64_t compiles { 0 };
    uint64_t compileTicks { 0 };
    uint64_t execs { 0 };
    uint64_t execTicks { 0 };
    uint64_t matched { 0 };
    uint64_t cacheHits { 0 };
    uint64_t cacheMisses { 0 };
    uint64_t verdictExecs[static_cast<size_t>(Verdict::Count)] { };
    uint64_t verdictTicks[static_cast<size_t>(Verdict::Count)] { };
    uint64_t ranExecs[static_cast<size_t>(Ran::Count)] { };
    uint64_t ranTicks[static_cast<size_t>(Ran::Count)] { };
};

struct Entry {
    std::string source; // first sourceLimit characters, printable ASCII only
    std::string flags;
    Verdict verdict { Verdict::Unknown };
    Ran ran { Ran::Unknown };
    uint64_t compiles { 0 };
    uint64_t execs { 0 };
    uint64_t execTicks { 0 };
};

class Table {
public:
    static constexpr size_t sourceLimit = 60;
    static constexpr size_t topCount = 5;

    explicit Table(uint64_t ticksPerSecond, uint64_t intervalSeconds = 10)
        : m_ticksPerSecond(ticksPerSecond)
        , m_interval(ticksPerSecond * intervalSeconds)
    {
    }

    // Keeps only printable ASCII, so a source can't carry control bytes into the log.
    static std::string clean(const char* text, size_t length)
    {
        std::string out;
        for (size_t i = 0; i < length && out.size() < sourceLimit; ++i) {
            unsigned char c = static_cast<unsigned char>(text[i]);
            out += (c >= 0x20 && c < 0x7f) ? static_cast<char>(c) : '?';
        }
        return out;
    }

    void noteCompile(uint64_t id, const char* source, size_t sourceLength, const char* flags, Verdict verdict, uint64_t ticks, Ran ran = Ran::Unknown)
    {
        Lock lock(m_lock);
        m_total.compiles++;
        m_total.compileTicks += ticks;
        if (!id)
            return;
        Entry& e = m_entries[id];
        std::string text = clean(source, sourceLength);
        // Same id with other text is a freed pattern's address reused: file the old one away.
        if (e.execs + e.compiles && e.source != text) {
            m_retired.push_back(std::move(e));
            e = Entry();
        }
        e.source = std::move(text);
        e.flags = flags;
        e.verdict = verdict;
        if (ran != Ran::Unknown)
            e.ran = ran;
        e.compiles++;
    }

    // jit says the run went through JIT code; otherwise it's filed under the reason its compile gave.
    void noteExec(uint64_t id, uint64_t ticks, bool matched, bool jit = false)
    {
        Lock lock(m_lock);
        m_total.execs++;
        m_total.execTicks += ticks;
        if (matched)
            m_total.matched++;
        Entry& e = m_entries[id];
        e.execs++;
        e.execTicks += ticks;
        size_t v = static_cast<size_t>(e.verdict);
        m_total.verdictExecs[v]++;
        m_total.verdictTicks[v] += ticks;
        Ran r = jit ? Ran::Jit : e.ran == Ran::Jit ? Ran::Stack : e.ran;
        m_total.ranExecs[static_cast<size_t>(r)]++;
        m_total.ranTicks[static_cast<size_t>(r)] += ticks;
    }

    void noteCache(bool hit)
    {
        Lock lock(m_lock);
        (hit ? m_total.cacheHits : m_total.cacheMisses)++;
    }

    // True once per interval; the caller then asks for the lines and prints them.
    bool due(uint64_t now)
    {
        Lock lock(m_lock);
        if (!m_started) {
            m_started = true;
            m_lastReport = now;
            return false;
        }
        if (now - m_lastReport < m_interval)
            return false;
        m_lastReport = now;
        return true;
    }

    // interval = true gives what happened since the last interval call, false the running total.
    std::vector<std::string> lines(bool interval)
    {
        Lock lock(m_lock);
        Totals t = m_total;
        if (interval) {
            subtract(t, m_mark);
            m_mark = m_total;
        }
        std::vector<std::string> out;
        const char* tag = interval ? "interval" : "total";
        char buf[256];

        snprintf(buf, sizeof buf, "regexp %s: compile n=%u ms=%s | exec n=%u ms=%s matched=%u%% | cache hit=%u miss=%u",
            tag, u(t.compiles), ms(t.compileTicks).c_str(), u(t.execs), ms(t.execTicks).c_str(),
            t.execs ? u(t.matched * 100 / t.execs) : 0u, u(t.cacheHits), u(t.cacheMisses));
        out.push_back(buf);

        uint64_t accept = t.verdictExecs[static_cast<size_t>(Verdict::Accepted)];
        uint64_t acceptTicks = t.verdictTicks[static_cast<size_t>(Verdict::Accepted)];
        uint64_t fallbackTicks = 0;
        std::string why;
        for (size_t v = static_cast<size_t>(Verdict::Unicode); v < static_cast<size_t>(Verdict::Count); ++v) {
            fallbackTicks += t.verdictTicks[v];
            snprintf(buf, sizeof buf, "%s%s=%u", why.empty() ? "" : " ", verdictName(static_cast<Verdict>(v)), u(t.verdictExecs[v]));
            why += buf;
        }
        uint64_t unknown = t.verdictExecs[static_cast<size_t>(Verdict::Unknown)];
        snprintf(buf, sizeof buf, "regexp %s jit: accept exec=%u ms=%s | fallback ms=%s [%s] | unknown exec=%u",
            tag, u(accept), ms(acceptTicks).c_str(), ms(fallbackTicks).c_str(), why.c_str(), u(unknown));
        out.push_back(buf);

        // Only once the regexp JIT has been asked for.
        uint64_t noted = 0;
        for (size_t r = static_cast<size_t>(Ran::Jit); r < static_cast<size_t>(Ran::Count); ++r)
            noted += t.ranExecs[r];
        if (noted) {
            uint64_t jitExecs = t.ranExecs[static_cast<size_t>(Ran::Jit)];
            uint64_t jitTicks = t.ranTicks[static_cast<size_t>(Ran::Jit)];
            std::string reasons;
            for (size_t r = static_cast<size_t>(Ran::Thread); r < static_cast<size_t>(Ran::Count); ++r) {
                snprintf(buf, sizeof buf, "%s%s=%u", reasons.empty() ? "" : " ", ranName(static_cast<Ran>(r)), u(t.ranExecs[r]));
                reasons += buf;
            }
            snprintf(buf, sizeof buf, "regexp %s ran: jit exec=%u ms=%s | interp exec=%u ms=%s [%s]",
                tag, u(jitExecs), ms(jitTicks).c_str(), u(t.execs - jitExecs), ms(t.execTicks - jitTicks).c_str(), reasons.c_str());
            out.push_back(buf);
        }

        // Top by total time, merging entries that share source and flags.
        std::unordered_map<std::string, Entry> merged;
        auto add = [&](const Entry& e) {
            if (!e.execs)
                return;
            Entry& m = merged[e.flags + "/" + e.source];
            m.source = e.source;
            m.flags = e.flags;
            m.verdict = e.verdict;
            if (e.ran != Ran::Unknown)
                m.ran = e.ran;
            m.execs += e.execs;
            m.execTicks += e.execTicks;
        };
        for (auto& p : m_entries)
            add(p.second);
        for (auto& e : m_retired)
            add(e);
        std::vector<const Entry*> ranked;
        for (auto& p : merged)
            ranked.push_back(&p.second);
        std::sort(ranked.begin(), ranked.end(), [](const Entry* a, const Entry* b) {
            return a->execTicks != b->execTicks ? a->execTicks > b->execTicks : a->source < b->source;
        });
        for (size_t i = 0; i < ranked.size() && i < topCount; ++i) {
            const Entry& e = *ranked[i];
            std::string ran = e.ran == Ran::Unknown ? "" : std::string(" ran=") + ranName(e.ran);
            snprintf(buf, sizeof buf, "regexp top%u: ms=%s n=%u jit=%s%s /%s/%s", static_cast<unsigned>(i + 1),
                ms(e.execTicks).c_str(), u(e.execs), verdictName(e.verdict), ran.c_str(), e.source.c_str(), e.flags.c_str());
            out.push_back(buf);
        }
        return out;
    }

    Totals totals()
    {
        Lock lock(m_lock);
        return m_total;
    }

private:
    struct Lock {
        explicit Lock(std::atomic_flag& f) : flag(f)
        {
            while (flag.test_and_set(std::memory_order_acquire)) { }
        }
        ~Lock() { flag.clear(std::memory_order_release); }
        std::atomic_flag& flag;
    };

    static unsigned u(uint64_t v) { return static_cast<unsigned>(v); }

    std::string ms(uint64_t ticks) const
    {
        uint64_t tenths = ticks * 10000 / m_ticksPerSecond; // tenths of a millisecond
        char b[32];
        snprintf(b, sizeof b, "%u.%u", u(tenths / 10), u(tenths % 10));
        return b;
    }

    static void subtract(Totals& t, const Totals& m)
    {
        t.compiles -= m.compiles;
        t.compileTicks -= m.compileTicks;
        t.execs -= m.execs;
        t.execTicks -= m.execTicks;
        t.matched -= m.matched;
        t.cacheHits -= m.cacheHits;
        t.cacheMisses -= m.cacheMisses;
        for (size_t v = 0; v < static_cast<size_t>(Verdict::Count); ++v) {
            t.verdictExecs[v] -= m.verdictExecs[v];
            t.verdictTicks[v] -= m.verdictTicks[v];
        }
        for (size_t r = 0; r < static_cast<size_t>(Ran::Count); ++r) {
            t.ranExecs[r] -= m.ranExecs[r];
            t.ranTicks[r] -= m.ranTicks[r];
        }
    }

    std::atomic_flag m_lock = ATOMIC_FLAG_INIT;
    uint64_t m_ticksPerSecond;
    uint64_t m_interval;
    uint64_t m_lastReport { 0 };
    bool m_started { false };
    Totals m_total;
    Totals m_mark;
    std::unordered_map<uint64_t, Entry> m_entries;
    std::vector<Entry> m_retired;
};

} // namespace RegExpStats
