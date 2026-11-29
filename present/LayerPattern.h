// Where a layer quad's corner reads a pattern texture: repeating at one texel to the screen's
// pixel, the middle of one texture on the screen's center, v down, then turned, scaled and moved
// by the quad's matrix around that middle. Plain C++, so the Mac tests check it.
//
// Internal.

#pragma once

namespace Present {

inline bool identityMatrix(const float matrix[6])
{
    return matrix[0] == 1 && matrix[1] == 0 && matrix[2] == 0 && matrix[3] == 0 && matrix[4] == 1 && matrix[5] == 0;
}

// x, y in the screen's pixels, tile the texture's width in pixels.
inline void patternAt(float x, float y, float width, float height, float tile, const float matrix[6], float& u, float& v)
{
    float du = (x - width / 2) / tile;
    float dv = (y - height / 2) / tile;
    u = 0.5f + matrix[0] * du + matrix[1] * dv + matrix[2];
    v = 0.5f + matrix[3] * du + matrix[4] * dv + matrix[5];
}

} // namespace Present
