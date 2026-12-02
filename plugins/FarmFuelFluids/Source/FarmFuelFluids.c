// FarmFuelFluids (S10, notas-dev/plugins-genero.md; API v2): diesel, DEF (ARLA 32) and oil.
//  - a component, Fuel & Fluids, on a vehicle: the engine burns diesel by its power (the engine's kW now, the PTO's too,
//    at BSFC g/kWh; 0.835 kg/L) and an idle's Idle Burn (L/h) while it runs; the DEF goes at DEF Ratio of the diesel;
//    the oil drops with the engine's hours (Oil Use per 100 h). Out of diesel: the engine stalls and won't start (On Out
//    of Fuel); out of DEF: the power derated to DEF Derate (On DEF Empty); oil below 20%: the engine wears four times
//    faster (Farm: Wear & Parts' health, the engine's part) (On Low Oil);
//  - a component, Fuel Pump, on an actor: a vehicle stopped (under 1 km/h) within its Range (cm) takes its Fluid (0
//    diesel, 1 DEF, 2 oil) at Rate (L/min) while the pump is Active (or its device is on: Interaction's Lever/Button),
//    each liter at Price from its Money (the Workshop's shop, else free); On Refueled when it is full;
//  - nodes: Get Fluids (Diesel, DEF, Oil and their fills), Refuel (a fluid's liters into it: the liters it took);
//  - a chunk in the progress saves (S10F): each vehicle's diesel, DEF and oil by its actor's name.
#include <math.h>
#include <stdint.h>
#include <stdio.h>
#include <string.h>

#include "plugin_api.h"

static const RePluginApi* g_api;
#define COMP "Fuel & Fluids"
#define PUMP "Fuel Pump"
#define MAXV 32

typedef struct Fv {
    uint32_t id;
    char name[64];
    float last_h;
    uint8_t said; // 1 out of fuel, 2 DEF empty, 4 low oil, 8 full (a pump's)
} Fv;
static Fv g_v[MAXV];
static uint32_t g_nv;
static const char* const FLUID[3] = { "Diesel", "DEF", "Oil" };
static const char* const FLUID_CAP[3] = { "Diesel Capacity", "DEF Capacity", "Oil Capacity" };

static float get_f(uint32_t id, const char* comp, const char* field, float fb) {
    RePluginValue v;
    memset(&v, 0, sizeof v);
    return g_api->component_get(id, comp, field, &v) ? v.v[0] : fb;
}
static void set_f(uint32_t id, const char* comp, const char* field, float x) {
    RePluginValue v;
    memset(&v, 0, sizeof v);
    v.v[0] = x;
    g_api->component_set(id, comp, field, &v);
}
static Fv* fv(uint32_t id) {
    for (uint32_t i = 0; i < g_nv; i++)
        if (g_v[i].id == id) return &g_v[i];
    if (g_nv >= MAXV || !id) return NULL;
    Fv* v = &g_v[g_nv++];
    memset(v, 0, sizeof *v);
    v->id = id, v->last_h = -1.0f;
    snprintf(v->name, sizeof v->name, "%s", g_api->actor_name(id));
    return v;
}
static void fire(const char* ev, uint32_t id) {
    RePluginValue v;
    memset(&v, 0, sizeof v);
    re_value_set_actor(&v, id);
    g_api->fire_event(ev, id, &v, 1);
}
static int engine_of(uint32_t id) {
    uint32_t n = g_api->part_count(id);
    for (uint32_t k = 0; k < n; k++) {
        float s[8];
        if (g_api->part_state(id, (int)k, s) && (int)s[0] == RE_VPART_ENGINE) return (int)k;
    }
    return -1;
}
// liters of a fluid into a vehicle (oil: its capacity's liters for a full 1.0): the liters it took
static float refuel(uint32_t id, int fluid, float liters) {
    if (fluid < 0 || fluid > 2 || liters <= 0.0f) return 0.0f;
    float cap = get_f(id, COMP, FLUID_CAP[fluid], fluid == 0 ? 200.0f : fluid == 1 ? 25.0f : 12.0f);
    float now = get_f(id, COMP, FLUID[fluid], 0.0f) * (fluid == 2 ? cap : 1.0f);
    float took = fminf(liters, fmaxf(cap - now, 0.0f));
    set_f(id, COMP, FLUID[fluid], fluid == 2 ? (now + took) / fmaxf(cap, 0.01f) : now + took);
    Fv* v = fv(id);
    if (v && took > 0.0f) v->said &= (uint8_t)~(fluid == 0 ? 1 : fluid == 1 ? 2 : 4);
    return took;
}

// --- the nodes ---
static void n_get(const RePluginValue* in, RePluginValue* out, void* user) {
    (void)user;
    uint32_t id = re_value_actor(&in[0]);
    out[0].v[0] = get_f(id, COMP, "Diesel", 0.0f), out[1].v[0] = get_f(id, COMP, "DEF", 0.0f), out[2].v[0] = get_f(id, COMP, "Oil", 0.0f);
    out[3].v[0] = out[0].v[0] / fmaxf(get_f(id, COMP, "Diesel Capacity", 200.0f), 0.01f);
}
static void n_refuel(const RePluginValue* in, RePluginValue* out, void* user) {
    (void)user;
    out[0].v[0] = refuel(re_value_actor(&in[0]), (int)lroundf(in[1].v[0]), in[2].v[0]);
}

static void on_tick(float dt, bool playing, void* user) {
    (void)user;
    if (!playing) {
        g_nv = 0;
        return;
    }
    uint32_t ids[MAXV], n = g_api->component_actors(COMP, ids, MAXV);
    for (uint32_t i = 0; i < n && i < MAXV; i++) {
        Fv* v = fv(ids[i]);
        float st[8] = { 0 };
        if (!v || !g_api->vehicle_state(v->id, st)) continue;
        int ie = engine_of(v->id);
        float es[8] = { 0 };
        bool running = ie >= 0 && g_api->part_state(v->id, ie, es) && st[1] > 1.0f; // (rpm: it runs)
        float diesel = get_f(v->id, COMP, "Diesel", 150.0f), def = get_f(v->id, COMP, "DEF", 20.0f), oil = get_f(v->id, COMP, "Oil", 1.0f);
        if (running) {
            float kw = g_api->vehicle_engine_kw(v->id), bsfc = get_f(v->id, COMP, "BSFC", 230.0f), idle = get_f(v->id, COMP, "Idle Burn", 1.5f);
            float lph = kw * bsfc / 1000.0f / 0.835f + idle, used = lph * dt / 3600.0f * get_f(v->id, COMP, "Burn Rate", 1.0f);
            diesel = fmaxf(diesel - used, 0.0f);
            def = fmaxf(def - used * get_f(v->id, COMP, "DEF Ratio", 0.05f), 0.0f);
            float dh = v->last_h >= 0.0f && es[6] >= v->last_h ? es[6] - v->last_h : 0.0f;
            oil = fmaxf(oil - dh * get_f(v->id, COMP, "Oil Use", 1.0f) / 100.0f * get_f(v->id, COMP, "Burn Rate", 1.0f), 0.0f);
            if (oil < 0.2f && dh > 0.0f) // (low oil: the engine wears four times faster: three more of its usual wear)
                g_api->part_set_health(v->id, ie, fmaxf(es[1] - 3.0f * dh / 4000.0f * get_f(v->id, COMP, "Burn Rate", 1.0f), 0.0f));
            set_f(v->id, COMP, "Diesel", diesel), set_f(v->id, COMP, "DEF", def), set_f(v->id, COMP, "Oil", oil);
        }
        v->last_h = ie >= 0 ? es[6] : 0.0f;
        float scale = diesel <= 0.0f ? 0.0f : def <= 0.0f ? fminf(fmaxf(get_f(v->id, COMP, "DEF Derate", 0.5f), 0.0f), 1.0f) : 1.0f;
        g_api->vehicle_power_scale(v->id, scale);
        if (diesel <= 0.0f && !(v->said & 1)) v->said |= 1, fire("On Out of Fuel", v->id);
        if (def <= 0.0f && !(v->said & 2)) v->said |= 2, fire("On DEF Empty", v->id);
        if (oil < 0.2f && !(v->said & 4)) v->said |= 4, fire("On Low Oil", v->id);
    }
    // the pumps: a stopped vehicle near one fills up
    uint32_t pumps[16], np = g_api->component_actors(PUMP, pumps, 16);
    for (uint32_t p = 0; p < np && p < 16; p++) {
        RePluginValue av;
        memset(&av, 0, sizeof av);
        bool active = (g_api->component_get(pumps[p], PUMP, "Active", &av) && av.v[0] != 0.0f) || g_api->device_active(pumps[p]);
        float pc[3];
        if (!active || !g_api->actor_location(pumps[p], pc)) continue;
        int fluid = (int)lroundf(get_f(pumps[p], PUMP, "Fluid", 0.0f));
        float range = get_f(pumps[p], PUMP, "Range", 400.0f), rate = get_f(pumps[p], PUMP, "Rate", 60.0f) / 60.0f;
        for (uint32_t i = 0; i < n && i < MAXV; i++) {
            float vp[3], st[8] = { 0 };
            if (!g_api->actor_location(ids[i], vp) || !g_api->vehicle_state(ids[i], st)) continue;
            if (hypotf(vp[0] - pc[0], vp[1] - pc[1]) > range || fabsf(st[0]) > 1.0f) continue;
            float took = refuel(ids[i], fluid, rate * dt);
            set_f(pumps[p], PUMP, "Delivered", get_f(pumps[p], PUMP, "Delivered", 0.0f) + took);
            Fv* v = fv(ids[i]);
            if (v && took <= 0.0f && !(v->said & 8)) v->said |= 8, fire("On Refueled", ids[i]);
            if (v && took > 0.0f) v->said &= (uint8_t)~8;
        }
    }
}

static uint32_t save_write(void* buf, uint32_t cap, void* user) {
    (void)user;
    uint32_t at = 4, k = 0;
    for (uint32_t i = 0; i < g_nv && at + 76 <= cap; i++, k++) {
        float f[3] = { get_f(g_v[i].id, COMP, "Diesel", 0.0f), get_f(g_v[i].id, COMP, "DEF", 0.0f), get_f(g_v[i].id, COMP, "Oil", 0.0f) };
        memcpy((char*)buf + at, g_v[i].name, 64), memcpy((char*)buf + at + 64, f, 12);
        at += 76;
    }
    if (cap < 4 || !k) return 0;
    memcpy(buf, &k, 4);
    return at;
}
static void save_read(const void* buf, uint32_t n, void* user) {
    (void)user;
    if (n < 4) return;
    uint32_t k;
    memcpy(&k, buf, 4);
    uint32_t ids[MAXV], na = g_api->component_actors(COMP, ids, MAXV);
    for (uint32_t i = 0; i < k && 4 + (i + 1) * 76 <= n; i++) {
        const char* rec = (const char*)buf + 4 + i * 76;
        float f[3];
        memcpy(f, rec + 64, 12);
        for (uint32_t j = 0; j < na && j < MAXV; j++)
            if (!strncmp(g_api->actor_name(ids[j]), rec, 64)) set_f(ids[j], COMP, "Diesel", f[0]), set_f(ids[j], COMP, "DEF", f[1]), set_f(ids[j], COMP, "Oil", f[2]);
    }
}

RE_PLUGIN_EXPORT int re_plugin_init(const RePluginApi* api) {
    g_api = api;
    if (api->version < 2 || api->size < sizeof(RePluginApi)) return 1; // (an engine without the parts' power)
    const char* me = api->plugin;
    bool ok = api->add_function(me, "Get Fluids", "Farm|Fuel & Fluids", "Vehicle's Diesel (L), DEF (L), Oil (0-1) and its tank's Fill (0-1).",
                                "i:actor:Vehicle,o:float:Diesel,o:float:DEF,o:float:Oil,o:float:Fill", true, n_get, NULL);
    ok &= api->add_function(me, "Refuel", "Farm|Fuel & Fluids", "Liters of a Fluid (0 diesel, 1 DEF, 2 oil) into Vehicle, up to its capacity: the liters it took.",
                            "i:actor:Vehicle,i:int:Fluid,i:float:Liters,o:float:Took", false, n_refuel, NULL);
    ok &= api->add_event(me, "On Out of Fuel", "Farm|Fuel & Fluids", "Vehicle ran out of diesel: its engine stalls and won't start.", "o:actor:Vehicle");
    ok &= api->add_event(me, "On DEF Empty", "Farm|Fuel & Fluids", "Vehicle's DEF (ARLA 32) ran out: its power is derated.", "o:actor:Vehicle");
    ok &= api->add_event(me, "On Low Oil", "Farm|Fuel & Fluids", "Vehicle's oil is below 20%: its engine wears four times faster.", "o:actor:Vehicle");
    ok &= api->add_event(me, "On Refueled", "Farm|Fuel & Fluids", "Vehicle's tank is full at the pump.", "o:actor:Vehicle");
    ok &= api->add_component(me, COMP, "Farm|Fuel & Fluids",
                             "The vehicle's diesel (L) burns by the engine's power at BSFC (g/kWh) plus Idle Burn (L/h); the DEF at DEF Ratio of it; the Oil (0-1) by Oil Use per 100 h. No diesel: it stalls; no DEF: power at DEF Derate; low oil: the engine wears fast. Burn Rate speeds it all.",
                             "float:Diesel=150,float:Diesel Capacity=200,float:DEF=20,float:DEF Capacity=25,float:Oil=1,float:BSFC=230,float:Idle Burn=1.5,float:DEF Ratio=0.05,float:Oil Use=1,float:DEF Derate=0.5,float:Burn Rate=1");
    ok &= api->add_component(me, PUMP, "Farm|Fuel & Fluids",
                             "A pump: a vehicle stopped within Range (cm) fills with its Fluid (0 diesel, 1 DEF, 2 oil) at Rate (L/min) while it is Active (or its Lever / Button is on); Delivered counts the liters.",
                             "int:Fluid=0,float:Rate=60,float:Range=400,bool:Active=1,float:Delivered=0");
    ok &= api->add_tick(me, on_tick, NULL);
    ok &= api->add_save_chunk(me, "S10F", save_write, save_read, NULL);
    return ok ? 0 : 2;
}
RE_PLUGIN_EXPORT void re_plugin_shutdown(void) {}
