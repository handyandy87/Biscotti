// Mac checks for EndTrace.h: off, it never fires; on, it fires only in the last 3 s of a clip with
// a known length, and no closer than 250 ms apart.
//   end-trace-test

#include "EndTrace.h"

#include <cstdio>

using namespace Media;

namespace {

int failures = 0;

void check(bool ok, const char* what)
{
    printf("%s %s\n", ok ? "  ok  " : "  FAIL", what);
    if (!ok)
        ++failures;
}

} // namespace

int main()
{
    EndTrace off;
    check(!off.due(1, 29.5, 30), "off never fires");

    EndTrace trace;
    trace.on = true;
    check(!trace.due(1, 10, 30), "far from the end it stays quiet");
    check(!trace.due(2, 26.9, 30), "just outside the last 3 s it stays quiet");
    check(trace.due(3, 27, 30), "the first line comes at 3 s out");
    check(!trace.due(3.1, 27.1, 30), "100 ms later is too soon");
    check(trace.due(3.25, 27.25, 30), "250 ms later is due");
    check(!trace.due(3.3, 27.3, 30), "the spacing counts from the last line");

    EndTrace live;
    live.on = true;
    check(!live.due(1, 500, 0), "no known length, no lines");

    printf(failures ? "%d FAILED\n" : "all passed\n", failures);
    return failures ? 1 : 0;
}
