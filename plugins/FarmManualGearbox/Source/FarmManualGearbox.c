// FarmManualGearbox (S19, notas-dev/plugins-genero.md; API v2, N14's clutch and wheel): driving with a clutch and an H.
//  - a component, Manual Gearbox, on a vehicle: the gearbox manual while it plays; the clutch from the wheel's pedal
//    (N14) or a key held (Clutch Key: pressed at once, let out over Clutch Release seconds: let out too fast in gear at
//    a stop, the engine stalls: On Stall); the gears from the wheel's H shifter or the keys 1-7, R (reverse) and N
//    (neutral); a gear put in without the clutch pressed grinds and stays out (On Gear Grind; Grind: off, it goes in);
//    the engine started again by the Ignition Key (clutch pressed or neutral);
//  - nodes: Get Gearbox (Gear, Clutch, Stalled, RPM), Set Clutch, Shift Gear; events On Stall, On Gear Grind, On Gear Changed.
#include <math.h>
#include <stdint.h>
#include <stdio.h>
#include <string.h>

#include "plugin_api.h"

static const RePluginApi* g_api;
#define COMP "Manual Gearbox"
#define MAXV 8

typedef struct Gv { uint32_t id; float clutch; int gear, wanted; bool was_stalled, keys_seen[9], ign_was; } Gv;
static Gv g_v[MAXV];
static uint32_t g_nv;

static float get_f(uint32_t id, const char* field, float fb) {
    RePluginValue v;
    memset(&v, 0, sizeof v);
    return g_api->component_get(id, COMP, field, &v) ? v.v[0] : fb;
}
static const char* get_s(uint32_t id, const char* field, const char* fb) {
    static RePluginValue v;
    memset(&v, 0, sizeof v);
    return g_api->component_get(id, COMP, field, &v) && re_value_string(&v)[0] ? re_value_string(&v) : fb;
}
static Gv* gv(uint32_t id) {
    for (uint32_t i = 0; i < g_nv; i++)
        if (g_v[i].id == id) return &g_v[i];
    if (g_nv >= MAXV) return NULL;
    memset(&g_v[g_nv], 0, sizeof g_v[0]);
    g_v[g_nv].id = id;
    return &g_v[g_nv++];
}
static void fire(const char* ev, uint32_t id, int gear) {
    RePluginValue v[2];
    memset(v, 0, sizeof v);
    re_value_set_actor(&v[0], id);
    v[1].v[0] = (float)gear;
    g_api->fire_event(ev, id, v, 2);
}
// a gear asked (the keys, the shifter, the node): in with the clutch pressed (or Grind off); else it grinds, stays out
static void shift(uint32_t id, Gv* g, int gear) {
    float d[8] = { 0 };
    if (!g_api->vehicle_drivetrain(id, d) || gear == g->gear) return;
    if (gear > (int)d[5]) gear = (int)d[5];
    if (gear != 0 && g->clutch < 0.7f && get_f(id, "Grind", 1.0f) != 0.0f && d[6] != 0.0f) {
        fire("On Gear Grind", id, gear);
        if (g->gear != 0) g->gear = 0, g_api->vehicle_shift(id, 0); // (the old one came out; the new one didn't go in)
        return;
    }
    g->gear = gear;
    g_api->vehicle_shift(id, gear);
    fire("On Gear Changed", id, gear);
}

// --- the nodes ---
static void n_get(const RePluginValue* in, RePluginValue* out, void* user) {
    (void)user;
    uint32_t id = re_value_actor(&in[0]);
    float d[8] = { 0 }, st[8] = { 0 };
    g_api->vehicle_drivetrain(id, d), g_api->vehicle_state(id, st);
    out[0].v[0] = st[2], out[1].v[0] = d[1], out[2].v[0] = d[2], out[3].v[0] = st[1];
}
static void n_clutch(const RePluginValue* in, RePluginValue* out, void* user) {
    (void)user, (void)out;
    Gv* g = gv(re_value_actor(&in[0]));
    if (g) g->clutch = fminf(fmaxf(in[1].v[0], 0.0f), 1.0f), g_api->vehicle_clutch(g->id, g->clutch);
}
static void n_shift(const RePluginValue* in, RePluginValue* out, void* user) {
    (void)user, (void)out;
    Gv* g = gv(re_value_actor(&in[0]));
    if (g) shift(g->id, g, (int)lroundf(in[1].v[0]));
}

static void on_tick(float dt, bool playing, void* user) {
    (void)user;
    if (!playing) {
        g_nv = 0;
        return;
    }
    uint32_t ids[MAXV], n = g_api->component_actors(COMP, ids, MAXV), driven = g_api->vehicle_driven();
    for (uint32_t i = 0; i < n && i < MAXV; i++) {
        Gv* g = gv(ids[i]);
        float d[8] = { 0 };
        if (!g || !g_api->vehicle_drivetrain(g->id, d)) continue;
        g_api->vehicle_manual(g->id, true);
        if (g->id == driven) { // the driver's: the wheel's clutch and shifter, else the keys
            bool wheel = g_api->input_value("Wheel Present") != 0.0f;
            float rel = fmaxf(get_f(g->id, "Clutch Release", 0.6f), 0.05f);
            if (wheel && g_api->input_value("Wheel Clutch") > 0.02f) g->clutch = g_api->input_value("Wheel Clutch");
            else if (g_api->input_value(get_s(g->id, "Clutch Key", "C")) != 0.0f) g->clutch = 1.0f;
            else g->clutch = fmaxf(g->clutch - dt / rel, 0.0f); // (let out over its release time)
            g_api->vehicle_clutch(g->id, g->clutch);
            static const char* const K[9] = { "N", "1", "2", "3", "4", "5", "6", "7", "R" };
            for (int k = 0; k < 9; k++) {
                bool down = g_api->input_value(K[k]) != 0.0f;
                if (down && !g->keys_seen[k]) shift(g->id, g, k == 8 ? -1 : k);
                g->keys_seen[k] = down;
            }
            if (wheel) {
                int hg = (int)lroundf(g_api->input_value("Wheel Gear"));
                if (hg != g->wanted) g->wanted = hg, shift(g->id, g, hg);
                else if (g->gear != hg && hg == 0) g->gear = 0;
            }
            bool ign = g_api->input_value(get_s(g->id, "Ignition Key", "I")) != 0.0f;
            if (ign && !g->ign_was && d[6] == 0.0f && (g->clutch > 0.7f || g->gear == 0)) g_api->vehicle_engine(g->id, true);
            g->ign_was = ign;
        } else g_api->vehicle_clutch(g->id, g->clutch); // (a Blueprint's: Set Clutch held)
        bool stalled = d[2] != 0.0f;
        if (stalled && !g->was_stalled) fire("On Stall", g->id, g->gear);
        g->was_stalled = stalled;
    }
}

RE_PLUGIN_EXPORT int re_plugin_init(const RePluginApi* api) {
    g_api = api;
    if (api->version < 2 || api->size < sizeof(RePluginApi)) return 1; // (an engine without the clutch)
    const char* me = api->plugin;
    bool ok = api->add_function(me, "Get Gearbox", "Farm|Manual Gearbox", "Vehicle's Gear (-1 reverse, 0 neutral), its Clutch (0 engaged .. 1 pressed), Stalled and the engine's RPM.",
                                "i:actor:Vehicle,o:int:Gear,o:float:Clutch,o:bool:Stalled,o:float:RPM", true, n_get, NULL);
    ok &= api->add_function(me, "Set Clutch", "Farm|Manual Gearbox", "Vehicle's clutch pedal at Pedal (0 engaged .. 1 pressed): a Graph's driver.", "i:actor:Vehicle,i:float:Pedal", false, n_clutch, NULL);
    ok &= api->add_function(me, "Shift Gear", "Farm|Manual Gearbox", "Vehicle's Gear asked (-1 reverse, 0 neutral): in with the clutch pressed, else it grinds.", "i:actor:Vehicle,i:int:Gear", false, n_shift, NULL);
    ok &= api->add_event(me, "On Stall", "Farm|Manual Gearbox", "Vehicle's engine stalled (the clutch let out in Gear too slow).", "o:actor:Vehicle,o:int:Gear");
    ok &= api->add_event(me, "On Gear Grind", "Farm|Manual Gearbox", "Gear asked without the clutch: it ground and stayed out.", "o:actor:Vehicle,o:int:Gear");
    ok &= api->add_event(me, "On Gear Changed", "Farm|Manual Gearbox", "Vehicle is in Gear now.", "o:actor:Vehicle,o:int:Gear");
    ok &= api->add_component(me, COMP, "Farm|Manual Gearbox",
                             "A manual gearbox: the clutch from the wheel's pedal or Clutch Key (let out over Clutch Release s: too fast in gear at a stop, it stalls), the gears from the H shifter or 1-7, R, N; a gear without the clutch grinds (Grind); Ignition Key starts the engine again.",
                             "string:Clutch Key=C,float:Clutch Release=0.6,bool:Grind=1,string:Ignition Key=I");
    ok &= api->add_tick(me, on_tick, NULL);
    return ok ? 0 : 2;
}
RE_PLUGIN_EXPORT void re_plugin_shutdown(void) {}
