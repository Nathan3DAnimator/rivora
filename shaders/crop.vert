#version 460
// (N6) The crops (crops.c): a tile's stalks from gl_VertexIndex (a stalk: its segments, 6 vertices each, a ribbon facing
// the camera) and gl_InstanceIndex (the tile). Each cell's stage and kind (ground_field.glsl) say what stands there:
// nothing (raw, plowed, mulched), shoots, a green stalk, a ripe one with its ear, stubble, weeds. Along the seeder's rows,
// a little lean and size of its own, bent by the wind toward its top. pc.pass: the LOD (fewer, wider stalks far away);
// pc.pad bit 0: count them (the tests: pc.vertices' two counters, all and the tall ones)
#include "common.glsl"
#include "ground_field.glsl"
#include "crop.glsl"

layout(location = 0) out vec3 o_world;
layout(location = 1) out vec3 o_normal;
layout(location = 2) out vec4 o_col; // rgb its color, a: its own shade (the canopy's, darker at its foot)
layout(location = 3) flat out uint o_part; // ((N19b) 0 culm, 1 leaf, 2 ear, 3 awns: crop.frag draws the ear's spikelets, the awns' lines)
layout(location = 4) out vec2 o_uv;        // (across 0-1, along 0-1)
invariant gl_Position;

bool shadow_pass(uint pad) { return (pad & 0x10000u) != 0u; } // ((N19) into the sun's shadow maps)
uint crop_hash(uint x) {
    x ^= x >> 16, x *= 0x7feb352du, x ^= x >> 15, x *= 0x846ca68bu, x ^= x >> 16;
    return x;
}

void main() {
    FrameBuf f = FrameBuf(pc.frame);
    CropTile T = CropTileBuf(pc.instances).t[gl_InstanceIndex];
    bool near = pc.pass != 1u, whole = pc.pass == 0u; // ((N19b) pass 0 the whole plant, 2 its culm and ear (8-18 m), 1 far)
    // ((N19b, the shadow maps take the far shape; the user: solid, no dither) the whole plant 11 quads (culm 3, leaves 2 + 1, the ear 2 shaped, 3 awns as thin
    // opaque ribbons); the middle ones 5 (culm 2, the ear 2, (T2) the dry tuft at its foot); far 4 (culm 2, the ear 1, the tuft)
    uint spc = near ? CROP_SPC0 : CROP_SPC1, nq = whole ? 11u : near ? 5u : 4u;
    // (the shadow maps: the culm alone (the ear is under their texel); Epic's sparse one a plant a cell, wider: crops.c)
    if (shadow_pass(pc.pad)) spc = (pc.pad & 0x20000u) != 0u ? 1u : CROP_SPC1, nq = 2u;
    uint vps = nq * 6u;
    uint vid = uint(gl_VertexIndex), stalk = vid / vps, k = vid % vps, part = k / 6u, q = k % 6u;
    uint cell = stalk / spc, si = stalk % spc;
    gl_Position = vec4(0.0, 0.0, -2.0, 1.0);
    if (cell >= 1024u) return;
    float cs = T.o.z;
    ivec2 cij = ivec2(int(cell & 31u), int(cell >> 5u));
    vec2 cw = T.o.xy + (vec2(cij) + 0.5) * cs;
    // the cell in its field
    UintBuf b = UintBuf(f.gf_buf);
    uvec2 w = uvec2(GF_UNTOUCHED);
    for (uint fi = 0u; fi < f.gf_count && fi < 4u; fi++) {
        vec4 fg = f.gf[fi];
        uvec4 fu = f.gf_u[fi];
        vec2 g = (cw - fg.xy) * fg.w;
        if (g.x < 0.0 || g.y < 0.0 || g.x >= float(fu.x) || g.y >= float(fu.x)) continue;
        w = gf_cell(b, fu, ivec2(g));
        break;
    }
    if (w.x == GF_UNTOUCHED) return;
    uint stage = gf_stage(w.y), kind = (w.y >> 4u) & 15u;
    uint lay = gf_lay(w.y);
    uint lodge = (f.gf_flags & GF_FLAG_LODGE) != 0u && ((stage >= 4u && stage <= 6u) || stage == 9u) ? lay & 3u : 0u;
    uint straw = stage == 7u && (f.gf_flags & GF_FLAG_STRAW) != 0u && !shadow_pass(pc.pad) ? lay & 7u : 0u;
    if (stage == 7u && part >= (whole ? 3u : 2u)) return;
    float h = crop_height(kind, stage);
    if (h <= 0.0) return;
    // the stalk's own dice: by its cell in the world and its number (the same every frame)
    ivec2 gc = ivec2(floor(cw / cs));
    uint hs = crop_hash(uint(gc.x) * 73856093u ^ uint(gc.y) * 19349663u ^ (si + 1u) * 83492791u);
    vec4 r = vec4(float(hs & 255u), float((hs >> 8u) & 255u), float((hs >> 16u) & 255u), float(hs >> 24u)) / 255.0;
    if (stage == 9u && r.z > 0.4) return; // (weeds: patchy)
    // ((N20) over the last 8 m of their reach the far stalks narrow to nothing as the canopy rises out of the ground under
    // them (crop_shell.vert): a morph, no plant cut off nor dithered)
    float keep = 1.0;
    if (!near && !shadow_pass(pc.pad) && T.o.w > 0.0) {
        keep = 1.0 - smoothstep(T.o.w - 800.0, T.o.w, distance(cw, f.camera_pos.xy));
        if (keep <= 0.01) return;
    }
    vec2 pos = cw + (r.xy - 0.5) * cs;
    if (stage != 9u && straw == 0u) { // along the seeder's rows (18 cm apart, across the furrows' direction)
        float ang = float(w.y >> 24u) / 255.0 * PI;
        vec2 p = vec2(-sin(ang), cos(ang));
        float s = dot(pos, p);
        // ((T2) each plant its own pull toward its row: pulled all alike (85%) the corridors between the rows showed,
        // seen along them from the field's edge, the lit soil through them: a regular row of pale teeth at its foot)
        pos += p * ((round(s / 18.0) * 18.0 - s) * (0.1 + 0.45 * fract(r.w * 57.3 + r.y * 11.7)));
    }
    h *= 0.8 + 0.4 * r.z;
    // ((N29) the field's edge: by each plant's own dice (not by pixel), some gone, some weeds, all lower toward the ragged
    // outline, none past it; the standing stages only. The shadow maps' draws take the same: the shadow matches)
    if (T.edge_word != 0u && stage >= 3u && stage <= 6u) {
        float s;
        vec3 q; // (sparse, the height at the outline, weeds)
        if (crop_edge(T, kind, pos, s, q)) {
            if (s < 0.0) return;
            uint he = crop_hash(hs ^ 0x9e3779b9u);
            vec3 dice = vec3(float(he & 1023u), float((he >> 10u) & 1023u), float((he >> 20u) & 1023u)) / 1024.0;
            if (dice.x < q.x * (1.0 - s)) return;
            if (dice.y < q.z * (1.0 - s)) {
                stage = 9u;
                h = crop_height(kind, stage) * (0.8 + 0.4 * r.z) * (0.5 + 0.5 * dice.z);
            }
            h *= mix(q.y, 1.0, s);
        }
    }
    // the ground under it: the landscape (the tile's corners) and, where the landscape's mesh follows the soil (N16), what
    // mesh.vert adds to it there; sunk 2.5 cm, so no foot floats over a clod or between the mesh's vertices
    vec2 u = clamp((pos - T.o.xy) / (32.0 * cs), 0.0, 1.0);
    float gz = mix(mix(T.z.x, T.z.y, u.x), mix(T.z.z, T.z.w, u.x), u.y) - 2.5;
    if ((f.gf_flags & GF_FLAG_DEFORM) != 0u) {
        vec2 dw = gf_deform_w(f, pos);
        bool on;
        if (dw.x > 0.0) gz += dw.x * gf_surface(f, pos, dw.y / dw.x, on);
    }
    // Lay straw in the existing stubble slots, grouped along the swath with a different
    // length, angle, height and arc for each strand. Use continuous ribbons.
    if (straw != 0u) {
        uint segments = whole ? 3u : 2u;
        float ang = float(w.y >> 24u) * (PI / 255.0) + ((lay & 8u) != 0u ? 0.5 * PI : 0.0);
        ang += (r.w - 0.5) * 1.05 + float(si & 1u) * PI;
        vec2 dir = vec2(cos(ang), sin(ang));
        float len = mix(22.0, 64.0, r.x), height = float(straw) * 5.0;
        bool end = q == 1u || q == 2u || q == 4u;
        float t = float(part + (end ? 1u : 0u)) / float(segments);
        float arc = 4.0 * t * (1.0 - t);
        vec3 wp = vec3(pos + dir * (len * (t - 0.5)), gz + 3.0 + height * (0.24 + 0.54 * r.z + 0.22 * arc));
        vec3 tangent = vec3(dir, height * 0.88 * (1.0 - 2.0 * t) / len);
        vec3 v = view_ortho(f) ? -f.camera_fwd.xyz : normalize(f.camera_pos.xyz - wp);
        vec3 side_dir = cross(tangent, v);
        side_dir *= inversesqrt(max(dot(side_dir, side_dir), 1e-8));
        float side = q == 0u || q == 1u || q == 3u ? -0.5 : 0.5;
        wp += side_dir * side * mix(0.62, 1.15, r.y) * mix(1.0, 0.35, t) * keep;
        if ((pc.pad & 1u) != 0u && k == 0u) atomicAdd(UintBuf(pc.vertices).v[0], 1u);
        o_world = wp;
        o_normal = normalize(vec3(0, 0, 1) + cross(side_dir, tangent) * 0.4);
        o_uv = vec2(side + 0.5, t);
        o_col = vec4(vec3(0.57, 0.40, 0.16) * mix(0.68, 1.18, r.y), mix(0.68, 1.0, r.z));
        o_part = 0u;
        gl_Position = f.view_proj * vec4(wp, 1.0);
        return;
    }
    // its shape: a lean of its own, the wind's bend growing with the height squared (gusts by place and time)
    float tm = crop_time(f), phase = dot(pos, vec2(0.0021, 0.0017));
    // ((N21) the gusts travel across the field: a stalk in one bends downwind, more, its flutter faster)
    float gw = (pc.pad & 2u) != 0u ? 0.0 : crop_gust(f, pos);
    float gust = 0.6 + 0.4 * sin(tm * 0.7 + phase * 0.3);
    vec2 lean = (vec2(r.w, r.x) - 0.5) * 0.25;
    vec2 wd2 = crop_wind_dir(f);
    vec2 wind = vec2(sin(tm * (1.9 + gw) + phase + r.w * 0.6), cos(tm * 1.4 + phase * 1.3) * 0.5) * 0.18 * gust + wd2 * (0.12 * gust + 0.45 * gw);
    bool tip_end = q == 1u || q == 2u || q == 4u;
    float side = q == 0u || q == 1u || q == 3u ? -1.0 : 1.0;
    vec3 base = vec3(pos, gz);
    vec2 bend = (lean + wind * (h / 100.0)) * h;
    // ((N19) into the sun's shadow maps, pc.pad bit 16: the ribbons facing the sun, not the camera)
    bool shadow = (pc.pad & 0x10000u) != 0u;
    int sli = int(f.sun_radiance.w);
    if (shadow && sli < 0) return;
    // what this plant is: a blade (shoots, stubble, weeds, grass: the culm's quads, no leaf, ear nor awns), a cereal (its
    // culm, leaves, the ear and, wheat and barley, its awns), corn (thick, big leaves), canola (leaves, no ear)
    bool blade = stage == 3u || stage == 4u || stage == 7u || stage == 9u || kind == 4u;
    bool cereal = !blade && (kind == 0u || kind == 1u), ripe = stage == 6u, heading = stage == 5u || stage == 6u;
    uint ncul = whole ? 3u : 2u;
    uint what = part < ncul ? 0u : whole ? (part < 6u ? 1u : part < 8u ? 2u : 3u) : part + 1u < nq ? 2u : 4u;
    if (what == 4u && (shadow_pass(pc.pad) || !(cereal && heading))) return;
    if (blade && what != 0u) return;
    if (what == 2u && !(heading && (cereal || kind == 2u))) return;
    if (what == 3u && (!(heading && cereal) || (pc.pad & 0x40000u) != 0u)) return;
    // the culm's curve (the wind's bend growing with the height squared) and its tip's way
    vec3 top = base + vec3(bend, h);
    vec3 tdir = normalize(vec3(bend * 2.0, h) + vec3(0.0, 0.0, 1e-3));
    // ((T3) the ear's own way: tilted by its own dice off the culm's tip, then bowing under its weight in its upper half
    // when ripe (barley more); e0 its lower half's way, e1 its upper's)
    vec2 tilt = (vec2(fract(r.x * 91.7 + r.w * 3.9), fract(r.y * 67.3 + r.z * 8.1)) - 0.5) * 0.9;
    float bow = ripe ? (kind == 1u ? 1.3 : 0.35 + 0.6 * fract(r.z * 23.9 + r.x * 5.7)) : 0.12;
    vec3 e0 = normalize(tdir + vec3(tilt + wd2 * (ripe ? 0.25 : 0.06), 0.0));
    vec3 e1 = normalize(e0 + vec3(normalize(tilt + wd2 * 0.4 + vec2(1e-3, 0.0)) * bow * 0.8, -bow * 0.75));
    vec3 a, bb, sd = vec3(1.0, 0.0, 0.0), along = vec3(0.0);
    o_uv = vec2(0.0);
    float w0, w1, t;
    vec3 V = shadow ? -f.lights[sli].direction : view_ortho(f) ? -f.camera_fwd.xyz : normalize(f.camera_pos.xyz - base);
    if (what == 0u) { // the culm (or the blade): its segments along the curve, thin
        uint seg = part;
        float tt0 = float(seg) / float(ncul), tt1 = float(seg + 1u) / float(ncul);
        a = base + vec3(bend * tt0 * tt0, h * tt0), bb = base + vec3(bend * tt1 * tt1, h * tt1);
        float cw = kind == 2u ? 2.2 : kind == 3u ? 0.6 : 0.32;
        w0 = blade ? mix(1.2, 0.3, tt0) : cw * mix(1.15, 0.85, tt0), w1 = blade ? mix(1.2, 0.3, tt1) : cw * mix(1.15, 0.85, tt1);
        t = tip_end ? tt1 : tt0;
        if (seg == 0u && !blade && kind != 2u) { // ((T2) a cereal's foot: the tillers splaying from the crown, each foot
            // off its culm by its own way and thicker (never narrower than above it): the lowest culms cross and close the
            // soil behind them, with no pale slivers standing between them
            a.xy += (vec2(fract(r.x * 71.3 + r.z * 5.1), fract(r.y * 39.1 + r.w * 9.7)) - 0.5) * 9.0;
            if (!shadow_pass(pc.pad)) // (the shadow maps keep it thin: widened there, the foot went black)
                w0 *= (near ? 1.2 : 1.5) + (near ? 0.6 : 1.5) * fract(r.z * 31.7 + r.x * 3.3);
        }
    } else if (what == 1u) { // a leaf from a node, out and drooping (more when dry), its blade flat and wide at its foot
        uint li = part - 3u; // (3 and 4: the first leaf in two halves; 5: the second leaf)
        bool second = li == 2u;
        float tn = second ? 0.58 : 0.32, s0 = second ? 0.0 : (li == 0u ? 0.0 : 0.5), s1 = second ? 1.0 : (li == 0u ? 0.5 : 1.0);
        vec3 node = base + vec3(bend * tn * tn, h * tn);
        float ang = r.w * 6.2831853 + (second ? 2.4 : 0.0);
        vec2 dh = vec2(cos(ang), sin(ang));
        float len = (kind == 2u ? 60.0 : kind == 3u ? 12.0 : kind == 1u ? 16.0 : 18.0) * (0.8 + 0.4 * r.x) * (second ? 0.8 : 1.0) * (ripe ? 0.85 : 1.0);
        float droop = ripe ? 1.25 : 0.8;
        vec3 l0 = node + vec3(dh * len * s0, len * (0.45 * s0 - 0.5 * droop * s0 * s0));
        vec3 l1 = node + vec3(dh * len * s1, len * (0.45 * s1 - 0.5 * droop * s1 * s1));
        l0.xy += wind * len * 0.3 * s0 * s0, l1.xy += wind * len * 0.3 * s1 * s1; // (the blade flutters toward its tip)
        a = l0, bb = l1;
        float lw = kind == 2u ? 7.0 : kind == 3u ? 2.2 : 1.2;
        w0 = lw * (1.0 - 0.85 * s0), w1 = lw * (1.0 - 0.85 * s1);
        t = mix(tn, tn + 0.25, tip_end ? s1 : s0);
        sd = normalize(vec3(-dh.y, dh.x, 0.0)); // (the blade's own breadth: across its way, flat)
    } else if (what == 2u) { // the ear on the culm's tip, nodding when ripe (barley more): its outline by its geometry, two
        // quads swelling in the middle and narrowing at the top (opaque: nothing cut out by a pattern)
        float el = kind == 2u ? 22.0 : kind == 1u ? 8.5 : 10.5;
        el *= 0.85 + 0.3 * fract(r.w * 43.1 + r.y * 6.7);
        vec3 em = top + e0 * el * 0.5, et = em + e1 * el * 0.5;
        uint eh = near ? part - (whole ? 6u : 2u) : 0u; // (0 the lower half, 1 the upper; far: one quad)
        float s0 = near ? 0.5 * float(eh) : 0.0, s1 = near ? s0 + 0.5 : 1.0;
        a = !near || eh == 0u ? top : em, bb = !near || eh == 1u ? et : em;
        if (near && (eh == 0u) == tip_end) along = normalize(e0 + e1); // (the bend's own vertices: both halves meet)
        float ew = kind == 2u ? 3.2 : 1.7;
        if (!near) ew *= 1.6;
        float sw0 = near ? (eh == 0u ? 0.35 : 1.15) : 0.9, sw1 = near ? (eh == 0u ? 1.15 : 0.04) : 0.12; // (a spindle: to a point)
        w0 = ew * sw0, w1 = ew * sw1;
        t = 1.0;
        o_uv = vec2(0.0, near ? mix(s0, s1, tip_end ? 1.0 : 0.0) : (tip_end ? 1.0 : 0.0));
    } else if (what == 4u) { // ((T2) the middle and far ones' tillers and dry lower leaves: a short blade out of the foot,
        // leaning its own way; with them the soil hardly shows through the stand's lowest part)
        vec2 d = vec2(fract(r.y * 53.7 + r.x * 7.3), fract(r.z * 47.9 + r.w * 3.7)) - 0.5;
        a = base + vec3(d * 8.0, 0.0);
        bb = a + vec3(d.yx * 16.0 + wind * 3.0, h * (0.14 + 0.2 * fract(r.w * 19.3 + r.y * 2.9)));
        w0 = 2.6, w1 = 0.8;
        t = tip_end ? 0.2 : 0.0;
    } else { // the awns: three thin opaque ribbons out of the ear's upper half, fanning (wheat ~7 cm, barley ~13); at
        // least half a pixel wide: they stay, thinner, far
        float el = (kind == 1u ? 8.5 : 10.5) * (0.85 + 0.3 * fract(r.w * 43.1 + r.y * 6.7)), al = kind == 1u ? 13.0 : 7.0;
        float ai = float(part - 8u) - 1.0; // (-1, 0, 1)
        vec3 fan = cross(e1, V);
        fan = dot(fan, fan) > 1e-8 ? normalize(fan) : f.camera_right.xyz;
        a = top + e0 * el * 0.5 + e1 * el * (0.12 + 0.14 * ai * ai) + fan * ai * 0.35;
        bb = a + normalize(e1 + fan * ai * 0.32 + vec3(0.0, 0.0, 0.25)) * al * (0.85 + 0.15 * r.y);
        w0 = 0.16, w1 = 0.08;
        t = 1.0;
    }
    float standing_height = h;
    if (lodge != 0u) {
        vec2 tilt = crop_lodge_tilt(lodge);
        float ang = float(w.y >> 24u) * (PI / 255.0) + float(lay >> 2u) * (0.5 * PI) + (r.y - 0.5) * (2.0 * PI / 9.0);
        vec2 fall = vec2(cos(ang), sin(ang));
        a = crop_lodge(a, base, fall, tilt);
        bb = crop_lodge(bb, base, fall, tilt);
        along = vec3(0.0);
        if (what == 1u) sd = normalize(crop_lodge(base + sd, base, fall, tilt) - base);
        standing_height *= tilt.x;
    }
    vec3 wp = tip_end ? bb : a;
    vec3 Td = normalize(bb - a + vec3(0.0, 0.0, 1e-4));
    if (!shadow && !view_ortho(f)) V = normalize(f.camera_pos.xyz - wp);
    if (what != 1u) { // (a ribbon facing the viewer: the culm, the ear, the awns)
        sd = cross(dot(along, along) > 0.0 ? along : Td, V);
        sd = dot(sd, sd) > 1e-8 ? normalize(sd) : f.camera_right.xyz;
    }
    float wd = tip_end ? w1 : w0;
    if (!near && what == 0u) wd *= 1.9; // (fewer plants far: each one covers more)
    wd *= keep; // ((N20) narrowing to nothing as the canopy rises)
    float dist = max(dot(wp - f.camera_pos.xyz, f.camera_fwd.xyz), 1.0);
    float px = view_ortho(f) ? 2.0 * f.camera_up.w * f.camera_right.w * f.viewport.z : 2.0 * dist * f.camera_fwd.w * f.viewport.z;
    float ew = shadow ? wd * ((pc.pad & 0x20000u) != 0u ? 3.6 : 1.4) : max(wd, px * (what == 1u || what == 3u ? 0.5 : 0.7) * keep);
    wp += sd * (0.5 * ew * side);
    o_uv = vec2(side * 0.5 + 0.5, what == 2u ? o_uv.y : tip_end ? 1.0 : 0.0);
    if (shadow) { // its depth into a virtual shadow map level (render.c VSM_PASS, as cloth.vert's)
        uint lv = pc.pad & 0xFFu;
        vec3 l = (f.vsm_mat[lv] * vec4(wp, 1.0)).xyz;
        vec4 jr = f.vsm_job[lv];
        gl_Position = vec4((l.xy - jr.xy) * jr.zw - 1.0, l.z, 1.0);
        return;
    }
    if ((pc.pad & 1u) != 0u && k == 0u) { // (the tests: the stalks standing, the tall ones)
        atomicAdd(UintBuf(pc.vertices).v[0], 1u);
        if (standing_height > 40.0) atomicAdd(UintBuf(pc.vertices).v[1], 1u);
    }
    vec3 n = what == 1u ? normalize(cross(Td, sd)) : normalize(cross(sd, Td));
    if (dot(n, V) < 0.0) n = -n;
    o_normal = normalize(mix(n, vec3(0.0, 0.0, 1.0), what == 1u ? 0.15 : 0.35));
    // ((T3) the ear round: its edges' normals turned out to the sides, lit as a spindle, not a flat card)
    if (what == 2u) o_normal = normalize(o_normal * 0.6 + sd * side * 0.8);
    o_world = wp;
    o_part = what == 4u ? 0u : what; // (the tuft lit as the culms)
    // ((N19) the canopy's own shade: the deeper and the denser the stand, the darker toward its foot, darkest where the
    // culm meets the ground; shoots, stubble and weeds stand apart and keep most of the sky)
    float dense = stage == 6u ? 0.78 : stage == 5u ? 0.7 : stage == 4u ? 0.25 : stage == 7u ? 0.3 : stage == 9u ? 0.35 : 0.15;
    dense *= kind == 4u ? 0.8 : kind == 2u ? 0.9 : 1.0;
    // ((T2) 0.35 at the foot itself: darker than that, its end read as a cut against the soil)
    float ao = mix(0.35, mix(max(1.0 - dense, 0.28), 1.0, smoothstep(0.0, 0.85, t)), smoothstep(0.0, 0.08, t));
    if (what == 4u) ao = tip_end ? 0.6 : 0.35;
    // ((N19b) each plant its own: a tone, a few late (greener) ones among the ripe, the dry leaves duller, the ear paler)
    vec3 col = crop_color(kind, stage, what == 4u ? 0.6 : min(t, 1.0), r.y); // (the tuft: dry straw, not the root's)
    if (ripe && fract(r.x * 13.7 + r.z * 3.1) > 0.86) col = mix(col, vec3(0.20, 0.20, 0.06), 0.45);
    // ((T3) the ears read against what is behind them: paler than the straw, the leaves darker and browner, the culm a
    // little darker, most just under its ear (the ear's shade on its neck))
    if (what == 1u || what == 4u) col *= ripe ? vec3(0.66, 0.57, 0.47) : vec3(0.82, 0.92, 0.78);
    if (what == 0u && ripe && cereal) col *= 0.9 - 0.2 * smoothstep(0.7, 1.0, t);
    if (what == 2u) col *= ripe ? vec3(1.28, 1.2, 1.12) * (0.82 + 0.32 * fract(r.y * 29.3 + r.x * 11.1)) : vec3(1.2, 1.18, 1.0);
    if (what == 3u) col *= ripe ? vec3(1.3, 1.26, 1.15) : vec3(1.1);
    o_col = vec4(col * (0.9 + 0.2 * fract(r.w * 31.0)), ao);
    gl_Position = f.view_proj * vec4(wp, 1.0);
}
