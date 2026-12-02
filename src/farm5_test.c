// (2026-11-26, lote 5 fazenda, builder-basic) --farm5-test <mode> (notas-dev/plugins-genero.md): the farm plugins S20, S25,
// S26, S30 on the tractor of FarmThreePoint, on a flat landscape with its Ground Field:
//   lights (S20): the headlight on, riding with the tractor as it drives; the beacon flashing and spinning; the left turn
//     signal blinking; the brake light when it brakes;
//   spraying (S25): weeds spread through a growing field; the sprayer driven through clears its swath, its tank spent,
//     the square meters counted; a refill;
//   gps (S26): the AB line set driving straight; pushed off it, auto steer brings the tractor back within a few cm;
//     Shift Line: onto the next line, 600 cm over;
//   winch (S30): a winch pulls a dead tractor in to its stop distance; a tow rope drags it once taut.
// Each prints the plugins' tick CPU ms a frame.
#include "farm5_test.h"

#include <math.h>
#include <stdio.h>
#include <string.h>

#include "components.h"
#include "content.h"
#include "ecs.h"
#include "editor.h"
#include "ground_field.h"
#include "landscape.h"
#include "platform.h"
#include "plugin_api.h"
#include "plugins.h"
#include "vehicle.h"

#define LAND "Farm5TestLand"
enum { F_LIGHTS = 1, F_SPRAY, F_GPS, F_WINCH };
static const char* const k_mode[] = { "", "lights", "spraying", "gps", "winch" };

static struct {
    int mode, phase, frame;
    bool fail, done, ok[24];
    double t0, ms;
    uint32_t frames;
    Entity v[3], l[6], a[4];
    float f[24];
    uint32_t u[16];
} T;

#define CHECK(c, ...) do { if (!(c)) { printf("[RealEngine] FAIL: farm5_test %s: ", k_mode[T.mode]); printf(__VA_ARGS__); printf("\n"); T.fail = true; } } while (0)

static Entity actor(World* w, uint64_t extra, const char* name, float x, float y, float z) {
    Entity e = ecs_create(w, COMP_BIT(COMP_NAME) | COMP_BIT(COMP_TRANSFORM) | extra);
    if (!e) return e;
    snprintf(((CName*)ecs_get(w, e, COMP_NAME))->text, RE_NAME_MAX, "%s", name);
    CTransform* t = ecs_get(w, e, COMP_TRANSFORM);
    t->location[0] = x, t->location[1] = y, t->location[2] = z, t->flags = MOBILITY_MOVABLE;
    t->scale[0] = t->scale[1] = t->scale[2] = 1.0f;
    return e;
}
static Entity light(World* w, const char* name, int type, float cd) {
    Entity e = actor(w, COMP_BIT(COMP_LIGHT), name, 0, 0, 200);
    CLight* l = ecs_get(w, e, COMP_LIGHT);
    l->type = type, l->intensity = cd, l->attenuation_radius = 2000.0f, l->inner_cone = 20.0f, l->outer_cone = 35.0f, l->source_radius = 5.0f;
    l->color[0] = l->color[1] = l->color[2] = 1.0f;
    return e;
}
static const float* loc(World* w, Entity e) {
    static const float z[3];
    const CTransform* t = ecs_alive(w, e) ? ecs_get(w, e, COMP_TRANSFORM) : NULL;
    return t ? t->location : z;
}
static float dist2d(const float a[3], const float b[3]) { return sqrtf((a[0] - b[0]) * (a[0] - b[0]) + (a[1] - b[1]) * (a[1] - b[1])); }
static float light_in(World* w, Entity e) {
    const CLight* l = ecs_get(w, e, COMP_LIGHT);
    return l ? l->intensity : -1.0f;
}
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
static void pset_a(World* w, Entity e, const char* comp, const char* field, Entity a) {
    RePluginValue v;
    memset(&v, 0, sizeof v);
    re_value_set_actor(&v, a);
    plugin_comp_set(w, e, comp, field, &v);
}
static void pset_v(World* w, Entity e, const char* comp, const char* field, float x, float y, float z) {
    RePluginValue v;
    memset(&v, 0, sizeof v);
    v.v[0] = x, v.v[1] = y, v.v[2] = z;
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
static void drive(World* w, Entity v, float steer, float throttle) { vehicle_override(w, v, true, steer, throttle); }
static void let_go(World* w, Entity v) { vehicle_override(w, v, false, 0.0f, 0.0f); }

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
    ed->cam.pos[0] = -2500.0f, ed->cam.pos[1] = -1500.0f, ed->cam.pos[2] = 900.0f, ed->cam.yaw = 30.0f, ed->cam.pitch = -18.0f;
    return ground_field_stats()->fields == 1;
}

// --- lights (S20) ---
static bool lights_setup(World* w) {
    T.v[0] = tractor(w, -3000, 0, 0, "Tractor");
    T.l[0] = light(w, "Headlight", LIGHT_SPOT, 3000.0f), T.l[1] = light(w, "Beacon", LIGHT_SPOT, 800.0f);
    T.l[2] = light(w, "Turn Left", LIGHT_POINT, 300.0f), T.l[3] = light(w, "Brake", LIGHT_POINT, 300.0f);
    bool ok = pcomp(w, T.v[0], "Vehicle Lights");
    static const float off[4][3] = { { 250, 0, 120 }, { 0, 0, 330 }, { 250, -90, 110 }, { -200, 0, 120 } };
    static const int role[4] = { 0, 2, 3, 5 };
    for (int i = 0; i < 4; i++) {
        ok &= pcomp(w, T.l[i], "Vehicle Light");
        pset_a(w, T.l[i], "Vehicle Light", "Vehicle", T.v[0]), pset(w, T.l[i], "Vehicle Light", "Role", (float)role[i]);
        pset_v(w, T.l[i], "Vehicle Light", "Offset", off[i][0], off[i][1], off[i][2]);
    }
    return ok;
}
static void lights_step(World* w, double el) {
    RePluginValue in[4];
    switch (T.phase) {
    case 0:
        if (el < 0.8) break;
        in[0] = va(T.v[0]), in[1] = vf(1.0f), in[2] = vf(0.0f), in[3] = vf(1.0f);
        call("Set Vehicle Lights", in, 4, NULL, 0);
        in[1] = vf(-1.0f), in[2] = vf(0.0f), call("Set Turn Signal", in, 3, NULL, 0);
        T.phase = 1, T.f[9] = (float)el, T.f[0] = 1e9f, T.f[1] = -1.0f, T.f[2] = 1e9f, T.f[3] = -1e9f;
        break;
    case 1: { // driving: the lights ride along; the beacon and the signal measured
        drive(w, T.v[0], 0.0f, 0.6f);
        float bi = light_in(w, T.l[1]), by = ((CTransform*)ecs_get(w, T.l[1], COMP_TRANSFORM))->rotation[1];
        T.f[0] = fminf(T.f[0], bi), T.f[1] = fmaxf(T.f[1], bi), T.f[2] = fminf(T.f[2], by), T.f[3] = fmaxf(T.f[3], by);
        bool on = light_in(w, T.l[2]) > 0.0f;
        if (T.frame > 5 && on != T.ok[10]) T.u[0]++;
        T.ok[10] = on;
        if (el - T.f[9] > 2.5) {
            const float *vp = loc(w, T.v[0]), *hp = loc(w, T.l[0]);
            T.f[4] = dist2d(vp, hp), T.f[5] = vp[0] + 3000.0f, T.f[6] = light_in(w, T.l[0]);
            T.f[7] = light_in(w, T.l[3]); // (no brake while driving)
            T.phase = 2, T.f[9] = (float)el;
        }
        break;
    }
    case 2: // the brake
        drive(w, T.v[0], 0.0f, -1.0f);
        if (light_in(w, T.l[3]) > 0.0f) T.ok[0] = true;
        if (el - T.f[9] > 1.5) let_go(w, T.v[0]), T.done = true;
        break;
    default: break;
    }
}
static void lights_check(void) {
    printf("[RealEngine] farm5_test lights: drove %.0f cm, the headlight %.0f cd riding %.0f cm from the middle (250 ahead); beacon %.0f..%.0f cd, yaw %.0f..%.0f; turn signal %u toggles in 2.5 s; brake %.0f driving, lit braking %d\n",
           T.f[5], T.f[6], T.f[4], T.f[0], T.f[1], T.f[2], T.f[3], T.u[0], T.f[7], T.ok[0]);
    CHECK(T.f[5] > 200.0f, "the tractor did not drive (%.0f cm)", T.f[5]);
    CHECK(T.f[6] > 2900.0f && fabsf(T.f[4] - 250.0f) < 40.0f, "the headlight: %.0f cd, %.0f cm from the tractor's middle (250)", T.f[6], T.f[4]);
    CHECK(T.f[1] > T.f[0] * 1.5f && T.f[3] - T.f[2] > 180.0f, "the beacon did not flash and spin (%.0f..%.0f cd, yaw %.0f..%.0f)", T.f[0], T.f[1], T.f[2], T.f[3]);
    CHECK(T.u[0] >= 5 && T.u[0] <= 10, "the turn signal toggled %u times in 2.5 s (1.5 Hz: 7)", T.u[0]);
    CHECK(T.f[7] == 0.0f && T.ok[0], "the brake light: %.0f driving (0), lit braking %d", T.f[7], T.ok[0]);
}

// --- spraying (S25) ---
static uint32_t weedy_in_swath(void) {
    float mn[2] = { -1000.0f, -500.0f }, mx[2] = { 3000.0f, 500.0f };
    return ground_field_count_stages(mn, mx, GF_STAGE_WEEDY, GF_STAGE_WEEDY, NULL);
}
static bool spray_setup(World* w) {
    GroundBrush b = { GF_OP_SET_STAGE, { 1000.0f, 0.0f }, { 1.0f, 0.0f }, 3000.0f, 5000.0f, 1.0f, (float)GF_STAGE_GROWING };
    T.u[0] = ground_field_brush(&b);
    T.a[0] = actor(w, 0, "Weed Field", 1000, 0, 0);
    T.v[0] = tractor(w, -2000, 0, 0, "Sprayer");
    bool ok = pcomp(w, T.a[0], "Weed Field") && pcomp(w, T.v[0], "Sprayer");
    pset(w, T.a[0], "Weed Field", "Radius", 1200.0f), pset(w, T.a[0], "Weed Field", "Spread Seconds", 0.25f), pset(w, T.a[0], "Weed Field", "Patch", 500.0f);
    pset(w, T.v[0], "Sprayer", "Boom Width", 1400.0f), pset(w, T.v[0], "Sprayer", "Rate", 2000.0f);
    return ok && T.u[0] > 0;
}
static void spray_step(World* w, double el) {
    RePluginValue in[3], out[4];
    switch (T.phase) {
    case 0: // the weeds spread for 3 s
        if (el < 3.0) break;
        pset(w, T.a[0], "Weed Field", "Spread Seconds", 0.0f);
        in[0] = va(T.a[0]), call("Get Weed Coverage", in, 1, out, 2), T.f[0] = out[0].v[0];
        T.u[1] = weedy_in_swath();
        in[0] = va(T.v[0]), in[1] = vf(1.0f), in[2] = vf(0.0f), call("Set Sprayer", in, 3, NULL, 0);
        T.phase = 1, T.f[9] = (float)el;
        break;
    case 1: // through the field
        drive(w, T.v[0], 0.0f, 0.7f);
        if (loc(w, T.v[0])[0] > 3200.0f || el - T.f[9] > 14.0) {
            let_go(w, T.v[0]);
            T.u[2] = weedy_in_swath(), T.f[1] = loc(w, T.v[0])[0];
            in[0] = va(T.v[0]), call("Get Sprayer State", in, 1, out, 4), T.f[2] = out[1].v[0], T.f[3] = out[2].v[0];
            in[1] = vf(5000.0f), call("Refill Sprayer", in, 2, out, 1), T.f[4] = out[0].v[0];
            T.done = true;
        }
        break;
    default: break;
    }
}
static void spray_check(void) {
    printf("[RealEngine] farm5_test spraying: %u cells growing, weeds %.0f%% after 3 s, %u in the swath; sprayed to x %.0f: %u left there, tank %.0f l, %.0f m2; refilled %.0f l\n",
           T.u[0], T.f[0] * 100.0f, T.u[1], T.f[1], T.u[2], T.f[2], T.f[3], T.f[4]);
    CHECK(T.f[0] > 0.02f && T.u[1] > 20, "the weeds did not spread (%.3f, %u cells in the swath)", T.f[0], T.u[1]);
    CHECK(T.f[1] > 2500.0f && T.u[2] * 5 < T.u[1], "the sprayer did not clear its swath (to x %.0f: %u -> %u)", T.f[1], T.u[1], T.u[2]);
    CHECK(T.f[2] < 2999.0f && T.f[3] > 400.0f && T.f[4] > 0.5f, "the tank %.0f l (spent), %.0f m2 sprayed, refill %.0f l", T.f[2], T.f[3], T.f[4]);
}

// --- gps (S26) ---
static bool gps_setup(World* w) {
    T.v[0] = tractor(w, -4000, 0, 0, "Tractor");
    bool ok = pcomp(w, T.v[0], "GPS Steering");
    pset(w, T.v[0], "GPS Steering", "Line Spacing", 600.0f), pset(w, T.v[0], "GPS Steering", "Cruise Throttle", 0.45f);
    return ok;
}
static void gps_state(float out4[4]) {
    RePluginValue in[1] = { va(T.v[0]) }, out[4];
    call("Get GPS State", in, 1, out, 4);
    for (int k = 0; k < 4; k++) out4[k] = out[k].v[0];
}
static void gps_step(World* w, double el) {
    RePluginValue in[2], out[1];
    float g[4];
    switch (T.phase) {
    case 0:
        if (el < 0.8) break;
        in[0] = va(T.v[0]), call("Set A Point", in, 1, NULL, 0);
        T.phase = 1, T.f[9] = (float)el;
        break;
    case 1: // straight ahead 2 s, B
        drive(w, T.v[0], 0.0f, 0.5f);
        if (el - T.f[9] > 2.5) in[0] = va(T.v[0]), call("Set B Point", in, 1, out, 1), T.ok[0] = out[0].v[0] != 0.0f, T.phase = 2, T.f[9] = (float)el;
        break;
    case 2: // pushed off the line
        drive(w, T.v[0], 0.8f, 0.5f);
        if (el - T.f[9] > 1.2) {
            gps_state(g), T.f[0] = g[1];
            let_go(w, T.v[0]);
            in[0] = va(T.v[0]), in[1] = vf(1.0f), call("Set Auto Steer", in, 2, NULL, 0);
            T.phase = 3, T.f[9] = (float)el;
        }
        break;
    case 3: // back on it
        gps_state(g);
        if (el - T.f[9] > 9.0) {
            T.f[1] = g[1], T.f[2] = g[2], T.u[0] = (uint32_t)(int)g[0];
            in[0] = va(T.v[0]), in[1] = vf(1.0f), call("Shift Line", in, 2, NULL, 0);
            T.f[5] = loc(w, T.v[0])[1];
            T.phase = 4, T.f[9] = (float)el;
        }
        break;
    case 4: // the next line over
        gps_state(g);
        if (el - T.f[9] > 9.0) {
            T.f[3] = g[1], T.f[4] = (float)(int)g[0], T.f[6] = loc(w, T.v[0])[1];
            in[0] = va(T.v[0]), in[1] = vf(0.0f), call("Set Auto Steer", in, 2, NULL, 0);
            let_go(w, T.v[0]);
            T.done = true;
        }
        break;
    default: break;
    }
}
static void gps_check(void) {
    printf("[RealEngine] farm5_test gps: B set %d; pushed %.0f cm off, auto steer back to %.1f cm (heading %.1f deg) on line %u; shifted: line %.0f, %.1f cm off, moved %.0f cm across\n",
           T.ok[0], T.f[0], T.f[1], T.f[2], T.u[0], T.f[4], T.f[3], fabsf(T.f[6] - T.f[5]));
    CHECK(T.ok[0], "Set B Point refused");
    CHECK(fabsf(T.f[0]) > 60.0f && fabsf(T.f[1]) < 30.0f && fabsf(T.f[2]) < 8.0f, "auto steer: pushed %.0f cm off, back to %.1f cm (30), heading %.1f deg", T.f[0], T.f[1], T.f[2]);
    CHECK(fabsf(T.f[3]) < 60.0f && fabsf(fabsf(T.f[6] - T.f[5]) - 600.0f) < 120.0f, "Shift Line: %.1f cm off the next line, moved %.0f cm across (600)", T.f[3], fabsf(T.f[6] - T.f[5]));
}

// --- winch (S30) ---
static bool winch_setup(World* w) {
    T.v[0] = tractor(w, 0, 0, 0, "Rescuer");
    T.v[1] = tractor(w, -2000, 0, 0, "Stuck");
    bool ok = pcomp(w, T.v[0], "Winch") && pcomp(w, T.v[0], "Tow Rope");
    pset(w, T.v[0], "Winch", "Winch Speed", 300.0f), pset(w, T.v[0], "Winch", "Stop Distance", 600.0f), pset(w, T.v[0], "Tow Rope", "Length", 600.0f); // (stopped before the two bodies touch: their hitches ~400 cm apart then)
    return ok;
}
static void winch_step(World* w, double el) {
    RePluginValue in[2], out[4];
    switch (T.phase) {
    case 0:
        if (el < 1.0) break;
        drive(w, T.v[0], 0.0f, -1.0f); // (the rescuer brakes: it holds)
        T.f[0] = loc(w, T.v[1])[0];
        in[0] = va(T.v[0]), in[1] = va(T.v[1]), call("Attach Winch", in, 2, out, 1), T.ok[0] = out[0].v[0] != 0.0f;
        in[1] = vf(1.0f), call("Set Winch Pulling", in, 2, NULL, 0);
        T.phase = 1, T.f[9] = (float)el;
        break;
    case 1: // wound in to its stop
        drive(w, T.v[0], 0.0f, -1.0f);
        in[0] = va(T.v[0]), call("Get Winch State", in, 1, out, 4);
        T.f[1] = fmaxf(T.f[1], out[3].v[0]);
        if (out[1].v[0] == 0.0f || el - T.f[9] > 12.0) {
            T.f[2] = (float)el - T.f[9], T.f[3] = dist2d(loc(w, T.v[0]), loc(w, T.v[1])), T.f[4] = loc(w, T.v[1])[0] - T.f[0];
            T.ok[1] = out[1].v[0] == 0.0f;
            in[0] = va(T.v[0]), call("Release Winch", in, 1, NULL, 0);
            in[1] = va(T.v[1]), call("Attach Tow Rope", in, 2, out, 1), T.ok[2] = out[0].v[0] != 0.0f;
            T.f[5] = loc(w, T.v[1])[0];
            T.phase = 2, T.f[9] = (float)el;
        }
        break;
    case 2: // the rescuer drives away: the rope goes taut and drags the other
        drive(w, T.v[0], 0.0f, 0.8f);
        if (el - T.f[9] > 5.0) {
            T.f[6] = loc(w, T.v[1])[0] - T.f[5], T.ok[3] = pget(w, T.v[0], "Tow Rope", "Taut") == 1.0f;
            T.f[7] = dist2d(loc(w, T.v[0]), loc(w, T.v[1]));
            let_go(w, T.v[0]);
            T.done = true;
        }
        break;
    default: break;
    }
}
static void winch_check(void) {
    printf("[RealEngine] farm5_test winch: attached %d, pulled %.0f cm in %.2f s (force up to %.0f N), done %d at %.0f cm; the rope tied %d, taut %d, dragged it %.0f cm (%.0f cm apart)\n",
           T.ok[0], T.f[4], T.f[2], T.f[1], T.ok[1], T.f[3], T.ok[2], T.ok[3], T.f[6], T.f[7]);
    CHECK(T.ok[0] && T.f[4] > 800.0f && T.f[1] > 1000.0f, "the winch: attached %d, pulled %.0f cm, force %.0f N", T.ok[0], T.f[4], T.f[1]);
    CHECK(T.ok[1], "the winch never reached its stop distance (%.0f cm apart after %.1f s)", T.f[3], T.f[2]);
    CHECK(T.ok[2] && T.ok[3] && T.f[6] > 300.0f, "the tow rope: tied %d, taut %d, dragged %.0f cm", T.ok[2], T.ok[3], T.f[6]);
}

static void step(Editor* ed, double dt) {
    (void)dt;
    World* w = &ed->world;
    T.frame++;
    double now = re_time_seconds();
    if (T.frame == 1) T.t0 = now;
    if (T.frame == 3) plugins_tick_stats(NULL, NULL, true);
    double el = now - T.t0;
    if (T.done || T.frame < 3) return;
    switch (T.mode) {
    case F_LIGHTS: lights_step(w, el); break;
    case F_SPRAY: spray_step(w, el); break;
    case F_GPS: gps_step(w, el); break;
    case F_WINCH: winch_step(w, el); break;
    default: break;
    }
    if (T.done) plugins_tick_stats(&T.ms, &T.frames, false);
}

bool farm5_test_setup(Editor* ed, const char* mode) {
    memset(&T, 0, sizeof T);
    for (int i = 1; i <= F_WINCH; i++)
        if (!strcmp(mode, k_mode[i])) T.mode = i;
    if (!T.mode) {
        printf("[RealEngine] FAIL: farm5_test: no such mode %s\n", mode);
        return false;
    }
    if (!world_make(ed)) {
        printf("[RealEngine] FAIL: farm5_test: the landscape's Ground Field was not made\n");
        return false;
    }
    World* w = &ed->world;
    bool ok = T.mode == F_LIGHTS ? lights_setup(w) : T.mode == F_SPRAY ? spray_setup(w) : T.mode == F_GPS ? gps_setup(w) : winch_setup(w);
    if (!ok || T.fail) return false;
    ed->test_step = step;
    editor_play(ed, 0.0);
    return true;
}

bool farm5_test_check(Editor* ed) {
    (void)ed;
    CHECK(T.done, "the test's time was not reached");
    if (!T.fail) switch (T.mode) {
        case F_LIGHTS: lights_check(); break;
        case F_SPRAY: spray_check(); break;
        case F_GPS: gps_check(); break;
        case F_WINCH: winch_check(); break;
        default: break;
        }
    double per = T.frames ? T.ms / T.frames : 0.0;
    printf("[RealEngine] farm5_test %s: the plugins' ticks %.4f ms a frame (%u frames)\n", k_mode[T.mode], per, T.frames);
    CHECK(per < 0.1, "the plugins' ticks cost %.4f ms a frame (budget 0.1)", per);
    printf("[RealEngine] farm5_test %s: %s\n", k_mode[T.mode], T.fail ? "failed" : "OK");
    return !T.fail;
}
