// UrlLog.h on the Mac:
//
//   url-log-test
//
// A URL keeps its host and path and loses the scheme, user, password, query and fragment. Exits 1
// on any failure.

#include "UrlLog.h"

#include <cstdio>

namespace {

unsigned failures = 0;

void expect(const char* url, const char* want)
{
    std::string got = Media::urlForLog(url);
    if (got != want) {
        ++failures;
        printf("FAIL: %s gave %s, wanted %s\n", url, got.c_str(), want);
    }
}

} // namespace

int main()
{
    expect("https://example.com/Videos/42/master.m3u8?api_key=SECRET&x=1", "example.com/Videos/42/master.m3u8");
    expect("http://user:pass@host:8096/a/b.mp4", "host:8096/a/b.mp4");
    expect("https://host/a#token=SECRET", "host/a");
    expect("https://host", "host");
    expect("sd:/wiiu/music/a.m4a", "sd:/wiiu/music/a.m4a");
    expect("", "");
    printf(failures ? "url-log-test failed\n" : "url-log-test passed\n");
    return failures ? 1 : 0;
}
