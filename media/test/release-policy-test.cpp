// Mac checks for ReleasePolicy, which says when a finished load drops the cached pages.
//   release-policy-test

#include "ReleasePolicy.h"

#include <cstdio>

using Biscotti::ReleasePolicy;

namespace {

int failures = 0;

void check(bool ok, const char* what)
{
    printf("%s %s\n", ok ? "  ok  " : "  FAIL", what);
    if (!ok)
        ++failures;
}

bool finished(ReleasePolicy& policy, int page)
{
    double figure = 0;
    return policy.loadFinished(page, figure);
}

}

int main()
{
    {
        ReleasePolicy policy(300);
        policy.loadStarted(1, 250);
        check(!finished(policy, 1), "a load that started under the limit releases nothing");
        policy.loadStarted(1, 400);
        double figure = 0;
        check(policy.loadFinished(1, figure) && figure == 400, "a heavy start releases when its load finishes, with its figure");
        check(!finished(policy, 1), "and only once");
    }
    {
        ReleasePolicy policy(300);
        policy.loadStarted(1, 400);
        policy.loadStarted(2, 120);
        check(!finished(policy, 2), "another tab finishing a light load releases nothing");
        check(finished(policy, 1), "the heavy tab's load still does");
    }
    {
        ReleasePolicy policy(300);
        policy.loadStarted(1, 400);
        policy.loadFailed(1);
        check(!finished(policy, 1), "a failed load forgets its figure");
        policy.loadStarted(1, 400);
        policy.pageClosed(1);
        check(!finished(policy, 1), "so does a closed page");
        policy.loadStarted(1, 400);
        policy.loadStarted(1, 100);
        check(!finished(policy, 1), "and a reload that starts light replaces it");
    }
    {
        ReleasePolicy policy(300);
        policy.loadStarted(1, 450);
        check(finished(policy, 1), "first release");
        policy.released(420);
        policy.loadStarted(2, 450);
        check(!finished(policy, 2), "a start within a step of what the last release left doesn't release again");
        policy.loadStarted(2, 519);
        check(!finished(policy, 2), "still inside the step");
        policy.loadStarted(2, 520);
        check(finished(policy, 2), "a step past it does");
    }
    {
        ReleasePolicy policy(300);
        policy.loadStarted(1, 450);
        finished(policy, 1);
        policy.released(440);
        policy.loadStarted(2, 200);
        policy.loadStarted(3, 450);
        check(finished(policy, 3), "falling under the limit in between re-arms it");
    }
    {
        ReleasePolicy off(0);
        off.loadStarted(1, 5000);
        check(!finished(off, 1), "a limit of 0 never releases");
    }
    printf("%s\n", failures ? "FAILED" : "all passed");
    return failures ? 1 : 0;
}
