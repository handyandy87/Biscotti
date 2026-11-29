// The GL layer's glClear, drawn as a quad over the whole framebuffer so the scissor box and the
// write masks apply to it the way GL applies them to a clear. The corners come in clip space, and
// u_depth is the depth the clear writes, in clip space too.

attribute vec4 a_position;
uniform float u_depth;

void main()
{
    gl_Position = vec4(a_position.xy, u_depth, 1.0);
}
