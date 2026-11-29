// Mac test for the JS cases comparison and its report lines.

#include "jscases-compare.h"
#include <cstdio>

static int failures;

#define CHECK(cond) do { if (!(cond)) { fprintf(stderr, "line %d: %s\n", __LINE__, #cond); failures++; } } while (0)

static void checkLine(const std::vector<std::string>& lines, size_t i, const char* want)
{
    if (i >= lines.size() || lines[i] != want) {
        fprintf(stderr, "line %zu:\n  got  %s\n  want %s\n", i, i < lines.size() ? lines[i].c_str() : "(none)", want);
        failures++;
    }
}

int main()
{
    const char* reference =
        "a-semantics/neg-zero.js [-0,0,true]\n"
        "b-jit/shapes.js \"x,y\"\r\n"
        "c-page/sha.js #612:0a1b2c3d\n";

    // The same text passes, and # lines are skipped.
    auto same = JSCasesCompare::compare(reference, std::string("# ms 1.0 x\n") + reference, "interp");
    CHECK(same.ok());
    CHECK(same.tally.scripts == 3 && same.tally.passed == 3 && same.tally.mismatched == 0);
    checkLine(same.lines, 0, "PASS a-semantics/neg-zero.js");
    checkLine(same.lines, 1, "PASS b-jit/shapes.js");
    checkLine(same.lines, 3, "js cases interp: 3 scripts, 3 PASS, 0 MISMATCH");

    // A wrong value, a value that changed in the hot loop, and a script the run never got to.
    const char* run =
        "a-semantics/neg-zero.js [0,0,true]\n"
        "b-jit/shapes.js \"x,y\" !hot 37 \"x,undefined\"\n";
    auto bad = JSCasesCompare::compare(reference, run, "jit");
    CHECK(!bad.ok());
    CHECK(bad.tally.scripts == 3 && bad.tally.passed == 0 && bad.tally.mismatched == 3);
    checkLine(bad.lines, 0, "MISMATCH a-semantics/neg-zero.js jit: expected [-0,0,true] got [0,0,true]");
    checkLine(bad.lines, 1, "MISMATCH b-jit/shapes.js jit: hot call 37 gave \"x,undefined\", the first gave the reference's \"x,y\"");
    checkLine(bad.lines, 2, "MISMATCH c-page/sha.js jit: not in the run");
    checkLine(bad.lines, 3, "js cases jit: 3 scripts, 0 PASS, 3 MISMATCH");

    // One record at a time, the way the console logs them, plus a script the reference doesn't have.
    auto parsed = JSCasesCompare::parse(reference);
    CHECK(parsed.names.size() == 3 && parsed.values["b-jit/shapes.js"] == "\"x,y\"");
    JSCasesCompare::Tally tally;
    tally.tier = "jit-debug";
    CHECK(JSCasesCompare::check(parsed, "c-page/sha.js #612:0a1b2c3d", tally) == "PASS c-page/sha.js");
    CHECK(JSCasesCompare::check(parsed, "c-page/new.js 1", tally) == "MISMATCH c-page/new.js jit-debug: not in the reference");
    CHECK(JSCasesCompare::check(parsed, "a-semantics/neg-zero.js threw TypeError", tally) == "MISMATCH a-semantics/neg-zero.js jit-debug: expected [-0,0,true] got threw TypeError");
    auto tail = JSCasesCompare::finish(parsed, tally);
    CHECK(tail.size() == 2);
    checkLine(tail, 0, "MISMATCH b-jit/shapes.js jit-debug: not in the run");
    checkLine(tail, 1, "js cases jit-debug: 4 scripts, 1 PASS, 3 MISMATCH");

    // Long values get clipped in the report.
    std::string longValue(100, 'x');
    auto clipped = JSCasesCompare::compare("s.js " + longValue + "\n", "s.js y\n", "interp");
    checkLine(clipped.lines, 0, ("MISMATCH s.js interp: expected " + std::string(80, 'x') + "... got y").c_str());

    // An empty run fails every script, and an empty reference with an empty run isn't a pass.
    CHECK(!JSCasesCompare::compare(reference, "", "interp").ok());
    CHECK(!JSCasesCompare::compare("", "", "interp").ok());

    // Unset is on, as the engine reads it, in a build that has the tier.
    CHECK(JSCasesCompare::tierName(nullptr) == "dfg");
    CHECK(JSCasesCompare::tierName(nullptr, nullptr, true, false) == "jit");
    CHECK(JSCasesCompare::tierName(nullptr, nullptr, false, false) == "interp");
    CHECK(JSCasesCompare::tierName("0") == "interp");
    CHECK(JSCasesCompare::tierName("0", "1") == "interp");
    CHECK(JSCasesCompare::tierName("1", "0") == "jit");
    CHECK(JSCasesCompare::tierName("1", "1") == "dfg");
    CHECK(JSCasesCompare::tierName("1", "1", true, false) == "jit");
    CHECK(JSCasesCompare::tierName("debug", "0") == "jit-debug");
    CHECK(JSCasesCompare::tierName("debug", "debug") == "dfg-debug");
    CHECK(JSCasesCompare::tierName("1", "debug") == "dfg-debug");
    CHECK(JSCasesCompare::tierName("debug", "1") == "dfg");
    CHECK(JSCasesCompare::tierName("2") == "interp");
    CHECK(JSCasesCompare::tierName("1", "2") == "jit");
    CHECK(JSCasesCompare::tierName(nullptr, "0") == "jit");

    // A run whose scripts all pass still fails when it can't have been on its tier.
    auto tierReference = JSCasesCompare::parse("a.js 1\nb.js [1,2]\n");
    auto tierRun = [&](const char* tier, bool couldCompile, unsigned dfgCompiles, bool allScripts) {
        JSCasesCompare::Tally tierTally;
        tierTally.tier = tier;
        JSCasesCompare::check(tierReference, "a.js 1", tierTally);
        JSCasesCompare::check(tierReference, "b.js [1,2]", tierTally);
        JSCasesCompare::checkTier(tierTally, couldCompile, dfgCompiles, allScripts);
        return std::make_pair(tierTally.ok(), JSCasesCompare::finish(tierReference, tierTally));
    };
    auto dfgRan = tierRun("dfg", true, 3, true);
    CHECK(dfgRan.first);
    checkLine(dfgRan.second, 0, "js cases dfg: 2 scripts, 2 PASS, 0 MISMATCH");
    auto noDFG = tierRun("dfg", true, 0, true);
    CHECK(!noDFG.first);
    checkLine(noDFG.second, 0, "MISMATCH tier dfg: no DFG compile gave code");
    auto denied = tierRun("dfg-debug", false, 3, true);
    CHECK(!denied.first);
    checkLine(denied.second, 0, "MISMATCH tier dfg-debug: the JIT couldn't compile on this thread");
    auto jitDenied = tierRun("jit", false, 0, true);
    CHECK(!jitDenied.first);
    checkLine(jitDenied.second, 0, "MISMATCH tier jit: the JIT couldn't compile on this thread");
    CHECK(tierRun("jit", true, 0, true).first);
    CHECK(tierRun("dfg", true, 0, false).first);
    CHECK(tierRun("interp", false, 0, true).first);

    CHECK(JSCasesCompare::selected("float32,radix", "a-semantics/g-typed-float32-dataview.js"));
    CHECK(JSCasesCompare::selected("float32,radix", "a-semantics/g-number-to-string-radix.js"));
    CHECK(!JSCasesCompare::selected("float32,radix", "b-jit/recursion-fib.js"));
    CHECK(!JSCasesCompare::selected(",", "b-jit/recursion-fib.js"));
    CHECK(!JSCasesCompare::selected("", "b-jit/recursion-fib.js"));

    // Items split at the outer array's commas only.
    auto parts = JSCasesCompare::items("[1,\"a,\\\"b\",[2,3],{x:4,y:[5]},-0]");
    CHECK(parts.size() == 5);
    CHECK(parts.size() == 5 && parts[1] == "\"a,\\\"b\"" && parts[2] == "[2,3]" && parts[3] == "{x:4,y:[5]}" && parts[4] == "-0");
    CHECK(JSCasesCompare::items("[]").empty());
    CHECK(JSCasesCompare::items("12").size() == 1);

    std::string want = "[1,2,3]";
    auto matching = JSCasesCompare::caseLines("s.js", "[1,2,3]", &want);
    checkLine(matching, 0, "case s.js: 7 chars, 3 items, same as expected");
    checkLine(matching, 3, "  = 2 3");
    auto differ = JSCasesCompare::caseLines("s.js", "[1,0]", &want);
    checkLine(differ, 0, "case s.js: 5 chars, 2 items, expected 3 items, 2 differ");
    checkLine(differ, 1, "  = 0 1");
    checkLine(differ, 2, "  - 1 2");
    checkLine(differ, 3, "  + 1 0");
    checkLine(differ, 4, "  - 2 3");
    CHECK(differ.size() == 5);
    auto bare = JSCasesCompare::caseLines("s.js", "[1,0]", nullptr);
    checkLine(bare, 0, "case s.js: 5 chars, 2 items, no expected text in this build");
    checkLine(bare, 2, "  + 1 0");
    auto big = JSCasesCompare::caseLines("s.js", "[" + std::string(70000, '7') + "]", nullptr);
    checkLine(big, 0, "case s.js: 70002 chars, 1 items, cut at 64 KiB, no expected text in this build");
    CHECK(big.size() == 2 && big[1].size() == 6 + JSCasesCompare::kCaseValueLimit);

    if (failures) {
        fprintf(stderr, "%d failed\n", failures);
        return 1;
    }
    printf("jscases-compare-test ok\n");
    return 0;
}
