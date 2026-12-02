#version 460
// (R3, notas-dev/particulas.md "Partículas suaves") particle.frag with the soft fade: a puff's alpha goes to 0 as it
// nears the opaque scene behind it (the depth fade of Unreal's and Unity's soft particles), no hard line where a quad
// crosses the ground or a mesh. A variant of its own: render.c binds it with the depth readable (binding 21, one
// sample: with MSAA the main pass's resolve), the second half of the main pass.
#include "common.glsl"
#include "particles.glsl"
#include "particles_frag.glsl"

layout(set = 0, binding = 21) uniform sampler2D u_depth; // reversed Z, infinite far: view z = near / d
layout(location = 0) in vec2 i_uv;
layout(location = 1) in vec4 i_color;
layout(location = 2) flat in vec3 i_right;
layout(location = 3) flat in vec3 i_up;
layout(location = 4) flat in float i_frame;
layout(location = 5) flat in vec3 i_center; // (N22)
layout(location = 6) flat in float i_soft;  // 1 / the fade's depth (cm); 0: none
layout(location = 0) out vec4 o_color;

void main() {
    FrameBuf f = FrameBuf(pc.frame);
    float fade = 1.0;
    if (i_soft > 0.0 && !view_ortho(f)) { // (before the shading: a pixel wholly faded costs no more)
        float d = texelFetch(u_depth, ivec2(gl_FragCoord.xy), 0).r;
        if (d > 0.0) fade = clamp(f.pp[5].w * (1.0 / d - 1.0 / gl_FragCoord.z) * i_soft, 0.0, 1.0); // (the sky: none)
        if (fade <= 0.0) discard;
    }
    g_sprite_center = i_center, g_sprite_has_center = true;
    vec4 c = shade_sprite(i_uv, i_color, i_right, i_up, i_frame);
    if (c.a < 0.0) discard;
    o_color = c * fade; // (premultiplied: added or blended over alike)
}
