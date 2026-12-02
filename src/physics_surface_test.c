// --physics-surface-test (physics_surface_test.h; the test physics_surface and physics_surface_zero). Three belts (still
// box colliders whose top moves, Simulate Physics off) of 20 cm, boxes of 30 cm and 5 kg (friction 0.8) on them:
//   belt 1 (x -200..200, 150 cm/s): box A at its start is carried to the end and falls off; box H, held (a stopper), stays
//   belt W (the same, still at first): box B rests asleep on it; at t = 1.5 s it starts to move: B wakes and is carried
//   belt 2 (1400 x 1200, 40 cm/s): 400 boxes on it, the cost's measure
// Every frame: no teleport (the horizontal move of A, B, H while on a belt <= v x max(dt, 1/120) x 1.5)
#include <math.h>
#include <stdio.h>
#include <string.h>

#include "components.h"
#include "ecs.h"
#include "editor.h"
#include "physics.h"
#include "physics_surface_test.h"
#include "render.h"

#define V1 150.0f
#define V2 40.0f
#define BELT_TOP 20.0f
#define T_START 1.5   // belt W starts
#define OX 30000.0f   // the scene's origin: far from the default level's shapes
#define OY 30000.0f

static Entity g_belt1, g_beltw, g_belt2, g_a, g_b, g_h;
static float g_h0[3], g_b0[3], g_a0[3];
static float g_last[3][3];
static bool g_have[3], g_set1, g_setw, g_zero, g_ok;
static float g_step_max[3];       // each tracked body's largest horizontal move in a frame over its limit (ratio)
static float g_b_still_move;      // B's move between 0.8 s and the belt's start
static float g_b_at_start[3], g_b_at_3[3];
static bool g_b_start_taken, g_b_3_taken, g_b_asleep_seen;
static bool g_riders_a, g_riders_b, g_riders_h;
static uint32_t g_surfaces_seen;
static double g_ms_sum;
static uint32_t g_ms_n, g_ms_max_surf_frame;
static double g_ms_peak;
static float g_a_x_max, g_a_z_min = 1e9f;
static double g_prev_dt = 0.0;
static float g_traj[24][5]; // every 0.25 s: A's x, z, awake; H's x, y
static int g_ntraj;

static Entity shape(Editor* ed, const float at[3], const float scale[3], bool body) {
    World* w = &ed->world;
    Entity e = editor_spawn_shape(ed, SHAPE_CUBE, at, 0.0);
    CTransform* t = ecs_get(w, e, COMP_TRANSFORM);
    if (t) memcpy(t->scale, scale, 12), t->flags = (t->flags & ~TRANSFORM_MOBILITY_MASK) | (body ? MOBILITY_MOVABLE : MOBILITY_STATIC);
    if (body && ecs_add(w, e, COMP_RIGID_BODY)) {
        CRigidBody* rb = ecs_get(w, e, COMP_RIGID_BODY);
        rb->simulate = 1, rb->enable_gravity = 1, rb->mass = 5.0f, rb->friction = 0.8f, rb->restitution = 0.0f;
    }
    return e;
}

static bool on_belt(const float p[3]) { return p[2] > BELT_TOP + 5.0f; }

static void track(Editor* ed, int i, Entity e, double dt, float v) {
    const CTransform* t = ecs_alive(&ed->world, e) ? ecs_get(&ed->world, e, COMP_TRANSFORM) : NULL;
    if (!t) return;
    if (g_have[i] && on_belt(t->location) && on_belt(g_last[i])) {
        float dx = t->location[0] - g_last[i][0], dy = t->location[1] - g_last[i][1];
        float lim = v * ((float)g_prev_dt + 1.0f / 120.0f) * 1.5f + 0.3f; // (the physics ran in the last frame: its dt of 120 Hz steps, rounded up by one; 0.3 cm: the settling's drop)
        float r = sqrtf(dx * dx + dy * dy) / lim;
        if (r > g_step_max[i]) g_step_max[i] = r;
    }
    memcpy(g_last[i], t->location, 12), g_have[i] = true;
}

static bool riders_have(World* w, Entity belt, Entity e) {
    Entity r[64];
    uint32_t n = physics_surface_riders(w, belt, r, 64);
    for (uint32_t i = 0; i < n && i < 64; i++)
        if (r[i] == e) return true;
    return false;
}

static void step(Editor* ed, double dt) {
    World* w = &ed->world;
    double t = ed->play_time;
    float v1 = g_zero ? 0.0f : V1, v2 = g_zero ? 0.0f : V2;
    if (!g_set1) {
        PhysSurfaceMotion m1 = { { v1, 0, 0 }, { 0, 0, 0 }, { 0, 0, 0 } }, m2 = { { v2, 0, 0 }, { 0, 0, 0 }, { 0, 0, 0 } };
        bool ok = physics_set_surface_motion(w, g_belt2, &m2);
        if (g_zero) ok = true; // (a zero motion frees the slot: nothing to set, returns true)
        if (!(physics_set_surface_motion(w, g_belt1, &m1) && ok && physics_set_surface_hold(w, g_h, true))) {
            printf("[RealEngine] FAIL: physics-surface: the surfaces couldn't be set (not playing? a collider?)\n");
            g_ok = false;
        }
        g_set1 = true;
    }
    if (!g_setw && t >= T_START) {
        PhysSurfaceMotion m = { { v1, 0, 0 }, { 0, 0, 0 }, { 0, 0, 0 } };
        physics_set_surface_motion(w, g_beltw, &m);
        g_setw = true;
    }
    track(ed, 0, g_a, dt, V1), track(ed, 1, g_b, dt, V1), track(ed, 2, g_h, dt, V1);
    g_prev_dt = dt;
    const CTransform* at = ecs_get(w, g_a, COMP_TRANSFORM);
    const CTransform* bt = ecs_get(w, g_b, COMP_TRANSFORM);
    const CTransform* ht = ecs_get(w, g_h, COMP_TRANSFORM);
    if (at) {
        if (at->location[0] - OX > g_a_x_max) g_a_x_max = at->location[0] - OX;
        if (at->location[2] < g_a_z_min) g_a_z_min = at->location[2];
    }
    if (at && ht && g_ntraj < 24 && t >= 0.25 * (double)(g_ntraj + 1)) {
        g_traj[g_ntraj][0] = at->location[0] - OX, g_traj[g_ntraj][1] = at->location[2], g_traj[g_ntraj][2] = physics_is_awake(w, g_a) ? 1.0f : 0.0f;
        g_traj[g_ntraj][3] = ht->location[0] - OX, g_traj[g_ntraj][4] = ht->location[1] - OY, g_ntraj++;
    }
    if (bt && t >= 0.8 && t < T_START - 0.05) {
        if (!g_b_start_taken && t >= 0.8) memcpy(g_b_at_start, bt->location, 12), g_b_start_taken = true;
        float dx = bt->location[0] - g_b_at_start[0], dy = bt->location[1] - g_b_at_start[1];
        if (sqrtf(dx * dx + dy * dy) > g_b_still_move) g_b_still_move = sqrtf(dx * dx + dy * dy);
        if (!physics_is_awake(w, g_b)) g_b_asleep_seen = true;
    }
    if (bt && !g_b_3_taken && t >= 3.0) memcpy(g_b_at_3, bt->location, 12), g_b_3_taken = true;
    if (t >= 1.0 && t < 1.2 && at && on_belt(at->location)) g_riders_a |= riders_have(w, g_belt1, g_a);
    if (t >= 1.0 && t < 1.2 && ht) g_riders_h |= riders_have(w, g_belt1, g_h);
    if (t >= 2.0 && t < 2.4 && bt && on_belt(bt->location)) g_riders_b |= riders_have(w, g_beltw, g_b);
    const PhysicsStats* st = physics_stats();
    if (t >= 2.0) {
        if (st->surfaces > g_surfaces_seen) g_surfaces_seen = st->surfaces;
        g_ms_sum += st->surface_ms, g_ms_n++;
        if (st->surface_ms > g_ms_peak) g_ms_peak = st->surface_ms;
    }
}

bool physics_surface_test_setup(Editor* ed, const char* mode) {
    World* w = &ed->world;
    g_zero = mode && !strcmp(mode, "zero");
    g_ok = true, g_set1 = g_setw = false;
    memset(g_have, 0, sizeof g_have), memset(g_step_max, 0, sizeof g_step_max);
    g_b_still_move = 0, g_b_start_taken = g_b_3_taken = g_b_asleep_seen = false;
    g_riders_a = g_riders_b = g_riders_h = false;
    g_ntraj = 0, g_surfaces_seen = 0, g_ms_sum = 0, g_ms_n = 0, g_ms_peak = 0, g_a_x_max = -1e9f, g_a_z_min = 1e9f;
    Entity floor = editor_spawn_shape(ed, SHAPE_PLANE, (float[3]){ OX, OY, -200 }, 0.0);
    CTransform* ft = ecs_get(w, floor, COMP_TRANSFORM);
    if (ft) ft->scale[0] = ft->scale[1] = 100.0f, ft->flags = MOBILITY_STATIC;
    // belt 1 (y 0): 400 x 200 cm, top at z 20; A near its start, H (held) in its middle
    g_belt1 = shape(ed, (float[3]){ OX, OY, 10 }, (float[3]){ 4, 2, 0.2f }, false);
    g_a = shape(ed, (float[3]){ OX - 170, OY - 50, BELT_TOP + 15.5f }, (float[3]){ 0.3f, 0.3f, 0.3f }, true);
    g_h = shape(ed, (float[3]){ OX, OY + 50, BELT_TOP + 15.5f }, (float[3]){ 0.3f, 0.3f, 0.3f }, true);
    // belt W (y -600): still, B asleep on it
    g_beltw = shape(ed, (float[3]){ OX, OY - 600, 10 }, (float[3]){ 4, 2, 0.2f }, false);
    g_b = shape(ed, (float[3]){ OX - 170, OY - 600, BELT_TOP + 15.5f }, (float[3]){ 0.3f, 0.3f, 0.3f }, true);
    // belt 2 (y 2000): 1400 x 1200, 400 boxes (20 x 20, every 45 cm)
    g_belt2 = shape(ed, (float[3]){ OX, OY + 2000, 10 }, (float[3]){ 14, 12, 0.2f }, false);
    for (int i = 0; i < 20; i++)
        for (int j = 0; j < 20; j++)
            shape(ed, (float[3]){ OX - 450.0f + 45.0f * (float)i, OY + 2000.0f - 427.0f + 45.0f * (float)j, BELT_TOP + 15.5f }, (float[3]){ 0.3f, 0.3f, 0.3f }, true);
    const CTransform* t = ecs_get(w, g_a, COMP_TRANSFORM);
    if (t) memcpy(g_a0, t->location, 12);
    t = ecs_get(w, g_b, COMP_TRANSFORM);
    if (t) memcpy(g_b0, t->location, 12);
    t = ecs_get(w, g_h, COMP_TRANSFORM);
    if (t) memcpy(g_h0, t->location, 12);
    ed->cam.pos[0] = OX, ed->cam.pos[1] = OY - 1300.0f, ed->cam.pos[2] = 500.0f;
    ed->cam.yaw = 90.0f, ed->cam.pitch = -25.0f;
    ed->test_step = step;
    editor_play(ed, 0.0);
    return g_a != ENTITY_NONE && g_b != ENTITY_NONE && g_h != ENTITY_NONE && g_belt1 != ENTITY_NONE;
}

bool physics_surface_test_check(Editor* ed) {
    World* w = &ed->world;
    const PhysicsStats* st = physics_stats();
    bool ok = g_ok;
    const CTransform* at = ecs_get(w, g_a, COMP_TRANSFORM);
    const CTransform* bt = ecs_get(w, g_b, COMP_TRANSFORM);
    const CTransform* ht = ecs_get(w, g_h, COMP_TRANSFORM);
    if (!at || !bt || !ht) {
        printf("[RealEngine] FAIL: physics-surface: the bodies are gone\n");
        return false;
    }
    float h_move = sqrtf((ht->location[0] - g_h0[0]) * (ht->location[0] - g_h0[0]) + (ht->location[1] - g_h0[1]) * (ht->location[1] - g_h0[1]));
    float b_moved = g_b_3_taken ? g_b_at_3[0] - g_b0[0] : 0.0f;
    double ms_mean = g_ms_n ? g_ms_sum / (double)g_ms_n : 0.0;
    printf("[RealEngine] physics-surface: A x %.0f (max %.0f) z min %.0f; B still %.2f cm before the start, moved %.0f cm by 3 s, asleep seen %d; H moved %.2f cm; "
           "largest step / limit: A %.2f, B %.2f, H %.2f; riders: A %d, H %d, B %d; surfaces %u; dropped %u; surface_ms mean %.4f peak %.4f (%u frames), "
           "physics %.2f ms, %u bodies\n",
           at->location[0] - OX, g_a_x_max, g_a_z_min, g_b_still_move, b_moved, (int)g_b_asleep_seen, h_move, g_step_max[0], g_step_max[1], g_step_max[2],
           (int)g_riders_a, (int)g_riders_h, (int)g_riders_b, g_surfaces_seen, st->riders_dropped, ms_mean, g_ms_peak, g_ms_n, st->ms, st->bodies);
    for (int i = 0; i < g_ntraj; i++) printf("[RealEngine] physics-surface: t %.2f: A x %.1f z %.1f awake %.0f; H (%.1f, %.1f)\n", 0.25 * (i + 1), g_traj[i][0], g_traj[i][1], g_traj[i][2], g_traj[i][3], g_traj[i][4]);
    if (g_a_x_max < 190.0f || g_a_z_min > -50.0f || at->location[0] - OX < 200.0f)
        printf("[RealEngine] FAIL: physics-surface: A wasn't carried to the end and over its edge (x max %.0f, z min %.0f)\n", g_a_x_max, g_a_z_min), ok = false;
    if (g_step_max[0] > 1.0f || g_step_max[1] > 1.0f || g_step_max[2] > 1.0f)
        printf("[RealEngine] FAIL: physics-surface: a body was teleported (a move over v x dt x 1.5)\n"), ok = false;
    if (g_b_still_move > 1.0f || !g_b_start_taken) printf("[RealEngine] FAIL: physics-surface: B moved on the still belt (%.2f cm)\n", g_b_still_move), ok = false;
    if (b_moved < 100.0f) printf("[RealEngine] FAIL: physics-surface: B wasn't woken and carried when its belt started (%.0f cm)\n", b_moved), ok = false;
    if (h_move > 3.0f) printf("[RealEngine] FAIL: physics-surface: the held body moved %.2f cm\n", h_move), ok = false;
    if (!g_riders_a || !g_riders_h || !g_riders_b) printf("[RealEngine] FAIL: physics-surface: the riders' lists miss a body (A %d, H %d, B %d)\n", (int)g_riders_a, (int)g_riders_h, (int)g_riders_b), ok = false;
    if (st->riders_dropped) printf("[RealEngine] FAIL: physics-surface: %u riders dropped\n", st->riders_dropped), ok = false;
    if (g_surfaces_seen < 3u) printf("[RealEngine] FAIL: physics-surface: %u surfaces set (3 wanted)\n", g_surfaces_seen), ok = false;
    if (ms_mean > 0.05) printf("[RealEngine] FAIL: physics-surface: surface_ms mean %.4f > 0.05\n", ms_mean), ok = false;
    if (st->bodies < 400u) printf("[RealEngine] FAIL: physics-surface: %u bodies (400 wanted)\n", st->bodies), ok = false;
    printf("[RealEngine] physics-surface: %s\n", ok ? "PASS" : "FAIL");
    editor_stop(ed, 0.0);
    return ok;
}
