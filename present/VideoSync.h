// The video sync trace's measures, apart from the Screen so the Mac can check them: how far two
// boxes' edges are apart, how far a painted page's see-through hole is from the video's box, what a
// second of frames adds up to, and the line it makes. A box is anything with x, y, width and height.

#pragma once

#include <algorithm>
#include <cstdint>
#include <cstdio>
#include <cstdlib>
#include <string>

namespace Present {

// What holeApart() gives when the page is opaque at the box's middle, which is no distance at all.
constexpr int kNoHole = -2;

// The most any edge of a is from the same edge of b, in pixels.
template<typename Box>
int edgesApart(const Box& a, const Box& b)
{
    return std::max({ std::abs(a.x - b.x), std::abs(a.y - b.y), std::abs(a.x + a.width - b.x - b.width),
        std::abs(a.y + a.height - b.y - b.height) });
}

// How far the see-through hole of a page of width by height pixels, stride pixels to a row, is from
// box cut down to the page: the hole going out from the box's middle along its middle row and
// column for as long as alpha stays 0. kNoHole when the middle isn't see-through, and 0 for a box
// off the page. Pixels are Cairo's premultiplied ARGB in the CPU's byte order.
template<typename Box>
int holeApart(const uint32_t* pixels, int stride, int width, int height, const Box& box)
{
    Box cut = box;
    cut.x = std::max(box.x, 0);
    cut.y = std::max(box.y, 0);
    cut.width = std::min(box.x + box.width, width) - cut.x;
    cut.height = std::min(box.y + box.height, height) - cut.y;
    if (cut.width <= 0 || cut.height <= 0)
        return 0;
    auto clear = [&](int x, int y) { return !(pixels[y * stride + x] >> 24); };
    int middleX = cut.x + cut.width / 2;
    int middleY = cut.y + cut.height / 2;
    if (!clear(middleX, middleY))
        return kNoHole;
    int left = middleX;
    while (left > 0 && clear(left - 1, middleY))
        --left;
    int right = middleX + 1;
    while (right < width && clear(right, middleY))
        ++right;
    int top = middleY;
    while (top > 0 && clear(middleX, top - 1))
        --top;
    int bottom = middleY + 1;
    while (bottom < height && clear(middleX, bottom))
        ++bottom;
    Box hole = box;
    hole.x = left;
    hole.y = top;
    hole.width = right - left;
    hole.height = bottom - top;
    return edgesApart(hole, cut);
}

// Frames more than a pixel apart, the most pixels, and the most frames in a row.
struct SyncCount {
    unsigned frames { 0 };
    int most { 0 };
    unsigned longest { 0 };
};

// One frame's distance into count. run is the frames in a row so far, which a frame a pixel or
// less apart ends.
inline void countApart(SyncCount& count, unsigned& run, int apart)
{
    if (apart <= 1) {
        run = 0;
        return;
    }
    ++count.frames;
    count.most = std::max(count.most, apart);
    count.longest = std::max(count.longest, ++run);
}

// A second of frames that drew the video box: how many moved it, the picture against the page's
// hole, and the controls' box against the video's.
struct SyncWindow {
    unsigned frames { 0 };
    unsigned moved { 0 };
    unsigned unchecked { 0 };
    unsigned noHole { 0 };
    unsigned noControls { 0 };
    SyncCount picture;
    SyncCount controls;
};

// The trace's line for a window, empty when no frame drew the box.
inline std::string syncLine(const SyncWindow& window)
{
    if (!window.frames)
        return { };
    char text[400];
    int length = snprintf(text, sizeof(text), "%u frames drew the video box and %u moved it; the picture off the page's hole in %u, "
        "%d px and %u frames in a row at most", window.frames, window.moved, window.picture.frames, window.picture.most,
        window.picture.longest);
    if (window.unchecked && length < static_cast<int>(sizeof(text)))
        length += snprintf(text + length, sizeof(text) - length, " (%u frames' pages not looked at)", window.unchecked);
    if (window.noHole && length < static_cast<int>(sizeof(text)))
        length += snprintf(text + length, sizeof(text) - length, " (%u frames' pages opaque at the box's middle)", window.noHole);
    if (window.noControls < window.frames && length < static_cast<int>(sizeof(text))) {
        snprintf(text + length, sizeof(text) - length, "; the controls off the box in %u, %d px and %u frames in a row at most",
            window.controls.frames, window.controls.most, window.controls.longest);
    } else if (length < static_cast<int>(sizeof(text)))
        snprintf(text + length, sizeof(text) - length, "; no box for the controls");
    return text;
}

} // namespace Present
