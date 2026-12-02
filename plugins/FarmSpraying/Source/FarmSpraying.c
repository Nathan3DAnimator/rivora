// FarmSpraying (S25, notas-dev/plugins-genero.md; API v2 + N2): weeds that take the crops, a sprayer that clears them.
//  - a component, Weed Field (a field's middle): every Spread Seconds a patch (Patch cm) of its growing crop within Radius
//    turns weedy (the Ground Field's stage: RE_STAGE_WEEDY; On Weeds Spread); Get Weed Coverage gives its share;
//  - a component, Sprayer (on a sprayer vehicle or implement): On, it sprays its Boom Width behind it as it moves:
//    Mode 0 herbicide (weedy back to growing), 1 lime (the soil's fertility up); the tank (Tank liters) spent at Rate
//    liters a hectare (On Tank Empty), Sprayed counts the square meters; Refill Sprayer fills it;
//  - nodes: Set Sprayer, Refill Sprayer, Get Sprayer State, Get Weed Coverage; events On Weeds Spread, On Tank Empty.
#include <math.h>
#include <stdint.h>
#include <string.h>

#include "plugin_api.h"

static const RePluginApi* g_api;
#define WF "Weed Field"
#define SP "Sprayer"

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
static bool has(uint32_t id, const char* comp, const char* field) {
    RePluginValue v;
    return id && g_api->component_get(id, comp, field, &v);
}
static void ev(const char* name, uint32_t a, float x) {
    RePluginValue v[2];
    memset(v, 0, sizeof v);
    re_value_set_actor(&v[0], a), v[1].v[0] = x;
    g_api->fire_event(name, a, v, 2);
}

static struct { uint32_t id, seed; float t; } g_f[32];
static uint32_t g_nf;

static void n_set(const RePluginValue* in, RePluginValue* out, void* user) {
    (void)user, (void)out;
    uint32_t v = re_value_actor(&in[0]);
    if (!has(v, SP, "On")) return;
    set_f(v, SP, "On", in[1].v[0] != 0.0f ? 1.0f : 0.0f);
    set_f(v, SP, "Mode", in[2].v[0]);
}
static void n_refill(const RePluginValue* in, RePluginValue* out, void* user) {
    (void)user;
    uint32_t v = re_value_actor(&in[0]);
    if (!has(v, SP, "On")) return;
    float cap = get_f(v, SP, "Tank Size", 3000.0f), now = get_f(v, SP, "Tank", 0.0f), add = fminf(in[1].v[0], cap - now);
    set_f(v, SP, "Tank", now + add);
    out[0].v[0] = add;
}
static void n_state(const RePluginValue* in, RePluginValue* out, void* user) {
    (void)user;
    uint32_t v = re_value_actor(&in[0]);
    out[0].v[0] = get_f(v, SP, "On", 0.0f), out[1].v[0] = get_f(v, SP, "Tank", 0.0f), out[2].v[0] = get_f(v, SP, "Sprayed", 0.0f), out[3].v[0] = get_f(v, SP, "Mode", 0.0f);
}
static float coverage(uint32_t f, uint32_t* weedy_out) {
    float at[3], r = get_f(f, WF, "Radius", 2000.0f);
    if (!g_api->actor_location(f, at)) return 0.0f;
    float mn[2] = { at[0] - r, at[1] - r }, mx[2] = { at[0] + r, at[1] + r };
    uint32_t total = 0, weedy = g_api->ground_count_stages(mn, mx, RE_STAGE_WEEDY, RE_STAGE_WEEDY, &total);
    uint32_t crop = g_api->ground_count_stages(mn, mx, RE_STAGE_SPROUTED, RE_STAGE_RIPE, NULL);
    if (weedy_out) *weedy_out = weedy;
    return weedy + crop ? (float)weedy / (float)(weedy + crop) : 0.0f;
}
static void n_cov(const RePluginValue* in, RePluginValue* out, void* user) {
    (void)user;
    uint32_t f = re_value_actor(&in[0]), w = 0;
    if (!has(f, WF, "Radius")) return;
    out[0].v[0] = coverage(f, &w), out[1].v[0] = (float)w;
}

static void fields(float dt) {
    uint32_t ids[32], n = g_api->component_actors(WF, ids, 32);
    for (uint32_t i = 0; i < n && i < 32; i++) {
        uint32_t f = ids[i];
        int s = -1;
        for (uint32_t k = 0; k < g_nf; k++)
            if (g_f[k].id == f) s = (int)k;
        if (s < 0 && g_nf < 32) s = (int)g_nf++, g_f[s].id = f, g_f[s].seed = f * 2654435761u + 17u, g_f[s].t = 0.0f;
        if (s < 0) continue;
        g_f[s].t += dt;
        float every = get_f(f, WF, "Spread Seconds", 10.0f);
        if (every <= 0.0f || g_f[s].t < every) continue;
        g_f[s].t -= every;
        float at[3], r = get_f(f, WF, "Radius", 2000.0f), patch = get_f(f, WF, "Patch", 300.0f);
        if (!g_api->actor_location(f, at)) continue;
        g_f[s].seed = g_f[s].seed * 1664525u + 1013904223u;
        float a = (float)(g_f[s].seed >> 8) / 16777216.0f * 6.2831853f;
        g_f[s].seed = g_f[s].seed * 1664525u + 1013904223u;
        float d = sqrtf((float)(g_f[s].seed >> 8) / 16777216.0f) * (r - patch * 0.5f);
        float c[2] = { at[0] + cosf(a) * d, at[1] + sinf(a) * d }, dir[2] = { 1.0f, 0.0f };
        uint32_t cells = g_api->ground_brush(RE_GROUND_STAGE_IF, c, dir, patch, patch, 1.0f, (float)(RE_STAGE_GROWING + RE_STAGE_WEEDY * 16));
        cells += g_api->ground_brush(RE_GROUND_STAGE_IF, c, dir, patch, patch, 1.0f, (float)(RE_STAGE_SPROUTED + RE_STAGE_WEEDY * 16));
        if (cells) ev("On Weeds Spread", f, (float)cells);
    }
}
static void sprayers(float dt) {
    uint32_t vs[16], n = g_api->component_actors(SP, vs, 16);
    for (uint32_t i = 0; i < n && i < 16; i++) {
        uint32_t v = vs[i];
        float st[8], at[3];
        if (get_f(v, SP, "On", 0.0f) == 0.0f || !g_api->vehicle_state(v, st) || !g_api->actor_location(v, at)) continue;
        float tank = get_f(v, SP, "Tank", 0.0f);
        if (tank <= 0.0f) continue;
        float d = fabsf(st[0]) / 3.6f * 100.0f * dt; // (cm this frame)
        if (d < 0.5f) continue;
        float y = st[4] * 0.01745329f, fw[2] = { cosf(y), sinf(y) }, w = get_f(v, SP, "Boom Width", 1200.0f);
        float back = get_f(v, SP, "Boom Back", 300.0f), c[2] = { at[0] - fw[0] * back, at[1] - fw[1] * back };
        int mode = (int)get_f(v, SP, "Mode", 0.0f);
        if (mode == 1) g_api->ground_brush(RE_GROUND_FERTILIZE, c, fw, w, fmaxf(d, 30.0f), 0.05f, 0.0f);
        else g_api->ground_brush(RE_GROUND_STAGE_IF, c, fw, w, fmaxf(d, 30.0f), 1.0f, (float)(RE_STAGE_WEEDY + RE_STAGE_GROWING * 16));
        float m2 = w * d * 1e-4f, liters = m2 * 1e-4f * get_f(v, SP, "Rate", 150.0f);
        set_f(v, SP, "Sprayed", get_f(v, SP, "Sprayed", 0.0f) + m2);
        tank -= liters;
        set_f(v, SP, "Tank", tank > 0.0f ? tank : 0.0f);
        if (tank <= 0.0f) set_f(v, SP, "On", 0.0f), ev("On Tank Empty", v, 0.0f);
    }
}
static void on_tick(float dt, bool playing, void* user) {
    (void)user;
    if (!playing) {
        g_nf = 0;
        return;
    }
    fields(dt);
    sprayers(dt);
}

RE_PLUGIN_EXPORT int re_plugin_init(const RePluginApi* api) {
    g_api = api;
    if (api->version < 2 || api->size < sizeof(RePluginApi)) return 1;
    const char* me = api->plugin;
    bool ok = api->add_function(me, "Set Sprayer", "Farm|Spraying", "Vehicle's sprayer on or off; Mode 0 herbicide (the weeds cleared), 1 lime (the soil's fertility up).",
                                "i:actor:Vehicle,i:bool:On,i:int:Mode", false, n_set, NULL);
    ok &= api->add_function(me, "Refill Sprayer", "Farm|Spraying", "Liters into Vehicle's tank (up to its Tank Size). Added: what went in.", "i:actor:Vehicle,i:float:Liters,o:float:Added", false, n_refill, NULL);
    ok &= api->add_function(me, "Get Sprayer State", "Farm|Spraying", "Vehicle's sprayer: on, the tank's liters, the square meters sprayed, its mode.",
                            "i:actor:Vehicle,o:bool:On,o:float:Tank,o:float:Sprayed,o:int:Mode", true, n_state, NULL);
    ok &= api->add_function(me, "Get Weed Coverage", "Farm|Spraying", "Field's weeds: their share of its crop (0-1) and their cells.", "i:actor:Field,o:float:Coverage,o:int:Cells", true, n_cov, NULL);
    ok &= api->add_event(me, "On Weeds Spread", "Farm|Spraying", "Weeds took a patch of a field (the cells).", "o:actor:Field,o:float:Cells");
    ok &= api->add_event(me, "On Tank Empty", "Farm|Spraying", "A sprayer's tank ran dry.", "o:actor:Vehicle,o:float:Liters");
    ok &= api->add_component(me, WF, "Farm|Spraying", "A field where weeds spread: every Spread Seconds a Patch (cm) of its growing crop within Radius turns weedy.",
                             "float:Radius=2000,float:Spread Seconds=10,float:Patch=300");
    ok &= api->add_component(me, SP, "Farm|Spraying", "A sprayer: On, its Boom Width (cm, Boom Back behind the vehicle) sprays as it moves; Mode 0 herbicide, 1 lime; Tank liters at Rate liters a hectare.",
                             "bool:On=0,int:Mode=0,float:Boom Width=1200,float:Boom Back=300,float:Tank=3000,float:Tank Size=3000,float:Rate=150,float:Sprayed=0");
    ok &= api->add_tick(me, on_tick, NULL);
    return ok ? 0 : 2;
}
RE_PLUGIN_EXPORT void re_plugin_shutdown(void) {}
