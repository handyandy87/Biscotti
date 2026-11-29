// Which variant the full-screen player's HQ button asks for next. Variants rank by bandwidth, then
// by height, and the step goes to the next one up from the one playing, or to the top one when
// none is known yet. -1 when there's nothing above it or the stream has fewer than two.

#pragma once

#include "BiscottiPlayer.h"

#include <vector>

namespace Media {

inline int nextQualityUp(const std::vector<Biscotti::Player::Quality>& variants, int playing)
{
    if (variants.size() < 2)
        return -1;
    auto higher = [&](size_t a, size_t b) {
        if (variants[a].bandwidth != variants[b].bandwidth)
            return variants[a].bandwidth > variants[b].bandwidth;
        if (variants[a].height != variants[b].height)
            return variants[a].height > variants[b].height;
        return a > b;
    };
    bool known = playing >= 0 && playing < static_cast<int>(variants.size());
    int best = -1;
    for (size_t index = 0; index < variants.size(); ++index) {
        if (known && !higher(index, playing))
            continue;
        if (best < 0 || (known ? higher(best, index) : higher(index, best)))
            best = static_cast<int>(index);
    }
    return best;
}

} // namespace Media
