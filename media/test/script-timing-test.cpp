// Mac checks for ScriptTimer, the bookkeeping behind WEBKIT_SCRIPT_TIMING's lines.
//   script-timing-test

#include "ScriptTiming.h"

#include <cstdio>
#include <string>

namespace {

int failures = 0;

void check(bool ok, const char* what)
{
    printf("%s %s\n", ok ? "  ok  " : "  FAIL", what);
    if (!ok)
        ++failures;
}

bool has(const std::string& text, const char* piece)
{
    return text.find(piece) != std::string::npos;
}

}

int main()
{
    Biscotti::ScriptTimer timer;

    timer.begin("external", "https://example.com/app.js", 2048, 1000);
    timer.parsed(1012.5);
    std::string line = timer.end(1040);
    check(line == "script: external 2048 B, parsed at 12.5 ms, done at 40.0 ms, https://example.com/app.js\n", "external line");

    timer.begin("inline", "https://example.com/", 90, 1100);
    line = timer.end(1101);
    check(has(line, "no parse") && has(line, "done at 1.0 ms"), "a script that never parses says so");

    timer.begin("inline", "outer", 10, 2000);
    timer.begin("inline", "inner", 5, 2001);
    timer.parsed(2002);
    check(timer.depth() == 2, "two open");
    line = timer.end(2003);
    check(has(line, "inner") && has(line, "parsed at 1.0 ms") && has(line, "done at 2.0 ms"), "inner closes first");
    timer.parsed(2004);
    line = timer.end(2010);
    check(has(line, "outer") && has(line, "parsed at 4.0 ms") && has(line, "done at 10.0 ms"), "outer keeps its own parse");
    check(timer.depth() == 0 && timer.end(2011).empty(), "end with nothing open gives nothing");

    check(timer.takeTotal(5000).empty(), "no total before 10 s");
    timer.begin("external", "late", 100, 11000);
    timer.parsed(11005);
    timer.end(11020);
    std::string total = timer.takeTotal(11020);
    check(total == "scripts: 5 in 10 s, 2253 B, parse 22 ms, whole 73 ms\n", "total adds every script in the window");
    check(timer.takeTotal(11021).empty(), "window restarts after a total");
    timer.begin("inline", "x", 1, 21030);
    timer.end(21031);
    total = timer.takeTotal(21031);
    check(has(total, "scripts: 1 in 10 s, 1 B"), "second window counts only its own");

    printf("%s\n", failures ? "FAILED" : "all passed");
    return failures ? 1 : 0;
}
