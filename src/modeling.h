// (2026-11-26, lote 2) Modeling Mode (Shift+5): an editable copy of a Static Mesh's triangles (shared positions, a UV per
// corner, a PolyGroup per triangle) and Unreal's PolyEdit operations on the selected PolyGroups (extrude, inset, bevel,
// delete, merge), an edge loop where a plane cuts the mesh, mirror, booleans between two actors (BSP CSG), saved as a
// .rmesh of the current version (v1-v5 open: rmesh_read). No GPU here: modeling_ui.c draws and drives it.
// notas-dev/modelagem.md.
#pragma once
#include <stdbool.h>
#include <stdint.h>

#include "render_gpu.h"

struct MeshBuilt;

typedef struct ModelMesh {
    float (*p)[3];  // positions (shared by the triangles)
    uint32_t np, pcap;
    uint32_t (*t)[3]; // triangles (into p), counter-clockwise seen from outside
    float (*uv)[6];   // each triangle's corners' UV
    uint32_t* g;      // each triangle's PolyGroup
    uint32_t nt, tcap;
    uint32_t ngroups; // (groups are 0..ngroups-1)
} ModelMesh;

void model_free(ModelMesh* m);
bool model_copy(ModelMesh* dst, const ModelMesh* src);
// From indexed vertices (a mesh's LOD 0 as the renderer or rmesh_read has it): positions welded (within 1e-4 cm), the
// PolyGroups made by angle (model_regroup 1 degree: the flat faces)
bool model_from_vertices(ModelMesh* m, const GpuVertex* v, uint32_t nv, const uint32_t* idx, uint32_t ni);
bool model_from_file(ModelMesh* m, const char* path); // a .rmesh of any version (v1-v5; section 0)
// PolyGroups again: the triangles joined across an edge whose normals differ less than angle_deg
void model_regroup(ModelMesh* m, float angle_deg);
// The operations on the PolyGroups whose sel[g] is set (sel: ngroups bytes). False: nothing done (no face selected)
bool model_extrude(ModelMesh* m, const uint8_t* sel, float distance);
bool model_inset(ModelMesh* m, const uint8_t* sel, float width, float height); // (the ring: new groups)
bool model_bevel(ModelMesh* m, const uint8_t* sel, float width);               // (a 45 degree chamfer of the faces' edges)
bool model_delete_faces(ModelMesh* m, const uint8_t* sel);
bool model_merge_faces(ModelMesh* m, const uint8_t* sel); // (one PolyGroup)
// An edge loop where the plane local axis = at cuts the mesh (every triangle it crosses split; the groups kept)
bool model_loop_cut(ModelMesh* m, int axis, float at);
// Mirrored across the local plane axis = 0 (the copy joined at the plane; the faces lying on it removed)
bool model_mirror(ModelMesh* m, int axis);
// Booleans: A and B (each with its object -> world rows) into out, in A's space. B's groups after A's
enum { MODEL_BOOL_UNION = 0, MODEL_BOOL_SUBTRACT, MODEL_BOOL_INTERSECT, MODEL_BOOL_COUNT };
bool model_boolean(ModelMesh* out, const ModelMesh* a, const float ra[3][4], const ModelMesh* b, const float rb[3][4], int op);
// (2026-11-26) The boolean's roles from the usable actors in the order they were picked: the first is A (kept, modeled),
// the next one B (it cuts: Subtract is A minus B, and B is the one used up), as Unreal's Boolean tool. 0: none
void model_bool_roles(const uint32_t* picked, uint32_t n, uint32_t* a, uint32_t* b);

// Measures (the tests' oracles): the enclosed volume (cm³, divergence), the surface (cm²), the edges used by one
// triangle only (0: closed), the bounds
double model_volume(const ModelMesh* m);
double model_area(const ModelMesh* m);
uint32_t model_open_edges(const ModelMesh* m);
void model_bounds(const ModelMesh* m, float mn[3], float mx[3]);
uint32_t model_group_tris(const ModelMesh* m, uint32_t group);
// The group under a ray in local space (-1: none), t its distance
int model_pick(const ModelMesh* m, const float ro[3], const float rd[3], float* t);
// The edges to draw (position pairs into out, up to cap; their count): mark NULL: every edge between two PolyGroups (or
// open); else the outline of the marked groups (mark[g]: an edge of a marked triangle whose other side is not marked)
uint32_t model_edges(const ModelMesh* m, const uint8_t* mark, uint32_t (*out)[2], uint32_t cap);

// Corners for mesh_build (normals smoothed across edges under 40 degrees, a UV2 cell per triangle) and the .rmesh
bool model_to_built(const ModelMesh* m, struct MeshBuilt* out);
bool model_save(const ModelMesh* m, const char* path);
// A UV2 cell per triangle (two to a square cell, the importers' layout) over corners laid one per triangle
void model_corners_uv2(GpuVertex* corners, uint32_t ntri);
uint32_t model_oct_encode(const float n[3]);
void model_oct_decode(uint32_t o, float n[3]);

// --model-test <extrude|bool> (the suite's model_extrude, model_bool; no GPU): prints, true: passed
bool model_selftest(const char* which, const char* scratch);
