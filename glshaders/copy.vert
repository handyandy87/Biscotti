// The GL layer's copies from one texture into another, a quad over the whole target. Each corner
// comes as its clip space position and where it reads the source.

attribute vec4 a_position;
varying vec2 v_texCoord;

void main()
{
    v_texCoord = a_position.zw;
    gl_Position = vec4(a_position.xy, 0.0, 1.0);
}
