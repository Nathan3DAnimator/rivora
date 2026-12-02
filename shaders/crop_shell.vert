#version 460
// (N20) The crops to the horizon (crops.c crops_draw_shell): past the stalks' reach, a field's canopy as a surface over
// its ground, a tile (32 x 32 cells, 8 m) a grid of 16 x 16 quads near (pc.pass 0) or 8 x 8 farther (1). Each vertex
// stands at the mean of the four cells around it: the crop's height for its kind and stage (crop.glsl) over the ground
// (the landscape, the cell's own height); where nothing stands it sinks under the ground (the ground's crop rows show:
// ground_field.glsl). A field's edge leans down over a grid step: its silhouette against the sky and the stubble.
// Over the last 8 m of the stalks' reach it rises out of the ground while they narrow to nothing (crop.vert): a geomorph,
// no dither (the user: no screen-door).
#include "common.glsl"
#include "ground_field.glsl"
#include "crop.glsl"

layout(location = 0) out vec3 o_world;
layout(location = 1) out vec4 o_col;   // rgb its color, a: the canopy's height (0-1 of the tallest, the light's depth)
layout(location = 2) flat out float o_far; // (the stalks' reach, cm: the shell fades in up to it, crop_shell.frag)
invariant gl_Position;

// the crop standing on the cell at c (cells of field fi): its height (cm; 0 none) and its color
float shell_cell(uvec2 w, bool lodge, out vec3 col, inout uint standing_kind) {
    col = vec3(0.0);
    if (w.x == GF_UNTOUCHED) return 0.0;
    uint stage = gf_stage(w.y), kind = (w.y >> 4u) & 15u;
    if (stage < 4u || stage > 6u) return 0.0; // (the canopy: shoots grown, growing, ripe; the stubble and weeds stay the ground's)
    col = crop_color(kind, stage, 0.85, 0.5);
    standing_kind = kind;
    return crop_height(kind, stage) * 0.92 * (lodge ? crop_lodge_tilt(gf_lay(w.y) & 3u).x : 1.0);
}

void main() {
    FrameBuf f = FrameBuf(pc.frame);
    CropTile T = CropTileBuf(pc.instances).t[gl_InstanceIndex];
    uint n = pc.pass == 0u ? 16u : 8u;
    uint vid = uint(gl_VertexIndex), quad = vid / 6u, k = vid % 6u;
    gl_Position = vec4(0.0, 0.0, -2.0, 1.0);
    if (quad >= n * n) return;
    uvec2 qi = uvec2(quad % n, quad / n);
    const uvec2 CORNER[6] = uvec2[6](uvec2(0, 0), uvec2(1, 0), uvec2(0, 1), uvec2(1, 0), uvec2(1, 1), uvec2(0, 1));
    uvec2 gi = qi + CORNER[k];
    float cs = T.o.z, step_ = 32.0 * cs / float(n);
    vec2 p = T.o.xy + vec2(gi) * step_;
    // the field and the four cells around the vertex
    UintBuf b = UintBuf(f.gf_buf);
    float h = 0.0, gh = 0.0;
    vec3 col = vec3(0.0);
    uint kind = 0u; // ((N29) the standing cells' kind: its edge)
    for (uint fi = 0u; fi < f.gf_count && fi < 4u; fi++) {
        vec4 fg = f.gf[fi];
        uvec4 fu = f.gf_u[fi];
        vec2 g = (p - fg.xy) * fg.w;
        if (g.x < 0.0 || g.y < 0.0 || g.x > float(fu.x) || g.y > float(fu.x)) continue;
        ivec2 c0 = ivec2(floor(g - 0.5));
        float nn = 0.0;
        for (int j = 0; j < 4; j++) {
            ivec2 c = c0 + ivec2(j & 1, j >> 1);
            vec3 cc;
            uvec2 w = gf_cell(b, fu, c);
            float hj = shell_cell(w, (f.gf_flags & GF_FLAG_LODGE) != 0u, cc, kind);
            gh += (w.x == GF_UNTOUCHED ? 0.0 : float(int(w.x << 16u) >> 16) * 0.05) * 0.25;
            h += hj * 0.25;
            if (hj > 0.0) col += cc, nn += 1.0;
        }
        col = nn > 0.0 ? col / nn : vec3(0.0);
        break;
    }
    // ((N29) the field's edge, the stalks' own profile (crop.glsl crop_edge): lower and (sparser) thinner toward the
    // ragged outline, down to nothing past it)
    if (T.edge_word != 0u && h > 0.0) {
        float s;
        vec3 q;
        if (crop_edge(T, kind, p, s, q)) h *= s < 0.0 ? 0.0 : mix(q.y * (1.0 - 0.5 * q.x), 1.0, s);
    }
    vec2 u = clamp((p - T.o.xy) / (32.0 * cs), 0.0, 1.0);
    float gz = mix(mix(T.z.x, T.z.y, u.x), mix(T.z.z, T.z.w, u.x), u.y) + gh;
    // its top's own roll (a long wave of heights: the stand isn't a table)
    float roll = sin(p.x * 0.0071 + p.y * 0.0043) * 0.06 + sin(p.x * 0.019 - p.y * 0.023) * 0.04;
    float rise = T.o.w > 0.0 ? smoothstep(T.o.w - 800.0, T.o.w, distance(p, f.camera_pos.xy)) : 1.0;
    float z = h > 4.0 ? gz - 4.0 + (h * (1.0 + roll) + 4.0) * rise : gz - 4.0;
    vec3 wp = vec3(p, z);
    o_world = wp;
    o_col = vec4(col, clamp(h / 220.0, 0.0, 1.0));
    o_far = T.o.w;
    gl_Position = f.view_proj * vec4(wp, 1.0);
}
