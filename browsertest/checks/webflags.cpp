// The compile flags the port turns on: variable fonts and the color-scheme property, and
// OffscreenCanvas when it is built in. A build with the first two off fails here.

#include "browsertest.h"
#include "driver.h"

#include <string>

namespace browsertest {

namespace {

void webflags()
{
    beginTest("webflags");
    TestView test;
    expect(test.driver.load(testURL("webflags.html")), "loads", test.driver.failure);

    std::string rest;
    expect(test.driver.logged(0, "webflags ready", rest, 30), "the probes finish", "");
    expect(test.driver.logged(0, "variable result ", rest) && rest == "varies", "the weight axis changes the bar", rest);
    // OffscreenCanvas is a compile flag that is off while the code area is tight.
    if (test.driver.logged(0, "offscreen status ", rest) && rest == "present")
        expect(test.driver.logged(0, "offscreen pixels ", rest) && rest == "255,0,0 0,0,255", "an OffscreenCanvas draw reaches a visible canvas", rest);
    expect(test.driver.logged(0, "dark scheme ", rest) && rest == "supported", "the color-scheme property is known", rest);
    expect(test.driver.logged(0, "dark computed ", rest) && rest == "dark", "color-scheme reads back", rest);
    snapshot(test.view, "webflags");
}

CheckSet checks(560, webflags);

} // namespace

} // namespace browsertest
