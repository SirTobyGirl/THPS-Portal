#version 300 es
// Debug overlay fragment shader (GLSL ES 3.00).
precision highp float;
precision highp int;

in vec3 v_color;
out vec4 o_color;

void main() {
    o_color = vec4(v_color, 1.0);
}
