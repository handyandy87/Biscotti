// fpscr.h's lines and its IEEE verdict, on the Mac.

#include "fpscr.h"

#include <cstdio>
#include <cstring>

static int failures;

#define CHECK(cond) do { if (!(cond)) { fprintf(stderr, "line %d: %s\n", __LINE__, #cond); failures++; } } while (0)

int main()
{
    using namespace jsctest::fpscr;
    CHECK(describe(0x00000004) == "fpscr 0x00000004, non-IEEE mode on, rounding nearest");
    CHECK(describe(0x00000000) == "fpscr 0x00000000, non-IEEE mode off, rounding nearest");
    CHECK(describe(0x00000001) == "fpscr 0x00000001, non-IEEE mode off, rounding toward zero");
    CHECK(describe(0x82000007) == "fpscr 0x82000007, non-IEEE mode on, rounding toward -infinity");
    CHECK(!readyForJavaScript(0x00000004));
    CHECK(!readyForJavaScript(0x00000002));
    CHECK(readyForJavaScript(0x00000000));
    // Sticky exception and enable bits don't change the mode.
    CHECK(readyForJavaScript(0x820000f8));
    if (failures) {
        fprintf(stderr, "%d failed\n", failures);
        return 1;
    }
    printf("fpscr-test ok\n");
    return 0;
}
