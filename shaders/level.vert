#version 300 es
// Level geometry vertex shader (GLSL ES 3.00).
precision highp float;
precision highp int;

uniform mat4 u_mvp;

layout(location = 0) in vec3 a_pos;
layout(location = 1) in vec2 a_uv;
layout(location = 2) in vec4 a_color;

out vec2 v_uv;
out vec4 v_color;
out float v_depth;
out vec3 v_world;

void main() {
    v_uv = a_uv;
    v_color = a_color;
    v_world = a_pos; // level vertices are already in world space (portal clip plane)
    gl_Position = u_mvp * vec4(a_pos, 1.0);
    v_depth = gl_Position.w; // view-space distance along the camera axis
}
