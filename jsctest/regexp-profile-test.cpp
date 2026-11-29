// Mac test for the regexp profile's bookkeeping and log lines.

#include "RegExpProfileStats.h"
#include <cstdio>
#include <cstdlib>
#include <cstring>

using namespace RegExpStats;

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
    // 1000 ticks a second, so one tick is one millisecond.
    Table t(1000);

    CHECK(!t.due(0)); // the first call only starts the clock
    CHECK(!t.due(9999));
    CHECK(t.due(10000));
    CHECK(!t.due(19999));
    CHECK(t.due(20000));

    t.noteCompile(1, "^\\s+|\\s+$", 9, "g", Verdict::Accepted, 3);
    t.noteCompile(2, "(a|b)+c", 7, "", Verdict::QuantifiedGroup, 2);
    t.noteCompile(3, "\\p{L}", 5, "u", Verdict::Unicode, 1);
    t.noteCompile(0, "", 0, "", Verdict::Unknown, 4); // a pattern that didn't parse

    for (int i = 0; i < 4; ++i)
        t.noteExec(1, 5, i != 0);
    t.noteExec(2, 30, true);
    t.noteExec(2, 10, false);
    t.noteExec(3, 7, true);
    t.noteCache(true);
    t.noteCache(true);
    t.noteCache(false);

    auto first = t.lines(true);
    checkLine(first, 0, "regexp interval: compile n=4 ms=10.0 | exec n=7 ms=67.0 matched=71% | cache hit=2 miss=1");
    checkLine(first, 1, "regexp interval jit: accept exec=4 ms=20.0 | fallback ms=47.0 [unicode=1 backref=0 lookbehind=0 quantgroup=2] | unknown exec=0");
    checkLine(first, 2, "regexp top1: ms=40.0 n=2 jit=quantgroup /(a|b)+c/");
    checkLine(first, 3, "regexp top2: ms=20.0 n=4 jit=accept /^\\s+|\\s+$/g");
    checkLine(first, 4, "regexp top3: ms=7.0 n=1 jit=unicode /\\p{L}/u");
    CHECK(first.size() == 5);

    // The next interval starts from zero; the total keeps everything.
    t.noteExec(1, 2, true);
    auto second = t.lines(true);
    checkLine(second, 0, "regexp interval: compile n=0 ms=0.0 | exec n=1 ms=2.0 matched=100% | cache hit=0 miss=0");
    auto total = t.lines(false);
    checkLine(total, 0, "regexp total: compile n=4 ms=10.0 | exec n=8 ms=69.0 matched=75% | cache hit=2 miss=1");
    checkLine(total, 3, "regexp top2: ms=22.0 n=5 jit=accept /^\\s+|\\s+$/g");

    // An id seen again with other text is a reused address: the old entry stays in the ranking.
    Table r(1000);
    r.noteCompile(9, "abc", 3, "", Verdict::Accepted, 1);
    r.noteExec(9, 8, true);
    r.noteCompile(9, "xyz", 3, "i", Verdict::Accepted, 1);
    r.noteExec(9, 4, true);
    auto reused = r.lines(false);
    checkLine(reused, 2, "regexp top1: ms=8.0 n=1 jit=accept /abc/");
    checkLine(reused, 3, "regexp top2: ms=4.0 n=1 jit=accept /xyz/i");

    // Two regexp objects with one source and flags rank as one.
    Table m(1000);
    m.noteCompile(1, "same", 4, "g", Verdict::Accepted, 1);
    m.noteCompile(2, "same", 4, "g", Verdict::Accepted, 1);
    m.noteExec(1, 3, true);
    m.noteExec(2, 4, true);
    m.noteExec(3, 1, false); // never compiled under the profile
    auto merged = m.lines(false);
    checkLine(merged, 1, "regexp total jit: accept exec=2 ms=7.0 | fallback ms=0.0 [unicode=0 backref=0 lookbehind=0 quantgroup=0] | unknown exec=1");
    checkLine(merged, 2, "regexp top1: ms=7.0 n=2 jit=accept /same/g");

    // Only five patterns are listed, and a source is cut at 60 characters of printable ASCII.
    Table c(1000);
    std::string longSource(100, 'a');
    longSource[3] = '\n';
    longSource[4] = static_cast<char>(0xc3);
    for (unsigned i = 1; i <= 7; ++i) {
        longSource[10] = static_cast<char>('a' + i);
        c.noteCompile(i, longSource.c_str(), longSource.size(), "", Verdict::Accepted, 1);
        c.noteExec(i, i, true);
    }
    auto capped = c.lines(false);
    CHECK(capped.size() == 2 + 5);
    CHECK(capped[2].find("ms=7.0") != std::string::npos);
    std::string want = "/" + std::string(3, 'a') + "??" + std::string(5, 'a') + "h" + std::string(49, 'a') + "/";
    CHECK(want.size() == 2 + 60);
    CHECK(capped[2].find(want) != std::string::npos);
    CHECK(capped[2].find('\n') == std::string::npos);

    // With the regexp JIT asked for, a "ran" line splits the runs between the JIT and the
    // interpreter by reason, and a JIT pattern whose run went to the interpreter counts as stack.
    Table j(1000);
    j.noteCompile(1, "jit", 3, "", Verdict::Accepted, 1, Ran::Jit);
    j.noteCompile(2, "worker", 6, "", Verdict::Accepted, 1, Ran::Thread);
    j.noteCompile(3, "(a|b)+", 6, "", Verdict::QuantifiedGroup, 1, Ran::Pattern);
    j.noteExec(1, 4, true, true);
    j.noteExec(1, 4, true, true);
    j.noteExec(1, 6, false); // the JIT gave this run back
    j.noteExec(2, 3, true);
    j.noteExec(3, 9, true);
    auto ran = j.lines(false);
    checkLine(ran, 2, "regexp total ran: jit exec=2 ms=8.0 | interp exec=3 ms=18.0 [thread=1 core=0 area=0 pool=0 pattern=1 stack=1]");
    checkLine(ran, 3, "regexp top1: ms=14.0 n=3 jit=accept ran=jit /jit/");
    checkLine(ran, 4, "regexp top2: ms=9.0 n=1 jit=quantgroup ran=pattern /(a|b)+/");
    checkLine(ran, 5, "regexp top3: ms=3.0 n=1 jit=accept ran=thread /worker/");
    CHECK(ran.size() == 6);

    // The interval line only counts the interval's runs.
    j.lines(true);
    j.noteExec(1, 2, true, true);
    auto ranInterval = j.lines(true);
    checkLine(ranInterval, 2, "regexp interval ran: jit exec=1 ms=2.0 | interp exec=0 ms=0.0 [thread=0 core=0 area=0 pool=0 pattern=0 stack=0]");

    // Nothing recorded gives a clean zero line, not a divide by zero.
    Table e(1000);
    auto empty = e.lines(true);
    checkLine(empty, 0, "regexp interval: compile n=0 ms=0.0 | exec n=0 ms=0.0 matched=0% | cache hit=0 miss=0");
    CHECK(empty.size() == 2);

    if (failures) {
        fprintf(stderr, "%d failed\n", failures);
        return 1;
    }
    puts("regexp-profile-test ok");
    return 0;
}
