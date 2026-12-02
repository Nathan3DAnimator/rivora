// FarmThreePoint (S5, notas-dev/plugins-genero.md; API v2): a tractor's three-point hitch and PTO as the player and the
// Graphs use them. The engine does the physics (vehicle.h N4: the three-point holds the implement rigid and lifts it,
// the PTO takes its power from the engine); this plugin is the work around it:
//  - nodes: Lower Implement, Raise Implement, Toggle Implement, Toggle PTO, Get Implement Work (lowered, the lift, the
//    implement's draft and depth), Get PTO State (on, the power it takes), Get Hitched Implement;
//  - events: On Implement Lowered, On Implement Raised, On PTO Switched;
//  - a component, Implement Controls, on a tractor: raises the implement by itself when backing up (lowered again going
//    forward), and above a speed (a plow is not towed in the ground at 25 km/h); the PTO on with the implement down.
// Its Content: VH_Tractor (a tractor with a three-point and a 540 rpm PTO of 60 kW).
#include <math.h>
#include <stdint.h>
#include <stdio.h>
#include <string.h>

#include "plugin_api.h"

static const RePluginApi* g_api;
#define COMP "Implement Controls"
#define MAXT 64

typedef struct Tractor { uint32_t id; bool lowered, auto_raised, pto, seen; } Tractor;
static Tractor g_t[MAXT];
static uint32_t g_nt;

static Tractor* tractor(uint32_t id, bool make) {
    for (uint32_t i = 0; i < g_nt; i++)
        if (g_t[i].id == id) return &g_t[i];
    if (!make || g_nt >= MAXT || !id) return NULL;
    Tractor* t = &g_t[g_nt++];
    memset(t, 0, sizeof *t), t->id = id;
    float hs[8];
    if (g_api->vehicle_hitch_state(id, hs)) t->lowered = hs[1] < 0.5f, t->pto = hs[5] != 0.0f;
    return t;
}
// the implement on this tractor (the first vehicle it tows); 0: none
static uint32_t hitched_to(uint32_t tractor_id) {
    uint32_t ids[256];
    uint32_t n = g_api->vehicles_list(ids, 256);
    for (uint32_t i = 0; i < n && i < 256; i++) {
        float hs[8];
        uint32_t by = 0;
        if (ids[i] != tractor_id && g_api->vehicle_hitch_state(ids[i], hs) && (memcpy(&by, &hs[0], 4), by == tractor_id)) return ids[i];
    }
    return 0;
}
static void fire(const char* ev, uint32_t tractor_id, uint32_t implement, int on) {
    RePluginValue v[2];
    memset(v, 0, sizeof v);
    re_value_set_actor(&v[0], tractor_id);
    if (on < 0) re_value_set_actor(&v[1], implement);
    else v[1].v[0] = (float)on;
    g_api->fire_event(ev, tractor_id, v, 2);
}
static void set_lowered(uint32_t id, bool down) {
    Tractor* t = tractor(id, true);
    g_api->vehicle_set_hitch_lift(id, down ? 0.0f : 1.0f);
    if (!t || t->lowered == down) return;
    t->lowered = down;
    fire(down ? "On Implement Lowered" : "On Implement Raised", id, hitched_to(id), -1);
}
static void set_pto(uint32_t id, bool on) {
    Tractor* t = tractor(id, true);
    g_api->vehicle_set_pto(id, on);
    if (!t || t->pto == on) return;
    t->pto = on;
    fire("On PTO Switched", id, 0, on ? 1 : 0);
}

// --- the nodes (Tractor: the actor) ---
static void n_lower(const RePluginValue* in, RePluginValue* out, void* u) { (void)out, (void)u, set_lowered(re_value_actor(&in[0]), true); }
static void n_raise(const RePluginValue* in, RePluginValue* out, void* u) { (void)out, (void)u, set_lowered(re_value_actor(&in[0]), false); }
static void n_toggle(const RePluginValue* in, RePluginValue* out, void* u) {
    (void)u;
    uint32_t id = re_value_actor(&in[0]);
    Tractor* t = tractor(id, true);
    bool down = !(t && t->lowered);
    set_lowered(id, down);
    out[0].v[0] = down ? 1.0f : 0.0f;
}
static void n_toggle_pto(const RePluginValue* in, RePluginValue* out, void* u) {
    (void)u;
    uint32_t id = re_value_actor(&in[0]);
    Tractor* t = tractor(id, true);
    bool on = !(t && t->pto);
    set_pto(id, on);
    out[0].v[0] = on ? 1.0f : 0.0f;
}
// Tractor -> Lowered, Lift, Draft (N), Depth (cm)
static void n_work(const RePluginValue* in, RePluginValue* out, void* u) {
    (void)u;
    uint32_t id = re_value_actor(&in[0]), imp = hitched_to(id);
    float ts[8], is[8];
    if (!g_api->vehicle_hitch_state(id, ts)) return;
    out[0].v[0] = ts[1] < 0.5f ? 1.0f : 0.0f, out[1].v[0] = ts[1];
    if (imp && g_api->vehicle_hitch_state(imp, is)) out[2].v[0] = is[3], out[3].v[0] = is[4];
}
// Tractor -> On, Power (kW)
static void n_pto(const RePluginValue* in, RePluginValue* out, void* u) {
    (void)u;
    float ts[8];
    if (g_api->vehicle_hitch_state(re_value_actor(&in[0]), ts)) out[0].v[0] = ts[5], out[1].v[0] = ts[6];
}
static void n_implement(const RePluginValue* in, RePluginValue* out, void* u) { (void)u, re_value_set_actor(&out[0], hitched_to(re_value_actor(&in[0]))); }

// --- each frame: the Implement Controls ---
static void on_tick(float dt, bool playing, void* user) {
    (void)dt, (void)user;
    if (!playing) {
        g_nt = 0;
        return;
    }
    uint32_t ids[MAXT];
    uint32_t n = g_api->component_actors(COMP, ids, MAXT);
    for (uint32_t i = 0; i < n && i < MAXT; i++) {
        float vs[8];
        if (!g_api->vehicle_state(ids[i], vs)) continue;
        Tractor* t = tractor(ids[i], true);
        if (!t) continue;
        RePluginValue rev, above, pto;
        memset(&rev, 0, sizeof rev), memset(&above, 0, sizeof above), memset(&pto, 0, sizeof pto);
        g_api->component_get(ids[i], COMP, "Auto Raise Reversing", &rev);
        g_api->component_get(ids[i], COMP, "Raise Above Speed", &above);
        g_api->component_get(ids[i], COMP, "PTO With Implement", &pto);
        float kmh = vs[0];
        bool fast = above.v[0] > 0.0f && kmh > above.v[0];
        if (t->lowered && ((rev.v[0] != 0.0f && kmh < -0.5f) || fast)) set_lowered(ids[i], false), t->auto_raised = true;
        else if (t->auto_raised && kmh > 0.5f && !fast) set_lowered(ids[i], true), t->auto_raised = false;
        if (pto.v[0] != 0.0f && t->pto != t->lowered && hitched_to(ids[i])) set_pto(ids[i], t->lowered);
    }
}

RE_PLUGIN_EXPORT int re_plugin_init(const RePluginApi* api) {
    g_api = api;
    if (api->version < 2 || api->size < sizeof(RePluginApi)) return 1; // (an engine without the farm's API)
    const char* me = api->plugin;
    bool ok = api->add_function(me, "Lower Implement", "Farm|Three-Point", "Lowers the implement on Tractor's three-point into the ground (its tools work at their depth).", "i:actor:Tractor", false, n_lower, NULL);
    ok &= api->add_function(me, "Raise Implement", "Farm|Three-Point", "Raises the implement on Tractor's three-point to carry it.", "i:actor:Tractor", false, n_raise, NULL);
    ok &= api->add_function(me, "Toggle Implement", "Farm|Three-Point", "Lowers a raised implement, raises a lowered one. Lowered: it is down now.", "i:actor:Tractor,o:bool:Lowered", false, n_toggle, NULL);
    ok &= api->add_function(me, "Toggle PTO", "Farm|Three-Point", "Turns Tractor's power take-off on or off. On: it is on now.", "i:actor:Tractor,o:bool:On", false, n_toggle_pto, NULL);
    ok &= api->add_function(me, "Get Implement Work", "Farm|Three-Point", "Tractor's implement at work: Lowered, the Lift (0 down .. 1 up), the soil's Draft on it (N) and its tools' Depth (cm).",
                            "i:actor:Tractor,o:bool:Lowered,o:float:Lift,o:float:Draft,o:float:Depth", true, n_work, NULL);
    ok &= api->add_function(me, "Get PTO State", "Farm|Three-Point", "Tractor's PTO: On, and the Power its implement takes from the engine (kW).", "i:actor:Tractor,o:bool:On,o:float:Power", true, n_pto, NULL);
    ok &= api->add_function(me, "Get Hitched Implement", "Farm|Three-Point", "The implement (or trailer) Tractor tows; none: free.", "i:actor:Tractor,o:actor:Implement", true, n_implement, NULL);
    ok &= api->add_event(me, "On Implement Lowered", "Farm|Three-Point", "Tractor's implement went down into its work.", "o:actor:Tractor,o:actor:Implement");
    ok &= api->add_event(me, "On Implement Raised", "Farm|Three-Point", "Tractor's implement came up (by a node, or by its Implement Controls: backing up, too fast).", "o:actor:Tractor,o:actor:Implement");
    ok &= api->add_event(me, "On PTO Switched", "Farm|Three-Point", "Tractor's PTO was turned on or off.", "o:actor:Tractor,o:bool:On");
    ok &= api->add_component(me, "Implement Controls", "Farm|Three-Point", "On a tractor: raises its implement by itself when backing up (and lowers it again going forward) and above Raise Above Speed (km/h, 0: never); PTO With Implement: the PTO on while it is down.",
                             "bool:Auto Raise Reversing=1,float:Raise Above Speed=20,bool:PTO With Implement=1");
    ok &= api->add_tick(me, on_tick, NULL);
    return ok ? 0 : 2;
}
RE_PLUGIN_EXPORT void re_plugin_shutdown(void) {}
