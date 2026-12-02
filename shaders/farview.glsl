// (Q21) The distant view (farview.c, notas-dev/visao-distante.md): the terrain's far shadow past the sun's virtual maps
// and the impostors' octahedral atlases. The frame's far_* fields (render_gpu.h GpuFrame) say what is on.
#ifndef FARVIEW_GLSL
#define FARVIEW_GLSL

#define FAR_SHADOW 1u    // far_u.x: the heightfield's horizon map is there (farshadow.comp)
#define FAR_IMP 2u       // ... the impostors are drawn (cull.comp swaps the far instances for their card)
#define FAR_FOG_SKY 4u   // ... the analytic fog's ambient light is the sky's horizon (weather.glsl fog_far_light)
#define FAR_SKY_OCC 8u   // (N24) the terrain's sky occlusion grid is there (farshadow.comp pass 1), far_g.w its strength
#define FARV_SKY_DIV 4u             // (farview.h) heightfield texels a sky texel
#define FARV_SKY_NEAR_CM 10000.0    // (farview.h) ... and this high over the ground the terrain hides nothing more

layout(buffer_reference, scalar, buffer_reference_align = 4) readonly buffer FarFloatBuf { float v[]; };
layout(buffer_reference, scalar, buffer_reference_align = 16) readonly buffer ImpTabBuf { uvec4 e[]; };

// --- The far shadow: per texel of the landscapes' heightfield (far_buf: the heights in cm, then per texel the steepest
// rise toward the sun as tan(angle) and its distance in m, two halves) ---

// The sun's share against one horizon word k (0: the rise nearer than the split, 1: past it), bilinear over its 4 texels
// (the rise and its distance interpolated, then the sun's disk once), raised by how far p stands over the ground there
float far_word_vis(FrameBuf f, uint a, uint res, vec2 fr, uint k, float dz) {
    UintBuf hz = UintBuf(addr_add(f.far_buf, res * res * 4u));
    vec2 h00 = unpackHalf2x16(hz.v[a * 2u + k]), h10 = unpackHalf2x16(hz.v[(a + 1u) * 2u + k]);
    vec2 h01 = unpackHalf2x16(hz.v[(a + res) * 2u + k]), h11 = unpackHalf2x16(hz.v[(a + res + 1u) * 2u + k]);
    vec2 hd = mix(mix(h00, h10, fr.x), mix(h01, h11, fr.x), fr.y);
    float d_cm = max(hd.y, 0.01) * 100.0;
    float t = hd.x - dz / d_cm;           // the horizon seen from p, not from the ground under it
    float w = 0.0047 + 0.5 * f.far_f.z / (d_cm + f.far_f.z); // the sun's radius, widened by a texel seen from there
    return clamp((f.far_g.y - atan(t)) / (2.0 * w) + 0.5, 0.0, 1.0);
}

// The terrain's shadow on the sun at p (1: lit; outside the heightfield, or off: 1). far_only: only what rises past the
// split (inside the sun's virtual maps, which draw the nearer terrain themselves)
float far_terrain_shadow(FrameBuf f, vec3 p, bool far_only) {
    if ((f.far_u.x & FAR_SHADOW) == 0u) return 1.0;
    uint res = f.far_u.w;
    vec2 g = (p.xy - f.far_f.xy) / f.far_f.z - 0.5;
    if (any(lessThan(g, vec2(0.0))) || any(greaterThanEqual(g, vec2(float(res - 1u))))) return 1.0;
    uvec2 i0 = uvec2(g);
    vec2 fr = g - vec2(i0);
    uint a = i0.y * res + i0.x;
    FarFloatBuf hb = FarFloatBuf(f.far_buf);
    float h = mix(mix(hb.v[a], hb.v[a + 1u], fr.x), mix(hb.v[a + res], hb.v[a + res + 1u], fr.x), fr.y);
    float dz = max(p.z - h, 0.0);
    float v = far_word_vis(f, a, res, fr, 1u, dz);
    if (!far_only) v = min(v, far_word_vis(f, a, res, fr, 0u, dz));
    return mix(1.0, v, f.far_g.x);
}

// --- (N24) The terrain's large-scale sky occlusion: after the horizon words, a byte per 4 x 4 heightfield texels ---

float far_sky_texel(UintBuf sb, uint i) { return float((sb.v[i >> 2u] >> ((i & 3u) * 8u)) & 255u) * (1.0 / 255.0); }

// The share of the sky's light that reaches p past the terrain around it (1: the whole sky; outside the heightfield, or
// off: 1): bilinear, toward 1 with p's height over the ground, at far_g.w's strength
float far_sky_vis(FrameBuf f, vec3 p) {
    if ((f.far_u.x & FAR_SKY_OCC) == 0u) return 1.0;
    uint res = f.far_u.w, sres = res / FARV_SKY_DIV;
    vec2 g = (p.xy - f.far_f.xy) / f.far_f.z - 0.5;
    if (any(lessThan(g, vec2(0.0))) || any(greaterThanEqual(g, vec2(float(res - 1u))))) return 1.0;
    vec2 s = clamp((g - 1.5) / float(FARV_SKY_DIV), vec2(0.0), vec2(float(sres - 1u)) - 0.001); // (a sky texel's center: hf 4 i + 1.5)
    uvec2 j = uvec2(s);
    vec2 t = s - vec2(j);
    UintBuf sb = UintBuf(addr_add(f.far_buf, res * res * 12u));
    uint b = j.y * sres + j.x;
    float v = mix(mix(far_sky_texel(sb, b), far_sky_texel(sb, b + 1u), t.x), mix(far_sky_texel(sb, b + sres), far_sky_texel(sb, b + sres + 1u), t.x), t.y);
    uvec2 i0 = uvec2(g);
    vec2 fr = g - vec2(i0);
    uint a = i0.y * res + i0.x;
    FarFloatBuf hb = FarFloatBuf(f.far_buf);
    float h = mix(mix(hb.v[a], hb.v[a + 1u], fr.x), mix(hb.v[a + res], hb.v[a + res + 1u], fr.x), fr.y);
    float up = clamp((p.z - h) / FARV_SKY_NEAR_CM, 0.0, 1.0);
    return 1.0 - (1.0 - v) * (1.0 - up) * f.far_g.w;
}

#endif
