// FarmBales (S8, notas-dev/plugins-genero.md; API v2): baling, round and square bales with physics, wrapping, stacking.
//  - a component, Baler, on a towed implement (its Content: VH_Baler): working and moving, its pickup (Pickup Width cm,
//    Pickup Ahead cm from the actor) gathers the swath it passes (windrow straw on the Ground Field's harvested cells: the straw a
//    harvester left, or mown grass), Yield kg a cell, into its chamber; full (Bale Mass kg), it drops a bale behind: Round
//    (a cylinder 150 cm across, lying) or Square (a 240 x 120 x 90 cm block), a rigid body of its mass that rolls and
//    stacks, tagged Bale.Straw (or Bale.Hay: Material 1) for the market (Farm: Economy's Sell Point buys bales);
//  - a component, Bale Wrapper, on an actor or a vehicle: the round bales within its Range wrapped in film (white; hay
//    turns to silage: Bale.Silage, worth more);
//  - nodes: Get Baler (Chamber kg, Bales made), Set Baler Working, Stack Bale (one bale lifted onto another), Count
//    Bales (by kind); events On Bale Made, On Bale Wrapped;
//  - a chunk in the progress saves (S8BL): the bales on the ground (made again on load where they lay).
#include <math.h>
#include <stdint.h>
#include <stdio.h>
#include <string.h>

#include "plugin_api.h"

static const RePluginApi* g_api;
#define BALER "Baler"
#define WRAP "Bale Wrapper"
#define MAXV 8
#define MAXB 256

typedef struct Bv { uint32_t id; bool have_last; float last[2]; } Bv;
typedef struct Bale { uint32_t id; uint8_t square, material; bool wrapped; } Bale; // material 0 straw, 1 hay, 2 silage
static Bv g_v[MAXV];
static uint32_t g_nv;
static Bale g_b[MAXB];
static uint32_t g_nb;
static const char* const TAG[3] = { "Bale.Straw", "Bale.Hay", "Bale.Silage" };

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
static Bv* bv(uint32_t id) {
    for (uint32_t i = 0; i < g_nv; i++)
        if (g_v[i].id == id) return &g_v[i];
    if (g_nv >= MAXV) return NULL;
    memset(&g_v[g_nv], 0, sizeof g_v[0]);
    g_v[g_nv].id = id;
    return &g_v[g_nv++];
}
static Bale* bale_of(uint32_t id) {
    for (uint32_t i = 0; i < g_nb; i++)
        if (g_b[i].id == id) return &g_b[i];
    return NULL;
}
static const float* bale_color(const Bale* b) {
    static const float straw[3] = { 0.72f, 0.58f, 0.28f }, hay[3] = { 0.45f, 0.5f, 0.22f }, film[3] = { 0.85f, 0.86f, 0.84f };
    return b->wrapped ? film : b->material == 1 ? hay : straw;
}
// a bale at a place: round lying across (its axis along y of yaw) or square; its mass; tagged by its material
static uint32_t bale_make(bool square, int material, bool wrapped, const float at[3], float yaw, float mass) {
    if (g_nb >= MAXB) return 0;
    Bale b = { 0, (uint8_t)square, (uint8_t)material, wrapped };
    float rot[3] = { 0.0f, yaw, square ? 0.0f : 90.0f }, sc[3];
    if (square) sc[0] = 2.4f, sc[1] = 1.2f, sc[2] = 0.9f;
    else sc[0] = 1.5f, sc[1] = 1.5f, sc[2] = 1.2f; // (the cylinder's axis turned level by its roll)
    char name[32];
    snprintf(name, sizeof name, "Bale_%u", g_nb + 1);
    b.id = g_api->actor_spawn(NULL, square ? RE_SHAPE_CUBE : RE_SHAPE_CYLINDER, at, rot, sc, bale_color(&b), mass, name);
    if (!b.id) return 0;
    g_api->actor_tag_set(b.id, TAG[material], true);
    g_b[g_nb++] = b;
    return b.id;
}

// --- the nodes ---
static void n_get(const RePluginValue* in, RePluginValue* out, void* user) {
    (void)user;
    uint32_t id = re_value_actor(&in[0]);
    out[0].v[0] = get_f(id, BALER, "Chamber", 0.0f), out[1].v[0] = get_f(id, BALER, "Bales Made", 0.0f);
}
static void n_work(const RePluginValue* in, RePluginValue* out, void* user) {
    (void)user, (void)out;
    set_f(re_value_actor(&in[0]), BALER, "Working", in[1].v[0] != 0.0f ? 1.0f : 0.0f);
}
static void n_stack(const RePluginValue* in, RePluginValue* out, void* user) {
    (void)user;
    uint32_t a = re_value_actor(&in[0]), b = re_value_actor(&in[1]);
    Bale* ba = bale_of(a);
    Bale* bb = bale_of(b);
    float p[3];
    bool ok = ba && bb && a != b && g_api->actor_location(b, p);
    if (ok) {
        float hb = bb->square ? 90.0f : 150.0f, ha = ba->square ? 90.0f : 150.0f;
        p[2] += (hb + ha) * 0.5f + 2.0f; // (set just on top: it settles there)
        float rot[3];
        if (g_api->actor_rotation(b, rot)) g_api->actor_set_rotation(a, rot);
        ok = g_api->actor_set_location(a, p);
    }
    out[0].v[0] = ok ? 1.0f : 0.0f;
}
static void n_count(const RePluginValue* in, RePluginValue* out, void* user) {
    (void)user;
    int kind = (int)lroundf(in[0].v[0]); // -1 any, 0 straw, 1 hay, 2 silage
    uint32_t n = 0;
    for (uint32_t i = 0; i < g_nb; i++)
        if (g_api->actor_valid(g_b[i].id) && (kind < 0 || g_b[i].material == kind)) n++;
    out[0].v[0] = (float)n;
}

static void on_tick(float dt, bool playing, void* user) {
    (void)user, (void)dt;
    if (!playing) {
        g_nv = g_nb = 0;
        return;
    }
    for (uint32_t i = 0; i < g_nb; i++) // (sold, gone: forgotten)
        if (!g_api->actor_valid(g_b[i].id)) g_b[i--] = g_b[--g_nb];
    uint32_t ids[MAXV], n = g_api->component_actors(BALER, ids, MAXV);
    for (uint32_t i = 0; i < n && i < MAXV; i++) {
        Bv* v = bv(ids[i]);
        float p[3], yaw = 0.0f;
        if (!v || !g_api->actor_location(v->id, p) || !g_api->actor_yaw(v->id, &yaw)) continue;
        float fx = cosf(yaw * 0.0174533f), fy = sinf(yaw * 0.0174533f), ahead = get_f(v->id, BALER, "Pickup Ahead", 60.0f);
        float px = p[0] + fx * ahead, py = p[1] + fy * ahead;
        if (get_f(v->id, BALER, "Working", 1.0f) == 0.0f || !v->have_last) {
            v->last[0] = px, v->last[1] = py, v->have_last = true;
            continue;
        }
        float dx = px - v->last[0], dy = py - v->last[1], len = sqrtf(dx * dx + dy * dy);
        if (len < 5.0f) continue;
        v->last[0] = px, v->last[1] = py;
        float mid[2] = { px - dx * 0.5f, py - dy * 0.5f }, dir[2] = { dx / len, dy / len };
        uint32_t cells = g_api->ground_brush(RE_GROUND_WINDROW, mid, dir, get_f(v->id, BALER, "Pickup Width", 200.0f), len + 1.0f, 1.0f, 1.0f);
        if (!cells) continue;
        float chamber = get_f(v->id, BALER, "Chamber", 0.0f) + (float)cells * get_f(v->id, BALER, "Yield", 1.5f);
        float mass = fmaxf(get_f(v->id, BALER, "Bale Mass", 300.0f), 20.0f);
        while (chamber >= mass) { // (full: a bale out of its back)
            float back = get_f(v->id, BALER, "Drop Behind", 220.0f);
            float at[3] = { p[0] - fx * back, p[1] - fy * back, p[2] + 40.0f };
            bool square = (int)lroundf(get_f(v->id, BALER, "Bale Kind", 0.0f)) == 1;
            uint32_t b = bale_make(square, (int)lroundf(get_f(v->id, BALER, "Material", 0.0f)) == 1 ? 1 : 0, false, at, yaw, mass);
            chamber -= mass;
            set_f(v->id, BALER, "Bales Made", get_f(v->id, BALER, "Bales Made", 0.0f) + 1.0f);
            RePluginValue ev[2];
            memset(ev, 0, sizeof ev);
            re_value_set_actor(&ev[0], v->id), re_value_set_actor(&ev[1], b);
            g_api->fire_event("On Bale Made", v->id, ev, 2);
        }
        set_f(v->id, BALER, "Chamber", chamber);
    }
    // the wrappers: the round bales near them in film (hay to silage)
    uint32_t wr[8], nw = g_api->component_actors(WRAP, wr, 8);
    for (uint32_t w = 0; w < nw && w < 8; w++) {
        float c[3];
        if (!g_api->actor_location(wr[w], c)) continue;
        float range = get_f(wr[w], WRAP, "Range", 300.0f);
        for (uint32_t i = 0; i < g_nb; i++) {
            Bale* b = &g_b[i];
            float bp[3];
            if (b->wrapped || b->square || !g_api->actor_location(b->id, bp) || hypotf(bp[0] - c[0], bp[1] - c[1]) > range) continue;
            g_api->actor_tag_set(b->id, TAG[b->material], false);
            b->wrapped = true;
            if (b->material == 1) b->material = 2;
            g_api->actor_tag_set(b->id, TAG[b->material], true);
            g_api->actor_set_color(b->id, bale_color(b));
            RePluginValue ev[2];
            memset(ev, 0, sizeof ev);
            re_value_set_actor(&ev[0], b->id);
            g_api->set_string(&ev[1], TAG[b->material] + 5);
            g_api->fire_event("On Bale Wrapped", b->id, ev, 2);
        }
    }
}

static uint32_t save_write(void* buf, uint32_t cap, void* user) {
    (void)user;
    uint32_t at = 4, k = 0;
    for (uint32_t i = 0; i < g_nb && at + 20 <= cap; i++) {
        float p[3], yaw = 0.0f;
        if (!g_api->actor_location(g_b[i].id, p)) continue;
        g_api->actor_yaw(g_b[i].id, &yaw);
        uint8_t* r = (uint8_t*)buf + at;
        r[0] = g_b[i].square, r[1] = g_b[i].material, r[2] = g_b[i].wrapped, r[3] = 0;
        memcpy(r + 4, p, 12), memcpy(r + 16, &yaw, 4);
        at += 20, k++;
    }
    if (cap < 4 || !k) return 0;
    memcpy(buf, &k, 4);
    return at;
}
static void save_read(const void* buf, uint32_t n, void* user) {
    (void)user;
    if (n < 4) return;
    for (uint32_t i = 0; i < g_nb; i++) g_api->actor_destroy(g_b[i].id);
    g_nb = 0;
    uint32_t k;
    memcpy(&k, buf, 4);
    for (uint32_t i = 0; i < k && 4 + (i + 1) * 20 <= n; i++) {
        const uint8_t* r = (const uint8_t*)buf + 4 + i * 20;
        float p[3], yaw;
        memcpy(p, r + 4, 12), memcpy(&yaw, r + 16, 4);
        bale_make(r[0] != 0, r[1] < 3 ? r[1] : 0, r[2] != 0, p, yaw, 300.0f);
    }
}

RE_PLUGIN_EXPORT int re_plugin_init(const RePluginApi* api) {
    g_api = api;
    if (api->version < 2 || api->size < sizeof(RePluginApi)) return 1; // (an engine without the actors made in play)
    const char* me = api->plugin;
    bool ok = api->add_function(me, "Get Baler", "Farm|Bales", "Baler's Chamber (kg gathered for the next bale) and the Bales it made.", "i:actor:Baler,o:float:Chamber,o:int:Bales", true, n_get, NULL);
    ok &= api->add_function(me, "Set Baler Working", "Farm|Bales", "Baler's pickup down (it gathers the swath) or up.", "i:actor:Baler,i:bool:Working", false, n_work, NULL);
    ok &= api->add_function(me, "Stack Bale", "Farm|Bales", "Bale lifted onto Onto (another bale): it settles on top.", "i:actor:Bale,i:actor:Onto,o:bool:Stacked", false, n_stack, NULL);
    ok &= api->add_function(me, "Count Bales", "Farm|Bales", "How many bales lie (Kind: -1 any, 0 straw, 1 hay, 2 silage).", "i:int:Kind,o:int:Count", true, n_count, NULL);
    ok &= api->add_event(me, "On Bale Made", "Farm|Bales", "Baler dropped Bale behind it.", "o:actor:Baler,o:actor:Bale");
    ok &= api->add_event(me, "On Bale Wrapped", "Farm|Bales", "Bale was wrapped in film (Kind: Straw, or Silage from hay).", "o:actor:Bale,o:string:Kind");
    ok &= api->add_component(me, BALER, "Farm|Bales",
                             "A baler (a towed implement: Content/VH_Baler): Working, its pickup (Pickup Width cm, Pickup Ahead cm) gathers the swath (Yield kg a cell) into its Chamber; at Bale Mass kg a bale drops Drop Behind cm back: Bale Kind 0 round, 1 square; Material 0 straw, 1 hay.",
                             "bool:Working=1,float:Pickup Width=200,float:Pickup Ahead=60,float:Yield=1.5,float:Bale Mass=300,int:Bale Kind=0,int:Material=0,float:Drop Behind=220,float:Chamber=0,int:Bales Made=0");
    ok &= api->add_component(me, WRAP, "Farm|Bales", "A bale wrapper: the round bales within Range (cm) wrapped in film (hay turns to silage).", "float:Range=300");
    ok &= api->add_tick(me, on_tick, NULL);
    ok &= api->add_save_chunk(me, "S8BL", save_write, save_read, NULL);
    return ok ? 0 : 2;
}
RE_PLUGIN_EXPORT void re_plugin_shutdown(void) {}
