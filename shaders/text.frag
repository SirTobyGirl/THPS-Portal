#version 300 es
// Text overlay fragment shader (GLSL ES 3.00): straight RGBA texture, alpha-blended by the caller.
precision highp float;
precision highp int;

uniform sampler2D u_tex;
in vec2 v_uv;
out vec4 o_color;

void main() {
    o_color = texture(u_tex, v_uv);
}
