// data: URLs in the top frame: the app's own View::load shows one, and Back, Forward and Reload
// onto it do too, while a page's script, a link and window.open still get WebCore's refusal.

#include "browsertest.h"
#include "driver.h"

#include "BiscottiBrowsing.h"

#include <algorithm>
#include <memory>
#include <string>

namespace browsertest {

namespace {

using Biscotti::Tab;
using Biscotti::TabClient;

const char* const kDataPage = "data:text/html,<title>Data page</title><script>console.log('data page')</script>";
const char* const kScriptPage = "data:text/html,<script>console.log('data page from a script')</script>";
const char* const kRefusal = "Not allowed to navigate top frame to data URL";

struct TestTab {
    explicit TestTab(TabClient&& client = { })
        : tab(viewWidth(), viewHeight(), driver.client(), std::move(client))
    {
        driver.attach(tab.view());
    }

    ~TestTab()
    {
        driver.detach();
    }

    Driver driver;
    Tab tab;
};

// Whether a console line from the mark'th on starts with prefix.
bool loggedSince(const Driver& driver, size_t mark, const std::string& prefix)
{
    return std::any_of(driver.console.begin() + std::min(mark, driver.console.size()), driver.console.end(),
        [&](const std::string& line) { return !line.compare(0, prefix.size(), prefix); });
}

std::string shortURL(const std::string& url)
{
    return url.size() > 48 ? url.substr(0, 48) + "..." : url;
}

void dataURLs()
{
    beginTest("dataurls");
    std::unique_ptr<TestTab> opened;
    TabClient client;
    client.newWindow = [&](const std::string&) -> Tab* {
        opened = std::make_unique<TestTab>();
        return &opened->tab;
    };
    TestTab test(std::move(client));
    std::string rest;

    size_t mark = test.driver.mark();
    test.driver.load(kDataPage);
    expect(test.driver.logged(mark, "data page", rest), "the app's load of a data: URL shows its page", shortURL(test.tab.url()));
    expect(!loggedSince(test.driver, mark, kRefusal), "with no refusal");

    auto page = testURL("dataurl.html");
    mark = test.driver.mark();
    test.driver.load(page);
    if (!expect(test.driver.logged(mark, "data urls ready", rest), "a page after it"))
        return;
    mark = test.driver.mark();
    test.tab.goBack();
    expect(waitFor([&] { return test.tab.title() == "Data page"; }, 10), "back onto the data: page", shortURL(test.tab.url()));
    test.tab.goForward();
    expect(waitFor([&] { return test.tab.url() == page; }, 10), "forward off it", shortURL(test.tab.url()));
    test.tab.goBack();
    expect(waitFor([&] { return test.tab.title() == "Data page"; }, 10), "and back again", shortURL(test.tab.url()));
    size_t beforeReload = test.driver.mark();
    test.tab.reload();
    expect(test.driver.logged(beforeReload, "data page", rest, 10), "reload runs it again");
    expect(!loggedSince(test.driver, mark, kRefusal), "with no refusal on the way");

    mark = test.driver.mark();
    test.driver.load(page);
    if (!expect(test.driver.logged(mark, "data urls ready", rest), "the page with the link"))
        return;
    expect(test.driver.run(std::string("location.href = \"") + kScriptPage + "\"", kRefusal, rest), "a page's script can't go to one");
    idle(0.5);
    expect(test.tab.url() == page && !loggedSince(test.driver, mark, "data page"), "and the page stays", shortURL(test.tab.url()));

    Box link;
    Box open;
    if (!expect(test.driver.box("link", link) && test.driver.box("open", open), "the page is laid out"))
        return;
    mark = test.driver.mark();
    test.driver.click(link.x + 10, link.y + link.height / 2);
    expect(test.driver.logged(mark, kRefusal, rest), "a link to one is turned down");
    idle(0.5);
    expect(test.tab.url() == page && !loggedSince(test.driver, mark, "data page"), "and the page stays", shortURL(test.tab.url()));

    test.driver.click(open.x + 10, open.y + open.height / 2);
    if (!expect(waitFor([&] { return opened != nullptr; }, 3), "window.open asks for a window"))
        return;
    idle(1);
    bool shown = opened->tab.url().compare(0, 5, "data:") == 0 || loggedSince(opened->driver, 0, "data page");
    expect(!shown, "and the data: URL doesn't show in it", shortURL(opened->tab.url()));
}

CheckSet checks(120, dataURLs);

} // namespace

} // namespace browsertest
