// Mac test for the regexp cases comparison and its report lines.

#include "regexp-compare.h"
#include <cstdio>

static int failures;

#define CHECK(cond) do { if (!(cond)) { fprintf(stderr, "line %d: %s\n", __LINE__, #cond); failures++; } } while (0)

static void checkLine(const RegExpCompare::Report& r, size_t i, const char* want)
{
    if (i >= r.lines.size() || r.lines[i] != want) {
        fprintf(stderr, "line %zu:\n  got  %s\n  want %s\n", i, i < r.lines.size() ? r.lines[i].c_str() : "(none)", want);
        failures++;
    }
}

int main()
{
    const char* reference =
        "P 0 u - a b\n0.0 0-1\n0.1 -\n"
        "P 1 s gi (\\\\d+)-(x)?\n1.0 2-5/2-4/u\n1.1 0-3/0-2/2-3;4-7/4-6/6-7\n1.2 X\n"
        "P 2 x - [\n2 E\n";

    // The same text passes.
    auto same = RegExpCompare::compare(reference, reference);
    CHECK(same.ok());
    CHECK(same.patterns == 3 && same.passed == 3 && same.mismatched == 0 && same.cases == 5 && same.casesDiffering == 0);
    checkLine(same, 0, "PASS 0 u /a b/");
    checkLine(same, 1, "PASS 1 s /(\\\\d+)-(x)?/gi");
    checkLine(same, 2, "PASS 2 x /[/");
    checkLine(same, 3, "regexp cases: 3 patterns, 3 PASS, 0 MISMATCH, 5 cases, 0 differ");

    // One offset off in a capture of the second pattern's second subject.
    const char* wrongOffset =
        "P 0 u - a b\n0.0 0-1\n0.1 -\n"
        "P 1 s gi (\\\\d+)-(x)?\n1.0 2-5/2-4/u\n1.1 0-3/0-2/2-3;4-7/4-7/6-7\n1.2 X\n"
        "P 2 x - [\n2 E\n";
    auto off = RegExpCompare::compare(reference, wrongOffset);
    CHECK(!off.ok());
    CHECK(off.passed == 2 && off.mismatched == 1 && off.casesDiffering == 1);
    checkLine(off, 1, "MISMATCH 1 s /(\\\\d+)-(x)?/gi subject 1 offset 9: expected 0-3/0-2/2-3;4-7/4-6/6-7 got 0-3/0-2/2-3;4-7/4-7/6-7");

    // A match where there was none, a pattern the run lost, and a compile result that changed.
    const char* shape =
        "P 0 u - a b\n0.0 0-1\n0.1 1-2\n"
        "P 2 x - [\n2.0 -\n";
    auto odd = RegExpCompare::compare(reference, shape);
    CHECK(odd.mismatched == 3 && odd.passed == 0);
    checkLine(odd, 0, "MISMATCH 0 u /a b/ subject 1 offset 0: expected - got 1-2");
    checkLine(odd, 1, "MISMATCH 1 s /(\\\\d+)-(x)?/gi not in the run");
    checkLine(odd, 2, "MISMATCH 2 x /[/ compile failed in the reference");

    // A subject the run didn't get to.
    auto shortRun = RegExpCompare::compare("P 0 u - a\n0.0 0-1\n0.1 0-1\n", "P 0 u - a\n0.0 0-1\n");
    checkLine(shortRun, 0, "MISMATCH 0 u /a/ subject 1 offset 0: expected 0-1 got (none)");
    CHECK(shortRun.casesDiffering == 1);

    // An empty run fails every pattern; an empty reference has nothing to fail.
    CHECK(!RegExpCompare::compare(reference, "").ok());
    CHECK(RegExpCompare::compare("", reference).ok());

    if (failures) {
        fprintf(stderr, "%d failed\n", failures);
        return 1;
    }
    printf("regexp-compare-test ok\n");
    return 0;
}
