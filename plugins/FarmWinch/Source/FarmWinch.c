// FarmWinch (S30, notas-dev/plugins-genero.md; API v2): pulling a stuck tractor out: a winch and a tow rope.
//  - a component, Winch (on a vehicle with a winch): Attach Winch hooks its cable to a Load (a vehicle stuck in the mud,
//    or an anchor: a tree, a post) within Cable Length; pulling, it winds in at Winch Speed and pulls with up to Pull
//    Force N: a vehicle load comes toward it, an anchor pulls the winch's own vehicle toward it (self recovery); it stops
//    at Stop Distance (On Winch Done);
//  - a component, Tow Rope (on the towing vehicle): Attach Tow Rope ties it to Towed; the rope is slack up to Length,
//    then pulls the towed vehicle after it like a spring (Stiffness N/m, Max Force), so a tractor drags another out
//    (On Rope Taut when it first pulls);
//  - nodes: Attach Winch, Set Winch Pulling, Release Winch, Attach Tow Rope, Get Winch State; events On Winch Done,
//    On Rope Taut.
#include <math.h>
#include <stdint.h>
#include <string.h>

#include "plugin_api.h"

static const RePluginApi* g_api;
#define WN "Winch"
#define TR_ "Tow Rope"

static float get_f(uint32_t id, const char* comp, const char* field, float fallback) {
    RePluginValue v;
    memset(&v, 0, sizeof v);
    return g_api->component_get(id, comp, field, &v) ? v.v[0] : fallback;
}
static void set_f(uint32_t id, const char* comp, const char* field, float x) {
    RePluginValue v;
    memset(&v, 0, sizeof v);
    v.v[0] = x;
    g_api->component_set(id, comp, field, &v);
}
static uint32_t get_a(uint32_t id, const char* comp, const char* field) {
    RePluginValue v;
    memset(&v, 0, sizeof v);
    return g_api->component_get(id, comp, field, &v) ? re_value_actor(&v) : 0;
}
static void set_a(uint32_t id, const char* comp, const char* field, uint32_t a) {
    RePluginValue v;
    memset(&v, 0, sizeof v);
    re_value_set_actor(&v, a);
    g_api->component_set(id, comp, field, &v);
}
static bool has(uint32_t id, const char* comp, const char* field) {
    RePluginValue v;
    return id && g_api->component_get(id, comp, field, &v);
}
static float dist(const float a[3], const float b[3]) { return sqrtf((a[0] - b[0]) * (a[0] - b[0]) + (a[1] - b[1]) * (a[1] - b[1]) + (a[2] - b[2]) * (a[2] - b[2])); }
static void ev(const char* name, uint32_t a, uint32_t b) {
    RePluginValue v[2];
    memset(v, 0, sizeof v);
    re_value_set_actor(&v[0], a), re_value_set_actor(&v[1], b);
    g_api->fire_event(name, a, v, 2);
}
// where a cable ties on: a vehicle's hitch point, else its middle
static bool tie(uint32_t a, float out[3]) { return g_api->vehicle_hitch_point(a, out) || g_api->actor_location(a, out); }
static bool is_vehicle(uint32_t a) {
    float st[8];
    return g_api->vehicle_state(a, st);
}

static void n_attach(const RePluginValue* in, RePluginValue* out, void* user) {
    (void)user;
    uint32_t w = re_value_actor(&in[0]), load = re_value_actor(&in[1]);
    float a[3], b[3];
    if (!has(w, WN, "Cable Length") || !load || load == w || !tie(w, a) || !tie(load, b)) return;
    float d = dist(a, b);
    if (d > get_f(w, WN, "Cable Length", 3000.0f)) return;
    set_a(w, WN, "Load", load), set_f(w, WN, "Cable Out", d), set_f(w, WN, "Pulling", 0.0f);
    out[0].v[0] = 1.0f;
}
static void n_pull(const RePluginValue* in, RePluginValue* out, void* user) {
    (void)user, (void)out;
    uint32_t w = re_value_actor(&in[0]);
    if (has(w, WN, "Cable Length") && get_a(w, WN, "Load")) set_f(w, WN, "Pulling", in[1].v[0] != 0.0f ? 1.0f : 0.0f);
}
static void n_release(const RePluginValue* in, RePluginValue* out, void* user) {
    (void)user, (void)out;
    uint32_t w = re_value_actor(&in[0]);
    if (has(w, WN, "Cable Length")) set_a(w, WN, "Load", 0), set_f(w, WN, "Pulling", 0.0f);
    if (has(w, TR_, "Length")) set_a(w, TR_, "Towed", 0);
}
static void n_rope(const RePluginValue* in, RePluginValue* out, void* user) {
    (void)user;
    uint32_t t = re_value_actor(&in[0]), towed = re_value_actor(&in[1]);
    if (!has(t, TR_, "Length") || !towed || towed == t || !is_vehicle(towed)) return;
    set_a(t, TR_, "Towed", towed), set_f(t, TR_, "Taut", 0.0f);
    out[0].v[0] = 1.0f;
}
static void n_state(const RePluginValue* in, RePluginValue* out, void* user) {
    (void)user;
    uint32_t w = re_value_actor(&in[0]);
    re_value_set_actor(&out[0], get_a(w, WN, "Load"));
    out[1].v[0] = get_f(w, WN, "Pulling", 0.0f), out[2].v[0] = get_f(w, WN, "Cable Out", 0.0f), out[3].v[0] = get_f(w, WN, "Force", 0.0f);
}

static void winches(float dt) {
    uint32_t ids[16], n = g_api->component_actors(WN, ids, 16);
    for (uint32_t i = 0; i < n && i < 16; i++) {
        uint32_t w = ids[i], load = get_a(w, WN, "Load");
        float a[3], b[3];
        if (!load || get_f(w, WN, "Pulling", 0.0f) == 0.0f || !tie(w, a) || !tie(load, b)) {
            set_f(w, WN, "Force", 0.0f);
            continue;
        }
        float d = dist(a, b), stop = get_f(w, WN, "Stop Distance", 300.0f);
        if (d <= stop) { // there
            set_f(w, WN, "Pulling", 0.0f), set_f(w, WN, "Force", 0.0f);
            ev("On Winch Done", w, load);
            continue;
        }
        // the cable wound in at Winch Speed: taut beyond its length out, the pull (up to Pull Force) along it
        float out_ = fmaxf(get_f(w, WN, "Cable Out", d) - get_f(w, WN, "Winch Speed", 50.0f) * dt, stop);
        set_f(w, WN, "Cable Out", out_);
        float stretch = d - out_, f = fminf(stretch * get_f(w, WN, "Stiffness", 4000.0f) * 0.01f, get_f(w, WN, "Pull Force", 30000.0f));
        if (f <= 0.0f) continue;
        float u[3] = { (a[0] - b[0]) / d, (a[1] - b[1]) / d, (a[2] - b[2]) / d }; // (from the load to the winch)
        if (is_vehicle(load)) { // the load comes
            float fv[3] = { u[0] * f, u[1] * f, u[2] * f };
            g_api->vehicle_force(load, fv, b);
        } else { // an anchor: the winch's own vehicle goes to it
            float fv[3] = { -u[0] * f, -u[1] * f, -u[2] * f };
            g_api->vehicle_force(w, fv, a);
        }
        set_f(w, WN, "Force", f);
    }
}
static void ropes(void) {
    uint32_t ids[16], n = g_api->component_actors(TR_, ids, 16);
    for (uint32_t i = 0; i < n && i < 16; i++) {
        uint32_t t = ids[i], towed = get_a(t, TR_, "Towed");
        float a[3], b[3];
        if (!towed || !tie(t, a) || !tie(towed, b)) continue;
        float d = dist(a, b), len = get_f(t, TR_, "Length", 800.0f);
        if (d <= len || d < 1.0f) continue; // (slack)
        float f = fminf((d - len) * 0.01f * get_f(t, TR_, "Stiffness", 20000.0f), get_f(t, TR_, "Max Force", 60000.0f));
        float fv[3] = { (a[0] - b[0]) / d * f, (a[1] - b[1]) / d * f, 0.0f }; // (along the ground)
        g_api->vehicle_force(towed, fv, b);
        if (get_f(t, TR_, "Taut", 0.0f) == 0.0f) set_f(t, TR_, "Taut", 1.0f), ev("On Rope Taut", t, towed);
    }
}
static void on_tick(float dt, bool playing, void* user) {
    (void)user;
    if (!playing) return;
    winches(dt);
    ropes();
}

RE_PLUGIN_EXPORT int re_plugin_init(const RePluginApi* api) {
    g_api = api;
    if (api->version < 2 || api->size < sizeof(RePluginApi)) return 1;
    const char* me = api->plugin;
    bool ok = api->add_function(me, "Attach Winch", "Farm|Winch", "Vehicle's winch cable hooked to Load (a vehicle, or an anchor: a tree, a post) within its Cable Length. Attached: false too far.",
                                "i:actor:Vehicle,i:actor:Load,o:bool:Attached", false, n_attach, NULL);
    ok &= api->add_function(me, "Set Winch Pulling", "Farm|Winch", "Vehicle's winch winds in (Pulling) or holds.", "i:actor:Vehicle,i:bool:Pulling", false, n_pull, NULL);
    ok &= api->add_function(me, "Release Winch", "Farm|Winch", "Vehicle's winch cable and tow rope let go.", "i:actor:Vehicle", false, n_release, NULL);
    ok &= api->add_function(me, "Attach Tow Rope", "Farm|Winch", "Vehicle's tow rope tied to Towed (a vehicle): slack up to its Length, then it pulls. Tied: false when Towed isn't a vehicle.",
                            "i:actor:Vehicle,i:actor:Towed,o:bool:Tied", false, n_rope, NULL);
    ok &= api->add_function(me, "Get Winch State", "Farm|Winch", "Vehicle's winch: its load, whether it pulls, the cable out (cm) and the force now (N).",
                            "i:actor:Vehicle,o:actor:Load,o:bool:Pulling,o:float:Cable Out,o:float:Force", true, n_state, NULL);
    ok &= api->add_event(me, "On Winch Done", "Farm|Winch", "A winch pulled its load (or itself) in to Stop Distance.", "o:actor:Vehicle,o:actor:Load");
    ok &= api->add_event(me, "On Rope Taut", "Farm|Winch", "A tow rope went taut: the towed vehicle is pulled.", "o:actor:Vehicle,o:actor:Towed");
    ok &= api->add_component(me, WN, "Farm|Winch", "A winch: its cable (Cable Length) hooked to a load winds in at Winch Speed (cm/s) with up to Pull Force N (Stiffness N/m of stretch), stopping at Stop Distance.",
                             "float:Cable Length=3000,float:Winch Speed=50,float:Pull Force=30000,float:Stiffness=4000,float:Stop Distance=300,actor:Load,bool:Pulling=0,float:Cable Out=0,float:Force=0");
    ok &= api->add_component(me, TR_, "Farm|Winch", "A tow rope: Towed pulled after the vehicle once the rope's Length is out (Stiffness N/m, up to Max Force N).",
                             "float:Length=800,float:Stiffness=20000,float:Max Force=60000,actor:Towed,bool:Taut=0");
    ok &= api->add_tick(me, on_tick, NULL);
    return ok ? 0 : 2;
}
RE_PLUGIN_EXPORT void re_plugin_shutdown(void) {}
