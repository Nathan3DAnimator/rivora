// (2026-11-26) Material slots (render.h RMESH_SECTIONS, components.h CStaticMesh.slot_material): a Static Mesh whose mesh
// has several sections draws its section 0 itself and each other section by a piece it owns (CAttach ATTACH_SECTION, node:
// the section), a Static Mesh of that section's mesh with that slot's material, at the actor's place. Everything that
// works on a Static Mesh entity (the instances, the shadows, the rays and their BLAS, the surface cache, the lightmap, the
// static collision, the selection's one outline: CAttach) works on each section. notas-dev/materiais.md "Slots de material".
#pragma once
#include <stdbool.h>
#include <stdint.h>

#include "ecs.h"

struct CStaticMesh;

// Each frame (the editor's and the game's, before drawing): when the world changed, the pieces made or cleared to
// match each Static Mesh's sections, and kept on it (its place, its look, its slots' materials). Its cost in ms (stats)
void mesh_sections_update(World* w);
// A slot's material on an actor: its own (slot 0: material; k: slot_material[k - 1]), else its mesh's file's (the
// importer's, Content's ".<mesh>.mat" line k); 0: the colors
uint32_t mesh_sections_material(const struct CStaticMesh* sm, uint32_t slot);
// The count of a Static Mesh's material slots (its mesh's sections; 1 for a mesh of one, or a basic shape)
uint32_t mesh_sections_count(uint32_t mesh_id);
// The mesh's file's own materials per slot (the editor sets content_mesh_materials; the game: the actors keep theirs)
void mesh_sections_set_defaults(uint32_t (*fn)(const char* mesh_vpath, uint32_t* out, uint32_t cap));
typedef struct MeshSectionStats {
    uint32_t actors, pieces, made, cleared;
    double ms;      // the last update's
    double sync_ms; // (2026-11-26) the last frame's without a change: the pieces compared with their owners
} MeshSectionStats;
const MeshSectionStats* mesh_sections_stats(void);
// --mesh-sections-test (the suite's mesh_sections, no GPU): a two-section .rmesh written and read back (and as one mesh
// by the old reader), a v4 file still read; prints, true: passed
bool mesh_sections_selftest(const char* scratch);
// (2026-11-26) the material_slots test: an owner's slot changed as the Details changes it (no change logged), its piece
// must wear material (a material other than its own) and go back; prints, true: passed
bool mesh_sections_slot_check(World* w, uint32_t material);
