// What the engine does for a server that leaves out its intermediate certificate, and for http
// images and scripts on an https page. The hosts are badssl.com's and httpbin.org's, so it needs
// the network.

#include "browsertest.h"
#include "driver.h"

#include <cstdio>
#include <string>

namespace browsertest {

namespace {

std::string readPage(const char* path)
{
    std::string text;
    if (FILE* file = fopen(path, "rb")) {
        char buffer[1024];
        size_t length;
        while ((length = fread(buffer, 1, sizeof(buffer), file)))
            text.append(buffer, length);
        fclose(file);
    }
    return text;
}

void edges()
{
    beginTest("tls");
    TestView test;
    test.view.loadHTML(readPage("/vol/content/tests/tls.html"), "https://example.com/tls.html");
    std::string rest;
    expect(test.driver.logged(0, "incomplete ", rest, 30) && rest == "loaded", "a missing intermediate is fetched", rest);
    expect(test.driver.logged(0, "mixed-image ", rest, 30) && rest == "loaded", "an http image is fetched over https", rest);
    expect(test.driver.logged(0, "mixed-script ", rest, 30) && rest == "blocked", "an http script stays blocked", rest);
}

CheckSet network(1450, edges);

} // namespace

} // namespace browsertest
