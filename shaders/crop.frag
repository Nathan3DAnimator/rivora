#version 460
// (N6) The crops' light (crop.vert): the sky, the sun with its shadow maps, the light through the thin leaves when it is
// behind them, darker toward the root (the canopy's own shade); the air and the fog over it, as the meshes'.
// (N19b) Each part its own: the ear's spikelets along its shaped outline (its outline is crop.vert's geometry),
// the awns thin opaque ribbons, the leaves and the awns letting more light through than the culm, a faint waxy sheen at
// grazing angles. Nothing is discarded nor dithered (the user: no screen-door): every part is solid; the grains' rows fade
// out when smaller than a pixel.
#include "common.glsl"
#include "atmosphere.glsl"
#include "lights.glsl"
#include "weather.glsl"
#include "vsm.glsl"

layout(location = 0) in vec3 i_world;
layout(location = 1) in vec3 i_normal;
layout(location = 2) in vec4 i_col;
layout(location = 3) flat in uint i_part;
layout(location = 4) in vec2 i_uv;
layout(location = 0) out vec4 o_color;

void main() {
    FrameBuf f = FrameBuf(pc.frame);
    vec3 base = i_col.rgb;
    float grain = 1.0;
    if (i_part == 2u) { // the ear: its spikelets in a herringbone (alternating sides, slanting up to the edges), a dark
        // seam between each pair and down its middle, filtered away below a pixel
        float x = i_uv.x - 0.5, ry = i_uv.y * 5.0 - abs(x) * 1.5 + (x > 0.0 ? 0.5 : 0.0), row = fract(ry);
        float vis = 1.0 - smoothstep(0.35, 0.75, fwidth(i_uv.y * 5.0) + fwidth(x) * 1.5); // (not ry's: it steps at the middle)
        float g = 0.6 + 0.65 * smoothstep(0.05, 0.45, row) * (1.0 - smoothstep(0.7, 1.0, row));
        g *= 1.0 - 0.28 * (1.0 - smoothstep(0.03, 0.14, abs(x)));
        grain = mix(0.97, g, vis);
        grain *= 0.78 + 0.34 * smoothstep(0.0, 0.7, i_uv.y); // (its foot in the stand's shade, its tip in the light)
    } else if (i_part == 3u) {
        base *= 1.08;
    }
    vec3 v = normalize(f.camera_pos.xyz - i_world);
    vec3 n = normalize(i_normal);
    float ao = i_col.a; // ((N19) deep in the crop: less sky, by the stand's density: crop.vert)
    base *= grain;
    vec3 amb = f.sky_params.x > 0.0 ? sh_irradiance(f, n) / PI : vec3(0.0);
    vec3 lit = base * amb * ao;
    int sli = int(f.sun_radiance.w);
    if (sli >= 0) {
        GpuLight L = f.lights[sli];
        vec3 l = -L.direction;
        float nl = dot(n, l);
        float sh = 1.0;
        if ((f.gi_flags & GI_VSM) != 0u) sh = vsm_shadow(f, i_world, nl > 0.0 ? n : -n);
        // the sun behind the thin parts: through them (the leaves and the awns most), warmer and more saturated
        float thin = i_part == 1u ? 0.9 : i_part == 3u ? 1.0 : i_part == 2u ? 0.55 : 0.35;
        float back = pow(max(-dot(v, l), 0.0), 2.0) * thin;
        vec3 trans = base * vec3(1.15, 1.05, 0.7);
        float front = max(nl, 0.0);
        // a faint wax: a soft highlight and a little more at grazing angles
        vec3 h = normalize(l + v);
        float fres = pow(1.0 - max(dot(n, v), 0.0), 5.0);
        float spec = (pow(max(dot(n, h), 0.0), 40.0) * 0.1 + fres * 0.04) * front;
        lit += L.radiance * sh * (base / PI * front * mix(0.55, 1.0, ao) + trans / PI * back * mix(0.4, 1.0, ao) + vec3(spec));
    }
    float dist = length(f.camera_pos.xyz - i_world);
    if (f.sun_illuminance.w > 0.0) {
        vec4 ap = aerial_perspective(f, gl_FragCoord.xy * f.viewport.zw * 2.0 - 1.0, dist);
        lit = lit * ap.a + ap.rgb;
    }
    vec4 fg = fog_apply(f, gl_FragCoord.xy * f.viewport.zw * 2.0 - 1.0, -v, dist);
    lit = lit * fg.a + fg.rgb;
    o_color = vec4(min(lit * pre_exposure(f), vec3(60000.0)), 1.0);
    if ((f.gi_flags & GI_AA_WEIGHTED) != 0u) o_color = aa_encode(o_color.rgb);
}
