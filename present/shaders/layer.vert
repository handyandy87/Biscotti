#version 450

// A corner of one of the app's layer's quads, already in clip space, with where it reads its
// texture, its color and the tint the quad's texels run between, and how its second texture gets
// read: x and y scale the warp, z is 1 when there is a second texture and 2 when its color adds to
// the first's. At 3 the second one is a pattern, and x and y count its textures across the screen.
// At 4 it's read at the corner's second coordinates, and x and y say how its color and its alpha go
// on the texel's.

layout(location = 0) in vec2 in_pos;
layout(location = 1) in vec2 in_texCoord;
layout(location = 2) in vec4 in_color;
layout(location = 3) in vec4 in_black;
layout(location = 4) in vec4 in_white;
layout(location = 5) in vec3 in_projection;
layout(location = 6) in vec2 in_second;

layout(location = 0) out vec2 texCoord;
layout(location = 1) out vec4 color;
layout(location = 2) out vec4 black;
layout(location = 3) out vec4 white;
layout(location = 4) out vec3 projection;
// The corner's place on the screen, u left to right and v bottom to top.
layout(location = 5) out vec2 screenCoord;
layout(location = 6) out vec2 secondCoord;

void main()
{
    gl_Position = vec4(in_pos, 0.0, 1.0);
    texCoord = in_texCoord;
    color = in_color;
    black = in_black;
    white = in_white;
    projection = in_projection;
    screenCoord = in_pos * 0.5 + 0.5;
    secondCoord = in_second;
}
