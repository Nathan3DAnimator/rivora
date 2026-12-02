// FarmWearParts (S9, notas-dev/plugins-genero.md; API v2, N5's parts): each part wears by its use and its load.
//  - a component, Wear & Parts, on a vehicle: every frame each part's use since the last (the engine counts it: meters
//    rolled or dragged, hours running, kJ of work, its load now) turns into wear, its health down:
//      a wheel:   km / Wheel Life (km), times its load^1.3 (the weight on it over its share of the empty vehicle);
//      an engine: hours / Engine Life (h), times 0.4 + 0.8 x its load (the throttle at its speed);
//      a gearbox: the work through it over Gearbox Life hours at 80 kW;
//      a tool:    km dragged through the soil / Tool Life (km), times 0.5 + its load (the draft over a plow's);
//    all times Wear Rate (1 real, more to see it in a game's hour). Below Worn Below: On Part Worn; at 0 it breaks (the
//    engine's: a flat tire, a stalled engine, no drive, a tool that works no more): On Part Broken;
//  - nodes: Get Part (its Health, Broken, Off), Set Part Health, Get Worst Part;
//  - a chunk in the progress saves (S9WP): each vehicle's parts' health, by its actor's name.
// The swap, part by part (taken off, falling, a new one put on), is the engine's (N5) through Farm: Workshop.
#include <math.h>
#include <stdint.h>
#include <stdio.h>
#include <string.h>

#include "plugin_api.h"

static const RePluginApi* g_api;
#define COMP "Wear & Parts"
#define MAXV 32
#define MAXP 48

typedef struct Wv {
    uint32_t id;
    char name[64];
    uint32_t n;
    float last_m[MAXP], last_h[MAXP], last_kj[MAXP];
    uint8_t said[MAXP]; // 1 worn said, 2 broken said
} Wv;
static Wv g_v[MAXV];
static uint32_t g_nv;
static struct { char name[64]; uint32_t n; float hp[MAXP]; } g_pending[MAXV]; // (loaded before the vehicles play)
static uint32_t g_npending;

static float get_f(uint32_t id, const char* field, float fb) {
    RePluginValue v;
    memset(&v, 0, sizeof v);
    return g_api->component_get(id, COMP, field, &v) ? v.v[0] : fb;
}
static Wv* wv(uint32_t id) {
    for (uint32_t i = 0; i < g_nv; i++)
        if (g_v[i].id == id) return &g_v[i];
    if (g_nv >= MAXV || !id) return NULL;
    Wv* v = &g_v[g_nv++];
    memset(v, 0, sizeof *v);
    v->id = id;
    snprintf(v->name, sizeof v->name, "%s", g_api->actor_name(id));
    return v;
}
static void fire(const char* ev, uint32_t id, const char* part, float hp) {
    RePluginValue v[3];
    memset(v, 0, sizeof v);
    re_value_set_actor(&v[0], id);
    g_api->set_string(&v[1], part);
    v[2].v[0] = hp;
    g_api->fire_event(ev, id, v, 3);
}

// --- the nodes ---
static void n_get(const RePluginValue* in, RePluginValue* out, void* user) {
    (void)user;
    uint32_t id = re_value_actor(&in[0]);
    float s[8] = { 0 };
    int k = g_api->part_index(id, re_value_string(&in[1]));
    bool ok = k >= 0 && g_api->part_state(id, k, s);
    out[0].v[0] = ok ? s[1] : 0.0f, out[1].v[0] = ok ? s[3] : 0.0f, out[2].v[0] = ok ? s[2] : 0.0f;
}
static void n_set(const RePluginValue* in, RePluginValue* out, void* user) {
    (void)user, (void)out;
    uint32_t id = re_value_actor(&in[0]);
    int k = g_api->part_index(id, re_value_string(&in[1]));
    if (k < 0) return;
    g_api->part_set_health(id, k, in[2].v[0]);
    Wv* v = wv(id);
    if (v && k < MAXP) v->said[k] = 0;
}
static void n_worst(const RePluginValue* in, RePluginValue* out, void* user) {
    (void)user;
    uint32_t id = re_value_actor(&in[0]), n = g_api->part_count(id);
    int best = -1;
    float hp = 2.0f;
    for (uint32_t k = 0; k < n; k++) {
        float s[8];
        if (!g_api->part_state(id, (int)k, s) || s[2] != 0.0f) continue;
        int kind = (int)s[0];
        if (kind != RE_VPART_WHEEL && kind != RE_VPART_ENGINE && kind != RE_VPART_GEARBOX && kind != RE_VPART_TOOL) continue;
        if (s[1] < hp) hp = s[1], best = (int)k;
    }
    g_api->set_string(&out[0], best >= 0 ? g_api->part_name(id, best) : "");
    out[1].v[0] = best >= 0 ? hp : 1.0f;
}

static void on_tick(float dt, bool playing, void* user) {
    (void)user, (void)dt;
    if (!playing) {
        g_nv = 0;
        return;
    }
    uint32_t ids[MAXV], n = g_api->component_actors(COMP, ids, MAXV);
    for (uint32_t i = 0; i < n && i < MAXV; i++) {
        Wv* v = wv(ids[i]);
        uint32_t np = v ? g_api->part_count(v->id) : 0u;
        if (!np) continue;
        if (np > MAXP) np = MAXP;
        for (uint32_t q = 0; q < g_npending; q++) // (a save loaded before it played: its parts' health)
            if (!strncmp(g_pending[q].name, v->name, 64)) {
                for (uint32_t k = 0; k < np && k < g_pending[q].n; k++) g_api->part_set_health(v->id, (int)k, g_pending[q].hp[k]);
                g_pending[q] = g_pending[--g_npending];
                break;
            }
        float rate = get_f(v->id, "Wear Rate", 1.0f), worn = get_f(v->id, "Worn Below", 0.25f);
        float life_w = fmaxf(get_f(v->id, "Wheel Life", 800.0f), 0.01f), life_e = fmaxf(get_f(v->id, "Engine Life", 4000.0f), 0.001f);
        float life_g = fmaxf(get_f(v->id, "Gearbox Life", 6000.0f), 0.001f), life_t = fmaxf(get_f(v->id, "Tool Life", 300.0f), 0.01f);
        for (uint32_t k = 0; k < np; k++) {
            float s[8];
            if (!g_api->part_state(v->id, (int)k, s)) continue;
            // (its use since the last frame: from 0 again after a new part was put on)
            float dm = s[4] >= v->last_m[k] ? s[4] - v->last_m[k] : s[4], dh = s[6] >= v->last_h[k] ? s[6] - v->last_h[k] : s[6];
            float dkj = s[5] >= v->last_kj[k] ? s[5] - v->last_kj[k] : s[5];
            v->last_m[k] = s[4], v->last_h[k] = s[6], v->last_kj[k] = s[5];
            if (k >= v->n) v->n = k + 1;
            if (s[2] != 0.0f || s[1] <= 0.0f) continue; // (off, or broken already)
            float load = fminf(fmaxf(s[7], 0.0f), 4.0f), wear = 0.0f;
            switch ((int)s[0]) {
            case RE_VPART_WHEEL: wear = dm / (life_w * 1000.0f) * powf(fmaxf(load, 0.3f), 1.3f); break;
            case RE_VPART_ENGINE: wear = dh / life_e * (0.4f + 0.8f * load); break;
            case RE_VPART_GEARBOX: wear = dkj / (life_g * 3600.0f * 80.0f); break;
            case RE_VPART_TOOL: wear = dm / (life_t * 1000.0f) * (0.5f + load); break;
            default: break;
            }
            if (wear <= 0.0f) continue;
            float hp = fmaxf(s[1] - wear * rate, 0.0f);
            g_api->part_set_health(v->id, (int)k, hp);
            const char* name = g_api->part_name(v->id, (int)k);
            if (hp <= 0.0f && !(v->said[k] & 2)) v->said[k] |= 3, fire("On Part Broken", v->id, name, hp);
            else if (hp < worn && !(v->said[k] & 1)) v->said[k] |= 1, fire("On Part Worn", v->id, name, hp);
            if (hp >= worn) v->said[k] = 0;
        }
    }
}

// --- the progress saves: each vehicle's parts' health by its actor's name ---
static uint32_t save_write(void* buf, uint32_t cap, void* user) {
    (void)user;
    uint32_t at = 4, k = 0;
    for (uint32_t i = 0; i < g_nv; i++) {
        uint32_t np = g_api->part_count(g_v[i].id);
        if (np > MAXP) np = MAXP;
        if (!np || at + 68 + np * 4 > cap) continue;
        memcpy((char*)buf + at, g_v[i].name, 64), memcpy((char*)buf + at + 64, &np, 4);
        for (uint32_t p = 0; p < np; p++) {
            float s[8] = { 0 };
            g_api->part_state(g_v[i].id, (int)p, s);
            memcpy((char*)buf + at + 68 + p * 4, &s[1], 4);
        }
        at += 68 + np * 4, k++;
    }
    if (cap < 4 || !k) return 0;
    memcpy(buf, &k, 4);
    return at;
}
static void save_read(const void* buf, uint32_t n, void* user) {
    (void)user;
    if (n < 4) return;
    uint32_t k, at = 4;
    memcpy(&k, buf, 4);
    g_npending = 0;
    for (uint32_t i = 0; i < k && at + 68 <= n; i++) {
        uint32_t np;
        memcpy(&np, (const char*)buf + at + 64, 4);
        if (np > MAXP || at + 68 + np * 4 > n) break;
        if (g_npending < MAXV) {
            memcpy(g_pending[g_npending].name, (const char*)buf + at, 64);
            g_pending[g_npending].name[63] = 0, g_pending[g_npending].n = np;
            memcpy(g_pending[g_npending].hp, (const char*)buf + at + 68, np * 4);
            g_npending++;
        }
        at += 68 + np * 4;
    }
    g_nv = 0; // (their counters again from now)
}

RE_PLUGIN_EXPORT int re_plugin_init(const RePluginApi* api) {
    g_api = api;
    if (api->version < 2 || api->size < sizeof(RePluginApi)) return 1; // (an engine without the parts' life)
    const char* me = api->plugin;
    bool ok = api->add_function(me, "Get Part", "Farm|Wear & Parts", "Vehicle's part named Part: its Health (1 new, 0 broken), Broken and Off (taken off).",
                                "i:actor:Vehicle,i:string:Part,o:float:Health,o:bool:Broken,o:bool:Off", true, n_get, NULL);
    ok &= api->add_function(me, "Set Part Health", "Farm|Wear & Parts", "Vehicle's part named Part at Health (0-1; 0 breaks it, 1 like new).",
                            "i:actor:Vehicle,i:string:Part,i:float:Health", false, n_set, NULL);
    ok &= api->add_function(me, "Get Worst Part", "Farm|Wear & Parts", "Vehicle's most worn part on it (a wheel, the engine, the gearbox or a tool): its name and Health.",
                            "i:actor:Vehicle,o:string:Part,o:float:Health", true, n_worst, NULL);
    ok &= api->add_event(me, "On Part Worn", "Farm|Wear & Parts", "Vehicle's Part fell below its Worn Below health: time to change it.", "o:actor:Vehicle,o:string:Part,o:float:Health");
    ok &= api->add_event(me, "On Part Broken", "Farm|Wear & Parts", "Vehicle's Part broke (a flat tire, a stalled engine, no drive, a tool that works no more).",
                         "o:actor:Vehicle,o:string:Part,o:float:Health");
    ok &= api->add_component(me, COMP, "Farm|Wear & Parts",
                             "The vehicle's parts wear by their use and load: the tires by the km (Wheel Life) and the weight on them, the engine by its hours (Engine Life) and load, the gearbox by its work (Gearbox Life, h), the tools by the km in the soil (Tool Life); Wear Rate speeds it all; below Worn Below: On Part Worn; at 0 they break.",
                             "float:Wear Rate=1,float:Wheel Life=800,float:Engine Life=4000,float:Gearbox Life=6000,float:Tool Life=300,float:Worn Below=0.25");
    ok &= api->add_tick(me, on_tick, NULL);
    ok &= api->add_save_chunk(me, "S9WP", save_write, save_read, NULL);
    return ok ? 0 : 2;
}
RE_PLUGIN_EXPORT void re_plugin_shutdown(void) {}
