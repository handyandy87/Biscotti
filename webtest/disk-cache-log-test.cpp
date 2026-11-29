// Checks the disk cache field on WEBKIT_LOAD_TIMING's load: line for each result:
//
//   disk-cache-log-test
//
// Exits 1 on any failure.

#include "DiskCacheLogWiiU.h"

#include <string>

namespace {

unsigned failures = 0;

using WebCore::DiskCacheLog;

DiskCacheLog make(DiskCacheLog::Result result, const char* etag = "", const char* date = "", bool stored = false)
{
    DiskCacheLog log;
    log.result = result;
    DiskCacheLog::copyValidator(log.ifNoneMatch, etag, strlen(etag));
    DiskCacheLog::copyValidator(log.ifModifiedSince, date, strlen(date));
    log.stored = stored;
    return log;
}

void expect(const char* name, const DiskCacheLog& log, const std::string& want, size_t size = 256)
{
    char out[256];
    int length = WebCore::formatDiskCacheField(out, size, log);
    std::string got = size ? out : "";
    bool lengthRight = size ? static_cast<size_t>(length) == strlen(out) || static_cast<size_t>(length) >= size : true;
    if (got == want && lengthRight) {
        printf("PASS %s\n", name);
        return;
    }
    failures++;
    printf("FAIL %s: got [%s] (%d), wanted [%s]\n", name, got.c_str(), length, want.c_str());
}

}

int main()
{
    const char* etag = "W/\"66f9a1b2-e5063\"";
    const char* date = "Tue, 30 Sep 2026 01:02:03 GMT";

    expect("nothing recorded", make(DiskCacheLog::Result::None), "");
    expect("miss", make(DiskCacheLog::Result::Miss), ", cache miss");
    expect("miss, stored", make(DiskCacheLog::Result::Miss, "", "", true), ", cache miss, stored");
    expect("revalidated, both validators", make(DiskCacheLog::Result::Revalidated, etag, date),
        ", cache revalidated 304 (If-None-Match W/\"66f9a1b2-e5063\", If-Modified-Since Tue, 30 Sep 2026 01:02:03 GMT)");
    expect("revalidated, ETag only", make(DiskCacheLog::Result::Revalidated, etag),
        ", cache revalidated 304 (If-None-Match W/\"66f9a1b2-e5063\")");
    expect("revalidated, date only", make(DiskCacheLog::Result::Revalidated, "", date),
        ", cache revalidated 304 (If-Modified-Since Tue, 30 Sep 2026 01:02:03 GMT)");
    expect("changed, stored", make(DiskCacheLog::Result::Changed, etag, "", true),
        ", cache changed (If-None-Match W/\"66f9a1b2-e5063\"), stored");
    expect("lost", make(DiskCacheLog::Result::Lost, etag), ", cache 304 without its entry (If-None-Match W/\"66f9a1b2-e5063\")");
    expect("skipped", make(DiskCacheLog::Result::Skipped), ", cache skipped");
    expect("short buffer", make(DiskCacheLog::Result::Miss), ", cac", 6);

    auto fresh = make(DiskCacheLog::Result::Fresh);
    fresh.age = 3612;
    fresh.lifetime = 2592000;
    expect("fresh", fresh, ", cache fresh (age 3612 s of 2592000 s)");
    fresh.immutable = true;
    expect("fresh, immutable", fresh, ", cache fresh (age 3612 s of 2592000 s, immutable)");

    DiskCacheLog none;
    none.result = DiskCacheLog::Result::Miss;
    DiskCacheLog::copyValidator(none.ifNoneMatch, nullptr, 0);
    expect("null validator", none, ", cache miss");

    std::string longTag(200, 'x');
    auto cut = make(DiskCacheLog::Result::Changed, longTag.c_str());
    expect("long ETag cut to its slot", cut, ", cache changed (If-None-Match " + std::string(sizeof(cut.ifNoneMatch) - 1, 'x') + ")");

    if (failures) {
        printf("%u failed\n", failures);
        return 1;
    }
    printf("all passed\n");
    return 0;
}
