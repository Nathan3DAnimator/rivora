// HorrorPower (T3, notas-dev/plugins-genero.md; API v2): the building's power.
//  - a component, Power Grid: Power (0-100 %) drains by Base Drain a second plus each Power Load that is On; at 0 the
//    blackout: every load off, the lights among them dark (their intensity kept to come back), On Power Out; the doors
//    (Horror: Doors) and the monitors (Horror: Security Cameras) read the grid's Out and give up by themselves;
//  - a component, Power Load: what draws (a door closed, a monitor up, a lamp): Drain % a second while On;
//  - a component, Generator: Run Generator brings the power back after Seconds (Restore %);
//  - nodes: Get Power, Set Power Load, Restore Power, Run Generator; events On Power Out, On Power Restored.
#include <math.h>
#include <stdint.h>
#include <stdio.h>
#include <string.h>

#include "plugin_api.h"

static const RePluginApi* g_api;
#define GRID "Power Grid"
#define LOAD "Power Load"
#define GEN "Generator"
#define MAXL 256

typedef struct Lamp { uint32_t id; float intensity; } Lamp; // a load's light as it was (the blackout's way back)
static Lamp g_lamp[MAXL];
static uint32_t g_nlamp;
static uint32_t g_gen[16];
static float g_gen_t[16];
static uint32_t g_ngen;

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
static uint32_t grid_of(uint32_t id) {
    if (id) return id;
    uint32_t ids[1];
    return g_api->component_actors(GRID, ids, 1) ? ids[0] : 0;
}
static Lamp* lamp(uint32_t id) {
    for (uint32_t i = 0; i < g_nlamp; i++)
        if (g_lamp[i].id == id) return &g_lamp[i];
    float in;
    if (g_nlamp >= MAXL || !g_api->light_get(id, &in)) return NULL;
    g_lamp[g_nlamp].id = id, g_lamp[g_nlamp].intensity = in;
    return &g_lamp[g_nlamp++];
}

static void blackout(uint32_t grid) {
    uint32_t ids[MAXL], n = g_api->component_actors(LOAD, ids, MAXL);
    for (uint32_t i = 0; i < n && i < MAXL; i++) {
        set_f(ids[i], LOAD, "On", 0.0f);
        if (lamp(ids[i])) g_api->light_set(ids[i], 0.0f);
    }
    set_f(grid, GRID, "Power", 0.0f), set_f(grid, GRID, "Out", 1.0f);
    RePluginValue v;
    memset(&v, 0, sizeof v);
    re_value_set_actor(&v, grid);
    g_api->fire_event("On Power Out", grid, &v, 1);
}
static void restore(uint32_t grid, float amount) {
    if (!grid) return;
    bool was_out = get_f(grid, GRID, "Out", 0.0f) != 0.0f;
    float cap = get_f(grid, GRID, "Capacity", 100.0f);
    set_f(grid, GRID, "Power", fminf(get_f(grid, GRID, "Power", 0.0f) + amount, cap));
    if (!was_out) return;
    set_f(grid, GRID, "Out", 0.0f);
    for (uint32_t i = 0; i < g_nlamp; i++) // (the lamps on again, as they were)
        if (g_api->actor_valid(g_lamp[i].id)) g_api->light_set(g_lamp[i].id, g_lamp[i].intensity), set_f(g_lamp[i].id, LOAD, "On", 1.0f);
    RePluginValue v;
    memset(&v, 0, sizeof v);
    re_value_set_actor(&v, grid);
    g_api->fire_event("On Power Restored", grid, &v, 1);
}

// --- the nodes ---
static void n_get(const RePluginValue* in, RePluginValue* out, void* user) {
    (void)user;
    uint32_t g = grid_of(re_value_actor(&in[0]));
    if (!g) return;
    uint32_t ids[MAXL], n = g_api->component_actors(LOAD, ids, MAXL), on = 0;
    for (uint32_t i = 0; i < n && i < MAXL; i++) on += get_f(ids[i], LOAD, "On", 0.0f) != 0.0f;
    out[0].v[0] = get_f(g, GRID, "Power", 0.0f);
    out[1].v[0] = (float)on;
    out[2].v[0] = get_f(g, GRID, "Out", 0.0f);
}
static void n_load(const RePluginValue* in, RePluginValue* out, void* user) {
    (void)user, (void)out;
    uint32_t a = re_value_actor(&in[0]), g = grid_of(0);
    if (g && get_f(g, GRID, "Out", 0.0f) != 0.0f && in[1].v[0] != 0.0f) return; // (no power: nothing goes on)
    set_f(a, LOAD, "On", in[1].v[0] != 0.0f ? 1.0f : 0.0f);
}
static void n_restore(const RePluginValue* in, RePluginValue* out, void* user) {
    (void)user, (void)out;
    restore(grid_of(re_value_actor(&in[0])), in[1].v[0]);
}
static void n_generator(const RePluginValue* in, RePluginValue* out, void* user) {
    (void)user;
    uint32_t a = re_value_actor(&in[0]);
    for (uint32_t i = 0; i < g_ngen; i++)
        if (g_gen[i] == a) return; // (running already)
    if (!a || g_ngen >= 16) return;
    g_gen[g_ngen] = a, g_gen_t[g_ngen++] = 0.0f;
    out[0].v[0] = 1.0f;
}

static void on_tick(float dt, bool playing, void* user) {
    (void)user;
    if (!playing) {
        g_nlamp = g_ngen = 0;
        return;
    }
    uint32_t grids[8], ng = g_api->component_actors(GRID, grids, 8);
    if (!ng) return;
    uint32_t ids[MAXL], n = g_api->component_actors(LOAD, ids, MAXL);
    float drain = 0.0f;
    for (uint32_t i = 0; i < n && i < MAXL; i++) {
        lamp(ids[i]); // (a light's intensity noted while lit)
        if (get_f(ids[i], LOAD, "On", 0.0f) != 0.0f) drain += get_f(ids[i], LOAD, "Drain", 0.15f);
    }
    for (uint32_t k = 0; k < ng && k < 8; k++) {
        uint32_t g = grids[k];
        if (get_f(g, GRID, "Out", 0.0f) != 0.0f) continue;
        float p = get_f(g, GRID, "Power", 100.0f) - (get_f(g, GRID, "Base Drain", 0.1f) + drain) * dt;
        if (p <= 0.0f) blackout(g);
        else set_f(g, GRID, "Power", p);
    }
    for (uint32_t i = 0; i < g_ngen;) { // the generators running: the power back after their seconds
        g_gen_t[i] += dt;
        uint32_t a = g_gen[i];
        if (!g_api->actor_valid(a)) {
            g_gen[i] = g_gen[--g_ngen], g_gen_t[i] = g_gen_t[g_ngen];
            continue;
        }
        if (g_gen_t[i] >= get_f(a, GEN, "Seconds", 6.0f)) {
            RePluginValue v;
            memset(&v, 0, sizeof v);
            uint32_t g = g_api->component_get(a, GEN, "Grid", &v) ? re_value_actor(&v) : 0;
            restore(grid_of(g), get_f(a, GEN, "Restore", 50.0f));
            g_gen[i] = g_gen[--g_ngen], g_gen_t[i] = g_gen_t[g_ngen];
            continue;
        }
        i++;
    }
}

RE_PLUGIN_EXPORT int re_plugin_init(const RePluginApi* api) {
    g_api = api;
    if (api->version < 2 || api->size < sizeof(RePluginApi)) return 1;
    const char* me = api->plugin;
    bool ok = api->add_function(me, "Get Power", "Horror|Power", "Grid's power (none: the first Power Grid): Power (%), Usage (the loads on), Out (the blackout).",
                                "i:actor:Grid,o:float:Power,o:int:Usage,o:bool:Out", true, n_get, NULL);
    ok &= api->add_function(me, "Set Power Load", "Horror|Power", "Load (an actor with a Power Load) on or off (nothing goes on during a blackout).", "i:actor:Load,i:bool:On", false, n_load, NULL);
    ok &= api->add_function(me, "Restore Power", "Horror|Power", "Grid (none: the first) gets Amount % back; after a blackout the lights come back on.", "i:actor:Grid,i:float:Amount", false, n_restore, NULL);
    ok &= api->add_function(me, "Run Generator", "Horror|Power", "Generator (an actor with a Generator) runs: after its Seconds its Grid gets its Restore % back. Started: false when it was running.",
                            "i:actor:Generator,o:bool:Started", false, n_generator, NULL);
    ok &= api->add_event(me, "On Power Out", "Horror|Power", "Grid ran out: the blackout (every load off, the lamps dark, the doors open, the monitors down).", "o:actor:Grid");
    ok &= api->add_event(me, "On Power Restored", "Horror|Power", "Grid has power again after a blackout.", "o:actor:Grid");
    ok &= api->add_component(me, GRID, "Horror|Power", "The building's power: Power % drains by Base Drain a second plus each Power Load that is On; at 0 the blackout (Out).",
                             "float:Capacity=100,float:Power=100,float:Base Drain=0.1,bool:Out=0");
    ok &= api->add_component(me, LOAD, "Horror|Power", "Something that draws power (a security door closed, a monitor up, a lamp): Drain % a second while On. A light among them goes dark in a blackout.",
                             "float:Drain=0.15,bool:On=1");
    ok &= api->add_component(me, GEN, "Horror|Power", "A generator: Run Generator gives Grid (none: the first) Restore % after Seconds.", "float:Restore=50,float:Seconds=6,actor:Grid");
    ok &= api->add_tick(me, on_tick, NULL);
    return ok ? 0 : 2;
}
RE_PLUGIN_EXPORT void re_plugin_shutdown(void) {}
