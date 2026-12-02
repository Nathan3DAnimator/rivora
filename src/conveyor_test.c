// --conveyor-test <mode> and --conveyor-test <mode>-zero (conveyor_test.h; ctest conveyor_<mode> and conveyor_<mode>_zero, the
// latter with the resource off: it must FAIL, so the test measures). Boxes of 30 cm, 5 kg, friction 0.8, on belts made of
// still cubes (the plugin's components added by the test: no assets). The scene is built far from the default level
// (OX, OY). Every mode also asserts: ConvStats.dropped == 0, PhysicsStats.riders_dropped == 0 and no teleport (a tracked
// body's move in a frame <= its speed x dt + a few cm). The numbers measured are printed with "conveyor_test".
#include "conveyor_test.h"

#include <math.h>
#include <stdio.h>
#include <string.h>

#include "../plugins/Conveyors/Source/conveyors.h"
#include "components.h"
#include "ecs.h"
#include "editor.h"
#include "gameplay_tags.h"
#include "net_coop.h"
#include "physics.h"
#include "plugin_api.h"
#include "plugins.h"
#include "render.h"
#include "spline.h"

#define OX 30000.0f
#define OY 30000.0f
#define TOP 20.0f
enum { M_CARRY = 1, M_FALL, M_FILTER, M_MACHINE, M_SPLINE, M_SAVE, M_COST, M_NET, M_DEMO };
static const char* const k_mode[] = { "", "carry", "fall", "filter", "machine", "spline", "save", "cost", "net", "demo" };

#define MAX_TRACK 16
#define MAX_EV 512
typedef struct Ev { int type; uint32_t a, b; float v[3]; double t; } Ev;
static struct {
    int mode;
    bool zero, fail, done, printed;
    double ms_sum, st_ms_sum, phys_ms_sum, fps_sum;
    uint32_t ms_n;
    // tracked bodies (no teleport)
    Entity trk[MAX_TRACK];
    float last[MAX_TRACK][3], last_v[MAX_TRACK];
    bool have[MAX_TRACK], was_sim[MAX_TRACK];
    float worst, worst_d, worst_v, worst_dt;
    int worst_i;
    Entity e[48];   // the mode's actors
    float f[48];    // the mode's numbers
    bool b[48];
    int phase;
    Ev ev[MAX_EV];
    uint32_t nev, ev_count[8];
    uint32_t u[4];
    int pl_belt, pl_comp[5];
} T;
static const char* const k_ev[] = { CONV_EV_ENTERED, CONV_EV_FELL, CONV_EV_FILTER, CONV_EV_RECEIVED, CONV_EV_OUTPUT };

#define CHECK(c, ...) do { if (!(c)) { printf("[RealEngine] FAIL: conveyor_test %s: ", k_mode[T.mode]); printf(__VA_ARGS__); printf("\n"); T.fail = true; } } while (0)

// --- rotation (the engine's rotator: R = Rz(yaw) Ry(-pitch) Rx(-roll)) ---
static void axes(float pitch, float yaw, float dir[3], float up[3]) {
    const float r = 0.017453293f, cp = cosf(pitch * r), sp = sinf(pitch * r), cy = cosf(yaw * r), sy = sinf(yaw * r);
    dir[0] = cy * cp, dir[1] = sy * cp, dir[2] = sp;
    up[0] = -sp * cy, up[1] = -sp * sy, up[2] = cp;
}
static CTransform* tr(World* w, Entity e) { return ecs_get(w, e, COMP_TRANSFORM); }
static const float* loc(World* w, Entity e) {
    static const float z[3];
    const CTransform* t = ecs_alive(w, e) ? ecs_get(w, e, COMP_TRANSFORM) : NULL;
    return t ? t->location : z;
}
static void name_it(World* w, Entity e, const char* name) {
    CName* n = ecs_get(w, e, COMP_NAME);
    if (n) snprintf(n->text, RE_NAME_MAX, "%s", name);
}
// --- the plugin's components ---
static Entity pcomp(World* w, Entity e, const char* comp) {
    int ci = plugin_comp_find(comp);
    CHECK(ci >= 0, "the Conveyors plugin is not enabled (no %s component)", comp);
    return e && ci >= 0 ? plugin_comp_add(w, e, ci) : 0;
}
static void pf(World* w, Entity e, const char* comp, const char* field, float x) {
    RePluginValue v;
    memset(&v, 0, sizeof v);
    v.v[0] = x;
    plugin_comp_set(w, e, comp, field, &v);
}
static void pv(World* w, Entity e, const char* comp, const char* field, float x, float y, float z) {
    RePluginValue v;
    memset(&v, 0, sizeof v);
    v.v[0] = x, v.v[1] = y, v.v[2] = z;
    plugin_comp_set(w, e, comp, field, &v);
}
static void ps(World* w, Entity e, const char* comp, const char* field, const char* text) {
    RePluginValue v;
    memset(&v, 0, sizeof v);
    plugin_value_string(&v, text);
    plugin_comp_set(w, e, comp, field, &v);
}
static void pa(World* w, Entity e, const char* comp, const char* field, Entity target) {
    RePluginValue v;
    memset(&v, 0, sizeof v);
    re_value_set_actor(&v, target);
    plugin_comp_set(w, e, comp, field, &v);
}
static float pget(World* w, Entity e, const char* comp, const char* field) {
    RePluginValue v;
    memset(&v, 0, sizeof v);
    plugin_comp_get(w, e, comp, field, &v);
    return v.v[0];
}
static bool call(const char* node, const RePluginValue* in, uint32_t nin, RePluginValue* out, uint32_t nout) {
    int fn = plugin_fn_find(node);
    if (fn < 0) {
        printf("[RealEngine] FAIL: conveyor_test: no node %s\n", node);
        T.fail = true;
        return false;
    }
    return plugin_fn_call_v(fn, in, nin, out, nout);
}
static void actor_in(RePluginValue* v, Entity e) { memset(v, 0, sizeof *v), re_value_set_actor(v, e); }

// --- the scene ---
static Entity floor_plane(Editor* ed) {
    Entity f = editor_spawn_shape(ed, SHAPE_PLANE, (float[3]){ OX, OY, -200 }, 0.0);
    CTransform* t = tr(&ed->world, f);
    if (t) t->scale[0] = t->scale[1] = 100.0f, t->flags = MOBILITY_STATIC;
    return f;
}
// a belt piece: its start edge's top middle at (x, y, z), heading yaw / pitch, len x width x thick cm; speed cm/s
static Entity piece(Editor* ed, float x, float y, float z, float yaw, float pitch, float len, float width, float thick, float speed, const char* name) {
    World* w = &ed->world;
    float d[3], u[3];
    axes(pitch, yaw, d, u);
    const float at[3] = { OX + x + d[0] * len * 0.5f - u[0] * thick * 0.5f, OY + y + d[1] * len * 0.5f - u[1] * thick * 0.5f, z + d[2] * len * 0.5f - u[2] * thick * 0.5f };
    Entity e = editor_spawn_shape(ed, SHAPE_CUBE, at, 0.0);
    CTransform* t = tr(w, e);
    if (!t) return e;
    t->scale[0] = len / 100.0f, t->scale[1] = width / 100.0f, t->scale[2] = thick / 100.0f;
    t->rotation[0] = pitch, t->rotation[1] = yaw, t->rotation[2] = 0.0f;
    t->flags = (t->flags & ~TRANSFORM_MOBILITY_MASK) | MOBILITY_STATIC;
    if (name) name_it(w, e, name);
    if (pcomp(w, e, CONV_BELT)) {
        pf(w, e, CONV_BELT, "Speed", T.zero ? 0.0f : speed), pf(w, e, CONV_BELT, "Length", len), pf(w, e, CONV_BELT, "Width", width);
    }
    return e;
}
// a rigid box of 30 cm and mass kg whose center is at (x, y, z)
static Entity box(Editor* ed, float x, float y, float z, const char* name, float mass) {
    World* w = &ed->world;
    Entity e = editor_spawn_shape(ed, SHAPE_CUBE, (float[3]){ OX + x, OY + y, z }, 0.0);
    CTransform* t = tr(w, e);
    if (!t) return e;
    t->scale[0] = t->scale[1] = t->scale[2] = 0.3f, t->flags = (t->flags & ~TRANSFORM_MOBILITY_MASK) | MOBILITY_MOVABLE;
    if (ecs_add(w, e, COMP_RIGID_BODY)) {
        CRigidBody* rb = ecs_get(w, e, COMP_RIGID_BODY);
        rb->simulate = 1, rb->enable_gravity = 1, rb->mass = mass, rb->friction = 0.8f, rb->restitution = 0.0f;
    }
    if (name) name_it(w, e, name);
    return e;
}
static Entity empty_actor(Editor* ed, float x, float y, float z, const char* name) {
    World* w = &ed->world;
    Entity e = ecs_create(w, COMP_BIT(COMP_NAME) | COMP_BIT(COMP_TRANSFORM));
    CTransform* t = e ? tr(w, e) : NULL;
    if (!t) return e;
    t->location[0] = OX + x, t->location[1] = OY + y, t->location[2] = z, t->scale[0] = t->scale[1] = t->scale[2] = 1.0f, t->flags = MOBILITY_MOVABLE;
    name_it(w, e, name);
    return e;
}
static Entity filter(Editor* ed, float x, float y, int mode, const char* accept, float zx, float zy, const char* name) {
    World* w = &ed->world;
    Entity e = empty_actor(ed, x, y, TOP + 20.0f, name);
    if (!pcomp(w, e, CONV_FILTER)) return e;
    ps(w, e, CONV_FILTER, "Accept", accept), pf(w, e, CONV_FILTER, "Mode", (float)mode), pv(w, e, CONV_FILTER, "Zone", zx, zy, 40.0f);
    pf(w, e, CONV_FILTER, "On", T.zero ? 0.0f : 1.0f);
    return e;
}
static Entity machine(Editor* ed, float x, float y, int capacity, float process, const char* out_mesh, Entity out_belt, const char* name) {
    World* w = &ed->world;
    Entity e = empty_actor(ed, x, y, 0.0f, name);
    if (!pcomp(w, e, CONV_MACHINE)) return e;
    pf(w, e, CONV_MACHINE, "Capacity", (float)capacity), pf(w, e, CONV_MACHINE, "Process Seconds", process);
    pv(w, e, CONV_MACHINE, "Intake", -20.0f, 0.0f, 35.0f), pv(w, e, CONV_MACHINE, "Intake Size", 30.0f, 25.0f, 25.0f), pv(w, e, CONV_MACHINE, "Outlet", 50.0f, 0.0f, 45.0f);
    ps(w, e, CONV_MACHINE, "Output Mesh", out_mesh), pa(w, e, CONV_MACHINE, "Output Belt", out_belt);
    pf(w, e, CONV_MACHINE, "Output Mass", 5.0f), pf(w, e, CONV_MACHINE, "On", T.zero ? 0.0f : 1.0f);
    return e;
}
static void track(Entity e) {
    for (int i = 0; i < MAX_TRACK; i++)
        if (!T.trk[i]) {
            T.trk[i] = e;
            return;
        }
}
static void track_step(World* w, double dt) {
    for (int i = 0; i < MAX_TRACK; i++) {
        if (!T.trk[i] || !ecs_alive(w, T.trk[i])) continue;
        const CRigidBody* rb = ecs_get(w, T.trk[i], COMP_RIGID_BODY);
        bool sim = rb && rb->simulate;
        float v[3] = { 0, 0, 0 };
        physics_get_linear_velocity(w, T.trk[i], v);
        float sp = sqrtf(v[0] * v[0] + v[1] * v[1] + v[2] * v[2]);
        const float* p = loc(w, T.trk[i]);
        if (T.have[i] && sim && T.was_sim[i] && p[2] > TOP && T.last[i][2] > TOP) { // (falling past the belts' level is the physics': a landing's depenetration is not a belt's)
            float d = sqrtf((p[0] - T.last[i][0]) * (p[0] - T.last[i][0]) + (p[1] - T.last[i][1]) * (p[1] - T.last[i][1]) + (p[2] - T.last[i][2]) * (p[2] - T.last[i][2]));
            float lim = (sp + T.last_v[i]) * 0.5f * (float)(dt > 1.0 / 120.0 ? dt : 1.0 / 120.0) * 2.0f + 3.0f;
            if (d / lim > T.worst) T.worst = d / lim, T.worst_i = i, T.worst_d = d, T.worst_v = sp, T.worst_dt = (float)dt;
        }
        memcpy(T.last[i], p, 12), T.last_v[i] = sp, T.have[i] = true, T.was_sim[i] = sim;
    }
}

// --- events (the plugin fires them; the test hears them as a Blueprint would) ---
static void ev_hook(const PluginEvent* ev, uint32_t actor, const RePluginValue* v, uint32_t n) {
    for (int k = 0; k < 5; k++) {
        if (strcmp(ev->name, k_ev[k])) continue;
        // the primary firing: on the component's actor (the plugin fires again on the item)
        uint32_t a0 = n > 0 ? re_value_actor(&v[0]) : 0u, a1 = n > 1 ? re_value_actor(&v[1]) : 0u;
        uint32_t comp = (k == 0 || k == 1) ? a1 : a0;
        if (actor != comp) return;
        T.ev_count[k]++;
        if (T.nev < MAX_EV) {
            Ev* e = &T.ev[T.nev++];
            e->type = k, e->a = a0, e->b = a1, e->t = 0.0;
            if (k == 1 && n > 2) memcpy(e->v, v[2].v, 12);
            if (k == 2 && n > 2) e->v[0] = v[2].v[0];
        }
    }
}
static int ev_find(int type, uint32_t a, uint32_t b, int from) {
    for (uint32_t i = from < 0 ? 0u : (uint32_t)from; i < T.nev; i++)
        if (T.ev[i].type == type && (!a || T.ev[i].a == a) && (!b || T.ev[i].b == b)) return (int)i;
    return -1;
}
static int ev_count_of(int type, uint32_t a, uint32_t b) {
    int n = 0;
    for (uint32_t i = 0; i < T.nev; i++) n += T.ev[i].type == type && (!a || T.ev[i].a == a) && (!b || T.ev[i].b == b);
    return n;
}
static float stat(int i) { // Get Conveyor Stats: pieces, items, tick ms, dropped
    RePluginValue out[4];
    memset(out, 0, sizeof out);
    call("Get Conveyor Stats", NULL, 0, out, 4);
    return out[i].v[0];
}

// =====================================================================================================================
// carry
static Entity g_a, g_off, g_back, g_steep;
static float g_carry[24];
static void carry_setup(Editor* ed) {
    floor_plane(ed);
    piece(ed, -400, 0, TOP, 0, 0, 400, 60, 20, 100, "P1");
    // the turn: three chords of 30 degrees on a circle of radius 150 around (0, 150), each spinning around it
    for (int k = 0; k < 3; k++) {
        float th = (15.0f + 30.0f * (float)k) * 0.017453293f;
        Entity e = piece(ed, 150.0f * sinf(th), 150.0f - 150.0f * cosf(th), TOP, 15.0f + 30.0f * (float)k, 0, 78, 60, 20, 100, "Turn");
        // (the piece's start edge is at its start: move it to the arc by its middle)
        CTransform* t = tr(&ed->world, e);
        if (t) t->location[0] = OX + 150.0f * sinf(th), t->location[1] = OY + 150.0f - 150.0f * cosf(th), t->location[2] = TOP - 10.0f;
        pf(&ed->world, e, CONV_BELT, "Turn Radius", 150.0f);
    }
    piece(ed, 150, 150, TOP, 90, 15, 200, 60, 20, 100, "Ramp");
    piece(ed, 150, 150.0f + 200.0f * cosf(15.0f * 0.017453293f), TOP + 200.0f * sinf(15.0f * 0.017453293f), 90, 0, 200, 60, 20, 100, "P4");
    g_a = box(ed, -350, 0, TOP + 15.5f, "BoxA", 5.0f);
    track(g_a);
    // belt Off: a piece, a box riding it, switched off at 1.5 s
    Entity off = piece(ed, -400, 800, TOP, 0, 0, 800, 60, 20, 100, "POff");
    T.e[0] = off, g_off = box(ed, -300, 800, TOP + 15.5f, "BoxOff", 5.0f), track(g_off);
    // speed -100 at 2.5 s: it comes back
    T.e[1] = piece(ed, -400, 1000, TOP, 0, 0, 800, 60, 20, 100, "PBack");
    g_back = box(ed, 0, 1000, TOP + 15.5f, "BoxBack", 5.0f), track(g_back);
    // a 40 degree ramp, steeper than its friction (0.8: 38.7 degrees): carried only by friction, it slides back down
    T.e[2] = piece(ed, -150, 1200, 40.0f, 0, 40, 300, 60, 20, 100, "PSteep");
    {
        float d[3], u[3];
        axes(40, 0, d, u);
        float s = 100.0f;
        g_steep = box(ed, -150 + d[0] * s + u[0] * 15.5f, 1200, 40.0f + d[2] * s + u[2] * 15.5f, "BoxSteep", 5.0f), track(g_steep);
    }
    CTransform* st = tr(&ed->world, g_steep);
    if (st) st->rotation[0] = 40.0f;
    ed->cam.pos[0] = OX - 600.0f, ed->cam.pos[1] = OY - 700.0f, ed->cam.pos[2] = 700.0f, ed->cam.yaw = 50.0f, ed->cam.pitch = -30.0f;
}
static void carry_step(Editor* ed, double t) {
    World* w = &ed->world;
    const float* a = loc(w, g_a);
    float x = a[0] - OX, y = a[1] - OY;
    if (x > -300 && x < -20) { // P1
        if (fabsf(y) > g_carry[0]) g_carry[0] = fabsf(y);
    } else if (y > 190 && y < 530 && x > 100) { // ramp and P4
        if (fabsf(x - 150) > g_carry[0]) g_carry[0] = fabsf(x - 150);
    }
    if (!g_carry[1] && y > 535 && a[2] > 55) g_carry[1] = (float)t; // the end
    // belt Off at 1.5 s
    if (!T.b[0] && t >= 1.5) pf(w, T.e[0], CONV_BELT, "On", 0.0f), T.b[0] = true;
    if (t >= 2.5 && !g_carry[3]) g_carry[3] = loc(w, g_off)[0] - OX, g_carry[4] = 1.0f;
    if (t >= 4.5 && g_carry[4] == 1.0f) g_carry[5] = loc(w, g_off)[0] - OX, g_carry[4] = 2.0f;
    // speed -100 at 2.5 s
    if (!T.b[1] && t >= 2.5) g_carry[6] = loc(w, g_back)[0] - OX, pf(w, T.e[1], CONV_BELT, "Speed", T.zero ? 0.0f : -100.0f), T.b[1] = true;
    if (t >= 6.5 && !g_carry[7]) g_carry[7] = loc(w, g_back)[0] - OX, g_carry[8] = 1.0f;
    if (!g_carry[9] && t >= 0.5) g_carry[9] = loc(w, g_steep)[0] - OX;
    if (t >= 3.5 && !g_carry[10]) g_carry[10] = loc(w, g_steep)[0] - OX, g_carry[11] = 1.0f;
}
static void carry_check(Editor* ed) {
    (void)ed;
    const float len = 350.0f + 235.6f + 200.0f + 200.0f, ratio = g_carry[1] > 0.0f ? g_carry[1] / (len / 100.0f) : 0.0f;
    printf("[RealEngine] conveyor_test carry: the box reached the end at %.2f s (path %.0f cm: x%.2f of length / speed), lateral max %.1f cm; belt Off: x %.1f at 2.5 s, %.1f at 4.5 s (%.2f cm); "
           "speed -100: x %.0f at the switch, %.0f 4 s later; 40 degree ramp: x %.1f -> %.1f\n",
           g_carry[1], len, ratio, g_carry[0], g_carry[3], g_carry[5], fabsf(g_carry[5] - g_carry[3]), g_carry[6], g_carry[7], g_carry[9], g_carry[10]);
    CHECK(g_carry[1] > 0.0f && ratio >= 0.95f && ratio <= 1.35f, "the box did not reach the end in length / speed x [1.0, 1.35] (x%.2f)", ratio);
    CHECK(g_carry[0] < 30.0f, "the box left its side (%.1f cm off the middle, Width/2 = 30)", g_carry[0]);
    CHECK(g_carry[3] > -250.0f && fabsf(g_carry[5] - g_carry[3]) < 1.0f, "belt Off: the box moved %.2f cm in 2 s (or it never rode: x %.0f)", fabsf(g_carry[5] - g_carry[3]), g_carry[3]);
    CHECK(g_carry[7] < g_carry[6] - 100.0f, "speed -100: the box did not come back (x %.0f -> %.0f)", g_carry[6], g_carry[7]);
    CHECK(g_carry[10] < g_carry[9] - 20.0f, "the 40 degree ramp did not slide the box back (x %.1f -> %.1f)", g_carry[9], g_carry[10]);
}

// =====================================================================================================================
// fall
static void fall_setup(Editor* ed) {
    floor_plane(ed);
    World* w = &ed->world;
    T.e[0] = piece(ed, -300, 0, TOP, 0, 0, 400, 60, 20, 100, "PEnd"), T.e[1] = box(ed, -250, 0, TOP + 15.5f, "BoxEnd", 5.0f);
    T.e[2] = piece(ed, -200, 400, TOP, 0, 0, 400, 60, 20, 100, "PEdge"), T.e[3] = box(ed, -150, 400, TOP + 15.5f, "BoxEdge", 5.0f);
    T.e[4] = piece(ed, -200, 800, TOP, 0, 0, 400, 60, 20, 100, "PRail"), T.e[5] = box(ed, -150, 800, TOP + 15.5f, "BoxRail", 5.0f);
    pf(w, T.e[4], CONV_BELT, "Rail Height", 20.0f); // (cm above the pivot, which is the cube's middle: 10 cm over the belt's top)
    track(T.e[1]), track(T.e[3]), track(T.e[5]);
    ed->cam.pos[0] = OX - 400.0f, ed->cam.pos[1] = OY - 500.0f, ed->cam.pos[2] = 600.0f, ed->cam.yaw = 60.0f, ed->cam.pitch = -30.0f;
}
static void fall_step(Editor* ed, double t) {
    World* w = &ed->world;
    if (!T.b[0] && t >= 1.5) { // the side push, 300 cm/s
        const float imp[3] = { 0, 300, 0 };
        for (int k = 3; k <= 5; k += 2) physics_add_impulse(w, T.e[k], imp, true);
        T.b[0] = true;
    }
    if (!T.b[1] && t >= 3.0) { // before the rail box rides off the belt's end
        T.f[0] = loc(w, T.e[3])[2], T.f[1] = loc(w, T.e[5])[2], T.f[2] = loc(w, T.e[5])[1] - OY - 800.0f;
        T.f[3] = (float)ev_count_of(1, T.e[3], 0), T.f[4] = (float)ev_count_of(1, T.e[5], 0);
        T.b[1] = true;
    }
}
static void fall_check(Editor* ed) {
    World* w = &ed->world;
    const float zend = loc(w, T.e[1])[2], zedge = T.f[0], zrail = T.f[1];
    int fell = ev_count_of(1, T.e[1], 0), fell_edge = (int)T.f[3], fell_rail = (int)T.f[4];
    printf("[RealEngine] conveyor_test fall: the end: fell events %d, z %.0f; pushed, no rails: fell events %d, z %.0f; pushed, Rail Height 10: fell events %d, z %.0f, y %.0f\n", fell, zend, fell_edge, zedge, fell_rail,
           zrail, T.f[2]);
    CHECK(fell == 1, "On Conveyor Item Fell fired %d times at the end (once wanted)", fell);
    CHECK(zend < TOP - 30.0f, "the box's z ended %.0f (30+ cm under the belt's top wanted)", zend);
    CHECK(zedge < TOP - 30.0f && fell_edge >= 1, "the pushed box did not fall off the edge (z %.0f, %d events)", zedge, fell_edge);
    CHECK(zrail > TOP + 10.0f && fell_rail == 0, "the rail did not keep the pushed box (z %.0f, %d events)", zrail, fell_rail);
}

// =====================================================================================================================
// filter
static Entity f_item[16];
static void filter_setup(Editor* ed) {
    floor_plane(ed);
    World* w = &ed->world;
    // F1 (Pass): 4 items, 3 accepted by Kind / tag / name, a barrel refused: only the event
    T.e[0] = piece(ed, -300, 0, TOP, 0, 0, 600, 60, 20, 100, "PF1");
    filter(ed, 0, 0, CONV_MODE_PASS, "Crate;Pack*", 60, 40, "FilterPass");
    f_item[0] = box(ed, -250, 0, TOP + 15.5f, "Plain1", 5.0f), f_item[1] = box(ed, -170, 0, TOP + 15.5f, "Plain2", 5.0f);
    f_item[2] = box(ed, -90, 0, TOP + 15.5f, "Pack_3", 5.0f), f_item[3] = box(ed, -10, 0, TOP + 15.5f, "Barrel", 5.0f);
    if (pcomp(w, f_item[0], CONV_ITEM)) ps(w, f_item[0], CONV_ITEM, "Kind", "Crate");
    gt_add(w, f_item[1], "Crate");
    for (int i = 0; i < 4; i++) track(f_item[i]);
    // F2 (Stop): a heavy barrel first, three crates behind it
    T.e[1] = piece(ed, -450, 400, TOP, 0, 0, 900, 40, 20, 60, "PF2");
    T.e[2] = filter(ed, 0, 400, CONV_MODE_STOP, "Crate", 60, 40, "FilterStop");
    f_item[4] = box(ed, -150, 400, TOP + 15.5f, "Barrel2", 60.0f);
    for (int i = 0; i < 3; i++) {
        f_item[5 + i] = box(ed, -250 - 80.0f * (float)i, 400, TOP + 15.5f, "Crate", 5.0f);
        gt_add(w, f_item[5 + i], "Crate");
        track(f_item[5 + i]);
    }
    track(f_item[4]);
    // F3 (Divert): the barrel pushed onto the side belt
    T.e[3] = piece(ed, -300, 800, TOP, 0, 0, 600, 40, 20, 100, "PF3");
    T.e[4] = piece(ed, -300, 850, TOP, 0, 0, 600, 60, 20, 100, "PF3B"); // (its side at y 820, the main belt's at 820: flush)
    T.e[5] = filter(ed, 0, 800, CONV_MODE_DIVERT, "Crate", 60, 40, "FilterDivert");
    pa(w, T.e[5], CONV_FILTER, "Divert Onto", T.e[4]), pf(w, T.e[5], CONV_FILTER, "Push Speed", 150.0f), pv(w, T.e[5], CONV_FILTER, "Push Direction", 0, 1, 0);
    f_item[8] = box(ed, -200, 800, TOP + 15.5f, "Barrel3", 5.0f);
    track(f_item[8]);
    ed->cam.pos[0] = OX - 500.0f, ed->cam.pos[1] = OY - 600.0f, ed->cam.pos[2] = 700.0f, ed->cam.yaw = 60.0f, ed->cam.pitch = -30.0f;
}
static void filter_step(Editor* ed, double t) {
    World* w = &ed->world;
    if (t >= 4.8 && !T.b[0]) { // the stopped barrel's state, then the release
        T.f[0] = loc(w, f_item[4])[0] - OX;
        for (int i = 0; i < 3; i++) T.f[1 + i] = loc(w, f_item[5 + i])[0] - OX;
        RePluginValue in, out;
        actor_in(&in, T.e[2]);
        memset(&out, 0, sizeof out);
        call("Release Filtered Item", &in, 1, &out, 1);
        T.f[4] = (float)(re_value_actor(&out) == f_item[4]);
        T.b[0] = true;
    }
    if (!T.b[1] && t >= 3.0) T.f[5] = loc(w, f_item[4])[0] - OX, T.b[1] = true; // held since ~1.4 s
    if (T.f[6] == 0.0f) {
        Entity r[32];
        uint32_t n = physics_surface_riders(w, T.e[4], r, 32);
        for (uint32_t i = 0; i < n && i < 32; i++)
            if (r[i] == f_item[8]) T.f[6] = (float)t;
    }
}
static void filter_check(Editor* ed) {
    World* w = &ed->world;
    // the Pass filter's decisions: Accepted by item
    int acc[4] = { -1, -1, -1, -1 };
    for (int i = 0; i < 4; i++) {
        int k = ev_find(2, 0, f_item[i], 0);
        if (k >= 0) acc[i] = T.ev[k].v[0] > 0.5f;
    }
    float bx = loc(w, f_item[4])[0] - OX;
    int once = 1;
    for (int i = 0; i < 9; i++)
        if (f_item[i] && ev_count_of(2, 0, f_item[i]) > 1) once = 0;
    printf("[RealEngine] conveyor_test filter: Pass: accepted Kind %d, tag %d, name %d, barrel %d, x %.0f %.0f %.0f %.0f; Stop: barrel held at x %.1f (3 s: %.1f), crates behind x %.0f %.0f %.0f, released %.0f (%.0f cm after 3 s); "
           "Divert: on the side belt at %.2f s (zone entry %d events), y %.0f; filter events once per entry: %d\n",
           acc[0], acc[1], acc[2], acc[3], loc(w, f_item[0])[0] - OX, loc(w, f_item[1])[0] - OX, loc(w, f_item[2])[0] - OX, loc(w, f_item[3])[0] - OX, T.f[0], T.f[5], T.f[1], T.f[2], T.f[3],
           T.f[4], bx - T.f[0], T.f[6], ev_count_of(2, 0, f_item[8]), loc(w, f_item[8])[1] - OY - 800.0f, once);
    CHECK(acc[0] == 1 && acc[1] == 1 && acc[2] == 1 && acc[3] == 0, "Accept by Kind / tag / name: %d %d %d, barrel %d (1 1 1 0 wanted)", acc[0], acc[1], acc[2], acc[3]);
    for (int i = 0; i < 4; i++) CHECK(loc(w, f_item[i])[0] - OX > 60.0f, "Pass: item %d did not go on (x %.0f)", i, loc(w, f_item[i])[0] - OX);
    CHECK(fabsf(T.f[0]) < 90.0f && fabsf(T.f[5] - T.f[0]) < 20.0f, "Stop: the barrel was not held in the zone for 3 s (x %.1f then %.1f)", T.f[5], T.f[0]);
    CHECK(T.f[1] < T.f[0] && T.f[2] < T.f[0] && T.f[3] < T.f[0], "Stop: a crate passed the barrel (barrel %.0f, crates %.0f %.0f %.0f)", T.f[0], T.f[1], T.f[2], T.f[3]);
    CHECK(T.f[4] > 0.5f && bx - T.f[0] > 100.0f, "Release Filtered Item: the barrel did not go on (%.0f cm)", bx - T.f[0]);
    CHECK(T.f[6] > 0.0f && T.f[6] < 5.0f, "Divert: the barrel never rode the side belt");
    CHECK(once, "On Conveyor Filter fired more than once for an entry");
}

// =====================================================================================================================
// machine
static void machine_line(Editor* ed, float y, int capacity, float process, const char* mesh, int items, int idx) {
    World* w = &ed->world;
    Entity in = piece(ed, -200, y, TOP, 0, 0, 500, 60, 20, 100, "MIn");
    Entity out = piece(ed, 300, y, TOP, 0, 0, 500, 60, 20, 100, "MOut");
    (void)in;
    char nm[32];
    snprintf(nm, sizeof nm, "Machine%d", idx);
    T.e[idx] = machine(ed, 300, y, capacity, process, mesh, out, nm);
    for (int i = 0; i < items; i++) {
        snprintf(nm, sizeof nm, "Item%d_%d", idx, i);
        Entity b = box(ed, 60.0f - 120.0f * (float)i, y, TOP + 15.5f, nm, 5.0f);
        T.e[10 + idx * 4 + i] = b;
        track(b);
    }
    (void)w;
}
static void machine_setup(Editor* ed) {
    floor_plane(ed);
    machine_line(ed, 0, 1, 1.0f, "", 3, 0);       // 3 in, 3 out in order
    machine_line(ed, 300, 1, 1.0f, "cube", 1, 1);  // a new one out, the taken destroyed
    machine_line(ed, 600, 1, 1.0f, "-", 1, 2);     // a sink
    machine_line(ed, 900, 0, 1.0f, "cube", 0, 3);  // a spawner
    machine_line(ed, 1200, 1, -1.0f, "", 1, 4);    // held until Release
    ed->cam.pos[0] = OX + 150.0f, ed->cam.pos[1] = OY - 600.0f, ed->cam.pos[2] = 700.0f, ed->cam.yaw = 90.0f, ed->cam.pitch = -35.0f;
}
static void machine_step(Editor* ed, double t) {
    World* w = &ed->world;
    if (!T.b[0] && t >= 5.0) { // Process Seconds -1: the Blueprint releases
        RePluginValue in, out[1], g[3];
        memset(g, 0, sizeof g), actor_in(&in, T.e[4]);
        call("Get Conveyor Machine", &in, 1, g, 3);
        T.f[0] = g[0].v[0];
        T.f[1] = (float)ev_count_of(4, T.e[4], 0);
        memset(out, 0, sizeof out);
        call("Conveyor Machine Release", &in, 1, out, 1);
        T.b[0] = true, T.f[2] = (float)t;
    }
    if (T.b[0] && !T.b[1] && t >= 5.4) {
        RePluginValue in, g[3];
        memset(g, 0, sizeof g), actor_in(&in, T.e[4]);
        call("Get Conveyor Machine", &in, 1, g, 3);
        T.f[3] = g[0].v[0], T.f[4] = (float)ev_count_of(4, T.e[4], 0), T.b[1] = true;
    }
    if (t < 5.5) T.f[5] = (float)ev_count_of(4, T.e[3], 0); // the spawner's outputs within 5.5 s
    // never two outputs within the clear distance: at an output the last one is away
    for (uint32_t i = T.nev ? T.nev - 1 : 0; T.nev && i < T.nev; i++)
        if (T.ev[i].type == 4 && T.ev[i].t == 0.0) {
            T.ev[i].t = t;
            for (int k = (int)i - 1; k >= 0; k--)
                if (T.ev[k].type == 4 && T.ev[k].a == T.ev[i].a) {
                    const float* mp = loc(w, T.ev[i].a);
                    float dx = loc(w, T.ev[k].b)[0] - (mp[0] + 50.0f), dy = loc(w, T.ev[k].b)[1] - mp[1];
                    float d = sqrtf(dx * dx + dy * dy);
                    if (ecs_alive(w, T.ev[k].b) && (T.f[7] == 0.0f || d < T.f[7])) T.f[7] = d;
                    break;
                }
        }
}
static void machine_check(Editor* ed) {
    World* w = &ed->world;
    // line 0: the outputs in order
    int order_ok = 1, outs0 = ev_count_of(4, T.e[0], 0), recv0 = ev_count_of(3, T.e[0], 0);
    int last = -1;
    for (int i = 0; i < 3; i++) {
        int k = ev_find(4, T.e[0], T.e[10 + i], 0);
        if (k < 0 || k < last) order_ok = 0;
        last = k;
    }
    int in_order = 1; // the first in is the first out: items 0, 1, 2 reach the machine in that order (0 is the front)
    int recv_order[3] = { ev_find(3, T.e[0], T.e[10], 0), ev_find(3, T.e[0], T.e[11], 0), ev_find(3, T.e[0], T.e[12], 0) };
    if (!(recv_order[0] >= 0 && recv_order[0] < recv_order[1] && recv_order[1] < recv_order[2])) in_order = 0;
    float outx = 0;
    for (int i = 0; i < 3; i++) outx += loc(w, T.e[10 + i])[0] - OX;
    outx /= 3.0f;
    // line 1: a new item, the taken destroyed
    int outs1 = ev_count_of(4, T.e[1], 0), k1 = ev_find(4, T.e[1], 0, 0);
    uint32_t new1 = k1 >= 0 ? T.ev[k1].b : 0u;
    bool old_alive = ecs_alive(w, T.e[14 + 0]) ;
    // line 2: a sink
    int outs2 = ev_count_of(4, T.e[2], 0), recv2 = ev_count_of(3, T.e[2], 0);
    bool sunk = !ecs_alive(w, T.e[18]);
    printf("[RealEngine] conveyor_test machine: line 0: %d received, %d out in order %d / %d, mean x %.0f; closest previous output %.1f cm; line 1: %d out, new item %s, taken %s; line 2: %d received, %d out, sunk %d; "
           "spawner: %.0f items in 5.5 s; held until Release: %.0f inside, %.0f out before, %.0f inside after, %.0f out after\n",
           recv0, outs0, order_ok, in_order, outx, T.f[7], outs1, new1 && ecs_alive(w, new1) ? "yes" : "no", old_alive ? "alive" : "destroyed", recv2, outs2, sunk, T.f[5], T.f[0], T.f[1], T.f[3], T.f[4]);
    CHECK(recv0 == 3 && outs0 == 3 && order_ok && in_order, "3 items in, 3 out in order: %d received, %d out, order %d %d", recv0, outs0, order_ok, in_order);
    CHECK(outx > 360.0f, "the outputs did not ride the Output Belt (mean x %.0f)", outx);
    CHECK(T.f[7] == 0.0f || T.f[7] >= CONV_OUTLET_CLEAR_CM - 1.0f, "two outputs within %.1f cm of the outlet", T.f[7]);
    CHECK(outs1 == 1 && new1 && new1 != T.e[14] && ecs_alive(w, new1) && !old_alive, "Output Mesh cube: out %d, new %u, the taken alive %d", outs1, new1, old_alive);
    CHECK(recv2 == 1 && outs2 == 0 && sunk, "sink: %d received, %d out, destroyed %d", recv2, outs2, sunk);
    CHECK(T.f[5] >= 4.0f && T.f[5] <= 6.0f, "the spawner made %.0f items in 5 s (5 +-1)", T.f[5]);
    CHECK(T.f[0] == 1.0f && T.f[1] == 0.0f && T.f[3] == 0.0f && T.f[4] == 1.0f, "Process Seconds -1: held %.0f, out before %.0f, held after %.0f, out after %.0f", T.f[0], T.f[1], T.f[3], T.f[4]);
}

// =====================================================================================================================
// spline
static float g_spl_len;
static void spline_setup(Editor* ed) {
    World* w = &ed->world;
    floor_plane(ed);
    Entity s = ecs_create(w, COMP_BIT(COMP_NAME) | COMP_BIT(COMP_TRANSFORM) | COMP_BIT(COMP_SPLINE));
    name_it(w, s, "BeltSpline");
    CTransform* t = tr(w, s);
    t->location[0] = OX - 300.0f, t->location[1] = OY, t->location[2] = 0.0f, t->scale[0] = t->scale[1] = t->scale[2] = 1.0f, t->flags = MOBILITY_STATIC;
    CRail* r = ecs_get(w, s, COMP_SPLINE);
    r->kind = SPLINE_KIND_SPLINE;
    float pts[6][3] = { { 0, 0, 20 }, { 200, 0, 20 }, { 400, 200, 20 }, { 600, 200, 20 }, { 800, 200, 45 }, { 1000, 200, 70 } }; // (an S-curve, then a steady rise of 50)
    memcpy(r->points, pts, sizeof pts), r->npoints = 6;
    for (int i = 0; i < 6; i++) r->pscale[i][0] = r->pscale[i][1] = 1.0f;
    ecs_touch(w, s);
    SplineCurve c;
    if (spline_world_curve(w, s, &c)) g_spl_len = spline_distance_at_key(&c, spline_key_max(&c));
    if (pcomp(w, s, CONV_SPLINE)) pf(w, s, CONV_SPLINE, "Speed", T.zero ? 0.0f : 100.0f), pf(w, s, CONV_SPLINE, "Segment", 50.0f);
    T.e[0] = s;
    T.e[1] = box(ed, -300 + 40, 0, 20 + 15.5f, "BoxSpline", 5.0f);
    track(T.e[1]);
    ed->cam.pos[0] = OX, ed->cam.pos[1] = OY - 700.0f, ed->cam.pos[2] = 500.0f, ed->cam.yaw = 90.0f, ed->cam.pitch = -30.0f;
}
static void spline_step(Editor* ed, double t) {
    World* w = &ed->world;
    const float* p = loc(w, T.e[1]);
    float ex = OX + 700.0f, ey = OY + 200.0f;
    { float dd = sqrtf((p[0] - ex) * (p[0] - ex) + (p[1] - ey) * (p[1] - ey)); if (!T.f[3] || dd < T.f[3]) T.f[3] = dd; }
    if (!T.f[0] && sqrtf((p[0] - ex) * (p[0] - ex) + (p[1] - ey) * (p[1] - ey)) < 80.0f && p[2] > 70.0f) T.f[0] = (float)t;
    if (t > 2.0 && t < 2.2 && !T.f[2]) T.f[2] = stat(0);
}
static void spline_check(Editor* ed) {
    (void)ed;
    float segs = ceilf(g_spl_len / 50.0f - 1e-4f);
    printf("[RealEngine] conveyor_test spline: length %.0f cm, %.0f pieces (ceil(length / 50) = %.0f), the box reached the end at %.2f s (%.2f of length / speed), z at the end %.0f, final (%.0f, %.0f), closest to the end %.0f cm\n", g_spl_len, T.f[2], segs, T.f[0],
           T.f[0] / (g_spl_len / 100.0f), loc(&ed->world, T.e[1])[2], loc(&ed->world, T.e[1])[0] - OX, loc(&ed->world, T.e[1])[1] - OY, T.f[3]);
    CHECK(T.f[2] == segs, "%.0f segments, ceil(length / Segment) = %.0f", T.f[2], segs);
    CHECK(T.f[0] > 0.0f && T.f[0] / (g_spl_len / 100.0f) <= 1.5f, "the box did not go from the start to the end of the spline in time (%.2f s)", T.f[0]);
}

// =====================================================================================================================
// save
static const PluginChunk* conv_chunk(void) {
    for (uint32_t i = 0; i < plugin_chunk_count(); i++)
        if (!strcmp(plugin_chunk_at(i)->tag, CONV_SAVE_TAG)) return plugin_chunk_at(i);
    return NULL;
}
static uint8_t g_save_buf[4096];
static uint32_t g_save_n;
static void save_setup(Editor* ed) {
    World* w = &ed->world;
    floor_plane(ed);
    T.e[0] = piece(ed, -300, 0, TOP, 0, 0, 400, 60, 20, 100, "SaveBelt");
    T.e[1] = filter(ed, 0, 300, CONV_MODE_STOP, "Crate", 60, 40, "SaveFilter");
    T.e[2] = machine(ed, 300, 0, 1, 4.0f, "", 0, "SaveMachine");
    T.e[3] = box(ed, 150, 100, TOP + 15.5f, "SaveBox", 5.0f);
    (void)w;
    ed->cam.pos[0] = OX, ed->cam.pos[1] = OY - 600.0f, ed->cam.pos[2] = 500.0f, ed->cam.yaw = 90.0f, ed->cam.pitch = -30.0f;
}
static void machine_info(Entity m, float* held, float* progress) {
    RePluginValue in, g[3];
    memset(g, 0, sizeof g), actor_in(&in, m);
    call("Get Conveyor Machine", &in, 1, g, 3);
    *held = g[0].v[0], *progress = g[1].v[0];
}
static void save_step(Editor* ed, double t) {
    World* w = &ed->world;
    const PluginChunk* ch = conv_chunk();
    if (!ch) {
        if (!T.b[7]) { CHECK(false, "no CONV save chunk registered"); T.b[7] = true; }
        return;
    }
    if (!T.b[0] && t >= 0.6) { // a hand puts the box in the machine
        RePluginValue in[2], out[1];
        actor_in(&in[0], T.e[2]), actor_in(&in[1], T.e[3]);
        memset(out, 0, sizeof out);
        call("Conveyor Machine Feed", in, 2, out, 1);
        T.b[0] = true, T.f[10] = out[0].v[0];
    }
    if (!T.b[1] && t >= 0.6 + 2.0) { // progress 0.5: save
        machine_info(T.e[2], &T.f[0], &T.f[1]);
        g_save_n = ch->write(g_save_buf, sizeof g_save_buf, ch->user);
        T.b[1] = true;
        // change all: the belt Off and reversed, the filter's words and mode, the machine's item out
        RePluginValue in3[3], inf[4], inm[1], o[1];
        actor_in(&in3[0], T.e[0]), in3[1].v[0] = 0.0f, in3[2].v[0] = -50.0f;
        call("Set Conveyor", in3, 3, o, 0);
        memset(inf, 0, sizeof inf), actor_in(&inf[0], T.e[1]), plugin_value_string(&inf[1], "Zzz"), plugin_value_string(&inf[2], "Yyy"), inf[3].v[0] = 0.0f;
        call("Set Conveyor Filter", inf, 4, o, 0);
        actor_in(&inm[0], T.e[2]);
        memset(o, 0, sizeof o);
        call("Conveyor Machine Release", inm, 1, o, 1);
        machine_info(T.e[2], &T.f[2], &T.f[3]);
        T.f[4] = pget(w, T.e[0], CONV_BELT, "On"), T.f[5] = pget(w, T.e[0], CONV_BELT, "Speed");
    }
    if (T.b[1] && !T.b[2] && t >= 3.2) { // Load Progress (the chunk read)
        if (!T.zero) ch->read(g_save_buf, g_save_n, ch->user);
        T.b[2] = true;
        machine_info(T.e[2], &T.f[6], &T.f[7]);
        T.f[8] = pget(w, T.e[0], CONV_BELT, "On"), T.f[9] = pget(w, T.e[0], CONV_BELT, "Speed");
        T.f[11] = pget(w, T.e[1], CONV_FILTER, "Mode");
        RePluginValue v;
        memset(&v, 0, sizeof v);
        plugin_comp_get(w, T.e[1], CONV_FILTER, "Accept", &v);
        T.b[10] = !strcmp(re_value_string(&v), "Crate");
        // a chunk of a newer version: ignored, never misread
        uint8_t fake[256];
        memset(fake, 0, sizeof fake);
        ConvSaveHead h = { 2u, 1, 1, 1, 0 };
        memcpy(fake, &h, sizeof h);
        pf(w, T.e[0], CONV_BELT, "Speed", 33.0f);
        ch->read(fake, sizeof fake, ch->user);
        T.f[12] = pget(w, T.e[0], CONV_BELT, "Speed");
    }
}
static void save_check(Editor* ed) {
    (void)ed;
    printf("[RealEngine] conveyor_test save: chunk %u bytes; fed %.0f; at the save: held %.0f progress %.2f; changed: held %.0f, belt On %.0f Speed %.0f; loaded: held %.0f progress %.2f, belt On %.0f Speed %.0f, "
           "filter Mode %.0f Accept ok %d; version 2 chunk: speed %.0f (33 kept)\n",
           g_save_n, T.f[10], T.f[0], T.f[1], T.f[2], T.f[4], T.f[5], T.f[6], T.f[7], T.f[8], T.f[9], T.f[11], T.b[10], T.f[12]);
    CHECK(T.f[10] == 1.0f && T.f[0] == 1.0f && fabsf(T.f[1] - 0.5f) < 0.1f, "the machine did not hold the fed item at progress ~0.5 (fed %.0f, held %.0f, %.2f)", T.f[10], T.f[0], T.f[1]);
    CHECK(T.f[2] == 0.0f && T.f[4] == 0.0f && T.f[5] == -50.0f, "the changes did not apply");
    CHECK(T.f[6] == 1.0f && fabsf(T.f[7] - T.f[1]) < 0.12f, "the machine's item did not come back (held %.0f, progress %.2f, saved %.2f)", T.f[6], T.f[7], T.f[1]);
    CHECK(T.f[8] == 1.0f && T.f[9] == 100.0f, "the belt did not come back as saved (On %.0f, Speed %.0f)", T.f[8], T.f[9]);
    CHECK(T.f[11] == 1.0f && T.b[10], "the filter did not come back as saved (Mode %.0f)", T.f[11]);
    CHECK(T.f[12] == 33.0f, "a chunk of version 2 was read (speed %.0f)", T.f[12]);
}

// =====================================================================================================================
// cost
static Entity c_track[3];
static float c_start[3][3];
static void cost_setup(Editor* ed) {
    World* w = &ed->world;
    floor_plane(ed);
    int boxes = 0;
    for (int line = 0; line < 8; line++) {
        float y = 450.0f * (float)line;
        for (int k = 0; k < 5; k++) {
            float x = -600.0f + 600.0f * (float)k;
            Entity e = piece(ed, x, y, TOP, 0, k == 4 ? 3.0f : 0.0f, 600, 300, 20, 40, "CPiece");
            if (k == 1 || k == 3) pf(w, e, CONV_BELT, "Turn Radius", 3000.0f);
            for (int i = 0; i < 10 && boxes < 400; i++, boxes++) {
                    Entity b = box(ed, x + 60.0f + 45.0f * (float)(i % 5), y - 60.0f + 120.0f * (float)(i / 5), TOP + 15.5f + (k == 4 ? 14.0f : 0.0f), "CBox", 5.0f);
                    if (boxes == 7 || boxes == 21 || boxes == 33) c_track[boxes == 7 ? 0 : boxes == 21 ? 1 : 2] = b, track(b);
                }
        }
    }
    for (int i = 0; i < 4; i++) { // four filters on the first four lines (Pass: only events), four machines on the others (sinks)
        char nm[24];
        snprintf(nm, sizeof nm, "CFilter%d", i);
        filter(ed, 0, 450.0f * (float)i, CONV_MODE_PASS, "Crate", 100, 150, nm);
        snprintf(nm, sizeof nm, "CMachine%d", i);
        Entity m = machine(ed, 800, 450.0f * (float)(4 + i), 2, 2.0f, "-", 0, nm);
        pv(w, m, CONV_MACHINE, "Intake", 0.0f, 0.0f, 35.0f), pv(w, m, CONV_MACHINE, "Intake Size", 60.0f, 100.0f, 25.0f);
    }
    for (int i = 0; i < 3; i++) memcpy(c_start[i], loc(w, c_track[i]), 12);
    ed->cam.pos[0] = OX + 800.0f, ed->cam.pos[1] = OY - 2400.0f, ed->cam.pos[2] = 2200.0f, ed->cam.yaw = 90.0f, ed->cam.pitch = -42.0f;
}
static void cost_step(Editor* ed, double t, double dt) {
    (void)ed;
    if (physics_stats()->bodies > T.u[2]) T.u[2] = physics_stats()->bodies;
    if (t >= 2.0) {
        T.ms_sum += stat(2), T.st_ms_sum += physics_stats()->surface_ms, T.phys_ms_sum += physics_stats()->ms, T.fps_sum += dt > 0.0 ? 1.0 / dt : 0.0, T.ms_n++;
        if (stat(3) > 0.0f) T.f[3] = stat(3);
    }
}
static void cost_check(Editor* ed) {
    World* w = &ed->world;
    double n = T.ms_n ? (double)T.ms_n : 1.0, tick = T.ms_sum / n, surf = T.st_ms_sum / n;
    float moved = 0;
    for (int i = 0; i < 3; i++) moved += loc(w, c_track[i])[0] - c_start[i][0];
    moved /= 3.0f;
    printf("[RealEngine] conveyor_test cost: %u pieces, %.0f tracked items, %u bodies; plugin tick mean %.4f ms (budget %.2f), surface_ms mean %.4f (budget 0.05), physics %.2f ms, %.0f fps over %u frames; tracked boxes moved %.0f cm\n",
           (unsigned)stat(0), stat(1), physics_stats()->bodies, tick, CONV_BUDGET_TICK_MS, surf, T.phys_ms_sum / n, T.fps_sum / n, T.ms_n, moved);
    CHECK(stat(0) >= 40.0f && T.u[2] >= 400u, "the scene is not what was asked (%.0f pieces, %u bodies at most)", stat(0), T.u[2]);
    CHECK(tick <= (double)CONV_BUDGET_TICK_MS, "the plugin's tick costs %.4f ms (budget %.2f)", tick, CONV_BUDGET_TICK_MS);
    CHECK(surf <= 0.05, "surface_ms %.4f > 0.05", surf);
    CHECK(moved > 100.0f, "the boxes did not travel (%.0f cm in the run)", moved);
}

// =====================================================================================================================
// demo (the example scene of the article and the photo): the same pieces, put together as a developer would: a belt in, a
// gate (a filter), a machine with its own mesh (a cube) taking the crates, a belt out, a turn and a ramp
static void demo_setup(Editor* ed) {
    World* w = &ed->world;
    floor_plane(ed);
    piece(ed, -500, 0, TOP, 0, 0, 400, 80, 20, 80, "DemoIn");
    Entity gate = filter(ed, -200, 0, CONV_MODE_DIVERT, "Crate", 40, 40, "DemoGate");
    (void)gate;
    Entity out = piece(ed, -100, 0, TOP, 0, 0, 400, 80, 20, 80, "DemoMid");
    (void)out;
    Entity body = editor_spawn_shape(ed, SHAPE_CUBE, (float[3]){ OX + 380, OY, 70 }, 0.0); // the machine's mesh: the developer's own
    CTransform* bt = tr(w, body);
    if (bt) bt->scale[0] = 0.9f, bt->scale[1] = 1.4f, bt->scale[2] = 1.0f, bt->flags = (bt->flags & ~TRANSFORM_MOBILITY_MASK) | MOBILITY_STATIC | TRANSFORM_NO_COLLISION;
    CStaticMesh* sm = ecs_get(w, body, COMP_STATIC_MESH);
    if (sm) sm->base_color[0] = 0.15f, sm->base_color[1] = 0.35f, sm->base_color[2] = 0.7f;
    name_it(w, body, "DemoMachine");
    if (pcomp(w, body, CONV_MACHINE)) {
        pf(w, body, CONV_MACHINE, "Capacity", 2.0f), pf(w, body, CONV_MACHINE, "Process Seconds", 1.5f);
        pv(w, body, CONV_MACHINE, "Intake", -50.0f, 0.0f, -35.0f), pv(w, body, CONV_MACHINE, "Intake Size", 30.0f, 30.0f, 25.0f), pv(w, body, CONV_MACHINE, "Outlet", 80.0f, 0.0f, -25.0f);
        pf(w, body, CONV_MACHINE, "Hide Inside", 1.0f);
        Entity o = piece(ed, 440, 0, TOP, 0, 0, 450, 80, 20, 80, "DemoOut");
        pa(w, body, CONV_MACHINE, "Output Belt", o);
    }
    for (int i = 0; i < 7; i++) {
        Entity b = box(ed, -450.0f + 130.0f * (float)i, i % 2 ? 15.0f : -15.0f, TOP + 15.5f, "DemoCrate", 5.0f);
        float rgb[3] = { 0.85f, 0.55f + 0.05f * (float)(i % 3), 0.2f };
        CStaticMesh* m = ecs_get(w, b, COMP_STATIC_MESH);
        if (m) memcpy(m->base_color, rgb, 12);
        gt_add(w, b, "Crate");
    }
    ed->cam.pos[0] = OX + 100.0f, ed->cam.pos[1] = OY - 650.0f, ed->cam.pos[2] = 380.0f, ed->cam.yaw = 90.0f, ed->cam.pitch = -24.0f;
    for (uint32_t ai = 0; ai < w->archetype_count; ai++) { // Play's view is the player's: its start moved to the scene, facing +Y
        const EcsArchetype* a = &w->archetypes[ai];
        if (!a->count || !(a->mask & COMP_BIT(COMP_PLAYER_START))) continue;
        const Entity* es = ecs_arch_entities(a);
        for (uint32_t i = 0; i < a->count; i++) {
            CTransform* t = tr(w, es[i]);
            if (t) t->location[0] = OX + 60.0f, t->location[1] = OY - 520.0f, t->location[2] = 40.0f, t->rotation[1] = 90.0f;
        }
    }
}

// =====================================================================================================================
// net: the providers' write -> read round trip in this process; net_role 2: the callables do nothing, no event fires
static void net_setup(Editor* ed) {
    floor_plane(ed);
    T.e[0] = piece(ed, -300, 0, TOP, 0, 0, 400, 60, 20, 100, "ServerBelt");
    T.e[1] = piece(ed, -300, 200, TOP, 0, 0, 400, 60, 20, 100, "ClientBelt");
    T.e[2] = machine(ed, 300, 0, 1, 4.0f, "", 0, "ServerMachine");
    T.e[3] = machine(ed, 300, 200, 1, 4.0f, "", 0, "ClientMachine");
    T.e[4] = box(ed, 250, 0, TOP + 15.5f, "NetBox", 5.0f);
    T.e[5] = box(ed, -200, 0, TOP + 15.5f, "NetRider", 5.0f);
    track(T.e[5]);
    ed->cam.pos[0] = OX, ed->cam.pos[1] = OY - 600.0f, ed->cam.pos[2] = 500.0f, ed->cam.yaw = 90.0f, ed->cam.pitch = -30.0f;
}
static bool provider(const char* comp, NetCoopProvider* p) {
    char nm[96];
    snprintf(nm, sizeof nm, "%s.%s", CONV_PLUGIN, comp);
    return net_coop_provider_find(nm, p);
}
static void net_step(Editor* ed, double t) {
    World* w = &ed->world;
    NetCoopProvider pb, pm;
    if (!provider(CONV_BELT, &pb) || !provider(CONV_MACHINE, &pm)) {
        if (!T.b[7]) { CHECK(false, "the co-op providers of the plugin are not registered"); T.b[7] = true; }
        return;
    }
    if (!T.b[0] && t >= 0.6) { // the server: a belt at 75, a machine holding an item
        pf(w, T.e[0], CONV_BELT, "Speed", 75.0f);
        RePluginValue in[2], out[1];
        actor_in(&in[0], T.e[2]), actor_in(&in[1], T.e[4]);
        memset(out, 0, sizeof out);
        call("Conveyor Machine Feed", in, 2, out, 1);
        T.b[0] = true;
    }
    if (!T.b[1] && t >= 2.6) { // write (server) -> read (client's actors): the client's belt and machine equal the server's
        uint8_t b[64];
        uint32_t n = pb.write(T.e[0], b, sizeof b, pb.user);
        pf(w, T.e[1], CONV_BELT, "Speed", 5.0f), pf(w, T.e[1], CONV_BELT, "On", 0.0f);
        if (!T.zero) pb.read(T.e[1], b, n, pb.user);
        T.f[0] = pget(w, T.e[1], CONV_BELT, "Speed"), T.f[1] = pget(w, T.e[1], CONV_BELT, "On");
        uint32_t m = pm.write(T.e[2], b, sizeof b, pm.user);
        if (!T.zero) pm.read(T.e[3], b, m, pm.user);
        float held, prog, held_s, prog_s;
        machine_info(T.e[3], &held, &prog), machine_info(T.e[2], &held_s, &prog_s);
        T.f[2] = held, T.f[3] = prog, T.f[4] = held_s, T.f[5] = prog_s, T.f[6] = (float)n, T.f[7] = (float)m;
        T.b[1] = true;
    }
    if (!T.b[2] && t >= 3.0) { // a client: Set Conveyor does nothing, no event fires
        plugin_test_net_role(2);
        T.u[0] = T.ev_count[0] + T.ev_count[1] + T.ev_count[2] + T.ev_count[3] + T.ev_count[4];
        RePluginValue in[3], o[1];
        actor_in(&in[0], T.e[0]), in[1].v[0] = 0.0f, in[2].v[0] = 10.0f;
        call("Set Conveyor", in, 3, o, 0);
        T.f[8] = pget(w, T.e[0], CONV_BELT, "Speed");
        pf(w, T.e[0], CONV_BELT, "Speed", 400.0f); // (the belt carries the rider off its end meanwhile: the events a server would fire)
        T.b[2] = true;
    }
    if (T.b[2] && t >= 6.0) T.u[1] = T.ev_count[0] + T.ev_count[1] + T.ev_count[2] + T.ev_count[3] + T.ev_count[4];
}
static void net_check(Editor* ed) {
    (void)ed;
    printf("[RealEngine] conveyor_test net: blobs %.0f and %.0f bytes; the client's belt Speed %.0f On %.0f (server 75, 1); its machine held %.0f progress %.2f (server %.0f, %.2f); as a client: Set Conveyor left Speed %.0f; "
           "events fired as a client: %u\n",
           T.f[6], T.f[7], T.f[0], T.f[1], T.f[2], T.f[3], T.f[4], T.f[5], T.f[8], T.u[1] - T.u[0]);
    CHECK(T.f[6] == 8.0f && T.f[7] == 8.0f, "the providers' blobs are %.0f and %.0f bytes (8 wanted)", T.f[6], T.f[7]);
    CHECK(T.f[0] == 75.0f && T.f[1] == 1.0f, "the client's belt is Speed %.0f On %.0f (75, 1 wanted)", T.f[0], T.f[1]);
    CHECK(T.f[2] == T.f[4] && fabsf(T.f[3] - T.f[5]) < 0.01f && T.f[4] == 1.0f, "the client's machine (held %.0f, progress %.2f) differs from the server's (%.0f, %.2f)", T.f[2], T.f[3], T.f[4], T.f[5]);
    CHECK(T.f[8] == 75.0f, "Set Conveyor acted on a client (Speed %.0f)", T.f[8]);
    CHECK(T.u[1] == T.u[0], "%u events fired as a client", T.u[1] - T.u[0]);
}

// =====================================================================================================================
static void step(Editor* ed, double dt) {
    World* w = &ed->world;
    double t = ed->play_time;
    if (T.done) return;
    plugins_set_event_hook(ev_hook); // (the Blueprint VM takes the hook when Play starts)
    track_step(w, dt);
    switch (T.mode) {
    case M_CARRY: carry_step(ed, t); break;
    case M_FALL: fall_step(ed, t); break;
    case M_FILTER: filter_step(ed, t); break;
    case M_MACHINE: machine_step(ed, t); break;
    case M_SPLINE: spline_step(ed, t); break;
    case M_SAVE: save_step(ed, t); break;
    case M_COST: cost_step(ed, t, dt); break;
    case M_NET: net_step(ed, t); break;
    default: break;
    }
    // events get their times where the mode wants them (machine): stamped by the mode's step
}

bool conveyor_test_setup(Editor* ed, const char* mode) {
    memset(&T, 0, sizeof T);
    char m[32];
    snprintf(m, sizeof m, "%s", mode ? mode : "");
    char* z = strstr(m, "-zero");
    if (z) *z = 0, T.zero = true;
    for (int i = 1; i <= M_DEMO; i++)
        if (!strcmp(m, k_mode[i])) T.mode = i;
    if (!T.mode) {
        printf("[RealEngine] FAIL: conveyor_test: no such mode %s (carry, fall, filter, machine, spline, save, cost, net; -zero for the resource off)\n", mode);
        return false;
    }
    plugins_set_event_hook(ev_hook);
    switch (T.mode) {
    case M_CARRY: carry_setup(ed); break;
    case M_FALL: fall_setup(ed); break;
    case M_FILTER: filter_setup(ed); break;
    case M_MACHINE: machine_setup(ed); break;
    case M_SPLINE: spline_setup(ed); break;
    case M_SAVE: save_setup(ed); break;
    case M_COST: cost_setup(ed); break;
    case M_NET: net_setup(ed); break;
    case M_DEMO: demo_setup(ed); break;
    default: break;
    }
    if (T.fail) return false;
    ed->test_step = step;
    editor_play(ed, 0.0);
    return true;
}

bool conveyor_test_check(Editor* ed) {
    if (T.printed) return !T.fail;
    T.printed = true;
    if (!T.done) {
        T.done = true;
        switch (T.mode) {
        case M_CARRY: carry_check(ed); break;
        case M_FALL: fall_check(ed); break;
        case M_FILTER: filter_check(ed); break;
        case M_MACHINE: machine_check(ed); break;
        case M_SPLINE: spline_check(ed); break;
        case M_SAVE: save_check(ed); break;
        case M_COST: cost_check(ed); break;
        case M_NET: net_check(ed); break;
        default: break;
        }
    }
    const PhysicsStats* st = physics_stats();
    printf("[RealEngine] conveyor_test %s: largest move / limit %.2f (1 allowed), dropped %.0f, riders dropped %u\n", k_mode[T.mode], T.worst, stat(3), st->riders_dropped);
    CHECK(T.worst <= 1.0f, "a body was teleported (a move %.2f x its limit: tracked %d moved %.1f cm at %.0f cm/s, dt %.4f)", T.worst, T.worst_i, T.worst_d, T.worst_v, T.worst_dt);
    CHECK(stat(3) == 0.0f && st->riders_dropped == 0u, "something was dropped past a cap (%.0f, %u riders)", stat(3), st->riders_dropped);
    plugin_test_net_role(-1);
    printf("[RealEngine] conveyor_test %s: %s\n", k_mode[T.mode], T.fail ? "FAIL" : "OK");
    editor_stop(ed, 0.0);
    return !T.fail;
}
