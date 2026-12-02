// FarmMachineShop (S31, notas-dev/plugins-genero.md; API v2): buying machines, their color, tires and options.
//  - the catalog (Content/Machines.txt): "machine <name> <price> <.rvehicle path>", the colors ("color <name> r g b"), the
//    tires ("tires <name> <grip> <width> <price>": grip on the ground, width: wider sinks less and shows wider) and the
//    ballast ("ballast <kg> <price>": front weights for a heavy implement);
//  - a component, Machine Shop, on an actor: a machine bought stands Delivery Ahead cm in front of it, painted, on its
//    tires, with its ballast, its price from the farm's Money (Farm: Economy; free without it); sold, Sell Back % of what
//    it cost back, less its wear (the parts' health: Farm: Wear & Parts);
//  - nodes: Get Machine Count, Get Machine, Buy Machine, Sell Machine, Configure Machine; events On Machine Bought,
//    On Machine Sold;
//  - a chunk in the progress saves (S31M): the machines bought (made again on load where they were, as they were).
#include <math.h>
#include <stdint.h>
#include <stdio.h>
#include <string.h>

#include "plugin_api.h"

static const RePluginApi* g_api;
static char g_me[64]; // (its name: the API's plugin field is the one loading now, valid during the init only)
#define COMP "Machine Shop"
#define MAXM 16
#define MAXO 8
#define MAXB 32

typedef struct Machine { char name[32], path[160]; float price; } Machine;
typedef struct Color { char name[24]; float rgb[3]; } Color;
typedef struct Tires { char name[24]; float grip, width, price; } Tires;
typedef struct Bought { uint32_t id; int machine, color, tires; float ballast, paid; bool applied; } Bought;
static Machine g_m[MAXM];
static Color g_c[MAXO];
static Tires g_t[MAXO];
static float g_ballast_price; // (a kg)
static uint32_t g_nm, g_ncol, g_nt;
static Bought g_b[MAXB];
static uint32_t g_nb;
static bool g_loaded;

static float get_f(uint32_t id, const char* field, float fb) {
    RePluginValue v;
    memset(&v, 0, sizeof v);
    return g_api->component_get(id, COMP, field, &v) ? v.v[0] : fb;
}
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
static void load(void) {
    if (g_loaded) return;
    g_loaded = true, g_nm = g_ncol = g_nt = 0, g_ballast_price = 2.0f;
    char path[1200], line[300];
    snprintf(path, sizeof path, "%s/Machines.txt", g_api->content_dir(g_me));
    FILE* f = fopen(path, "rb");
    while (f && fgets(line, sizeof line, f)) {
        if (line[0] == '#') continue;
        Machine m;
        Color c;
        Tires t;
        float kg, pr;
        if (g_nm < MAXM && sscanf(line, "machine %31s %f %159s", m.name, &m.price, m.path) == 3) g_m[g_nm++] = m;
        else if (g_ncol < MAXO && sscanf(line, "color %23s %f %f %f", c.name, &c.rgb[0], &c.rgb[1], &c.rgb[2]) == 4) g_c[g_ncol++] = c;
        else if (g_nt < MAXO && sscanf(line, "tires %23s %f %f %f", t.name, &t.grip, &t.width, &t.price) == 4) g_t[g_nt++] = t;
        else if (sscanf(line, "ballast %f %f", &kg, &pr) == 2 && kg > 0.0f) g_ballast_price = pr / kg;
    }
    if (f) fclose(f);
}
static Bought* bought(uint32_t id) {
    for (uint32_t i = 0; i < g_nb; i++)
        if (g_b[i].id == id) return &g_b[i];
    return NULL;
}
static float options_price(int tires, float ballast) { return (tires >= 0 && (uint32_t)tires < g_nt ? g_t[tires].price : 0.0f) + fmaxf(ballast, 0.0f) * g_ballast_price; }
static uint32_t buy(uint32_t shop, int m, int color, int tires, float ballast, const float* at_override, float yaw_override, bool paid) {
    load();
    if (m < 0 || (uint32_t)m >= g_nm || g_nb >= MAXB) return 0;
    float total = g_m[m].price + options_price(tires, ballast);
    if (!paid && !pay(total)) return 0;
    float c[3] = { 0, 0, 0 }, yaw = 0.0f;
    if (at_override) memcpy(c, at_override, 12), yaw = yaw_override;
    else if (shop && g_api->actor_location(shop, c)) {
        g_api->actor_yaw(shop, &yaw);
        float ahead = get_f(shop, "Delivery Ahead", 800.0f);
        c[0] += cosf(yaw * 0.0174533f) * ahead, c[1] += sinf(yaw * 0.0174533f) * ahead;
    }
    char name[48];
    snprintf(name, sizeof name, "%s_%u", g_m[m].name, g_nb + 1);
    uint32_t v = g_api->vehicle_spawn(g_m[m].path, c, yaw, name);
    if (!v) {
        if (!paid) pay(-total);
        return 0;
    }
    Bought* b = &g_b[g_nb++];
    b->id = v, b->machine = m, b->color = color, b->tires = tires, b->ballast = fmaxf(ballast, 0.0f), b->paid = total, b->applied = false;
    RePluginValue ev[3];
    memset(ev, 0, sizeof ev);
    re_value_set_actor(&ev[0], v);
    g_api->set_string(&ev[1], g_m[m].name);
    ev[2].v[0] = paid ? 0.0f : total;
    g_api->fire_event("On Machine Bought", v, ev, 3);
    return v;
}
// its options on it (once it plays: the vehicle's state is made the frame after it was spawned)
static bool apply(Bought* b) {
    float st[8];
    if (!g_api->vehicle_state(b->id, st)) return false;
    if (b->color >= 0 && (uint32_t)b->color < g_ncol) g_api->actor_set_color(b->id, g_c[b->color].rgb);
    if (b->tires >= 0 && (uint32_t)b->tires < g_nt) g_api->vehicle_tires(b->id, g_t[b->tires].grip, g_t[b->tires].width);
    else g_api->vehicle_tires(b->id, 1.0f, 1.0f);
    g_api->vehicle_ballast(b->id, b->ballast);
    b->applied = true;
    return true;
}
static float sell(uint32_t shop, uint32_t v) {
    Bought* b = bought(v);
    if (!b) return -1.0f;
    // its wear: the mean health of its wheels, engine, gearbox and tools
    uint32_t np = g_api->part_count(v), n = 0;
    float hp = 0.0f;
    for (uint32_t k = 0; k < np; k++) {
        float s[8];
        if (!g_api->part_state(v, (int)k, s)) continue;
        int kind = (int)s[0];
        if (kind == RE_VPART_WHEEL || kind == RE_VPART_ENGINE || kind == RE_VPART_GEARBOX || kind == RE_VPART_TOOL) hp += s[1], n++;
    }
    float back = b->paid * (shop ? get_f(shop, "Sell Back", 70.0f) : 70.0f) / 100.0f * (n ? 0.5f + 0.5f * hp / (float)n : 1.0f);
    g_api->actor_destroy(v);
    pay(-back);
    RePluginValue ev[2];
    memset(ev, 0, sizeof ev);
    g_api->set_string(&ev[0], g_m[b->machine].name);
    ev[1].v[0] = back;
    g_api->fire_event("On Machine Sold", 0u, ev, 2);
    *b = g_b[--g_nb];
    return back;
}
static int named(const char* s, int kind) {
    load();
    uint32_t n = kind == 0 ? g_nm : kind == 1 ? g_ncol : g_nt;
    for (uint32_t i = 0; i < n; i++)
        if (!strcmp(kind == 0 ? g_m[i].name : kind == 1 ? g_c[i].name : g_t[i].name, s)) return (int)i;
    return -1;
}

// --- the nodes ---
static void n_count(const RePluginValue* in, RePluginValue* out, void* user) { (void)user, (void)in; load(); out[0].v[0] = (float)g_nm; }
static void n_get(const RePluginValue* in, RePluginValue* out, void* user) {
    (void)user;
    load();
    int i = (int)lroundf(in[0].v[0]);
    bool ok = i >= 0 && (uint32_t)i < g_nm;
    g_api->set_string(&out[0], ok ? g_m[i].name : "");
    out[1].v[0] = ok ? g_m[i].price : 0.0f;
}
static void n_buy(const RePluginValue* in, RePluginValue* out, void* user) {
    (void)user;
    uint32_t v = buy(re_value_actor(&in[0]), named(re_value_string(&in[1]), 0), named(re_value_string(&in[2]), 1), named(re_value_string(&in[3]), 2), in[4].v[0], NULL, 0.0f, false);
    re_value_set_actor(&out[0], v);
    out[1].v[0] = v ? 1.0f : 0.0f;
}
static void n_sell(const RePluginValue* in, RePluginValue* out, void* user) {
    (void)user;
    float back = sell(re_value_actor(&in[0]), re_value_actor(&in[1]));
    out[0].v[0] = back > 0.0f ? back : 0.0f;
}
static void n_config(const RePluginValue* in, RePluginValue* out, void* user) { // (repainted / new tires / ballast: the options' price)
    (void)user;
    Bought* b = bought(re_value_actor(&in[0]));
    int color = named(re_value_string(&in[1]), 1), tires = named(re_value_string(&in[2]), 2);
    float cost = b ? options_price(tires != b->tires ? tires : -1, fmaxf(in[3].v[0] - b->ballast, 0.0f)) : 0.0f;
    bool ok = b && pay(cost);
    if (ok) b->color = color >= 0 ? color : b->color, b->tires = tires >= 0 ? tires : b->tires, b->ballast = fmaxf(in[3].v[0], 0.0f), b->paid += cost, b->applied = false;
    out[0].v[0] = ok ? 1.0f : 0.0f;
}

static void on_tick(float dt, bool playing, void* user) {
    (void)user, (void)dt;
    if (!playing) {
        g_nb = 0;
        return;
    }
    for (uint32_t i = 0; i < g_nb; i++)
        if (!g_api->actor_valid(g_b[i].id)) g_b[i--] = g_b[--g_nb];
        else if (!g_b[i].applied) apply(&g_b[i]);
}

static uint32_t save_write(void* buf, uint32_t cap, void* user) {
    (void)user;
    uint32_t need = 4 + g_nb * 44;
    if (!g_nb || cap < need) return 0;
    memcpy(buf, &g_nb, 4);
    for (uint32_t i = 0; i < g_nb; i++) {
        float r[11] = { (float)g_b[i].machine, (float)g_b[i].color, (float)g_b[i].tires, g_b[i].ballast, g_b[i].paid, 0, 0, 0, 0, 0, 0 };
        g_api->actor_location(g_b[i].id, r + 5), g_api->actor_yaw(g_b[i].id, &r[8]);
        memcpy((char*)buf + 4 + i * 44, r, 44);
    }
    return need;
}
static void save_read(const void* buf, uint32_t n, void* user) {
    (void)user;
    if (n < 4) return;
    load();
    uint32_t k;
    memcpy(&k, buf, 4);
    for (uint32_t i = 0; i < g_nb; i++) g_api->actor_destroy(g_b[i].id);
    g_nb = 0;
    for (uint32_t i = 0; i < k && 4 + (i + 1) * 44 <= n; i++) {
        float r[11];
        memcpy(r, (const char*)buf + 4 + i * 44, 44);
        float at[3] = { r[5], r[6], 0.0f };
        uint32_t v = buy(0u, (int)r[0], (int)r[1], (int)r[2], r[3], at, r[8], true);
        Bought* b = v ? bought(v) : NULL;
        if (b) b->paid = r[4];
    }
}

RE_PLUGIN_EXPORT int re_plugin_init(const RePluginApi* api) {
    g_api = api;
    if (api->version < 2 || api->size < sizeof(RePluginApi)) return 1; // (an engine without the vehicles made in play)
    const char* me = api->plugin;
    snprintf(g_me, sizeof g_me, "%s", me);
    bool ok = api->add_function(me, "Get Machine Count", "Farm|Machine Shop", "How many machines the catalog has.", "o:int:Count", true, n_count, NULL);
    ok &= api->add_function(me, "Get Machine", "Farm|Machine Shop", "The catalog's machine at Index: its Name and Price.", "i:int:Index,o:string:Name,o:float:Price", true, n_get, NULL);
    ok &= api->add_function(me, "Buy Machine", "Farm|Machine Shop", "Machine bought at Shop (in front of it), painted Color, on Tires, with Ballast kg: the Vehicle; Bought false without the money.",
                            "i:actor:Shop,i:string:Machine,i:string:Color,i:string:Tires,i:float:Ballast,o:actor:Vehicle,o:bool:Bought", false, n_buy, NULL);
    ok &= api->add_function(me, "Sell Machine", "Farm|Machine Shop", "Vehicle (bought here) sold at Shop: its Sell Back % less its wear, into the Money.", "i:actor:Shop,i:actor:Vehicle,o:float:Money", false, n_sell, NULL);
    ok &= api->add_function(me, "Configure Machine", "Farm|Machine Shop", "Vehicle (bought here) repainted Color, new Tires, Ballast kg: the new options' price from the Money.",
                            "i:actor:Vehicle,i:string:Color,i:string:Tires,i:float:Ballast,o:bool:Ok", false, n_config, NULL);
    ok &= api->add_event(me, "On Machine Bought", "Farm|Machine Shop", "Vehicle (Machine) bought for Price.", "o:actor:Vehicle,o:string:Machine,o:float:Price");
    ok &= api->add_event(me, "On Machine Sold", "Farm|Machine Shop", "Machine sold for Money.", "o:string:Machine,o:float:Money");
    ok &= api->add_component(me, COMP, "Farm|Machine Shop",
                             "A dealer (Content/Machines.txt: machines, colors, tires, ballast): a machine bought stands Delivery Ahead cm in front of it; sold, Sell Back % of what it cost, less its wear.",
                             "float:Delivery Ahead=800,float:Sell Back=70");
    ok &= api->add_tick(me, on_tick, NULL);
    ok &= api->add_save_chunk(me, "S31M", save_write, save_read, NULL);
    return ok ? 0 : 2;
}
RE_PLUGIN_EXPORT void re_plugin_shutdown(void) {}
