#version 450

// A texel of the app's layer run from the quad's black to its white, channel by channel, alpha too,
// then times the corner's color. Straight alpha, which the blend takes from there. With a second
// texture, that one is read at the pixel's place on the screen, moved by the warp texture's red and
// green less a half times the warp scale, and its color stands in for the texel's while its alpha
// multiplies the texel's. With the projection's z at 2 its color goes on the texel's instead, up to
// white. With z at 3 it's a pattern that multiplies the texel's color and alpha, read repeating
// from the screen's center, x and y of the projection being how many of its textures go across and
// down the screen, and v counting down. With z at 4 it's read at the second coordinates and goes on
// the texel a channel at a time as x says for color and y for alpha: 0 times it, 1 added up to
// white, 2 taken away down to black, 3 in place of it, 4 left out.

layout(location = 0) in vec2 texCoord;
layout(location = 1) in vec4 color;
layout(location = 2) in vec4 black;
layout(location = 3) in vec4 white;
layout(location = 4) in vec3 projection;
layout(location = 5) in vec2 screenCoord;
layout(location = 6) in vec2 secondCoord;

layout(binding = 0) uniform sampler2D image;
layout(binding = 1) uniform sampler2D projected;
layout(binding = 2) uniform sampler2D warp;

layout(location = 0) out vec4 fragColor;

vec4 combine(vec4 first, vec4 second, float how)
{
    if (how < 0.5)
        return first * second;
    if (how < 1.5)
        return min(first + second, vec4(1.0));
    if (how < 2.5)
        return max(first - second, vec4(0.0));
    if (how < 3.5)
        return second;
    return first;
}

void main()
{
    vec4 texel = texture(image, texCoord);
    if (projection.z > 3.5) {
        vec4 second = texture(projected, secondCoord);
        texel = vec4(combine(texel, second, projection.x).rgb, combine(texel, second, projection.y).a);
    } else if (projection.z > 2.5) {
        vec2 at = vec2(0.5) + (screenCoord - 0.5) * vec2(projection.x, -projection.y);
        texel *= texture(projected, at);
    } else if (projection.z > 0.5) {
        vec2 at = screenCoord + (texture(warp, texCoord).rg - 0.5) * projection.xy;
        vec4 second = texture(projected, at);
        vec3 face = projection.z > 1.5 ? min(texel.rgb + second.rgb, vec3(1.0)) : second.rgb;
        texel = vec4(face, texel.a * second.a);
    }
    fragColor = mix(black, white, texel) * color;
}
