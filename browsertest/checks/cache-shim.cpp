// biscottiCaches over IndexedDB with WEBKIT_CACHE_SHIM=1: limits, matching and rollback, and a
// sentinel entry that a second run reads back.

#include "browsertest.h"
#include "driver.h"

#include <string>

namespace browsertest {
namespace {

void cacheShim()
{
    beginTest("cache-shim");
    TestView test;
    bool loaded = test.driver.load(testURL("cache-shim.html"));
    expect(loaded, "loads", test.driver.failure);

    std::string result;
    bool finished = loaded && test.driver.logged(0, "cache-shim result ", result, 90);
    bool passed = finished && (result == "pass" || result == "off");
    expect(passed, "the subset checks finish", result);
    logLine("cache-shim suite %s", passed ? result.c_str() : "fail");
}

CheckSet checks(565, cacheShim);

}
}
