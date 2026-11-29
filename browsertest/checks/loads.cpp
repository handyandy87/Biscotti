// A navigation's loadStarted and loadFinished: one of each, the finish only once everything the
// page loads is in, nothing for what a loaded page fetches later, a finish after a failure, and a
// pair for loadHTML and loadErrorPage like any load.

#include "browsertest.h"
#include "driver.h"

#include <string>

namespace browsertest {

namespace {

std::string counts(const Driver& driver)
{
    return std::to_string(driver.starts) + " started, " + std::to_string(driver.loads) + " finished, " + std::to_string(driver.failures) + " failed";
}

void loadEvents()
{
    beginTest("loads");
    TestView test;
    // The image's answer takes two seconds, and the page's load waits for it.
    double start = nowMs();
    test.view.loadHTML("<title>Slow</title><img src='https://httpbin.org/delay/2'>", "https://httpbin.org/");
    bool finished = waitFor([&] { return test.driver.loads > 0; }, 30);
    int took = static_cast<int>(nowMs() - start);
    expect(finished && took > 1800, "a page finishes after its slow image", std::to_string(took) + " ms");
    idle(0.5);
    expect(test.driver.starts == 1 && test.driver.loads == 1, "once each", counts(test.driver));

    std::string rest;
    test.driver.run("fetch('https://httpbin.org/get').then(function (answer) { return answer.text(); }).then(function () { console.log('fetched'); })", "fetched", rest, 30);
    idle(0.5);
    expect(test.driver.starts == 1 && test.driver.loads == 1, "a fetch after it starts and finishes nothing", counts(test.driver));

    auto missing = testURL("loads-missing.html");
    test.driver.load(missing);
    idle(0.5);
    expect(test.driver.starts == 2 && test.driver.failures == 1 && test.driver.loads == 2, "a load that fails starts and finishes once too", counts(test.driver));

    test.view.loadErrorPage("<!DOCTYPE html><title>Load error</title><p>That page didn't load.</p>", missing);
    waitFor([&] { return test.driver.loads > 2; }, 5);
    idle(0.5);
    expect(test.driver.starts == 3 && test.driver.loads == 3, "and so does the app's error page", counts(test.driver));
}

CheckSet network(1300, loadEvents);

} // namespace

} // namespace browsertest
