// Checks WEBKIT_WEB_PARITY's parsing and that WebPage.cpp sets every feature in the table:
//
//   parity-test <WebPage.cpp>
//
// Exits 1 on any failure.

#include "QuotaCache.h"
#include "VolumeSpace.h"
#include "WebParity.h"

#include <cstdio>
#include <cstring>
#include <fstream>
#include <set>
#include <sstream>
#include <string>

namespace {

unsigned failures = 0;

void expect(bool ok, const std::string& name)
{
    if (ok)
        return;
    printf("FAIL %s\n", name.c_str());
    failures++;
}

} // namespace

int main(int argc, char** argv)
{
    expect(WebParity::enabled(nullptr), "unset is on");
    expect(WebParity::enabled("1"), "1 is on");
    expect(WebParity::enabled(""), "empty is on");
    expect(!WebParity::enabled("0"), "0 is off");
    expect(!WebParity::enabled("off"), "off is off");

    auto folders = VolumeSpace::candidates("/vol/external01/wiiu/browsertest/data/");
    expect(folders.size() == 4 && folders.front() == "/vol/external01/wiiu/browsertest/data" && folders.back() == "/vol/external01",
        "the folder, then each parent up to the volume root");
    expect(VolumeSpace::candidates("/vol/external01").size() == 1, "a volume root is its own only candidate");
    expect(VolumeSpace::candidates("/vol/external01/").front() == "/vol/external01", "a trailing slash goes");
    expect(VolumeSpace::candidates("/data/a/b").back() == "/data", "any other absolute path ends at its first folder");
    expect(VolumeSpace::candidates("").empty(), "an empty path has none");

    // FSA answers for the root and refuses a folder under it.
    auto rootOnly = [](const std::string& path) -> std::optional<uint64_t> {
        if (path == "/vol/external01")
            return 4096;
        return std::nullopt;
    };
    auto free = VolumeSpace::freeBytes("/vol/external01/wiiu/browsertest/data", rootOnly);
    expect(free && *free == 4096, "the root's answer is used when the folder gives none");
    auto zeros = [](const std::string& path) -> std::optional<uint64_t> {
        if (path == "/vol/external01")
            return 77;
        return 0;
    };
    free = VolumeSpace::freeBytes("/vol/external01/wiiu/data", zeros);
    expect(free && *free == 77, "a 0 from the folder doesn't stop the walk");
    auto folderFirst = [](const std::string&) -> std::optional<uint64_t> { return 9; };
    free = VolumeSpace::freeBytes("/vol/external01/wiiu/data", folderFirst);
    expect(free && *free == 9, "the folder's own answer comes first");
    auto full = [](const std::string&) -> std::optional<uint64_t> { return 0; };
    free = VolumeSpace::freeBytes("/vol/external01/wiiu/data", full);
    expect(free && *free == 0, "a 0 from the root is a full card");
    auto none = [](const std::string&) -> std::optional<uint64_t> { return std::nullopt; };
    expect(!VolumeSpace::freeBytes("/vol/external01/wiiu", none), "no answer anywhere is no answer");

    // The quota cache: the first page waits for the query, later ones get the kept answer at once.
    using Answers = std::vector<uint64_t>;
    Answers got;
    auto record = [&got](uint64_t bytes) { got.push_back(bytes); };
    QuotaCache::Cache<std::function<void(uint64_t)>> cache;
    expect(cache.ask(0, record), "the first ask starts a query");
    expect(got.empty() && cache.waiting() == 1, "the first page waits for it");
    expect(!cache.ask(5, record), "a second ask while it runs starts nothing");
    expect(got.empty() && cache.waiting() == 2, "and waits too");
    cache.finished(10, 5000);
    expect(got == Answers({ 5000, 5000 }) && !cache.waiting() && !cache.running(), "both get the answer");
    got.clear();
    expect(!cache.ask(20, record) && got == Answers({ 5000 }), "a fresh answer comes at once with no query");
    got.clear();
    expect(cache.ask(10 + QuotaCache::kRefreshMs, record) && got == Answers({ 5000 }), "an old answer still comes at once and starts a query");
    got.clear();
    expect(!cache.ask(11 + QuotaCache::kRefreshMs, record) && got == Answers({ 5000 }), "one query at a time");
    cache.finished(12 + QuotaCache::kRefreshMs, std::nullopt);
    got.clear();
    expect(!cache.ask(13 + QuotaCache::kRefreshMs, record) && got == Answers({ 5000 }), "a failed refresh keeps the old answer");
    got.clear();
    expect(cache.ask(12 + QuotaCache::kRefreshMs + QuotaCache::kRetryMs, record), "it tries again after the retry wait");
    cache.finished(13 + QuotaCache::kRefreshMs + QuotaCache::kRetryMs, 7000);
    got.clear();
    expect(!cache.ask(14 + QuotaCache::kRefreshMs + QuotaCache::kRetryMs, record) && got == Answers({ 7000 }), "the new answer replaces it");

    QuotaCache::Cache<std::function<void(uint64_t)>> empty;
    got.clear();
    expect(empty.ask(0, record), "a cache with nothing asks");
    empty.finished(1, std::nullopt);
    expect(got == Answers({ 0 }), "no answer from FSA answers 0");
    got.clear();
    expect(!empty.ask(2, record) && got == Answers({ 0 }), "and isn't asked again right away");
    got.clear();
    expect(empty.ask(1 + QuotaCache::kRetryMs, record) && got.empty(), "but is after the retry wait");

    // A card that fills up: its 0 replaces the old answer, and a failed query after that keeps 0.
    QuotaCache::Cache<std::function<void(uint64_t)>> filling;
    filling.ask(0, record);
    filling.finished(1, 5000);
    got.clear();
    filling.ask(1 + QuotaCache::kRefreshMs, record);
    filling.finished(2 + QuotaCache::kRefreshMs, 0);
    got.clear();
    expect(!filling.ask(3 + QuotaCache::kRefreshMs, record) && got == Answers({ 0 }), "a full card's 0 replaces the old answer");
    got.clear();
    expect(filling.ask(2 + 2 * QuotaCache::kRefreshMs, record) && got == Answers({ 0 }), "a 0 is refreshed like any answer");
    filling.finished(3 + 2 * QuotaCache::kRefreshMs, std::nullopt);
    got.clear();
    expect(!filling.ask(4 + 2 * QuotaCache::kRefreshMs, record) && got == Answers({ 0 }), "a failed refresh keeps the 0");

    std::set<std::string> seen;
    for (const auto& feature : WebParity::kFeatures) {
        expect(seen.insert(feature.setting).second, std::string("one row for ") + feature.setting);
        expect(strlen(feature.api) > 0, std::string("an api name for ") + feature.setting);
    }
    expect(WebParity::kFeatureCount == seen.size(), "the count matches the table");

    if (argc > 1) {
        std::ifstream file(argv[1]);
        std::stringstream text;
        text << file.rdbuf();
        std::string source = text.str();
        expect(!source.empty(), "WebPage.cpp reads");
        expect(source.find("VolumeSpace::freeBytes(") != std::string::npos, "WebPage.cpp sizes the quota with VolumeSpace");
        expect(source.find("FileSystem::volumeFreeSpace") == std::string::npos, "WebPage.cpp doesn't use std::filesystem::space for the quota");
        expect(source.find("wiiu_writer_call_as(\"quota\"") != std::string::npos, "WebPage.cpp asks for the quota on the writer");
        expect(source.find("quotaCache().ask(") != std::string::npos, "WebPage.cpp answers pages from the quota cache");
        expect(source.find("FSAGetFreeSpaceSize(client, path.c_str(), answer)") != std::string::npos
                && source.find("uint64_t answer[32]") != std::string::npos,
            "WebPage.cpp hands FSAGetFreeSpaceSize a buffer past its 8 bytes");
        expect(source.find("settings.setAllowUniversalAccessFromFileURLs(false);") != std::string::npos
                && source.find("settings.setAllowUniversalAccessFromFileURLs(true)") == std::string::npos,
            "WebPage.cpp turns off universal access for every file: page");
        for (const auto& feature : WebParity::kFeatures) {
            std::string call = std::string("settings.set") + feature.setting + "(true)";
            expect(source.find(call) != std::string::npos, "WebPage.cpp calls " + call);
        }
    }

    if (failures) {
        printf("%u failed\n", failures);
        return 1;
    }
    printf("parity-test: ok\n");
    return 0;
}
