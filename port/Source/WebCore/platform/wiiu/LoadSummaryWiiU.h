// WEBKIT_LOAD_TIMING's summary: the loads that ended in a window added up by kind, for the `loads:`
// line every 10 s. Where the per-load lines say what one load did, this says where a page's time
// went in all: the most loads, bytes, queue wait and held-up time by kind. Plain C++, so the Mac test
// checks the arithmetic and the text.

#pragma once

#include <cstddef>
#include <cstdint>
#include <cstdarg>
#include <cstdio>
#include <cstring>

namespace WebCore::LoadSummary {

enum class Kind : uint8_t { Page, Image, Style, Script, Font, Fetch, Media, Other };
constexpr size_t kindCount = 8;

inline const char* kindName(Kind kind)
{
    static const char* const names[kindCount] = { "page", "image", "style", "script", "font", "fetch", "media", "other" };
    return names[static_cast<size_t>(kind)];
}

// The names ResourceLoader's per-load line uses. Anything else is other.
inline Kind kindForName(const char* name)
{
    for (size_t index = 0; index < kindCount; ++index) {
        if (!strcmp(name, kindName(static_cast<Kind>(index))))
            return static_cast<Kind>(index);
    }
    return Kind::Other;
}

enum class Ending : uint8_t { Done, Failed, Canceled };

struct Load {
    Kind kind { Kind::Other };
    Ending ending { Ending::Done };
    bool fromDiskCache { false };
    uint64_t bytes { 0 };
    // From joining its host's queue to the end.
    uint32_t totalMs { 0 };
    // Waiting for the host's queue to let it go.
    uint32_t queueMs { 0 };
    // curl's transfer paused for the engine thread: the response waiting to be taken and the finish.
    uint32_t heldMs { 0 };
};

struct Totals {
    uint32_t count { 0 };
    uint32_t failed { 0 };
    uint32_t canceled { 0 };
    uint32_t fromDiskCache { 0 };
    uint64_t bytes { 0 };
    uint64_t totalMs { 0 };
    uint32_t longestMs { 0 };
    uint64_t queueMs { 0 };
    uint64_t heldMs { 0 };
};

class Summary {
public:
    void add(const Load& load)
    {
        auto& totals = m_kinds[static_cast<size_t>(load.kind)];
        ++totals.count;
        if (load.ending == Ending::Failed)
            ++totals.failed;
        else if (load.ending == Ending::Canceled)
            ++totals.canceled;
        if (load.fromDiskCache)
            ++totals.fromDiskCache;
        totals.bytes += load.bytes;
        totals.totalMs += load.totalMs;
        if (load.totalMs > totals.longestMs)
            totals.longestMs = load.totalMs;
        totals.queueMs += load.queueMs;
        totals.heldMs += load.heldMs;
    }

    const Totals& kind(Kind kind) const { return m_kinds[static_cast<size_t>(kind)]; }

    bool any() const
    {
        for (auto& totals : m_kinds) {
            if (totals.count)
                return true;
        }
        return false;
    }

    void reset() { *this = Summary(); }

    // "loads: summary: 143 ended (2 failed, 5 canceled, 31 from the disk cache), 2.1 MB; script 12: 900 KB, 3400 ms,
    // max 640, queue 2100, held 120; image 80: ...", into a caller's buffer, cut if it doesn't fit.
    // Kinds with no loads are left out. Whole numbers only.
    int format(char* buffer, size_t size) const
    {
        Totals all;
        for (auto& totals : m_kinds) {
            all.count += totals.count;
            all.failed += totals.failed;
            all.canceled += totals.canceled;
            all.fromDiskCache += totals.fromDiskCache;
            all.bytes += totals.bytes;
        }
        Out out { buffer, size, 0 };
        out.add("loads: summary: %u ended (%u failed, %u canceled, %u from the disk cache), %u.%u MB", all.count, all.failed, all.canceled,
            all.fromDiskCache, tenthsOfMB(all.bytes) / 10, tenthsOfMB(all.bytes) % 10);
        for (size_t index = 0; index < kindCount; ++index) {
            auto& totals = m_kinds[index];
            if (!totals.count)
                continue;
            out.add("; %s %u: %u KB, %llu ms, max %u, queue %llu, held %llu", kindName(static_cast<Kind>(index)), totals.count,
                static_cast<unsigned>((totals.bytes + 512) / 1024), static_cast<unsigned long long>(totals.totalMs), totals.longestMs,
                static_cast<unsigned long long>(totals.queueMs), static_cast<unsigned long long>(totals.heldMs));
            if (totals.failed)
                out.add(", %u failed", totals.failed);
        }
        return static_cast<int>(out.used);
    }

private:
    struct Out {
        char* buffer;
        size_t size;
        size_t used;

        void add(const char* format, ...) __attribute__((format(printf, 2, 3)))
        {
            if (!size || used + 1 >= size)
                return;
            va_list arguments;
            va_start(arguments, format);
            int written = vsnprintf(buffer + used, size - used, format, arguments);
            va_end(arguments);
            if (written < 0)
                return;
            used = used + static_cast<size_t>(written) < size ? used + static_cast<size_t>(written) : size - 1;
        }
    };

    static unsigned tenthsOfMB(uint64_t bytes) { return static_cast<unsigned>((bytes * 10 + 524288) / 1048576); }

    Totals m_kinds[kindCount];
};

}
