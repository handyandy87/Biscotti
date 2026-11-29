// The parts of the images: line that need no engine: what a data URL is called in a log line, and the
// totals for decodes that ran in line on the thread that drew the image. Plain C++, so the Mac test
// runs it.

#pragma once

#include <cstddef>
#include <cstdint>
#include <cstdio>
#include <cstring>

namespace WebCore::ImageTraceText {

enum class Mode : uint8_t { Off, Capped, Every };

inline Mode modeFromValue(const char* value, bool debugLogging)
{
    if (value)
        return !strcmp(value, "0") ? Mode::Off : !strcmp(value, "1") ? Mode::Every : Mode::Capped;
    return debugLogging ? Mode::Capped : Mode::Off;
}

// How much of a data URL a log line may carry: its scheme and media type, up to the first ';' or
// ',', so none of the payload. 0 for anything that isn't a data URL.
inline size_t dataURLLabelLength(const char* url, size_t length)
{
    static const char scheme[] = "data:";
    constexpr size_t schemeLength = sizeof(scheme) - 1;
    if (length < schemeLength)
        return 0;
    for (size_t index = 0; index < schemeLength; ++index) {
        char c = url[index];
        if (c >= 'A' && c <= 'Z')
            c = static_cast<char>(c - 'A' + 'a');
        if (c != scheme[index])
            return 0;
    }
    size_t end = schemeLength;
    while (end < length && end < 48 && url[end] != ';' && url[end] != ',')
        ++end;
    return end;
}

// Decodes that ran where the image was drawn instead of on the image decode thread.
struct InlineDecodes {
    unsigned count { 0 };
    unsigned overBudget { 0 };
    double totalMs { 0 };
    double longestMs { 0 };
    uint64_t pixels { 0 };

    // A decode that keeps the engine thread this long counts as one that would have been better off
    // on the thread.
    static constexpr double budgetMs = 8;

    void add(double ms, uint64_t decodedPixels)
    {
        ++count;
        totalMs += ms;
        pixels += decodedPixels;
        if (ms > longestMs)
            longestMs = ms;
        if (ms >= budgetMs)
            ++overBudget;
    }

    bool any() const { return count; }

    // "decodes in line: 31 (4.2 Mpx) took 120 ms, longest 18 ms, 3 over 8 ms", into a caller's buffer.
    // Whole numbers only: newlib's float formatting allocates.
    int format(char* buffer, size_t size) const
    {
        unsigned mpxTenths = static_cast<unsigned>((pixels + 50000) / 100000);
        return snprintf(buffer, size, "decodes in line: %u (%u.%u Mpx) took %u ms, longest %u ms, %u over %u ms", count, mpxTenths / 10,
            mpxTenths % 10, static_cast<unsigned>(totalMs + 0.5), static_cast<unsigned>(longestMs + 0.5), overBudget, static_cast<unsigned>(budgetMs));
    }
};

}
