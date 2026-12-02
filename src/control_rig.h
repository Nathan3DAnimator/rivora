// (Q23-7, 2026-11-26) A basic Control Rig, as Unreal's: controls that pose a Skeletal Mesh over an animation, keyed in
// time and recorded into a new sequence. A control is FK (a turn of its bone, degrees, after the animation's) or IK (a
// target in the mesh's space that a chain of three bones reaches: a two bone IK, the end keeping its turn in the world,
// the bend toward a pole). Its value is keyed (time, value; eased between keys, held past them) or held as set. Saved
// as .rcrig (JSON, version 1). The animation editor shows the rig on its sequence and records it (Record to Sequence).
// notas-dev/animacao.md "Control Rig".
#pragma once
#include <stdbool.h>
#include <stdint.h>

#include "anim.h"

#define CRIG_VERSION 1
#define CRIG_MAX_CONTROLS 32
#define CRIG_MAX_KEYS 512

enum { CRIG_FK = 0, CRIG_IK };

typedef struct CrigControl {
    char name[ANIM_NAME];
    uint8_t kind;            // CRIG_FK / CRIG_IK
    bool enabled;
    char bone[3][ANIM_NAME]; // FK: bone[0]; IK: the chain root, middle and end (an arm: upperarm, lowerarm, hand)
    float value[3];          // FK: degrees (pitch, yaw, roll); IK: the target (cm, the mesh's space)
    float pole[3];           // IK: the knee's / elbow's side (the mesh's space; 0: the chain's own bend)
} CrigControl;

typedef struct CrigKey { uint8_t control; float time; float value[3]; } CrigKey;

typedef struct ControlRig {
    char name[ANIM_NAME], path[512];
    char skeleton[ANIM_NAME]; // the Skeletal Mesh it poses
    uint32_t ncontrols, nkeys;
    CrigControl controls[CRIG_MAX_CONTROLS];
    CrigKey keys[CRIG_MAX_KEYS]; // sorted by time
} ControlRig;

// A control added (FK on a bone, IK on a chain of three: its target where the end is in the bind pose); its index, -1
int crig_add_fk(ControlRig* r, const SkelMesh* m, const char* bone);
int crig_add_ik(ControlRig* r, const SkelMesh* m, const char* root, const char* mid, const char* end);
// A control's value keyed at t (one within 1 ms replaced); its value at t (its keys, else its own)
bool crig_key(ControlRig* r, int control, float t, const float value[3]);
void crig_value(const ControlRig* r, int control, float t, float out[3]);
// The rig on a pose (local transforms) at t: FK turns, then the IK chains; thread safe
void crig_apply(const ControlRig* r, const SkelMesh* m, float t, AnimXf* pose);
// A sequence of the mesh with the rig over it, saved as a new one at path (disk): Record to Sequence
bool crig_record(const ControlRig* r, const SkelMesh* m, const AnimSeq* base, const char* path);
bool crig_save(const ControlRig* r);
bool crig_load(const char* path, ControlRig* r);
// --control-rig-test (the suite's control_rig): an arm by IK following a keyed control (the hand on its target), an FK
// control keyed, recorded to a sequence equal, 50 characters' cost; prints, true: passed
bool crig_selftest(const char* scratch);
