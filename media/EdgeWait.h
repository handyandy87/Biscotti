// What a stalled live player waits to have ahead before it plays again. A stall at the live edge
// waits for the edge's cushion, HlsStream::edgeCushion(), less slack for audio that ends a frame or
// two short, but only for as long as a steady playlist takes to give it: past that the playlist
// has stopped growing, and more waiting only puts the viewer further behind live than a fresh
// start would. Anything else waits for start.

#pragma once

#include <algorithm>

namespace Media {

// cushion is what the stall started with, 0 away from the edge, and waited the seconds it has
// lasted so far.
inline double edgeWait(double cushion, double waited, double start, double slack)
{
    if (cushion > 0 && waited < cushion)
        return std::max(start, cushion - slack);
    return start;
}

}
