/*
 * SessionHostsWiiU.h on the Mac: which names a host covers, which names clearHost takes, and how
 * WEBKIT_COOKIE_NO_STORE_HOSTS reads.
 */

#include "../../../port/Source/WebCore/platform/wiiu/SessionHostsWiiU.h"

#include <cstdio>

using namespace WebCore::SessionHostsWiiU;

static int failures;

#define CHECK(condition, ...)                                    \
    do {                                                         \
        if (!(condition)) {                                      \
            fprintf(stderr, "FAIL %s:%d: ", __FILE__, __LINE__); \
            fprintf(stderr, __VA_ARGS__);                        \
            fputc('\n', stderr);                                 \
            ++failures;                                          \
        }                                                        \
    } while (0)

int main()
{
    CHECK(covers("reddit.com", "reddit.com"), "itself");
    CHECK(covers("reddit.com", ".reddit.com"), "a domain cookie's leading dot");
    CHECK(covers("reddit.com", "www.reddit.com") && covers("reddit.com", "old.reddit.com") && covers("reddit.com", ".www.reddit.com"), "subdomains");
    CHECK(covers("reddit.com", "WWW.Reddit.COM"), "any case");
    CHECK(!covers("reddit.com", "notreddit.com") && !covers("reddit.com", "reddit.com.evil.example"), "not a name that only ends the same");
    CHECK(!covers("reddit.com", "redd.it") && !covers("reddit.com", "com") && !covers("www.reddit.com", "reddit.com"), "not a parent or another site");
    CHECK(!covers("reddit.com", "") && !covers("", "reddit.com") && !covers("reddit.com", "."), "empty names");

    CHECK(validHost("reddit.com") && validHost("www.reddit.com") && validHost("x-y.example.org"), "names");
    CHECK(!validHost("") && !validHost("com") && !validHost(".reddit.com") && !validHost("reddit.com."), "one label, edge dots");
    CHECK(!validHost("reddit..com") && !validHost("-a.com") && !validHost("a-.com"), "empty label, edge hyphens");
    CHECK(!validHost("reddit.com/login") && !validHost("reddit.com:443") && !validHost("https://reddit.com") && !validHost("a b.com"), "paths, ports, schemes");
    CHECK(!validHost("192.168.1.251") && !validHost("[::1]"), "addresses");
    CHECK(!validHost(std::string(254, 'a')) && !validHost(std::string(64, 'a') + ".com"), "too long");

    auto unset = noStoreHosts(nullptr);
    CHECK(unset.size() == 1 && unset[0] == "reddit.com", "unset is reddit.com");
    CHECK(noStoreHosts("off").empty() && noStoreHosts("0").empty() && noStoreHosts("").empty(), "off, 0 and empty are none");
    auto two = noStoreHosts("reddit.com, example.org,bad/host,,x");
    CHECK(two.size() == 2 && two[0] == "reddit.com" && two[1] == "example.org", "a list, bad names left out, got %zu", two.size());
    CHECK(listed(unset, "www.reddit.com") && listed(unset, "reddit.com") && !listed(unset, "i.redd.it") && !listed({ }, "reddit.com"),
        "listed covers subdomains");

    // clearHost against a fake store: what goes, what stays, the counts.
    struct FakeStore {
        std::vector<std::string> cookies { ".reddit.com", ".reddit.com", "www.reddit.com", "old.reddit.com", "redd.it", ".notreddit.com", "example.org" };
        std::vector<std::string> storage { "www.reddit.com", "example.org", "reddit.com" };
        std::vector<std::string> memory { "www.reddit.com", "i.redd.it" };
        std::vector<std::string> deletedDomains;
        std::vector<size_t> deletedStorage;
        std::vector<size_t> deletedMemory;
        std::string cacheHost;
        std::vector<std::string> cookieDomains() { return cookies; }
        void deleteCookieDomains(const std::vector<std::string>& domains) { deletedDomains = domains; }
        std::vector<std::string> storageHosts() { return storage; }
        void deleteStorage(size_t index) { deletedStorage.push_back(index); }
        std::vector<std::string> memoryHosts() { return memory; }
        void deleteMemory(const std::vector<size_t>& indices) { deletedMemory = indices; }
        int deleteCache(std::string_view host)
        {
            cacheHost = std::string(host);
            return 7;
        }
    };
    FakeStore store;
    auto cleared = clearHost(store, "reddit.com");
    CHECK(cleared.cookies == 4, "4 reddit.com cookies, got %d", cleared.cookies);
    CHECK(store.deletedDomains.size() == 4 && store.deletedDomains[0] == "reddit.com" && store.deletedDomains[1] == ".reddit.com"
            && store.deletedDomains[2] == "www.reddit.com" && store.deletedDomains[3] == "old.reddit.com",
        "the host, then each domain once, redd.it and notreddit.com left");
    CHECK(cleared.storageOrigins == 2 && store.deletedStorage.size() == 2 && store.deletedStorage[0] == 0 && store.deletedStorage[1] == 2,
        "storage of www.reddit.com and reddit.com");
    CHECK(cleared.memoryOrigins == 1 && store.deletedMemory.size() == 1 && store.deletedMemory[0] == 0, "memory cache of www.reddit.com only");
    CHECK(cleared.cacheEntries == 7 && store.cacheHost == "reddit.com", "the disk cache asked for the host");

    FakeStore refused;
    cleared = clearHost(refused, "reddit.com/login");
    CHECK(cleared.cookies == -1 && refused.deletedDomains.empty() && refused.deletedStorage.empty() && refused.cacheHost.empty(),
        "a host that isn't a name takes nothing");
    FakeStore none;
    cleared = clearHost(none, "example.net");
    CHECK(cleared.cookies == 0 && none.deletedDomains == std::vector<std::string>({ "example.net" }) && cleared.storageOrigins == 0,
        "a host with nothing takes nothing, and only its own name goes to the jar");

    if (failures) {
        fprintf(stderr, "%d failed\n", failures);
        return 1;
    }
    printf("sessionhosts-test: all passed\n");
    return 0;
}
