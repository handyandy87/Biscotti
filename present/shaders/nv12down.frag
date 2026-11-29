#version 450

// nv12.frag for a picture drawn smaller than it is. One tap would skip source rows and columns, so
// each plane is read as a grid of bilinear taps spread evenly over the screen pixel's footprint,
// sized from the texture coordinate's derivatives: a tap a side for each texel it spans, less one
// when it's within 0.2 of the count below, 1 to 4. The taps stay inside the picture, since past it
// the decoder's textures hold padding rows.

layout(location = 0) in vec2 texCoord;

layout(binding = 0) uniform sampler2D luma;
layout(binding = 1) uniform sampler2D chroma;

// Per plane: a texel's size in texture coordinates, then the last texel center the picture has.
uniform vec4 lumaTexels;
uniform vec4 chromaTexels;
// The matrix and range, as nv12.frag takes them.
uniform vec4 range;
uniform vec4 matrix;

layout(location = 0) out vec4 color;

vec4 averaged(sampler2D plane, vec4 texels, vec2 footprint)
{
    ivec2 taps = clamp(ivec2(ceil(footprint / texels.xy - 0.2)), ivec2(1), ivec2(4));
    vec2 step = footprint / vec2(taps);
    vec2 first = texCoord - footprint * 0.5 + step * 0.5;
    vec4 sum = vec4(0.0);
    for (int y = 0; y < taps.y; ++y) {
        for (int x = 0; x < taps.x; ++x) {
            vec2 at = clamp(first + step * vec2(x, y), texels.xy * 0.5, texels.zw);
            sum += textureLod(plane, at, 0.0);
        }
    }
    return sum / float(taps.x * taps.y);
}

void main()
{
    vec2 footprint = max(abs(dFdx(texCoord)), abs(dFdy(texCoord)));
    float y = (averaged(luma, lumaTexels, footprint).r - range.x) * range.y;
    vec2 c = (averaged(chroma, chromaTexels, footprint).rg - range.z) * range.w;
    color = vec4(y + matrix.x * c.y, y - matrix.y * c.x - matrix.z * c.y, y + matrix.w * c.x, 1.0);
}
