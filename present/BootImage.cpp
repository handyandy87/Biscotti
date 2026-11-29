#include "BootImage.h"

#include "IdleCard.h"
#include "PngFile.h"

#include <cairo.h>
#include <coreinit/debug.h>

#include <vector>

namespace Present {

namespace {

std::vector<uint8_t> load(const char* path, int& width, int& height)
{
    width = height = 0;
    cairo_surface_t* image = pngSurfaceFromFile(path);
    std::vector<uint8_t> rgba;
    if (cairo_surface_status(image) == CAIRO_STATUS_SUCCESS)
        rgba = idleRGBA(image, width, height);
    else
        OSReport("Present::Screen: boot picture %s: %s\n", path, cairo_status_to_string(cairo_surface_status(image)));
    cairo_surface_destroy(image);
    return rgba;
}

} // namespace

bool showBootPictures(Screen& screen, const char* tvPng, const char* gamePadPng)
{
    int tvWidth, tvHeight, gamePadWidth, gamePadHeight;
    auto tv = load(tvPng, tvWidth, tvHeight);
    auto gamePad = load(gamePadPng, gamePadWidth, gamePadHeight);
    return screen.showBootImage(tvWidth, tvHeight, tv.empty() ? nullptr : tv.data(), gamePadWidth, gamePadHeight,
        gamePad.empty() ? nullptr : gamePad.data());
}

} // namespace Present
