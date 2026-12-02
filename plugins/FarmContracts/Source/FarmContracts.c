// FarmContracts (S13, notas-dev/plugins-genero.md; API v2): jobs for the neighbors and the companies, with a deadline and
// a pay.
//  - the offers (Content/Contracts.txt): "kind target amount pay days client": kind Plow, Sow or Harvest a Contract
//    Field (a component: Width x Length cm around its actor, its name the target) to its share amount (0-1) of its cells
//    worked; or Deliver kg (amount) of a material (Grain, Silage, Manure, Soil, Gravel) at a Delivery Point;
//  - a component, Contract Board, on an actor: shows the offers (Offers at a time: the next ones once taken); accepted,
//    a contract runs on the calendar's days (its days to the deadline); done in time: its pay into the farm's Money
//    (Farm: Economy) and On Contract Done; past the deadline: On Contract Failed (Penalty % of the pay taken);
//  - a component, Delivery Point (a mill, a biogas plant): a vehicle stopped within its Range gives its bin's cargo of
//    an active Deliver contract's material, counted toward it;
//  - nodes: Get Contract Count, Get Contract, Accept Contract, Get Contract Progress; a chunk in the saves (S13C).
#include <math.h>
#include <stdint.h>
#include <stdio.h>
#include <string.h>

#include "plugin_api.h"

static const RePluginApi* g_api;
static char g_me[64]; // (its name: the API's plugin field is the one loading now, valid during the init only)
#define BOARD "Contract Board"
#define FIELD "Contract Field"
#define DELIV "Delivery Point"
#define MAXC 24

enum { K_PLOW = 0, K_SOW, K_HARVEST, K_DELIVER };
enum { C_OFFER = 0, C_ACTIVE, C_DONE, C_FAILED };
static const char* const KIND[4] = { "Plow", "Sow", "Harvest", "Deliver" };
static const char* const CARGO[5] = { "Grain", "Silage", "Manure", "Soil", "Gravel" };
typedef struct Contract {
    int kind, state, material;
    char target[48], client[48];
    float amount, pay, days, deadline, progress, delivered;
    uint32_t base, total; // (a field's: its cells worked when it was taken, all of them)
} Contract;
static Contract g_c[MAXC];
static uint32_t g_nc;
static bool g_loaded;

static float get_f(uint32_t id, const char* comp, const char* field, float fb) {
    RePluginValue v;
    memset(&v, 0, sizeof v);
    return g_api->component_get(id, comp, field, &v) ? v.v[0] : fb;
}
static float days_now(void) {
    float c[8] = { 0 };
    g_api->calendar_get(c);
    return c[7];
}
static void money_add(float x) {
    uint32_t e[1];
    if (!g_api->component_actors("Farm Economy", e, 1)) return;
    RePluginValue v;
    memset(&v, 0, sizeof v);
    g_api->component_get(e[0], "Farm Economy", "Money", &v);
    v.v[0] += x;
    g_api->component_set(e[0], "Farm Economy", "Money", &v);
}
static void load(void) {
    if (g_loaded) return;
    g_loaded = true, g_nc = 0;
    char path[1200], line[300];
    snprintf(path, sizeof path, "%s/Contracts.txt", g_api->content_dir(g_me));
    FILE* f = fopen(path, "rb");
    while (f && fgets(line, sizeof line, f) && g_nc < MAXC) {
        Contract c;
        char kind[16];
        memset(&c, 0, sizeof c);
        int used = 0;
        if (line[0] == '#' || sscanf(line, "%15s %47s %f %f %f %n", kind, c.target, &c.amount, &c.pay, &c.days, &used) < 5) continue;
        snprintf(c.client, sizeof c.client, "%s", line + used);
        for (char* q = c.client; *q; q++)
            if (*q == '\r' || *q == '\n') *q = 0;
        c.kind = -1, c.material = -1;
        for (int k = 0; k < 4; k++)
            if (!strcmp(kind, KIND[k])) c.kind = k;
        for (int m = 0; m < 5; m++)
            if (!strcmp(c.target, CARGO[m])) c.material = m;
        if (c.kind >= 0) g_c[g_nc++] = c;
    }
    if (f) fclose(f);
}
static uint32_t field_named(const char* name) {
    uint32_t ids[32], n = g_api->component_actors(FIELD, ids, 32);
    for (uint32_t i = 0; i < n && i < 32; i++)
        if (!strcmp(g_api->actor_name(ids[i]), name)) return ids[i];
    return 0u;
}
// a field's cells at the contract's stages (and all of them)
static uint32_t field_cells(const Contract* c, uint32_t* total) {
    uint32_t f = field_named(c->target);
    float p[3];
    *total = 0;
    if (!f || !g_api->actor_location(f, p)) return 0;
    float hw = get_f(f, FIELD, "Width", 4000.0f) * 0.5f, hl = get_f(f, FIELD, "Length", 4000.0f) * 0.5f;
    float mn[2] = { p[0] - hw, p[1] - hl }, mx[2] = { p[0] + hw, p[1] + hl };
    uint32_t lo = c->kind == K_PLOW ? RE_STAGE_PLOWED : c->kind == K_SOW ? RE_STAGE_SEEDED : RE_STAGE_HARVESTED;
    uint32_t hi = c->kind == K_PLOW ? RE_STAGE_HARROWED : c->kind == K_SOW ? RE_STAGE_RIPE : RE_STAGE_MULCHED;
    return g_api->ground_count_stages(mn, mx, lo, hi, total);
}
static void fire(const char* ev, int i, float money) {
    RePluginValue v[3];
    memset(v, 0, sizeof v);
    v[0].v[0] = (float)i;
    g_api->set_string(&v[1], g_c[i].client);
    v[2].v[0] = money;
    g_api->fire_event(ev, 0u, v, 3);
}
// the offers shown: the first Offers ones not taken (an active one stays listed)
static int offer_at(int index) {
    uint32_t b[1];
    int max = g_api->component_actors(BOARD, b, 1) ? (int)lroundf(get_f(b[0], BOARD, "Offers", 3.0f)) : 3, k = 0;
    for (uint32_t i = 0; i < g_nc; i++) {
        if (g_c[i].state == C_DONE || g_c[i].state == C_FAILED) continue;
        if (k >= max) return -1;
        if (k++ == index) return (int)i;
    }
    return -1;
}
static bool accept(int i) {
    if (i < 0 || (uint32_t)i >= g_nc || g_c[i].state != C_OFFER) return false;
    Contract* c = &g_c[i];
    c->state = C_ACTIVE, c->deadline = days_now() + c->days, c->progress = 0.0f, c->delivered = 0.0f;
    if (c->kind != K_DELIVER) c->base = field_cells(c, &c->total);
    return true;
}

// --- the nodes ---
static void n_count(const RePluginValue* in, RePluginValue* out, void* user) {
    (void)user, (void)in;
    load();
    int n = 0;
    while (offer_at(n) >= 0) n++;
    out[0].v[0] = (float)n;
}
static void n_get(const RePluginValue* in, RePluginValue* out, void* user) {
    (void)user;
    load();
    int i = offer_at((int)lroundf(in[0].v[0]));
    char what[96];
    if (i < 0) {
        g_api->set_string(&out[0], ""), g_api->set_string(&out[1], "");
        return;
    }
    const Contract* c = &g_c[i];
    if (c->kind == K_DELIVER) snprintf(what, sizeof what, "Deliver %.0f kg of %s", c->amount, c->target);
    else snprintf(what, sizeof what, "%s %.0f%% of %s", KIND[c->kind], c->amount * 100.0f, c->target);
    g_api->set_string(&out[0], what), g_api->set_string(&out[1], c->client);
    out[2].v[0] = c->pay, out[3].v[0] = c->state == C_ACTIVE ? c->deadline - days_now() : -c->days; // (offered: its days, negative)
}
static void n_accept(const RePluginValue* in, RePluginValue* out, void* user) {
    (void)user;
    load();
    out[0].v[0] = accept(offer_at((int)lroundf(in[0].v[0]))) ? 1.0f : 0.0f;
}
static void n_progress(const RePluginValue* in, RePluginValue* out, void* user) {
    (void)user;
    load();
    int i = offer_at((int)lroundf(in[0].v[0]));
    out[0].v[0] = i >= 0 ? g_c[i].progress : 0.0f;
}

static void on_tick(float dt, bool playing, void* user) {
    (void)user, (void)dt;
    if (!playing) {
        g_loaded = false;
        return;
    }
    load();
    float now = days_now();
    // the delivery points: a stopped vehicle's cargo of an active Deliver contract's material
    uint32_t dp[8], nd = g_api->component_actors(DELIV, dp, 8);
    for (uint32_t d = 0; d < nd && d < 8; d++) {
        float pc[3];
        if (!g_api->actor_location(dp[d], pc)) continue;
        float range = get_f(dp[d], DELIV, "Range", 600.0f);
        uint32_t vs[32], nv = g_api->vehicles_list(vs, 32);
        for (uint32_t k = 0; k < nv && k < 32; k++) {
            float vp[3], st[8] = { 0 }, b[8] = { 0 };
            if (!g_api->actor_location(vs[k], vp) || hypotf(vp[0] - pc[0], vp[1] - pc[1]) > range || !g_api->vehicle_state(vs[k], st) || fabsf(st[0]) > 1.0f) continue;
            if (!g_api->bin_info(vs[k], b) || b[0] < 1.0f) continue;
            for (uint32_t i = 0; i < g_nc; i++) {
                Contract* c = &g_c[i];
                if (c->state != C_ACTIVE || c->kind != K_DELIVER || c->material != (int)b[3]) continue;
                c->delivered += g_api->bin_take(vs[k], fmaxf(c->amount - c->delivered, 0.0f));
                break;
            }
        }
    }
    for (uint32_t i = 0; i < g_nc; i++) {
        Contract* c = &g_c[i];
        if (c->state != C_ACTIVE) continue;
        if (c->kind == K_DELIVER) c->progress = c->amount > 0.0f ? fminf(c->delivered / c->amount, 1.0f) : 1.0f;
        else {
            uint32_t total = 0, cells = field_cells(c, &total);
            uint32_t todo = total > c->base ? total - c->base : 0;
            float need = c->amount * (float)todo;
            c->progress = need > 0.0f ? fminf((float)(cells > c->base ? cells - c->base : 0) / need, 1.0f) : 1.0f;
        }
        if (c->progress >= 0.999f) c->state = C_DONE, money_add(c->pay), fire("On Contract Done", (int)i, c->pay);
        else if (now > c->deadline) {
            uint32_t b[1];
            float pen = c->pay * (g_api->component_actors(BOARD, b, 1) ? get_f(b[0], BOARD, "Penalty", 10.0f) : 10.0f) / 100.0f;
            c->state = C_FAILED, money_add(-pen), fire("On Contract Failed", (int)i, pen);
        }
    }
}

static uint32_t save_write(void* buf, uint32_t cap, void* user) {
    (void)user;
    uint32_t need = 4 + g_nc * 24;
    if (!g_nc || cap < need) return 0;
    memcpy(buf, &g_nc, 4);
    for (uint32_t i = 0; i < g_nc; i++) {
        float r[6] = { (float)g_c[i].state, g_c[i].deadline, g_c[i].progress, g_c[i].delivered, (float)g_c[i].base, (float)g_c[i].total };
        memcpy((char*)buf + 4 + i * 24, r, 24);
    }
    return need;
}
static void save_read(const void* buf, uint32_t n, void* user) {
    (void)user;
    if (n < 4) return;
    load();
    uint32_t k;
    memcpy(&k, buf, 4);
    for (uint32_t i = 0; i < k && i < g_nc && 4 + (i + 1) * 24 <= n; i++) {
        float r[6];
        memcpy(r, (const char*)buf + 4 + i * 24, 24);
        g_c[i].state = (int)r[0], g_c[i].deadline = r[1], g_c[i].progress = r[2], g_c[i].delivered = r[3], g_c[i].base = (uint32_t)r[4], g_c[i].total = (uint32_t)r[5];
    }
}

RE_PLUGIN_EXPORT int re_plugin_init(const RePluginApi* api) {
    g_api = api;
    if (api->version < 2 || api->size < sizeof(RePluginApi)) return 1; // (an engine without the bins taken)
    const char* me = api->plugin;
    snprintf(g_me, sizeof g_me, "%s", me);
    bool ok = api->add_function(me, "Get Contract Count", "Farm|Contracts", "How many contracts the board shows (offered and running).", "o:int:Count", true, n_count, NULL);
    ok &= api->add_function(me, "Get Contract", "Farm|Contracts", "The board's contract at Index: its Job, its Client, its Pay and the Days left (an offer not taken: below 0, the days it gives).",
                            "i:int:Index,o:string:Job,o:string:Client,o:float:Pay,o:float:Days", true, n_get, NULL);
    ok &= api->add_function(me, "Accept Contract", "Farm|Contracts", "The board's contract at Index taken: its days to the deadline start.", "i:int:Index,o:bool:Accepted", false, n_accept, NULL);
    ok &= api->add_function(me, "Get Contract Progress", "Farm|Contracts", "How far the board's contract at Index is (0-1).", "i:int:Index,o:float:Progress", true, n_progress, NULL);
    ok &= api->add_event(me, "On Contract Done", "Farm|Contracts", "A contract was done in time: Pay into the farm's Money.", "o:int:Contract,o:string:Client,o:float:Pay");
    ok &= api->add_event(me, "On Contract Failed", "Farm|Contracts", "A contract's deadline passed: Penalty taken from the Money.", "o:int:Contract,o:string:Client,o:float:Penalty");
    ok &= api->add_component(me, BOARD, "Farm|Contracts", "The contracts board: Offers at a time (Content/Contracts.txt), a failed contract's Penalty (% of its pay).", "int:Offers=3,float:Penalty=10");
    ok &= api->add_component(me, FIELD, "Farm|Contracts", "A field for contracts (Width x Length cm around the actor; its actor's name is the contract's target).", "float:Width=4000,float:Length=4000");
    ok &= api->add_component(me, DELIV, "Farm|Contracts", "Where a Deliver contract's cargo goes: a vehicle stopped within Range (cm) gives its bin's material.", "float:Range=600");
    ok &= api->add_tick(me, on_tick, NULL);
    ok &= api->add_save_chunk(me, "S13C", save_write, save_read, NULL);
    return ok ? 0 : 2;
}
RE_PLUGIN_EXPORT void re_plugin_shutdown(void) {}
