#version 450

// A quad the screen has already put in clip space, with where each corner reads its texture.

layout(location = 0) in vec2 in_pos;
layout(location = 1) in vec2 in_texCoord;

layout(location = 0) out vec2 texCoord;

void main()
{
    gl_Position = vec4(in_pos, 0.0, 1.0);
    texCoord = in_texCoord;
}
