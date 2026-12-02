// FarmTillage (S3, notas-dev/plugins-genero.md; API v2): the tillage and seeding tools. The engine does their work in
// the soil (vehicle.h N4: a Tool's draft and its Ground Op on the Ground Field as it goes: a plow plows, a harrow
// harrows, a seeder sows, a sprayer fertilizes over the ground); this plugin adds what they spend:
//  - a component, Implement Supply, on an implement: seed and fertilizer in its tanks, spent by the area it works (its
//    Working Width x the ground it covers working) at its rates (kg/ha, l/ha); empty, its tools stop writing the field
//    (they only pull) until refilled; the area worked (ha);
//  - nodes: Refill Implement, Get Implement Supply, Set Implement Ground Op;
//  - events: On Supply Empty, On Implement Working (it started or stopped working);
//  - a chunk in the progress saves (S3SP): each implement's tanks and area, by its actor's name.
// Its Content: VH_Plow (three moldboards, 120 cm), VH_DiskHarrow (3 m), VH_Seeder (3 m), VH_Sprayer (12 m boom).
#include <math.h>
#include <stdint.h>
#include <stdio.h>
#include <string.h>

#include "plugin_api.h"

static const RePluginApi* g_api;
#define COMP "Implement Supply"
#define MAXI 64

typedef struct Imp { uint32_t id; bool working, empty; } Imp;
static Imp g_i[MAXI];
static uint32_t g_ni;

static Imp* imp(uint32_t id) {
    for (uint32_t i = 0; i < g_ni; i++)
        if (g_i[i].id == id) return &g_i[i];
    if (g_ni >= MAXI || !id) return NULL;
    Imp* p = &g_i[g_ni++];
    memset(p, 0, sizeof *p), p->id = id;
    return p;
}
static float get(uint32_t id, const char* field) {
    RePluginValue v;
    memset(&v, 0, sizeof v);
    g_api->component_get(id, COMP, field, &v);
    return v.v[0];
}
static void set(uint32_t id, const char* field, float x) {
    RePluginValue v;
    memset(&v, 0, sizeof v), v.v[0] = x;
    g_api->component_set(id, COMP, field, &v);
}
static void fire(const char* ev, uint32_t id, const char* supply, int working) {
    RePluginValue v[2];
    memset(v, 0, sizeof v);
    re_value_set_actor(&v[0], id);
    if (supply) g_api->set_string(&v[1], supply);
    else v[1].v[0] = (float)working;
    g_api->fire_event(ev, id, v, 2);
}
// the supply it needs and has run out of ("": none out)
static const char* out_of(uint32_t id) {
    if (get(id, "Seed Rate") > 0.0f && get(id, "Seed") <= 0.0f) return "Seed";
    if (get(id, "Fertilizer Rate") > 0.0f && get(id, "Fertilizer") <= 0.0f) return "Fertilizer";
    return "";
}

// --- the nodes ---
// Implement, Supply ("Seed", "Fertilizer"), Amount -> Level (what it holds now, up to its capacity)
static void n_refill(const RePluginValue* in, RePluginValue* out, void* u) {
    (void)u;
    uint32_t id = re_value_actor(&in[0]);
    const char* s = re_value_string(&in[1]);
    bool seed = !strcmp(s, "Seed") || !strcmp(s, "seed");
    const char* f = seed ? "Seed" : "Fertilizer";
    float cap = get(id, seed ? "Seed Capacity" : "Fertilizer Capacity"), lv = get(id, f) + fmaxf(in[2].v[0], 0.0f);
    lv = cap > 0.0f && lv > cap ? cap : lv;
    set(id, f, lv);
    out[0].v[0] = lv;
    Imp* p = imp(id);
    if (p && p->empty && !out_of(id)[0]) p->empty = false, g_api->vehicle_set_tool_op(id, -2); // (its tools write again)
}
// Implement -> Seed (kg), Fertilizer (l), Worked Area (ha), Working
static void n_supply(const RePluginValue* in, RePluginValue* out, void* u) {
    (void)u;
    uint32_t id = re_value_actor(&in[0]);
    Imp* p = imp(id);
    out[0].v[0] = get(id, "Seed"), out[1].v[0] = get(id, "Fertilizer"), out[2].v[0] = get(id, "Worked Area"), out[3].v[0] = p && p->working ? 1.0f : 0.0f;
}
static void n_op(const RePluginValue* in, RePluginValue* out, void* u) { (void)out, (void)u, g_api->vehicle_set_tool_op(re_value_actor(&in[0]), (int)in[1].v[0]); }

// --- each frame: what the working implements spend ---
static void on_tick(float dt, bool playing, void* user) {
    (void)user;
    if (!playing) {
        g_ni = 0;
        return;
    }
    uint32_t ids[MAXI];
    uint32_t n = g_api->component_actors(COMP, ids, MAXI);
    for (uint32_t i = 0; i < n && i < MAXI; i++) {
        uint32_t id = ids[i];
        Imp* p = imp(id);
        float hs[8], ts[8], tower_hs[8];
        if (!p || !g_api->vehicle_hitch_state(id, hs)) continue;
        uint32_t tw = 0;
        memcpy(&tw, &hs[0], 4);
        bool sprays = get(id, "Fertilizer Rate") > 0.0f && get(id, "Seed Rate") <= 0.0f;
        // working: towed, moving, its tools in the ground (a sprayer: its tower's lift down)
        bool working = tw && g_api->vehicle_state(tw, ts) && fabsf(ts[0]) > 0.5f &&
                       (hs[4] > 1.0f || (sprays && g_api->vehicle_hitch_state(tw, tower_hs) && tower_hs[1] < 0.3f));
        if (working != p->working) p->working = working, fire("On Implement Working", id, NULL, working ? 1 : 0);
        if (!working || p->empty) continue;
        float ha = fabsf(ts[0]) / 3.6f * dt * get(id, "Working Width") * 0.01f / 10000.0f; // (m/s x s x m: m2)
        set(id, "Worked Area", get(id, "Worked Area") + ha);
        if (get(id, "Seed Rate") > 0.0f) set(id, "Seed", fmaxf(get(id, "Seed") - get(id, "Seed Rate") * ha, 0.0f));
        if (get(id, "Fertilizer Rate") > 0.0f) set(id, "Fertilizer", fmaxf(get(id, "Fertilizer") - get(id, "Fertilizer Rate") * ha, 0.0f));
        const char* o = out_of(id);
        if (o[0]) { // (out: its tools only pull now, the field is not sown / fertilized past here)
            p->empty = true;
            g_api->vehicle_set_tool_op(id, -1);
            fire("On Supply Empty", id, o, 0);
        }
    }
}

// --- the progress saves: each implement's tanks and area by its actor's name ---
static uint32_t save_write(void* buf, uint32_t cap, void* user) {
    (void)user;
    uint32_t ids[MAXI], n = g_api->component_actors(COMP, ids, MAXI), at = 4, k = 0;
    for (uint32_t i = 0; i < n && i < MAXI && at + 76 <= cap; i++, k++) {
        char nm[64] = { 0 };
        snprintf(nm, sizeof nm, "%s", g_api->actor_name(ids[i]));
        float v[3] = { get(ids[i], "Seed"), get(ids[i], "Fertilizer"), get(ids[i], "Worked Area") };
        memcpy((char*)buf + at, nm, 64), memcpy((char*)buf + at + 64, v, 12);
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
    uint32_t ids[MAXI], na = g_api->component_actors(COMP, ids, MAXI);
    for (uint32_t i = 0; i < k && 4 + (i + 1) * 76 <= n; i++) {
        const char* rec = (const char*)buf + 4 + i * 76;
        float v[3];
        memcpy(v, rec + 64, 12);
        for (uint32_t j = 0; j < na && j < MAXI; j++)
            if (!strncmp(g_api->actor_name(ids[j]), rec, 64)) set(ids[j], "Seed", v[0]), set(ids[j], "Fertilizer", v[1]), set(ids[j], "Worked Area", v[2]);
    }
}

RE_PLUGIN_EXPORT int re_plugin_init(const RePluginApi* api) {
    g_api = api;
    if (api->version < 2 || api->size < sizeof(RePluginApi)) return 1; // (an engine without the farm's API)
    const char* me = api->plugin;
    bool ok = api->add_function(me, "Refill Implement", "Farm|Tillage", "Puts Amount of Supply (\"Seed\" kg or \"Fertilizer\" l) in Implement's tanks, up to their capacity; out of it before, its tools work again. Level: what it holds now.",
                                "i:actor:Implement,i:string:Supply,i:float:Amount,o:float:Level", false, n_refill, NULL);
    ok &= api->add_function(me, "Get Implement Supply", "Farm|Tillage", "Implement's Seed (kg) and Fertilizer (l) left, the Worked Area (ha) and whether it is Working now.",
                            "i:actor:Implement,o:float:Seed,o:float:Fertilizer,o:float:Worked Area,o:bool:Working", true, n_supply, NULL);
    ok &= api->add_function(me, "Set Implement Ground Op", "Farm|Tillage", "What Implement's tools do to the soil now (0 Plow, 1 Harrow, 2 Sow, 7 Fertilize...; -1 nothing: they only pull; -2 the asset's).",
                            "i:actor:Implement,i:int:Ground Op", false, n_op, NULL);
    ok &= api->add_event(me, "On Supply Empty", "Farm|Tillage", "Implement ran out of Supply (Seed, Fertilizer): its tools stop writing the field until Refill Implement.", "o:actor:Implement,o:string:Supply");
    ok &= api->add_event(me, "On Implement Working", "Farm|Tillage", "Implement started (Working) or stopped working the ground.", "o:actor:Implement,o:bool:Working");
    ok &= api->add_component(me, "Implement Supply", "Farm|Tillage", "On an implement: Seed (kg) and Fertilizer (l) in its tanks, spent at Seed Rate (kg/ha) and Fertilizer Rate (l/ha) over the area it works (Working Width cm); Worked Area (ha) adds up.",
                             "float:Seed=500,float:Seed Capacity=500,float:Seed Rate=0,float:Fertilizer=0,float:Fertilizer Capacity=1000,float:Fertilizer Rate=0,float:Working Width=300,float:Worked Area=0");
    ok &= api->add_tick(me, on_tick, NULL);
    ok &= api->add_save_chunk(me, "S3SP", save_write, save_read, NULL);
    return ok ? 0 : 2;
}
RE_PLUGIN_EXPORT void re_plugin_shutdown(void) {}
