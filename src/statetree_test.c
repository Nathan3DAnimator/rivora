// (2026-11-26, Q24.1) The State Tree (--statetree-test, the suite's statetree; notas-dev/ia.md "State Tree"): first the
// self test (a tree saved and read back, its states in order on a view made by hand), then a level played: a guard runs
// the example ST_Guard (the AI component in State Tree mode) while 100 more guards patrol far away. The player is out of
// sight (Patrol), then 7 m in front (Alert, then Combat: the guard runs at them), then gone (lost for a second:
// Search, its last place and a look around), and the guard goes back to Patrol. The State Tree editor is open on the
// tree, the guard's active states lit. (N8) An animatronic stays still while a security camera sees it (the Observed
// sense) and moves once it looks away. Measured: the trees' time per agent per frame (102 agents), the Observed checks.
#include "statetree_test.h"

#include <math.h>
#include <stdio.h>
#include <string.h>

#include "ai.h"
#include "components.h"
#include "ecs.h"
#include "editor.h"
#include "platform.h"
#include "state_tree.h"
#include "state_tree_editor.h"

#define CROWD 100

static struct {
    Entity guard, player;
    int phase;
    char seen[16][ST_NAME]; // the top states the guard went through, in order (each change once)
    int nseen;
    double ms_sum, per_agent_max;
    uint32_t frames, agents_max;
    bool self_ok, chased;
    float closest;
    // (N8) the Observed sense: an animatronic still while a security camera sees it, moving once the camera turns away
    Entity anim, cam;
    float anim_at1[3], anim_at4[3], watched_move, free_move;
    bool cam_turned;
    double watch_ms_max;
} T;

static Entity character(World* w, const char* name, const float at[3], bool player) {
    uint64_t mask = COMP_BIT(COMP_NAME) | COMP_BIT(COMP_TRANSFORM) | COMP_BIT(COMP_CHARACTER) | (player ? 0 : COMP_BIT(COMP_AI_AGENT));
    Entity e = ecs_create(w, mask);
    if (!e) return e;
    snprintf(((CName*)ecs_get(w, e, COMP_NAME))->text, RE_NAME_MAX, "%s", name);
    CTransform* t = ecs_get(w, e, COMP_TRANSFORM);
    memcpy(t->location, at, 12);
    t->location[2] = 89.0f;
    t->scale[0] = t->scale[1] = t->scale[2] = 1.0f, t->flags = MOBILITY_MOVABLE;
    CCharacter* c = ecs_get(w, e, COMP_CHARACTER);
    c->max_walk_speed = 500.0f, c->jump_z_velocity = 420.0f, c->gravity_scale = player ? 0.0f : 1.0f, c->radius = 34.0f, c->half_height = 88.0f;
    if (player) c->auto_possess = 1, c->camera_distance = 0.0f;
    return e;
}

static void step(Editor* ed, double dt) {
    (void)dt;
    World* w = &ed->world;
    double t = ed->play_time;
    CTransform* pt = ecs_get(w, T.player, COMP_TRANSFORM);
    if (T.phase == 0 && t > 2.5 && pt) pt->location[0] = 700.0f, pt->location[1] = 0.0f, ecs_touch(w, T.player), T.phase = 1; // in sight
    if (T.phase == 1 && t > 5.5 && pt) ecs_destroy(w, T.player), pt = NULL, T.phase = 2; // gone (the guard keeps where it last saw them)
    const StateTree* tree = NULL;
    int16_t path[ST_MAX_DEPTH];
    int n = state_tree_active_path(T.guard, &tree, path, ST_MAX_DEPTH);
    if (n && tree) {
        const char* top = tree->states[path[0]].name;
        if ((!T.nseen || strcmp(T.seen[T.nseen - 1], top)) && T.nseen < 16) snprintf(T.seen[T.nseen++], ST_NAME, "%s", top);
    }
    const CTransform* gt = ecs_get(w, T.guard, COMP_TRANSFORM);
    if (T.phase == 1 && gt && pt) T.closest = fminf(T.closest, hypotf(gt->location[0] - pt->location[0], gt->location[1] - pt->location[1]));
    CTransform* at = ecs_get(w, T.anim, COMP_TRANSFORM);
    if (at) {
        if (t <= 1.0) memcpy(T.anim_at1, at->location, 12);
        else if (t < 3.8) T.watched_move = fmaxf(T.watched_move, hypotf(at->location[0] - T.anim_at1[0], at->location[1] - T.anim_at1[1]));
        if (t <= 4.0) memcpy(T.anim_at4, at->location, 12);
        else T.free_move = fmaxf(T.free_move, hypotf(at->location[0] - T.anim_at4[0], at->location[1] - T.anim_at4[1]));
    }
    CTransform* ctr = ecs_get(w, T.cam, COMP_TRANSFORM);
    if (ctr && t > 4.0 && !T.cam_turned) ctr->rotation[1] = -90.0f, ecs_touch(w, T.cam), T.cam_turned = true; // (it looks away)
    const StStats* s = state_tree_stats();
    if (t > 1.0 && s->watch_ms > T.watch_ms_max) T.watch_ms_max = s->watch_ms;
    if (t > 1.0 && s->agents) {
        double per = s->ms / s->agents;
        T.ms_sum += per, T.frames++;
        if (per > T.per_agent_max) T.per_agent_max = per;
        if (s->agents > T.agents_max) T.agents_max = s->agents;
    }
}

bool statetree_test_setup(Editor* ed) {
    memset(&T, 0, sizeof T);
    T.closest = 1e9f;
    T.self_ok = state_tree_selftest();
    StateTree* st = state_tree_name("ST_Guard");
    if (!st) {
        printf("[RealEngine] FAIL: statetree: no ST_Guard example\n");
        return false;
    }
    World* w = &ed->world;
    ecs_shutdown(w);
    ecs_init(w);
    ed->selected = ENTITY_NONE;
    Entity floor = editor_spawn_shape(ed, SHAPE_PLANE, (float[3]){ 0, 0, 0 }, 0.0);
    CTransform* ft = ecs_get(w, floor, COMP_TRANSFORM);
    if (ft) ft->scale[0] = ft->scale[1] = 200.0f, ft->location[2] = -1.0f, ft->flags = MOBILITY_STATIC;
    T.player = character(w, "Player", (float[3]){ 0.0f, 3000.0f, 0.0f }, true);
    T.guard = character(w, "Guard", (float[3]){ 0.0f, 0.0f, 0.0f }, false);
    CAIAgent* a = ecs_get(w, T.guard, COMP_AI_AGENT);
    a->mode = AI_MODE_STATE_TREE, a->asset = st->hash, a->team = 1, a->sight_radius = 1500.0f, a->sight_angle = 360.0f, a->lose_sight_time = 6.0f;
    for (int i = 0; i < CROWD; i++) { // the 100 others, far from the player's places (they never see them)
        char nm[32];
        snprintf(nm, sizeof nm, "Guard_%03d", i);
        Entity g = character(w, nm, (float[3]){ -1500.0f + (float)(i % 10) * 330.0f, -7000.0f + (float)(i / 10) * 330.0f, 0.0f }, false);
        CAIAgent* c = ecs_get(w, g, COMP_AI_AGENT);
        if (c) c->mode = AI_MODE_STATE_TREE, c->asset = st->hash, c->team = 1, c->sight_radius = 600.0f, c->sight_angle = 120.0f;
    }
    { // (N8) the animatronic: Frozen while someone sees it, Creep (a patrol) when no one does; the security camera on it
        StateTree* an = state_tree_name("ST_AnimatronicTest");
        if (!an) an = state_tree_create("/Content/StateTreeTest", "ST_AnimatronicTest");
        if (an) {
            an->nstates = 0, an->nparams = 0, an->evaluators = 0;
            StState* fz = state_tree_add_state(an, "Frozen", -1);
            fz->ntasks = 2, fz->tasks[0].kind = STT_STOP, fz->tasks[1].kind = STT_WAIT, fz->tasks[1].value = 1e4f;
            fz->ntrans = 1, fz->trans[0].trigger = STR_ON_TICK, fz->trans[0].to = 1, fz->trans[0].ncond = 1;
            fz->trans[0].cond[0].kind = STC_OBSERVED, fz->trans[0].cond[0].invert = 1, fz->trans[0].cond[0].value = 3000.0f;
            StState* cr = state_tree_add_state(an, "Creep", -1);
            cr->ntasks = 2, cr->tasks[0].kind = STT_SPEED, cr->tasks[0].value = 0.6f, cr->tasks[1].kind = STT_PATROL, cr->tasks[1].value = 900.0f;
            cr->ntrans = 2, cr->trans[0].trigger = STR_ON_TICK, cr->trans[0].to = 0, cr->trans[0].ncond = 1;
            cr->trans[0].cond[0].kind = STC_OBSERVED, cr->trans[0].cond[0].value = 3000.0f;
            cr->trans[1].trigger = STR_ON_COMPLETED, cr->trans[1].to = 1;
            state_tree_resolve(an);
            state_tree_save(an);
            T.anim = character(w, "Animatronic", (float[3]){ -6000.0f, 0.0f, 0.0f }, false);
            CAIAgent* ac = ecs_get(w, T.anim, COMP_AI_AGENT);
            if (ac) ac->mode = AI_MODE_STATE_TREE, ac->asset = an->hash, ac->team = 1, ac->sight_radius = 10.0f;
        }
        T.cam = ecs_create(w, COMP_BIT(COMP_NAME) | COMP_BIT(COMP_TRANSFORM) | COMP_BIT(COMP_CAMERA));
        if (T.cam) {
            snprintf(((CName*)ecs_get(w, T.cam, COMP_NAME))->text, RE_NAME_MAX, "SecurityCam");
            CTransform* ct = ecs_get(w, T.cam, COMP_TRANSFORM);
            ct->location[0] = -6000.0f, ct->location[1] = -1200.0f, ct->location[2] = 300.0f;
            ct->rotation[0] = -8.0f, ct->rotation[1] = 90.0f, ct->scale[0] = ct->scale[1] = ct->scale[2] = 1.0f, ct->flags = MOBILITY_MOVABLE;
            ((CCamera*)ecs_get(w, T.cam, COMP_CAMERA))->fov_deg = 90.0f;
        }
    }
    char vp[700];
    snprintf(vp, sizeof vp, "/Content/AI/%s.rstatetree", st->name);
    state_tree_editor_open(vp);
    ed->cam.pos[0] = 0.0f, ed->cam.pos[1] = -1800.0f, ed->cam.pos[2] = 1600.0f;
    ed->cam.yaw = 90.0f, ed->cam.pitch = -40.0f;
    ed->test_step = step;
    editor_play(ed, 0.0);
    return T.self_ok;
}

bool statetree_test_check(Editor* ed) {
    bool ok = T.self_ok;
    char seq[256] = { 0 };
    for (int i = 0; i < T.nseen; i++) snprintf(seq + strlen(seq), sizeof seq - strlen(seq), "%s%s", i ? " > " : "", T.seen[i]);
    static const char* const want[5] = { "Patrol", "Alert", "Combat", "Search", "Patrol" };
    int got = 0;
    for (int i = 0; i < T.nseen && got < 5; i++)
        if (!strcmp(T.seen[i], want[got])) got++;
    double avg = T.frames ? T.ms_sum / T.frames : 0.0;
    printf("[RealEngine] statetree: the guard went %s (%d / 5 of Patrol > Alert > Combat > Search > Patrol); it came within %.0f cm of the player\n", seq, got,
           T.closest);
    printf("[RealEngine] statetree: %u agents, the trees %.5f ms per agent per frame on average (%.5f at most) over %u frames\n", T.agents_max, avg, T.per_agent_max,
           T.frames);
    if (got < 5) printf("[RealEngine] FAIL: statetree: the guard's states were not Patrol > Alert > Combat > Search > Patrol\n"), ok = false;
    if (T.closest > 400.0f) printf("[RealEngine] FAIL: statetree: Combat did not chase the player (closest %.0f cm)\n", T.closest), ok = false;
    if (T.agents_max < CROWD + 1) printf("[RealEngine] FAIL: statetree: %u agents ran a State Tree (%d expected)\n", T.agents_max, CROWD + 1), ok = false;
    if (avg <= 0.0 || avg > 0.002) printf("[RealEngine] FAIL: statetree: %.5f ms per agent (0.002 at most)\n", avg), ok = false;
    printf("[RealEngine] statetree: the animatronic moved %.0f cm while the camera saw it, %.0f cm once it looked away; the Observed checks %.4f ms a frame at most\n",
           T.watched_move, T.free_move, T.watch_ms_max);
    if (T.watched_move > 20.0f) printf("[RealEngine] FAIL: statetree: the animatronic moved while watched (%.0f cm)\n", T.watched_move), ok = false;
    if (T.free_move < 100.0f) printf("[RealEngine] FAIL: statetree: the animatronic stayed still unwatched (%.0f cm)\n", T.free_move), ok = false;
    printf("[RealEngine] statetree: %s\n", ok ? "State Tree OK" : "failed");
    editor_stop(ed, 0.0);
    return ok;
}
