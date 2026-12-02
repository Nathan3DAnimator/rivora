// FarmTrailers (S6, notas-dev/plugins-genero.md; API v2): trailers and coupling as the player and the Graphs use them.
// The engine does the joint (vehicle.h N4: a ball on a trailer's tongue, a fifth wheel on a semi-trailer's kingpin);
// this plugin helps to hitch and to tow:
//  - nodes: Couple Nearest Trailer (the free coupler nearest the tower's hitch, within Reach), Uncouple Trailers, Get
//    Coupling Guide (the nearest free coupler: its distance and offset, for a backing-up guide; the towed one's angle);
//  - events: On Trailer Coupled, On Trailer Uncoupled, On Jackknife (the trailer's angle past the limit, backing up);
//  - a component, Coupling Assist, on a tower: it couples by itself when backed slowly to a free coupler within Reach,
//    and warns of a jackknife.
// Its Content: VH_FarmTrailer (a ball trailer for the tractor's drawbar), VH_TruckTractor and VH_SemiTrailer (a fifth wheel).
#include <math.h>
#include <stdint.h>
#include <stdio.h>
#include <string.h>

#include "plugin_api.h"

static const RePluginApi* g_api;
#define COMP "Coupling Assist"
#define MAXT 64

typedef struct Tower { uint32_t id; double cooldown_until; uint32_t jack; } Tower; // (jack: the trailer warned of)
static Tower g_t[MAXT];
static uint32_t g_nt;

static Tower* tower(uint32_t id) {
    for (uint32_t i = 0; i < g_nt; i++)
        if (g_t[i].id == id) return &g_t[i];
    if (g_nt >= MAXT || !id) return NULL;
    Tower* t = &g_t[g_nt++];
    memset(t, 0, sizeof *t), t->id = id;
    return t;
}
static uint32_t towed_by(uint32_t v) {
    float hs[8];
    uint32_t by = 0;
    if (g_api->vehicle_hitch_state(v, hs)) memcpy(&by, &hs[0], 4);
    return by;
}
// the free coupler nearest the tower's hitch (a vehicle with a Hitch, towed by none, its engine off, not towing the
// tower): its id (0: none within reach cm), the distance and the offset (cm)
static uint32_t nearest_free(uint32_t tw, float reach, float* dist, float off[3]) {
    float hp[3];
    if (!g_api->vehicle_hitch_point(tw, hp)) return 0;
    uint32_t ids[256], best = 0;
    uint32_t n = g_api->vehicles_list(ids, 256);
    float bd = reach;
    for (uint32_t i = 0; i < n && i < 256; i++) {
        uint32_t v = ids[i];
        float cp[3], vs[8];
        if (v == tw || towed_by(v) || towed_by(tw) == v || !g_api->vehicle_hitch_point(v, cp)) continue;
        if (g_api->vehicle_state(v, vs) && vs[1] > 1.0f) continue; // (its engine runs: a tower, not a trailer)
        float d = sqrtf((cp[0] - hp[0]) * (cp[0] - hp[0]) + (cp[1] - hp[1]) * (cp[1] - hp[1]) + (cp[2] - hp[2]) * (cp[2] - hp[2]));
        if (d < bd) {
            bd = d, best = v;
            if (off) off[0] = cp[0] - hp[0], off[1] = cp[1] - hp[1], off[2] = cp[2] - hp[2];
        }
    }
    if (dist) *dist = best ? bd : 0.0f;
    return best;
}
static void fire2(const char* ev, uint32_t tw, uint32_t tr, float angle, bool with_angle) {
    RePluginValue v[3];
    memset(v, 0, sizeof v);
    re_value_set_actor(&v[0], tw), re_value_set_actor(&v[1], tr);
    v[2].v[0] = angle;
    g_api->fire_event(ev, tw, v, with_angle ? 3 : 2);
}
static float reach_of(uint32_t tw, float fallback) {
    RePluginValue r;
    memset(&r, 0, sizeof r);
    return g_api->component_get(tw, COMP, "Reach", &r) && r.v[0] > 0.0f ? r.v[0] : fallback;
}
static uint32_t couple_nearest(uint32_t tw, float reach) {
    uint32_t tr = nearest_free(tw, reach, NULL, NULL);
    if (!tr || !g_api->vehicle_couple(tr, tw, true)) return 0;
    fire2("On Trailer Coupled", tw, tr, 0.0f, false);
    return tr;
}
static uint32_t uncouple_all(uint32_t tw) {
    uint32_t ids[256], k = 0;
    uint32_t n = g_api->vehicles_list(ids, 256);
    for (uint32_t i = 0; i < n && i < 256; i++)
        if (towed_by(ids[i]) == tw) g_api->vehicle_uncouple(ids[i]), fire2("On Trailer Uncoupled", tw, ids[i], 0.0f, false), k++;
    Tower* t = tower(tw);
    if (t) t->cooldown_until = g_api->time_seconds() + 3.0; // (the assist does not hitch it again at once)
    return k;
}
static float angle_between(uint32_t tw, uint32_t tr) {
    float a[8], b[8];
    if (!g_api->vehicle_state(tw, a) || !g_api->vehicle_state(tr, b)) return 0.0f;
    float d = fmodf(a[4] - b[4] + 540.0f, 360.0f) - 180.0f;
    return d;
}

// --- the nodes ---
static void n_couple(const RePluginValue* in, RePluginValue* out, void* u) {
    (void)u;
    uint32_t tw = re_value_actor(&in[0]);
    re_value_set_actor(&out[0], couple_nearest(tw, reach_of(tw, 150.0f)));
}
static void n_uncouple(const RePluginValue* in, RePluginValue* out, void* u) { (void)u, out[0].v[0] = (float)uncouple_all(re_value_actor(&in[0])); }
// Tower -> Nearest (a free coupler), Distance (cm), Offset (cm, from its hitch to it), Trailer Angle (deg, the towed one's)
static void n_guide(const RePluginValue* in, RePluginValue* out, void* u) {
    (void)u;
    uint32_t tw = re_value_actor(&in[0]);
    float d = 0.0f, off[3] = { 0, 0, 0 };
    uint32_t nr = nearest_free(tw, 3000.0f, &d, off);
    re_value_set_actor(&out[0], nr);
    out[1].v[0] = d, out[2].v[0] = off[0], out[2].v[1] = off[1], out[2].v[2] = off[2];
    uint32_t ids[256];
    uint32_t n = g_api->vehicles_list(ids, 256);
    for (uint32_t i = 0; i < n && i < 256; i++)
        if (towed_by(ids[i]) == tw) {
            out[3].v[0] = angle_between(tw, ids[i]);
            break;
        }
}

// --- each frame: the Coupling Assists ---
static void on_tick(float dt, bool playing, void* user) {
    (void)dt, (void)user;
    if (!playing) {
        g_nt = 0;
        return;
    }
    uint32_t ids[MAXT], all[256];
    uint32_t n = g_api->component_actors(COMP, ids, MAXT), na = g_api->vehicles_list(all, 256);
    double now = g_api->time_seconds();
    for (uint32_t i = 0; i < n && i < MAXT; i++) {
        uint32_t tw = ids[i];
        Tower* t = tower(tw);
        float vs[8];
        if (!t || !g_api->vehicle_state(tw, vs)) continue;
        RePluginValue autoc, jk;
        memset(&autoc, 0, sizeof autoc), memset(&jk, 0, sizeof jk);
        g_api->component_get(tw, COMP, "Auto Couple", &autoc);
        g_api->component_get(tw, COMP, "Jackknife Angle", &jk);
        uint32_t towing = 0;
        for (uint32_t k = 0; k < na && k < 256 && !towing; k++)
            if (towed_by(all[k]) == tw) towing = all[k];
        if (!towing && autoc.v[0] != 0.0f && fabsf(vs[0]) < 4.0f && now >= t->cooldown_until) couple_nearest(tw, reach_of(tw, 60.0f));
        if (towing && jk.v[0] > 0.0f) {
            float ang = angle_between(tw, towing);
            if (fabsf(ang) > jk.v[0] && t->jack != towing) t->jack = towing, fire2("On Jackknife", tw, towing, ang, true);
            else if (fabsf(ang) < jk.v[0] - 10.0f) t->jack = 0;
        }
    }
}

RE_PLUGIN_EXPORT int re_plugin_init(const RePluginApi* api) {
    g_api = api;
    if (api->version < 2 || api->size < sizeof(RePluginApi)) return 1; // (an engine without the farm's API)
    const char* me = api->plugin;
    bool ok = api->add_function(me, "Couple Nearest Trailer", "Farm|Trailers", "Hitches to Tower the free trailer (or implement) whose coupler is nearest its hitch, within its Coupling Assist's Reach (150 cm without one). Trailer: the one hitched (none: none near).",
                                "i:actor:Tower,o:actor:Trailer", false, n_couple, NULL);
    ok &= api->add_function(me, "Uncouple Trailers", "Farm|Trailers", "Frees what Tower tows. Count: how many.", "i:actor:Tower,o:int:Count", false, n_uncouple, NULL);
    ok &= api->add_function(me, "Get Coupling Guide", "Farm|Trailers", "For backing up to a trailer: the Nearest free coupler to Tower's hitch, its Distance (cm) and Offset (cm, world), and the Trailer Angle of the one it tows now (deg; past 90 it jackknifes).",
                            "i:actor:Tower,o:actor:Nearest,o:float:Distance,o:vector:Offset,o:float:Trailer Angle", true, n_guide, NULL);
    ok &= api->add_event(me, "On Trailer Coupled", "Farm|Trailers", "Tower hitched Trailer (by a node or its Coupling Assist).", "o:actor:Tower,o:actor:Trailer");
    ok &= api->add_event(me, "On Trailer Uncoupled", "Farm|Trailers", "Tower let Trailer go.", "o:actor:Tower,o:actor:Trailer");
    ok &= api->add_event(me, "On Jackknife", "Farm|Trailers", "Tower's trailer turned past its Coupling Assist's Jackknife Angle (deg): stop backing up, pull forward.", "o:actor:Tower,o:actor:Trailer,o:float:Angle");
    ok &= api->add_component(me, "Coupling Assist", "Farm|Trailers", "On a tower (a tractor, a truck tractor): backed slowly (under 4 km/h) to a free trailer's coupler within Reach (cm) it hitches it by itself (Auto Couple); warns when the trailer passes Jackknife Angle (deg).",
                             "float:Reach=60,bool:Auto Couple=1,float:Jackknife Angle=70");
    ok &= api->add_tick(me, on_tick, NULL);
    return ok ? 0 : 2;
}
RE_PLUGIN_EXPORT void re_plugin_shutdown(void) {}
