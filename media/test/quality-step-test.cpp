// Mac checks for QualityStep.h: the variant the HQ button steps up to.
//   quality-step-test

#include "QualityStep.h"

#include <cstdio>

using namespace Media;
using Quality = Biscotti::Player::Quality;

namespace {

int failures = 0;

void check(bool ok, const char* what)
{
    printf("%s %s\n", ok ? "  ok  " : "  FAIL", what);
    if (!ok)
        ++failures;
}

Quality variant(unsigned bandwidth, unsigned height)
{
    Quality quality;
    quality.bandwidth = bandwidth;
    quality.height = height;
    return quality;
}

} // namespace

int main()
{
    // Listed out of order, the way a master playlist can.
    std::vector<Quality> ladder = { variant(3000000, 720), variant(800000, 360), variant(1500000, 480), variant(6000000, 1080) };
    check(nextQualityUp(ladder, 1) == 2, "from 360 the next up is 480");
    check(nextQualityUp(ladder, 2) == 0, "from 480 it's 720, wherever the list has it");
    check(nextQualityUp(ladder, 0) == 3, "from 720 it's 1080");
    check(nextQualityUp(ladder, 3) == -1, "nothing above the top");
    check(nextQualityUp(ladder, -1) == 3, "with none known it goes to the top");
    check(nextQualityUp(ladder, 9) == 3, "and so does an index that isn't there");
    check(nextQualityUp({ variant(1000000, 720) }, 0) == -1, "one variant has nothing to step to");
    check(nextQualityUp({ }, -1) == -1, "a file has none");
    std::vector<Quality> same = { variant(2000000, 720), variant(2000000, 720) };
    check(nextQualityUp(same, 0) == 1 && nextQualityUp(same, 1) == -1, "equal variants step once, by position");
    std::vector<Quality> noBandwidth = { variant(0, 480), variant(0, 720) };
    check(nextQualityUp(noBandwidth, 0) == 1, "with no bandwidth the height ranks them");
    printf("%s\n", failures ? "quality-step-test: FAILED" : "quality-step-test: all passed");
    return failures ? 1 : 0;
}
