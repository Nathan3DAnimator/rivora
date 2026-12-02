// (2026-11-26, Q24.5) The NavMesh that changes while playing (--nav-dynamic-test, the suite's nav_dynamic; notas-dev/ia.md
// "NavMesh dinâmica"), on a 100 m floor:
//   A. a 16 m wall with a 2 m gap; an AI walks through it, and a crate (a Dynamic Obstacle, moved each frame without a touch)
//      is pushed into the gap: its tiles are built again on the workers, the AI's path again: it goes round the wall's end;
//   B. a wall across the whole floor whose only opening is a closed door (a Dynamic Obstacle) with a Smart Link over it:
//      the AI comes to the link, its event (the hook) opens the door, the AI goes through. Before playing, the link turned
//      off leaves no way (Set Smart Link Enabled), on again the way is back;
//   C. agent types: a wall with a 70 cm slot and a 160 cm one: the Small agent goes by the slot, the Human by the wide one,
//      the Large one round the wall (one NavMesh each);
//   and a crate with physics marked Dynamic Obstacle is in the NavMesh (watched too).
// Measured: a tile built again on the worker (ms), the main thread's navmesh_update each frame (the hitches), the paths.
#include "nav_dynamic_test.h"

#include <math.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include "ai.h"
#include "components.h"
#include "ecs.h"
#include "editor.h"
#include "navmesh.h"
#include "platform.h"

static Entity g_walker_a, g_walker_b, g_crate, g_door, g_link, g_phys;
static float g_max_abs_y, g_crate_y0;
static bool g_sent, g_pushed, g_off_no_way, g_on_way;
static uint32_t g_events, g_built_before_push, g_built_after_push;
static double g_tile_ms_max, g_batch_ms_max, g_update_ms_max, g_update_ms_sum, g_door_open_t, g_push_t;
static uint32_t g_frames, g_last_built, g_tile_n;
static double g_tile_sum;
static float g_len_type[NAV_AGENT_COUNT];
static uint32_t g_tiles_type[NAV_AGENT_COUNT];
static double g_query_ms_type[NAV_AGENT_COUNT];

static const float A_START[3] = { -800.0f, 0.0f, 0.0f }, A_GOAL[3] = { 800.0f, 0.0f, 0.0f };
static const float B_START[3] = { 2000.0f, 3000.0f, 0.0f }, B_GOAL[3] = { 4000.0f, 3000.0f, 0.0f };

static Entity box(Editor* ed, float x0, float y0, float z0, float x1, float y1, float z1, uint32_t mob) {
    Entity e = editor_spawn_shape(ed, SHAPE_CUBE, (float[3]){ (x0 + x1) * 0.5f, (y0 + y1) * 0.5f, (z0 + z1) * 0.5f }, 0.0);
    CTransform* t = ecs_get(&ed->world, e, COMP_TRANSFORM);
    if (t) {
        t->scale[0] = (x1 - x0) / 100.0f, t->scale[1] = (y1 - y0) / 100.0f, t->scale[2] = (z1 - z0) / 100.0f;
        t->flags = (t->flags & ~TRANSFORM_MOBILITY_MASK) | mob;
    }
    return e;
}

static Entity walker(Editor* ed, const char* name, const float at[3], float radius, float half) {
    World* w = &ed->world;
    Entity e = ecs_create(w, COMP_BIT(COMP_NAME) | COMP_BIT(COMP_TRANSFORM) | COMP_BIT(COMP_CHARACTER) | COMP_BIT(COMP_AI_AGENT));
    if (!e) return e;
    snprintf(((CName*)ecs_get(w, e, COMP_NAME))->text, RE_NAME_MAX, "%s", name);
    CTransform* t = ecs_get(w, e, COMP_TRANSFORM);
    memcpy(t->location, at, 12);
    t->location[2] += half + 1.0f;
    t->scale[0] = t->scale[1] = t->scale[2] = 1.0f, t->flags = MOBILITY_MOVABLE;
    CCharacter* c = ecs_get(w, e, COMP_CHARACTER);
    c->max_walk_speed = 600.0f, c->jump_z_velocity = 520.0f, c->gravity_scale = 1.0f, c->radius = radius, c->half_height = half;
    CAIAgent* a = ecs_get(w, e, COMP_AI_AGENT);
    a->mode = AI_MODE_NONE, a->team = 0, a->sight_radius = 100.0f;
    return e;
}

// the Smart Link's event (in place of a Blueprint's Event On Smart Link Reached): the door opens (up 3.2 m)
static void on_link(World* w, Entity link, Entity agent, const float dest[3]) {
    (void)dest;
    if (link != g_link || agent != g_walker_b) return;
    g_events++;
    CTransform* t = ecs_get(w, g_door, COMP_TRANSFORM);
    if (t && g_door_open_t == 0.0) t->location[2] += 320.0f, ecs_touch(w, g_door), g_door_open_t = re_time_seconds();
}

static void step(Editor* ed, double dt) {
    World* w = &ed->world;
    const NavMeshStats* s = navmesh_stats();
    navmesh_set_smart_link_hook(on_link);
    if (!g_sent && ed->play_time > 0.2) {
        ai_move_to(w, g_walker_a, A_GOAL, 40.0f);
        ai_move_to(w, g_walker_b, B_GOAL, 40.0f);
        g_sent = true, g_last_built = s->tiles_built;
    }
    // A: the crate pushed into the gap at 2 m/s (its place set, no touch: the NavMesh watches its Dynamic Obstacles)
    CTransform* ct = ecs_get(w, g_crate, COMP_TRANSFORM);
    if (g_sent && ct && ed->play_time > 0.3 && ct->location[1] > 0.0f) {
        if (!g_pushed) g_pushed = true, g_built_before_push = s->tiles_built, g_push_t = re_time_seconds();
        ct->location[1] = fmaxf(ct->location[1] - 1200.0f * (float)dt, 0.0f); // (12 m/s: shut in half a second)
    }
    if (g_pushed && !g_built_after_push && ct && ct->location[1] <= 0.0f) g_built_after_push = 1;
    const CTransform* at = ecs_alive(w, g_walker_a) ? ecs_get(w, g_walker_a, COMP_TRANSFORM) : NULL;
    if (at && g_sent) g_max_abs_y = fmaxf(g_max_abs_y, fabsf(at->location[1]));
    // the costs: each tile built again while playing (the worker's), navmesh_update on this thread each frame
    if (s->tiles_built != g_last_built) { // (a batch in: its tiles' average, the slowest one)
        g_tile_ms_max = fmax(g_tile_ms_max, s->last_tile_ms), g_batch_ms_max = fmax(g_batch_ms_max, s->last_batch_ms);
        if (s->last_batch_tiles) g_tile_sum += s->last_batch_ms, g_tile_n += s->last_batch_tiles;
        g_last_built = s->tiles_built;
    }
    if (g_sent) g_update_ms_max = fmax(g_update_ms_max, s->update_ms), g_update_ms_sum += s->update_ms, g_frames++;
}

bool nav_dynamic_test_setup(Editor* ed) {
    World* w = &ed->world;
    ecs_shutdown(w);
    ecs_init(w);
    ed->selected = ENTITY_NONE;
    Entity floor = editor_spawn_shape(ed, SHAPE_PLANE, (float[3]){ 0, 0, 0 }, 0.0);
    CTransform* ft = ecs_get(w, floor, COMP_TRANSFORM);
    if (ft) ft->scale[0] = ft->scale[1] = 100.0f, ft->location[2] = -1.0f, ft->flags = MOBILITY_STATIC;
    // A. the wall at x 0 (y -1500..1500) with its 2 m gap; the crate beside the gap, to be pushed in
    box(ed, -10.0f, -800.0f, 0.0f, 10.0f, -100.0f, 300.0f, MOBILITY_STATIC);
    box(ed, -10.0f, 100.0f, 0.0f, 10.0f, 800.0f, 300.0f, MOBILITY_STATIC);
    g_crate = box(ed, -175.0f, 470.0f, 0.0f, -25.0f, 730.0f, 200.0f, MOBILITY_MOVABLE);
    CTransform* ct = ecs_get(w, g_crate, COMP_TRANSFORM);
    if (ct) ct->flags |= TRANSFORM_NAV_DYNAMIC, g_crate_y0 = ct->location[1];
    g_walker_a = walker(ed, "Walker_Gap", A_START, 34.0f, 88.0f);
    // B. the wall at x 3000 across the whole floor, its door (closed) at y 2900..3100, the Smart Link over it
    box(ed, 2990.0f, -5000.0f, 0.0f, 3010.0f, 2900.0f, 300.0f, MOBILITY_STATIC);
    box(ed, 2990.0f, 3100.0f, 0.0f, 3010.0f, 5000.0f, 300.0f, MOBILITY_STATIC);
    g_door = box(ed, 2990.0f, 2900.0f, 0.0f, 3010.0f, 3100.0f, 300.0f, MOBILITY_MOVABLE);
    CTransform* dt = ecs_get(w, g_door, COMP_TRANSFORM);
    if (dt) dt->flags |= TRANSFORM_NAV_DYNAMIC;
    g_link = ecs_create(w, COMP_BIT(COMP_NAME) | COMP_BIT(COMP_TRANSFORM) | COMP_BIT(COMP_NAV));
    if (g_link) {
        snprintf(((CName*)ecs_get(w, g_link, COMP_NAME))->text, RE_NAME_MAX, "NavLinkProxy_Door");
        CTransform* lt = ecs_get(w, g_link, COMP_TRANSFORM);
        lt->location[0] = 3000.0f, lt->location[1] = 3000.0f, lt->location[2] = 0.0f;
        lt->scale[0] = lt->scale[1] = lt->scale[2] = 1.0f;
        CNav* nv = ecs_get(w, g_link, COMP_NAV);
        nv->kind = NAV_LINK_PROXY, nv->direction = NAV_LINK_BOTH_WAYS, nv->snap_radius = 60.0f;
        nv->left[0] = -150.0f, nv->right[0] = 150.0f;
        nv->link_flags = NAV_LINK_SMART;
    }
    g_walker_b = walker(ed, "Walker_Door", B_START, 34.0f, 88.0f);
    // C. the wall at x -3000 (y -1500..1500): a 72 cm slot at y 0, a 160 cm one at y 800; a Small and a Large agent
    box(ed, -3010.0f, -1500.0f, 0.0f, -2990.0f, -36.0f, 300.0f, MOBILITY_STATIC);
    box(ed, -3010.0f, 36.0f, 0.0f, -2990.0f, 720.0f, 300.0f, MOBILITY_STATIC);
    box(ed, -3010.0f, 880.0f, 0.0f, -2990.0f, 1500.0f, 300.0f, MOBILITY_STATIC);
    walker(ed, "Small_Agent", (float[3]){ -3800.0f, -2500.0f, 0.0f }, 12.0f, 30.0f);
    walker(ed, "Large_Agent", (float[3]){ -3800.0f, 2500.0f, 0.0f }, 90.0f, 150.0f);
    // and a crate with physics, a Dynamic Obstacle: in the NavMesh where it lies
    g_phys = box(ed, 1500.0f, -3500.0f, 0.0f, 1600.0f, -3400.0f, 100.0f, MOBILITY_MOVABLE);
    if (g_phys && ecs_add(w, g_phys, COMP_RIGID_BODY)) {
        CRigidBody* rb = ecs_get(w, g_phys, COMP_RIGID_BODY);
        rb->simulate = 1, rb->enable_gravity = 1;
        CTransform* pt = ecs_get(w, g_phys, COMP_TRANSFORM);
        if (pt) pt->flags |= TRANSFORM_NAV_DYNAMIC;
    }
    double t0 = re_time_seconds();
    navmesh_wait(w, 60.0);
    printf("[RealEngine] nav_dynamic: built in %.2f s:", re_time_seconds() - t0);
    for (uint32_t t = 0; t < NAV_AGENT_COUNT; t++) {
        const NavMeshStats* s = navmesh_stats_of(t);
        g_tiles_type[t] = s->tiles;
        printf(" %s %u tiles %u polygons (r %.0f cm, slowest tile %.2f ms);", g_nav_agent_names[t], s->tiles, s->polys, s->agent_radius, s->max_tile_ms);
    }
    printf(" %u Dynamic Obstacles\n", navmesh_stats()->dyn_obstacles);
    // C: each type's way through the wall
    for (uint32_t t = 0; t < NAV_AGENT_COUNT; t++) {
        uint32_t prev = navmesh_set_agent(t);
        double q0 = re_time_seconds();
        g_len_type[t] = navmesh_path_length((float[3]){ -3500.0f, 0.0f, 1.0f }, (float[3]){ -2500.0f, 0.0f, 1.0f });
        g_query_ms_type[t] = (re_time_seconds() - q0) * 1000.0;
        uint32_t used = navmesh_current_agent();
        navmesh_set_agent(prev);
        printf("[RealEngine] nav_dynamic: the %s agent across the slotted wall: %.0f cm (%.3f ms, on the %s NavMesh)\n", g_nav_agent_names[t], g_len_type[t],
               g_query_ms_type[t], g_nav_agent_names[used]);
    }
    // B: the Smart Link turned off, no way through the closed door; on again, the way is back
    {
        CNav* nv = ecs_get(w, g_link, COMP_NAV);
        float from[3] = { B_START[0], B_START[1], 1.0f }, to[3] = { B_GOAL[0], B_GOAL[1], 1.0f }, pts[64][3];
        uint8_t fl[64];
        uint32_t n = 0;
        nv->link_flags |= NAV_LINK_DISABLED;
        navmesh_wait(w, 5.0);
        bool got = navmesh_path(from, to, pts, fl, 64, &n);
        g_off_no_way = !got || !n || fabsf(pts[n - 1][0] - to[0]) > 300.0f;
        nv->link_flags &= ~NAV_LINK_DISABLED;
        navmesh_wait(w, 5.0);
        n = 0;
        got = navmesh_path(from, to, pts, fl, 64, &n);
        bool link = false;
        for (uint32_t k = 0; k < n; k++) link |= (fl[k] & NAV_PT_LINK) != 0;
        g_on_way = got && n && fabsf(pts[n - 1][0] - to[0]) < 100.0f && link;
        printf("[RealEngine] nav_dynamic: the door's Smart Link off: %s; on: %s (%u points)\n", g_off_no_way ? "no way" : "a way (wrong)", g_on_way ? "by the link" : "no way (wrong)", n);
    }
    ed->cam.pos[0] = 0.0f, ed->cam.pos[1] = -4500.0f, ed->cam.pos[2] = 4500.0f;
    ed->cam.yaw = 90.0f, ed->cam.pitch = -50.0f;
    ed->show_nav = true;
    ed->test_step = step;
    g_sent = g_pushed = false, g_max_abs_y = 0.0f, g_events = 0, g_door_open_t = 0.0;
    editor_play(ed, 0.0);
    return navmesh_ready();
}

bool nav_dynamic_test_check(Editor* ed) {
    World* w = &ed->world;
    const NavMeshStats* s = navmesh_stats();
    bool ok = navmesh_ready();
    if (!ok) printf("[RealEngine] FAIL: nav_dynamic: no NavMesh\n");
    const CTransform* a = ecs_alive(w, g_walker_a) ? ecs_get(w, g_walker_a, COMP_TRANSFORM) : NULL;
    const CTransform* b = ecs_alive(w, g_walker_b) ? ecs_get(w, g_walker_b, COMP_TRANSFORM) : NULL;
    float da = a ? hypotf(a->location[0] - A_GOAL[0], a->location[1] - A_GOAL[1]) : 1e9f;
    float db = b ? hypotf(b->location[0] - B_GOAL[0], b->location[1] - B_GOAL[1]) : 1e9f;
    uint32_t rebuilt = s->tiles_built - g_built_before_push;
    printf("[RealEngine] nav_dynamic: the gap walker %.0f cm from its goal, farthest from the gap's line %.0f cm (round the wall: %s); %u Dynamic Obstacle moves, "
           "%u tiles built again\n",
           da, g_max_abs_y, g_max_abs_y > 750.0f ? "yes" : "no", s->dyn_moves, rebuilt);
    printf("[RealEngine] nav_dynamic: the door walker %.0f cm from its goal; the Smart Link's event %u time(s), the door opened %.2f s after the push began\n", db,
           g_events, g_door_open_t > 0.0 ? g_door_open_t - g_push_t : -1.0);
    double tile_avg = g_tile_n ? g_tile_sum / g_tile_n : 0.0;
    printf("[RealEngine] nav_dynamic: playing, %u tiles built again on the worker, %.3f ms each on average (the slowest %.3f ms, a batch %.2f ms at most); "
           "navmesh_update on the game thread %.3f ms at most, %.4f ms on average over %u frames; watching the obstacles %.4f ms\n",
           g_tile_n, tile_avg, g_tile_ms_max, g_batch_ms_max, g_update_ms_max, g_frames ? g_update_ms_sum / g_frames : 0.0, g_frames, s->dyn_ms);
    if (da > 120.0f) printf("[RealEngine] FAIL: nav_dynamic: the gap walker did not reach its goal\n"), ok = false;
    if (g_max_abs_y < 750.0f) printf("[RealEngine] FAIL: nav_dynamic: the gap walker did not go round (the crate in the gap)\n"), ok = false;
    if (!g_pushed || rebuilt < 1) printf("[RealEngine] FAIL: nav_dynamic: the pushed crate rebuilt no tile\n"), ok = false;
    if (db > 120.0f) printf("[RealEngine] FAIL: nav_dynamic: the door walker did not get through\n"), ok = false;
    if (g_events < 1) printf("[RealEngine] FAIL: nav_dynamic: the Smart Link's event never ran\n"), ok = false;
    if (!g_off_no_way || !g_on_way) printf("[RealEngine] FAIL: nav_dynamic: Set Smart Link Enabled\n"), ok = false;
    if (s->dyn_obstacles < 3) printf("[RealEngine] FAIL: nav_dynamic: %u Dynamic Obstacles watched (the crate, the door, the physics crate)\n", s->dyn_obstacles), ok = false;
    if (!g_tiles_type[NAV_AGENT_SMALL] || !g_tiles_type[NAV_AGENT_LARGE]) printf("[RealEngine] FAIL: nav_dynamic: no Small or Large NavMesh\n"), ok = false;
    bool small_slot = g_len_type[NAV_AGENT_SMALL] > 0.0f && g_len_type[NAV_AGENT_SMALL] < 1300.0f;
    bool human_wide = g_len_type[NAV_AGENT_HUMAN] > 1500.0f && g_len_type[NAV_AGENT_HUMAN] < 2600.0f;
    bool large_round = g_len_type[NAV_AGENT_LARGE] > 2900.0f;
    if (!small_slot || !human_wide || !large_round)
        printf("[RealEngine] FAIL: nav_dynamic: the agent types' ways: Small %.0f (by the slot), Human %.0f (by the wide one), Large %.0f (round)\n", g_len_type[0 + NAV_AGENT_SMALL],
               g_len_type[NAV_AGENT_HUMAN], g_len_type[NAV_AGENT_LARGE]),
            ok = false;
    if (tile_avg <= 0.0 || tile_avg > 1.0) printf("[RealEngine] FAIL: nav_dynamic: a tile built again in %.3f ms on average (1 ms at most)\n", tile_avg), ok = false;
    if (g_update_ms_max > 1.0) printf("[RealEngine] FAIL: nav_dynamic: navmesh_update took %.3f ms on the game thread (a hitch: 1 ms at most)\n", g_update_ms_max), ok = false;
    printf("[RealEngine] nav_dynamic: %s\n", ok ? "dynamic NavMesh OK" : "failed");
    navmesh_set_smart_link_hook(NULL);
    editor_stop(ed, 0.0);
    return ok;
}
