// Checks the disk cache's freshness arithmetic and which entries serve with no request:
//
//   disk-cache-fresh-test
//
// Exits 1 on any failure.

#include "DiskCacheFreshWiiU.h"

#include <cstdio>
#include <map>
#include <string>
#include <utility>
#include <vector>

namespace {

unsigned failures = 0;

using WebCore::DiskCacheFreshness;
using WebCore::DiskCacheFreshnessInput;

// Stored at 1,000,000 s on the console's clock, with the server's Date the same.
constexpr double stored = 1000000;
constexpr double day = 24 * 60 * 60;

DiskCacheFreshnessInput entry(double since, double maxAge = NAN)
{
    DiskCacheFreshnessInput input;
    input.storedTime = stored;
    input.now = stored + since;
    input.date = stored;
    input.maxAge = maxAge;
    return input;
}

void expect(const char* name, const DiskCacheFreshnessInput& input, DiskCacheFreshness want, double age = -1, double lifetime = -1)
{
    auto got = WebCore::diskCacheFreshness(input);
    bool ok = got.freshness == want && (age < 0 || got.age == age) && (lifetime < 0 || got.lifetime == lifetime);
    if (ok) {
        printf("PASS %s\n", name);
        return;
    }
    failures++;
    printf("FAIL %s: got %s age %.0f lifetime %.0f, wanted %s", name, WebCore::diskCacheFreshnessName(got.freshness), got.age,
        got.lifetime, WebCore::diskCacheFreshnessName(want));
    if (age >= 0)
        printf(" age %.0f", age);
    if (lifetime >= 0)
        printf(" lifetime %.0f", lifetime);
    printf("\n");
}

void check(bool ok, const char* name)
{
    if (ok)
        printf("PASS %s\n", name);
    else {
        failures++;
        printf("FAIL %s\n", name);
    }
}

// A load as the curl cache sees it: the first request's URL, the URL the answer came from after
// any redirects, and the answer's status. The cache keeps a 200 under the first URL only when it's
// that URL's own answer, and the next load of the first URL serves what's kept with no request.
struct Load {
    std::string firstUrl;
    std::string answerUrl;
    int status;
};

bool servedWithNoRequest(const std::vector<Load>& loads, const std::string& url)
{
    std::map<std::string, std::string> kept;
    for (auto& load : loads) {
        auto key = load.firstUrl.substr(0, load.firstUrl.find('#'));
        if (load.status == 200 && WebCore::diskCacheAnswerIsFor(load.firstUrl, load.answerUrl))
            kept[key] = load.answerUrl;
        else
            kept.erase(key);
    }
    return kept.count(url.substr(0, url.find('#')));
}

// An entry's headers, and the headers it has after a 304, by diskCacheRevalidatedHeader.
using Headers = std::vector<std::pair<std::string, std::string>>;

const std::string* find(const Headers& headers, const std::string& name)
{
    for (auto& header : headers) {
        if (WebCore::diskCacheHeaderNameIs(header.first, name))
            return &header.second;
    }
    return nullptr;
}

Headers revalidate(const Headers& entry, const Headers& notModified)
{
    Headers merged;
    for (auto& header : entry) {
        std::string lowercase;
        for (char c : header.first)
            lowercase.push_back(c >= 'A' && c <= 'Z' ? char(c - 'A' + 'a') : c);
        bool sent = find(notModified, lowercase);
        if (WebCore::diskCacheRevalidatedHeader(header.first, sent) == WebCore::DiskCacheRevalidated::Keep)
            merged.push_back(header);
    }
    for (auto& header : notModified) {
        if (WebCore::diskCacheRevalidatedHeader(header.first, true) == WebCore::DiskCacheRevalidated::Take)
            merged.push_back(header);
    }
    return merged;
}

// The freshness input for headers stored at storedTime, with Date and Age as plain seconds.
DiskCacheFreshnessInput fromHeaders(const Headers& headers, double storedTime, double now)
{
    DiskCacheFreshnessInput input;
    input.storedTime = storedTime;
    input.now = now;
    input.maxAge = 3600;
    if (auto* date = find(headers, "date"))
        input.date = std::stod(*date);
    if (auto* age = find(headers, "age"))
        input.age = std::stod(*age);
    return input;
}

}

int main()
{
    expect("fresh, max-age", entry(60, 3600), DiskCacheFreshness::Fresh, 60, 3600);
    expect("expired, max-age", entry(3600, 3600), DiskCacheFreshness::Stale, 3600, 3600);
    expect("max-age=0", entry(0, 0), DiskCacheFreshness::NoLifetime);

    auto immutable = entry(3 * day, 31536000);
    immutable.immutable = true;
    expect("immutable, a year capped to 30 days", immutable, DiskCacheFreshness::Fresh, 3 * day, 30 * day);
    immutable.now = stored + 31 * day;
    expect("immutable past the cap", immutable, DiskCacheFreshness::Stale);
    auto immutableOnly = entry(60);
    immutableOnly.immutable = true;
    expect("immutable with no lifetime", immutableOnly, DiskCacheFreshness::NoLifetime);

    auto noCache = entry(60, 3600);
    noCache.noCache = true;
    expect("no-cache", noCache, DiskCacheFreshness::MustAsk);
    auto noStore = entry(60, 3600);
    noStore.noStore = true;
    expect("no-store", noStore, DiskCacheFreshness::MustAsk);
    auto mustRevalidate = entry(60, 3600);
    mustRevalidate.mustRevalidate = true;
    expect("must-revalidate", mustRevalidate, DiskCacheFreshness::MustAsk);
    auto varies = entry(60, 3600);
    varies.varies = true;
    expect("Vary on something else", varies, DiskCacheFreshness::MustAsk);

    if (WebCore::diskCacheKeeps(false, true) && !WebCore::diskCacheKeeps(false, false) && !WebCore::diskCacheKeeps(true, true))
        printf("PASS kept: a validator and no no-store, so nothing without validators ever serves fresh\n");
    else {
        failures++;
        printf("FAIL kept: a validator and no no-store\n");
    }

    check(WebCore::diskCacheRequestForbidsStore(true, ""), "a request for no cache at all stores nothing");
    check(WebCore::diskCacheRequestForbidsStore(false, "no-store"), "a request's no-store stores nothing");
    check(WebCore::diskCacheRequestForbidsStore(false, "max-age=0, No-Store"), "a request's no-store among others, any case");
    check(!WebCore::diskCacheRequestForbidsStore(false, ""), "a plain request stores");
    check(!WebCore::diskCacheRequestForbidsStore(false, "no-cache, max-age=0"), "a request's no-cache still stores");
    check(!WebCore::diskCacheRequestForbidsStore(false, "no-storex"), "only the whole word no-store counts");

    auto expires = entry(60);
    expires.expires = stored + 600;
    expect("Expires against Date", expires, DiskCacheFreshness::Fresh, 60, 600);
    expires.now = stored + 600;
    expect("Expires reached", expires, DiskCacheFreshness::Stale);
    auto expiresNoDate = entry(60);
    expiresNoDate.date = NAN;
    expiresNoDate.expires = stored + 600;
    expect("Expires with no Date, against the stored time", expiresNoDate, DiskCacheFreshness::Fresh, 60, 600);
    auto expiresBefore = entry(60);
    expiresBefore.expires = stored - 1;
    expect("Expires before Date", expiresBefore, DiskCacheFreshness::NoLifetime);
    auto maxAgeWins = entry(60, 30);
    maxAgeWins.expires = stored + 3600;
    expect("max-age over Expires", maxAgeWins, DiskCacheFreshness::Stale, 60, 30);

    auto ageHeader = entry(60, 3600);
    ageHeader.age = 3500;
    expect("Age header counts", ageHeader, DiskCacheFreshness::Fresh, 3560, 3600);
    ageHeader.age = 3550;
    expect("Age header makes it stale", ageHeader, DiskCacheFreshness::Stale, 3610, 3600);
    auto ageAndDate = entry(60, 3600);
    ageAndDate.date = stored - 100;
    ageAndDate.age = 50;
    expect("Date further behind than Age", ageAndDate, DiskCacheFreshness::Fresh, 160, 3600);
    ageAndDate.age = 150;
    expect("Age further behind than Date", ageAndDate, DiskCacheFreshness::Fresh, 210, 3600);

    auto consoleAhead = entry(60, 3600);
    consoleAhead.date = stored - 7200;
    expect("console clock 2 h ahead of the server", consoleAhead, DiskCacheFreshness::Stale, 7260, 3600);
    auto consoleBehind = entry(60, 3600);
    consoleBehind.date = stored + 7200;
    expect("console clock 2 h behind the server", consoleBehind, DiskCacheFreshness::Fresh, 60, 3600);
    expect("clock gone back past the stored time", entry(-5, 3600), DiskCacheFreshness::NoAge);
    auto noStoredTime = entry(60, 3600);
    noStoredTime.storedTime = NAN;
    expect("no stored time", noStoredTime, DiskCacheFreshness::NoAge);

    auto reload = entry(60, 31536000);
    reload.immutable = true;
    reload.reload = true;
    expect("reload, immutable or not", reload, DiskCacheFreshness::Reload);
    auto requestNoCache = entry(60, 3600);
    requestNoCache.requestNoCache = true;
    expect("request's own no-cache", requestNoCache, DiskCacheFreshness::Reload);

    // A 301 from A to B, and B answers 200 with a validator and a max-age. The next load of A asks
    // the server, which redirects again; the answer was B's.
    std::string a = "https://example.com/a";
    std::string b = "https://www.example.com/b";
    check(!servedWithNoRequest({ { a, b, 200 } }, a), "a 301 then a 200 isn't served for the first URL");
    check(!servedWithNoRequest({ { "http://example.com/a", "https://example.com/a", 200 } }, "http://example.com/a"),
        "an http to https redirect isn't served as http");
    check(!servedWithNoRequest({ { a, a, 200 }, { a, b, 200 } }, a), "an entry whose URL now redirects goes");
    check(servedWithNoRequest({ { a, a, 200 } }, a), "an answer for its own URL is served");
    check(servedWithNoRequest({ { a + "#top", a, 200 } }, a), "the fragment doesn't count");
    check(servedWithNoRequest({ { a, a + "#x", 200 } }, a + "#y"), "nor on the answer");
    check(!WebCore::diskCacheAnswerIsFor(a, a + "?q"), "a query does");

    // A CDN answer stored with Age 3500 of a 3600 s lifetime, then 3000 s later a 304 with a Date and
    // no Age. Its age starts over, so it's fresh for most of an hour again.
    double revalidatedAt = stored + 3000;
    Headers cdn = { { "Date", std::to_string(stored) }, { "Age", "3500" }, { "Cache-Control", "max-age=3600" },
        { "Content-Length", "10" }, { "ETag", "\"1\"" } };
    Headers dated = { { "Date", std::to_string(revalidatedAt) }, { "Cache-Control", "max-age=3600" }, { "Content-Length", "0" } };
    auto merged = revalidate(cdn, dated);
    check(!find(merged, "age"), "a 304 with no Age leaves none");
    check(find(merged, "content-length") && *find(merged, "content-length") == "10", "the body's Content-Length stays");
    check(find(merged, "etag") && *find(merged, "etag") == "\"1\"", "headers the 304 doesn't have stay");
    expect("a 304 with no Age, 60 s on", fromHeaders(merged, revalidatedAt, revalidatedAt + 60), DiskCacheFreshness::Fresh, 60, 3600);
    expect("a 304 with no Age, 200 s on", fromHeaders(merged, revalidatedAt, revalidatedAt + 200), DiskCacheFreshness::Fresh, 200, 3600);

    Headers aged = dated;
    aged.push_back({ "age", "100" });
    merged = revalidate(cdn, aged);
    expect("a 304's own Age counts", fromHeaders(merged, revalidatedAt, revalidatedAt + 60), DiskCacheFreshness::Fresh, 160, 3600);

    // A 304 with no Date: the old Date would make the entry 3000 s old before its first use.
    merged = revalidate({ { "Date", std::to_string(stored) }, { "Cache-Control", "max-age=3600" } }, { { "ETag", "\"1\"" } });
    check(!find(merged, "date"), "a 304 with no Date leaves none");
    expect("a 304 with no Date, 60 s on", fromHeaders(merged, revalidatedAt, revalidatedAt + 60), DiskCacheFreshness::Fresh, 60, 3600);

    if (failures) {
        printf("%u failed\n", failures);
        return 1;
    }
    printf("all passed\n");
    return 0;
}
