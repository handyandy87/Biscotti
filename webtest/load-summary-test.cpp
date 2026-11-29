// WEBKIT_LOAD_TIMING's summary on the Mac: loads added up by kind, the line, and the reset. make
// load-summary-test runs it.

#include "LoadSummaryWiiU.h"

#include <cstdio>
#include <cstring>

using namespace WebCore::LoadSummary;

static int failures = 0;

#define CHECK(condition)                                                          \
    do {                                                                          \
        if (!(condition)) {                                                       \
            std::printf("FAIL line %d: %s\n", __LINE__, #condition);              \
            ++failures;                                                           \
        }                                                                         \
    } while (0)

int main()
{
    CHECK(kindForName("script") == Kind::Script && kindForName("page") == Kind::Page && kindForName("media") == Kind::Media);
    CHECK(kindForName("other") == Kind::Other && kindForName("something") == Kind::Other && kindForName("") == Kind::Other);

    Summary summary;
    CHECK(!summary.any());
    summary.add({ Kind::Script, Ending::Done, false, 600 * 1024, 640, 200, 40 });
    summary.add({ Kind::Script, Ending::Done, true, 300 * 1024, 120, 10, 0 });
    summary.add({ Kind::Image, Ending::Failed, false, 0, 90, 80, 5 });
    summary.add({ Kind::Image, Ending::Canceled, false, 1024, 10, 10, 0 });
    summary.add({ Kind::Page, Ending::Done, false, 20 * 1024 * 1024, 2000, 0, 300 });
    CHECK(summary.any());
    CHECK(summary.kind(Kind::Script).count == 2 && summary.kind(Kind::Script).bytes == 900 * 1024);
    CHECK(summary.kind(Kind::Script).longestMs == 640 && summary.kind(Kind::Script).queueMs == 210 && summary.kind(Kind::Script).heldMs == 40);
    CHECK(summary.kind(Kind::Script).fromDiskCache == 1);
    CHECK(summary.kind(Kind::Image).failed == 1 && summary.kind(Kind::Image).canceled == 1);
    CHECK(summary.kind(Kind::Font).count == 0);

    char line[900];
    summary.format(line, sizeof(line));
    const char* expected = "loads: summary: 5 ended (1 failed, 1 canceled, 1 from the disk cache), 20.9 MB; page 1: 20480 KB, 2000 ms, max 2000, queue 0, held 300"
        "; image 2: 1 KB, 100 ms, max 90, queue 90, held 5, 1 failed"
        "; script 2: 900 KB, 760 ms, max 640, queue 210, held 40";
    CHECK(!strcmp(line, expected));
    if (strcmp(line, expected))
        std::printf("got: %s\n", line);

    // A line for every kind still fits the system log's line.
    Summary every;
    for (size_t index = 0; index < kindCount; ++index)
        every.add({ static_cast<Kind>(index), Ending::Failed, true, 123456789ull, 99999, 99999, 99999 });
    int length = every.format(line, sizeof(line));
    CHECK(length > 0 && static_cast<size_t>(length) < 700);

    // A short buffer is cut, not overrun.
    char small[40];
    summary.format(small, sizeof(small));
    CHECK(strlen(small) < sizeof(small));

    summary.reset();
    CHECK(!summary.any() && summary.kind(Kind::Script).count == 0);

    std::printf(failures ? "%d failed\n" : "load summary ok\n", failures);
    return failures ? 1 : 0;
}
