// The particles' sprites' shading (particle.frag, particle_point.frag): a soft or hard disc, a square or a material's
// texture; lit (a sphere's normal in the sun and the sky: smoke, dust) or glowing (emissive: fire, sparks, magic);
// blended over or added (premultiplied alpha). Pre-exposed like the main pass. Returns alpha -1 to discard.
#ifndef PARTICLES_FRAG_GLSL
#define PARTICLES_FRAG_GLSL
#define MAT_SET 1
#include "mat_common.glsl"
#include "vsm.glsl"     // (N22) the sun's virtual shadow maps (bindings 0, 51)
#include "atmosphere.glsl" // (weather.glsl reads it)
#include "weather.glsl" // (N22) the clouds' shadow, the Henyey-Greenstein phase
// (N22) the sprite's center (particle.frag sets it: flat, the same for its pixels; the points leave it unset: no shadow)
vec3 g_sprite_center = vec3(0.0);
bool g_sprite_has_center = false;
// The sun's shadow at a sprite's center: the finest map level holding it, one bilinear compare (the same texel for the
// sprite's pixels: a cache hit after the first), times the clouds' shadow
float sprite_sun_shadow(FrameBuf f, vec3 p, vec3 to_sun) {
    float vis = 1.0;
    if ((f.gi_flags & GI_VSM) != 0u) {
        uint levels = uint(f.vsm_params.x);
        for (uint l = 0u; l < levels; l++) {
            vec4 L = f.vsm_level[l];
            if (L.w == 0.0) continue;
            vec3 c = (f.vsm_mat[l] * vec4(p + to_sun * (L.y * 2.0), 1.0)).xyz;
            if (max(abs(c.x), abs(c.y)) >= L.x - 4.0 * L.y) continue;
            if (c.z < 1.0) vis = texture(u_vsm, vec4(c.xy / (2.0 * L.x) + 0.5, float(l), c.z - 0.5 * L.y / L.z));
            break;
        }
    }
    return vis * cloud_shadow(f, p);
}
// A sprite's pixel (particle.frag, particle_point.frag): uv in -1..1 over its quad, its color, its quad's axes
vec4 shade_sprite(vec2 i_uv, vec4 i_color, vec3 i_right, vec3 i_up, float frame) {
    FrameBuf f = FrameBuf(pc.frame);
    Emitter e = EmitterBuf(pc.instances).e;
    float r2 = dot(i_uv, i_uv);
    uint shape = uint(e.render_p.x);
    float alpha = i_color.a;
    vec3 base = i_color.rgb;
    if (shape == 0u) alpha *= pow(clamp(1.0 - r2, 0.0, 1.0), max(e.render_p.y, 0.05)); // soft disc
    else if (shape == 1u) { if (r2 > 1.0) return vec4(-1.0); } // hard disc
    else if (shape == 3u && e.render2.z > 0.5) { // a texture (a material's base color image)
        vec2 uv01 = i_uv * vec2(0.5, -0.5) + 0.5;
        uint ti = uint(e.render2.z) - 1u;
        vec4 t;
        if ((e.flags & PF_SUBUV) != 0u) { // a flipbook's cell (and the next one blended in)
            t = texture(u_mat_tex[nonuniformEXT(ti)], p_subuv_uv(e, uv01, frame));
            if ((e.flags & PF_SUBUV_BLEND) != 0u && fract(frame) > 0.01)
                t = mix(t, texture(u_mat_tex[nonuniformEXT(ti)], p_subuv_uv(e, uv01, frame + 1.0)), fract(frame));
        } else
            t = texture(u_mat_tex[nonuniformEXT(ti)], uv01);
        base *= t.rgb, alpha *= t.a;
    }
    if (shape != 1u && shape != 2u && r2 > 1.0 && shape != 3u) return vec4(-1.0);
    if (alpha < 0.002) return vec4(-1.0);
    vec3 rgb;
    if ((e.flags & PF_LIT) != 0u) { // a sphere's normal: lit from the side the sun is on, the sky all around
        vec3 n = normalize(i_right * i_uv.x + i_up * i_uv.y - f.camera_fwd.xyz * sqrt(max(1.0 - min(r2, 1.0), 0.0)));
        int sl = int(f.sun_radiance.w);
        vec3 light = f.sky_params.x > 0.0 ? sh_irradiance(f, n) / PI : vec3(0.0);
        if (sl >= 0) {
            GpuLight L = f.lights[sl];
            float wrap = max((dot(n, -L.direction) + 0.35) / 1.35, 0.0); // (light through the puff: a wrapped lambert)
            if ((e.flags & PF_SHADOWS) != 0u && g_sprite_has_center) {
                // (N22) dust, smoke: in the sun's and the clouds' shadow, and scattering forward (bright against the sun:
                // the Henyey-Greenstein phase, g 0.6, 1 where it is even); half its light the puff's wrapped side
                vec3 vd = normalize(g_sprite_center - f.camera_pos.xyz);
                float ph = hg_phase(0.6, dot(vd, -L.direction)) * (4.0 * PI);
                light += L.radiance * (0.5 * wrap + 0.5 * ph) / PI * sprite_sun_shadow(f, g_sprite_center, -L.direction);
            } else
                light += L.radiance * wrap / PI;
        }
        rgb = base * light + base * e.render_p.w;
    } else
        rgb = base * e.render_p.w; // glowing (nits)
    rgb = min(rgb * pre_exposure(f), vec3(60000.0));
    float a = alpha * e.render2.y;
    return (e.flags & PF_ADDITIVE) != 0u ? vec4(rgb * a, 0.0) : vec4(rgb * a, a);
}

#endif
