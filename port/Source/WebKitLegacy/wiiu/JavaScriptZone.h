#pragma once

// ICU's side of WEBKIT_IANA_TIME_ZONE, ICU's C API only, so icu/zonetest.cpp runs the same code on
// the Mac against the console's ICU data.

#include <cstddef>
#include <cstring>
#include <unicode/ucal.h>

namespace Biscotti {

// Sets canonical to id's canonical system zone id (US/Central gives America/Chicago) and minutes
// to its offset from UTC at nowMs, daylight saving included. Returns false for anything ICU doesn't
// know as a system zone: a custom GMT-05:00, an unknown or non-ASCII id, or one too long for
// canonical.
inline bool javaScriptZoneLookup(const char* id, double nowMs, char* canonical, size_t size, int* minutes)
{
    constexpr size_t limit = 128;
    if (!id || !*id || !size)
        return false;
    size_t length = strlen(id);
    if (length >= limit)
        return false;
    UChar input[limit];
    for (size_t i = 0; i < length; ++i) {
        unsigned char c = static_cast<unsigned char>(id[i]);
        if (c >= 128)
            return false;
        input[i] = c;
    }
    UErrorCode error = U_ZERO_ERROR;
    UBool system = false;
    UChar output[limit];
    int32_t count = ucal_getCanonicalTimeZoneID(input, static_cast<int32_t>(length), output, limit, &system, &error);
    if (U_FAILURE(error) || !system || count <= 0 || static_cast<size_t>(count) >= size || static_cast<size_t>(count) >= limit)
        return false;
    for (int32_t i = 0; i < count; ++i) {
        if (output[i] >= 128)
            return false;
        canonical[i] = static_cast<char>(output[i]);
    }
    canonical[count] = 0;
    UCalendar* calendar = ucal_open(output, count, "", UCAL_GREGORIAN, &error);
    if (U_FAILURE(error) || !calendar) {
        if (calendar)
            ucal_close(calendar);
        canonical[0] = 0;
        return false;
    }
    ucal_setMillis(calendar, nowMs, &error);
    int32_t raw = ucal_get(calendar, UCAL_ZONE_OFFSET, &error);
    int32_t daylight = ucal_get(calendar, UCAL_DST_OFFSET, &error);
    ucal_close(calendar);
    if (U_FAILURE(error)) {
        canonical[0] = 0;
        return false;
    }
    *minutes = (raw + daylight) / 60000;
    return true;
}

} // namespace Biscotti
