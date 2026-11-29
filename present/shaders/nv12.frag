#version 450

// A picture from the console's H.264 decoder, luma in one texture's red and chroma at half size in
// another's red and green, turned into RGB with the matrix and range the screen sets for it, the
// same uniforms as yuv420p.frag's.

layout(location = 0) in vec2 texCoord;

layout(binding = 0) uniform sampler2D luma;
layout(binding = 1) uniform sampler2D chroma;

// Luma's offset and scale, then chroma's.
uniform vec4 range;
// Cr to red, Cb to green, Cr to green, Cb to blue.
uniform vec4 matrix;

layout(location = 0) out vec4 color;

void main()
{
    float y = (texture(luma, texCoord).r - range.x) * range.y;
    vec2 c = (texture(chroma, texCoord).rg - range.z) * range.w;
    color = vec4(y + matrix.x * c.y, y - matrix.y * c.x - matrix.z * c.y, y + matrix.w * c.x, 1.0);
}
