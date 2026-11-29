// The Safari features WebCore leaves off that the port turns on: Permissions, Storage, the
// compression streams, lazy images and userActivation. A run with WEBKIT_WEB_PARITY=0 fails here.

#include "browsertest.h"
#include "driver.h"

#include <string>

namespace browsertest {

namespace {

void present(TestView& test, const char* name)
{
    std::string rest;
    std::string prefix = std::string("feature ") + name + " ";
    expect(test.driver.logged(0, prefix, rest) && rest == "present", name, rest);
}

void parity()
{
    beginTest("parity");
    TestView test;
    expect(test.driver.load(testURL("parity.html")), "loads", test.driver.failure);

    for (const char* name : { "navigator.permissions", "navigator.storage", "navigator.storage.estimate",
             "CompressionStream", "DecompressionStream", "navigator.userActivation" })
        present(test, name);

    std::string rest;
    expect(test.driver.logged(0, "parity ready", rest, 30), "the probes finish", "");
    expect(test.driver.logged(0, "permissions geolocation ", rest) && rest == "denied", "geolocation is denied", rest);
    expect(test.driver.logged(0, "permissions notifications ", rest) && rest == "denied", "notifications is denied", rest);
    expect(test.driver.logged(0, "estimate ", rest) && rest.rfind("usage 0 quota ", 0) == 0 && rest != "usage 0 quota 0",
        "estimate gives a quota", rest);
    expect(test.driver.logged(0, "compress gzip ", rest) && rest.size() > 2 && rest.compare(rest.size() - 2, 2, "ok") == 0,
        "a gzip round trip", rest);
    expect(test.driver.logged(0, "lazy before scroll ", rest) && rest == "not loaded", "the lazy image waits below the fold", rest);
    expect(test.driver.logged(0, "lazy after scroll ", rest) && rest == "loaded", "the lazy image loads once it scrolls in", rest);
    expect(test.driver.logged(0, "activation before ", rest) && rest == "0 0", "no activation before a tap", rest);

    Box tap;
    expect(test.driver.box("tap", tap), "the tap button has a box");
    size_t mark = test.driver.mark();
    test.driver.click(tap.x + tap.width / 2, tap.y + tap.height / 2);
    expect(test.driver.logged(mark, "activation after ", rest) && rest == "1 1", "a tap activates the page", rest);
}

CheckSet checks(550, parity);

} // namespace

} // namespace browsertest
