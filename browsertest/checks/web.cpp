// What pages from the web need of fonts and HTTPS: a font served only as WOFF2, a response
// compressed with brotli, and Mozilla's roots as the bundle the app ships.

#include "browsertest.h"
#include "driver.h"

#include <cstdio>
#include <cstring>
#include <unistd.h>

namespace browsertest {

namespace {

void woff2()
{
    beginTest("woff2");
    TestView test;
    test.driver.load(testURL("web-woff2.html"));
    std::string rest;
    expect(test.driver.logged(0, "woff2 ", rest, 10) && rest == "1 240", "a WOFF2-only font loads and lays out", rest);
    snapshot(test.view, "font");
}

void roots()
{
    beginTest("roots");
    char head[64] = { };
    if (FILE* file = fopen("/vol/content/ca-bundle.crt", "rb")) {
        fread(head, 1, sizeof(head) - 1, file);
        fclose(file);
    }
    expect(strstr(head, "Bundle of CA Root Certificates"), "the app ships Mozilla's bundle", head);
    // A build with EXTRA_ROOTS has curl check against the engine's copy with them in it.
    if (access("/vol/content/extra-roots.crt", R_OK))
        expect(Biscotti::trustRootsFile() == "/vol/content/ca-bundle.crt", "curl checks against the bundle alone", Biscotti::trustRootsFile());
}

void brotli()
{
    beginTest("brotli");
    TestView test;
    test.driver.load("https://httpbin.org/brotli", 30);
    auto text = test.driver.text();
    expect(text.find("\"brotli\": true") != std::string::npos, "a brotli answer comes out as text", text.substr(0, 80));
}

// ISRG Root X1 is in Mozilla's bundle and not in the console's own roots.
void isrgRoot()
{
    beginTest("isrg");
    TestView test;
    test.driver.load("https://letsencrypt.org/", 30);
    expect(!test.driver.failures, "a site under ISRG's root loads", test.driver.failure);
}

CheckSet local(400, [] {
    woff2();
    roots();
});
CheckSet network(1100, [] {
    brotli();
    isrgRoot();
});

} // namespace

} // namespace browsertest
