// FarmPlaceables (S15, notas-dev/plugins-genero.md; API v2): sheds, silos and stables built in play on a grid, for a cost.
//  - the buildings (Content/Placeables.txt): "item <name> <cost> <width> <length>" then its pieces, "box|cyl|cone dx dy dz
//    sx sy sz r g b" (cm from its middle, the shape's scale; a color), each a standing, blocking actor;
//  - a component, Build Area, on an actor: its Grid (cm: where it may stand, snapped; its yaw by 90 degrees), the land
//    it needs (Owned Land Only: inside a plot the farm owns, Farm: Land), the cost from the farm's Money (Farm: Economy;
//    free without it), never over another building; Remove gives Refund % back;
//  - nodes: Can Place (and why not), Place Building, Remove Building, Get Building Count; events On Built, On Removed;
//  - a chunk in the progress saves (S15P): what stands where (built again on load).
#include <math.h>
#include <stdint.h>
#include <stdio.h>
#include <string.h>

#include "plugin_api.h"

static const RePluginApi* g_api;
static char g_me[64]; // (its name: the API's plugin field is the one loading now, valid during the init only)
#define AREA "Build Area"
#define MAXI 16
#define MAXPIECE 24
#define MAXB 48

typedef struct Piece { int shape; float d[3], s[3], c[3]; } Piece;
typedef struct Item { char name[32]; float cost, w, l; Piece p[MAXPIECE]; uint32_t np; } Item;
typedef struct Built { int item; float x, y, yaw; uint32_t act[MAXPIECE]; uint32_t n; } Built;
static Item g_it[MAXI];
static uint32_t g_ni;
static Built g_b[MAXB];
static uint32_t g_nb;
static bool g_loaded;

static float get_f(uint32_t id, const char* field, float fb) {
    RePluginValue v;
    memset(&v, 0, sizeof v);
    return g_api->component_get(id, AREA, field, &v) ? v.v[0] : fb;
}
static bool pay(float amount, bool dry) {
    uint32_t e[1];
    if (!g_api->component_actors("Farm Economy", e, 1)) return true;
    RePluginValue v;
    memset(&v, 0, sizeof v);
    g_api->component_get(e[0], "Farm Economy", "Money", &v);
    if (amount > 0.0f && v.v[0] < amount) return false;
    if (!dry) v.v[0] -= amount, g_api->component_set(e[0], "Farm Economy", "Money", &v);
    return true;
}
static void load(void) {
    if (g_loaded) return;
    g_loaded = true, g_ni = 0;
    char path[1200], line[256];
    snprintf(path, sizeof path, "%s/Placeables.txt", g_api->content_dir(g_me));
    FILE* f = fopen(path, "rb");
    Item* cur = NULL;
    while (f && fgets(line, sizeof line, f)) {
        char kw[16];
        if (line[0] == '#' || sscanf(line, "%15s", kw) != 1) continue;
        if (!strcmp(kw, "item") && g_ni < MAXI) {
            cur = &g_it[g_ni];
            memset(cur, 0, sizeof *cur);
            if (sscanf(line, "item %31s %f %f %f", cur->name, &cur->cost, &cur->w, &cur->l) == 4) g_ni++;
            else cur = NULL;
            continue;
        }
        Piece p;
        int shape = !strcmp(kw, "box") ? RE_SHAPE_CUBE : !strcmp(kw, "cyl") ? RE_SHAPE_CYLINDER : !strcmp(kw, "cone") ? RE_SHAPE_CONE : -1;
        if (!cur || shape < 0 || cur->np >= MAXPIECE) continue;
        if (sscanf(line, "%*s %f %f %f %f %f %f %f %f %f", &p.d[0], &p.d[1], &p.d[2], &p.s[0], &p.s[1], &p.s[2], &p.c[0], &p.c[1], &p.c[2]) == 9) p.shape = shape, cur->p[cur->np++] = p;
    }
    if (f) fclose(f);
}
static int item_named(const char* name) {
    load();
    for (uint32_t i = 0; i < g_ni; i++)
        if (!strcmp(g_it[i].name, name)) return (int)i;
    return -1;
}
static uint32_t area(void) {
    uint32_t a[1];
    return g_api->component_actors(AREA, a, 1) ? a[0] : 0u;
}
// snapped to the grid, the yaw by 90 degrees
static void snap(float* x, float* y, float* yaw) {
    uint32_t a = area();
    float g = a ? fmaxf(get_f(a, "Grid", 100.0f), 1.0f) : 100.0f;
    *x = roundf(*x / g) * g, *y = roundf(*y / g) * g, *yaw = roundf(*yaw / 90.0f) * 90.0f;
}
static void extent(const Item* it, float yaw, float* hx, float* hy) {
    bool turned = ((int)lroundf(yaw / 90.0f) & 1) != 0;
    *hx = (turned ? it->l : it->w) * 0.5f, *hy = (turned ? it->w : it->l) * 0.5f;
}
// owned there (Farm: Land's plots: outside every plot free land)
static bool land_ok(float x, float y) {
    uint32_t a = area();
    if (!a || get_f(a, "Owned Land Only", 1.0f) == 0.0f) return true;
    uint32_t pl[32], n = g_api->component_actors("Land Plot", pl, 32);
    for (uint32_t i = 0; i < n && i < 32; i++) {
        float c[3];
        RePluginValue w, l, o;
        memset(&w, 0, sizeof w), memset(&l, 0, sizeof l), memset(&o, 0, sizeof o);
        if (!g_api->actor_location(pl[i], c)) continue;
        g_api->component_get(pl[i], "Land Plot", "Width", &w), g_api->component_get(pl[i], "Land Plot", "Length", &l), g_api->component_get(pl[i], "Land Plot", "Owned", &o);
        if (fabsf(x - c[0]) <= w.v[0] * 0.5f && fabsf(y - c[1]) <= l.v[0] * 0.5f) return o.v[0] != 0.0f;
    }
    return true;
}
// whether it may stand there: "" yes, else why not
static const char* can_place(int it, float x, float y, float yaw) {
    if (it < 0) return "No such building";
    float hx, hy;
    extent(&g_it[it], yaw, &hx, &hy);
    if (!land_ok(x - hx, y - hy) || !land_ok(x + hx, y + hy) || !land_ok(x - hx, y + hy) || !land_ok(x + hx, y - hy)) return "Not the farm's land";
    for (uint32_t i = 0; i < g_nb; i++) {
        float bx, by;
        extent(&g_it[g_b[i].item], g_b[i].yaw, &bx, &by);
        if (fabsf(x - g_b[i].x) < hx + bx && fabsf(y - g_b[i].y) < hy + by) return "Over another building";
    }
    if (!pay(g_it[it].cost, true)) return "Not enough money";
    return "";
}
static int place(int it, float x, float y, float yaw, bool paid) {
    if (g_nb >= MAXB || (!paid && can_place(it, x, y, yaw)[0])) return -1;
    if (!paid) pay(g_it[it].cost, false);
    Built* b = &g_b[g_nb];
    memset(b, 0, sizeof *b);
    b->item = it, b->x = x, b->y = y, b->yaw = yaw;
    float cy = cosf(yaw * 0.0174533f), sy = sinf(yaw * 0.0174533f), z = 0.0f;
    uint32_t a = area();
    float ac[3];
    if (a && g_api->actor_location(a, ac)) z = ac[2];
    for (uint32_t k = 0; k < g_it[it].np; k++) {
        const Piece* p = &g_it[it].p[k];
        float at[3] = { x + cy * p->d[0] - sy * p->d[1], y + sy * p->d[0] + cy * p->d[1], z + p->d[2] }, rot[3] = { 0.0f, yaw, 0.0f };
        char name[64];
        snprintf(name, sizeof name, "%s_%u_%u", g_it[it].name, g_nb, k);
        b->act[b->n++] = g_api->actor_spawn(NULL, p->shape, at, rot, p->s, p->c, 0.0f, name);
    }
    RePluginValue v[3];
    memset(v, 0, sizeof v);
    v[0].v[0] = (float)g_nb;
    g_api->set_string(&v[1], g_it[it].name);
    v[2].v[0] = paid ? 0.0f : g_it[it].cost;
    g_api->fire_event("On Built", 0u, v, 3);
    return (int)g_nb++;
}
static bool remove_b(int i, bool refund) {
    if (i < 0 || (uint32_t)i >= g_nb) return false;
    for (uint32_t k = 0; k < g_b[i].n; k++)
        if (g_b[i].act[k]) g_api->actor_destroy(g_b[i].act[k]);
    uint32_t a = area();
    float back = g_it[g_b[i].item].cost * (a ? get_f(a, "Refund", 50.0f) : 50.0f) / 100.0f;
    if (refund) pay(-back, false);
    else back = 0.0f;
    RePluginValue v[2];
    memset(v, 0, sizeof v);
    g_api->set_string(&v[0], g_it[g_b[i].item].name);
    v[1].v[0] = back;
    g_api->fire_event("On Removed", 0u, v, 2);
    g_b[i] = g_b[--g_nb];
    return true;
}

// --- the nodes ---
static void n_can(const RePluginValue* in, RePluginValue* out, void* user) {
    (void)user;
    float x = in[1].v[0], y = in[1].v[1], yaw = in[2].v[0];
    snap(&x, &y, &yaw);
    const char* why = can_place(item_named(re_value_string(&in[0])), x, y, yaw);
    out[0].v[0] = why[0] ? 0.0f : 1.0f;
    g_api->set_string(&out[1], why);
}
static void n_place(const RePluginValue* in, RePluginValue* out, void* user) {
    (void)user;
    float x = in[1].v[0], y = in[1].v[1], yaw = in[2].v[0];
    snap(&x, &y, &yaw);
    int b = place(item_named(re_value_string(&in[0])), x, y, yaw, false);
    out[0].v[0] = (float)b, out[1].v[0] = b >= 0 ? 1.0f : 0.0f;
}
static void n_remove(const RePluginValue* in, RePluginValue* out, void* user) { (void)user; out[0].v[0] = remove_b((int)lroundf(in[0].v[0]), true) ? 1.0f : 0.0f; }
static void n_count(const RePluginValue* in, RePluginValue* out, void* user) { (void)user, (void)in; out[0].v[0] = (float)g_nb; }

static void on_tick(float dt, bool playing, void* user) {
    (void)user, (void)dt;
    if (!playing) g_nb = 0, g_loaded = false; // (the buildings were the Play's: its snapshot takes them away)
}

static uint32_t save_write(void* buf, uint32_t cap, void* user) {
    (void)user;
    uint32_t need = 4 + g_nb * 44;
    if (!g_nb || cap < need) return 0;
    memcpy(buf, &g_nb, 4);
    for (uint32_t i = 0; i < g_nb; i++) {
        char* r = (char*)buf + 4 + i * 44;
        memset(r, 0, 32);
        snprintf(r, 32, "%s", g_it[g_b[i].item].name);
        memcpy(r + 32, &g_b[i].x, 4), memcpy(r + 36, &g_b[i].y, 4), memcpy(r + 40, &g_b[i].yaw, 4);
    }
    return need;
}
static void save_read(const void* buf, uint32_t n, void* user) {
    (void)user;
    if (n < 4) return;
    uint32_t k;
    memcpy(&k, buf, 4);
    while (g_nb) remove_b(0, false); // (no refund on a load: what stands is the save's)
    for (uint32_t i = 0; i < k && 4 + (i + 1) * 44 <= n; i++) {
        const char* r = (const char*)buf + 4 + i * 44;
        char name[33];
        memcpy(name, r, 32), name[32] = 0;
        float x, y, yaw;
        memcpy(&x, r + 32, 4), memcpy(&y, r + 36, 4), memcpy(&yaw, r + 40, 4);
        place(item_named(name), x, y, yaw, true);
    }
}

RE_PLUGIN_EXPORT int re_plugin_init(const RePluginApi* api) {
    g_api = api;
    if (api->version < 2 || api->size < sizeof(RePluginApi)) return 1; // (an engine without the actors made in play)
    const char* me = api->plugin;
    snprintf(g_me, sizeof g_me, "%s", me);
    bool ok = api->add_function(me, "Can Place", "Farm|Placeables", "Whether Building may stand at Location turned Yaw (snapped to the Build Area's grid): Ok, and Reason when not.",
                                "i:string:Building,i:vector:Location,i:float:Yaw,o:bool:Ok,o:string:Reason", true, n_can, NULL);
    ok &= api->add_function(me, "Place Building", "Farm|Placeables", "Building built at Location turned Yaw (snapped), its cost from the farm's Money: its Index, Placed false when it may not stand there.",
                            "i:string:Building,i:vector:Location,i:float:Yaw,o:int:Index,o:bool:Placed", false, n_place, NULL);
    ok &= api->add_function(me, "Remove Building", "Farm|Placeables", "The building at Index taken down: the Build Area's Refund back.", "i:int:Index,o:bool:Removed", false, n_remove, NULL);
    ok &= api->add_function(me, "Get Building Count", "Farm|Placeables", "How many buildings stand.", "o:int:Count", true, n_count, NULL);
    ok &= api->add_event(me, "On Built", "Farm|Placeables", "Building went up at Index for Cost.", "o:int:Index,o:string:Building,o:float:Cost");
    ok &= api->add_event(me, "On Removed", "Farm|Placeables", "Building was taken down: Refund back.", "o:string:Building,o:float:Refund");
    ok &= api->add_component(me, AREA, "Farm|Placeables",
                             "Where buildings go up (Content/Placeables.txt: shed, silo, stable...): snapped to Grid (cm), by 90 degrees; Owned Land Only (Farm: Land); never over another; Refund % back when removed.",
                             "float:Grid=100,bool:Owned Land Only=1,float:Refund=50");
    ok &= api->add_tick(me, on_tick, NULL);
    ok &= api->add_save_chunk(me, "S15P", save_write, save_read, NULL);
    return ok ? 0 : 2;
}
RE_PLUGIN_EXPORT void re_plugin_shutdown(void) {}
