// The TV's color buffer and the TV picture it holds, apart from the Screen so the Mac can check
// them. The picture is the TV's units: 1280x720 on 720p and 1080p sets whatever the buffer is,
// so the page, layers, cursor, overlay and keyboard keep their places. With PRESENT_TV_1080P=1 a
// 1080p set gets a 1920x1080 buffer, and the GPU draws the picture's units 1.5 pixels to a unit.

#pragma once

#include <cstring>

namespace Present {

// The system's TV scan modes, as far as the buffer cares.
enum class TvScan { Scan480, Scan720p, Scan1080i, Scan1080p, Other };

enum class TvRender { Standard480, Wide480, Wide720, Wide1080 };

struct TvBuffer {
    TvRender mode;
    int width;
    int height;
    // The TV picture's size, what everything placed on the TV is in.
    int pictureWidth;
    int pictureHeight;
};

struct TvBox {
    float x;
    float y;
    float width;
    float height;
};

// PRESENT_TV_1080P's value: on for 1 or on, off for anything else and when unset.
inline bool tv1080Asked(const char* value)
{
    return value && (!strcmp(value, "1") || !strcmp(value, "on"));
}

// 854x480 or 640x480 on 480p sets, 1920x1080 on a 1080p set when big, and 1280x720 otherwise,
// 1080i sets included.
inline TvBuffer chooseTvBuffer(TvScan scan, bool wide, bool big)
{
    if (scan == TvScan::Scan480)
        return wide ? TvBuffer { TvRender::Wide480, 854, 480, 854, 480 } : TvBuffer { TvRender::Standard480, 640, 480, 640, 480 };
    if (big && scan == TvScan::Scan1080p)
        return { TvRender::Wide1080, 1920, 1080, 1280, 720 };
    return { TvRender::Wide720, 1280, 720, 1280, 720 };
}

// What a buffer that didn't fit falls back to: 1280x720 from 1920x1080, nothing smaller after that.
inline bool smallerTvBuffer(const TvBuffer& buffer, TvBuffer& smaller)
{
    if (buffer.mode != TvRender::Wide1080)
        return false;
    smaller = { TvRender::Wide720, 1280, 720, 1280, 720 };
    return true;
}

// The buffer's pixels to one of the picture's units across.
inline float tvPixelScale(const TvBuffer& buffer)
{
    return buffer.pictureWidth > 0 ? static_cast<float>(buffer.width) / buffer.pictureWidth : 1;
}

// The page's video box on a screen: box in the page's pixels, scaled and moved along with the page
// drawn at drawn, in the screen's units.
inline TvBox pageBoxOnScreen(const TvBox& drawn, int pageWidth, int pageHeight, const TvBox& box)
{
    if (pageWidth <= 0 || pageHeight <= 0)
        return { };
    float scaleX = drawn.width / pageWidth;
    float scaleY = drawn.height / pageHeight;
    return { drawn.x + box.x * scaleX, drawn.y + box.y * scaleY, box.width * scaleX, box.height * scaleY };
}

// A box in the screen's units as the buffer's pixels.
inline TvBox bufferBox(const TvBox& box, float pixelScale)
{
    return { box.x * pixelScale, box.y * pixelScale, box.width * pixelScale, box.height * pixelScale };
}

// How many of a picture's pixels go to one of the buffer's across the box it shows in, the larger
// of the two directions. shown is the picture's part showing, box its place in the screen's units.
inline float pictureToBuffer(float shownWidth, float shownHeight, float boxWidth, float boxHeight, float pixelScale)
{
    float width = boxWidth * pixelScale;
    float height = boxHeight * pixelScale;
    float across = shownWidth / (width > 1 ? width : 1);
    float down = shownHeight / (height > 1 ? height : 1);
    return across > down ? across : down;
}

} // namespace Present
