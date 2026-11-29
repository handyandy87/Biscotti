// The env switch values, the address cuts and the load line's repeat check from EngineSupport.h.

#include "EngineSupport.h"

#include <cstdio>
#include <cstdlib>
#include <string>

namespace {

int failures = 0;

void expect(bool ok, const char* what)
{
    if (!ok) {
        fprintf(stderr, "engine-support-test: FAIL %s\n", what);
        ++failures;
    }
}

void expectText(const std::string& got, const char* want, const char* what)
{
    if (got != want) {
        fprintf(stderr, "engine-support-test: FAIL %s: got \"%s\", want \"%s\"\n", what, got.c_str(), want);
        ++failures;
    }
}

void flags()
{
    using Present::flagValue;
    for (const char* off : { "off", "0", "false", "no", "OFF", "False", "No" }) {
        expect(!flagValue(off, true), off);
        expect(!flagValue(off, false), off);
    }
    for (const char* on : { "on", "1", "true", "yes", "ON", "True", "YES" }) {
        expect(flagValue(on, true), on);
        expect(flagValue(on, false), on);
    }
    expect(flagValue(nullptr, true), "unset keeps a true default");
    expect(!flagValue(nullptr, false), "unset keeps a false default");
    expect(flagValue("", true), "empty keeps a true default");
    expect(!flagValue("", false), "empty keeps a false default");
    expect(flagValue("maybe", true), "an unknown word keeps a true default");
    expect(!flagValue("maybe", false), "an unknown word keeps a false default");
    expect(!flagValue("2", false), "2 is not a switch word");

    setenv("ENGINE_SUPPORT_TEST_FLAG", "0", 1);
    expect(!Present::flag("ENGINE_SUPPORT_TEST_FLAG", true), "flag reads the environment: 0");
    setenv("ENGINE_SUPPORT_TEST_FLAG", "off", 1);
    expect(!Present::flag("ENGINE_SUPPORT_TEST_FLAG", true), "flag reads the environment: off");
    setenv("ENGINE_SUPPORT_TEST_FLAG", "yes", 1);
    expect(Present::flag("ENGINE_SUPPORT_TEST_FLAG", false), "flag reads the environment: yes");
    unsetenv("ENGINE_SUPPORT_TEST_FLAG");
    expect(Present::flag("ENGINE_SUPPORT_TEST_FLAG", true), "flag unset: default true");
    expect(!Present::flag("ENGINE_SUPPORT_TEST_FLAG", false), "flag unset: default false");
}

void addresses()
{
    using Present::forLog;
    expectText(forLog("http://host:8096/web/index.html"), "http://host:8096/web/index.html", "plain address");
    expectText(forLog("http://host:8096/Items?api_key=SECRET&x=1"), "http://host:8096/Items?...", "query cut");
    expectText(forLog("http://host:8096/web/index.html#!/home.html?topParentId=1"), "http://host:8096/web/index.html#...", "hash cut");
    expectText(forLog("http://user:pass@host/path"), "http://host/path", "user name and password dropped");
    expectText(forLog("http://user:pass@host/path?token=1"), "http://host/path?...", "credentials and query");
    expectText(forLog("data:text/html,<b>hi</b>"), "a data: URL of 24 bytes", "data URL is its size");
    expectText(forLog("http://host/a@b"), "http://host/a@b", "an @ after the host stays");
    expectText(forLog(""), "", "empty");

    using Present::cutAddresses;
    expectText(cutAddresses("no address here"), "no address here", "text without an address");
    expectText(cutAddresses("failed https://host/x?key=SECRET again"), "failed https://host/x?... again", "address inside text");
    expectText(cutAddresses("a http://u:p@h/q#frag, b"), "a http://h/q#... b", "credentials and hash inside text");
    expectText(cutAddresses("one http://a/?k=1 two https://b/?k=2"), "one http://a/?... two https://b/?...", "two addresses");
    expectText(cutAddresses("(http://h/?k=1)"), "(http://h/?...)", "address in brackets");
    expectText(cutAddresses("\"http://h/?k=1\""), "\"http://h/?...\"", "address in quotes");
    expectText(cutAddresses("ends http://h/?k=1"), "ends http://h/?...", "address at the end");
    expectText(cutAddresses("x-scheme+1.0://h/p?k=1"), "x-scheme+1.0://h/p?...", "scheme with + - and .");
    expectText(cutAddresses("a://"), "a://", "a bare scheme");
    expectText(cutAddresses(""), "", "empty text");
}

void loadLine()
{
    using Present::loadAddress;
    expectText(loadAddress("http://h:8096/web/index.html"), "http://h:8096/web/index.html", "no hash");
    expectText(loadAddress("http://h:8096/web/index.html#!/home.html?topParentId=1"), "http://h:8096/web/index.html#!/home.html?...", "Jellyfin route");
    expectText(loadAddress("http://h:8096/web/index.html#!/login.html"), "http://h:8096/web/index.html#!/login.html", "route without a query");
    expectText(loadAddress("https://h/#/browse/top"), "https://h/#/browse/top", "slash route");
    expectText(loadAddress("https://h/cb#access_token=SECRET&state=1"), "https://h/cb#...", "a token in the hash stays out");
    expectText(loadAddress("https://h/p?code=SECRET#/done"), "https://h/p?...#/done", "query before the route");
    expectText(loadAddress("http://u:p@h/p#/x"), "http://h/p#/x", "credentials dropped before a route");
    expectText(loadAddress("data:text/html,<a href=\"#/x\">"), "a data: URL of 29 bytes", "data URL with a hash");

    Present::LoadLog log;
    expectText(log.at("http://h/web/index.html#!/home.html?a=1"), "http://h/web/index.html#!/home.html?...", "first line");
    expectText(log.at("http://h/web/index.html#!/home.html?a=1"), "", "same address again is dropped");
    expectText(log.at("http://h/web/index.html#!/home.html?a=2"), "", "same text from another query is dropped");
    expectText(log.at("http://h/web/index.html#!/details.html?id=1"), "http://h/web/index.html#!/details.html?...", "another route is a new line");
    expectText(log.at("http://h/web/index.html#!/home.html?a=1"), "http://h/web/index.html#!/home.html?...", "going back is a new line");
    expectText(log.at("http://h/web/index.html#!/home.html?a=1"), "", "and its repeat is dropped");
    log.forget();
    expectText(log.at("http://h/web/index.html#!/home.html?a=1"), "http://h/web/index.html#!/home.html?...", "after forget the same address logs");
}

} // namespace

int main()
{
    flags();
    addresses();
    loadLine();
    if (failures)
        return 1;
    printf("engine-support-test: ok\n");
    return 0;
}
