// (2026-11-26, lote 2) Merge Actors (Unreal's Actor > Merge Actors): the selected Static Mesh actors' meshes (every
// section, LOD 0, in the world) joined into one Static Mesh asset with a section per material (a slot each, up to
// RMESH_MAX_SECTIONS; its LODs made again), placed as one actor at the selection's bottom middle; the originals removed
// (Ctrl+Z brings them back). Fewer draws: one actor and a piece per extra material instead of one per actor.
// notas-dev/modelagem.md "Merge Actors".
#pragma once
#include <stdbool.h>
#include <stddef.h>

#include "ecs.h"

struct Editor;

typedef struct MergeInfo {
    uint32_t actors, sections, tris; // (joined; their materials' sections)
    uint32_t material[8];
    float pivot[3];       // the new actor's place (world)
    double ms;            // the merge's CPU time (the file written included)
    char vpath[512];      // the new mesh's "/Content/..." path
} MergeInfo;

// The selection merged (the Actor menu's Merge Actors): the new actor selected; msg: what happened (TR'd)
Entity merge_actors_selected(struct Editor* ed, double now, MergeInfo* info, char* msg, size_t cap);
// --merge-actors-test (the suite's merge_actors, on the GPU's renderer: the meshes read back): prints, true: passed
bool merge_actors_selftest(struct Editor* ed);
