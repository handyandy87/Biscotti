// The ad filter: a filter list read and then taken from the cache, a request its rule stops, one
// its exception lets through, and a page with blocking turned off getting everything.

#include "browsertest.h"
#include "driver.h"

#include <cstring>
#include <dirent.h>
#include <wiiucompat.h>

namespace browsertest {

namespace {

// Which of the page's three images loaded, as "ad kept photo" with a - for one that didn't.
std::string images(TestView& test, size_t mark)
{
    std::string result;
    for (auto* id : { "ad", "kept", "photo" }) {
        std::string rest;
        bool loaded = test.driver.logged(mark, std::string("image ") + id + " ", rest) && rest == "loaded";
        result += result.empty() ? "" : " ";
        result += loaded ? id : "-";
    }
    return result;
}

void adBlocking()
{
    beginTest("adblock");
    auto list = std::string("/vol/content/tests/adfilter.txt");
    auto first = Biscotti::setAdFilterList(list);
    expect(!first.compare(0, 6, "parsed"), "the list parses", first);
    // What it parsed to reaches the card on the SD card writer's next pass.
    wiiu_writer_flush();
    auto second = Biscotti::setAdFilterList(list);
    expect(!second.compare(0, 14, "from the cache"), "and comes from the cache the next time", second);
    // What the cache holds is the serialized list, which loads as it is by its own path too.
    std::string cached;
    if (DIR* folder = opendir("/vol/external01/wiiu/browsertest/data/AdFilter")) {
        while (dirent* entry = readdir(folder)) {
            if (strstr(entry->d_name, ".dat"))
                cached = std::string("/vol/external01/wiiu/browsertest/data/AdFilter/") + entry->d_name;
        }
        closedir(folder);
    }
    auto serialized = cached.empty() ? std::string("no cache file") : Biscotti::setAdFilterList(cached);
    expect(!serialized.compare(0, 10, "serialized"), "a serialized list loads by its path", serialized);

    TestView test;
    size_t mark = test.driver.mark();
    test.driver.load(testURL("adblock.html"));
    std::string rest;
    expect(test.driver.logged(mark, "adblock ready", rest), "the page loads");
    expect(images(test, mark) == "- kept photo", "the rule stops the ad and the exception keeps its twin", images(test, mark));
    expect(test.view.blockedRequests() == 1, "one request stopped on the page", std::to_string(test.view.blockedRequests()));

    test.view.setAdBlocking(false);
    mark = test.driver.mark();
    test.driver.load(testURL("adblock.html"));
    test.driver.logged(mark, "adblock ready", rest);
    expect(images(test, mark) == "ad kept photo", "with blocking off the page gets all three", images(test, mark));
    expect(test.view.blockedRequests() == 0, "and none are counted", std::to_string(test.view.blockedRequests()));

    auto off = Biscotti::setAdFilterList("");
    test.view.setAdBlocking(true);
    mark = test.driver.mark();
    test.driver.load(testURL("adblock.html"));
    test.driver.logged(mark, "adblock ready", rest);
    expect(off == "off" && images(test, mark) == "ad kept photo", "with no list nothing is stopped", off + ", " + images(test, mark));
}

CheckSet checks(300, adBlocking);

} // namespace

} // namespace browsertest
