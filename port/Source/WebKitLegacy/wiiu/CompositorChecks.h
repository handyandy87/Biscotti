/*
 * Checks for WebCore's compositor on the console, for texmaptest. Small layer trees go through
 * GraphicsLayerTextureMapper the way a page's do, TextureMapper composites each one through the GL
 * layer over GX2, and the frame gets read back and its pixels checked. No JavaScript runs. Needs
 * Biscotti::initialize() and the GL layer started, and runs on the thread that makes GL calls.
 */

#pragma once

#include <cstdint>
#include <functional>
#include <string>
#include <vector>

namespace Biscotti {

struct CompositorScene {
    std::string name;
    unsigned checks { 0 };
    // One line per check that came out wrong: where, what it wanted and what it got.
    std::vector<std::string> failures;
    // The composited frame as 0xRRGGBBAA words, top row first.
    int width { 0 };
    int height { 0 };
    std::vector<uint32_t> pixels;
    // Putting the frame together on the CPU, and that until the GPU was done with it.
    double cpuMilliseconds { 0 };
    double totalMilliseconds { 0 };
};

// Runs every scene and hands each one over as it's done.
void runCompositorChecks(const std::function<void(const CompositorScene&)>& done);

} // namespace Biscotti
