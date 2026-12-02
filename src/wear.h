// (N23, "maquinas de fotografia"; notas-dev/materiais.md "Pintura de maquina", veiculos.md "Sujeira e lama") The wear of a
// machine's surfaces, modular: the dev bakes it on his own meshes (the importer, or the Static Mesh viewer's "Bake Wear" on
// any .rmesh: it needs only the geometry) and picks a Wear kind and its values on his own materials (.rmat "wear"; a
// Material Instance may override them). Nothing is drawn for a mesh or material without it.
//
//   The mesh's part (.rmesh v6, RMESH_WEAR, render.h): two words a vertex, baked once on the import's worker
//     word 0 (unorm4x8): x the convexity around it (0 flat/concave .. 1 a sharp outer edge, smoothed over radius_cm),
//                        y the cavity (0 .. 1 an inner crease, a tread's groove), z the ambient occlusion (1 open .. 0
//                        closed: by the mesh itself), w 0 (reserved)
//     word 1: the exact edge (a low-poly panel's corners all "edge" would wear the whole panel by the vertex values alone):
//             bits 0-15 the vertex's altitude to the opposite side of its triangle (cm, mesh space, half float), bits 16-17
//             its corner in that triangle (0-2; 3: none, word 1 unused), bits 18-20 the triangle's convex creases (bit i:
//             the side opposite corner i, normals past crease_deg). Only a vertex in a single LOD 0 triangle has it (the
//             meshes up to MESH_ATLAS_MAX_TRIS: a UV2 cell per triangle, never welded); a welded one (dense, skinned) 0,
//             its convexity is fine enough. mesh.vert sends per corner i the altitude (crease) or WEAR_EDGE_FAR into
//             component i, 0 or WEAR_EDGE_FAR into the others: interpolated, component i is the distance (cm) to that side
//   The GPU: the words in R.morphs (render.c's mesh words) from GpuMeshInfo.wear_first (UINT32_MAX: none), read by
//     mesh.vert in the RE_EXT pipelines only (index wear_first + 2 * (gl_VertexIndex - vertex_offset.x)); LOD > 0 drops
//     word 1 (the simplified triangles share vertices: corner 3)
//   The material's part (MatWear, below): GpuMatWear, a table after GpuMatAff in the materials' buffer (MATX_WEAR in
//     e6.w, shaders/mat_ops.h); mesh.frag wear_shade after the material, before the extra lobes (the worn paint loses its
//     coat) and before dirt_shade (dirt.h: the dust and the caked mud sit in the cavity and the low AO)
//
// Ownership: MeshBuilt.wear (mesh_build.h) malloc'd by wear_bake's caller, freed by mesh_built_free; the GPU copy is a
// range of R.morphs (render.c, made and destroyed by render_meshes_reload after the GPU idles, as the vertex colors). The
// GpuMatWear blocks live in material.c's mapped buffer (mat_init .. mat_shutdown), written on the main thread only by the
// slot's write (as the GpuMatAff block: an edit lands in the next frame, a frame in flight may see either value).
// Thread: the bake on any worker; MatWear and its pack on the main thread (the Material Editor, mat_load, Blueprints).
// Budget (1440p, the dev GPU; wear + the 3 dirt layers on a dirty tractor filling the view): Alto 0.10 ms, Epico 0.15,
// Cinematico 0.20 (--wear-test measures the main pass with and without; render_shader_spill() <= 64 bytes, the
// shader_spill test's limit: mesh_rt + mesh_rt_t spilled 64 before the wear; the user's ok, 2026-11-27).
#pragma once
#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>

struct MeshBuilt;

#define WEAR_WORDS 2u               // per vertex (RMESH_WEAR)
#define WEAR_EDGE_FAR 1.0e4f        // cm: "no crease on that side" (mesh.vert; past any edge width)
#define WEAR_CORNER_NONE 3u

// --- the bake (import worker or the Static Mesh viewer's button; never in a frame) ---
typedef struct WearBakeOptions {
    float radius_cm;   // the convexity and cavity smoothed over it (default 2)
    float crease_deg;  // a side whose two faces' normals differ by more is a crease (default 30)
    uint32_t ao_rays;  // per vertex, cosine hemisphere against the mesh itself (default 32; 0: z = 1)
    float ao_dist_cm;  // the rays' length (default 50)
} WearBakeOptions;
void wear_bake_defaults(WearBakeOptions* o);
// out: WEAR_WORDS * m->nv words, the caller's (NULL m->idx or no triangles: false). By position (the per-triangle
// vertices of a small mesh share nothing): the same place gets the same x, y, z. The jobs (jobs.h) split the vertices;
// no GPU, no global state: any thread, two bakes at once fine. ~1 s for 1 M vertices at 32 rays is the target
bool wear_bake(const struct MeshBuilt* m, const WearBakeOptions* o, uint32_t* out);

// the words packed and read the same way on both sides (the test, the viewer's preview)
static inline uint32_t wear_pack0(float convex, float cavity, float ao) {
    uint32_t a = (uint32_t)(convex < 0 ? 0 : convex > 1 ? 255 : convex * 255.0f + 0.5f);
    uint32_t b = (uint32_t)(cavity < 0 ? 0 : cavity > 1 ? 255 : cavity * 255.0f + 0.5f);
    uint32_t c = (uint32_t)(ao < 0 ? 0 : ao > 1 ? 255 : ao * 255.0f + 0.5f);
    return a | b << 8 | c << 16;
}
static inline uint32_t wear_pack1(uint16_t altitude_half, uint32_t corner, uint32_t creases) {
    return (uint32_t)altitude_half | (corner & 3u) << 16 | (creases & 7u) << 18;
}

// --- the material's part (Material.wear, material.h) ---
enum {
    WEAR_NONE = 0,   // nothing (the default; the .rmat keeps no "wear")
    WEAR_PAINT,      // Pintura de maquina: the material's own base and coat (flakes too), worn to bare metal on the edges
                     // in chips, rust where bare and in the cavities
    WEAR_METAL,      // metal nu: polished on the edges (rougher in the cavities), rust by rust_amount
    WEAR_RUBBER,     // borracha: aged (greyer, rougher), dust in the cavities
    WEAR_TIRE,       // pneu: rubber, and the tread's grooves (the cavity) filled by the caked mud by the actor's clog (dirt.h)
    WEAR_GLASS,      // vidro: the actor's dust over it, more low and by the frame (AO); the drops: its Wet Surface node
    WEAR_KIND_COUNT
};
typedef struct MatWear {
    uint8_t kind;          // WEAR_
    float edge_wear;       // 0..1 how worn the edges are (PAINT: to bare metal; METAL: polished)
    float edge_width_cm;   // the worn band's width from a crease (0.2 .. 5; the convexity alone past it)
    float chip_scale_cm;   // the chips' noise size (0.5 .. 20)
    float chip_contrast;   // 0..1 smooth wear .. sharp chips
    float bare_color[3];   // linear: the metal under the paint
    float bare_rough;      // 0..1
    float rust_amount;     // 0..1 (PAINT: where bare; METAL: over it)
    float rust_cavity;     // 0..1 the rust's share in the cavities and the low AO
    float rust_color[3];   // linear
    float cavity_dirt;     // 0..1 the grime in the cavities without any dirt.h level (old machine)
    float age;             // 0..1 RUBBER / TIRE: greyer and rougher; PAINT: the coat dulled
    float clog_strength;   // 0..1 TIRE: how much of the groove the actor's clog fills; GLASS: the dust's opacity scale
} MatWear;
// The presets (the Farm plugin's "Machine Paint" etc. and the Material Editor's list); kind set too
enum {
    WEAR_PRESET_NEW_PAINT = 0, WEAR_PRESET_WORKED_PAINT, WEAR_PRESET_OLD_PAINT, WEAR_PRESET_BARE_METAL,
    WEAR_PRESET_RUSTY_METAL, WEAR_PRESET_RUBBER, WEAR_PRESET_TIRE, WEAR_PRESET_GLASS, WEAR_PRESET_COUNT
};
void mat_wear_preset(MatWear* w, int preset);
const char* mat_wear_preset_name(int preset); // (English key; TR() it)
void mat_wear_defaults(MatWear* w);           // WEAR_NONE with WEAR_PRESET_WORKED_PAINT's values under it

// The GPU's block per material slot (shaders/mat_common.glsl GpuMatWear, scalar; the table after GpuMatAff:
// MAT_WEAR_BASE = MAT_AFF_BASE + sizeof(GpuMatAff) * MAT_GPU_SLOTS, material.c; the buffer grows by 320 KB). The GLSL:
//   struct GpuMatWear { vec4 w0, w1, w2, w3, w4; };
//   GpuMatWearBuf { GpuMaterial m[MAT_EXT_BASE]; GpuMatExt x[MAT_EXT_BASE]; MatToonPad t[MAT_EXT_BASE]; GpuMatAff a[MAT_EXT_BASE]; GpuMatWear w[]; }
typedef struct GpuMatWear {
    float w0[4];  // kind, edge_wear, edge_width_cm, chip_scale_cm
    float w1[4];  // bare_color rgb, bare_rough
    float w2[4];  // rust_color rgb, rust_amount
    float w3[4];  // rust_cavity, cavity_dirt, age, clog_strength
    float w4[4];  // chip_contrast, 0, 0, 0 (reserved)
} GpuMatWear;
_Static_assert(sizeof(GpuMatWear) == 80, "GpuMatWear: mat_common.glsl's (5 vec4, scalar)");
_Static_assert(offsetof(GpuMatWear, w4) == 64, "GpuMatWear layout");
void mat_wear_pack(const MatWear* w, GpuMatWear* out); // (WEAR_NONE: all 0; MATX_WEAR clear)

// --- quality (GpuFrame.dirt_quality, render_gpu.h: the project's preset, written by render.c once a frame) ---
//   0 Baixo: no wear, dirt as N15 (dust + wet splash)   1 Medio: wear by the vertex values (no exact edge, no chips'
//   2nd octave), 3 dirt layers without cracks   2 Alto: + the exact edge, the chips   3 Epico: + the caked mud's cracks
//   (a normal), the glass's dust   4 Cinematico: + the tire's clog with its own relief
enum { WEAR_Q_LOW = 0, WEAR_Q_MEDIUM, WEAR_Q_HIGH, WEAR_Q_EPIC, WEAR_Q_CINEMATIC };

// --wear-test (wear_test.c): the bake (a cube: convexity ~1 on its 12 edges, cavity 0, AO ~1; an L block: cavity and
// AO < 0.8 in the inner corner; a 2-triangle quad: corner and crease bits right), .rmesh v6 round trip and a v5 file
// opening with no wear, MatWear .rmat round trip and a v1 .rmat with kind NONE, the presets, the dirt words (dirt.h),
// then the scene "machine_wear": a tractor of four materials (paint, metal, tire, glass) dirty, its picture against the
// reference and the main pass's ms with wear and dirt on and off at each quality (the budget above)
bool wear_selftest(void);
