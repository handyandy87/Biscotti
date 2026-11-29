// A page that loads from the app's content, as every other check needs.

#include "browsertest.h"
#include "driver.h"

namespace browsertest {

namespace {

void basicPage()
{
    beginTest("basic");
    TestView test;
    expect(test.driver.load(testURL("basic.html")), "loads", test.driver.failure);
    // The title reaches the app from a task on the page's event loop, after the load has finished.
    expect(waitFor([&] { return test.driver.title == "Basic page"; }, 3), "title", test.driver.title);
    expect(test.driver.url == testURL("basic.html"), "url", test.driver.url);
    std::string rest;
    expect(test.driver.logged(0, "basic ready", rest), "script runs");
    expect(snapshot(test.view, "page"), "snapshot written");
}

CheckSet checks(0, basicPage);

} // namespace

} // namespace browsertest
