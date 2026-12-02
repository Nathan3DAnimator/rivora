// (N2) The Ground Field (src/ground_field.c): the soil's state under a landscape, drawn by mesh.frag on the landscape's
// chunk meshes (their slots' bits at the buffer's start) in every variant: plowed soil darker and rougher with its
// furrows' relief across their direction (an analytic normal, faded before it aliases), crop rows by the stage, the
// ruts' and loosened soil's height as a normal, wet soil darker and shinier, compacted soil smoother. An untouched cell
// changes nothing, so a tile's edge never shows. Cells: w0 = height (int16, 0.5 mm) | compaction << 16 | moisture << 24;
// w1 = type | stage << 8 | fertility << 16 | direction << 24 (0-255: 0 to pi). A tile: 32 x 32 cells.
#ifndef GROUND_FIELD_GLSL
#define GROUND_FIELD_GLSL

const uint GF_UNTOUCHED = 0xFFFFFFFFu;
const uint GF_FLAG_LODGE = 0x200u;
const uint GF_FLAG_STRAW = 0x400u;
uint gf_stage(uint w1) { return (w1 >> 8u) & 15u; }
uint gf_lay(uint w1) { return (w1 >> 12u) & 15u; }
float gf_straw_level(uvec2 w) { return gf_stage(w.y) == 7u ? float(gf_lay(w.y) & 7u) : 0.0; }

const uint GF_FLAG_DEFORM = 0x100u; // (N16) GpuFrame.gf_flags: a Deformable landscape's chunks follow the soil (ground_field.h)
const uvec2 GF_DEF = uvec2((100u << 16) | (60u << 24), 128u << 16); // (ground_field.h GF_DEF_*)

uvec2 gf_cell(UintBuf b, uvec4 fu, ivec2 c) {
    c = clamp(c, ivec2(0), ivec2(int(fu.x) - 1));
    uint t = b.v[fu.z + uint(c.y >> 5) * fu.y + uint(c.x >> 5)];
    if (t == 0u) return uvec2(GF_UNTOUCHED);
    uint w = fu.w + (t - 1u) * 2048u + (uint(c.y & 31) * 32u + uint(c.x & 31)) * 2u;
    return uvec2(b.v[w], b.v[w + 1u]);
}

// (farm: the rough soil) the micro relief (cm): ground_field.c ground_field_relief_cm's twin, the same lattice, hash and
// amplitudes (what the wheels feel is what is drawn); only on worked cells
uint gf_rel_hash(int x, int y) {
    uint h = uint(x) * 0x8da6b343u ^ uint(y) * 0xd8163841u;
    h ^= h >> 13u;
    h *= 0x5bd1e995u;
    h ^= h >> 15u;
    return h;
}
float gf_rel_noise(vec2 p) {
    vec2 fl = floor(p), u = p - fl;
    ivec2 i = ivec2(fl);
    float a = float(gf_rel_hash(i.x, i.y) & 0xFFFFu), b = float(gf_rel_hash(i.x + 1, i.y) & 0xFFFFu);
    float c = float(gf_rel_hash(i.x, i.y + 1) & 0xFFFFu), d = float(gf_rel_hash(i.x + 1, i.y + 1) & 0xFFFFu);
    u = u * u * (3.0 - 2.0 * u);
    return ((a + (b - a) * u.x) * (1.0 - u.y) + (c + (d - c) * u.x) * u.y) / 32767.5 - 1.0;
}
// (N17) the value noise with its slope: x the value (-1..1), yz its derivative by p
vec3 gf_noise_d(vec2 p) {
    vec2 fl = floor(p), u = p - fl, du = 6.0 * u * (1.0 - u);
    ivec2 i = ivec2(fl);
    float a = float(gf_rel_hash(i.x, i.y) & 0xFFFFu), b = float(gf_rel_hash(i.x + 1, i.y) & 0xFFFFu);
    float c = float(gf_rel_hash(i.x, i.y + 1) & 0xFFFFu), d = float(gf_rel_hash(i.x + 1, i.y + 1) & 0xFFFFu);
    u = u * u * (3.0 - 2.0 * u);
    return vec3(mix(mix(a, b, u.x), mix(c, d, u.x), u.y) / 32767.5 - 1.0,
                du.x * mix(b - a, d - c, u.y) / 32767.5, du.y * mix(c - a, d - b, u.x) / 32767.5);
}

// a cell's share of the relief: its noise's amplitude (cm) and the strength of its turned furrow slices (0-1: plowed,
// less where packed). 0: untouched or at the defaults
vec2 gf_cell_relief(uvec2 w) {
    if (w.x == GF_UNTOUCHED || (w.x == GF_DEF.x && (w.y & ~15u) == GF_DEF.y)) return vec2(0.0);
    const float AMP[10] = float[10](1.2, 3.6, 1.1, 0.9, 0.9, 0.9, 0.9, 1.0, 1.0, 1.3);
    const float SOIL[5] = float[5](1.0, 1.25, 0.6, 0.8, 1.1);
    uint stage = gf_stage(w.y), type = w.y & 15u;
    float comp = float((w.x >> 16) & 255u) / 255.0;
    float amp = AMP[min(stage, 9u)] * SOIL[min(type, 4u)] * (1.2 - 0.9 * comp);
    return vec2(amp, stage == 1u ? clamp(1.25 - 1.2 * comp, 0.0, 1.0) : 0.0);
}

// (N17) The plow's turned slices (the one function of the geometry, the wheels and the light): across the furrows every
// GF_LEIVA_P cm, leaning (a second harmonic), the rows bent by two noises and each slice higher or lower along its
// length, so no two stretches look alike. ground_field.c relief_parts is its twin
const float GF_LEIVA_P = 32.0, GF_LEIVA_CM = 1.7; // (about 4 cm from the furrow's bottom to the slice's top)
struct GfLeiva {
    float warp, amp;   // the rows' bend (cm) and the slice's height there (cm)
    vec2 dwarp, damp;  // their slopes by p
};
GfLeiva gf_leiva_at(vec2 p) {
    vec3 a = gf_noise_d(p / 70.0 + vec2(5.3, 1.7)), b = gf_noise_d(p / 23.0 + vec2(3.7, 9.1)), c = gf_noise_d(p / 45.0 + vec2(11.2, 4.4));
    return GfLeiva(6.0 * a.x + 2.2 * b.x, GF_LEIVA_CM * (0.8 + 0.4 * c.x),
                   a.yz * (6.0 / 70.0) + b.yz * (2.2 / 23.0), c.yz * (GF_LEIVA_CM * 0.4 / 45.0));
}
vec2 gf_across(uint w1) { // (a cell's unit vector across its furrows)
    float dir = float(w1 >> 24) / 255.0 * 3.14159265;
    return vec2(-sin(dir), cos(dir));
}
float gf_leiva_phase(vec2 p, vec2 ac, float warp) { return (dot(p, ac) + warp) * (6.2831853 / GF_LEIVA_P); }
float gf_leiva_prof(float ph) { return sin(ph) + 0.35 * sin(2.0 * ph); }

// The soil's surface over the landscape at p (world cm): its height and its micro relief, all bilinear between the four
// cells (ground_field.c ground_field_sample + the relief's twin); 0 outside the fields or untouched: on false.
// slices: the share of the plow's slices the grid at p draws (1: a near block's; 0: a coarser one, which would alias
// them: gf_deform_w)
float gf_surface(FrameBuf f, vec2 p, float slices, out bool on) {
    on = false;
    UintBuf b = UintBuf(f.gf_buf);
    for (uint k = 0u; k < f.gf_count && k < 4u; k++) {
        vec4 fg = f.gf[k];
        uvec4 fu = f.gf_u[k];
        vec2 g = (p - fg.xy) * fg.w;
        if (g.x < 0.0 || g.y < 0.0 || g.x >= float(fu.x) || g.y >= float(fu.x)) continue;
        g -= 0.5;
        ivec2 i0 = ivec2(floor(g));
        vec2 fr = g - vec2(i0);
        uvec2 c[4] = uvec2[4](gf_cell(b, fu, i0), gf_cell(b, fu, i0 + ivec2(1, 0)), gf_cell(b, fu, i0 + ivec2(0, 1)), gf_cell(b, fu, i0 + ivec2(1, 1)));
        vec4 wb = vec4((1.0 - fr.x) * (1.0 - fr.y), fr.x * (1.0 - fr.y), (1.0 - fr.x) * fr.y, fr.x * fr.y);
        float hc = 0.0;
        vec2 rel = vec2(0.0);
        vec4 sw = vec4(0.0); // (each cell's share of the slices)
        for (int j = 0; j < 4; j++) {
            uvec2 w = c[j].x == GF_UNTOUCHED ? GF_DEF : c[j];
            hc += wb[j] * float(int(w.x << 16) >> 16) * 0.05;
            vec2 r = gf_cell_relief(c[j]);
            rel += wb[j] * r;
            sw[j] = wb[j] * r.y;
        }
        on = true;
        if (rel.x == 0.0 && rel.y == 0.0) return hc;
        float n = gf_rel_noise(p / 25.0) * 0.7 + gf_rel_noise(p / 11.0 + vec2(17.0, 5.0)) * 0.3;
        float sl = 0.0;
        if (rel.y > 0.0 && slices > 0.0) {
            GfLeiva lv = gf_leiva_at(p);
            for (int j = 0; j < 4; j++)
                if (sw[j] > 0.0) sl += sw[j] * gf_leiva_prof(gf_leiva_phase(p, gf_across(c[j].y), lv.warp));
            sl *= lv.amp * slices;
        }
        return hc + n * rel.x + sl;
    }
    return 0.0;
}

// (N18) The cells' height alone at p (cm, bilinear: the ruts, the plow's lift), the relief water gathers on (water_sim.comp
// pass 0: the rain's surface follows it). False: outside the fields, or ground never worked nor sunk (as the landscape)
// hold: (cm) the water the furrows and the hollows there keep from running off (depression storage: the plow's slices most)
bool gf_height(FrameBuf f, vec2 p, out float hc, out float hold) {
    hc = 0.0, hold = 0.0;
    UintBuf b = UintBuf(f.gf_buf);
    for (uint k = 0u; k < f.gf_count && k < 4u; k++) {
        vec4 fg = f.gf[k];
        uvec4 fu = f.gf_u[k];
        vec2 g = (p - fg.xy) * fg.w;
        if (g.x < 0.0 || g.y < 0.0 || g.x >= float(fu.x) || g.y >= float(fu.x)) continue;
        g -= 0.5;
        ivec2 i0 = ivec2(floor(g));
        vec2 fr = g - vec2(i0);
        vec4 wb = vec4((1.0 - fr.x) * (1.0 - fr.y), fr.x * (1.0 - fr.y), (1.0 - fr.x) * fr.y, fr.x * fr.y);
        bool worked = false;
        for (int j = 0; j < 4; j++) {
            uvec2 c = gf_cell(b, fu, i0 + ivec2(j & 1, j >> 1));
            if (c.x == GF_UNTOUCHED) continue;
            float h = float(int(c.x << 16) >> 16) * 0.05;
            vec2 rel = gf_cell_relief(c);
            hc += wb[j] * h, hold += wb[j] * (0.05 * rel.x + 0.7 * rel.y);
            worked = worked || h != 0.0 || (gf_stage(c.y)) != 0u;
        }
        return worked;
    }
    return false;
}

// (N16) How much the drawn surface follows the soil at p: x the weight (0-1), y ((N17)) the share of it on a grid fine
// enough for the plow's slices (a near block's, ~13 cm): landscape_fine.inc fine_weight's twin. Each field's deform
// table right after its tile table: pw | ph << 16, a block's side (cm), flags (1: Deformable, all of it; 2: its grid
// draws the slices), the margin (cm), then a byte per block (the weight in 127ths, | 128 a near block). A vertex takes
// the least of its block's value and of the blocks' within the margin (each raised by its distance / the margin): a fine
// block meets a coarse neighbor undeformed, a near one meets a farther one without the slices
vec2 gf_dw_byte(UintBuf b, uint base, uint i) {
    uint v = (b.v[base + 4u + (i >> 2)] >> ((i & 3u) * 8u)) & 255u;
    float w = float(v & 127u) / 127.0;
    return vec2(w, (v & 128u) != 0u ? w : 0.0);
}
vec2 gf_deform_w(FrameBuf f, vec2 p) {
    UintBuf b = UintBuf(f.gf_buf);
    for (uint k = 0u; k < f.gf_count && k < 4u; k++) {
        vec4 fg = f.gf[k];
        uvec4 fu = f.gf_u[k];
        vec2 g = (p - fg.xy) * fg.w;
        if (g.x < 0.0 || g.y < 0.0 || g.x > float(fu.x) || g.y > float(fu.x)) continue;
        uint base = fu.z + fu.y * fu.y, dims = b.v[base];
        if ((b.v[base + 2u] & 1u) != 0u) return vec2(1.0, (b.v[base + 2u] & 2u) != 0u ? 1.0 : 0.0);
        uint pw = dims & 0xFFFFu, ph = dims >> 16;
        if (pw == 0u || ph == 0u) return vec2(0.0);
        float pc = uintBitsToFloat(b.v[base + 1u]), m = uintBitsToFloat(b.v[base + 3u]);
        vec2 q = p - fg.xy;
        ivec2 c = clamp(ivec2(floor(q / pc)), ivec2(0), ivec2(int(pw) - 1, int(ph) - 1));
        vec2 w = gf_dw_byte(b, base, uint(c.y) * pw + uint(c.x));
        if (w.x <= 0.0) return vec2(0.0);
        vec2 l = q - vec2(c) * pc;
        if (l.x >= m && l.y >= m && l.x <= pc - m && l.y <= pc - m) return w;
        for (int dy = -1; dy <= 1; dy++)
            for (int dx = -1; dx <= 1; dx++) {
                ivec2 n = c + ivec2(dx, dy);
                if ((dx == 0 && dy == 0) || n.x < 0 || n.y < 0 || n.x >= int(pw) || n.y >= int(ph)) continue;
                vec2 r0 = vec2(n) * pc;
                vec2 e = max(max(r0 - q, q - (r0 + pc)), vec2(0.0));
                float d = length(e);
                if (d >= m) continue;
                w = min(w, max(gf_dw_byte(b, base, uint(n.y) * pw + uint(n.x)), vec2(d / m)));
            }
        return w;
    }
    return vec2(0.0);
}

vec3 gf_soil(uint type) {
    return type == 1u ? vec3(0.150, 0.078, 0.048)  // clay
         : type == 2u ? vec3(0.300, 0.240, 0.160)  // sand
         : type == 3u ? vec3(0.048, 0.038, 0.030)  // peat
         : type == 4u ? vec3(0.180, 0.172, 0.160)  // gravel
                      : vec3(0.100, 0.068, 0.045); // loam
}

// --- (N17) the clods, the stones, the soil's patches of colour: the light's alone (a grid of 13 cm cannot draw them) ---

// How much of each size of clod a cell holds (x big, 8-12 cm; y middle, 4-6 cm; z crumbs, 2-3 cm): by its cultivation
// (plowed: big clods; harrowed: crumbs) and its soil (clay holds big ones, sand hardly any), less where packed
vec3 gf_cell_clods(uvec2 w) {
    uint stage = gf_stage(w.y), type = w.y & 15u;
    if (w.x == GF_UNTOUCHED || stage == 0u) return vec3(0.0);
    const vec3 ST[10] = vec3[10](vec3(0.0), vec3(1.0, 1.0, 0.55), vec3(0.0, 0.3, 1.0), vec3(0.0, 0.2, 0.8), vec3(0.0, 0.2, 0.7),
                                 vec3(0.0, 0.2, 0.6), vec3(0.0, 0.2, 0.6), vec3(0.15, 0.4, 0.7), vec3(0.0, 0.2, 0.5), vec3(0.0, 0.2, 0.5));
    const vec3 SOIL[5] = vec3[5](vec3(0.72, 0.9, 0.85), vec3(1.0, 1.0, 0.65), vec3(0.0, 0.05, 0.16), vec3(0.3, 0.75, 1.0), vec3(0.35, 0.8, 0.9));
    float comp = float((w.x >> 16) & 255u) / 255.0;
    return ST[min(stage, 9u)] * SOIL[min(type, 4u)] * clamp(1.0 - 1.2 * (comp - 0.4), 0.12, 1.0);
}

// One lattice of clods, its squares S cm a side, turned by rot (cos, sin; no two lattices aligned): at most one clod a
// square, wholly inside it (one hash a pixel), of its own size, place and slant; amount: how many and how high. The
// look: x how many there are, y the smallest radius (squares): High's fewer and smaller, cheaper to light. The
// highest over the lattices wins: hg its height (cm) and slope by p, top 1 on its middle .. 0 outside
void gf_clod(vec2 p, float S, vec2 rot, int seed, float amount, float fade, vec2 look, inout vec3 hg, inout float top) {
    vec2 q = vec2(rot.x * p.x + rot.y * p.y, rot.x * p.y - rot.y * p.x) / S;
    vec2 cell = floor(q);
    uint h = gf_rel_hash(int(cell.x) + seed, int(cell.y) - seed * 3);
    float here = clamp((look.x + 0.7 * amount - float(h & 255u) / 255.0) * 6.0, 0.0, 1.0); // (a clod there or not; no cut edge as amount changes)
    if (here <= 0.0) return;
    float r = mix(look.y, 0.435, float((h >> 8u) & 63u) / 63.0), m = (float(h >> 26u) / 63.0 - 0.5) * 0.9;
    vec2 jit = vec2(float((h >> 14u) & 63u), float((h >> 20u) & 63u)) / 63.0;
    vec2 d = (q - cell - (vec2(0.5) + (jit - 0.5) * max(1.0 - 2.3 * r, 0.0))) / r;
    float v = dot(d, d) + 2.0 * m * d.x * d.y;
    if (v >= 1.0) return;
    // (broken, not round: two flat sides cut off it, each where its own bits say; its top tilted)
    vec2 a = normalize(vec2(float((h >> 3u) & 31u), float((h >> 11u) & 31u)) - 15.4);
    vec2 c = vec2(-0.5 * a.x + 0.866 * a.y, -0.866 * a.x - 0.5 * a.y);
    float pa = max(dot(d, a), 0.0) * 1.28, pc = max(dot(d, c), 0.0) * 1.18;
    vec2 dv = 2.0 * (d + m * d.yx);
    if (pa * pa > v) v = pa * pa, dv = (2.56 * pa) * a;
    if (pc * pc > v) v = pc * pc, dv = (2.36 * pc) * c;
    if (v >= 1.0) return;
    vec2 t = vec2(-a.y, a.x) * 0.25;
    float H = r * S * 0.52 * min(amount * 1.4, 1.0) * here * fade, side = 1.0 - v * v, tilt = 1.0 + dot(d, t);
    float z = H * side * tilt; // (a flat top, steep sides)
    if (z <= hg.x) return;
    vec2 gq = H * (side * t - (2.0 * v * tilt) * dv) / (r * S);
    hg = vec3(z, rot.x * gq.x - rot.y * gq.y, rot.y * gq.x + rot.x * gq.y);
    top = (1.0 - v) * here * fade * (0.5 + float((h >> 8u) & 255u) / 255.0); // (each its own tone)
}
// a clod of S cm fades before the pixels (fw cm each) can no longer draw it
float gf_fade(float S, float fw) { return 1.0 - smoothstep(0.16, 0.36, fw / S); }

// (N18) how soft a soil is (the mud it makes wet): by its type, less where packed (dc: compaction over an untouched cell's)
float gf_softness(uint type, float dc) {
    const float SOFT[5] = float[5](1.0, 1.0, 0.3, 0.85, 0.2);
    return SOFT[min(type, 4u)] * (1.0 - 0.45 * dc);
}

// The pixel's soil over base, rough and n (world). dx, dy: the world position's derivatives (taken where the flow is
// uniform: this runs in a branch). open: the share of the sky and the sun's gloss the soil keeps (1 bare; under a stand,
// little: its albedo's shade alone left the gloss, which seen grazing along the rows lit pale dots at the stand's foot).
// (N18) What the rain's water needs of the relief here (water.glsl rain_soil): soil_w (halves, water.glsl g_soil) = the cells' height (cm), the micro
// relief drawn at the pixel (cm over it), its whole amplitude and the part too small for the pixel (cm); how much
// the ground here is worked or rutted (0: not the field's), its softness, how wet its moisture already darkened it
void gf_shade(FrameBuf f, uint mesh, vec3 wp, vec2 dx, vec2 dy, inout vec3 base, inout float rough, inout vec3 n, inout float open,
              inout uvec4 soil_w) {
    UintBuf b = UintBuf(f.gf_buf);
    if ((b.v[mesh >> 5] & (1u << (mesh & 31u))) == 0u) return; // (not a landscape's chunk)
    for (uint k = 0u; k < f.gf_count && k < 4u; k++) {
        vec4 fg = f.gf[k];
        uvec4 fu = f.gf_u[k];
        vec2 g = (wp.xy - fg.xy) * fg.w;
        if (g.x < 0.0 || g.y < 0.0 || g.x >= float(fu.x) || g.y >= float(fu.x)) continue;
        g -= 0.5;
        ivec2 i0 = ivec2(floor(g));
        vec2 fr = g - vec2(i0);
        uvec2 c[4] = uvec2[4](gf_cell(b, fu, i0), gf_cell(b, fu, i0 + ivec2(1, 0)), gf_cell(b, fu, i0 + ivec2(0, 1)), gf_cell(b, fu, i0 + ivec2(1, 1)));
        if (c[0].x == GF_UNTOUCHED && c[1].x == GF_UNTOUCHED && c[2].x == GF_UNTOUCHED && c[3].x == GF_UNTOUCHED) return; // (most of a landscape)
        vec4 wb = vec4((1.0 - fr.x) * (1.0 - fr.y), fr.x * (1.0 - fr.y), (1.0 - fr.x) * fr.y, fr.x * fr.y);
        float h[4], cp[4], ms[4], ft[4], cu[4];
        vec2 rel = vec2(0.0);
        vec3 clods = vec3(0.0);
        for (int j = 0; j < 4; j++) {
            uvec2 w = c[j].x == GF_UNTOUCHED ? GF_DEF : c[j];
            h[j] = float(int(w.x << 16) >> 16) * 0.05;
            cp[j] = float((w.x >> 16) & 255u) / 255.0, ms[j] = float(w.x >> 24) / 255.0, ft[j] = float((w.y >> 16) & 255u) / 255.0;
            cu[j] = (gf_stage(w.y)) != 0u ? 1.0 : 0.0;
            rel += wb[j] * gf_cell_relief(c[j]);
            clods += wb[j] * gf_cell_clods(c[j]);
        }
        float comp = dot(wb, vec4(cp[0], cp[1], cp[2], cp[3])), moist = dot(wb, vec4(ms[0], ms[1], ms[2], ms[3]));
        float fert = dot(wb, vec4(ft[0], ft[1], ft[2], ft[3])), cult = dot(wb, vec4(cu[0], cu[1], cu[2], cu[3]));
        uvec2 near = c[(fr.x >= 0.5 ? 1 : 0) + (fr.y >= 0.5 ? 2 : 0)];
        near = near.x == GF_UNTOUCHED ? GF_DEF : near;
        uint stage = gf_stage(near.y), type = near.y & 15u; // ((N6) the high nibble: the crop's kind)
        uint detail = f.gf_flags & 7u;                          // ((N17) the preset: ground_field_set_quality)
        // a pixel's side on the ground (cm): the long one weighs more (seen grazing), not alone (the TSR resolves part)
        float lx = length(dx), ly = length(dy), foot = mix(min(lx, ly), max(lx, ly), 0.6);
        // the cells' height: its slope (cm per cm)
        vec2 grad = vec2(mix(h[1] - h[0], h[3] - h[2], fr.y), mix(h[2] - h[0], h[3] - h[1], fr.x)) * fg.w;
        // ((N17) the micro relief's noise: the geometry's two octaves, their slope here (the fine blocks' vertex normals
        // are the landscape's own))
        float relz = 0.0; // (its height, -1..1 of it: the hollows darker)
        vec3 n11 = vec3(0.0);
        if (rel.x > 0.0) {
            float f0 = gf_fade(25.0, foot), f1 = gf_fade(11.0, foot);
            if (f0 > 0.0) {
                vec3 a = gf_noise_d(wp.xy / 25.0);
                grad += a.yz * (rel.x * 0.7 / 25.0 * f0), relz += 0.7 * a.x * f0;
            }
            if (f1 > 0.0) {
                n11 = gf_noise_d(wp.xy / 11.0 + vec2(17.0, 5.0));
                grad += n11.yz * (rel.x * 0.3 / 11.0 * f1), relz += 0.3 * n11.x * f1;
            }
        }
        float shade = 1.0;
        // ((N17) the plow's turned slices: the geometry's own function, its slope)
        float sl_fade = gf_fade(GF_LEIVA_P * 0.75, foot);
        float slice_cm = 0.0; // ((N18) their height here)
        if (rel.y > 0.0) {
            float trough = 0.0;
            if (sl_fade > 0.0) {
                GfLeiva lv = gf_leiva_at(wp.xy);
                vec2 ac = gf_across(near.y);
                float ph = gf_leiva_phase(wp.xy, ac, lv.warp), prof = gf_leiva_prof(ph);
                grad += ((ac + lv.dwarp) * (lv.amp * (cos(ph) + 0.7 * cos(2.0 * ph)) * (2.0 * PI / GF_LEIVA_P)) + lv.damp * prof) * rel.y * sl_fade;
                trough = clamp(-prof * (lv.amp / GF_LEIVA_CM), 0.0, 1.0);
                slice_cm = prof * lv.amp * rel.y * sl_fade;
            }
            shade *= 1.0 - rel.y * mix(0.06, 0.24 * trough * trough, sl_fade); // (far, their mean shade)
        }
        vec3 crop = vec3(0.0);
        float crop_w = 0.0;
        if (stage != 0u && cult > 0.0) {
            float ang = float(near.y >> 24) / 255.0 * PI;
            vec2 d = vec2(cos(ang), sin(ang)), p = vec2(-d.y, d.x);
            // the harrow's fine lines and the seeder's rows (spacing and depth, cm); the plow's are the slices above
            float P = stage == 2u ? 14.0 : 75.0;
            float A = stage == 2u ? 0.8 : stage == 7u ? 1.5 : stage >= 8u ? 0.6 : 3.0; // ((S1) mulched, weedy: almost flat)
            float s = dot(wp.xy, p);
            float fw = (abs(dot(dx, p)) + abs(dot(dy, p))) / P;
            float fade = (1.0 - smoothstep(0.2, 0.45, fw)) * cult;
            if (stage != 1u) {
                // ((N17) never ruled lines: each bends and fades along itself)
                float bend = gf_rel_noise(wp.xy / 55.0 + vec2(2.9, 13.1));
                float uneven = stage == 2u ? 0.35 + 0.65 * (0.5 + 0.5 * gf_rel_noise(wp.xy / 37.0 + vec2(8.1, 2.3))) : 0.85;
                float ph = (s + bend * (stage == 2u ? 5.0 : 3.0)) / P * 2.0 * PI;
                grad += p * (A * 0.5 * sin(ph) * 2.0 * PI / P) * fade * uneven;
                float trough = 0.5 + 0.5 * cos(ph);
                shade *= mix(1.0, mix(1.0, stage == 2u ? 0.9 : 0.74, trough), fade * uneven);
            }
            // the crop on its rows (sprouted, growing, ripe; the stubble once harvested), the ridge's top at fract = 0.5
            if (stage >= 4u && stage <= 7u) {
                float cov = stage == 4u ? 0.18 : stage == 5u ? 0.5 : stage == 6u ? 0.8 : 0.35;
                crop = stage == 6u ? vec3(0.33, 0.25, 0.07) : stage == 7u ? vec3(0.28, 0.23, 0.12) : vec3(0.035, 0.11, 0.02);
                float dd = abs(fract(s / P) - 0.5);
                float m = 1.0 - smoothstep(cov * 0.5 - 0.06, cov * 0.5 + 0.06, dd);
                crop_w = mix(cov, m, fade / max(cult, 1e-3)) * cult;
            } else if (stage == 8u) { // (S1) mulched: chopped straw over it all
                crop = vec3(0.30, 0.26, 0.15), crop_w = 0.8 * cult;
            } else if (stage == 9u) { // (S1) weedy: green patches (a value noise over 40 cm)
                vec2 q = wp.xy / 40.0, qi = floor(q), qf = q - qi;
                qf = qf * qf * (3.0 - 2.0 * qf);
                float h00 = fract(sin(dot(qi, vec2(127.1, 311.7))) * 43758.5), h10 = fract(sin(dot(qi + vec2(1, 0), vec2(127.1, 311.7))) * 43758.5);
                float h01 = fract(sin(dot(qi + vec2(0, 1), vec2(127.1, 311.7))) * 43758.5), h11 = fract(sin(dot(qi + vec2(1, 1), vec2(127.1, 311.7))) * 43758.5);
                float nz = mix(mix(h00, h10, qf.x), mix(h01, h11, qf.x), qf.y);
                crop = vec3(0.05, 0.13, 0.03), crop_w = smoothstep(0.35, 0.65, nz) * 0.9 * cult;
            }
        }
        // ((N17) the patches: damper and drier stretches of a few meters, browner and greyer ones (two noises on turned
        // lattices); only on worked cells, so an untouched one changes nothing
        vec2 mq = vec2(0.80 * wp.x + 0.60 * wp.y, 0.80 * wp.y - 0.60 * wp.x);
        float m0 = gf_rel_noise(mq / 260.0 + vec2(4.7, 8.2)), m1 = gf_rel_noise(vec2(0.28 * mq.x - 0.96 * mq.y, 0.96 * mq.x + 0.28 * mq.y) / 83.0);
        float damp = m0 * 0.65 + m1 * 0.35;
        float wet = clamp((moist - 60.0 / 255.0) / (1.0 - 60.0 / 255.0), 0.0, 1.0), dry = clamp((60.0 / 255.0 - moist) / (60.0 / 255.0), 0.0, 1.0);
        // ((N17) the clods: lattices of their own sizes over an outline bent by a noise; wet soil slumps them)
        vec3 hg = vec3(0.0); // (the winner's height and slope)
        float top = 0.0, seen = 0.0, stone = 0.0, stone_v = 0.0;
        clods *= 1.0 - 0.45 * wet;
        if (detail >= 1u && cult > 0.0 && max(clods.x, max(clods.y, clods.z)) > 0.01 && foot < 13.0 * 0.36) {
            // (Epic: the outlines broken by one noise bending the lookup, at 4 cm; its value alone: a value noise's slope
            // shows its lattice, and gathered the crumbs into rosettes)
            vec2 q = wp.xy;
            if (detail >= 3u && foot < 2.4) q += vec2(1.7, -1.3) * gf_rel_noise(vec2(0.28 * wp.x + 0.96 * wp.y, 0.28 * wp.y - 0.96 * wp.x) / 4.3) * gf_fade(7.0, foot);
            // (clumps: stretches thick with big clods beside others broken fine; the patches' 83 cm noise: no more hashes)
            float clump = smoothstep(-0.45, 0.45, m1);
            bool harrowed = clods.z > clods.x * 1.3; // (before the clumps: High draws the crumbs where they are the main grain)
            clods.xy *= (0.3 + 1.05 * clump);
            vec2 look = detail >= 3u ? vec2(0.36, 0.25) : vec2(0.25, 0.2);
            float f0 = gf_fade(13.0, foot), f1 = gf_fade(7.0, foot), f2 = gf_fade(3.4, foot);
            if (clods.x > 0.01 && f0 > 0.0) gf_clod(q, 13.0, vec2(0.934, 0.358), 11, clods.x, f0, look, hg, top);
            if (detail >= 4u && clods.x > 0.01 && f0 > 0.0) gf_clod(q + vec2(5.7, 3.1), 10.5, vec2(-0.342, 0.940), 23, clods.x * 0.8, f0, look, hg, top);
            if (clods.y > 0.01 && f1 > 0.0) gf_clod(q, 7.0, vec2(0.454, 0.891), 37, clods.y, f1, look, hg, top);
            // (the crumbs lie on the clods' faces too: added over them, not the highest of them: their faces grainy)
            vec3 cg = vec3(0.0);
            float ct = 0.0;
            if ((detail >= 3u || (detail == 2u && harrowed)) && clods.z > 0.01 && f2 > 0.0) gf_clod(q, 3.4, vec2(-0.809, 0.588), 53, clods.z, f2, look, cg, ct);
            grad += hg.yz + cg.yz * 0.55;
            top = max(top, ct * (hg.x > 0.0 ? 0.5 : 0.8));
            seen = f1 * min(max(clods.y, clods.z) * 1.4, 1.0);
        }
        // ((N17) the rare stones: a hash a 50 cm square, ~3% (gravel: more) hold one, 3-6 cm of radius)
        if (detail >= 2u && cult > 0.0 && foot < 3.0) {
            vec2 sq = wp.xy / 50.0, sc = floor(sq);
            uint hs = gf_rel_hash(int(sc.x) + 977, int(sc.y) - 311);
            if (float(hs & 1023u) < (type == 4u ? 190.0 : 31.0)) {
                float r = 3.0 + 3.0 * float((hs >> 10u) & 63u) / 63.0;
                vec2 at = vec2(float((hs >> 16u) & 127u), float((hs >> 23u) & 127u)) / 127.0 * (50.0 - 16.0) + 8.0;
                vec2 dd = (sq - sc) * 50.0 - at;
                dd += vec2(gf_rel_noise(wp.xy / 3.1 + vec2(7.0, 3.0)), gf_rel_noise(wp.xy / 3.1 + vec2(23.0, 41.0))) * r * 0.22;
                float m = (float(hs >> 30u) - 1.5) * 0.3;
                float v = (dot(dd, dd) + 2.0 * m * dd.x * dd.y) / (r * r);
                if (v < 1.0) {
                    float sf = gf_fade(r * 1.6, foot) * cult;
                    stone = smoothstep(0.0, 0.25, 1.0 - v) * sf, stone_v = float((hs >> 5u) & 31u) / 31.0;
                    grad = mix(grad, -0.7 / r * (dd + m * dd.yx) * min(1.0 / sqrt(max(1.0 - v, 0.15)), 2.0), stone);
                }
            }
        }
        // the soil turned up: its own color (fertile soil darker), rough, in the furrows' shade
        float wc = cult * 0.92;
        vec3 soil = gf_soil(type) * mix(1.15, 0.8, fert);
        soil *= (1.0 - 0.13 * damp) * mix(vec3(1.0), vec3(1.07, 1.0, 0.92), clamp(m1 * 1.3, -1.0, 1.0));
        base = mix(base, soil, wc) * mix(1.0, shade, cult);
        rough = mix(rough, 0.97, wc);
        // ((N17) the clods' tops dry out paler, the crevices between them and the hollows darker: both fade to their mean)
        base *= 1.0 + cult * (seen * (min(top * 1.5, 1.0) * 0.34 - 0.13) + clamp(relz, -1.0, 1.0) * min(rel.x * 0.07, 0.2));
        // compacted (a wheel's track): smoother, a little darker; both against an untouched cell's
        float dc = max(comp - 100.0 / 255.0, 0.0) / (1.0 - 100.0 / 255.0);
        base *= 1.0 - 0.18 * dc, rough = mix(rough, rough * 0.78, dc);
        // wet: darker, shinier when soaked (mud, more in the hollows); dry: paler
        float mud = clamp(wet * (1.0 + 0.35 * damp - 0.3 * clamp(relz + top, -1.0, 1.0)), 0.0, 1.0);
        base *= mix(1.0, 0.42, wet) * mix(1.0, 1.15, dry);
        float softness = gf_softness(type, dc), hollow = clamp(0.5 - 0.7 * clamp(relz + top, -1.0, 1.0), 0.0, 1.0);
        rough = mix(rough, mix(0.55, 0.3, softness * hollow), mud * mud * 0.85); // (soaked mud: a sheen, not a mirror; the puddles are water.c's. (N18) Soft soil's mud smoother, in its hollows most)
        // (the stones: paler, greyer, each its own)
        base = mix(base, mix(vec3(0.17, 0.145, 0.115), vec3(0.31, 0.29, 0.25), stone_v) * mix(1.0, 0.6, wet), stone);
        rough = mix(rough, 0.8, stone);
        // ((N19) the canopy's shade on the soil under it: a ripe stand's foot is dark, the corridors between its rows too
        // (they showed pale, seen along the rows from the field's edge); shoots and stubble hardly shade it)
        float canopy = (stage == 6u ? 0.8 : stage == 5u ? 0.7 : stage == 4u ? 0.2 : stage == 7u ? 0.15 : stage == 9u ? 0.3 : 0.0) * cult;
        // (the crop's rows painted on the ground stand for it where no stalk is drawn: near, under the stalks (crops.c, 45 m)
        // only their shaded soil shows between them, not the rows' sunlit colour)
        float near_w = smoothstep(1500.0, 3500.0, distance(wp, f.camera_pos.xyz));
        if (stage >= 4u && stage <= 6u) crop_w *= near_w;
        // (full under the stand's edge too: its feet splay half a cell past the last cells' centers, where cult is 0.5)
        float under = min(canopy * 2.0, 1.0) * (1.0 - crop_w);
        open = 1.0 - 0.92 * under;
        base = mix(base * (1.0 - 0.85 * canopy), crop, crop_w);
        rough = mix(rough, 0.75, crop_w);
        // The windrow profile comes from the brush's four neighboring levels, shared with the color.
        if (stage == 7u && (gf_lay(c[0].y | c[1].y | c[2].y | c[3].y) & 7u) != 0u) {
            vec4 straw = vec4(gf_straw_level(c[0]), gf_straw_level(c[1]), gf_straw_level(c[2]), gf_straw_level(c[3]));
            float cover = min(dot(wb, straw) / 3.0, 1.0);
            base = mix(base, vec3(0.65, 0.48, 0.23) * (0.91 + 0.15 * m1 + 0.07 * m0), cover);
            rough = mix(rough, 0.94, cover);
            open *= 1.0 - cover;
            vec2 ridge = vec2(mix(straw.y - straw.x, straw.w - straw.z, fr.y),
                              mix(straw.z - straw.x, straw.w - straw.y, fr.x));
            grad = mix(grad, grad * 0.2 + ridge * (5.0 * fg.w) * gf_fade(90.0, foot), cover);
        }

        // ((N18) for the rain's water: the relief the pixel sits in. The ground it fills: worked cells, and ruts on any)
#ifdef W_SOIL_WATER // (mesh.frag, after water.glsl: false in the set made while no field was rained on)
        if (W_SOIL_WATER && detail >= 1u && f.water[95].x > 0.5) { // (only while it rains: water.c)
#else
        if (false) {
#endif
            float lev = dot(wb, vec4(h[0], h[1], h[2], h[3]));
            float f0 = gf_fade(25.0, foot), f1 = gf_fade(11.0, foot);
            soil_w = uvec4(packHalf2x16(vec2(lev, relz * rel.x + slice_cm + (hg.x + stone * 2.0) * cult)),
                           packHalf2x16(vec2(0.15 + rel.x * 0.6 + rel.y * GF_LEIVA_CM * 1.2,
                                             rel.x * (0.42 * (1.0 - f0) + 0.18 * (1.0 - f1)) + rel.y * GF_LEIVA_CM * (1.0 - sl_fade))),
                           packHalf2x16(vec2(max(cult, clamp(-lev / 1.5, 0.0, 1.0)), softness)), packHalf2x16(vec2(wet, 0.0)));
        }
        // the relief as the normal (z = h(x, y): its normal (-hx, -hy, 1), bent from the mesh's)
        float gl = length(grad);
        grad /= max(1.0, sqrt(0.4 + gl * gl * 0.85)); // (soft: a steep slope eases toward ~47 degrees, none cut flat)
        n = normalize(n - vec3(grad, 0.0) * max(n.z, 0.2));
        vec3 vv = normalize(f.camera_pos.xyz - wp);
        if (dot(n, vv) < 0.05) n = normalize(n + vv * (0.05 - dot(n, vv))); // (never turned from the view)
        return;
    }
}

#endif
