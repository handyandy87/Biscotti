// Whether a curl disk cache entry can serve with no request at all, by RFC 9111's freshness rules.
// Plain C++, so the Mac test checks the arithmetic and the decisions.

#pragma once

#include <algorithm>
#include <cmath>
#include <string_view>

namespace WebCore {

// The longest an entry stays fresh, whatever its headers say, so a wrong max-age or Expires can't
// keep a file from ever being checked again.
constexpr double diskCacheMaxFreshness = 30 * 24 * 60 * 60;

struct DiskCacheFreshnessInput {
    // Seconds since 1970 on the engine's clock: when the entry's answer came in, or last got a 304,
    // and now. storedTime is NaN for an entry with no stored time.
    double storedTime { NAN };
    double now { NAN };

    // From the entry's headers, in seconds, NaN when missing or unreadable. date and expires are
    // seconds since 1970 on the server's clock.
    double maxAge { NAN };
    double date { NAN };
    double expires { NAN };
    double age { NAN };
    bool noCache { false };
    bool noStore { false };
    bool mustRevalidate { false };
    bool immutable { false };
    // Vary names something besides Accept-Encoding, so the entry may not be this request's answer.
    bool varies { false };

    // From the request: a reload, or its own Cache-Control or Pragma no-cache or max-age=0.
    bool reload { false };
    bool requestNoCache { false };
};

enum class DiskCacheFreshness {
    Fresh,
    // Past its lifetime.
    Stale,
    // No max-age and no Expires, or an Expires at or before the Date.
    NoLifetime,
    // no-cache, no-store or must-revalidate on the entry, or a Vary it can't answer.
    MustAsk,
    // The request asked for the server's answer.
    Reload,
    // No stored time, or the clock is behind it, so the age can't be told.
    NoAge,
};

struct DiskCacheFreshnessResult {
    DiskCacheFreshness freshness { DiskCacheFreshness::NoAge };
    // Whole seconds, 0 when not worked out.
    double age { 0 };
    double lifetime { 0 };
};

// Whether an answer becomes an entry: anything but no-store, as long as it has an ETag or a
// Last-Modified to revalidate with once it's stale.
inline bool diskCacheKeeps(bool noStore, bool hasValidator)
{
    return !noStore && hasValidator;
}

// Whether an answer is the first request's own, so it can be kept under that request's URL: the
// same URL, fragment aside. After a redirect it's another URL's answer.
inline bool diskCacheAnswerIsFor(std::string_view requestUrl, std::string_view responseUrl)
{
    auto withoutFragment = [](std::string_view url) {
        return url.substr(0, url.find('#'));
    };
    return withoutFragment(requestUrl) == withoutFragment(responseUrl);
}

inline bool diskCacheHeaderNameIs(std::string_view name, std::string_view lowercase)
{
    if (name.size() != lowercase.size())
        return false;
    for (size_t i = 0; i < name.size(); ++i) {
        char c = name[i];
        if (c >= 'A' && c <= 'Z')
            c = char(c - 'A' + 'a');
        if (c != lowercase[i])
            return false;
    }
    return true;
}

// Whether a request keeps its answer off the card: it asks for no cache at all, like fetch's
// cache: 'no-store', or its own Cache-Control has no-store.
inline bool diskCacheRequestForbidsStore(bool usesNoCache, std::string_view cacheControl)
{
    if (usesNoCache)
        return true;
    while (!cacheControl.empty()) {
        size_t comma = cacheControl.find(',');
        std::string_view directive = cacheControl.substr(0, comma);
        cacheControl = comma == std::string_view::npos ? std::string_view() : cacheControl.substr(comma + 1);
        while (!directive.empty() && (directive.front() == ' ' || directive.front() == '\t'))
            directive.remove_prefix(1);
        while (!directive.empty() && (directive.back() == ' ' || directive.back() == '\t'))
            directive.remove_suffix(1);
        if (diskCacheHeaderNameIs(directive, "no-store"))
            return true;
    }
    return false;
}

// What a 304 does to one of the entry's headers. The body's own headers stay the entry's. Age and
// Date come from the 304 or go, since the entry's age starts over with it. The rest come from the
// 304 when it has them.
enum class DiskCacheRevalidated { Keep, Take, Drop };

inline DiskCacheRevalidated diskCacheRevalidatedHeader(std::string_view name, bool inNotModified)
{
    for (std::string_view own : { "content-length", "content-encoding", "content-range", "transfer-encoding", "set-cookie" }) {
        if (diskCacheHeaderNameIs(name, own))
            return DiskCacheRevalidated::Keep;
    }
    if (inNotModified)
        return DiskCacheRevalidated::Take;
    if (diskCacheHeaderNameIs(name, "age") || diskCacheHeaderNameIs(name, "date"))
        return DiskCacheRevalidated::Drop;
    return DiskCacheRevalidated::Keep;
}

// What a 304 does when its entry's body won't come off the card, which drops the entry. Validators
// the disk cache added asked for its copy, so the load goes out again once without them, as a miss.
// The page's own validators mean the page has a copy, so the 304 goes on to it with no body. A body
// lost again after that one new load fails it, so nothing loops.
enum class DiskCacheLostBody { LoadAgain, PassOn, Fail };

inline DiskCacheLostBody diskCacheLostBody(bool cacheAddedValidators, bool loadedAgain)
{
    if (!cacheAddedValidators)
        return DiskCacheLostBody::PassOn;
    return loadedAgain ? DiskCacheLostBody::Fail : DiskCacheLostBody::LoadAgain;
}

inline const char* diskCacheLostBodyName(DiskCacheLostBody action)
{
    switch (action) {
    case DiskCacheLostBody::LoadAgain:
        return "loading it again without validators";
    case DiskCacheLostBody::PassOn:
        return "the page sent its own validators, so it gets the 304";
    case DiskCacheLostBody::Fail:
        return "it was already loaded again, so the load fails";
    }
    return "";
}

inline const char* diskCacheFreshnessName(DiskCacheFreshness freshness)
{
    switch (freshness) {
    case DiskCacheFreshness::Fresh:
        return "fresh";
    case DiskCacheFreshness::Stale:
        return "stale";
    case DiskCacheFreshness::NoLifetime:
        return "no lifetime";
    case DiskCacheFreshness::MustAsk:
        return "must ask";
    case DiskCacheFreshness::Reload:
        return "reload";
    case DiskCacheFreshness::NoAge:
        return "no age";
    }
    return "?";
}

// The entry's lifetime: max-age, or else Expires less Date, with the stored time standing in for a
// missing Date. Capped at diskCacheMaxFreshness, and NaN when the headers give none.
inline double diskCacheFreshnessLifetime(const DiskCacheFreshnessInput& input)
{
    double lifetime = NAN;
    if (std::isfinite(input.maxAge))
        lifetime = input.maxAge;
    else if (std::isfinite(input.expires))
        lifetime = input.expires - (std::isfinite(input.date) ? input.date : input.storedTime);
    if (!std::isfinite(lifetime) || lifetime <= 0)
        return NAN;
    return std::min(lifetime, diskCacheMaxFreshness);
}

// The entry's current age: the most of the Age header and how far the server's Date was behind the
// stored time, plus the time since it was stored. A console clock ahead of the server's only makes
// entries older.
inline double diskCacheCurrentAge(const DiskCacheFreshnessInput& input)
{
    double initialAge = 0;
    if (std::isfinite(input.date))
        initialAge = std::max(0.0, input.storedTime - input.date);
    if (std::isfinite(input.age) && input.age > initialAge)
        initialAge = input.age;
    return initialAge + (input.now - input.storedTime);
}

inline DiskCacheFreshnessResult diskCacheFreshness(const DiskCacheFreshnessInput& input)
{
    DiskCacheFreshnessResult result;
    if (input.reload || input.requestNoCache) {
        result.freshness = DiskCacheFreshness::Reload;
        return result;
    }
    if (input.noCache || input.noStore || input.mustRevalidate || input.varies) {
        result.freshness = DiskCacheFreshness::MustAsk;
        return result;
    }
    if (!std::isfinite(input.storedTime) || !std::isfinite(input.now) || input.now < input.storedTime) {
        result.freshness = DiskCacheFreshness::NoAge;
        return result;
    }
    double lifetime = diskCacheFreshnessLifetime(input);
    if (!std::isfinite(lifetime)) {
        result.freshness = DiskCacheFreshness::NoLifetime;
        return result;
    }
    double age = diskCacheCurrentAge(input);
    result.age = std::floor(age);
    result.lifetime = std::floor(lifetime);
    result.freshness = age < lifetime ? DiskCacheFreshness::Fresh : DiskCacheFreshness::Stale;
    return result;
}

}
