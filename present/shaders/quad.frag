#version 450

// One texture as it is: the page, or an image an app draws. Both are premultiplied, and the screen
// blends them over what's under them.

layout(location = 0) in vec2 texCoord;

layout(binding = 0) uniform sampler2D image;

layout(location = 0) out vec4 color;

void main()
{
    color = texture(image, texCoord);
}
