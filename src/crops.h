// Crops on the GPU (N6, notas-dev/landscape.md "Cultivos na GPU"): what stands on the Ground Field's cells (a seeded field
// sprouting, growing, ripe; its stubble; the weeds) drawn as millions of stalks with no entity each: the field's own cells
// are the plants. Each frame the 8 m tiles with something standing near the camera (in its view) go to the GPU as a list;
// crop.vert makes each tile's stalks from its cells' stage and kind (10 a cell near, 3 farther, wider; the ground's own
// crop rows past that, ground_field.glsl), bent by the wind; crop.frag lights them as the cloths are (the sky, the sun and
// its shadow maps, the light through the leaves). A harvest (the cells' stage) takes them away the next frame.
#pragma once
#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>

#include "render_gpu.h"

typedef struct CropStats {
    uint32_t tiles_near, tiles_far;   // drawn this frame
    uint32_t tiles_seen;              // with crops in reach (before the view's cut)
    uint64_t stalks_max;              // the stalks the draws can make (the standing ones: counted when asked)
    uint32_t counted, counted_tall;   // (crops_count) the stalks standing, the ones taller than 40 cm (2 frames old)
    uint32_t tiles_shadow;            // (N19) the near tiles drawn into the sun's shadow maps
    uint32_t tiles_shell;             // (N20) the canopy's tiles past the stalks
    double cpu_ms;
    uint32_t tiles_edge, shell_edge;  // (N29) this frame's stalk / canopy tiles drawn with a field's edge (an edge grid)
    uint32_t edge_dropped;            // (N29) edge tiles past CROP_EDGE_GRIDS this frame (drawn as before: a straight cut)
} CropStats;

// (N29) The field's edge ("beira de campo"): near the field's outline the stand thins out, lower and sparser, its outline
// ragged, bare soil and weeds between its plants; the stalks (crop.vert, its shadow pass the same: the shadow matches) and
// the canopy (crop_shell.vert) alike. Derived from the cells as they are: no byte per cell, no file format changed.
//   * The outline: a cell is OUTSIDE when it is untouched (no tile, past the landscape) or its stage is in
//     ground_field_set_edge_outside's mask (default raw, plowed, harrowed). Harvested and mulched are NOT outside by default:
//     the combine's cut stays a straight wall, as a real one (the developer may add them).
//   * The distance: ground_field.c keeps, per pool tile with an outside cell within GF_EDGE_MAX_CM, a 9 x 9 grid of the
//     distance (GF_EDGE_UNIT_CM steps) from each 1 m corner to the nearest outside cell's square (ground_field.h
//     GroundCropTile.edge). The shaders interpolate it bilinearly at each plant / canopy vertex: no neighbour read.
//   * The profile at a point (crop.glsl crop_edge, both shaders the same function): d = the grid's distance (cm);
//     n = crop_vnoise of the point / jag_scale_cm (octaves 2 from Medium up, 1 on Low; each octave turned and offset: no
//     lattice, no repeat); d' = d - jag_cm * n (the outline wanders inward up to jag_cm; d' < 0: no plant, bare soil);
//     e = clamp(d' / width_cm, 0, 1), s = e * e * (3 - 2 e). Per plant (its own hash, not by pixel: no dither): dropped if
//     hash_a < sparse * (1 - s); a weed (the WEEDY stage's blade and colour, its height x (0.5 + 0.5 hash_c)) if hash_b <
//     weeds * (1 - s); its height x mix(height, 1, s). The canopy: its vertex height x mix(height * (1 - 0.5 sparse), 1, s),
//     0 where d' < 0. Applied to the standing stages SEEDED..RIPE only (stubble, straw and weeds untouched; lodging after).
//   * Per crop kind (16, the cell's kind nibble). width_cm 0: that kind's edge off. No own meshes: the crops have no mesh
//     path today (crop.vert is procedural; S2's "mesh per stage" never reached the renderer): out of N29.
typedef struct CropEdge {
    float width_cm;      // the band's width (0 off .. GF_EDGE_MAX_CM)
    float sparse;        // 0-1: the share of the plants dropped at the outline (none at width_cm in)
    float height;        // 0.1-1: the plants' height at the outline (x; 1 at width_cm in)
    float weeds;         // 0-1: the share of the plants that are weeds at the outline
    float jag_cm;        // 0..width_cm: how far the outline wanders inward
    float jag_scale_cm;  // 50-2000: the outline's wavelength (the noise's)
} CropEdge;
#define CROP_EDGE_KINDS 16u
#define CROP_EDGE_DEFAULT { 120.0f, 0.55f, 0.55f, 0.25f, 45.0f, 220.0f } // (every kind at init)
// a kind's edge (clamped to the ranges above); false: kind >= CROP_EDGE_KINDS. Game thread; kept until shutdown, not saved
// (a plugin sets it at its start, as ground_field_set_soil_dry). Takes effect the next crops_fill (no rebuild: the grids
// hold distances, not the profile)
bool crops_set_edge(uint32_t kind, const CropEdge* e);
bool crops_get_edge(uint32_t kind, CropEdge* out);
// (the tests' measure) false: every tile's edge_word 0 (the straight cut, as before N29); REALENGINE_NO_CROP_EDGE=1 calls it
// with false at init (farm_crop_edge must fail)
void crops_set_edge_draw(bool on);

// (N29) The GPU's tile (crops.c writes it, crop.glsl CropTile mirrors it, scalar layout). Each slot's list buffer and shell
// buffer (crops.c, RE_FRAMES_IN_FLIGHT each, host-visible, made in crops_init, gpu_buf_destroy in crops_shutdown after the
// device idles; a slot written by crops_fill only after its fence) is laid out as:
//   [CropGpuTile x capacity][CropGpuEdge x CROP_EDGE_KINDS][edge grids: GF_EDGE_BYTES each, CROP_EDGE_GRIDS of them]
// edge_word: the tile's grid's first word from the buffer's start (pc.instances), 0 none (word 0 is a tile: never a grid);
// param_word: the CropGpuEdge table's first word (the same in every tile of a buffer). The grid's byte (i, j) (i along x, the
// tile's 1 m corners 0..8) is word edge_word + k / 4, bits 8 (k % 4), k = j * 9 + i. The params and the grids rewritten each
// crops_fill (memcpy of the edge tiles' grids from ground_field_crop_tiles: no malloc, no new buffer)
typedef struct CropGpuTile {
    float o[4];          // xy the corner (cm), z a cell's side, w the far stalks' reach (as before)
    float z[4];          // the landscape's height at the four corners
    uint32_t edge_word, param_word, pad[2];
} CropGpuTile;
typedef struct CropGpuEdge {
    float width_cm, inv_width, sparse, height; // (inv_width: 1 / width_cm; width 0: the kind off, inv 0)
    float weeds, jag_cm, inv_jag_scale, octaves; // (octaves 1 Low, 2 Medium up: crops_set_quality)
} CropGpuEdge;
#define CROP_EDGE_GRIDS 1024u // per buffer (the nearest edge tiles first; past it: edge_word 0, CropStats.edge_dropped)
_Static_assert(sizeof(CropGpuTile) == 48 && offsetof(CropGpuTile, z) == 16 && offsetof(CropGpuTile, edge_word) == 32 &&
               offsetof(CropGpuTile, param_word) == 36, "crop.glsl CropTile (scalar)");
_Static_assert(sizeof(CropGpuEdge) == 32 && offsetof(CropGpuEdge, weeds) == 16, "crop.glsl CropEdge (read as words)");
_Static_assert(sizeof(CropGpuTile) % 16 == 0, "CropTileBuf buffer_reference_align 16");
// (N29) budget (RTX 3060, 1440p): GPU, farm_crops <= 1.5 ms kept (the interior tiles: one word's test, +0.01 ms at most);
// farm_crop_edge (High, the camera 20 m from an edge) the crops' passes +0.06 ms at most over crops_set_edge_draw(false);
// the canopy +0.01 ms. CPU: crops_fill +0.02 ms at most; the grids' builds ground_field.h's

struct VkCtx;
bool crops_init(struct VkCtx* vk);
void crops_shutdown(struct VkCtx* vk);
// the tiles this frame (the camera: its place, its forward axis, its horizontal field of view; the slot in flight)
void crops_fill(const float pos[3], const float fwd[3], float fov_deg, uint32_t slot);
uint32_t crops_draw(VkCommandBuffer cmd, const Push* push, VkPipelineLayout layout, VkPipeline pipe, uint32_t slot);
// (N19) the near stalks' shadow in the sun's map level (VSM_PASS's dynamic casters); the preset (0 Low .. 4 Cinematic: the
// shadows from Epic: 25 m, 2 levels, half the stalks; Cinematic all of them); crops_set_shadows(false): none (the tests' measure)
uint32_t crops_draw_shadow(VkCommandBuffer cmd, const Push* push, VkPipelineLayout layout, VkPipeline pipe, uint32_t level, uint32_t slot);
void crops_set_quality(int level);
void crops_set_shadows(bool on);
// (N20) the canopy's shell past the stalks (crop_shell.vert/frag: the preset's reach, Medium 150 m .. Epic 400 m);
// crops_set_shell(m): its reach now (0: none; the tests)
uint32_t crops_draw_shell(VkCommandBuffer cmd, const Push* push, VkPipelineLayout layout, VkPipeline pipe, uint32_t slot);
void crops_set_shell(float reach_m);
// (N21) the gusts rolling over the fields (crop.glsl crop_gust); false: none (the tests' measure)
void crops_set_gusts(bool on);
// (the tests' measure) the crops' own time pinned to these seconds (their sway and their gusts the same in every run), to
// 1/64 s below 128 s; < 0: the frame's again
void crops_set_clock(double seconds);
// (the tests' measure) the awns off, to tell their share of the picture's flicker
void crops_set_awns(bool on);
void crops_set_range(float near_m, float far_m); // (0: the defaults, 18 and 45 m)
void crops_set_enabled(bool on);                  // (the tests' cost measure)
void crops_count(bool on);                        // count the standing stalks (the tests; a little GPU cost)
const CropStats* crops_stats(void);
