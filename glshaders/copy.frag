// The source texture as it is.

precision mediump float;

varying vec2 v_texCoord;
uniform sampler2D s_source;

void main()
{
    gl_FragColor = texture2D(s_source, v_texCoord);
}
