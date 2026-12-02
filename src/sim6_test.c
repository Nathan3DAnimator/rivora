// (2026-11-26, lote 6 simulação, builder-basic) --sim6-test <mode> (notas-dev/plugins-genero.md): the plugins S21, S22,
// S23, S24, S28 on a flat landscape (its Ground Field), FarmThreePoint's tractor as the vehicle, the traffic's roads:
//   logistics (S21): an offer between two companies on a road, the job taken at the source, the GPS's next point and km,
//     driven there and stopped: delivered, paid;
//   tacho (S22): game hours driven past the limit: a violation, fines, fatigue up to nodding off; a rest stopped clears the
//     count since rest; Sleep clears the day and the fatigue;
//   traffic (S23): a T junction with signals: speeding on a 10 km/h road, waiting for red and crossing it, a speed camera;
//     the record and the fines paid;
//   forestry (S24): a tree chopped falls away (lying at its base), cut into two logs; the grapple takes them to a pile;
//   soil (S28): a ripe field, nitrogen on its west half, the harvest: the yield map (more in the west), lime raising pH.
// Each prints the plugins' tick CPU ms a frame.
#include "sim6_test.h"

#include <math.h>
#include <stdio.h>
#include <string.h>

#include "calendar.h"
#include "components.h"
#include "content.h"
#include "ecs.h"
#include "editor.h"
#include "ground_field.h"
#include "landscape.h"
#include "platform.h"
#include "plugin_api.h"
#include "plugins.h"
#include "spline.h"
#include "traffic.h"
#include "vehicle.h"

#define LAND "Sim6TestLand"
enum { M_LOG = 1, M_TACHO, M_TRAFFIC, M_FOREST, M_SOIL };
static const char* const k_mode[] = { "", "logistics", "tacho", "traffic", "forestry", "soil" };

static struct {
    int mode, phase, frame;
    bool fail, done, ok[24];
    double t0, ms;
    uint32_t frames;
    Entity v, a[8];
    float f[24];
    uint32_t u[16];
} T;

#define CHECK(c, ...) do { if (!(c)) { printf("[RealEngine] FAIL: sim6_test %s: ", k_mode[T.mode]); printf(__VA_ARGS__); printf("\n"); T.fail = true; } } while (0)

static Entity actor(World* w, uint64_t extra, const char* name, float x, float y, float z) {
    Entity e = ecs_create(w, COMP_BIT(COMP_NAME) | COMP_BIT(COMP_TRANSFORM) | extra);
    if (!e) return e;
    snprintf(((CName*)ecs_get(w, e, COMP_NAME))->text, RE_NAME_MAX, "%s", name);
    CTransform* t = ecs_get(w, e, COMP_TRANSFORM);
    t->location[0] = x, t->location[1] = y, t->location[2] = z, t->flags = MOBILITY_MOVABLE;
    t->scale[0] = t->scale[1] = t->scale[2] = 1.0f;
    return e;
}
static const float* loc(World* w, Entity e) {
    static const float z[3];
    const CTransform* t = ecs_alive(w, e) ? ecs_get(w, e, COMP_TRANSFORM) : NULL;
    return t ? t->location : z;
}
static float d2(const float a[3], const float b[3]) { return sqrtf((a[0] - b[0]) * (a[0] - b[0]) + (a[1] - b[1]) * (a[1] - b[1])); }
static bool pcomp(World* w, Entity e, const char* comp) {
    int ci = plugin_comp_find(comp);
    CHECK(ci >= 0, "the plugin is not enabled (no %s component)", comp);
    return e && ci >= 0 && plugin_comp_add(w, e, ci) != 0;
}
static void pset(World* w, Entity e, const char* comp, const char* field, float x) {
    RePluginValue v;
    memset(&v, 0, sizeof v);
    v.v[0] = x;
    plugin_comp_set(w, e, comp, field, &v);
}
static float pget(World* w, Entity e, const char* comp, const char* field) {
    RePluginValue v;
    memset(&v, 0, sizeof v);
    return plugin_comp_get(w, e, comp, field, &v) ? v.v[0] : -1.0f;
}
static RePluginValue va(Entity e) {
    RePluginValue v;
    memset(&v, 0, sizeof v);
    re_value_set_actor(&v, e);
    return v;
}
static RePluginValue vf(float x) {
    RePluginValue v;
    memset(&v, 0, sizeof v);
    v.v[0] = x;
    return v;
}
static RePluginValue vv(float x, float y, float z) {
    RePluginValue v;
    memset(&v, 0, sizeof v);
    v.v[0] = x, v.v[1] = y, v.v[2] = z;
    return v;
}
static bool call(const char* fn, const RePluginValue* in, uint32_t nin, RePluginValue* out, uint32_t nout) {
    int f = plugin_fn_find(fn);
    CHECK(f >= 0, "the plugin's node %s is missing", fn);
    if (out && nout) memset(out, 0, sizeof(RePluginValue) * nout);
    return f >= 0 && plugin_fn_call_v(f, in, nin, out, nout);
}
static Entity tractor(World* w, float x, float y, float yaw, const char* name) {
    VehicleAsset* a = veh_load("/Content/Plugins/FarmThreePoint/VH_Tractor.rvehicle");
    CHECK(a, "the tractor (FarmThreePoint's VH_Tractor) could not be read");
    return a ? vehicle_spawn(w, a->hash, (float[3]){ x, y, veh_rest_height(a) + 20.0f }, yaw, name) : ENTITY_NONE;
}
static float speed_kmh(World* w, Entity v) {
    VehInfo vi;
    return vehicle_info(w, v, &vi) ? fabsf(vi.speed_kmh) : 0.0f;
}
static Entity road(World* w, const char* name, const float (*pts)[3], uint32_t n, float kmh, float signal) {
    Entity e = actor(w, COMP_BIT(COMP_RAIL), name, 0, 0, 0);
    CRail* r = ecs_get(w, e, COMP_RAIL);
    spline_component_defaults(r, SPLINE_KIND_SPLINE);
    r->npoints = n, memcpy(r->points, pts, sizeof(float) * 3 * n);
    for (uint32_t i = 0; i < n; i++) r->ptype[i] = 2; // (Linear)
    r->road_lanes = 1, r->road_speed = kmh, r->road_density = 0.0001f, r->road_lane_width = 350.0f, r->road_signal = signal;
    return e;
}

static bool world_make(Editor* ed) {
    World* w = &ed->world;
    char p[1200];
    const char* ext[] = { ".rland", ".rlw", ".rgf" };
    for (int k = 0; k < 3; k++) snprintf(p, sizeof p, "%s/Landscapes/%s%s", content_root(), LAND, ext[k]), remove(p);
    for (int i = 0; i < 16; i++) snprintf(p, sizeof p, "%s/Landscapes/%s_%d.rmesh", content_root(), LAND, i), remove(p);
    ecs_shutdown(w);
    ecs_init(w);
    ed->selected = ENTITY_NONE;
    Entity land = actor(w, COMP_BIT(COMP_LANDSCAPE), "Landscape", 0, 0, 0);
    ((CTransform*)ecs_get(w, land, COMP_TRANSFORM))->flags = MOBILITY_STATIC;
    CLandscape* lc = ecs_get(w, land, COMP_LANDSCAPE);
    snprintf(lc->name, sizeof lc->name, LAND);
    lc->size = 30000.0f, lc->res = 128, lc->chunks = 2, lc->height = 0.0f, lc->roughness = 0.0f, lc->seed = 11;
    lc->color[0] = 0.16f, lc->color[1] = 0.20f, lc->color[2] = 0.09f;
    Entity s = actor(w, COMP_BIT(COMP_LIGHT), "Sun", 0, 0, 5000);
    CLight* sl = ecs_get(w, s, COMP_LIGHT);
    sl->type = LIGHT_DIRECTIONAL, sl->intensity = 60000.0f, sl->cast_shadows = 1, sl->color[0] = sl->color[1] = sl->color[2] = 1.0f;
    ((CTransform*)ecs_get(w, s, COMP_TRANSFORM))->rotation[0] = -40.0f;
    Entity k = actor(w, COMP_BIT(COMP_LIGHT), "Sky", 0, 0, 4800);
    CLight* kl = ecs_get(w, k, COMP_LIGHT);
    kl->type = LIGHT_SKY, kl->intensity = 1.0f, kl->color[0] = kl->color[1] = kl->color[2] = 1.0f;
    landscape_update(w, ed->vk);
    ground_field_update(w);
    ed->cam.pos[0] = -3500.0f, ed->cam.pos[1] = -2500.0f, ed->cam.pos[2] = 1500.0f, ed->cam.yaw = 35.0f, ed->cam.pitch = -20.0f;
    return ground_field_stats()->fields == 1;
}

// --- logistics (S21) ---
static bool log_setup(World* w) {
    static const float pts[3][3] = { { -8000, 0, 0 }, { 0, 0, 0 }, { 8000, 0, 0 } };
    road(w, "Road", pts, 3, 50.0f, 0.0f);
    T.a[0] = actor(w, 0, "Farm", -2500, -175, 0), T.a[1] = actor(w, 0, "Mill", 2500, -175, 0);
    T.v = tractor(w, -2500, -175, 0, "Truck");
    return pcomp(w, T.a[0], "Company") && pcomp(w, T.a[1], "Company") && pcomp(w, T.v, "Logistics");
}
static void log_step(World* w, double el) {
    RePluginValue in[3], out[4];
    switch (T.phase) {
    case 0:
        if (el < 1.0) break;
        in[0] = vf(0.0f), call("Get Job Offer", in, 1, out, 4);
        T.ok[0] = re_value_actor(&out[0]) == T.a[0] && re_value_actor(&out[1]) == T.a[1], T.f[0] = out[2].v[0], T.f[1] = out[3].v[0];
        in[0] = va(T.v), in[1] = va(T.a[0]), in[2] = va(T.a[1]), call("Take Job", in, 3, out, 1), T.ok[1] = out[0].v[0] != 0.0f;
        in[0] = va(T.v), call("Get Route Next", in, 1, out, 3), T.f[2] = out[1].v[0], T.u[0] = (uint32_t)(int)out[2].v[0] + 1u;
        T.phase = 1, T.f[9] = (float)el;
        break;
    case 1: // there
        vehicle_override(w, T.v, true, 0.0f, loc(w, T.v)[0] < 1900.0f ? 0.9f : -1.0f);
        in[0] = va(T.v), call("Get Logistics State", in, 1, out, 4);
        if (out[0].v[0] == 0.0f) {
            T.f[3] = out[3].v[0], T.f[4] = (float)el - T.f[9], T.f[5] = pget(w, T.a[1], "Company", "Jobs Done");
            vehicle_override(w, T.v, false, 0.0f, 0.0f);
            T.done = true;
        } else if (el - T.f[9] > 20.0)
            T.phase = 9, T.done = true;
        break;
    default: break;
    }
}
static void log_check(void) {
    printf("[RealEngine] sim6_test logistics: offer farm -> mill %d (%.0f, %.2f km), taken %d, the GPS %.2f km left turn %d; delivered after %.1f s, earned %.0f, jobs done %.0f\n",
           T.ok[0], T.f[0], T.f[1], T.ok[1], T.f[2], (int)T.u[0] - 1, T.f[4], T.f[3], T.f[5]);
    CHECK(T.phase != 9, "never delivered");
    CHECK(T.ok[0] && T.f[0] > 100.0f && T.f[1] > 0.04f, "the offer: %d, pay %.0f, %.2f km", T.ok[0], T.f[0], T.f[1]);
    CHECK(T.ok[1] && T.f[2] > 0.04f && T.u[0] == 1, "Take Job %d, the GPS: %.2f km left, turn %d (straight)", T.ok[1], T.f[2], (int)T.u[0] - 1);
    CHECK(T.f[3] >= T.f[0] - 0.5f && T.f[5] == 1.0f, "delivered: earned %.0f (the offer %.0f), jobs done %.0f", T.f[3], T.f[0], T.f[5]);
}

// --- tacho (S22) ---
static bool tacho_setup(World* w) {
    T.v = tractor(w, -4000, 0, 0, "Truck");
    return pcomp(w, T.v, "Tachograph");
}
static void tacho_step(World* w, double el, float dt) {
    RePluginValue in[2], out[4];
    switch (T.phase) {
    case 0:
        if (el < 1.0) break;
        T.phase = 1, T.f[9] = (float)el;
        break;
    case 1: // 4 s driving at 3 game hours a second: past the 4.5 h limit
        vehicle_override(w, T.v, true, 0.0f, 0.6f);
        if (el - T.f[9] > 0.5) calendar_skip(dt * 3.0f);
        if (el - T.f[9] > 4.5) {
            in[0] = va(T.v), call("Get Tacho State", in, 1, out, 4);
            T.f[0] = out[0].v[0], T.f[1] = out[1].v[0], T.f[2] = out[2].v[0], T.f[3] = out[3].v[0], T.f[4] = pget(w, T.v, "Tachograph", "Microsleeps");
            T.phase = 2, T.f[9] = (float)el;
        }
        break;
    case 2: // stopped 2 s at 1.5 h a second: a rest
        vehicle_override(w, T.v, true, 0.0f, -1.0f);
        if (speed_kmh(w, T.v) < 1.0f) calendar_skip(dt * 1.5f);
        if (el - T.f[9] > 3.0) {
            in[0] = va(T.v), call("Get Tacho State", in, 1, out, 4), T.f[5] = out[0].v[0], T.f[6] = out[2].v[0];
            in[1] = vf(8.0f), call("Sleep", in, 2, NULL, 0);
            call("Get Tacho State", in, 1, out, 4), T.f[7] = out[1].v[0], T.f[8] = out[2].v[0];
            vehicle_override(w, T.v, false, 0.0f, 0.0f);
            T.done = true;
        }
        break;
    default: break;
    }
}
static void tacho_check(void) {
    printf("[RealEngine] sim6_test tacho: driven %.1f h since rest (%.1f today), fatigue %.2f, fines %.0f, %.0f microsleeps; rested: since rest %.1f, fatigue %.2f; slept 8 h: today %.1f, fatigue %.2f\n",
           T.f[0], T.f[1], T.f[2], T.f[3], T.f[4], T.f[5], T.f[6], T.f[7], T.f[8]);
    CHECK(T.f[0] > 8.0f && T.f[3] > 500.0f, "past the limit: %.1f h, fines %.0f", T.f[0], T.f[3]);
    CHECK(T.f[2] > 0.8f && T.f[4] >= 1.0f, "the fatigue %.2f, microsleeps %.0f", T.f[2], T.f[4]);
    CHECK(T.f[5] == 0.0f && T.f[6] < T.f[2], "the rest did not clear the hours since rest (%.1f) or ease the fatigue (%.2f)", T.f[5], T.f[6]);
    CHECK(T.f[7] == 0.0f && T.f[8] < 0.05f, "Sleep 8 h: today %.1f, fatigue %.2f", T.f[7], T.f[8]);
}

// --- traffic (S23) ---
static bool traffic_setup(World* w) {
    static const float a[2][3] = { { -9000, 0, 0 }, { 0, 0, 0 } }, b[2][3] = { { 0, 0, 0 }, { 9000, 0, 0 } }, c[2][3] = { { 0, 0, 0 }, { 0, 9000, 0 } };
    road(w, "Road West", a, 2, 10.0f, 5.0f), road(w, "Road East", b, 2, 10.0f, 5.0f), road(w, "Road North", c, 2, 10.0f, 5.0f);
    T.a[0] = actor(w, 0, "Speed Camera", 3000, -400, 0);
    T.v = tractor(w, -3500, -175, 0, "Car");
    bool ok = pcomp(w, T.v, "Traffic Rules") && pcomp(w, T.a[0], "Speed Camera");
    pset(w, T.v, "Traffic Rules", "Speed Tolerance", 5.0f), pset(w, T.a[0], "Speed Camera", "Limit", 8.0f);
    return ok;
}
static void traffic_step(World* w, double el) {
    RePluginValue in[1], out[4];
    TrafficLaneInfo li;
    const float* p = loc(w, T.v);
    bool have = traffic_lane_info(p, 0.0f, &li);
    switch (T.phase) {
    case 0:
        if (el < 1.0) break;
        T.phase = 1;
        break;
    case 1: // toward the junction, speeding; stopping before its line
        vehicle_override(w, T.v, true, 0.0f, have && li.to_stop_line_cm < 1200.0f ? -1.0f : 0.8f);
        if (have) T.f[0] = fmaxf(T.f[0], li.speed_limit_kmh);
        if (have && li.to_stop_line_cm < 1200.0f && speed_kmh(w, T.v) < 0.5f) T.phase = 2, T.f[9] = (float)el;
        else if (el > 25.0) T.phase = 9, T.done = true;
        break;
    case 2: // waiting for red
        vehicle_override(w, T.v, true, 0.0f, -1.0f);
        if (have && li.signal == 0) T.phase = 3, T.f[9] = (float)el, T.u[0] = 1;
        else if (el - T.f[9] > 15.0) T.phase = 9, T.done = true;
        break;
    case 3: // across on red, on past the camera
        vehicle_override(w, T.v, true, 0.0f, 0.9f);
        if (p[0] > 3800.0f || el - T.f[9] > 15.0) {
            in[0] = va(T.v), call("Get Traffic Record", in, 1, out, 3);
            T.f[1] = out[0].v[0], T.u[1] = (uint32_t)out[1].v[0], T.u[2] = (uint32_t)out[2].v[0];
            T.f[2] = pget(w, T.a[0], "Speed Camera", "Flashes");
            call("Pay Fines", in, 1, out, 1), T.f[3] = out[0].v[0];
            call("Get Traffic Record", in, 1, out, 3), T.f[4] = out[0].v[0];
            vehicle_override(w, T.v, false, 0.0f, 0.0f);
            T.done = true;
        }
        break;
    default: T.done = true; break;
    }
}
static void traffic_check(void) {
    printf("[RealEngine] sim6_test traffic: limit %.0f km/h, waited for red %u; tickets %u (red lights %u, camera flashes %.0f), fines %.0f, paid %.0f, left %.0f\n",
           T.f[0], T.u[0], T.u[1], T.u[2], T.f[2], T.f[1], T.f[3], T.f[4]);
    CHECK(T.phase != 9, "the junction never showed red or the car never stopped (phase)");
    CHECK(fabsf(T.f[0] - 10.0f) < 0.5f, "the road's limit read %.1f (10)", T.f[0]);
    CHECK(T.u[2] == 1 && T.f[2] >= 1.0f && T.u[1] >= 3, "tickets %u (speeding, red, camera: 3+), red %u, flashes %.0f", T.u[1], T.u[2], T.f[2]);
    CHECK(T.f[3] >= 500.0f && T.f[4] == 0.0f, "Pay Fines: %.0f paid, %.0f left", T.f[3], T.f[4]);
}

// --- forestry (S24) ---
static bool forest_setup(World* w) {
    T.a[0] = actor(w, COMP_BIT(COMP_STATIC_MESH), "Pine", 600, 0, 400);
    CTransform* t = ecs_get(w, T.a[0], COMP_TRANSFORM);
    t->scale[0] = t->scale[1] = 0.5f, t->scale[2] = 8.0f;
    CStaticMesh* m = ecs_get(w, T.a[0], COMP_STATIC_MESH);
    m->mesh = SHAPE_CYLINDER, m->uv_scale = 1.0f, m->roughness = 0.8f, m->cast_shadow = 1, m->base_color[0] = 0.3f, m->base_color[1] = 0.2f, m->base_color[2] = 0.1f;
    T.a[1] = actor(w, 0, "Landing", 1300, 450, 0);
    T.a[2] = actor(w, 0, "Logger", -400, 0, 100); // (who chops: the tree falls away from it)
    T.v = tractor(w, 1000, 450, 0, "Forwarder");
    bool ok = pcomp(w, T.a[0], "Tree") && pcomp(w, T.a[1], "Log Pile") && pcomp(w, T.v, "Grapple");
    pset(w, T.a[0], "Tree", "Height", 800.0f);
    return ok;
}
static void forest_step(World* w, double el) {
    RePluginValue in[3], out[3];
    switch (T.phase) {
    case 0:
        if (el < 1.0) break;
        in[0] = va(T.a[0]), in[1] = vf(60.0f), in[2] = va(T.a[2]);
        call("Chop", in, 3, out, 1), T.ok[0] = out[0].v[0] == 0.0f;
        call("Chop", in, 3, out, 1), T.ok[1] = out[0].v[0] != 0.0f;
        T.phase = 1, T.f[9] = (float)el;
        break;
    case 1: // lying
        if (pget(w, T.a[0], "Tree", "Felled") == 2.0f) {
            const float* c = loc(w, T.a[0]);
            T.f[0] = c[0], T.f[1] = c[2], T.f[2] = (float)el - T.f[9];
            in[0] = va(T.a[0]), call("Cut Into Logs", in, 1, out, 1), T.u[0] = (uint32_t)out[0].v[0];
            T.ok[2] = !ecs_alive(w, T.a[0]);
            T.phase = 2, T.f[9] = (float)el;
        } else if (el - T.f[9] > 5.0)
            T.phase = 9, T.done = true;
        break;
    case 2: case 3: // each log: grabbed (held in front of the forwarder: over the landing), released there
        if (el - T.f[9] < 0.4) break;
        in[0] = va(T.v), call("Grab Log", in, 1, out, 1);
        if (re_value_actor(&out[0])) T.u[1]++;
        T.phase += 2, T.f[9] = (float)el;
        break;
    case 4: case 5:
        if (el - T.f[9] < 0.4) break;
        in[0] = va(T.v), call("Release Log", in, 1, out, 1), T.u[2] += out[0].v[0] != 0.0f;
        T.phase = T.phase == 4 ? 3 : 6, T.f[9] = (float)el;
        break;
    case 6:
        in[0] = va(T.v), call("Get Forestry State", NULL, 0, out, 3), T.u[3] = (uint32_t)out[1].v[0], T.u[4] = (uint32_t)out[2].v[0];
        T.f[3] = pget(w, T.a[1], "Log Pile", "Logs");
        T.done = true;
        break;
    default: T.done = true; break;
    }
}
static void forest_check(void) {
    printf("[RealEngine] sim6_test forestry: chopped (standing after the first %d, falling after the second %d), lying at x %.0f z %.0f after %.2f s; cut into %u logs (gone %d); grabbed %u, stacked %u (pile %.0f, state %u), standing %u\n",
           T.ok[0], T.ok[1], T.f[0], T.f[1], T.f[2], T.u[0], T.ok[2], T.u[1], T.u[2], T.f[3], T.u[3], T.u[4]);
    CHECK(T.phase != 9, "the tree never lay down");
    CHECK(T.ok[0] && T.ok[1] && T.f[0] > 900.0f && T.f[1] < 60.0f, "the fall: %d %d, its middle at x %.0f (1000, away), z %.0f", T.ok[0], T.ok[1], T.f[0], T.f[1]);
    CHECK(T.u[0] == 2 && T.ok[2], "cut into %u logs (2), the tree gone %d", T.u[0], T.ok[2]);
    CHECK(T.u[1] == 2 && T.u[2] == 2 && T.f[3] == 2.0f && T.u[3] == 2 && T.u[4] == 0, "the grapple: grabbed %u, stacked %u, pile %.0f, state %u, standing %u", T.u[1], T.u[2], T.f[3], T.u[3], T.u[4]);
}

// --- soil (S28) ---
static bool soil_setup(World* w) {
    GroundBrush b = { GF_OP_SET_STAGE, { 0.0f, 0.0f }, { 1.0f, 0.0f }, 2400.0f, 2400.0f, 1.0f, (float)GF_STAGE_RIPE };
    T.u[0] = ground_field_brush(&b);
    T.a[0] = actor(w, 0, "Field", 0, 0, 0);
    bool ok = pcomp(w, T.a[0], "Precision Field");
    pset(w, T.a[0], "Precision Field", "Size", 2000.0f), pset(w, T.a[0], "Precision Field", "Cell", 200.0f);
    return ok && T.u[0] > 0;
}
static void soil_step(World* w, double el) {
    (void)w;
    RePluginValue in[4], out[4];
    switch (T.phase) {
    case 0:
        if (el < 1.0) break;
        in[0] = va(T.a[0]), in[1] = vv(-500.0f, 0.0f, 0.0f), call("Sample Soil", in, 2, out, 4), T.f[0] = out[0].v[0], T.f[1] = out[1].v[0];
        in[2] = vf(1100.0f), in[3] = vf(150.0f), call("Apply Nitrogen", in, 4, out, 1), T.u[1] = (uint32_t)out[0].v[0]; // (the west half)
        in[1] = vv(-500.0f, 0.0f, 0.0f), call("Sample Soil", in, 2, out, 4), T.f[2] = out[1].v[0];
        in[1] = vv(500.0f, 500.0f, 0.0f), in[2] = vf(150.0f), in[3] = vf(2.0f), call("Apply Lime", in, 4, out, 1);
        call("Sample Soil", in, 2, out, 4), T.f[3] = out[0].v[0];
        T.phase = 1, T.f[9] = (float)el;
        break;
    case 1: { // the harvest, once every cell was seen ripe
        if (el - T.f[9] < 0.5) break;
        GroundBrush b = { GF_OP_STAGE_IF, { 0.0f, 0.0f }, { 1.0f, 0.0f }, 2400.0f, 2400.0f, 1.0f, (float)(GF_STAGE_RIPE + GF_STAGE_HARVESTED * 16) };
        T.u[2] = ground_field_brush(&b);
        T.phase = 2, T.f[9] = (float)el;
        break;
    }
    case 2:
        if (el - T.f[9] < 1.0) break;
        in[0] = va(T.a[0]), call("Get Yield Stats", in, 1, out, 4), T.f[4] = out[0].v[0], T.f[5] = out[1].v[0], T.f[6] = out[2].v[0], T.u[3] = (uint32_t)out[3].v[0];
        in[1] = vv(-700.0f, 0.0f, 0.0f), call("Sample Soil", in, 2, out, 4), T.f[7] = out[2].v[0], T.f[8] = out[1].v[0];
        in[1] = vv(700.0f, 0.0f, 0.0f), call("Sample Soil", in, 2, out, 4), T.f[10] = out[2].v[0];
        T.done = true;
        break;
    default: break;
    }
}
static void soil_check(void) {
    printf("[RealEngine] sim6_test soil: pH %.2f, N %.0f -> %.0f with 150 kg (%u cells), lime pH -> %.2f; harvested %u ground cells: %u map cells, mean %.2f t/ha (%.2f..%.2f), west %.2f vs east %.2f, west N after %.0f\n",
           T.f[0], T.f[1], T.f[2], T.u[1], T.f[3], T.u[2], T.u[3], T.f[4], T.f[6], T.f[5], T.f[7], T.f[10], T.f[8]);
    CHECK(T.f[0] > 4.0f && T.f[0] < 8.0f && T.f[1] > 0.0f && fabsf(T.f[2] - T.f[1] - 150.0f) < 0.5f && T.u[1] > 10, "the samples: pH %.2f, N %.0f -> %.0f (+150), cells %u", T.f[0], T.f[1], T.f[2], T.u[1]);
    CHECK(T.f[3] > T.f[0] + 0.2f || T.f[3] > 6.3f, "lime did not raise the pH (%.2f)", T.f[3]);
    CHECK(T.u[3] >= 90 && T.f[4] > 2.0f && T.f[5] > T.f[6], "the yield map: %u cells, mean %.2f, %.2f..%.2f", T.u[3], T.f[4], T.f[6], T.f[5]);
    CHECK(T.f[7] > T.f[10] && T.f[8] < T.f[2], "the nitrogen's half yielded %.2f vs %.2f; its N taken up %.0f (from %.0f)", T.f[7], T.f[10], T.f[8], T.f[2]);
}

static void step(Editor* ed, double dt) {
    World* w = &ed->world;
    T.frame++;
    double now = re_time_seconds();
    if (T.frame == 1) T.t0 = now;
    if (T.frame == 3) plugins_tick_stats(NULL, NULL, true);
    double el = now - T.t0;
    if (T.done || T.frame < 3) return;
    switch (T.mode) {
    case M_LOG: log_step(w, el); break;
    case M_TACHO: tacho_step(w, el, (float)dt); break;
    case M_TRAFFIC: traffic_step(w, el); break;
    case M_FOREST: forest_step(w, el); break;
    case M_SOIL: soil_step(w, el); break;
    default: break;
    }
    if (T.done) plugins_tick_stats(&T.ms, &T.frames, false);
}

bool sim6_test_setup(Editor* ed, const char* mode) {
    memset(&T, 0, sizeof T);
    for (int i = 1; i <= M_SOIL; i++)
        if (!strcmp(mode, k_mode[i])) T.mode = i;
    if (!T.mode) {
        printf("[RealEngine] FAIL: sim6_test: no such mode %s\n", mode);
        return false;
    }
    if (!world_make(ed)) {
        printf("[RealEngine] FAIL: sim6_test: the landscape's Ground Field was not made\n");
        return false;
    }
    World* w = &ed->world;
    bool ok = T.mode == M_LOG ? log_setup(w) : T.mode == M_TACHO ? tacho_setup(w) : T.mode == M_TRAFFIC ? traffic_setup(w) : T.mode == M_FOREST ? forest_setup(w) : soil_setup(w);
    if (!ok || T.fail) return false;
    ed->test_step = step;
    editor_play(ed, 0.0);
    return true;
}

bool sim6_test_check(Editor* ed) {
    (void)ed;
    CHECK(T.done, "the test's time was not reached");
    if (!T.fail) switch (T.mode) {
        case M_LOG: log_check(); break;
        case M_TACHO: tacho_check(); break;
        case M_TRAFFIC: traffic_check(); break;
        case M_FOREST: forest_check(); break;
        case M_SOIL: soil_check(); break;
        default: break;
        }
    double per = T.frames ? T.ms / T.frames : 0.0;
    printf("[RealEngine] sim6_test %s: the plugins' ticks %.4f ms a frame (%u frames)\n", k_mode[T.mode], per, T.frames);
    CHECK(per < 0.1, "the plugins' ticks cost %.4f ms a frame (budget 0.1)", per);
    printf("[RealEngine] sim6_test %s: %s\n", k_mode[T.mode], T.fail ? "failed" : "OK");
    return !T.fail;
}
