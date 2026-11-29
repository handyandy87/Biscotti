// The launch: lines' text on the Mac. make launch-breakdown-test runs it.

#include "LaunchBreakdown.h"

#include <cstdio>
#include <cstring>

namespace Biscotti {
// The console's own, which the test doesn't link.
void launchFirstPageLoaded() { }
}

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
    Biscotti::LaunchBreakdown launch;
    launch.add("SD card writer", 3.2);
    launch.add("SQLite", 0.4);
    launch.add("ICU data", 341.4);
    launch.add("font file", 2069.6);
    launch.add("WebKit", 120);
    char line[400];
    launch.format(line, sizeof(line));
    const char* expected = "launch: engine start took 2535 ms: ICU data 341, font file 2070, WebKit 120";
    CHECK(!strcmp(line, expected));
    if (strcmp(line, expected))
        std::printf("got: %s\n", line);
    CHECK(launch.totalMs() > 2534 && launch.totalMs() < 2535);

    // More steps than it keeps: the rest are one other.
    Biscotti::LaunchBreakdown many;
    for (int index = 0; index < 40; ++index)
        many.add("step", 2);
    many.format(line, sizeof(line));
    CHECK(strstr(line, "engine start took 80 ms"));
    CHECK(strstr(line, "other 32"));
    CHECK(!strstr(line, "step"));

    // A short buffer is cut, not overrun.
    char small[24];
    launch.format(small, sizeof(small));
    CHECK(strlen(small) < sizeof(small));

    Biscotti::LaunchBreakdown none;
    none.format(line, sizeof(line));
    CHECK(!strcmp(line, "launch: engine start took 0 ms"));

    Biscotti::formatFirstPageLine(line, sizeof(line), 1000, 3535, 4985);
    CHECK(!strcmp(line, "launch: first page finished loading 1450 ms after the engine start, 3985 ms after it began"));

    std::printf(failures ? "%d failed\n" : "launch breakdown ok\n", failures);
    return failures ? 1 : 0;
}
