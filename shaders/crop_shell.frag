#version 460
// (N20) The crops' canopy past the stalks (crop_shell.vert): lit as the stalks are (crop.frag: the sky, the sun with its
// shadow maps, the light through the leaves when it is behind them), its top a little rough (the ears' own grain, faded
// before it aliases), its edges by the faces' own slope. It rises out of the ground over the last 8 m of the stalks'
// reach (crop_shell.vert): nothing discarded nor dithered. Its grain a smooth noise (continuous slopes), each octave
// turned and offset: no grid of cells, no regular dots far away.
#include "common.glsl"
#include "atmosphere.glsl"
#include "lights.glsl"
#include "weather.glsl"
#include "vsm.glsl"
#include "crop.glsl"

layout(location = 0) in vec3 i_world;
layout(location = 1) in vec4 i_col;
layout(location = 2) flat in float i_far;
layout(location = 0) out vec4 o_color;

// a value noise with its slope (cubic: the slope continuous across the cells)
vec3 shell_noise(vec2 p) {
    vec2 i = floor(p), u = fract(p);
    uvec2 c = uvec2(ivec2(i) + 32768);
    vec4 v = vec4(uvec4(crop_h2(c), crop_h2(c + uvec2(1, 0)), crop_h2(c + uvec2(0, 1)), crop_h2(c + uvec2(1, 1))) >> 16u) / 65535.0;
    vec2 s = u * u * (3.0 - 2.0 * u), ds = 6.0 * u * (1.0 - u);
    float a = v.y - v.x, b = v.z - v.x, cc = v.x - v.y - v.z + v.w;
    return vec3(v.x + a * s.x + b * s.y + cc * s.x * s.y, ds * vec2(a + cc * s.y, b + cc * s.x));
}

void main() {
    FrameBuf f = FrameBuf(pc.frame);
    vec3 v = normalize(f.camera_pos.xyz - i_world);
    float dist = length(f.camera_pos.xyz - i_world);
    vec3 fn = normalize(cross(dFdx(i_world), dFdy(i_world)));
    if (fn.z < 0.0) fn = -fn;
    // the ears' grain: a smooth noise over ~6 cm and ~20 cm (turned, offset), its slope as the normal, faded by the
    // pixel's size before it aliases; the stand's patches of shade over ~1.7 m
    float px = length(fwidth(i_world.xy));
    float g1 = 1.0 - smoothstep(4.0, 12.0, px), g2 = 1.0 - smoothstep(1.5, 4.0, px);
    const mat2 RA = mat2(0.8, 0.6, -0.6, 0.8), RB = mat2(0.28, -0.96, 0.96, 0.28);
    vec3 n1 = shell_noise(RA * i_world.xy / 21.3 + vec2(3.7, 1.9));
    vec3 n2 = shell_noise(RB * i_world.xy / 6.1 + vec2(11.3, 7.1));
    vec3 n3 = shell_noise(RA * RB * i_world.xy / 170.0 + vec2(5.1, 2.3));
    vec2 grad = transpose(RA) * n1.yz * (0.9 * g1) + transpose(RB) * n2.yz * (0.7 * g2);
    vec3 n = normalize(mix(fn, vec3(0.0, 0.0, 1.0), 0.35) - vec3(grad, 0.0) * 0.6);
    // ((N21) a gust rolling over it: the ears bent downwind, the stems' paler side up)
    float gw = (pc.pad & 2u) != 0u ? 0.0 : crop_gust(f, i_world.xy);
    n = normalize(n + vec3(crop_wind_dir(f) * 0.35 * gw, 0.0));
    float var = 0.86 + 0.28 * n3.x; // (the stand's own patches of shade)
    vec3 base = i_col.rgb * var * (1.0 + 0.3 * gw);
    // (the canopy's top is ears over the stand's own shade, never a lit table: darker than a bare surface, its sides more;
    // seen down a corridor between the near rows it must match the stalks' tone, not shine through them)
    float ao = mix(0.45, 0.78, n.z);
    base *= 0.85;
    vec3 amb = f.sky_params.x > 0.0 ? sh_irradiance(f, n) / PI : vec3(0.0);
    vec3 lit = base * amb * ao;
    int sli = int(f.sun_radiance.w);
    if (sli >= 0) {
        GpuLight L = f.lights[sli];
        vec3 l = -L.direction;
        float nl = dot(n, l);
        float sh = 1.0;
        if ((f.gi_flags & GI_VSM) != 0u) sh = vsm_shadow(f, i_world, nl > 0.0 ? n : -n);
        float front = max(nl, 0.0), back = max(-dot(v, l), 0.0) * 0.35; // (the low sun behind the field: through its ears)
        vec3 hv = normalize(l + v);
        float spec = pow(max(dot(n, hv), 0.0), 16.0) * 0.04;
        lit += L.radiance * sh * (base / PI * (front + back) * ao + vec3(spec) * front);
    }
    if (f.sun_illuminance.w > 0.0) {
        vec4 ap = aerial_perspective(f, gl_FragCoord.xy * f.viewport.zw * 2.0 - 1.0, dist);
        lit = lit * ap.a + ap.rgb;
    }
    vec4 fg = fog_apply(f, gl_FragCoord.xy * f.viewport.zw * 2.0 - 1.0, -v, dist);
    lit = lit * fg.a + fg.rgb;
    o_color = vec4(min(lit * pre_exposure(f), vec3(60000.0)), 1.0);
    if ((f.gi_flags & GI_AA_WEIGHTED) != 0u) o_color = aa_encode(o_color.rgb);
}
