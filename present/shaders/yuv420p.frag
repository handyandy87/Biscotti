#version 450

// A picture from a software decoder: luma, Cb and Cr each in its own texture's red, the two chroma
// planes at half size. The screen sets the matrix and range for each picture. An interlaced picture
// gets drawn one field at a time: only that field's lines, the two nearest mixed by distance.
// Present::fieldLines in Yuv.h does the same line math and has the tests.

layout(location = 0) in vec2 texCoord;

layout(binding = 0) uniform sampler2D luma;
layout(binding = 1) uniform sampler2D cb;
layout(binding = 2) uniform sampler2D cr;

// Luma's offset and scale, then chroma's.
layout(location = 0) uniform vec4 range;
// Cr to red, Cb to green, Cr to green, Cb to blue.
layout(location = 1) uniform vec4 matrix;
// 1 to draw one field, then 0 for the top field or 1 for the bottom one.
layout(location = 2) uniform vec4 field;
// Luma's texture rows and picture rows, then chroma's.
layout(location = 3) uniform vec4 rows;

layout(location = 0) out vec4 color;

float fieldSample(sampler2D plane, float textureRows, float pictureRows)
{
    float line = (texCoord.y * textureRows - 0.5 - field.y) * 0.5;
    float last = floor((pictureRows - 1.0 - field.y) * 0.5);
    float first = clamp(floor(line), 0.0, last);
    float second = min(first + 1.0, last);
    float t = clamp(line - first, 0.0, 1.0);
    float a = texture(plane, vec2(texCoord.x, (2.0 * first + field.y + 0.5) / textureRows)).r;
    float b = texture(plane, vec2(texCoord.x, (2.0 * second + field.y + 0.5) / textureRows)).r;
    return mix(a, b, t);
}

void main()
{
    vec3 yuv;
    if (field.x > 0.5)
        yuv = vec3(fieldSample(luma, rows.x, rows.y), fieldSample(cb, rows.z, rows.w), fieldSample(cr, rows.z, rows.w));
    else
        yuv = vec3(texture(luma, texCoord).r, texture(cb, texCoord).r, texture(cr, texCoord).r);
    float y = (yuv.x - range.x) * range.y;
    vec2 c = (yuv.yz - range.z) * range.w;
    color = vec4(y + matrix.x * c.y, y - matrix.y * c.x - matrix.z * c.y, y + matrix.w * c.x, 1.0);
}
