// The user agent pages and servers get: macOS Safari's when the app sets none, with the
// navigator.platform and navigator.vendor Safari has, and the page's own in its about:blank and
// data: frames too.

#include "browsertest.h"
#include "driver.h"

#include <string>

namespace browsertest {

namespace {

// What UserAgentWiiU.cpp gives an app that sets no agent.
const char* const kSafari = "Mozilla/5.0 (Macintosh; Intel Mac OS X 10_15_7) AppleWebKit/605.1.15 "
                            "(KHTML, like Gecko) Version/26.6.1 Safari/605.1.15";

// Loads agent.html into test and checks that the page and both its frames report agent.
void frames(TestView& test, const std::string& agent)
{
    expect(test.driver.load(testURL("agent.html")), "loads", test.driver.failure);
    std::string rest;
    expect(test.driver.logged(0, "agent ", rest) && rest == agent, "the page", rest);
    expect(test.driver.logged(0, "blank ", rest) && rest == agent, "an about:blank frame", rest);
    expect(test.driver.logged(0, "data ", rest) && rest == agent, "a data: frame", rest);
}

void defaultAgent()
{
    beginTest("agent");
    TestView test;
    frames(test, kSafari);
    std::string rest;
    expect(test.driver.logged(0, "platform ", rest) && rest == "MacIntel", "navigator.platform", rest);
    expect(test.driver.logged(0, "vendor ", rest) && rest == "Apple Computer, Inc.", "navigator.vendor", rest);
    expect(Biscotti::defaultUserAgent() == kSafari, "defaultUserAgent() gives the app the same", Biscotti::defaultUserAgent());
}

void appAgent()
{
    beginTest("appagent");
    TestView test;
    test.view.setUserAgent("Biscotti Web browsertest");
    frames(test, "Biscotti Web browsertest");
}

void agentHeader()
{
    beginTest("agentheader");
    TestView test;
    test.driver.load("https://httpbin.org/user-agent", 30);
    auto text = test.driver.text();
    expect(text.find(kSafari) != std::string::npos, "a server gets it too", text.substr(0, 200));
}

CheckSet local(600, [] {
    defaultAgent();
    appAgent();
});
CheckSet network(1200, agentHeader);

} // namespace

} // namespace browsertest
