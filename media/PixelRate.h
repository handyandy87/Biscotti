// Whether the decoder keeps up with a variant: width times height times frame rate within a limit
// in pixels a second, 0 for no limit. A variant that doesn't give its frame rate counts as 60.
// 720p60 is 55 million a second and 1080p60 is 124 million.

#pragma once

#include "Hls.h"

namespace Media {

inline bool withinPixelRate(const Hls::Variant& variant, double limit)
{
    double frameRate = variant.frameRate > 0 ? variant.frameRate : 60;
    return limit <= 0 || static_cast<double>(variant.width) * variant.height * frameRate <= limit;
}

} // namespace Media
