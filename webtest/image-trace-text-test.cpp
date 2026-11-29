// The images: line's data URL label and in-line decode totals on the Mac. make image-trace-text-test
// runs it.

#include "ImageTraceTextWiiU.h"

#include <cstdio>
#include <cstring>
#include <string>

using namespace WebCore::ImageTraceText;

static int failures = 0;

#define CHECK(condition)                                                          \
    do {                                                                          \
        if (!(condition)) {                                                       \
            std::printf("FAIL line %d: %s\n", __LINE__, #condition);              \
            ++failures;                                                           \
        }                                                                         \
    } while (0)

static std::string label(const std::string& url)
{
    return url.substr(0, dataURLLabelLength(url.data(), url.size()));
}

int main()
{
    CHECK(modeFromValue(nullptr, false) == Mode::Off);
    CHECK(modeFromValue(nullptr, true) == Mode::Capped);
    CHECK(modeFromValue("1", false) == Mode::Every);
    CHECK(modeFromValue("0", true) == Mode::Off);
    CHECK(modeFromValue("capped", false) == Mode::Capped);
    CHECK(modeFromValue("", false) == Mode::Capped);
    CHECK(label("data:image/png;base64,iVBORw0KGgBX2EQ") == "data:image/png");
    CHECK(label("data:image/svg+xml,%3Csvg") == "data:image/svg+xml");
    CHECK(label("DATA:image/gif;base64,R0lG") == "DATA:image/gif");
    CHECK(label("data:,hello") == "data:");
    CHECK(label("data:") == "data:");
    CHECK(label("https://example.com/a.png") == "");
    CHECK(label("dat") == "");
    CHECK(label("") == "");
    // A media type with no end in sight is cut, and never reads past the length it was given.
    CHECK(label("data:" + std::string(200, 'a')).size() == 48);
    CHECK(dataURLLabelLength("data:image/png;x", 8) == 8);

    InlineDecodes totals;
    CHECK(!totals.any());
    totals.add(2.2, 40000);
    totals.add(18.4, 1500000);
    totals.add(8.0, 100000);
    CHECK(totals.any());
    CHECK(totals.count == 3);
    CHECK(totals.overBudget == 2);
    CHECK(totals.longestMs > 18.3 && totals.longestMs < 18.5);
    char line[160];
    totals.format(line, sizeof(line));
    CHECK(!strcmp(line, "decodes in line: 3 (1.6 Mpx) took 29 ms, longest 18 ms, 2 over 8 ms"));
    if (strcmp(line, "decodes in line: 3 (1.6 Mpx) took 29 ms, longest 18 ms, 2 over 8 ms"))
        std::printf("got: %s\n", line);

    std::printf(failures ? "%d failed\n" : "image trace text ok\n", failures);
    return failures ? 1 : 0;
}
