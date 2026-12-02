// Global illumination (notas-dev/gi.md): the ray tracing structures (a BLAS per mesh, a TLAS of every instance
// rebuilt each frame), the dynamic probes (a grid around the camera updated with ray queries, history in world space),
// the Path Tracing view mode (the reference), and the baked lightmaps (gi_bake.c). Without hardware ray tracing every
// call here is a no-op and the renderer falls back to the sky light.
#pragma once
#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>

#include "render_gpu.h"

struct VkCtx;

typedef struct GiMesh {
    uint32_t first_index, index_count;
    int32_t vertex_offset;
} GiMesh;

typedef struct GiSettings {
    bool probes, reflections;
    int rays_per_probe;       // 32 or 64
    float probe_spacing;      // cm
    float intensity;          // the indirect light's scale (1: physically right)
    float reflection_roughness; // traced reflections below this roughness
    bool contact_ao;            // the Movable actors darken the indirect light around them (any GPU)
    bool gtao;                  // screen space ambient occlusion on the indirect light (gtao.comp, A4a: High and up)
    bool ssr;                   // screen space reflections where no ray traces them (A4c: last frame's color and depth)
    bool contact_shadows;       // the sun's screen space contact shadows (gtao.comp, A4b: where no ray shades the sun: Low, GPUs without ray tracing)
    bool den_checker;           // the unified denoiser's rays in a checkerboard (GI_DEN_CHECKER): half of them, Low to Epic
    bool restir_gi;             // (2026-11-14) the denoiser's rays reused by their neighbors (ReSTIR GI, den_trace.comp): High up
    int sss_samples;            // the skin's screen space scattering's samples a pixel (sss.comp, A9.3a; 0: 16)
    bool vrs;                   // variable rate shading by last frame's detail (vrs.comp, A9.7b: opt-in, where the GPU has it)
    bool rt_shadows;            // ray traced shadows for every light (else: the sun's shadow map only)
    int shadow_rays;            // per area light (Source Radius, rect) and pixel: the penumbra's samples
    bool surface_cache;         // real-time radiosity on the surfaces near the camera (gi_cache.c)
    int cache_rays;             // its rays per texel and update
    float cache_texel;          // its density (cm per texel)
    int cache_per_frame;        // texels updated per frame
    bool volumetric_fog;        // the height fog lit per froxel (shadows, local lights); else analytic
    bool screen_clouds;         // the clouds marched at a quarter of the view (their detail); else the panorama alone
    bool clouds_half;           // Epic: at half the view each way (a quarter of its pixels marched a frame): sharper edges
    // The sun's virtual shadow maps (vsm.c): levels (0: none), texels a side, PCSS taps, levels drawn whole a frame, the
    // sun's angular diameter (degrees); vsm_sun: the sun on them even when the other lights are traced
    int vsm_levels, vsm_res, vsm_taps, vsm_full_budget;
    float vsm_sun_angle;
    bool vsm_sun;
    // The local lights' shadow maps (lsm.c), used when their shadows aren't traced (Low, a GPU without ray tracing): the
    // lights with a map at once, the atlas's side, a face's largest side, the filter's taps (4 or 9), faces redrawn a frame
    int lsm_lights, lsm_atlas, lsm_res, lsm_taps, lsm_redraw;
    // The imported meshes' LODs (mesh_build.c, cull.comp): the error on screen a LOD may have (px). Epic 1, High 2,
    // Medium 4, Low 8, Cinematic 0.5 (a card thinned under ~4 px of radius at 1)
    float lod_error_px;
    // Temporal super resolution (render.c, tsr.comp): the share of the output's width and height rendered (1: native,
    // the temporal AA alone; 0: off, MSAA alone)
    float tsr_scale;
    // (Q17) Nanite Tessellation (tess.c): the displaced materials on; their DAG clusters diced to tess_px px per micro
    // edge (Epic 2, High 4, Medium 8), at most tess_max per base edge (1: displaced, not diced: Low), under tess_budget
    // million micro triangles a frame (the px scaled up past it)
    bool tessellation;
    float tess_px;
    int tess_max;
    float tess_budget;
    // (Q21) the distant view (farview.c): the terrain's far shadow (a heightfield of far_res texels a side over the
    // landscapes, read past the sun's virtual maps); the impostors (a card per far instance under impostor_px of screen
    // radius, atlases of impostor_res a side); fog_sky: the analytic fog's ambient light from the sky's horizon (0..1)
    bool far_shadow;
    int far_res;
    bool impostors;
    float impostor_px;
    int impostor_res;
    float fog_sky;
    // (N24-N26, 2026-11-27) light and color of the open field; render_scalability sets them (Low, Medium: all off; High,
    // Epic, Cinematic: on), each a cvar (cvars.c GI_*). Off: the frame bit-identical to before (render_ref*). Value fields
    // of the view (main thread: the host's RenderView.gi), copied into the frame each frame; nothing allocated here.
    // far_sky_occ: (N24) the terrain's large-scale sky occlusion strength 0..1 (r.SkyOcclusion.Terrain; farview.h
    //   FAR_SKY_OCC; needs far_shadow's heightfield). spec_occlusion: (N25) GI_SPEC_OCC (r.SpecularOcclusion).
    //   contact_local: (N25) GI_CONTACT_LOCAL, one local light's screen contact shadow (r.ContactShadows.Local).
    //   local_tone: (N26) the Post Process Volumes' Local Tone / Structure applied (tone.h; r.LocalTone); off: ignored
    float far_sky_occ;
    bool spec_occlusion;
    bool contact_local;
    bool local_tone;
} GiSettings;

// After the meshes exist: the BLAS of each mesh, the probe atlases, the pipelines (layout: render.c's). meshes: the
// BLAS ranges (render.c blas_meshes: each slot's .rlod Fallback LOD, see "The BLAS range" below), never R.meshes' LOD 0
bool gi_init(struct VkCtx* vk, VkPipelineLayout layout, const GpuBuf* vertices, uint32_t vertex_count, const GpuBuf* indices,
             const GiMesh* meshes, int nmeshes);
void gi_shutdown(struct VkCtx* vk);
bool gi_available(void);
bool gi_sw(void);     // (A1) the GI's rays by software: no ray queries on this GPU (sw_rt.c)
bool gi_traced(void); // the GI traces rays, by hardware or by software (the probes, the surface cache)
// (A2) whether the far probes are worth their cost: the scene reaches past the near grid around the camera
void gi_set_far_needed(bool need); // hardware ray queries
// The views render.c puts in its descriptor set (valid even without ray tracing: 1x1 stand-ins)
VkImageView gi_probe_irradiance_view(void);
VkImageView gi_probe_distance_view(void);
VkImageView gi_accum_view(void);
VkImageView gi_lightmap_view(int i); // 0: L0, 1: L1, 2: the walls around each texel (gi.glsl atlas_read)
GpuImage* gi_lightmap_image(int i);
// The lightmap images at side x side, cleared (gi_bake.c; render_rebind_descriptors after it)
bool gi_lightmap_resize(struct VkCtx* vk, uint32_t side);
bool gi_lightmap_make(struct VkCtx* vk, GpuImage out[3], uint32_t side); // (Q16: a thread's; then gi_lightmap_swap on the frame)
void gi_lightmap_swap(struct VkCtx* vk, GpuImage in[3]);
// The path tracer's accumulation image at the viewport's size (render.c calls it with its own targets)
bool gi_resize(struct VkCtx* vk, uint32_t w, uint32_t h);

// The frame's GI fields (probe grid around the camera, flags)
void gi_fill_frame(GpuFrame* fr, const float camera[3], uint32_t frame_index, const GiSettings* s, bool lightmaps);
// The scene's TLAS (which 0: the static scene; 1: the dynamic set, 0 when empty) from n instance descriptors on the GPU (render.c's tlas_fill.comp writes them): kept, refit (only
// transforms moved) or rebuilt; returns its device address, 0 without ray tracing. Recorded in cmd, ready for the
// compute and fragment shaders after it.
typedef enum GiTlasWork { GI_TLAS_KEEP = 0, GI_TLAS_REFIT, GI_TLAS_BUILD } GiTlasWork;
VkDeviceAddress gi_tlas(struct VkCtx* vk, VkCommandBuffer cmd, int which, VkDeviceAddress instances, uint32_t n, GiTlasWork work);
VkDeviceAddress gi_blas_address(int mesh); // the mesh's BLAS (0 without ray tracing)
// A BLAS of its own over vertices that change (a skin's, render.c): built the first time and every 64 updates (its
// quality), refit in between (fast build, update allowed). The vertices: stride GpuVertex, uint32 indices
typedef struct GiDynBlas {
    GpuBuf buf, scratch;
    VkAccelerationStructureKHR as;
    VkDeviceAddress addr;
    uint32_t prims, updates;
    uint32_t stride;    // the vertices' stride (0: GpuVertex)
    bool always_build;  // built every time (its indices change: a torn cloth), never refit
} GiDynBlas;
bool gi_dyn_blas_create(struct VkCtx* vk, GiDynBlas* b, uint32_t prims, uint32_t maxv);
void gi_dyn_blas_record(VkCommandBuffer cmd, GiDynBlas* b, VkDeviceAddress vertices, uint32_t maxv, VkDeviceAddress indices);
// (2026-11-24, item 4) many at once (one build call, n infos)
typedef struct GiDynBlasJob { GiDynBlas* blas; VkDeviceAddress vertices, indices; uint32_t maxv; } GiDynBlasJob;
void gi_dyn_blas_record_batch(VkCommandBuffer cmd, const GiDynBlasJob* jobs, uint32_t n);
void gi_dyn_blas_free(struct VkCtx* vk, GiDynBlas* b);
// A Masked mesh's BLAS rebuilt with an opacity micromap (data: 16 bytes a triangle, render.c's omm.comp); false: unchanged
bool gi_blas_omm(struct VkCtx* vk, int mesh, const GpuBuf* vertices, uint32_t vertex_count, const GpuBuf* indices, const GiMesh* m,
                 VkDeviceAddress data, uint32_t ntri, uint32_t level);
// The meshes changed (render_meshes_reload): every BLAS made again
void gi_rebuild_blas(struct VkCtx* vk, const GpuBuf* vertices, uint32_t vertex_count, const GpuBuf* indices, const GiMesh* meshes, int nmeshes);
// The same in two parts: the sizes, the buffers and the structures made on any thread (NULL: no ray tracing), then the
// builds recorded on the main thread with the GPU idle (the old BLAS replaced); drop: one not committed
typedef struct GiBlasPrep GiBlasPrep;
GiBlasPrep* gi_blas_prepare(struct VkCtx* vk, VkDeviceAddress vertices, uint32_t vertex_count, VkDeviceAddress indices, const GiMesh* meshes, int nmeshes,
                            const GpuVertex* cpu_v, const uint32_t* cpu_i); // (the CPU copy the clusters are made from, A8; NULL: at the commit)
void gi_blas_commit(struct VkCtx* vk, GiBlasPrep* p);
void gi_blas_drop(struct VkCtx* vk, GiBlasPrep* p);
// (2026-11-26) The commit without waiting (a reload while playing: render.c reload_poll): begin sends the builds (NULL:
// done here already, as gi_blas_commit); step, each frame: 1 still building, 0 the new BLAS in place (the old ones
// retired for the frames in flight; the job freed); drop: thrown away
typedef struct GiBlasJob GiBlasJob;
GiBlasJob* gi_blas_commit_begin(struct VkCtx* vk, GiBlasPrep* p);
int gi_blas_commit_step(struct VkCtx* vk, GiBlasJob* j, bool wait);
void gi_blas_job_drop(struct VkCtx* vk, GiBlasJob* j);

// (2026-11-27, R1 spawn_hitch) The static BLAS kept across reloads, by the mesh's id: a reload builds only the meshes
// new to the renderer (or whose content changed) and keeps the BLAS / CLAS of every other one, wherever its slot moved.
//
// Lotes (batches). Every build (gi_init, a full rebuild, the new meshes of one reload) makes ONE batch: the classic
// path's pool buffer (one GpuBuf, every AS of the batch at its offset) or the clusters' RtcSet (rt_clusters.h: its CLAS
// and its cluster BLAS, never referencing another batch's). gi.c keeps them in a fixed table of GI_BLAS_MAX_BATCHES
// (static, main thread): each with the count of installed slots that point at it (refs) and its bytes. A slot's BLAS
// is either a batch's (its AS handle created in the pool, or a cluster BLAS address inside the RtcSet) or its own (an
// opacity-micromap BLAS, gi_blas_omm: own GpuBuf + micromap, the batch's ref dropped when it replaced a batch's).
// Posse: batch table, slot table and keys = gi.c, main thread only; freed only through gpu_retire (render_gpu.h),
// never with vkDeviceWaitIdle: the frames in flight (RE_FRAMES_IN_FLIGHT) may still trace the old TLAS.
//
// The key: the mesh's id (render_mesh_id: its file's vpath, "#k" for a section; 0..4 the shapes; the impostor card)
// plus a 64-bit hash of exactly what the BLAS is built from (gi_mesh_hash). Same id + same hash: reused. Same id,
// other hash (reimported, its .rlod Fallback LOD changed): built again in the new batch, the old one retired. An id
// gone from the new list (mesh removed): retired. An id repeated in the new list: the second one built.
// The slots themselves always change (render.c's MeshStage renumbers them): never skip sending the instances again
// (R.scene_valid = false stays), nor mw_pending_drop() / R.mesh_gen++ in stage_upload.
#define GI_BLAS_MAX_BATCHES 16
typedef struct GiMeshKey {
    uint32_t id;        // render_mesh_id(slot) of the stage being built
    uint32_t tris;      // index_count / 3 of the range the BLAS is built from (a quick reject before the hash)
    uint64_t hash;      // gi_mesh_hash (0: unknown, never matches)
} GiMeshKey;
_Static_assert(sizeof(GiMeshKey) == 16, "GiMeshKey: 16 bytes (copied in arrays of RE_MAX_MESHES)");
_Static_assert(offsetof(GiMeshKey, hash) == 8, "GiMeshKey.hash at 8");
// The hash of one mesh's BLAS input, any thread, pure (reads only v and idx): index_count, then its indices as they
// are (relative to vertex_offset), then the positions' bits (GpuVertex.pos, 12 bytes) of the vertices
// [vertex_offset, vertex_offset + the largest index]. Independent of where the mesh sits in the buffers (its
// first_index and vertex_offset are not hashed): a mesh that only moved keeps its hash. Never 0 (0 is "unknown").
// The same function in gi_blas_prepare_reuse (the worker's stage) and at a full build's install (render_cpu_mesh_data).
uint64_t gi_mesh_hash(const GpuVertex* v, const uint32_t* idx, const GiMesh* m);
// The installed keys handed to a reload's worker (main thread; render_meshes_reload_async copies them into its
// MeshStage before async_run, and again for the RL.again one at reload_finished). Writes at most cap keys and returns
// how many; a slot whose BLAS has an opacity micromap, or whose key is unknown, is left out (built again: today's
// behavior for the Masked meshes, render.c remakes their micromaps). *full: true asks the worker for a full rebuild
// (no reuse): the batches in use >= GI_BLAS_MAX_BATCHES / 2, or the dead bytes (batches' bytes no installed slot
// uses) above the live ones, or the software BVHs / no ray tracing (then it returns 0). The full rebuild compacts:
// at its install every old batch reaches refs 0 and is retired.
int gi_blas_snapshot(GiMeshKey* out, int cap, bool* full);
// gi_blas_prepare with reuse (any thread: the reload's worker). ids[i]: render_mesh_id of the stage's slot i (NULL:
// no reuse, the same as gi_blas_prepare). have / nhave: gi_blas_snapshot's copy (never G's table: it is the main
// thread's); full: its flag. Each mesh's key computed here (gi_mesh_hash on cpu_v / cpu_i; NULL cpu data: no reuse).
// Only the meshes whose key is not in have are sized / clustered (rtc_prepare on that subset, their absolute
// offsets kept) into ONE new batch; zero new meshes is valid (no pool, no RtcSet, no batch). Allocates on this thread
// (calloc): the prep, the new batch's buffers (classic path), and the retire bundle the install fills (room for
// RE_MAX_MESHES slots + GI_BLAS_MAX_BATCHES batches) plus the GiBlasJob itself, so that commit_begin / step allocate
// nothing on the main thread (no malloc in the frame). Freed by gi_blas_commit_step (0) / gi_blas_job_drop / gi_blas_drop.
GiBlasPrep* gi_blas_prepare_reuse(struct VkCtx* vk, VkDeviceAddress vertices, uint32_t vertex_count, VkDeviceAddress indices,
                                  const GiMesh* meshes, const uint32_t* ids, int nmeshes, const GpuVertex* cpu_v,
                                  const uint32_t* cpu_i, const GiMeshKey* have, int nhave, bool full);
// The commit of a prep with reuse: the same gi_blas_commit_begin / gi_blas_commit_step / gi_blas_job_drop /
// gi_blas_commit (signatures unchanged). begin (main thread) records the new batch's builds with gpu_begin_ordered
// (after the stage's copies, reload_begin's stage_copies, on the same queue) and submits them (gpu_once_submit /
// rtc_commit_begin's rounds): nothing waited for. step (main, each frame at reload_poll, before reload_install_meshes)
// installs only once every round is done (gpu_once_done / rtc_commit_step without waiting), in that same frame:
//   1. the new slot table made in G's second table (static, no malloc): each slot whose key is installed now takes
//      that old slot's Blas (looked up by key at THIS moment, not by the snapshot's slot: a sync reload may have run in
//      between) and its batch's refs++; each other slot takes its BLAS from the new batch (refs++);
//   2. a reused key no longer installed (the snapshot went stale): those slots built here, classic, waited for
//      (gpu_begin_once, rare: an "aviso" printed), never left with address 0;
//   3. every old slot not taken: its AS handle (and own OMM buffer / micromap) into the prep's retire bundle, its
//      batch's refs--; each batch at refs 0: its pool / RtcSet into the bundle, its table entry freed;
//   4. the tables swapped, the keys stored with the slots, gpu_retire(bundle) once (destroyed by the retire thread
//      when the timeline passed the frames in flight; the bundle's fn uses G.destroy_as / G.destroy_mm: render.c's
//      collects run before gi_shutdown, as today), gi_stats' blas_* updated.
// The caller then renumbers the meshes (reload_install_meshes) and sends every instance again (the TLAS rebuilt the
// next frame, GI_TLAS_BUILD: its instances take gi_blas_address(new slot)). gi_blas_omm on a batch's slot: that batch's
// refs-- (its AS handle retired, not destroyed now). A full build without keys (gi_init, gi_rebuild_blas,
// clusters_try): one batch with every mesh, the keys computed at its install from render_cpu_mesh_data and
// render_mesh_id (the same GiMesh ranges the build used); gi_shutdown frees every batch (the GPU idle there).
//
// The BLAS range (2026-11-27, R1, decided): every static BLAS of slot s, in every path, is built from ONE range, render.c
// blas_mesh(s): the coarsest LOD still holding the .rlod Fallback share of LOD 0's triangles (the shapes and Fallback
// 100 / 0: LOD 0). That is gi_init (blas_meshes, not LOD 0: else the 1st reload's keys never match and it builds every
// Fallback < 100 mesh again), gi_rebuild_blas, gi_blas_prepare(_reuse), clusters_try (the ranges gi.c kept from its
// last full build) and gi_blas_omm (omm_update's job first_index / ntri and its GiMesh from blas_mesh(s), not
// R.meshes[s]). Like Unreal's ray tracing on the Nanite fallback mesh: the author's per-asset choice, the same rays at
// the opening and after any reload. The hit's triangle: rt.glsl reads ib[inst.ids.z + prim * 3] (closest_in's prim:
// the primitive index, or the cluster BLAS's geometry index - 1, both relative to the range's first_index), so
//   - GpuInstance.ids[2] of every instance traced through the slot's static BLAS (instance_of, the crowd's templates)
//     = blas_mesh(s).first_index in the buffers installed now (render.c R.mesh_rt_first[s]), never R.meshes[s]'s;
//     the bone skins keep R.lods[mesh][rt_lod] (their own BLAS), the soft bodies / Spline Meshes LOD 0 (theirs);
//   - GpuMeshInfo.lod_count bits MESH_INFO_BLAS_LOD_SHIFT = blas_mesh(s)'s LOD (R.mesh_rt_lod[s]): mesh.vert's rl for
//     an instance without INST_SKINNED (its rays start max(drawn LOD, BLAS LOD)'s error off: no acne on the coarse BLAS).
// Posse: R.mesh_rt_first / R.mesh_rt_lod (uint32_t / uint8_t [RE_MAX_MESHES], render.c's static R, nothing allocated):
// written on the main thread by blas_meshes at every install (build_meshes before gi_init, reload_install_meshes),
// in the same step as R.meshes, before the instances are sent again; read by the instance jobs of the frames after.
// A reused BLAS (same key: same index_count and indices, so the same LOD) takes the new stage's first_index there.
VkDeviceAddress gi_probe_rays_address(void);
VkDeviceAddress gi_probe_state_address(void);
// The probes' rays and update (a quarter of the probes per frame, all during a bake), or the baked volume put back in
// the atlases; the descriptor set and push constants are render.c's
void gi_update_probes(VkCommandBuffer cmd, VkDescriptorSet set, const Push* push, const GpuFrame* fr);
// The path tracer into the HDR target (storage binding 8), accumulating while sample > 0
void gi_path_trace(VkCommandBuffer cmd, VkDescriptorSet set, const Push* push, uint32_t w, uint32_t h);
void gi_view2(VkCommandBuffer cmd, VkDescriptorSet set, const Push* push, uint32_t w, uint32_t h); // (render_view2: push.pass / pad = its parameters' address)
// The contact GI's sources: each occluder's light (occluder_light.comp) for the main pass; ray tracing only (the flag
// GI_CONTACT_BOUNCE says the main pass may read it)
void gi_light_occluders(VkCommandBuffer cmd, VkDescriptorSet set, const Push* push, GpuFrame* fr);
// The probes cleared (a level opened, the GI turned on): they rebuild from zero
void gi_reset_probes(void);

// The baked probe volume (notas-dev/gi.md, layer 2): during Build Lighting the probe grid is fitted to the Static
// meshes' bounds and every probe is traced each frame against them only; at the end its atlases are kept (host
// memory) and saved in the .rlight. It lights what has no lightmap when the dynamic probes are off or the GPU has no
// ray tracing (then nothing is traced: the atlases are sampled as they are).
typedef struct GiVolume {
    int32_t min[3];
    float spacing;
} GiVolume;
void gi_volume_bake_begin(const float lo[3], const float hi[3]);
// (Q16) a bake in the game (runtime_lighting.c): the bake's probes traced a stride at a time, as the dynamic ones (1: all
// each frame, the editor's Build Lighting)
void gi_volume_bake_stride(uint32_t stride);
void gi_bake_set_no_emissive(bool on); // (Lighting Levels, sublevels.c) the next bakes: rays see no emissive (summed with a base bake that has it)
// The bake ended: keep (the atlases copied in cmd, readable once that frame is done) or drop the volume
void gi_volume_bake_end(VkCommandBuffer cmd, bool keep);
bool gi_volume_present(void);
const GiVolume* gi_volume(void);
// The atlases (irradiance RGBA16F then distance RG16F, PROBES_X*PROBES_Z*10 x PROBES_Y*10 each)
const void* gi_volume_data(size_t* bytes);
size_t gi_volume_bytes(void);
void gi_volume_dims(uint32_t* w, uint32_t* h); // the probe atlas's size (its irradiance: RGBA16F)
// A volume from a file (the probe images at full size even without ray tracing: render_rebind_descriptors after it)
bool gi_volume_load(struct VkCtx* vk, const GiVolume* v, const void* data, size_t bytes);
void gi_volume_clear(void);

typedef struct GiStats {
    uint32_t probes, probes_per_frame, rays_per_frame;
    uint32_t tlas_instances, tlas_builds, tlas_refits;
    // (2026-11-27, R1) the last BLAS install (gi_blas_commit_step / a full build): slots reused, built in the new
    // batch, built waiting (stale snapshot); the batches in use; their bytes used by a slot / by none (MB)
    uint32_t blas_reused, blas_built, blas_built_sync, blas_batches;
    float blas_live_mb, blas_dead_mb;
} GiStats;
const GiStats* gi_stats(void);
// The probe slots' check (the measures, --bench): on, the GPU's count of probes that found another cell of the grid
// in their slot is copied back each frame; gi_probe_collisions: how many since it was turned on (0 when right)
void gi_probe_check(bool on);
uint32_t gi_probe_collisions(void);
