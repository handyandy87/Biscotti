// What the curl disk cache did for one load, for WEBKIT_LOAD_TIMING's load: line. Plain C++, so the
// Mac test checks the field's text.

#pragma once

#include <cstddef>
#include <cstdio>
#include <cstring>

namespace WebCore {

struct DiskCacheLog {
    enum class Result {
        // Nothing recorded for the load, so the line gets no field.
        None,
        // No usable entry, so the request went out without validators.
        Miss,
        // Validators went out and a 304 came back: the body is the entry's.
        Revalidated,
        // Validators went out and the answer wasn't a 304.
        Changed,
        // A 304 came back but the entry was gone by then, so the load got no body.
        Lost,
        // The cache wasn't asked: a reload, or WebCore sent its own validators.
        Skipped,
        // The entry was fresh, so it served with no request.
        Fresh,
    };

    Result result { Result::None };
    // The answer made a new entry.
    bool stored { false };
    // The validators sent, cut to fit, empty when not sent.
    char ifNoneMatch[72] { };
    char ifModifiedSince[40] { };
    // A fresh entry's age and lifetime in seconds, and whether it said immutable. Kept small, since
    // the log sits in a HashMap whose values WTF caps at 150 bytes.
    unsigned age { 0 };
    unsigned lifetime { 0 };
    bool immutable { false };

    template<size_t size> static void copyValidator(char (&slot)[size], const char* value, size_t length)
    {
        if (!value)
            length = 0;
        if (length >= size)
            length = size - 1;
        if (length)
            memcpy(slot, value, length);
        slot[length] = '\0';
    }
};

inline const char* diskCacheResultName(DiskCacheLog::Result result)
{
    switch (result) {
    case DiskCacheLog::Result::None:
        return nullptr;
    case DiskCacheLog::Result::Miss:
        return "miss";
    case DiskCacheLog::Result::Revalidated:
        return "revalidated 304";
    case DiskCacheLog::Result::Changed:
        return "changed";
    case DiskCacheLog::Result::Lost:
        return "304 without its entry";
    case DiskCacheLog::Result::Skipped:
        return "skipped";
    case DiskCacheLog::Result::Fresh:
        return "fresh";
    }
    return nullptr;
}

// Writes the field, like ", cache revalidated 304 (If-None-Match W/"66f9-5a1", If-Modified-Since Tue,
// 30 Sep 2026 01:02:03 GMT)", ", cache miss, stored" or ", cache fresh (age 3612 s of 2592000 s,
// immutable)", into out. Returns what snprintf would, and 0 with out empty for a load with nothing
// recorded.
inline int formatDiskCacheField(char* out, size_t size, const DiskCacheLog& log)
{
    if (size)
        out[0] = '\0';
    const char* name = diskCacheResultName(log.result);
    if (!name)
        return 0;
    if (log.result == DiskCacheLog::Result::Fresh)
        return snprintf(out, size, ", cache fresh (age %u s of %u s%s)", log.age, log.lifetime, log.immutable ? ", immutable" : "");
    bool etag = log.ifNoneMatch[0];
    bool date = log.ifModifiedSince[0];
    return snprintf(out, size, ", cache %s%s%s%s%s%s%s%s%s", name,
        etag || date ? " (" : "",
        etag ? "If-None-Match " : "", log.ifNoneMatch,
        etag && date ? ", " : "",
        date ? "If-Modified-Since " : "", log.ifModifiedSince,
        etag || date ? ")" : "",
        log.stored ? ", stored" : "");
}

}
