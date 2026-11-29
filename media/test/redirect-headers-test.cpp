// Mac checks of RedirectHeaders: which origins count as the same, and which lines leave with a redirect.
#include "RedirectHeaders.h"

#include <cstdio>

using namespace Media::RedirectHeaders;

static int failures;

#define CHECK(condition)                                                          \
    do {                                                                          \
        if (!(condition)) {                                                       \
            std::printf("%s:%d: failed: %s\n", __FILE__, __LINE__, #condition);   \
            ++failures;                                                           \
        }                                                                         \
    } while (0)

int main()
{
    CHECK(originOf("http://Example.com/a?b#c") == "http://example.com:80");
    CHECK(originOf("https://example.com:443/x") == "https://example.com:443");
    CHECK(originOf("https://user:pw@example.com/x") == "https://example.com:443");
    CHECK(originOf("http://[::1]:8096/x") == "http://[::1]:8096");
    CHECK(originOf("http://[::1]/x") == "http://[::1]:80");
    CHECK(originOf("/relative").empty());
    CHECK(originOf("http:///nohost").empty());

    const std::string here = originOf("http://127.0.0.1:8096/Items");
    CHECK(nextOrigin(here, "/Videos/1/stream") == here);
    CHECK(nextOrigin(here, "stream?x=1") == here);
    CHECK(nextOrigin(here, "?x=1") == here);
    CHECK(nextOrigin(here, "http://127.0.0.1:8096/other") == here);
    CHECK(nextOrigin(here, "http://localhost:8096/other") != here);
    CHECK(nextOrigin(here, "http://127.0.0.1:8097/other") != here);
    CHECK(nextOrigin(here, "https://127.0.0.1:8096/other") != here);
    CHECK(nextOrigin(here, "//cdn.example.com/x") == "http://cdn.example.com:80");
    CHECK(nextOrigin(here, "/path?next=http://evil.example/") == here);

    std::vector<std::string> lines = { "X-Emby-Token: abc", "Accept: */*", "authorization: Bearer x", "User-Agent: a", "Range : bytes=0-" };
    auto kept = forOtherOrigin(lines);
    CHECK(kept.size() == 3);
    CHECK(kept[0] == "Accept: */*" && kept[1] == "User-Agent: a" && kept[2] == "Range : bytes=0-");
    CHECK(forOtherOrigin({ "no colon" }).empty());

    if (failures)
        return 1;
    std::printf("redirect-headers-test: ok\n");
    return 0;
}
