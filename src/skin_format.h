// (2026-12-02) A skin's vertex weights with wide bone indices (no bone limit: anim_bones.h) and the GPU skinning's job
// (stage E3: render.c, render.h, skin.comp, hair.glsl, groom.c, render_preview.c, asset_viewer.c, ikrig.c, rig_detect.c,
// the importers' skin_pack).
//
// THE VERTEX: a skinned mesh's bind vertex stays a 32-byte GpuVertex; its uv2 (8 bytes, no lightmap on a skin:
// RMESH_NO_ATLAS) now holds 4 x uint16 bone indices (uv2[0]: bones 0 | 1 << 16, uv2[1]: bones 2 | 3 << 16; SKIN_BONE_NONE
// with weight 0 for an unused slot). The weights (4 x unorm8 summing to 255, as before) move to a stream of their own:
// one uint32 per bind vertex of the skinned meshes only.
//   Cost: +4 bytes per bind vertex of a skin (+12.5% of its bind copy; the instances' bent copies unchanged); skin.comp
//   reads 32 + 4 bytes and writes 32 (64 the first bend) per vertex: about +5% of its traffic. 4 influences, as before.
//
// THE FILE (.rmesh v7): RMESH_VERSION becomes 7 in render.h together with the writer (E3; not before: a v7 header with v6
// data is a broken file). With RMESH_SKINNED, v7 sets RMESH_SKIN16: uv2 holds the uint16 indices and a weight block
// (nverts uint32) follows the wear of each mesh block (section 0's before the sections' count, each section's at its own
// end: where v6 put the wear). v1-v6 skinned files still open: their uv2's uint8 packing is converted at load
// (skin_from_v6) into the same memory form; the writer only writes v7. The .rskm / .ranim / .rpose / .rbp /
// .rretarget are JSON by bone NAME: no change of format (only their loaders' truncation at ANIM_MAX_BONES goes, E1/E4).
// Saves, replay and the network keep no bone index: nothing changes there.
//
// THE PALETTE (render.c skin_pal[RE_FRAMES_IN_FLIGHT]): host-visible, read by buffer device address (no
// maxStorageBufferRange bound), 3 vec4 rows (48 bytes) a bone. ONE palette per owner (the actor's CSkeletalMesh) per
// frame, shared by all its skins / sections (a table owner -> offset cleared each frame, sized with skin_hdr): a Tiger of
// 126 sections writes its 554 bones once, not per section. Grown by doubling only between frames or at a mesh load
// (render_skin_reserve: never vkDeviceWaitIdle in a steady frame) up to render_skin_pal_max(): min(maxBufferSize,
// maxMemoryAllocationSize, 1 GiB) = 22 M bones a frame; past it the skins left draw at their bind, counted in
// render_skin_bind_stats' no_room, logged once. One buffer suffices: no paging.
// Sync: the CPU writes slot f only after frame f's fence (the frame's wait); the job headers too. skin.comp's writes ->
// barrier (COMPUTE_SHADER, SHADER_WRITE) -> (ACCELERATION_STRUCTURE_BUILD, ACCELERATION_STRUCTURE_READ | SHADER_READ) and
// (VERTEX_SHADER, SHADER_READ), as today. The weight stream is device-local, uploaded with the meshes (staging, then
// TRANSFER_WRITE -> COMPUTE_SHADER SHADER_READ), freed with them after vkDeviceWaitIdle (the meshes' own lifetime).
#pragma once
#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>
#include <string.h>

#define RMESH_VERSION_SKIN16 7u // (render.h's RMESH_VERSION becomes this with the writer, E3)
#define RMESH_SKIN16 64u        // RMESH_ flag: uint16 bone indices in uv2 + the weight block (v7)
#define SKIN_BONE_NONE 0xFFFFu
#define SKIN_INFLUENCES 4

// A vertex's influences (the importers' skin_pack output; the CPU readers' input)
typedef struct SkinInfl {
    uint16_t bone[SKIN_INFLUENCES];
    uint8_t w[SKIN_INFLUENCES]; // unorm8, summing to 255 (the importers normalize; an unused slot: SKIN_BONE_NONE, 0)
} SkinInfl;

// Into a bind vertex's uv2 and its weight word
static inline void skin_pack16(const SkinInfl* s, float uv2[2], uint32_t* weights) {
    uint32_t a = (uint32_t)s->bone[0] | (uint32_t)s->bone[1] << 16, b = (uint32_t)s->bone[2] | (uint32_t)s->bone[3] << 16;
    memcpy(&uv2[0], &a, 4), memcpy(&uv2[1], &b, 4);
    *weights = (uint32_t)s->w[0] | (uint32_t)s->w[1] << 8 | (uint32_t)s->w[2] << 16 | (uint32_t)s->w[3] << 24;
}
// Back (render_preview.c's CPU bend, asset_viewer.c, ikrig.c, rig_detect.c, groom.c, render.c's rigid check)
static inline void skin_unpack16(const float uv2[2], uint32_t weights, SkinInfl* s) {
    uint32_t a, b;
    memcpy(&a, &uv2[0], 4), memcpy(&b, &uv2[1], 4);
    s->bone[0] = (uint16_t)(a & 0xFFFFu), s->bone[1] = (uint16_t)(a >> 16), s->bone[2] = (uint16_t)(b & 0xFFFFu), s->bone[3] = (uint16_t)(b >> 16);
    for (int k = 0; k < SKIN_INFLUENCES; k++) s->w[k] = (uint8_t)(weights >> (8 * k));
}
// A v1-v6 vertex (uv2: 4 x uint8 bones, then 4 x unorm8 weights) into the v7 form, at load; uv2 rewritten in place
static inline void skin_from_v6(float uv2[2], uint32_t* weights) {
    uint32_t a, b;
    memcpy(&a, &uv2[0], 4), memcpy(&b, &uv2[1], 4);
    SkinInfl s;
    for (int k = 0; k < SKIN_INFLUENCES; k++) {
        s.w[k] = (uint8_t)(b >> (8 * k));
        s.bone[k] = s.w[k] ? (uint16_t)((a >> (8 * k)) & 255u) : (uint16_t)SKIN_BONE_NONE;
    }
    skin_pack16(&s, uv2, weights);
}

// The job skin.comp reads (render.c's SkinJobGpu replaced by this; pc.frame points at one). scalar layout, the GLSL:
//   struct SkinJob { uint src, dst, prev, nv; uvec2 pal; uint first, nmorph; uvec2 mfirst, mdelta, mweight;
//                    uint nbones, kind; uvec2 weights; uvec2 pad2; };
// skin.comp: b = min(uvec4(s.skin.x & 0xFFFFu, s.skin.x >> 16, s.skin.y & 0xFFFFu, s.skin.y >> 16), uvec4(bmax)) * 3u;
// the weights from SkinWeightBuf(j.weights).w[i] (unorm8 x 4, as before). kind 1 soft body / 2 spline mesh: weights 0.
// Ownership: written by render.c into skin_hdr[fslot] (host-visible, per frame in flight; freed with the renderer or on
// growth after vkDeviceWaitIdle). 80 bytes: the array's stride keeps buffer_reference_align = 16
typedef struct GpuSkinJob {
    uint32_t src, dst, prev, nv;      // vertex indices: the bind's first, this frame's, last frame's; how many
    uint64_t pal;                     // the palette (3 vec4 a bone; the owner's, shared by its skins)
    uint32_t first, nmorph;           // first: no last frame; nmorph: the morph targets (0: none weighted)
    uint64_t mfirst, mdelta, mweight; // the morphs' CSR, deltas, weights
    uint32_t nbones, kind;            // the palette's bones (indices clamped to them); 0 skin, 1 soft body, 2 Spline Mesh
    uint64_t weights;                 // the mesh's weight stream at its first vertex (uint32 a vertex; 0: kind != 0)
    uint64_t pad2;
} GpuSkinJob;
_Static_assert(sizeof(GpuSkinJob) == 80, "GpuSkinJob: skin.comp's SkinJob (scalar)");
_Static_assert(offsetof(GpuSkinJob, pal) == 16 && offsetof(GpuSkinJob, first) == 24 && offsetof(GpuSkinJob, mfirst) == 32,
               "GpuSkinJob offsets");
_Static_assert(offsetof(GpuSkinJob, nbones) == 56 && offsetof(GpuSkinJob, kind) == 60 && offsetof(GpuSkinJob, weights) == 64,
               "GpuSkinJob offsets");
_Static_assert(sizeof(GpuSkinJob) % 16 == 0, "GpuSkinJob: buffer_reference_align 16");

// Groom on a skin (groom.c bind, hair.glsl groom_skin): 3 words a strand (was 2): uv2's two words, then the weight word
#define GROOM_BIND_WORDS 3u

// (render.c, E3) The palette's room raised before a frame needs it (a Skeletal Mesh loaded: its bones x its expected
// instances; false: over render_skin_pal_max, logged); the device's bound in bytes
bool render_skin_reserve(uint64_t bones);
uint64_t render_skin_pal_max(void);
