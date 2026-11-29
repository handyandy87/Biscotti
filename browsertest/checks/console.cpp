// What a page's console calls reach the app as: every argument on one line, a first string's %s,
// %d, %i, %f, %o and %c filled in, objects and arrays as JSON, and errors, elements, functions,
// cycles and symbols the way a console shows them.

#include "browsertest.h"
#include "driver.h"

#include <algorithm>
#include <string>

namespace browsertest {

namespace {

void consoleText()
{
    beginTest("console");
    TestView test;
    test.driver.load(testURL("console.html"));
    std::string rest;
    if (!expect(test.driver.logged(0, "console ready", rest), "the page runs"))
        return;
    struct Line {
        const char* text;
        const char* name;
    };
    const Line lines[] = {
        { "plain 1 true null undefined", "every argument, a space between" },
        { "{\"a\":1,\"b\":[2,\"x\"]}", "an object as JSON" },
        { "array [1,\"two\",[3]]", "an array as JSON" },
        { "format text, 4, -3, 1.5 and {\"k\":true}", "%s, %d, %i, %f and %o filled in" },
        { "styled", "%c left out" },
        { "percent % sign", "%% as a percent sign" },
        { "missing one and %s", "a % with nothing left for it stays" },
        { "error TypeError: bad", "an error as its name and message" },
        { "element <div id=\"box\" class=\"card wide\">", "an element as its tag, id and class" },
        { "callable function named", "a function by name" },
        { "cyclic [object Object]", "an object JSON can't have as its toString" },
        { "symbol Symbol(s)", "a symbol" },
        { "warned {\"level\":\"warn\"}", "console.warn the same way" },
    };
    for (auto& line : lines) {
        bool found = std::find(test.driver.console.begin(), test.driver.console.end(), line.text) != test.driver.console.end();
        expect(found, line.name, line.text);
    }
}

CheckSet checks(800, consoleText);

} // namespace

} // namespace browsertest
