// (2026-12-02) No bone limit (the user: "hypercomplex models with many bones"; docs/memory/CURRENT_STATE.md "SEM limite de
// ossos"). The contract of every bone-sized thing: sized by the skeleton's real bone count, allocated when it loads (never
// in a frame), one real technical limit with a clear error (never a silent prune). Implemented in anim_bones.c (stage E1).
//
// THE LIMIT: ANIM_BONE_LIMIT bones per skeleton. Why this number: a skin vertex keeps its 4 bones as uint16 (skin_format.h;
// 0xFFFF is "no bone"). Over it: AnimBoneErr OVER_LIMIT, the importer / loader refuses that skeleton with the message
// (anim_bones_err_text) and imports nothing of it as a Skeletal Mesh. Under it, RAM is the only bound (anim_bones_memory).
//
// THE INDEX: AnimBoneId (int32, -1 none) everywhere a bone index lives on the CPU: AnimBone.parent, SkPart.bone,
// AnimSocket.bone, AnimBoneKey.idx, AnimSeq.map, Retargeter.src_of / hips / legs / arms, RigInfo.role / control /
// ik_handle / pole, RigChainInfo.first / last, rig_bone_ue / rig_role_bone, VrHandRig.bone_of / aim_child. No int16_t /
// int8_t / uint8_t bone index survives (a 40000-bone rig: anim_bones_selftest catches a truncation).
//
// THE FIELDS (anim.h etc., changed in the same stage as their .c, so the tree never holds a pointer nobody allocates):
//   SkelMesh:   AnimBone* bones; float (*bind_world)[3][4]; float (*bind_inv)[3][4]; uint32_t bone_cap;
//               one block from anim_skel_reserve. A SkelMesh is never copied by value (static SkelMesh m in
//               anim_nodes.inc, ikrig.c, rig_detect_test.inc: their blocks reserved / released through these calls)
//   AnimSeq:    char (*track_bone)[ANIM_NAME] (ntracks, allocated with rot / pos in seq_alloc); AnimBoneId* map +
//               uint32_t map_cap (main thread only: the editors'; the game's clips keep their maps in the instance block).
//               memcpy(old->track_bone, ..., sizeof old->track_bone) (anim_motion.inc, anim_traversal.inc) becomes a
//               copy of ntracks names
//   Retargeter: AnimBoneId* src_of; float (*rel)[4]; uint32_t cap (retarget_prepare_with, sized by the target's bones)
//   RigInfo:    uint8_t* kind (nbones; rig_detect, freed by rig_forget)
//   VrHandRig:  joint_of, finger_of, aim_child, axis, fist_deg, qm, pm as pointers into one block (vrh_rig_build; a
//               vrh_rig_free frees it)
//   and ANIM_MAX_BONES is deleted in the last stage (E4): the compiler then finds any array left behind.
//
// THREADS: a skeleton's block is written on the main thread only (load, reload, import, the editors' edits), never while
// anim_update's jobs run (it dispatches and waits inside itself); the jobs only read it. The GPU never sees it (render.c
// copies each pose's palette into its own per-frame buffer: skin_format.h). An actor's instance block (below) is made /
// freed on the main thread and written during anim_update only by that instance's own job.
#pragma once
#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>

#define ANIM_BONE_LIMIT 65535u // bones per skeleton (a skin vertex's uint16 bone index; 0xFFFF reserved)
#define ANIM_BONE_NONE (-1)
typedef int32_t AnimBoneId;    // a bone's index on the CPU (-1: none)
#define ANIM_BONE_WORDS(n) (((uint32_t)(n) + 63u) / 64u) // uint64 words of a per-bone bit mask (node masks, upper body)

struct SkelMesh;
struct AnimXf;

typedef enum AnimBoneErr {
    ANIM_BONES_OK = 0,
    ANIM_BONES_OVER_LIMIT, // more than ANIM_BONE_LIMIT
    ANIM_BONES_NO_MEMORY,  // the block (or the threads' scratch for it) could not be allocated
    ANIM_BONES_BAD_PARENT, // a parent not before its child (the file's order: parents first)
    ANIM_BONES_ERR_COUNT
} AnimBoneErr;
// Checked by every entry before it builds a skeleton: the .rskm loader, the Tlender (.tlend / .rasset), glTF and FBX
// importers, the auto rig, the packs. OK, or the reason (nothing pruned, nothing truncated)
AnimBoneErr anim_bones_check(uint32_t nbones);
// The message for the import report / the log, with TR() (pt/en/es): "The skeleton %s has %u bones; the limit is 65535"
// / "... no memory for %u bones (%.0f MB)". name may be NULL
const char* anim_bones_err_text(AnimBoneErr e, const char* name, uint32_t nbones, char* buf, size_t cap);

// --- A skeleton's block (SkelMesh.bones, bind_world, bind_inv) ---
// Ownership: anim_skel_reserve callocs one block (bones, then the two row tables, 16-byte aligned) holding cap >= nbones
// bones; growing keeps the first m->nbones and frees the old block; anim_skel_release frees it (the asset unloaded or
// read again, the Content root switched, shutdown). Main thread, outside anim_update. It also raises the threads'
// scratch (anim_scratch_reserve) when nbones is the largest skeleton loaded so far: a failure there is NO_MEMORY too
AnimBoneErr anim_skel_reserve(struct SkelMesh* m, uint32_t nbones);
void anim_skel_release(struct SkelMesh* m);
// A deep copy (the editors' and tests' copies: never *dst = *src); dst's old block released
AnimBoneErr anim_skel_copy(struct SkelMesh* dst, const struct SkelMesh* src);

// --- An actor's instance block (anim.c's Instance: what was [ANIM_MAX_BONES] there) ---
// One calloc when the instance is made (begin play, a Skeletal Mesh set on an actor, a shapeshift's swap: main thread),
// freed when it ends (end play, the actor destroyed, the swap's old form). Holds, for nbones bones: the node masks
// (ANIM_MAX_NODES x ANIM_BONE_WORDS), mirror_of, upper_mask, hidden, the kept rows (the palette anim_skin_palette
// returns), the inertialization's 3 poses, the pose override, the clip maps (nclips x nbones AnimBoneId). Its size (the
// stats, the test's memory check):
size_t anim_instance_bytes(uint32_t nbones, uint32_t nclips);

// --- The threads' pose scratch (what were the AnimXf / rows / map arrays on the stack and the static ones) ---
// One arena per thread of the pool (re_pool_threads(): the workers and the main thread; a thread takes its arena's index
// once, by an atomic counter, into a _Thread_local). Ownership: anim_scratch_reserve callocs every arena with
// ANIM_SCRATCH_POSES x max_bones x 48 bytes (a pose of rows: the bigger of AnimXf's 40 and 48), main thread, at load
// (anim_skel_reserve) or at the start of anim_update before the jobs go, and only when the largest skeleton grew: never
// in a steady frame. anim_scratch_shutdown frees them. Use: mark, take, release in LIFO order inside one call; nothing
// taken outlives the call that took it. Full: NULL (counted in AnimBoneStats.scratch_full, logged once); the caller
// keeps the bind pose / skips that work, never mallocs
#define ANIM_SCRATCH_POSES 48 // the deepest path: the node graph's 16 levels x 2, 4 caches, a blend space's 9, a few temporaries
bool anim_scratch_reserve(uint32_t max_bones);
void anim_scratch_shutdown(void);
size_t anim_scratch_mark(void);
void anim_scratch_release(size_t mark);
void* anim_scratch_take(size_t bytes); // 16-byte aligned, zeroed only if the caller does it
struct AnimXf* anim_scratch_pose(uint32_t nbones);
float (*anim_scratch_rows(uint32_t nbones))[3][4];
AnimBoneId* anim_scratch_ids(uint32_t nbones);
uint64_t* anim_scratch_mask(uint32_t nbones); // ANIM_BONE_WORDS(nbones), zeroed

// The memory a skeleton of nbones costs (its block + the scratch of every thread + one instance of nclips), for the
// import report and the error's MB
size_t anim_bones_memory(uint32_t nbones, uint32_t threads, uint32_t nclips);

typedef struct AnimBoneStats {
    uint32_t max_bones;        // the largest skeleton loaded
    uint32_t refused;          // skeletons refused (OVER_LIMIT / NO_MEMORY) since the start
    uint64_t scratch_bytes;    // all the threads' arenas
    uint64_t skel_bytes;       // all the skeletons' blocks
    uint64_t instance_bytes;   // all the instances' blocks
    uint32_t scratch_full;     // takes that found the arena full (0 in every test)
    uint32_t scratch_grows;    // anim_scratch_reserve reallocations (never in a steady frame: the test checks it)
} AnimBoneStats;
const AnimBoneStats* anim_bone_stats(void);
// --bones-test (the suite's `bones_unlimited`, E5): a made rig of 2000 bones (and a CPU-only one of 40000: no index
// truncated) built, sampled, blended, its palette made, saved and read back equal; 65536 refused with the message; no
// scratch_full; scratch_grows unchanged over 300 frames. Prints; true: passed
bool anim_bones_selftest(const char* scratch_dir);
