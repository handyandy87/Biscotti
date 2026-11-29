// appheap.h's plan from WEBKIT_BLOCK_POOL and WEBKIT_JS_RAM_MIB, on the Mac.

#include "appheap.h"

#include <cstdio>

static int failures;

#define CHECK(cond) do { if (!(cond)) { fprintf(stderr, "line %d: %s\n", __LINE__, #cond); failures++; } } while (0)

int main()
{
    using namespace jsctest::appheap;
    Plan unset = plan(nullptr, nullptr);
    CHECK(unset.blockPool && unset.ramMiB == 256);
    CHECK(forceRAMSize(unset) == "268435456");
    CHECK(!plan("0", nullptr).blockPool);
    CHECK(plan("1", nullptr).blockPool);
    CHECK(plan("00", nullptr).blockPool);
    CHECK(plan("", nullptr).blockPool);
    CHECK(plan(nullptr, "128").ramMiB == 128);
    CHECK(forceRAMSize(plan(nullptr, "128")) == "134217728");
    Plan all = plan(nullptr, "0");
    CHECK(all.ramMiB == 0 && forceRAMSize(all).empty());
    CHECK(plan(nullptr, "").ramMiB == 256);
    CHECK(plan(nullptr, "5junk").ramMiB == 256);
    CHECK(plan(nullptr, "-1").ramMiB == 256);
    CHECK(plan(nullptr, "2048").ramMiB == 256);
    CHECK(plan(nullptr, "2047").ramMiB == 2047);
    if (failures) {
        fprintf(stderr, "%d failed\n", failures);
        return 1;
    }
    printf("appheap-test ok\n");
    return 0;
}
