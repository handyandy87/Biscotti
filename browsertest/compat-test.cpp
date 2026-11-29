// Checks WEBKIT_COMPAT_SHIMS's parsing and that WebPage.cpp adds the script it picks:
//
//   compat-test <WebPage.cpp>
//   compat-test --script <value>    prints the script that value picks, for compat-shims-test.mjs
//
// Exits 1 on any failure.

#include "WebCompat.h"

#include <cstdio>
#include <cstring>
#include <fstream>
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

bool contains(const std::string& text, const std::string& part)
{
    return text.find(part) != std::string::npos;
}

} // namespace

int main(int argc, char** argv)
{
    if (argc == 3 && !strcmp(argv[1], "--script")) {
        fputs(WebCompat::script(argv[2]).c_str(), stdout);
        return 0;
    }

    expect(WebCompat::script(nullptr).empty(), "unset is none");
    expect(WebCompat::script("").empty(), "empty is none");
    expect(WebCompat::script("0").empty(), "0 is none");
    expect(WebCompat::script("off").empty(), "off is none");
    expect(WebCompat::names("1") == "notification,geolocation,speech,mediadevices", "1 is every shim");
    expect(WebCompat::names("all") == WebCompat::names("1"), "all is every shim");
    expect(WebCompat::names("speech,notification") == "notification,speech", "a list picks its names, in table order");
    expect(WebCompat::names("geo,notifications,") == "", "a name has to match whole");
    expect(WebCompat::names("bogus,geolocation") == "geolocation", "an unknown name is skipped");

    for (auto& shim : WebCompat::kShims) {
        auto alone = WebCompat::script(shim.name);
        expect(contains(alone, shim.script), std::string(shim.name) + " picks its own script");
        expect(alone.rfind("(function () {", 0) == 0, std::string(shim.name) + " is wrapped");
        // Every shim checks for the name before it defines anything.
        expect(contains(shim.script, "\nif (!"), std::string(shim.name) + " only fills a missing name");
        expect(!contains(shim.script, "=>") && !contains(shim.script, "?."), std::string(shim.name) + " keeps to ES2017");
    }
    for (unsigned i = 0; i < WebCompat::kShimCount; i++) {
        for (unsigned j = i + 1; j < WebCompat::kShimCount; j++)
            expect(strcmp(WebCompat::kShims[i].name, WebCompat::kShims[j].name), "names are distinct");
    }

    if (argc > 1) {
        std::ifstream file(argv[1]);
        std::stringstream buffer;
        buffer << file.rdbuf();
        auto page = buffer.str();
        expect(!page.empty(), "WebPage.cpp reads");
        expect(contains(page, "getenv(\"WEBKIT_COMPAT_SHIMS\")"), "WebPage.cpp reads WEBKIT_COMPAT_SHIMS");
        expect(contains(page, "WebCompat::script(compat)"), "WebPage.cpp builds the script from it");
        expect(contains(page, "addUserScript(WebCore::mainThreadNormalWorldSingleton()"), "WebPage.cpp adds it in the page's own world");
        expect(contains(page, "web: compat shims %s"), "WebPage.cpp logs the pick");
    }

    if (failures) {
        printf("%u failed\n", failures);
        return 1;
    }
    printf("compat-test: ok\n");
    return 0;
}
