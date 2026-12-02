// (N6) The crops grown on the Ground Field (src/crops.c): a tile's draw (32 x 32 cells of 25 cm), its stalks made in
// crop.vert from each cell's stage and crop kind, lit in crop.frag. No entity per plant: the field's own cells are them.
#ifndef CROP_GLSL
#define CROP_GLSL
struct CropTile { // (crops.h CropGpuTile, 48 B)
    vec4 o;   // xy: the tile's corner (cm, world), z: a cell's side (cm), w: its LOD (0 near, 1 far)
    vec4 z;   // the landscape's height (cm) at its four corners (x0y0, x1y0, x0y1, x1y1)
    uint edge_word, param_word, pad0, pad1; // ((N29) the buffer's words: the tile's edge grid (0 none), the kinds' edge table)
};
layout(buffer_reference, scalar, buffer_reference_align = 16) readonly buffer CropTileBuf { CropTile t[]; };
#define CROP_SPC0 7u  // plants a cell near (112 a square meter: each with its leaves and ear, N19b)
#define CROP_SPC1 3u  // ... far
#define CROP_SEGS0 3u // segments a stalk near (the last one the ear when there is one)
#define CROP_SEGS1 2u
// the kinds (the cell's soil byte's high nibble: S2's Crop Types): 0 wheat, 1 barley, 2 corn, 3 canola, 4 grass
// a stage's height (cm) for a kind; 0: nothing standing
float crop_height(uint kind, uint stage) {
    float full = kind == 2u ? 220.0 : kind == 3u ? 130.0 : kind == 4u ? 45.0 : kind == 1u ? 80.0 : 95.0;
    return stage == 3u ? full * 0.03 : stage == 4u ? full * 0.18 : stage == 5u ? full * 0.62 : stage == 6u ? full
         : stage == 7u ? 12.0 : stage == 9u ? 32.0 : 0.0;
}
// S3 / N21: the height scale is shared by the stalks and the shell.
vec2 crop_lodge_tilt(uint level) {
    const vec2 tilt[4] = vec2[4](vec2(1, 0), vec2(0.819152, 0.573576),
                                  vec2(0.422618, 0.906308), vec2(0.087156, 0.996195));
    return tilt[level];
}

vec3 crop_lodge(vec3 p, vec3 base, vec2 fall, vec2 tilt) {
    vec3 d = p - base;
    float forward = dot(d.xy, fall);
    d.xy += fall * ((tilt.x - 1.0) * forward + tilt.y * d.z);
    d.z = max(2.5 * clamp(d.z * 0.1, 0.0, 1.0), tilt.x * d.z - tilt.y * forward);
    return base + d;
}

// its color (linear) along the stalk (t 0 root .. 1 tip) for a stage; r: the stalk's own variation
vec3 crop_color(uint kind, uint stage, float t, float r) {
    vec3 green = mix(vec3(0.030, 0.075, 0.012), vec3(0.060, 0.130, 0.022), t) * (0.8 + 0.4 * r);
    if (stage == 6u) { // ripe: gold (wheat, barley), dry brown (corn), dark (canola's pods), green (grass)
        vec3 ripe = kind == 2u ? vec3(0.30, 0.22, 0.10) : kind == 3u ? vec3(0.10, 0.09, 0.03) : kind == 4u ? vec3(0.07, 0.14, 0.03)
                  : kind == 1u ? vec3(0.42, 0.34, 0.15) : vec3(0.46, 0.33, 0.10);
        return mix(ripe * 0.75, ripe, t) * (0.85 + 0.3 * r);
    }
    if (stage == 5u && kind == 3u && t > 0.7) return vec3(0.55, 0.45, 0.02); // (canola in flower)
    if (stage == 7u) return vec3(0.30, 0.25, 0.13) * (0.8 + 0.4 * r); // stubble
    if (stage == 9u) return green * vec3(1.1, 1.0, 0.8);               // weeds
    return green;
}
// (N21) The gusts across a field: patches of stronger wind that travel downwind (~3 m/s), as the waves that roll over a
// wheat field; the stalks bend more in them (crop.vert) and the canopy past them shows them (crop_shell.frag: the stems'
// paler side, its top tilted). The wind's way: the clouds' (their offset grows along it), +x without clouds. 0-1
vec2 crop_wind_dir(FrameBuf f) {
    vec2 o = f.cloud1.xy;
    return dot(o, o) > 1.0 ? normalize(o) : vec2(1.0, 0.0);
}
uint crop_h2(uvec2 c) { uint h = c.x * 0x8da6b343u ^ c.y * 0xd8163841u; h ^= h >> 13u; return h * 0x5bd1e995u; }
float crop_vnoise(vec2 p) { // (an integer hash: the vertex shader runs it at each of a plant's vertices)
    vec2 i = floor(p), u = fract(p);
    u = u * u * (3.0 - 2.0 * u);
    uvec2 c = uvec2(ivec2(i));
    vec4 v = vec4(uvec4(crop_h2(c), crop_h2(c + uvec2(1, 0)), crop_h2(c + uvec2(0, 1)), crop_h2(c + uvec2(1, 1))) >> 16u) / 65535.0;
    return mix(mix(v.x, v.y, u.x), mix(v.z, v.w, u.x), u.y);
}
// the crops' time: the frame's, or the tests' pinned one (crops.c crops_set_clock: pc.pad bit 2, 1/64 s from bit 3; not
// in the shadow maps' draws, whose low bits are the level)
float crop_time(FrameBuf f) {
    return (pc.pad & 0x10004u) == 4u ? float((pc.pad >> 3u) & 0x1FFFu) / 64.0 : f.camera_pos.w;
}
float crop_gust(FrameBuf f, vec2 p) {
    vec2 d = crop_wind_dir(f);
    float t = crop_time(f), along = dot(p, d) - 300.0 * t, across = dot(p, vec2(-d.y, d.x));
    float n = crop_vnoise(vec2(along / 900.0, across / 1500.0)) * 0.65 + crop_vnoise(vec2(along / 330.0 + 7.0, across / 520.0 + 3.0)) * 0.35;
    return smoothstep(0.42, 0.85, n);
}
// (N29) The field's edge (crops.h "field's edge"; the stalks and the canopy past them the same function): at the world
// point p of the edge tile T, a kind's profile there: s (0 at the ragged outline .. 1 at width_cm in; below 0: past the
// outline, bare soil), q = (sparse, the height at the outline, weeds). false: no edge here (s = 1). The caller tests
// T.edge_word first (the field's inside: one word's test)
bool crop_edge(CropTile T, uint kind, vec2 p, out float s, out vec3 q) {
    s = 1.0, q = vec3(0.0, 1.0, 0.0);
    UintBuf w = UintBuf(pc.instances);
    uint at = T.param_word + kind * 8u; // (CropGpuEdge: width, 1 / width, sparse, height, weeds, jag, 1 / scale, octaves)
    float width = uintBitsToFloat(w.v[at]);
    if (width <= 0.0) return false;
    // the distance: the tile's 9 x 9 grid, a byte a corner, in 2 cm steps, bilinear
    vec2 g = clamp((p - T.o.xy) / (4.0 * T.o.z), 0.0, 8.0);
    uvec2 c = uvec2(min(g, vec2(7.0)));
    vec2 f = g - vec2(c);
    uint k = c.y * 9u + c.x;
    uvec4 ks = uvec4(k, k + 1u, k + 9u, k + 10u);
    vec4 b = vec4(uvec4((w.v[T.edge_word + (ks.x >> 2u)] >> ((ks.x & 3u) * 8u)) & 255u,
                        (w.v[T.edge_word + (ks.y >> 2u)] >> ((ks.y & 3u) * 8u)) & 255u,
                        (w.v[T.edge_word + (ks.z >> 2u)] >> ((ks.z & 3u) * 8u)) & 255u,
                        (w.v[T.edge_word + (ks.w >> 2u)] >> ((ks.w & 3u) * 8u)) & 255u));
    float d = 2.0 * mix(mix(b.x, b.y, f.x), mix(b.z, b.w, f.x), f.y);
    float jag = uintBitsToFloat(w.v[at + 5u]);
    if (d >= width + jag) return false; // (deeper than the outline can wander: nothing changes, no noise)
    // the ragged outline: each octave turned and offset (no lattice along the field's cells, no repeat)
    vec2 u = p * uintBitsToFloat(w.v[at + 6u]);
    float n = crop_vnoise(mat2(0.825336, 0.564642, -0.564642, 0.825336) * u + vec2(17.31, 5.77));
    if (uintBitsToFloat(w.v[at + 7u]) > 1.5)
        n = n * 0.68 + 0.32 * crop_vnoise(mat2(-0.504846, 0.863209, -0.863209, -0.504846) * u * 2.37 + vec2(3.13, 41.9));
    float dj = d - jag * n;
    float e = clamp(dj * uintBitsToFloat(w.v[at + 1u]), 0.0, 1.0);
    s = dj < 0.0 ? -1.0 : e * e * (3.0 - 2.0 * e);
    q = vec3(uintBitsToFloat(w.v[at + 2u]), uintBitsToFloat(w.v[at + 3u]), uintBitsToFloat(w.v[at + 4u]));
    return true;
}
#endif
