// The static meshes' BLAS made of clusters (A8, NVIDIA's Mega Geometry: VK_NV_cluster_acceleration_structure;
// notas-dev/rt-clusters.md). Each mesh's triangles cut in clusters of 64 to 128 triangles and up to 256 vertices by
// meshoptimizer's builder for ray tracing (meshopt_buildMeshletsSpatial), each built into a cluster acceleration
// structure (CLAS: compressed by the driver), and a BLAS per mesh that references its clusters. Every structure is sized
// first (the driver's exact sizes) and built at its place: nothing allocated for the worst case. Each triangle keeps
// its own geometry index, its place in the mesh + 1, so a ray query's hit finds its triangle as the geometry index - 1,
// or the primitive index on a classic BLAS (one geometry, index 0: rt.glsl). The shaders are the same for both and need
// no NVIDIA extension.
#pragma once
#include <stdbool.h>
#include <stdint.h>
#include <vulkan/vulkan.h>
#include "render_gpu.h"
#include "gi.h"

struct VkCtx;

// (2026-11-27, R1) One RtcSet is one batch (lote) of gi.h: the meshes of one build only (gi_init, a full rebuild, or
// the new meshes of one reload, gi_blas_prepare_reuse). Self-contained: its cluster BLAS reference only the CLAS in its
// own clas buffer (no address into another set), and each triangle's geometry index (its place in its mesh + 1) does
// not depend on the other meshes of the set, so a mesh's BLAS stays valid while its set lives, whatever slot the mesh
// moves to. Posse: gi.c's batch table (main thread) owns it from rtc_commit_step / rtc_build on; rtc_free only from a
// gpu_retire callback (its refs at 0: the frames in flight may still trace it) or with the GPU idle (gi_shutdown).
typedef struct RtcSet {
    GpuBuf clas, blas;      // the clusters' structures, the BLAS (exact sizes)
    uint32_t meshes, clusters, triangles;
    double clas_mb, blas_mb, build_ms;
} RtcSet;
// rtc_prepare / rtc_build / rtc_commit_begin take any subset of the stage's meshes (meshes[] with their absolute
// first_index / vertex_offset into v / idx, n >= 0): out[i] is meshes[i]'s, in the input's order. n == 0: rtc_prepare
// returns NULL and that is not a failure (the caller has nothing to build, it must not fall back to the classic
// BLAS). rtc_prepare reads only its arguments (any thread: the reload's worker), never gi.c's installed state.

// The same in two steps: the clusters on the CPU on any thread (rtc_prepare: NULL, none), the builds on the main one
// (rtc_commit: frees the prepared; false, nothing made); rtc_drop: a prepared one thrown away
typedef struct RtcPrep RtcPrep;
RtcPrep* rtc_prepare(struct VkCtx* vk, const GpuVertex* v, uint32_t nv, const uint32_t* idx, const GiMesh* meshes, int n);
bool rtc_commit(struct VkCtx* vk, RtcPrep* p, VkDeviceAddress* out, RtcSet* set);
void rtc_drop(struct VkCtx* vk, RtcPrep* p);
// (2026-11-26) rtc_commit in three rounds without waiting (a reload while playing: render.c reload_poll). rtc_commit_begin
// frees the prepared and sends the first round (NULL: nothing); rtc_commit_step, each frame: 1 still building, 0 done (out
// and set filled), -1 failed (nothing made); both free the job. wait: each round waited for (rtc_commit's own)
typedef struct RtcJob RtcJob;
RtcJob* rtc_commit_begin(struct VkCtx* vk, RtcPrep* p);
int rtc_commit_step(struct VkCtx* vk, RtcJob* j, bool wait, VkDeviceAddress* out, RtcSet* set);
void rtc_job_drop(struct VkCtx* vk, RtcJob* j);
// Builds every mesh's BLAS from clusters (skip[i]: left out, its address 0). out[i]: its BLAS's address. False: nothing
// made (the caller builds the classic ones)
bool rtc_build(struct VkCtx* vk, const GpuVertex* v, uint32_t nv, const uint32_t* idx, const GiMesh* meshes, int n,
               VkDeviceAddress* out, RtcSet* set);
void rtc_free(struct VkCtx* vk, RtcSet* set);
