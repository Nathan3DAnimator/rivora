// (2026-11-26, Q24.2) The EQS (--eqs-test, the suite's eqs; notas-dev/ia.md "EQS"), played on a 60 m floor:
//   1. cover: an AI whose Behavior Tree runs Run EQS Query (EQS_FindCover: a grid round it, hidden from its target, 3 m
//      or more from it, the nearest) then Move To; it sees the player and goes where the player can't see it (a line of
//      sight from the player to it blocked at the end);
//   2. flight: EQS_Flee for an AI with 3 actors named Enemy round it: the place chosen is the farthest from all three;
//   3. the cost: 20 more cover queries (225 points each): each one's time on its worker, the main thread's per frame.
#include "eqs_test.h"

#include <math.h>
#include <stdio.h>
#include <string.h>

#include "ai.h"
#include "components.h"
#include "content.h"
#include "ecs.h"
#include "editor.h"
#include "eqs.h"
#include "navmesh.h"
#include "platform.h"
#include "platform_files.h"
#include "scene_query.h"

static struct {
    Entity player, coward, runner, enemy[3];
    uint32_t flee_req, cost_req;
    int ncost;
    double next_cost, worker_sum, worker_max, main_max;
    uint32_t worker_n, items;
    bool flee_done, flee_ok, hidden, hidden_checked;
    float flee_at[3], flee_min;
} T;

static Entity box(Editor* ed, const char* name, float x0, float y0, float x1, float y1, float h) {
    Entity e = editor_spawn_shape(ed, SHAPE_CUBE, (float[3]){ (x0 + x1) * 0.5f, (y0 + y1) * 0.5f, h * 0.5f }, 0.0);
    CTransform* t = ecs_get(&ed->world, e, COMP_TRANSFORM);
    if (t) t->scale[0] = (x1 - x0) / 100.0f, t->scale[1] = (y1 - y0) / 100.0f, t->scale[2] = h / 100.0f, t->flags = MOBILITY_STATIC;
    CName* n = ecs_get(&ed->world, e, COMP_NAME);
    if (n && name) snprintf(n->text, RE_NAME_MAX, "%s", name);
    return e;
}
static Entity character(World* w, const char* name, float x, float y, bool player, uint32_t mode, uint32_t asset) {
    uint64_t mask = COMP_BIT(COMP_NAME) | COMP_BIT(COMP_TRANSFORM) | COMP_BIT(COMP_CHARACTER) | (player ? 0 : COMP_BIT(COMP_AI_AGENT));
    Entity e = ecs_create(w, mask);
    if (!e) return e;
    snprintf(((CName*)ecs_get(w, e, COMP_NAME))->text, RE_NAME_MAX, "%s", name);
    CTransform* t = ecs_get(w, e, COMP_TRANSFORM);
    t->location[0] = x, t->location[1] = y, t->location[2] = 89.0f;
    t->scale[0] = t->scale[1] = t->scale[2] = 1.0f, t->flags = MOBILITY_MOVABLE;
    CCharacter* c = ecs_get(w, e, COMP_CHARACTER);
    c->max_walk_speed = 500.0f, c->jump_z_velocity = 420.0f, c->gravity_scale = player ? 0.0f : 1.0f, c->radius = 34.0f, c->half_height = 88.0f;
    if (player) c->auto_possess = 1, c->camera_distance = 0.0f;
    CAIAgent* a = player ? NULL : ecs_get(w, e, COMP_AI_AGENT);
    if (a) a->mode = mode, a->asset = asset, a->team = 1, a->sight_radius = 3000.0f, a->sight_angle = 360.0f, a->lose_sight_time = 30.0f;
    return e;
}

static void step(Editor* ed, double dt) {
    (void)dt;
    World* w = &ed->world;
    double t = ed->play_time;
    if (t > 0.6 && !T.flee_req && !T.flee_done) T.flee_req = eqs_run(w, "EQS_Flee", T.runner, ENTITY_NONE);
    if (T.flee_req && !T.flee_done && eqs_status(T.flee_req) != EQS_RUNNING) {
        T.flee_done = true;
        T.flee_ok = eqs_result(T.flee_req, T.flee_at, NULL, NULL);
        T.flee_min = 1e9f;
        for (int i = 0; i < 3; i++) {
            const CTransform* et = ecs_get(w, T.enemy[i], COMP_TRANSFORM);
            if (et) T.flee_min = fminf(T.flee_min, hypotf(T.flee_at[0] - et->location[0], T.flee_at[1] - et->location[1]));
        }
        eqs_release(T.flee_req);
    }
    // the cost: a cover query every quarter second, its worker time when it is done
    if (T.cost_req && eqs_status(T.cost_req) != EQS_RUNNING) {
        const EqsStats* s = eqs_stats();
        T.worker_sum += s->worker_ms, T.worker_n++, T.items = s->items;
        if (s->worker_ms > T.worker_max) T.worker_max = s->worker_ms;
        eqs_release(T.cost_req), T.cost_req = 0;
    }
    if (t > 1.0 && !T.cost_req && T.ncost < 20 && t >= T.next_cost) T.cost_req = eqs_run(w, "EQS_FindCover", T.coward, T.player), T.ncost++, T.next_cost = t + 0.25;
    if (t > 1.0 && eqs_stats()->main_ms > T.main_max) T.main_max = eqs_stats()->main_ms;
    // the coward hidden from the player at the end (the play's world: the line from the player's eyes to its)
    if (t > 7.5 && !T.hidden_checked) {
        const CTransform* pt = ecs_get(w, T.player, COMP_TRANSFORM);
        const CTransform* ct = ecs_get(w, T.coward, COMP_TRANSFORM);
        if (pt && ct) {
            SqQuery q;
            memset(&q, 0, sizeof q);
            memcpy(q.start, pt->location, 12), memcpy(q.end, ct->location, 12);
            q.start[2] += 60.0f, q.end[2] += 60.0f;
            q.shape = SQ_LINE, q.objects = SQ_OBJ_STATIC | SQ_OBJ_DYNAMIC;
            Entity ign[2] = { T.player, T.coward };
            q.ignore = ign, q.nignore = 2;
            SqHit h;
            T.hidden = sq_trace(w, &q, &h) && h.blocking;
            printf("[RealEngine] eqs: the coward at (%.0f %.0f), %.0f cm from the player: %s\n", ct->location[0], ct->location[1],
                   hypotf(ct->location[0] - pt->location[0], ct->location[1] - pt->location[1]), T.hidden ? "hidden from them" : "in their sight");
        }
        T.hidden_checked = true;
    }
}

bool eqs_test_setup(Editor* ed) {
    memset(&T, 0, sizeof T);
    if (!eqs_query_name("EQS_FindCover") || !eqs_query_name("EQS_Flee")) {
        printf("[RealEngine] FAIL: eqs: the examples EQS_FindCover / EQS_Flee are missing\n");
        return false;
    }
    char dir[1024];
    snprintf(dir, sizeof dir, "%s/EqsTest", content_root());
    re_remove_tree(dir);
    re_make_dirs(dir);
    BehaviorTree* bt = ai_tree_create("/Content/EqsTest", "BT_TakeCover");
    if (!bt) return false;
    BtNode* seq = ai_tree_add_node(bt);
    seq->kind = BT_SEQUENCE, seq->parent = 0;
    BtNode* w0 = ai_tree_add_node(bt);
    w0->kind = BT_WAIT, w0->parent = 1, w0->value = 0.5f; // (its perception finds the player first)
    BtNode* run = ai_tree_add_node(bt);
    run->kind = BT_RUN_EQS, run->parent = 1, snprintf(run->text, AI_NAME, "EQS_FindCover"), snprintf(run->key, AI_NAME, "Destination");
    BtNode* mv = ai_tree_add_node(bt);
    mv->kind = BT_MOVE_TO, mv->parent = 1, mv->value = 40.0f, snprintf(mv->key, AI_NAME, "Destination");
    BtNode* wt = ai_tree_add_node(bt);
    wt->kind = BT_WAIT, wt->parent = 1, wt->value = 30.0f; // (then it stays)
    ai_tree_save(bt);
    World* w = &ed->world;
    ecs_shutdown(w);
    ecs_init(w);
    ed->selected = ENTITY_NONE;
    Entity floor = editor_spawn_shape(ed, SHAPE_PLANE, (float[3]){ 0, 0, 0 }, 0.0);
    CTransform* ft = ecs_get(w, floor, COMP_TRANSFORM);
    if (ft) ft->scale[0] = ft->scale[1] = 100.0f, ft->location[2] = -1.0f, ft->flags = MOBILITY_STATIC;
    // walls near the coward (the cover), the player in the open
    box(ed, "Wall_A", 900.0f, -350.0f, 940.0f, 350.0f, 220.0f);
    box(ed, "Wall_B", 300.0f, 650.0f, 700.0f, 690.0f, 220.0f);
    box(ed, "Wall_C", 300.0f, -690.0f, 700.0f, -650.0f, 220.0f);
    T.player = character(w, "Player", 0.0f, 0.0f, true, 0, 0);
    T.coward = character(w, "Coward", 600.0f, 0.0f, false, AI_MODE_TREE, bt->hash);
    // the runner (no tree: the test runs its query) and its three enemies: west, north, south
    T.runner = character(w, "Runner", 0.0f, -3500.0f, false, AI_MODE_NONE, 0);
    const float ex[3][2] = { { -600.0f, -3500.0f }, { 0.0f, -2900.0f }, { 0.0f, -4100.0f } };
    for (int i = 0; i < 3; i++) {
        char nm[16];
        snprintf(nm, sizeof nm, "Enemy_%d", i);
        T.enemy[i] = box(ed, nm, ex[i][0] - 30.0f, ex[i][1] - 30.0f, ex[i][0] + 30.0f, ex[i][1] + 30.0f, 180.0f);
        CTransform* et = ecs_get(w, T.enemy[i], COMP_TRANSFORM);
        if (et) et->flags = (et->flags & ~TRANSFORM_MOBILITY_MASK) | MOBILITY_MOVABLE | TRANSFORM_NO_COLLISION;
    }
    ed->cam.pos[0] = 300.0f, ed->cam.pos[1] = -1800.0f, ed->cam.pos[2] = 1800.0f;
    ed->cam.yaw = 90.0f, ed->cam.pitch = -50.0f;
    navmesh_wait(w, 30.0); // (the NavMesh before playing: the queries project on it)
    ed->show_ai = true; // (the AI Debug view: the queries' points drawn)
    ed->test_step = step;
    editor_play(ed, 0.0);
    return true;
}

bool eqs_test_check(Editor* ed) {
    bool ok = true;
    double avg = T.worker_n ? T.worker_sum / T.worker_n : 0.0;
    printf("[RealEngine] eqs: flight: the place chosen (%.0f %.0f), %.0f cm from the nearest enemy\n", T.flee_at[0], T.flee_at[1], T.flee_min);
    printf("[RealEngine] eqs: %u cover queries of %u points: %.4f ms each on a worker on average (%.4f at most); the main thread %.4f ms a frame at most\n",
           T.worker_n, T.items, avg, T.worker_max, T.main_max);
    if (!T.hidden_checked || !T.hidden) printf("[RealEngine] FAIL: eqs: the coward is not hidden from the player\n"), ok = false;
    if (!T.flee_done || !T.flee_ok) printf("[RealEngine] FAIL: eqs: the flight query gave nothing\n"), ok = false;
    else if (T.flee_min < 1300.0f || T.flee_at[0] < 300.0f)
        printf("[RealEngine] FAIL: eqs: the flight's place %.0f cm from an enemy (1300 at least, away to +x)\n", T.flee_min), ok = false;
    if (T.worker_n < 10) printf("[RealEngine] FAIL: eqs: only %u cover queries done\n", T.worker_n), ok = false;
    if (avg <= 0.0 || avg > 0.1) printf("[RealEngine] FAIL: eqs: a query %.4f ms on a worker (0.1 at most)\n", avg), ok = false;
    if (T.main_max > 0.1) printf("[RealEngine] FAIL: eqs: the main thread %.4f ms a frame (0.1 at most)\n", T.main_max), ok = false;
    printf("[RealEngine] eqs: %s\n", ok ? "EQS OK" : "failed");
    editor_stop(ed, 0.0);
    return ok;
}
