// The numbers the YUV shaders take for a picture's matrix and range, from what its stream says,
// which field of an interlaced picture each frame shows, and the field line math the shader does.
// Plain C++, so the Mac tests build it.

#pragma once

#include <cmath>
#include <cstdint>

namespace Present {

// Which YUV to RGB matrix a picture was made with. HD video uses BT.709, SD video BT.601.
enum class ColorMatrix : uint8_t {
    Bt709,
    Bt601,
};

// The matrix and range for a stream whose SPS or container says matrix_coefficients and
// video_full_range_flag, -1 for each it doesn't say: BT.601 for the codes SD video uses (5 and 6,
// and 4, FCC, which is close to it), BT.709 for everything else, and limited range unless it says
// full. A stream that says nothing gets BT.709 limited.
inline void yuvLook(int matrixCoefficients, int fullRangeFlag, ColorMatrix& matrix, bool& fullRange)
{
    matrix = matrixCoefficients == 4 || matrixCoefficients == 5 || matrixCoefficients == 6 ? ColorMatrix::Bt601 : ColorMatrix::Bt709;
    fullRange = fullRangeFlag == 1;
}

// The shader's range and matrix uniforms: luma's offset and scale, chroma's offset and scale, then
// Cr to red, Cb to green, Cr to green and Cb to blue. Limited range puts luma in 16-235 and chroma
// in 16-240, full range uses 0-255 for both.
struct YuvUniforms {
    float range[4];
    float matrix[4];
};

inline YuvUniforms yuvUniforms(ColorMatrix matrix, bool fullRange)
{
    float kr = matrix == ColorMatrix::Bt601 ? 0.299f : 0.2126f;
    float kb = matrix == ColorMatrix::Bt601 ? 0.114f : 0.0722f;
    float kg = 1 - kr - kb;
    YuvUniforms u;
    u.range[0] = fullRange ? 0 : 16.0f / 255;
    u.range[1] = fullRange ? 1 : 255.0f / 219;
    u.range[2] = 128.0f / 255;
    u.range[3] = fullRange ? 1 : 255.0f / 224;
    u.matrix[0] = 2 * (1 - kr);
    u.matrix[1] = 2 * (1 - kb) * kb / kg;
    u.matrix[2] = 2 * (1 - kr) * kr / kg;
    u.matrix[3] = 2 * (1 - kb);
    return u;
}

// RGB from 8-bit Y, Cb and Cr the way the shader works it out, before the GPU clamps it to 0-1.
inline void yuvToRgb(const YuvUniforms& u, int y8, int cb8, int cr8, float rgb[3])
{
    float y = (y8 / 255.0f - u.range[0]) * u.range[1];
    float cb = (cb8 / 255.0f - u.range[2]) * u.range[3];
    float cr = (cr8 / 255.0f - u.range[2]) * u.range[3];
    rgb[0] = y + u.matrix[0] * cr;
    rgb[1] = y - u.matrix[1] * cb - u.matrix[2] * cr;
    rgb[2] = y + u.matrix[3] * cb;
}

// 8-bit Y, Cb and Cr for an RGB color of 0-1 channels, the way an encoder with this matrix and
// range codes it.
inline void rgbToYuv(ColorMatrix matrix, bool fullRange, float r, float g, float b, uint8_t yuv[3])
{
    float kr = matrix == ColorMatrix::Bt601 ? 0.299f : 0.2126f;
    float kb = matrix == ColorMatrix::Bt601 ? 0.114f : 0.0722f;
    float y = kr * r + (1 - kr - kb) * g + kb * b;
    float cb = (b - y) / (2 * (1 - kb));
    float cr = (r - y) / (2 * (1 - kr));
    float values[3] = {
        fullRange ? y * 255 : 16 + y * 219,
        128 + cb * (fullRange ? 255 : 224),
        128 + cr * (fullRange ? 255 : 224),
    };
    for (int i = 0; i < 3; ++i)
        yuv[i] = static_cast<uint8_t>(std::fmin(std::fmax(std::round(values[i]), 0.0f), 255.0f));
}

// Which lines of a picture a frame draws.
enum class Field : int8_t {
    Both = -1,
    Top = 0,
    Bottom = 1,
};

// The field each frame shows. An interlaced picture's first field goes out on the first frame it's
// shown on and its second field on every frame after, so a picture held for longer never steps back
// in time. A progressive picture draws both fields every time. A new picture has to come in a
// different luma texture from the one before, which a ring of textures gives.
class FieldPicker {
public:
    Field next(const void* picture, bool interlaced, bool topFieldFirst)
    {
        bool first = picture != m_last;
        m_last = picture;
        if (!interlaced)
            return Field::Both;
        return first == topFieldFirst ? Field::Top : Field::Bottom;
    }

    // Forget the last picture, so whatever comes next starts on its first field.
    void reset() { m_last = nullptr; }

private:
    const void* m_last { nullptr };
};

// The two rows of a plane that one field draws a spot from, and how far toward the second it is. v
// is the texture coordinate, textureRows the texture's rows and pictureRows the rows the picture
// fills. Rows past either end of the field clamp to its first or last line.
struct FieldLines {
    int first;
    int second;
    float t;
};

inline FieldLines fieldLines(float v, int textureRows, int pictureRows, Field field)
{
    float parity = field == Field::Bottom ? 1 : 0;
    float line = (v * textureRows - 0.5f - parity) * 0.5f;
    float last = std::floor((pictureRows - 1 - parity) * 0.5f);
    float first = std::fmin(std::fmax(std::floor(line), 0.0f), last);
    float second = std::fmin(first + 1, last);
    float t = std::fmin(std::fmax(line - first, 0.0f), 1.0f);
    return { static_cast<int>(2 * first + parity), static_cast<int>(2 * second + parity), t };
}

}
