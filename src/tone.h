// (N26, 2026-11-27) Structure and Tone without AI (notas-dev/render.md "Estrutura e Tom"): the local tone of a bilateral
// grid of the exposed log luminance (Unreal's Local Exposure, Durand & Dorsey's base and detail): the base's contrast
// compressed around the exposure's middle gray (the shadows opened, the bright sky kept: Local Tone) and the detail over
// it raised (Structure), off the sky (the depth's 0) and limited to +-1 stop (no halos, no noise lifted). No AI, no
// history: nothing ghosts. The controls: the Post Process Volume (post.h PostToneField), the cvar r.LocalTone
// (GiSettings.local_tone: High and up). Both values 0, or local_tone off: tone_record records nothing, fr->tone_grid = 0,
// style[4].yz = 0 and composite.frag skips its branch: the picture bit-identical (render_ref*).
//
// The passes (shaders/tone_grid.comp, render.c calls them): after exposure.comp's pass 1 (the frame's exposure in
// ExposureBuf) and before the composite, on u_hdr (binding 1: the output's size, after the TSR) times that exposure.
//   pass 0 (TONE_GX x TONE_GY workgroups of 64): each one cell's TONE_GZ luminance bins from one pixel in 2 x 2 of its
//     tile (shared memory only: no global atomics, no clear), written whole into sums (2 floats a cell: the log2 sum,
//     the count);
//   pass 1 (one thread a cell): a 3 x 3 x 3 blur, normalized (the mean log2 luminance; an empty cell takes its bin's
//     middle), packed 2 bins a uint (packHalf2x16 of bins z, z + 1) into packed: composite.frag reads 4 uints for a
//     trilinear lookup.
// Synchronization the caller records (render.c): before pass 0, a barrier from the last reader of packed (the previous
// view's or frame's composite: FRAGMENT_SHADER, SHADER_READ) and of ExposureBuf's write (COMPUTE, SHADER_WRITE) to
// COMPUTE; between the passes COMPUTE SHADER_WRITE -> COMPUTE SHADER_READ; after pass 1 COMPUTE SHADER_WRITE ->
// FRAGMENT_SHADER SHADER_READ. One grid serves every view in turn (the editor's viewports, a VR pair, the Scene
// Captures): built again before each view's composite, in the same command buffer.
#pragma once
#include <stdbool.h>
#include <stdint.h>
#include <vulkan/vulkan.h>

#include "render_gpu.h"

struct VkCtx;
struct GiSettings;
struct RenderView;

#define TONE_GX 64u   // the grid's cells across the view (40 px at 2560 x 1440)
#define TONE_GY 36u
#define TONE_GZ 16u   // luminance bins over [TONE_LOG2_MIN, TONE_LOG2_MIN + TONE_LOG2_RANGE] of the exposed log2 luminance
#define TONE_LOG2_MIN (-10.0f)
#define TONE_LOG2_RANGE 16.0f
#define TONE_CELLS (TONE_GX * TONE_GY * TONE_GZ)
#define TONE_SUM_BYTES (TONE_CELLS * 8u)    // pass 0's sums: 2 floats a cell (294,912 B)
#define TONE_PACK_BYTES (TONE_CELLS * 4u)   // pass 1's packed bins: a uint a cell (147,456 B), read by composite.frag
_Static_assert(TONE_GZ % 2u == 0u, "tone: two bins a uint");
_Static_assert(TONE_GX * TONE_GY <= 65535u, "tone: pass 0's workgroups in one dispatch's x * y");

// Posse: tone.c's static ToneGrid (main thread): its two GpuBufs created by tone_init at their fixed sizes (device local,
// storage + device address), freed by tone_shutdown with the GPU idle (render.c's shutdown, after vkDeviceWaitIdle). No
// size change ever (the cells are the view's, not its pixels): nothing allocated after tone_init, nothing per frame.
typedef struct ToneGrid {
    GpuBuf sums;    // TONE_SUM_BYTES
    GpuBuf packed;  // TONE_PACK_BYTES: GpuFrame.tone_grid = packed.addr when on
    VkPipeline pipe[2];
} ToneGrid;

typedef struct ToneStats {
    bool on;          // the last view applied it
    uint32_t views;   // the grids built in the last frame (one a view)
    double gpu_ms;    // the last frame's two passes (its own timestamps pair; 0: off)
} ToneStats;

// The pipelines on the renderer's layout (set 0, Push) and the two buffers; false: no memory (the feature stays off)
bool tone_init(struct VkCtx* vk, VkPipelineLayout layout);
void tone_shutdown(struct VkCtx* vk);
// Whether this view applies it: gi->local_tone and a value of rv->tone over 0.001 (style 0 Stylized and the unlit views:
// never). Pure, any thread
bool tone_wanted(const struct GiSettings* gi, const struct RenderView* rv, int style, bool unlit);
// The frame's fields (render.c fill_post, main thread): on, tone_grid and style[4].y / z from rv->tone; off, all 0
void tone_fill_frame(GpuFrame* fr, const struct RenderView* rv, bool on);
// The two passes and their barriers (above) into cmd, when fr->tone_grid != 0 (else nothing recorded)
void tone_record(VkCommandBuffer cmd, VkDescriptorSet set, const Push* push, const GpuFrame* fr);
void tone_collect(double gpu_ms); // (the timestamps' read back)
const ToneStats* tone_stats(void);
