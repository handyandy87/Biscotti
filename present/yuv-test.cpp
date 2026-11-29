// Yuv.h on the Mac: the matrix and range numbers against known BT.601 and BT.709 colors, which field
// each frame shows, and the rows a field draws from. make yuv-test runs it.

#include "Yuv.h"

#include <cmath>
#include <cstdio>
#include <initializer_list>

using namespace Present;

static int failures = 0;

#define CHECK(condition)                                                          \
    do {                                                                          \
        if (!(condition)) {                                                       \
            std::printf("%s:%d: failed: %s\n", __FILE__, __LINE__, #condition);   \
            ++failures;                                                           \
        }                                                                         \
    } while (0)

// Within two 8-bit steps, what rounding the Y, Cb and Cr to bytes costs.
static bool near(const float rgb[3], float r, float g, float b, float within = 2.0f / 255)
{
    return std::fabs(rgb[0] - r) <= within && std::fabs(rgb[1] - g) <= within && std::fabs(rgb[2] - b) <= within;
}

static bool color(ColorMatrix matrix, bool fullRange, int y, int cb, int cr, float r, float g, float b)
{
    float rgb[3];
    yuvToRgb(yuvUniforms(matrix, fullRange), y, cb, cr, rgb);
    if (near(rgb, r, g, b))
        return true;
    std::printf("  %d %d %d gave %.4f %.4f %.4f, wanted %.2f %.2f %.2f\n", y, cb, cr, rgb[0], rgb[1], rgb[2], r, g, b);
    return false;
}

static void testLook()
{
    ColorMatrix matrix = ColorMatrix::Bt601;
    bool fullRange = true;
    yuvLook(-1, -1, matrix, fullRange);
    CHECK(matrix == ColorMatrix::Bt709 && !fullRange);
    yuvLook(1, 0, matrix, fullRange);
    CHECK(matrix == ColorMatrix::Bt709 && !fullRange);
    yuvLook(1, 1, matrix, fullRange);
    CHECK(matrix == ColorMatrix::Bt709 && fullRange);
    for (int code : { 4, 5, 6 }) {
        yuvLook(code, -1, matrix, fullRange);
        CHECK(matrix == ColorMatrix::Bt601 && !fullRange);
    }
    yuvLook(6, 1, matrix, fullRange);
    CHECK(matrix == ColorMatrix::Bt601 && fullRange);
    // Unspecified, reserved, SMPTE 240M and BT.2020 stay on BT.709.
    for (int code : { 0, 2, 3, 7, 9, 10 }) {
        yuvLook(code, 0, matrix, fullRange);
        CHECK(matrix == ColorMatrix::Bt709);
    }
}

static void testMatrix()
{
    // What the NV12 and YUV420P shaders get when a stream says nothing.
    YuvUniforms u = yuvUniforms(ColorMatrix::Bt709, false);
    CHECK(std::fabs(u.matrix[0] - 1.5748f) < 1e-4f);
    CHECK(std::fabs(u.matrix[1] - 0.1873f) < 1e-4f);
    CHECK(std::fabs(u.matrix[2] - 0.4681f) < 1e-4f);
    CHECK(std::fabs(u.matrix[3] - 1.8556f) < 1e-4f);
    CHECK(std::fabs(u.range[0] - 16.0f / 255) < 1e-6f && std::fabs(u.range[1] - 255.0f / 219) < 1e-6f);
    CHECK(std::fabs(u.range[3] - 255.0f / 224) < 1e-6f);

    // BT.601's usual numbers.
    u = yuvUniforms(ColorMatrix::Bt601, false);
    CHECK(std::fabs(u.matrix[0] - 1.402f) < 1e-3f);
    CHECK(std::fabs(u.matrix[1] - 0.3441f) < 1e-3f);
    CHECK(std::fabs(u.matrix[2] - 0.7141f) < 1e-3f);
    CHECK(std::fabs(u.matrix[3] - 1.772f) < 1e-3f);

    for (ColorMatrix m : { ColorMatrix::Bt601, ColorMatrix::Bt709 }) {
        CHECK(color(m, false, 16, 128, 128, 0, 0, 0));
        CHECK(color(m, false, 235, 128, 128, 1, 1, 1));
        CHECK(color(m, true, 0, 128, 128, 0, 0, 0));
        CHECK(color(m, true, 255, 128, 128, 1, 1, 1));
    }

    // Full red, green and blue as each standard codes them in limited range.
    CHECK(color(ColorMatrix::Bt601, false, 81, 90, 240, 1, 0, 0));
    CHECK(color(ColorMatrix::Bt601, false, 145, 54, 34, 0, 1, 0));
    CHECK(color(ColorMatrix::Bt601, false, 41, 240, 110, 0, 0, 1));
    CHECK(color(ColorMatrix::Bt709, false, 63, 102, 240, 1, 0, 0));
    CHECK(color(ColorMatrix::Bt709, false, 173, 42, 26, 0, 1, 0));
    CHECK(color(ColorMatrix::Bt709, false, 32, 240, 118, 0, 0, 1));
    // And JPEG's full-range BT.601, green and blue (red's Cr is past 255).
    CHECK(color(ColorMatrix::Bt601, true, 150, 44, 21, 0, 1, 0));
    CHECK(color(ColorMatrix::Bt601, true, 29, 255, 107, 0, 0, 1));

    // Encoding and decoding with the same matrix and range comes back, and matches the tables above.
    uint8_t coded[3];
    rgbToYuv(ColorMatrix::Bt709, false, 1, 0, 0, coded);
    CHECK(coded[0] == 63 && coded[1] == 102 && coded[2] == 240);
    rgbToYuv(ColorMatrix::Bt601, false, 0, 1, 0, coded);
    CHECK(coded[0] == 145 && coded[1] == 54 && coded[2] == 34);
    const float targets[][3] = { { 1, 0, 0 }, { 0, 0.8f, 0 }, { 0, 0, 1 }, { 0.75f, 0.75f, 0.75f }, { 0.9f, 0.6f, 0.2f }, { 1, 1, 0 } };
    for (ColorMatrix m : { ColorMatrix::Bt601, ColorMatrix::Bt709 }) {
        for (bool full : { false, true }) {
            for (auto& target : targets) {
                rgbToYuv(m, full, target[0], target[1], target[2], coded);
                CHECK(color(m, full, coded[0], coded[1], coded[2], target[0], target[1], target[2]));
            }
        }
    }

    // The wrong matrix or range is off by far more than rounding, so the screentest patches show it.
    float rgb[3];
    yuvToRgb(yuvUniforms(ColorMatrix::Bt601, false), 173, 42, 26, rgb);
    CHECK(!near(rgb, 0, 1, 0, 0.05f));
    yuvToRgb(yuvUniforms(ColorMatrix::Bt709, true), 235, 128, 128, rgb);
    CHECK(rgb[0] < 0.95f);
}

static void testFieldPicker()
{
    int a, b, c;
    FieldPicker picker;
    CHECK(picker.next(&a, false, true) == Field::Both);
    CHECK(picker.next(&a, false, true) == Field::Both);

    // Top field first: top on the first frame, bottom on every one after, then the next picture.
    picker.reset();
    CHECK(picker.next(&a, true, true) == Field::Top);
    CHECK(picker.next(&a, true, true) == Field::Bottom);
    CHECK(picker.next(&a, true, true) == Field::Bottom);
    CHECK(picker.next(&b, true, true) == Field::Top);
    CHECK(picker.next(&b, true, true) == Field::Bottom);
    // A picture shown on one frame only gives its first field.
    CHECK(picker.next(&c, true, true) == Field::Top);
    CHECK(picker.next(&a, true, true) == Field::Top);

    // Bottom field first.
    CHECK(picker.next(&b, true, false) == Field::Bottom);
    CHECK(picker.next(&b, true, false) == Field::Top);
    CHECK(picker.next(&c, true, false) == Field::Bottom);

    // A progressive picture in between, then the same interlaced one again starts over.
    CHECK(picker.next(&a, false, false) == Field::Both);
    CHECK(picker.next(&c, true, true) == Field::Top);
    picker.reset();
    CHECK(picker.next(&c, true, true) == Field::Top);
}

static float rowCenter(int row, int textureRows)
{
    return (row + 0.5f) / textureRows;
}

// Where between rows the mix of first and second lands, within float rounding.
static bool sampledRow(float v, int textureRows, int pictureRows, Field field, float row)
{
    FieldLines l = fieldLines(v, textureRows, pictureRows, field);
    return std::fabs(l.first + l.t * (l.second - l.first) - row) < 1e-3f;
}

static void testFieldLines()
{
    // A field's own rows come out whole, the other field's rows halfway between its two neighbors.
    CHECK(sampledRow(rowCenter(0, 480), 480, 480, Field::Top, 0));
    CHECK(sampledRow(rowCenter(2, 480), 480, 480, Field::Top, 2));
    CHECK(sampledRow(rowCenter(1, 480), 480, 480, Field::Top, 1));
    CHECK(sampledRow(rowCenter(1, 480), 480, 480, Field::Bottom, 1));
    CHECK(sampledRow(rowCenter(2, 480), 480, 480, Field::Bottom, 2));
    FieldLines l = fieldLines(rowCenter(1, 480), 480, 480, Field::Top);
    CHECK(l.first == 0 && l.second == 2);

    // Past either end, the field's first or last line.
    CHECK(sampledRow(rowCenter(0, 480), 480, 480, Field::Bottom, 1));
    l = fieldLines(rowCenter(479, 480), 480, 480, Field::Top);
    CHECK(l.first == 478 && l.second == 478);
    l = fieldLines(1.0f, 480, 480, Field::Bottom);
    CHECK(l.first == 479 && l.second == 479);

    // 1080 rows in a 1088-row texture, and its chroma, 540 in 544: never a row past the picture.
    struct Plane {
        int textureRows;
        int pictureRows;
    };
    for (Plane plane : { Plane { 1088, 1080 }, Plane { 544, 540 }, Plane { 480, 480 }, Plane { 241, 241 } }) {
        float v = static_cast<float>(plane.pictureRows) / plane.textureRows;
        for (Field field : { Field::Top, Field::Bottom }) {
            int parity = field == Field::Bottom ? 1 : 0;
            bool rightRows = true;
            for (int i = 0; i <= 4000; ++i) {
                FieldLines at = fieldLines(v * i / 4000, plane.textureRows, plane.pictureRows, field);
                rightRows = rightRows && at.first % 2 == parity && at.second % 2 == parity && at.first >= 0
                    && at.second < plane.pictureRows && at.second - at.first <= 2 && at.t >= 0 && at.t <= 1;
            }
            CHECK(rightRows);
        }
    }
}

int main()
{
    testLook();
    testMatrix();
    testFieldPicker();
    testFieldLines();
    if (failures) {
        std::printf("yuv-test: %d failed\n", failures);
        return 1;
    }
    std::printf("yuv-test: all passed\n");
    return 0;
}
