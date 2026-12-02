// Crops on the GPU (N6): crops.h.
#include "crops.h"

#include <math.h>
#include <stdio.h>
#include <string.h>
#include <stdlib.h>

#include "ecs.h"
#include "ground_field.h"
#include "landscape.h"
#include "platform.h"
#include "vkctx.h"
#include "vsm.h"

#define CROP_MAX_TILES 2048u
#define CROP_MAX_SHELL 4096u // ((N20) the canopy's tiles past the stalks)
#define SHELL_Q0 16u          // (its grid a tile: 16 x 16 quads near, 8 x 8 past SHELL_LOD_CM)
#define SHELL_Q1 8u
#define SHELL_LOD_CM 12000.0f
#define CROP_SHELL_ON 1 // ((N20) the canopy by the presets: Medium 150 m .. Epic 400 m; approved by the Lead from farm_crop_far.png)
#define SPC0 7u  // ((N19b) plants a cell near: each one 8 quads, crop.vert)
#define SPC1 3u
#define VPS0 (11u * 6u)
#define VPS1 (4u * 6u)        // ((T2) the culm in 2, the ear, the dry tuft at its foot)
#define VPSM (5u * 6u)        // ((N19b) the middle ones: the culm in 2 and the ear in 2 (near density), (T2) the tuft)
#define CROP_CLOSE_CM 600.0f  // ((N19b) the whole plant (leaves, awns) within it

// (N29) a slot's buffers: [tiles x capacity][the kinds' edge table][the edge grids] (crops.h CropGpuTile)
#define EDGE_TABLE_BYTES (CROP_EDGE_KINDS * sizeof(CropGpuEdge))
#define EDGE_BUF_BYTES(cap) ((cap) * sizeof(CropGpuTile) + EDGE_TABLE_BYTES + (size_t)CROP_EDGE_GRIDS * GF_EDGE_BYTES)
#define EDGE_BINS 256u // (the grids' distance cut when more tiles than CROP_EDGE_GRIDS have one)

#define EK CROP_EDGE_DEFAULT
#define EK4 EK, EK, EK, EK
static const CropEdge k_edges[CROP_EDGE_KINDS] = { EK4, EK4, EK4, EK4 };
static CropEdge g_edges[CROP_EDGE_KINDS] = { EK4, EK4, EK4, EK4 }; // (kept until shutdown: a plugin sets them at its start)
#undef EK4
#undef EK

static struct {
    bool no_edge;        // ((N29) crops_set_edge_draw(false): every tile's edge_word 0)
    float edge_octaves;  // (1 Low, 2 Medium up; 0: no preset yet = 2)
    VkCtx* vk;
    GpuBuf list[RE_FRAMES_IN_FLIGHT];  // the tiles (near first, then far)
    GpuBuf count[RE_FRAMES_IN_FLIGHT]; // the stalks counted (crops_count)
    uint32_t n0[RE_FRAMES_IN_FLIGHT], n1[RE_FRAMES_IN_FLIGHT], nc[RE_FRAMES_IN_FLIGHT]; // ((N19b) nc: the closest of the near ones)
    bool counting[RE_FRAMES_IN_FLIGHT];
    float near_cm, far_cm;
    bool off, count_on, no_gusts; // ((N21) no_gusts: the tests' measure, pc.pad bit 1)
    bool no_awns;                  // (the tests' measure: pc.pad bit 18)
    uint32_t clock_bits;           // (the tests' pinned time: pc.pad bit 2, in 1/64 s from bit 3; 0: the frame's)
    // (N19) the crops' shadow in the sun's maps: the near tiles within shadow_cm, their LOD 1 stalks, into the levels below
    // shadow_levels (the preset's; 0: none); this frame's near tiles' box (the levels' dirty rectangle: the wind moves them)
    float shadow_cm;
    uint32_t shadow_levels, ns[RE_FRAMES_IN_FLIGHT];
    bool shadow_half; // (High: one stalk in two into the maps, twice as wide: pc.pad bit 17)
    // (N20) the canopy as a surface past the stalks, to shell_cm (the preset's; 0: none): its tiles (near ones first)
    GpuBuf shell[RE_FRAMES_IN_FLIGHT];
    uint32_t s0[RE_FRAMES_IN_FLIGHT], s1[RE_FRAMES_IN_FLIGHT];
    float shell_cm;
    GroundCropTile shell_scratch[CROP_MAX_SHELL];
    GroundCropTile scratch[CROP_MAX_TILES];
    CropStats st;
} C = { .near_cm = 1800.0f, .far_cm = 4500.0f }; // ((N19) the shadows off until a preset turns them on: crops_set_quality)

const CropStats* crops_stats(void) { return &C.st; }
static float edge_clamp(float v, float a, float b) { return fminf(fmaxf(v, a), b); } // (a NaN: the low bound)
bool crops_set_edge(uint32_t kind, const CropEdge* e) {
    if (kind >= CROP_EDGE_KINDS || !e) return false;
    CropEdge c;
    c.width_cm = edge_clamp(e->width_cm, 0.0f, GF_EDGE_MAX_CM);
    c.sparse = edge_clamp(e->sparse, 0.0f, 1.0f);
    c.height = edge_clamp(e->height, 0.1f, 1.0f);
    c.weeds = edge_clamp(e->weeds, 0.0f, 1.0f);
    c.jag_cm = edge_clamp(e->jag_cm, 0.0f, c.width_cm);
    c.jag_scale_cm = edge_clamp(e->jag_scale_cm, 50.0f, 2000.0f);
    g_edges[kind] = c;
    return true;
}
bool crops_get_edge(uint32_t kind, CropEdge* out) {
    if (kind >= CROP_EDGE_KINDS || !out) return false;
    *out = g_edges[kind];
    return true;
}
void crops_set_edge_draw(bool on) { C.no_edge = !on; }

// (N29) the frame's edge table at the buffer's end of the tiles
static void edge_table_write(uint8_t* buf, uint32_t cap) {
    CropGpuEdge* t = (CropGpuEdge*)(buf + (size_t)cap * sizeof(CropGpuTile));
    for (uint32_t k = 0; k < CROP_EDGE_KINDS; k++) {
        const CropEdge* e = &g_edges[k];
        CropGpuEdge g = { e->width_cm, e->width_cm > 0.0f ? 1.0f / e->width_cm : 0.0f, e->sparse, e->height,
                          e->weeds, e->jag_cm, 1.0f / e->jag_scale_cm, C.edge_octaves > 0.0f ? C.edge_octaves : 2.0f };
        t[k] = g;
    }
}
static uint32_t edge_bin(float dist, float reach) {
    uint32_t b = (uint32_t)(fmaxf(dist, 0.0f) / fmaxf(reach, 1.0f) * (float)(EDGE_BINS - 1u));
    return b < EDGE_BINS ? b : EDGE_BINS - 1u;
}
// the edge tiles counted by distance -> the bins that all get a grid (below *cut) and the places left in bin *cut
static void edge_budget(const uint32_t bins[EDGE_BINS], uint32_t room, uint32_t* cut, uint32_t* in_cut) {
    uint32_t b = 0;
    for (; b < EDGE_BINS && bins[b] <= room; b++) room -= bins[b];
    *cut = b, *in_cut = room;
}
// the tile's words: its grid copied into the buffer when it has one and a place (the nearest first)
static void edge_tile(uint8_t* buf, uint32_t cap, CropGpuTile* g, const GroundCropTile* t, float reach, uint32_t cut, uint32_t* in_cut,
                      uint32_t* grids, uint32_t* drawn) {
    const size_t table = (size_t)cap * sizeof(CropGpuTile), first = table + EDGE_TABLE_BYTES;
    g->edge_word = 0, g->param_word = (uint32_t)(table / 4u), g->pad[0] = g->pad[1] = 0;
    if (!t->edge || C.no_edge) return;
    const uint32_t b = edge_bin(t->dist, reach);
    if (*grids >= CROP_EDGE_GRIDS || b > cut || (b == cut && !*in_cut)) {
        C.st.edge_dropped++;
        return;
    }
    if (b == cut) (*in_cut)--;
    const size_t at = first + (size_t)*grids * GF_EDGE_BYTES;
    memcpy(buf + at, t->edge, GF_EDGE_BYTES);
    g->edge_word = (uint32_t)(at / 4u);
    (*grids)++, (*drawn)++;
}
// a tile's circle against the view (behind the camera, or outside its horizontal cone): false, cut
static bool tile_seen(const GroundCropTile* t, const float pos[3], float fx, float fy, float ch, float sh, bool steep) {
    if (steep) return true;
    const float side = t->cell * 32.0f, rad = side * 0.7072f;
    const float cx = t->min[0] + side * 0.5f - pos[0], cy = t->min[1] + side * 0.5f - pos[1];
    const float along = cx * fx + cy * fy, across = fabsf(-cx * fy + cy * fx);
    return !(along < -rad) && !(across * ch - along * sh > rad);
}
void crops_set_range(float near_m, float far_m) {
    C.near_cm = near_m > 0.0f ? near_m * 100.0f : 1800.0f;
    C.far_cm = far_m > 0.0f ? far_m * 100.0f : 4500.0f;
    if (C.far_cm < C.near_cm) C.far_cm = C.near_cm;
}
void crops_set_enabled(bool on) { C.off = !on; }
// (N19) by the preset (render_scalability: 0 Low .. 3 Epic, 4 Cinematic): the stalks' shadows from High up
void crops_set_quality(int level) {
    C.edge_octaves = level <= 0 ? 1.0f : 2.0f; // ((N29) the outline's noise: one octave on Low)
    // (Epic and up: the farm scene on High lost 200 fps with them, ~0.7 ms over its wheat; crops_set_shadows turns them on)
    C.shadow_levels = level <= 2 ? 0u : 2u;
    C.shadow_cm = level <= 2 ? 0.0f : 1700.0f; // (level 1 reaches 16 m: past it nothing of the stalks'd land)
    C.shadow_half = level == 3;
    C.shell_cm = !CROP_SHELL_ON || getenv("REALENGINE_NO_SHELL") || level <= 0 ? 0.0f : level == 1 ? 15000.0f : level == 2 ? 25000.0f : level == 3 ? 40000.0f : 60000.0f; // ((N20) the canopy's reach)
}
void crops_set_shell(float reach_m) { C.shell_cm = reach_m > 0.0f ? reach_m * 100.0f : 0.0f; } // (the tests' measure)
void crops_set_shadows(bool on) { // (the tests' cost measure: off, or the preset's back)
    static uint32_t keep_l = 1u; // (the tests on High: the finest level, 15 m, half the stalks)
    static float keep_cm = 1500.0f;
    if (!on && C.shadow_levels) keep_l = C.shadow_levels, keep_cm = C.shadow_cm, C.shadow_levels = 0u;
    else if (on && !C.shadow_levels) C.shadow_levels = keep_l, C.shadow_cm = keep_cm, C.shadow_half = keep_l < 2u;
}
void crops_count(bool on) { C.count_on = on; }
void crops_set_gusts(bool on) { C.no_gusts = !on; }
void crops_set_awns(bool on) { C.no_awns = !on; }
void crops_set_clock(double seconds) { C.clock_bits = seconds < 0.0 ? 0u : 4u | (((uint32_t)(seconds * 64.0) & 0x1FFFu) << 3); }

bool crops_init(VkCtx* vk) {
    C.vk = vk;
    C.no_gusts = getenv("REALENGINE_NO_GUSTS") != NULL; // ((N21) the measure's "before")
    C.off = getenv("REALENGINE_NO_CROPS") != NULL; // (the measure: the ground alone)
    const char* no_edge = getenv("REALENGINE_NO_CROP_EDGE"); // ((N29) the straight cut: farm_crop_edge must fail)
    if (no_edge && !strcmp(no_edge, "1")) crops_set_edge_draw(false);
    bool ok = true;
    for (uint32_t k = 0; k < RE_FRAMES_IN_FLIGHT && ok; k++)
        ok = gpu_buf_create(vk, &C.list[k], EDGE_BUF_BYTES(CROP_MAX_TILES), VK_BUFFER_USAGE_STORAGE_BUFFER_BIT, true) &&
             gpu_buf_create(vk, &C.count[k], 64, VK_BUFFER_USAGE_STORAGE_BUFFER_BIT, true) &&
             gpu_buf_create(vk, &C.shell[k], EDGE_BUF_BYTES(CROP_MAX_SHELL), VK_BUFFER_USAGE_STORAGE_BUFFER_BIT, true);
    if (!ok) printf("[RealEngine] aviso: Crops: their buffers were not made (the fields show only their ground)\n");
    return ok;
}
void crops_shutdown(VkCtx* vk) {
    for (uint32_t k = 0; k < RE_FRAMES_IN_FLIGHT; k++) gpu_buf_destroy(vk, &C.list[k]), gpu_buf_destroy(vk, &C.count[k]), gpu_buf_destroy(vk, &C.shell[k]);
    memcpy(g_edges, k_edges, sizeof g_edges); // ((N29) the next start's defaults)
    C.no_edge = false;
}

void crops_fill(const float pos[3], const float fwd[3], float fov_deg, uint32_t slot) {
    double t0 = re_time_seconds();
    if (slot >= RE_FRAMES_IN_FLIGHT) return;
    // the counts this slot made when it was last drawn (2 frames ago)
    if (C.counting[slot] && C.count[slot].mapped) {
        uint32_t* c = C.count[slot].mapped;
        C.st.counted = c[0], C.st.counted_tall = c[1];
    }
    C.counting[slot] = false;
    C.n0[slot] = C.n1[slot] = C.ns[slot] = C.s0[slot] = C.s1[slot] = C.nc[slot] = 0;
    C.st.tiles_near = C.st.tiles_far = C.st.tiles_seen = 0, C.st.stalks_max = 0;
    C.st.tiles_edge = C.st.shell_edge = C.st.edge_dropped = 0;
    if (C.off || !C.list[slot].mapped) {
        C.st.cpu_ms = (re_time_seconds() - t0) * 1000.0;
        return;
    }
    uint32_t n = ground_field_crop_tiles(pos[0], pos[1], C.far_cm, C.scratch, CROP_MAX_TILES);
    C.st.tiles_seen = n;
    // the view's cut: a tile whose circle is wholly behind the camera or outside its horizontal cone (with the tile's own
    // size as margin; the vertical left to the GPU's clipping)
    float fl = sqrtf(fwd[0] * fwd[0] + fwd[1] * fwd[1]);
    float fx = fl > 1e-4f ? fwd[0] / fl : 1.0f, fy = fl > 1e-4f ? fwd[1] / fl : 0.0f;
    float half = fminf(fmaxf(fov_deg, 10.0f), 170.0f) * 0.5f * 0.0174533f, ch = cosf(half), sh = sinf(half);
    bool steep = fl < 0.35f; // (looking down at the field: everything around)
    CropGpuTile* out = C.list[slot].mapped;
    uint32_t near_n = 0, far_n = 0;
    // ((N29) the grids go to the nearest edge tiles in view)
    uint32_t bins[EDGE_BINS] = { 0 }, cut, in_cut, grids = 0;
    edge_table_write(C.list[slot].mapped, CROP_MAX_TILES);
    for (uint32_t i = 0; i < n; i++)
        if (C.scratch[i].edge && !C.no_edge && tile_seen(&C.scratch[i], pos, fx, fy, ch, sh, steep)) bins[edge_bin(C.scratch[i].dist, C.far_cm)]++;
    edge_budget(bins, CROP_EDGE_GRIDS, &cut, &in_cut);
    // near ones from the start, far ones from the end (then moved down after the near ones)
    for (uint32_t i = 0; i < n; i++) {
        const GroundCropTile* t = &C.scratch[i];
        float side = t->cell * 32.0f;
        if (!tile_seen(t, pos, fx, fy, ch, sh, steep)) continue;
        bool near = t->dist <= C.near_cm;
        uint32_t at = near ? near_n : CROP_MAX_TILES - 1u - far_n;
        if (near_n + far_n >= CROP_MAX_TILES) break;
        CropGpuTile* g = &out[at];
        edge_tile(C.list[slot].mapped, CROP_MAX_TILES, g, t, C.far_cm, cut, &in_cut, &grids, &C.st.tiles_edge); // ((N29) copied now: the pointer's valid until the next crop_tiles)
        g->o[0] = t->min[0], g->o[1] = t->min[1], g->o[2] = t->cell, g->o[3] = C.shell_cm > 0.0f ? C.far_cm : 0.0f; // ((N20) w: the stalks' reach, they thin out by it)
        float zs[4] = { 0, 0, 0, 0 };
        for (int c = 0; c < 4; c++) {
            float z;
            if (landscape_height(t->min[0] + (c & 1 ? side : 0.0f), t->min[1] + (c & 2 ? side : 0.0f), &z)) zs[c] = z;
        }
        memcpy(g->z, zs, sizeof zs);
        if (near) near_n++;
        else far_n++;
    }
    // ((N19b) the near ones by their distance: the closest (within CROP_CLOSE_CM) drawn with the whole plant, the rest with
    // its culm and ear; the shadow's ones (below) a prefix of them too)
    for (uint32_t i = 1; i < near_n; i++) {
        CropGpuTile g = out[i];
        float sd = g.o[2] * 32.0f, gx = g.o[0] + sd * 0.5f - pos[0], gy = g.o[1] + sd * 0.5f - pos[1], gd = gx * gx + gy * gy;
        uint32_t j = i;
        for (; j > 0; j--) {
            const CropGpuTile* hh = &out[j - 1];
            float hs = hh->o[2] * 32.0f, hx = hh->o[0] + hs * 0.5f - pos[0], hy = hh->o[1] + hs * 0.5f - pos[1];
            if (hx * hx + hy * hy <= gd) break;
            out[j] = out[j - 1];
        }
        out[j] = g;
    }
    uint32_t nc = 0;
    while (nc < near_n) {
        const CropGpuTile* g = &out[nc];
        float sd = g->o[2] * 32.0f, gx = g->o[0] + sd * 0.5f - pos[0], gy = g->o[1] + sd * 0.5f - pos[1];
        if (sqrtf(gx * gx + gy * gy) - sd * 0.7072f > CROP_CLOSE_CM) break;
        nc++;
    }
    C.nc[slot] = nc;
    // the far ones right after the near ones (in order)
    for (uint32_t i = 0; i < far_n; i++) out[near_n + i] = out[CROP_MAX_TILES - 1u - i];
    // ((N19) the near tiles within the shadows' reach, first in the list by their distance: their box dirty in the sun's
    // maps each frame (the wind moves the stalks: the dynamic layer drawn again there))
    if (C.shadow_levels && C.shadow_cm > 0.0f) {
        float mn[3] = { 1e30f, 1e30f, 1e30f }, mx[3] = { -1e30f, -1e30f, -1e30f };
        uint32_t ns = 0;
        for (uint32_t i = 0; i < near_n; i++) {
            CropGpuTile g = out[i];
            float side = g.o[2] * 32.0f, cx = g.o[0] + side * 0.5f - pos[0], cy = g.o[1] + side * 0.5f - pos[1];
            if (sqrtf(cx * cx + cy * cy) - side * 0.7072f > C.shadow_cm) continue;
            out[i] = out[ns], out[ns] = g; // (the shadow's ones first)
            float zl = fminf(fminf(g.z[0], g.z[1]), fminf(g.z[2], g.z[3])), zh = fmaxf(fmaxf(g.z[0], g.z[1]), fmaxf(g.z[2], g.z[3]));
            mn[0] = fminf(mn[0], g.o[0]), mn[1] = fminf(mn[1], g.o[1]), mn[2] = fminf(mn[2], zl - 20.0f);
            mx[0] = fmaxf(mx[0], g.o[0] + side), mx[1] = fmaxf(mx[1], g.o[1] + side), mx[2] = fmaxf(mx[2], zh + 260.0f);
            ns++;
        }
        if (ns) {
            // Lodged corn can extend beyond the tile that owns its roots.
            mn[0] -= 275.0f, mn[1] -= 275.0f, mx[0] += 275.0f, mx[1] += 275.0f;
            vsm_dirty_box(mn, mx);
        } // (each frame: the dynamic layer is cleaned where its casters were the frame before)
        C.ns[slot] = ns;
    }
    C.st.tiles_shadow = C.ns[slot];
    // ((N20) the canopy's tiles: past the stalks' reach (less its last 8 m, where both fade), to shell_cm, in the view)
    C.st.tiles_shell = 0;
    if (C.shell_cm > C.far_cm && C.shell[slot].mapped) {
        uint32_t m = ground_field_crop_tiles(pos[0], pos[1], C.shell_cm, C.shell_scratch, CROP_MAX_SHELL);
        CropGpuTile* so = C.shell[slot].mapped;
        uint32_t a = 0, z = 0, sgrids = 0;
        memset(bins, 0, sizeof bins);
        edge_table_write(C.shell[slot].mapped, CROP_MAX_SHELL);
        for (uint32_t i = 0; i < m; i++) {
            const GroundCropTile* t = &C.shell_scratch[i];
            if (t->edge && !C.no_edge && t->dist + t->cell * 32.0f * 0.7072f >= C.far_cm - 800.0f && tile_seen(t, pos, fx, fy, ch, sh, steep))
                bins[edge_bin(t->dist, C.shell_cm)]++;
        }
        edge_budget(bins, CROP_EDGE_GRIDS, &cut, &in_cut);
        for (uint32_t i = 0; i < m && a + z < CROP_MAX_SHELL; i++) {
            const GroundCropTile* t = &C.shell_scratch[i];
            float side = t->cell * 32.0f, rad = side * 0.7072f;
            if (t->dist + rad < C.far_cm - 800.0f) continue; // (all of it within the stalks')
            if (!tile_seen(t, pos, fx, fy, ch, sh, steep)) continue;
            bool lod0 = t->dist < SHELL_LOD_CM;
            CropGpuTile* g = &so[lod0 ? a : CROP_MAX_SHELL - 1u - z];
            edge_tile(C.shell[slot].mapped, CROP_MAX_SHELL, g, t, C.shell_cm, cut, &in_cut, &sgrids, &C.st.shell_edge);
            g->o[0] = t->min[0], g->o[1] = t->min[1], g->o[2] = t->cell, g->o[3] = C.far_cm;
            for (int c = 0; c < 4; c++) {
                float zc;
                g->z[c] = landscape_height(t->min[0] + (c & 1 ? side : 0.0f), t->min[1] + (c & 2 ? side : 0.0f), &zc) ? zc : 0.0f;
            }
            if (lod0) a++;
            else z++;
        }
        for (uint32_t i = 0; i < z; i++) so[a + i] = so[CROP_MAX_SHELL - 1u - i];
        C.s0[slot] = a, C.s1[slot] = z, C.st.tiles_shell = a + z;
    }
    C.n0[slot] = near_n, C.n1[slot] = far_n;
    C.st.tiles_near = near_n, C.st.tiles_far = far_n;
    C.st.stalks_max = (uint64_t)near_n * 1024u * SPC0 + (uint64_t)far_n * 1024u * SPC1;
    C.st.cpu_ms = (re_time_seconds() - t0) * 1000.0;
}

uint32_t crops_draw(VkCommandBuffer cmd, const Push* push, VkPipelineLayout layout, VkPipeline pipe, uint32_t slot) {
    if (!pipe || slot >= RE_FRAMES_IN_FLIGHT || (!C.n0[slot] && !C.n1[slot])) return 0;
    Push p = *push;
    p.instances = C.list[slot].addr;
    p.vertices = 0, p.pad = (C.no_gusts ? 2u : 0u) | C.clock_bits | (C.no_awns ? 0x40000u : 0u);
    if (C.count_on && C.count[slot].mapped) {
        memset(C.count[slot].mapped, 0, 8);
        p.vertices = C.count[slot].addr, p.pad |= 1u;
        C.counting[slot] = true;
    }
    gpu_mark_detail(cmd, "Cultivos (N6)");
    vkCmdBindPipeline(cmd, VK_PIPELINE_BIND_POINT_GRAPHICS, pipe);
    uint32_t draws = 0;
    if (C.nc[slot]) { // ((N19b) the closest: the whole plant)
        p.pass = 0;
        vkCmdPushConstants(cmd, layout, VK_SHADER_STAGE_VERTEX_BIT | VK_SHADER_STAGE_FRAGMENT_BIT | VK_SHADER_STAGE_COMPUTE_BIT, 0, sizeof p, &p);
        vkCmdDraw(cmd, 1024u * SPC0 * VPS0, C.nc[slot], 0, 0), draws++;
    }
    if (C.n0[slot] > C.nc[slot]) { // (the rest of the near ones: the culm and the ear)
        p.pass = 2;
        vkCmdPushConstants(cmd, layout, VK_SHADER_STAGE_VERTEX_BIT | VK_SHADER_STAGE_FRAGMENT_BIT | VK_SHADER_STAGE_COMPUTE_BIT, 0, sizeof p, &p);
        vkCmdDraw(cmd, 1024u * SPC0 * VPSM, C.n0[slot] - C.nc[slot], 0, C.nc[slot]), draws++;
    }
    if (C.n1[slot]) {
        p.pass = 1;
        vkCmdPushConstants(cmd, layout, VK_SHADER_STAGE_VERTEX_BIT | VK_SHADER_STAGE_FRAGMENT_BIT | VK_SHADER_STAGE_COMPUTE_BIT, 0, sizeof p, &p);
        vkCmdDraw(cmd, 1024u * SPC1 * VPS1, C.n1[slot], 0, C.n0[slot]), draws++;
    }
    gpu_mark_detail(cmd, "passe principal: malhas (depois dos cultivos)");
    return draws;
}

// (N19) the near tiles' stalks into a sun shadow map level (render.c VSM_PASS, the dynamic casters': after the cloths),
// their LOD 1 (3 a cell, 2 segments, wider) facing the sun; the coarse levels left out (a stalk is under their texel)
uint32_t crops_draw_shadow(VkCommandBuffer cmd, const Push* push, VkPipelineLayout layout, VkPipeline pipe, uint32_t level, uint32_t slot) {
    if (!pipe || slot >= RE_FRAMES_IN_FLIGHT || !C.ns[slot] || level >= C.shadow_levels) return 0;
    Push p = *push;
    p.instances = C.list[slot].addr;
    p.vertices = 0, p.pad = level | 0x10000u | (C.shadow_half ? 0x20000u : 0u), p.pass = 1u;
    vkCmdBindPipeline(cmd, VK_PIPELINE_BIND_POINT_GRAPHICS, pipe);
    vkCmdPushConstants(cmd, layout, VK_SHADER_STAGE_VERTEX_BIT | VK_SHADER_STAGE_FRAGMENT_BIT | VK_SHADER_STAGE_COMPUTE_BIT, 0, sizeof p, &p);
    // (the culm alone, 2 quads; Epic's sparse one a plant a cell, 3.6 times as wide: crop.vert)
    vkCmdDraw(cmd, 1024u * (C.shadow_half ? 1u : SPC1) * 12u, C.ns[slot], 0, 0);
    return 1;
}

// (N20) the canopy's shell (crop_shell.vert/frag): its near tiles at 16 x 16 quads, the far ones at 8 x 8
uint32_t crops_draw_shell(VkCommandBuffer cmd, const Push* push, VkPipelineLayout layout, VkPipeline pipe, uint32_t slot) {
    if (!pipe || slot >= RE_FRAMES_IN_FLIGHT || (!C.s0[slot] && !C.s1[slot])) return 0;
    Push p = *push;
    p.instances = C.shell[slot].addr;
    p.vertices = 0, p.pad = (C.no_gusts ? 2u : 0u) | C.clock_bits;
    gpu_mark_detail(cmd, "Cultivos: dossel ao longe (N20)");
    vkCmdBindPipeline(cmd, VK_PIPELINE_BIND_POINT_GRAPHICS, pipe);
    uint32_t draws = 0;
    for (int l = 0; l < 2; l++) {
        uint32_t n = l ? C.s1[slot] : C.s0[slot], q = l ? SHELL_Q1 : SHELL_Q0;
        if (!n) continue;
        p.pass = (uint32_t)l;
        vkCmdPushConstants(cmd, layout, VK_SHADER_STAGE_VERTEX_BIT | VK_SHADER_STAGE_FRAGMENT_BIT | VK_SHADER_STAGE_COMPUTE_BIT, 0, sizeof p, &p);
        vkCmdDraw(cmd, q * q * 6u, n, 0, l ? C.s0[slot] : 0u), draws++;
    }
    gpu_mark_detail(cmd, "passe principal: malhas (depois dos cultivos)");
    return draws;
}
