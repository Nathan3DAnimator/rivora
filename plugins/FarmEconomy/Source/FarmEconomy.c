// FarmEconomy (S12, notas-dev/plugins-genero.md; API v2): the farm's money, the market and the finances.
//  - a component, Farm Economy, on one actor: the Money (the other farm plugins pay and are paid through it: the
//    Workshop, Contracts, Land, Placeables, the Machine Shop), the Loan (up to Loan Limit; its Interest % a year charged
//    by the calendar's days), this season's Income and Expenses (every change of the Money, counted by its sign);
//  - the market (Content/Prices.txt): each product's price a ton (or a bale) by the season, lower while the market is
//    full of it: what was sold lately pushes it down (Supply Depth t: half way), coming back over Price Recovery days;
//  - a component, Sell Point (a silo, a dealer), on an actor: a vehicle stopped within its Range gives its bin's cargo
//    (Accepts: a material, -1 any), heaps on the ground there and bales (actors tagged Bale.*) are sold at the price now;
//  - nodes: Get Money, Add Money (false: not enough), Get Price, Sell Cargo, Take Loan, Repay Loan, Get Finances; events
//    On Sold, On Money Low (below 0);
//  - a chunk in the progress saves (S12E): the money, the loan, the market's supply, the season's ledger.
#include <math.h>
#include <stdint.h>
#include <stdio.h>
#include <string.h>

#include "plugin_api.h"

static const RePluginApi* g_api;
static char g_me[64]; // (its name: the API's plugin field is the one loading now, valid during the init only)
#define COMP "Farm Economy"
#define SELL "Sell Point"
#define MAXP 16

typedef struct Product { char name[24]; float base, season[4], supply; bool per_bale; } Product; // supply: t sold lately
static Product g_p[MAXP];
static uint32_t g_np;
static bool g_loaded;
static float g_last_money, g_last_day = -1.0f;
static int g_last_season = -1;
static bool g_have_last, g_low_said;
static const char* const CARGO[5] = { "Grain", "Silage", "Manure", "Soil", "Gravel" };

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
static uint32_t eco(void) {
    uint32_t e[1];
    return g_api->component_actors(COMP, e, 1) ? e[0] : 0u;
}
// the prices: "name base spring summer autumn winter [bale]" a line ("#" a note); none read: the defaults
static void prices_load(void) {
    if (g_loaded) return;
    g_loaded = true, g_np = 0;
    char path[1200];
    snprintf(path, sizeof path, "%s/Prices.txt", g_api->content_dir(g_me));
    FILE* f = fopen(path, "rb");
    char line[256];
    while (f && fgets(line, sizeof line, f) && g_np < MAXP) {
        Product p;
        memset(&p, 0, sizeof p);
        char unit[16] = "";
        if (line[0] == '#' || sscanf(line, "%23s %f %f %f %f %f %15s", p.name, &p.base, &p.season[0], &p.season[1], &p.season[2], &p.season[3], unit) < 6) continue;
        p.per_bale = !strcmp(unit, "bale");
        g_p[g_np++] = p;
    }
    if (f) fclose(f);
    if (!g_np) { // (no file: grain, silage, manure, soil, gravel; the bales)
        static const Product D[] = { { "Grain", 220, { 1.05f, 0.85f, 0.95f, 1.15f }, 0, false }, { "Silage", 45, { 1, 0.9f, 1, 1.2f }, 0, false },
                                     { "Manure", 12, { 1.2f, 1, 1, 0.8f }, 0, false }, { "Soil", 8, { 1, 1, 1, 1 }, 0, false }, { "Gravel", 15, { 1, 1, 1, 1 }, 0, false },
                                     { "Bale_Straw", 35, { 1, 0.85f, 1, 1.25f }, 0, true }, { "Bale_Hay", 55, { 1, 0.85f, 1, 1.3f }, 0, true },
                                     { "Bale_Silage", 70, { 1, 0.9f, 1, 1.25f }, 0, true } };
        for (uint32_t i = 0; i < sizeof D / sizeof D[0]; i++) g_p[g_np++] = D[i];
    }
}
static Product* product(const char* name) {
    prices_load();
    for (uint32_t i = 0; i < g_np; i++)
        if (!strcmp(g_p[i].name, name)) return &g_p[i];
    return NULL;
}
static int season_now(void) {
    float c[8] = { 0 };
    g_api->calendar_get(c);
    return (int)c[1] & 3;
}
// the price now (a ton, or a bale): the season's, less what the market has of it
static float price_of(const Product* p) {
    if (!p) return 0.0f;
    uint32_t e = eco();
    float depth = fmaxf(e ? get_f(e, COMP, "Supply Depth", 60.0f) : 60.0f, 1.0f);
    float full = p->supply / (p->supply + depth);
    return p->base * p->season[season_now()] * (1.0f - 0.5f * full);
}
static float money(void) {
    uint32_t e = eco();
    return e ? get_f(e, COMP, "Money", 0.0f) : 0.0f;
}
static void money_add(float x) {
    uint32_t e = eco();
    if (e) set_f(e, COMP, "Money", get_f(e, COMP, "Money", 0.0f) + x);
}
// a sale: amount (t, or bales) of a product at the price now; the market fuller; On Sold (the money)
static float sell(uint32_t where, const char* name, float amount) {
    Product* p = product(name);
    if (!p || amount <= 0.0f) return 0.0f;
    float got = price_of(p) * amount;
    p->supply += p->per_bale ? amount * 0.3f : amount; // (a bale weighs on the market like 0.3 t)
    money_add(got);
    if (where) set_f(where, SELL, "Sold", get_f(where, SELL, "Sold", 0.0f) + got);
    RePluginValue v[4];
    memset(v, 0, sizeof v);
    re_value_set_actor(&v[0], where);
    g_api->set_string(&v[1], name);
    v[2].v[0] = amount, v[3].v[0] = got;
    g_api->fire_event("On Sold", where, v, 4);
    return got;
}
// a vehicle's bin sold (at a sell point or by the node): its money
static float sell_bin(uint32_t where, uint32_t veh, int accepts) {
    float b[8] = { 0 };
    if (!g_api->bin_info(veh, b) || b[0] < 1.0f || b[3] < 0.0f || b[3] > 4.0f) return 0.0f;
    if (accepts >= 0 && (int)b[3] != accepts) return 0.0f;
    float kg = g_api->bin_take(veh, b[0]);
    return sell(where, CARGO[(int)b[3]], kg / 1000.0f);
}

// --- the nodes ---
static void n_money(const RePluginValue* in, RePluginValue* out, void* user) {
    (void)user, (void)in;
    uint32_t e = eco();
    out[0].v[0] = money(), out[1].v[0] = e ? get_f(e, COMP, "Loan", 0.0f) : 0.0f;
}
static void n_add(const RePluginValue* in, RePluginValue* out, void* user) {
    (void)user;
    float x = in[0].v[0];
    bool ok = eco() && (x >= 0.0f || money() + x >= 0.0f);
    if (ok) money_add(x);
    out[0].v[0] = ok ? 1.0f : 0.0f;
}
static void n_price(const RePluginValue* in, RePluginValue* out, void* user) {
    (void)user;
    out[0].v[0] = price_of(product(re_value_string(&in[0])));
}
static void n_sell(const RePluginValue* in, RePluginValue* out, void* user) {
    (void)user;
    out[0].v[0] = sell_bin(0u, re_value_actor(&in[0]), -1);
}
static void n_loan(const RePluginValue* in, RePluginValue* out, void* user) {
    (void)user;
    uint32_t e = eco();
    float loan = e ? get_f(e, COMP, "Loan", 0.0f) : 0.0f, x = fmaxf(in[0].v[0], 0.0f);
    bool ok = e && loan + x <= get_f(e, COMP, "Loan Limit", 200000.0f);
    if (ok) set_f(e, COMP, "Loan", loan + x), money_add(x), g_last_money += x; // (a loan isn't income)
    out[0].v[0] = ok ? 1.0f : 0.0f;
}
static void n_repay(const RePluginValue* in, RePluginValue* out, void* user) {
    (void)user;
    uint32_t e = eco();
    float loan = e ? get_f(e, COMP, "Loan", 0.0f) : 0.0f, x = fminf(fmaxf(in[0].v[0], 0.0f), loan);
    bool ok = e && x > 0.0f && money() >= x;
    if (ok) set_f(e, COMP, "Loan", loan - x), money_add(-x), g_last_money -= x; // (nor its repayment an expense)
    out[0].v[0] = ok ? 1.0f : 0.0f;
}
static void n_fin(const RePluginValue* in, RePluginValue* out, void* user) {
    (void)user, (void)in;
    uint32_t e = eco();
    out[0].v[0] = e ? get_f(e, COMP, "Income", 0.0f) : 0.0f, out[1].v[0] = e ? get_f(e, COMP, "Expenses", 0.0f) : 0.0f;
    out[2].v[0] = out[0].v[0] - out[1].v[0];
}

static void on_tick(float dt, bool playing, void* user) {
    (void)user, (void)dt;
    if (!playing) {
        g_have_last = false, g_last_day = -1.0f, g_last_season = -1, g_low_said = false;
        for (uint32_t i = 0; i < g_np; i++) g_p[i].supply = 0.0f;
        return;
    }
    uint32_t e = eco();
    if (!e) return;
    prices_load();
    // the days: the loan's interest, the market coming back; a new season: the ledger from zero
    float c[8] = { 0 };
    g_api->calendar_get(c);
    if (g_last_day >= 0.0f && c[7] > g_last_day) {
        float days = c[7] - g_last_day, per_year = fmaxf(c[5] * 4.0f, 1.0f), rec = fmaxf(get_f(e, COMP, "Price Recovery", 7.0f), 0.1f);
        float loan = get_f(e, COMP, "Loan", 0.0f);
        if (loan > 0.0f) money_add(-loan * get_f(e, COMP, "Interest", 6.0f) / 100.0f * days / per_year);
        for (uint32_t i = 0; i < g_np; i++) g_p[i].supply *= expf(-days / rec);
    }
    g_last_day = c[7];
    int season = (int)c[1] & 3;
    if (g_last_season >= 0 && season != g_last_season) set_f(e, COMP, "Income", 0.0f), set_f(e, COMP, "Expenses", 0.0f);
    g_last_season = season;
    // the sell points: the stopped vehicles' bins, the heaps and the bales near them
    uint32_t sp[16], ns = g_api->component_actors(SELL, sp, 16);
    for (uint32_t i = 0; i < ns && i < 16; i++) {
        float pc[3];
        if (!g_api->actor_location(sp[i], pc) || get_f(sp[i], SELL, "Auto Sell", 1.0f) == 0.0f) continue;
        float range = get_f(sp[i], SELL, "Range", 600.0f);
        int accepts = (int)lroundf(get_f(sp[i], SELL, "Accepts", -1.0f));
        uint32_t vs[32], nv = g_api->vehicles_list(vs, 32);
        for (uint32_t k = 0; k < nv && k < 32; k++) {
            float vp[3], st[8] = { 0 };
            if (g_api->actor_location(vs[k], vp) && hypotf(vp[0] - pc[0], vp[1] - pc[1]) <= range && g_api->vehicle_state(vs[k], st) && fabsf(st[0]) < 1.0f)
                sell_bin(sp[i], vs[k], accepts);
        }
        for (int m = 0; m < 5; m++) {
            if (accepts >= 0 && m != accepts) continue;
            float kg = g_api->heap_take(pc[0], pc[1], range, m, 1.0e9f);
            if (kg > 0.0f) sell(sp[i], CARGO[m], kg / 1000.0f);
        }
        static const char* const BT[3] = { "Bale.Straw", "Bale.Hay", "Bale.Silage" };
        static const char* const BP[3] = { "Bale_Straw", "Bale_Hay", "Bale_Silage" };
        for (int b = 0; b < 3; b++) {
            uint32_t bales[64], nb = g_api->actors_with_tag(BT[b], bales, 64);
            for (uint32_t k = 0; k < nb && k < 64; k++) {
                float bp[3];
                if (!g_api->actor_location(bales[k], bp) || hypotf(bp[0] - pc[0], bp[1] - pc[1]) > range) continue;
                if (g_api->actor_destroy(bales[k])) sell(sp[i], BP[b], 1.0f);
            }
        }
    }
    // the ledger: every change of the money by its sign (the loan's in and out are not)
    float now = get_f(e, COMP, "Money", 0.0f);
    if (g_have_last && now != g_last_money) {
        float d = now - g_last_money;
        if (d > 0.0f) set_f(e, COMP, "Income", get_f(e, COMP, "Income", 0.0f) + d);
        else set_f(e, COMP, "Expenses", get_f(e, COMP, "Expenses", 0.0f) - d);
    }
    g_last_money = now, g_have_last = true;
    if (now < 0.0f && !g_low_said) {
        g_low_said = true;
        RePluginValue v;
        memset(&v, 0, sizeof v);
        v.v[0] = now;
        g_api->fire_event("On Money Low", e, &v, 1);
    } else if (now >= 0.0f) g_low_said = false;
}

static uint32_t save_write(void* buf, uint32_t cap, void* user) {
    (void)user;
    uint32_t e = eco();
    if (!e || cap < 20 + MAXP * 4) return 0;
    float h[5] = { get_f(e, COMP, "Money", 0.0f), get_f(e, COMP, "Loan", 0.0f), get_f(e, COMP, "Income", 0.0f), get_f(e, COMP, "Expenses", 0.0f), (float)g_np };
    memcpy(buf, h, 20);
    for (uint32_t i = 0; i < MAXP; i++) memcpy((char*)buf + 20 + i * 4, &g_p[i].supply, 4);
    return 20 + MAXP * 4;
}
static void save_read(const void* buf, uint32_t n, void* user) {
    (void)user;
    uint32_t e = eco();
    if (!e || n < 20 + MAXP * 4) return;
    float h[5];
    memcpy(h, buf, 20);
    set_f(e, COMP, "Money", h[0]), set_f(e, COMP, "Loan", h[1]), set_f(e, COMP, "Income", h[2]), set_f(e, COMP, "Expenses", h[3]);
    prices_load();
    for (uint32_t i = 0; i < MAXP; i++) memcpy(&g_p[i].supply, (const char*)buf + 20 + i * 4, 4);
    g_last_money = h[0], g_have_last = true;
}

RE_PLUGIN_EXPORT int re_plugin_init(const RePluginApi* api) {
    g_api = api;
    if (api->version < 2 || api->size < sizeof(RePluginApi)) return 1; // (an engine without the bins' sales)
    const char* me = api->plugin;
    snprintf(g_me, sizeof g_me, "%s", me);
    bool ok = api->add_function(me, "Get Money", "Farm|Economy", "The farm's Money and its Loan.", "o:float:Money,o:float:Loan", true, n_money, NULL);
    ok &= api->add_function(me, "Add Money", "Farm|Economy", "Amount added to the farm's Money (below 0: a cost; Ok false when there isn't enough).", "i:float:Amount,o:bool:Ok", false, n_add, NULL);
    ok &= api->add_function(me, "Get Price", "Farm|Economy", "Product's price now (a ton, or a bale): by the season, lower while the market is full of it.", "i:string:Product,o:float:Price", true, n_price, NULL);
    ok &= api->add_function(me, "Sell Cargo", "Farm|Economy", "Vehicle's bin sold at the price now: the Money it made.", "i:actor:Vehicle,o:float:Money", false, n_sell, NULL);
    ok &= api->add_function(me, "Take Loan", "Farm|Economy", "Amount borrowed (up to the Loan Limit): into the Money; its Interest charged by the days.", "i:float:Amount,o:bool:Ok", false, n_loan, NULL);
    ok &= api->add_function(me, "Repay Loan", "Farm|Economy", "Amount of the loan paid back from the Money.", "i:float:Amount,o:bool:Ok", false, n_repay, NULL);
    ok &= api->add_function(me, "Get Finances", "Farm|Economy", "This season's Income, Expenses and Profit.", "o:float:Income,o:float:Expenses,o:float:Profit", true, n_fin, NULL);
    ok &= api->add_event(me, "On Sold", "Farm|Economy", "Amount (t, or bales) of Product sold at Sell Point for Money.", "o:actor:Sell Point,o:string:Product,o:float:Amount,o:float:Money");
    ok &= api->add_event(me, "On Money Low", "Farm|Economy", "The farm's Money went below 0.", "o:float:Money");
    ok &= api->add_component(me, COMP, "Farm|Economy",
                             "The farm's money: Money (the farm plugins pay and are paid through it), the Loan up to Loan Limit at Interest % a year, this season's Income and Expenses; the market's prices fall while it is full of what was sold (Supply Depth t) and come back over Price Recovery days.",
                             "float:Money=25000,float:Loan=0,float:Loan Limit=200000,float:Interest=6,float:Income=0,float:Expenses=0,float:Supply Depth=60,float:Price Recovery=7");
    ok &= api->add_component(me, SELL, "Farm|Economy",
                             "A silo or a dealer: a vehicle stopped within Range (cm) sells its bin's cargo (Accepts a material: 0 grain, 1 silage, 2 manure, 3 soil, 4 gravel; -1 any), and the heaps and bales there are sold, at the price now (Auto Sell); Sold counts the money.",
                             "float:Range=600,int:Accepts=-1,bool:Auto Sell=1,float:Sold=0");
    ok &= api->add_tick(me, on_tick, NULL);
    ok &= api->add_save_chunk(me, "S12E", save_write, save_read, NULL);
    return ok ? 0 : 2;
}
RE_PLUGIN_EXPORT void re_plugin_shutdown(void) {}
