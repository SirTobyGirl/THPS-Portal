#version 300 es
// Level geometry fragment shader (GLSL ES 3.00).
// Reproduces the PS1 rules: texel 0x0000 is discarded; texels with STP set blend only on
// semi-transparent faces; vertex colour 128 = 1.0x on textured faces (2x overbright to 255).
precision highp float;
precision highp int;

uniform sampler2D u_tex;
uniform int u_textured; // 0 = untextured face
uniform vec3 u_fog;     // x = enabled (0/1), y = near, z = far (view-space units)
uniform vec3 u_fog_color;
uniform vec4 u_clip_plane; // portal views: keep dot(plane, vec4(world, 1)) >= 0; (0,0,0,1) keeps everything
uniform int u_pass;     // 0 = opaque face, 1 = semi face (STP-clear texels), 2 = semi face (STP texels)

in vec2 v_uv;
in vec4 v_color;
in float v_depth;
in vec3 v_world;
out vec4 o_color;

void main() {
    // Portal views clip everything behind the exit portal in the fragment shader (strict GLES 3.0: no clip-distance outputs).
    if (dot(vec4(v_world, 1.0), u_clip_plane) < 0.0) {
        discard;
    }
    vec3 rgb;
    float stp = 1.0;
    if (u_textured != 0) {
        vec4 t = texture(u_tex, v_uv);
        if (t.a < 0.25) {
            discard; // alpha 0: transparent cut-out
        }
        stp = (t.a < 0.75) ? 1.0 : 0.0; // alpha ~0.5: STP set; alpha 1.0: STP clear
        rgb = clamp(t.rgb * v_color.rgb * (255.0 / 128.0), 0.0, 1.0);
    } else {
        rgb = v_color.rgb;
    }
    if (u_pass == 1 && stp > 0.5) {
        discard;
    }
    if (u_pass == 2 && stp < 0.5) {
        discard;
    }
    if (u_fog.x > 0.5) {
        // PS1 depth cue: weight rises linearly from fog_min to fog_max (range * 2^shift = 4096).
        float k = clamp((v_depth - u_fog.y) / max(u_fog.z - u_fog.y, 1.0), 0.0, 1.0);
        rgb = mix(rgb, u_fog_color, k);
    }
    o_color = vec4(rgb, 1.0);
}
