// FarmLand (S14, notas-dev/plugins-genero.md; API v2): land for sale and its borders.
//  - a component, Land Plot, on an actor in a plot's middle (Width x Length cm): its Price, Owned; its borders shown on
//    the ground (Show Borders: a line around it, green when the farm's, orange for sale: seen only, nothing collides);
//    Work Only Owned: a tool (a plow, a seeder) on land for sale only pulls, it works no soil;
//  - nodes: Buy Land (its price from Farm: Economy's Money; free without it), Sell Land (back at Sell Back %), Is Land
//    Owned (a point: owned, and its plot), Get Land; events On Land Bought, On Land Sold;
//  - a chunk in the progress saves (S14L): which plots are owned, by their actors' names.
#include <math.h>
#include <stdint.h>
#include <stdio.h>
#include <string.h>

#include "plugin_api.h"

static const RePluginApi* g_api;
#define COMP "Land Plot"
#define MAXL 32

typedef struct Plot { uint32_t id, border[4]; int shown; } Plot; // shown: -1 none, 0 for sale, 1 owned
static Plot g_l[MAXL];
static uint32_t g_nl;
static uint32_t g_off[32]; // the vehicles whose tools it stopped
static uint32_t g_noff;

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
// the farm's money (Farm: Economy): a cost paid (false: not enough); none: free
static bool pay(float amount) {
    uint32_t e[1];
    if (!g_api->component_actors("Farm Economy", e, 1)) return true;
    RePluginValue v;
    memset(&v, 0, sizeof v);
    g_api->component_get(e[0], "Farm Economy", "Money", &v);
    if (amount > 0.0f && v.v[0] < amount) return false;
    v.v[0] -= amount;
    g_api->component_set(e[0], "Farm Economy", "Money", &v);
    return true;
}
static Plot* plot(uint32_t id) {
    for (uint32_t i = 0; i < g_nl; i++)
        if (g_l[i].id == id) return &g_l[i];
    if (g_nl >= MAXL || !id) return NULL;
    Plot* p = &g_l[g_nl++];
    memset(p, 0, sizeof *p);
    p->id = id, p->shown = -1;
    return p;
}
static bool inside(uint32_t id, float x, float y) {
    float c[3];
    if (!g_api->actor_location(id, c)) return false;
    return fabsf(x - c[0]) <= get_f(id, "Width", 10000.0f) * 0.5f && fabsf(y - c[1]) <= get_f(id, "Length", 10000.0f) * 0.5f;
}
// the plot a point is in (0: none)
static uint32_t plot_at(float x, float y) {
    uint32_t ids[MAXL], n = g_api->component_actors(COMP, ids, MAXL);
    for (uint32_t i = 0; i < n && i < MAXL; i++)
        if (inside(ids[i], x, y)) return ids[i];
    return 0u;
}
static void fire(const char* ev, uint32_t id, float price) {
    RePluginValue v[2];
    memset(v, 0, sizeof v);
    re_value_set_actor(&v[0], id);
    v[1].v[0] = price;
    g_api->fire_event(ev, id, v, 2);
}
static bool buy(uint32_t id) {
    if (!g_api->actor_valid(id) || get_f(id, "Owned", 0.0f) != 0.0f) return false;
    float price = get_f(id, "Price", 50000.0f);
    if (!pay(price)) return false;
    set_f(id, "Owned", 1.0f), fire("On Land Bought", id, price);
    return true;
}
static bool sell(uint32_t id) {
    if (!g_api->actor_valid(id) || get_f(id, "Owned", 0.0f) == 0.0f) return false;
    float back = get_f(id, "Price", 50000.0f) * get_f(id, "Sell Back", 90.0f) / 100.0f;
    pay(-back), set_f(id, "Owned", 0.0f), fire("On Land Sold", id, back);
    return true;
}

// --- the nodes ---
static void n_buy(const RePluginValue* in, RePluginValue* out, void* user) { (void)user; out[0].v[0] = buy(re_value_actor(&in[0])) ? 1.0f : 0.0f; }
static void n_sell(const RePluginValue* in, RePluginValue* out, void* user) { (void)user; out[0].v[0] = sell(re_value_actor(&in[0])) ? 1.0f : 0.0f; }
static void n_owned(const RePluginValue* in, RePluginValue* out, void* user) {
    (void)user;
    uint32_t p = plot_at(in[0].v[0], in[0].v[1]);
    out[0].v[0] = !p || get_f(p, "Owned", 0.0f) != 0.0f ? 1.0f : 0.0f; // (outside every plot: free land)
    re_value_set_actor(&out[1], p);
}
static void n_get(const RePluginValue* in, RePluginValue* out, void* user) {
    (void)user;
    uint32_t p = re_value_actor(&in[0]);
    out[0].v[0] = get_f(p, "Price", 0.0f), out[1].v[0] = get_f(p, "Owned", 0.0f);
    out[2].v[0] = get_f(p, "Width", 0.0f) * get_f(p, "Length", 0.0f) / 1.0e8f; // (ha)
}

// its border: four thin lines on the ground, recolored when it changes hands
static void borders(Plot* p) {
    float c[3];
    bool show = get_f(p->id, "Show Borders", 1.0f) != 0.0f;
    int owned = get_f(p->id, "Owned", 0.0f) != 0.0f ? 1 : 0;
    if (!g_api->actor_location(p->id, c)) return;
    if (!show) {
        for (int k = 0; k < 4; k++)
            if (p->border[k]) g_api->actor_destroy(p->border[k]), p->border[k] = 0;
        p->shown = -1;
        return;
    }
    const float green[3] = { 0.1f, 0.7f, 0.15f }, orange[3] = { 0.95f, 0.45f, 0.05f };
    if (p->shown == owned && p->border[0] && g_api->actor_valid(p->border[0])) return;
    float hw = get_f(p->id, "Width", 10000.0f) * 0.5f, hl = get_f(p->id, "Length", 10000.0f) * 0.5f;
    for (int k = 0; k < 4; k++) {
        if (p->border[k] && g_api->actor_valid(p->border[k])) {
            g_api->actor_set_color(p->border[k], owned ? green : orange);
            continue;
        }
        float s[3], at[3];
        bool along_x = k < 2;
        at[0] = c[0] + (along_x ? 0.0f : (k == 2 ? -hw : hw)), at[1] = c[1] + (along_x ? (k == 0 ? -hl : hl) : 0.0f);
        at[2] = c[2] + 8.0f; // (the plot's actor stands on the ground)
        s[0] = along_x ? hw * 2.0f / 100.0f : 0.25f, s[1] = along_x ? 0.25f : hl * 2.0f / 100.0f, s[2] = 0.12f;
        char name[64];
        snprintf(name, sizeof name, "%s_Border%d", g_api->actor_name(p->id), k);
        p->border[k] = g_api->actor_spawn(NULL, RE_SHAPE_CUBE, at, NULL, s, owned ? green : orange, -1.0f, name);
    }
    p->shown = owned;
}

static void on_tick(float dt, bool playing, void* user) {
    (void)user, (void)dt;
    if (!playing) {
        g_nl = g_noff = 0;
        return;
    }
    uint32_t ids[MAXL], n = g_api->component_actors(COMP, ids, MAXL);
    for (uint32_t i = 0; i < n && i < MAXL; i++) {
        Plot* p = plot(ids[i]);
        if (p) borders(p);
    }
    // the tools on land for sale: only pulling (their ground op off); back to theirs once off it
    uint32_t vs[32], nv = g_api->vehicles_list(vs, 32);
    for (uint32_t k = 0; k < nv && k < 32; k++) {
        float hp[3];
        bool tools = false;
        uint32_t np = g_api->part_count(vs[k]);
        for (uint32_t q = 0; q < np && !tools; q++) {
            float s[8];
            tools = g_api->part_state(vs[k], (int)q, s) && (int)s[0] == RE_VPART_TOOL;
        }
        if (!tools || !g_api->actor_location(vs[k], hp)) continue;
        uint32_t pl = plot_at(hp[0], hp[1]);
        bool barred = pl && get_f(pl, "Owned", 0.0f) == 0.0f && get_f(pl, "Work Only Owned", 1.0f) != 0.0f;
        bool was = false;
        uint32_t w = 0;
        for (; w < g_noff; w++)
            if (g_off[w] == vs[k]) { was = true; break; }
        if (barred && !was && g_noff < 32) g_api->vehicle_set_tool_op(vs[k], -1), g_off[g_noff++] = vs[k];
        else if (!barred && was) g_api->vehicle_set_tool_op(vs[k], -2), g_off[w] = g_off[--g_noff];
    }
}

static uint32_t save_write(void* buf, uint32_t cap, void* user) {
    (void)user;
    uint32_t ids[MAXL], n = g_api->component_actors(COMP, ids, MAXL), at = 4, k = 0;
    for (uint32_t i = 0; i < n && i < MAXL && at + 65 <= cap; i++, k++) {
        memset((char*)buf + at, 0, 64);
        snprintf((char*)buf + at, 64, "%s", g_api->actor_name(ids[i]));
        ((uint8_t*)buf)[at + 64] = get_f(ids[i], "Owned", 0.0f) != 0.0f;
        at += 65;
    }
    if (cap < 4 || !k) return 0;
    memcpy(buf, &k, 4);
    return at;
}
static void save_read(const void* buf, uint32_t n, void* user) {
    (void)user;
    if (n < 4) return;
    uint32_t k, ids[MAXL], na = g_api->component_actors(COMP, ids, MAXL);
    memcpy(&k, buf, 4);
    for (uint32_t i = 0; i < k && 4 + (i + 1) * 65 <= n; i++) {
        const char* rec = (const char*)buf + 4 + i * 65;
        for (uint32_t j = 0; j < na && j < MAXL; j++)
            if (!strncmp(g_api->actor_name(ids[j]), rec, 64)) set_f(ids[j], "Owned", rec[64] ? 1.0f : 0.0f);
    }
}

RE_PLUGIN_EXPORT int re_plugin_init(const RePluginApi* api) {
    g_api = api;
    if (api->version < 2 || api->size < sizeof(RePluginApi)) return 1; // (an engine without the actors made in play)
    const char* me = api->plugin;
    bool ok = api->add_function(me, "Buy Land", "Farm|Land", "Plot bought for its Price from the farm's Money (Bought false: not enough, or already the farm's).", "i:actor:Plot,o:bool:Bought", false, n_buy, NULL);
    ok &= api->add_function(me, "Sell Land", "Farm|Land", "Plot sold back at its Sell Back percent.", "i:actor:Plot,o:bool:Sold", false, n_sell, NULL);
    ok &= api->add_function(me, "Is Land Owned", "Farm|Land", "Whether the land at Location is the farm's (outside every plot: yes) and the Plot it is in.",
                            "i:vector:Location,o:bool:Owned,o:actor:Plot", true, n_owned, NULL);
    ok &= api->add_function(me, "Get Land", "Farm|Land", "Plot's Price, Owned and Area (ha).", "i:actor:Plot,o:float:Price,o:bool:Owned,o:float:Area", true, n_get, NULL);
    ok &= api->add_event(me, "On Land Bought", "Farm|Land", "Plot became the farm's for Price.", "o:actor:Plot,o:float:Price");
    ok &= api->add_event(me, "On Land Sold", "Farm|Land", "Plot was sold for Price.", "o:actor:Plot,o:float:Price");
    ok &= api->add_component(me, COMP, "Farm|Land",
                             "A plot of land (Width x Length cm around the actor): its Price, Owned, Sell Back %; its borders on the ground (green: the farm's, orange: for sale); Work Only Owned: tools on it work the soil only once it is the farm's.",
                             "float:Width=10000,float:Length=10000,float:Price=50000,bool:Owned=0,float:Sell Back=90,bool:Show Borders=1,bool:Work Only Owned=1");
    ok &= api->add_tick(me, on_tick, NULL);
    ok &= api->add_save_chunk(me, "S14L", save_write, save_read, NULL);
    return ok ? 0 : 2;
}
RE_PLUGIN_EXPORT void re_plugin_shutdown(void) {}
