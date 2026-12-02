// FarmBulkCargo (S7, notas-dev/plugins-genero.md; API v2): bulk cargo on the farm, on the engine's Bins (N10).
//  - nodes: Load Cargo (a material by its name, kg, into a vehicle's bin: a silo's chute, a loader's bucket), Unload
//    Cargo (its outlet open: into the bin under it, or onto the ground as a heap; a tipper's dump), Get Cargo (its
//    material, mass, fill, level), Get Heap (the mass of the heaps near a place);
//  - a component, Bulk Loader (a silo's chute, a hopper): while On it pours Material at Rate kg/s into the bin of the
//    vehicle under it (within Reach cm below), from Stock kg (-1: endless);
//  - events: On Bin Full, On Bin Empty (a vehicle's bin while loading or unloading).
// Its Content: VH_GrainTrailer (a ball-hitched box of 13 m3 emptying at the back).
#include <math.h>
#include <stdint.h>
#include <stdio.h>
#include <string.h>

#include "plugin_api.h"

static const RePluginApi* g_api;
#define COMP "Bulk Loader"
#define MAXV 64

typedef struct Watch { uint32_t id; float kg; } Watch; // a vehicle's bin last frame (its full / empty events)
static Watch g_w[MAXV];
static uint32_t g_nw;

static bool ci_eq(const char* a, const char* b) {
    for (; *a && *b; a++, b++)
        if ((*a | 32) != (*b | 32)) return false;
    return *a == *b;
}
static int material(const char* name) {
    for (int m = 0; m < RE_CARGO_COUNT; m++)
        if (ci_eq(g_api->cargo_name(m), name)) return m;
    return -1;
}
static float get_f(uint32_t id, const char* field, float fb) {
    RePluginValue v;
    memset(&v, 0, sizeof v);
    return g_api->component_get(id, COMP, field, &v) ? v.v[0] : fb;
}
static void set_f(uint32_t id, const char* field, float x) {
    RePluginValue v;
    memset(&v, 0, sizeof v);
    v.v[0] = x;
    g_api->component_set(id, COMP, field, &v);
}
static void watch(uint32_t id) {
    for (uint32_t i = 0; i < g_nw; i++)
        if (g_w[i].id == id) return;
    float b[8];
    if (g_nw < MAXV && g_api->bin_info(id, b)) g_w[g_nw].id = id, g_w[g_nw++].kg = b[0];
}

// --- the nodes ---
static void n_load(const RePluginValue* in, RePluginValue* out, void* user) {
    (void)user;
    uint32_t v = re_value_actor(&in[0]);
    int m = material(re_value_string(&in[1]));
    out[0].v[0] = m >= 0 ? g_api->bin_add(v, m, in[2].v[0], NULL) : 0.0f;
    watch(v);
}
static void n_unload(const RePluginValue* in, RePluginValue* out, void* user) {
    (void)user, (void)out;
    uint32_t v = re_value_actor(&in[0]);
    g_api->bin_unload(v, in[1].v[0] != 0.0f, in[2].v[0]);
    watch(v);
}
static void n_get(const RePluginValue* in, RePluginValue* out, void* user) {
    (void)user;
    float b[8] = { 0 };
    if (!g_api->bin_info(re_value_actor(&in[0]), b)) return;
    g_api->set_string(&out[0], b[3] >= 0.0f ? g_api->cargo_name((int)b[3]) : "");
    out[1].v[0] = b[0], out[2].v[0] = b[2], out[3].v[0] = b[4];
}
static void n_heap(const RePluginValue* in, RePluginValue* out, void* user) {
    (void)user;
    const char* name = re_value_string(&in[2]);
    out[0].v[0] = g_api->heap_mass(in[0].v[0], in[0].v[1], in[1].v[0], name[0] ? material(name) : -1);
}

static void on_tick(float dt, bool playing, void* user) {
    (void)user;
    if (!playing) {
        g_nw = 0;
        return;
    }
    // the loaders: into the bin under their chute
    uint32_t ids[MAXV], n = g_api->component_actors(COMP, ids, MAXV);
    for (uint32_t i = 0; i < n && i < MAXV; i++) {
        if (get_f(ids[i], "On", 0.0f) == 0.0f) continue;
        RePluginValue v;
        memset(&v, 0, sizeof v);
        int m = g_api->component_get(ids[i], COMP, "Material", &v) ? material(re_value_string(&v)) : 0;
        float at[3], stock = get_f(ids[i], "Stock", -1.0f);
        if (m < 0 || !g_api->actor_location(ids[i], at)) continue;
        float kg = get_f(ids[i], "Rate", 200.0f) * dt;
        if (stock >= 0.0f) kg = fminf(kg, stock);
        if (kg <= 0.0f) continue;
        // the vehicles' bins under the chute (within Reach below it): the first that takes it
        uint32_t veh[MAXV];
        uint32_t nv = g_api->vehicles_list(veh, MAXV);
        float reach = get_f(ids[i], "Reach", 400.0f);
        for (uint32_t k = 0; k < nv && k < MAXV; k++) {
            float probe[3] = { at[0], at[1], at[2] - reach * 0.5f };
            float took = g_api->bin_add(veh[k], m, kg, probe);
            if (took <= 0.0f) continue;
            if (stock >= 0.0f) set_f(ids[i], "Stock", stock - took);
            watch(veh[k]);
            break;
        }
    }
    // full and empty
    for (uint32_t i = 0; i < g_nw; i++) {
        float b[8];
        if (!g_api->bin_info(g_w[i].id, b)) continue;
        RePluginValue ev;
        memset(&ev, 0, sizeof ev);
        re_value_set_actor(&ev, g_w[i].id);
        if (b[2] >= 0.995f && g_w[i].kg < b[1] * 0.995f) g_api->fire_event("On Bin Full", g_w[i].id, &ev, 1);
        if (b[0] <= 0.5f && g_w[i].kg > 0.5f) g_api->fire_event("On Bin Empty", g_w[i].id, &ev, 1);
        g_w[i].kg = b[0];
    }
}

RE_PLUGIN_EXPORT int re_plugin_init(const RePluginApi* api) {
    g_api = api;
    if (api->version < 2 || api->size < sizeof(RePluginApi)) return 1; // (an engine without the bins)
    const char* me = api->plugin;
    bool ok = api->add_function(me, "Load Cargo", "Farm|Bulk Cargo", "Mass kg of Material (Grain, Silage, Manure, Soil, Gravel) into Vehicle's bin (its middle). Loaded: the kg it took (full, another material in it: less).",
                                "i:actor:Vehicle,i:string:Material,i:float:Mass,o:float:Loaded", false, n_load, NULL);
    ok &= api->add_function(me, "Unload Cargo", "Farm|Bulk Cargo", "Vehicle's bin outlet open (at Rate kg/s; 0: its own) or shut: into the bin under it, or onto the ground as a heap (a tipper's dump).",
                            "i:actor:Vehicle,i:bool:Open,i:float:Rate", false, n_unload, NULL);
    ok &= api->add_function(me, "Get Cargo", "Farm|Bulk Cargo", "Vehicle's cargo: its Material, Mass (kg), Fill (0-1) and Level (cm over its floor).",
                            "i:actor:Vehicle,o:string:Material,o:float:Mass,o:float:Fill,o:float:Level", true, n_get, NULL);
    ok &= api->add_function(me, "Get Heap", "Farm|Bulk Cargo", "The mass (kg) of the heaps on the ground within Radius cm of Location (Material: one kind only; empty: all).",
                            "i:vector:Location,i:float:Radius,i:string:Material,o:float:Mass", true, n_heap, NULL);
    ok &= api->add_event(me, "On Bin Full", "Farm|Bulk Cargo", "Vehicle's bin is full.", "o:actor:Vehicle");
    ok &= api->add_event(me, "On Bin Empty", "Farm|Bulk Cargo", "Vehicle's bin was emptied.", "o:actor:Vehicle");
    ok &= api->add_component(me, COMP, "Farm|Bulk Cargo",
                             "A silo's chute, a hopper: while On it pours Material at Rate kg/s into the bin of the vehicle under it (within Reach cm), from its Stock kg (-1: endless).",
                             "string:Material=Grain,float:Rate=200,float:Reach=400,float:Stock=-1,bool:On=0");
    ok &= api->add_tick(me, on_tick, NULL);
    return ok ? 0 : 2;
}
RE_PLUGIN_EXPORT void re_plugin_shutdown(void) {}
