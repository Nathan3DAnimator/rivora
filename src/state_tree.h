// (2026-11-26, Q24.1) The State Tree (notas-dev/ia.md "State Tree"): Unreal's StateTree, written here from the same ideas.
// An asset .rstatetree (JSON, versioned) of hierarchical states: each one its enter conditions, its tasks (move, patrol,
// chase, wait, look around, face, a Blueprint event...), its transitions (when its tasks finish, succeed or fail, on an
// event, after a time, each frame on conditions) and, for a parent, how it picks a child (the first whose conditions
// pass, or the best by utility). Global evaluators fill its parameters each frame (the target, its distance, the time
// since it was seen, the health). It runs on an AI pawn (the AI component in State Tree mode: ai.c gives it the agent's
// perception and moves it); the editor (state_tree_editor.c) lights the active states while playing.
// Cost: a flat instance per agent (no allocation while playing), the conditions on parameter indices resolved at load.
#pragma once
#include <stdbool.h>
#include <stdint.h>

#include "ecs.h"

#define ST_VERSION 1
#define ST_NAME 32
#define ST_MAX_STATES 48
#define ST_MAX_TASKS 3
#define ST_MAX_TRANS 5
#define ST_MAX_CONDS 3
#define ST_MAX_PARAMS 12
#define ST_MAX_DEPTH 6

// The tasks (each runs while its state is active; the deepest state's finish its state)
enum {
    STT_NONE = 0,
    STT_PATROL,          // to a random reachable point within Value cm of home (0: 800), then done
    STT_MOVE_TO_TARGET,  // follows the target until within Value cm (0: 150): done; no target: failed
    STT_MOVE_TO_LAST_KNOWN, // to where the target was last seen
    STT_MOVE_TO_NOISE,   // to the last noise heard
    STT_MOVE_HOME,       // back to where it started
    STT_WAIT,            // Value s (+ up to Value 2 at random)
    STT_LOOK_AROUND,     // turns about for Value s
    STT_FACE_TARGET,     // faces the target (Value s; 0: as long as the state)
    STT_STOP,            // stops moving
    STT_SET_PARAM,       // Param = Value
    STT_EVENT,           // the pawn's Blueprint Custom Event named Param (bp_vm.c's hook)
    STT_SPEED,           // walk at Value of its speed (0-1)
    STT_MOVE_TO_QUERY,   // (Q24.2) runs the EQS query named Param (eqs.h), then walks to its chosen place (Value: accept, 0: 60)
    STT_COUNT
};
// The conditions (on enter and on transitions; Invert: not)
enum {
    STC_NONE = 0,
    STC_SEES_TARGET,     // the target in sight now
    STC_HAS_TARGET,      // a target perceived (seen, heard, remembered)
    STC_HEARD_NOISE,
    STC_TARGET_NEAR,     // within Value cm
    STC_LOST_FOR,        // not seen for Value s
    STC_TIME_IN_STATE,   // the state active for Value s
    STC_PARAM_GREATER,   // Param > Value
    STC_PARAM_LESS,      // Param < Value
    STC_PARAM_TRUE,      // Param != 0
    STC_TASKS_DONE,      // the state's tasks finished
    STC_OBSERVED,        // (N8) someone sees the pawn: the player's camera or a Camera actor (in its view, nothing between), within Value cm (0: 60 m)
    STC_COUNT
};
// What starts a transition
enum { STR_ON_COMPLETED = 0, STR_ON_SUCCEEDED, STR_ON_FAILED, STR_ON_TICK, STR_ON_EVENT, STR_ON_TIME, STR_COUNT };
// Where it goes (else a state's index)
enum { ST_GOTO_NEXT = -2, ST_GOTO_ROOT = -3, ST_GOTO_PARENT = -4 };
// How a parent picks its child
enum { ST_SELECT_FIRST = 0, ST_SELECT_UTILITY };
// The global evaluators (their parameters, made when missing: TargetDistance, LostTime, Health)
#define ST_EVAL_TARGET 1u  // TargetDistance (cm; 1e6 none), LostTime (s since seen; 1e6 never)
#define ST_EVAL_HEALTH 2u  // Health (0-1 of the pawn's Health component)

typedef struct StCond { uint8_t kind, invert; int8_t param; uint8_t pad; float value; char pname[ST_NAME]; } StCond;
typedef struct StTask { uint8_t kind; int8_t param; uint8_t pad[2]; float value, value2; char pname[ST_NAME]; } StTask;
typedef struct StTrans {
    uint8_t trigger, ncond;
    int16_t to;            // a state, or ST_GOTO_
    float delay;           // STR_ON_TIME: s in the state
    char event[ST_NAME];   // STR_ON_EVENT: its tag ("Alarm")
    uint32_t event_hash;
    StCond cond[ST_MAX_CONDS];
} StTrans;
typedef struct StState {
    char name[ST_NAME];
    int16_t parent;        // -1: a top state (the root's child)
    uint8_t select, ntasks, ntrans, nenter, enabled, pad;
    StTask tasks[ST_MAX_TASKS];
    StTrans trans[ST_MAX_TRANS];
    StCond enter[ST_MAX_CONDS];
    // utility (its parent's ST_SELECT_UTILITY): Weight times the curve (ai.h ai_curve) of Param between Lo and Hi
    float util_weight, util_lo, util_hi, util_curve_param;
    uint8_t util_curve; int8_t util_param; uint8_t pad2[2];
    char util_pname[ST_NAME];
    float x, y;            // (the editor's)
    // (resolved at load)
    int16_t first_child, next_sibling;
} StState;
typedef struct StParam { char name[ST_NAME]; float v[4]; uint8_t type, pad[3]; } StParam; // type 0 float, 1 bool, 2 vector
typedef struct StateTree {
    char name[64], path[700];
    uint32_t hash;
    uint32_t evaluators;   // ST_EVAL_
    StState states[ST_MAX_STATES];
    uint32_t nstates;
    StParam params[ST_MAX_PARAMS];
    uint32_t nparams;
    int16_t first_top;     // (resolved)
    int8_t p_dist, p_lost, p_health; // (resolved: the evaluators' parameters)
    uint8_t uses_observed;           // (resolved, N8) a condition asks whether someone sees the pawn
    float observed_dist;             // (resolved) the farthest one asked for
} StateTree;

void state_tree_init(const char* content_root, bool make_defaults); // (ai_init's) the example ST_Guard when missing
StateTree* state_tree_load(const char* vpath);
StateTree* state_tree(uint32_t hash);
StateTree* state_tree_name(const char* name);
uint32_t state_tree_count(void);
StateTree* state_tree_at(uint32_t i);
StateTree* state_tree_create(const char* folder_vpath, const char* name);
bool state_tree_save(StateTree* t);
void state_tree_resolve(StateTree* t); // the children lists and the parameters' indices again (after an edit)
StState* state_tree_add_state(StateTree* t, const char* name, int parent);
int state_tree_param(StateTree* t, const char* name, bool make); // its index (-1: none)

// --- running (ai.c) ---
// What the agent knows and does, given by ai.c each frame
typedef struct AiStView {
    Entity pawn, target;
    uint8_t sees, heard, moving, has_target;
    float since_seen;      // s (1e6: never)
    float self[3], home[3], target_loc[3], last_known[3], noise[3];
    float target_dist;     // cm (1e6: none)
    float health;          // 0-1 (1: no Health)
} AiStView;
typedef struct AiStRequest {
    uint8_t move, stop, face, speed_set;
    float move_to[3];
    Entity move_actor;     // follow (none: move_to)
    float accept, speed;
    float face_at[3];
} AiStRequest;
// One agent's frame: slot (ai.c's agent index) keeps its instance; the request: what the AI does
void state_tree_tick(World* w, uint32_t slot, uint32_t asset, const AiStView* v, float dt, AiStRequest* req);
void state_tree_end_play(void);                          // the instances forgotten
bool state_tree_send_event(World* w, Entity pawn, const char* tag); // a State Tree event to its pawn's tree (false: none)
// (lote 1 terror) N8's Observed for any actor: the player's view or a watching camera (a capturing one only while a screen
// shows it) sees it within max_d cm (0: 60 m), nothing between
bool state_tree_observed(World* w, Entity actor, float max_d);
const char* state_tree_active_name(Entity pawn);          // its deepest active state ("" none)
int state_tree_active_path(Entity pawn, const StateTree** tree, int16_t* out, int cap); // the active states, root first
typedef void (*StEventFn)(World* w, Entity pawn, const char* name); // STT_EVENT: the pawn's Custom Event
void state_tree_set_event_hook(StEventFn fn);
typedef struct StStats { uint32_t agents, transitions, watch_checks; double ms, watch_ms; } StStats; // the last frame's (all agents; the Observed checks)
const StStats* state_tree_stats(void);
void state_tree_stats_frame(void); // (ai.c: the frame's sums start again)
bool state_tree_selftest(void);    // --state-tree-selftest: a tree saved and read back, its selection and transitions
