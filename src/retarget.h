// (Q23-2, 2026-11-26) The IK Retargeter, as Unreal's: an animation made for one skeleton played on another. A
// .rretarget asset (JSON, versioned) names a source and a target Skeletal Mesh and maps their bones by role (the rig
// detection, rig_detect.h: what each bone IS, whatever the rig calls it), each map entry editable; a retarget pose (an
// offset rotation per target bone, on top of the automatic alignment of the two bind poses: a T pose onto an A pose);
// the pelvis' travel scaled by the hips' heights; IK on the feet (they plant where the source plants them, the stride
// scaled) and optionally on the hands. A pose is moved bone by bone in the mesh's space: each mapped target bone turns
// from its (aligned) bind as its source bone turned from its own bind; the unmapped keep their bind.
// Used three ways: the editor (a table of the map, a preview of both side by side, Export Animations: every sequence of
// the source saved for the target, RTG_<name>), the game (anim.c: a sequence of another skeleton played on a mesh with
// a retargeter between them is retargeted as it's sampled), and the test --retarget-test.
// notas-dev/ikrig.md "IK Retargeter".
#pragma once
#include <stdbool.h>
#include <stdint.h>

#include "anim.h"

#define RETARGET_VERSION 1
#define RETARGET_MAX_MAP 96

typedef struct RetargetEntry {
    char role[24];               // the charmap role's code ("hips", "upper_arm.L"; "" a bone mapped by hand)
    char src[ANIM_NAME], dst[ANIM_NAME];
    float pose[3];               // the retarget pose: degrees (pitch, yaw, roll) on the target bone, past the alignment
} RetargetEntry;

typedef struct Retargeter {
    char name[ANIM_NAME], path[512];
    uint32_t hash;
    char source[ANIM_NAME], target[ANIM_NAME]; // the Skeletal Meshes' names
    uint32_t n;
    RetargetEntry map[RETARGET_MAX_MAP];
    bool ik_feet, ik_hands, auto_align;
    float pelvis_scale; // the pelvis' travel times this (0: the hips' heights, target / source)
    bool dirty;
    // made by retarget_prepare (not saved)
    const SkelMesh *rs, *rd;
    bool ready;
    // (no bone limit, anim_bones.h) sized by the target's bone count in retarget_prepare_with (main thread, a load: never in
    // a frame); kept across retarget_auto / the editor's remap. A Retargeter is never copied by value into another one
    AnimBoneId* src_of;                  // per target bone its source bone (-1: its bind)
    float (*rel)[4];                     // per mapped target bone: conj(source bind world) x aligned target bind world
    uint32_t cap;                        // the bones src_of / rel hold
    float k;                             // the scale of the travel (target hips height / source)
    AnimBoneId hips_s, hips_d;
    AnimBoneId leg_s[2][3], leg_d[2][3]; // thigh, shin, foot (left, right; -1 none)
    AnimBoneId arm_s[2][3], arm_d[2][3]; // upper arm, forearm, hand
    uint32_t version;                    // bumped by each prepare (the anim.c cache)
} Retargeter;

// A new retargeter between two Skeletal Meshes, its map made from their rigs' roles (auto align, IK on the feet)
void retarget_auto(Retargeter* r, const SkelMesh* src, const SkelMesh* dst);
// The map resolved on the two meshes (by name: anim_mesh_name, or the ones given): their binds, the alignment, the scale.
// False: a mesh is missing or nothing maps
bool retarget_prepare_with(Retargeter* r, const SkelMesh* src, const SkelMesh* dst);
bool retarget_prepare(Retargeter* r);
// A source pose (its local transforms) as the target's (both the meshes' bone counts); thread safe once prepared
void retarget_pose(const Retargeter* r, const AnimXf* src_local, AnimXf* dst_local);
// The asset (version 1): saved to its path (disk), loaded from a "/Content/..." path (kept; NULL: none or unreadable)
bool retarget_save(Retargeter* r);
Retargeter* retarget_load(const char* vpath);
// Every .rretarget under the Content folder (anim.c's scan calls it), a new file's too (rescan)
void retarget_scan(const char* content_root_disk);
uint32_t retarget_count(void);
Retargeter* retarget_at(uint32_t i);
// A retargeter from a source skeleton's name to a target mesh's (prepared), NULL: none. The game's: anim.c asks once per
// sequence and mesh (cached)
const Retargeter* retarget_find(const char* source, const char* target);
// (lote 3 terror, N9) the retargeter between two meshes for a shapeshift: the project's, else one made by their rigs'
// roles (retarget_auto) the first time, kept in memory (not saved) so the sequences of the source play on the target
// too. NULL: no room, or nothing maps
const Retargeter* retarget_live(const SkelMesh* src, const SkelMesh* dst);
// Every sequence made for the source (its skeleton) saved for the target (RTG_<name> in folder, a disk path): their
// count (up to max: 0 all). seconds: the time taken
uint32_t retarget_export(const Retargeter* r, const char* folder_disk, uint32_t max, double* seconds);
// A new .rretarget at disk_path for a Skeletal Mesh (the Content Browser's right click on the target): from the
// Mannequin, or the given source; its map by roles. False: no mesh, or not written
bool retarget_create(const char* target_vpath, const char* source_name, const char* disk_path);
// The editor (Window > IK Retargeter, or opening a .rretarget): the map, the options, Export Animations
void retarget_editor_open(const char* vpath);
void retarget_editor_draw(void);
bool retarget_editor_is_open(void);
// --retarget-test (the suite's `retarget`): the Mannequin onto a skeleton of other proportions, other names and an A
// pose; feet slide, hands, bone directions, export, the game's cost of 100 characters. Prints; true: passed
bool retarget_selftest(const char* scratch_dir);
