#version 300 es
// Text overlay vertex shader (GLSL ES 3.00): a screen-space quad given in normalised device coordinates.
precision highp float;
precision highp int;

layout(location = 0) in vec2 a_pos;
layout(location = 1) in vec2 a_uv;

out vec2 v_uv;

void main() {
    v_uv = a_uv;
    gl_Position = vec4(a_pos, 0.0, 1.0);
}
