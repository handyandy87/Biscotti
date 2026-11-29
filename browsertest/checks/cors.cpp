// Cross-origin requests from an https page: a simple one, one with a preflight, and one with a
// preflight from a worker, each to httpbin.org, which allows any origin.

#include "browsertest.h"
#include "driver.h"

#include <cstdio>
#include <cstdlib>
#include <string>

namespace browsertest {

namespace {

// Reads the test page, which the View gets as an https page: from a file: page, a request's Origin
// would be null.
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

void crossOrigin()
{
    beginTest("cors");
    // curl's own account of the requests goes to the system log, for where a preflight stops.
    setenv("WEBKIT_CURL_VERBOSE", "1", 1);
    TestView test;
    test.view.loadHTML(readPage("/vol/content/tests/cors.html"), "https://example.com/cors.html");
    std::string rest;
    expect(test.driver.logged(0, "simple ", rest, 30) && rest == "200", "a simple request", rest);
    expect(test.driver.logged(0, "preflighted ", rest, 30) && rest == "200", "one that needs a preflight", rest);
    expect(test.driver.logged(0, "worker ", rest, 30) && rest == "200", "and one from a worker", rest);
    unsetenv("WEBKIT_CURL_VERBOSE");
}

CheckSet network(1400, crossOrigin);

} // namespace

} // namespace browsertest
