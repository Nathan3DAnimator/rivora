// FarmWorkshop (S11, notas-dev/plugins-genero.md; API v2, N5's parts): a workshop's bay.
//  - a component, Workshop, on an actor (the bay's middle; Bay Length x Bay Width cm along its yaw): a vehicle parked in
//    it goes up on the lift (Lift Up: held still, Lift Height cm up, its wheels free) and down again;
//  - its Terminal (an actor with a Widget Component: N7) shows the diagnosis in its "Report" text and works by its
//    Buttons: "Lift" (up / down), "Remove" (the worst part off), "Buy" (a new one of it on the shelf), "Install" (the
//    spare on the shelf into its place); the money in its "Money" text;
//  - nodes: Diagnose (every part's health: the report, the worst), Remove Part (taken off: a loose actor with physics
//    that falls), Buy Part (a new one at the Shelf, its price by kind from Money: false without the money), Install
//    Part (a piece near its place, within 3 m, put on: a new one at full health, an old one at its own), Set Lift;
//  - events On Part Removed, On Part Bought, On Part Installed.
#include <math.h>
#include <stdint.h>
#include <stdio.h>
#include <string.h>

#include "plugin_api.h"

static const RePluginApi* g_api;
#define COMP "Workshop"
#define MAXW 8
#define MAXPIECE 64

typedef struct Piece { uint32_t actor, vehicle; int part; float health; } Piece; // (the pieces taken off or bought: their health)
static Piece g_piece[MAXPIECE];
static uint32_t g_npiece;
static struct { uint32_t ws, vehicle; } g_held[MAXW];
static uint32_t g_nheld;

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
// the money: the farm's (Farm: Economy) when it has one, else the workshop's own Money
static uint32_t eco(void) {
    uint32_t e[1];
    return g_api->component_actors("Farm Economy", e, 1) ? e[0] : 0u;
}
static float money_of(uint32_t ws) {
    uint32_t e = eco();
    RePluginValue v;
    memset(&v, 0, sizeof v);
    if (e && g_api->component_get(e, "Farm Economy", "Money", &v)) return v.v[0];
    return get_f(ws, "Money", 0.0f);
}
static void money_set(uint32_t ws, float x) {
    uint32_t e = eco();
    RePluginValue v;
    memset(&v, 0, sizeof v);
    v.v[0] = x;
    if (e) g_api->component_set(e, "Farm Economy", "Money", &v);
    else set_f(ws, "Money", x);
}
static void fire(const char* ev, uint32_t veh, const char* part, uint32_t piece) {
    RePluginValue v[3];
    memset(v, 0, sizeof v);
    re_value_set_actor(&v[0], veh);
    g_api->set_string(&v[1], part);
    re_value_set_actor(&v[2], piece);
    g_api->fire_event(ev, veh, v, 3);
}
static Piece* piece_of(uint32_t actor) {
    for (uint32_t i = 0; i < g_npiece; i++)
        if (g_piece[i].actor == actor) return &g_piece[i];
    return NULL;
}
static void piece_add(uint32_t actor, uint32_t veh, int part, float hp) {
    if (!actor) return;
    Piece* p = piece_of(actor);
    if (!p && g_npiece < MAXPIECE) p = &g_piece[g_npiece++];
    else if (!p) p = &g_piece[0]; // (full: the oldest one forgotten)
    p->actor = actor, p->vehicle = veh, p->part = part, p->health = hp;
}
// the vehicle in a workshop's bay (the nearest one inside it; 0: none)
static uint32_t in_bay(uint32_t ws) {
    float c[3], yaw = 0.0f;
    if (!g_api->actor_location(ws, c)) return 0;
    g_api->actor_yaw(ws, &yaw);
    float L = get_f(ws, "Bay Length", 900.0f) * 0.5f, W = get_f(ws, "Bay Width", 500.0f) * 0.5f;
    float cy = cosf(yaw * 0.0174533f), sy = sinf(yaw * 0.0174533f), best = 1e30f;
    uint32_t ids[32], n = g_api->vehicles_list(ids, 32), got = 0;
    for (uint32_t i = 0; i < n && i < 32; i++) {
        float p[3];
        if (!g_api->actor_location(ids[i], p)) continue;
        float dx = p[0] - c[0], dy = p[1] - c[1], a = dx * cy + dy * sy, b = -dx * sy + dy * cy;
        if (fabsf(a) <= L && fabsf(b) <= W && a * a + b * b < best) best = a * a + b * b, got = ids[i];
    }
    return got;
}
static bool repairable(int kind) { return kind == RE_VPART_WHEEL || kind == RE_VPART_ENGINE || kind == RE_VPART_GEARBOX || kind == RE_VPART_TOOL; }
static float price_of(uint32_t ws, int kind) {
    return kind == RE_VPART_WHEEL ? get_f(ws, "Wheel Price", 450.0f) : kind == RE_VPART_ENGINE ? get_f(ws, "Engine Price", 9000.0f)
         : kind == RE_VPART_GEARBOX ? get_f(ws, "Gearbox Price", 4000.0f) : get_f(ws, "Tool Price", 300.0f);
}
// every part's health into the report ("Wheel_RL 0% BROKEN, Engine 82%, ..."): the worst one (-1: none)
static int diagnose(uint32_t veh, char* report, size_t cap, float* worst_hp) {
    uint32_t n = g_api->part_count(veh);
    int worst = -1;
    float wh = 2.0f;
    size_t at = 0;
    if (report && cap) report[0] = 0;
    for (uint32_t k = 0; k < n; k++) {
        float s[8];
        if (!g_api->part_state(veh, (int)k, s) || !repairable((int)s[0])) continue;
        const char* name = g_api->part_name(veh, (int)k);
        if (report && at + 2 < cap)
            at += (size_t)snprintf(report + at, cap - at, "%s%s %.0f%%%s", at ? ", " : "", name, s[1] * 100.0f, s[2] != 0.0f ? " OFF" : s[3] != 0.0f ? " BROKEN" : "");
        if (at >= cap) at = cap - 1;
        float h = s[2] != 0.0f ? -1.0f : s[1]; // (one taken off first: it waits for its new one)
        if (h < wh) wh = h, worst = (int)k;
    }
    if (worst_hp) *worst_hp = wh < 0.0f ? 0.0f : wh > 1.0f ? 1.0f : wh;
    return worst;
}
static uint32_t remove_part(uint32_t veh, int k) {
    float st[8] = { 0 }, s[8];
    if (k < 0 || !g_api->vehicle_state(veh, st) || fabsf(st[0]) > 1.0f || !g_api->part_state(veh, k, s) || s[2] != 0.0f) return 0; // (stopped; on)
    uint32_t piece = g_api->part_detach(veh, k);
    if (piece) piece_add(piece, veh, k, s[1]), fire("On Part Removed", veh, g_api->part_name(veh, k), piece);
    return piece;
}
static uint32_t buy_part(uint32_t ws, uint32_t veh, int k) {
    float s[8], c[3], yaw = 0.0f;
    if (k < 0 || !g_api->part_state(veh, k, s) || !g_api->actor_location(ws, c)) return 0;
    float price = price_of(ws, (int)s[0]), money = money_of(ws);
    if (money < price) return 0;
    g_api->actor_yaw(ws, &yaw);
    // the shelf: Shelf Side cm to the bay's right (its yaw), 60 cm up; a little apart for each one bought
    float side = get_f(ws, "Shelf Side", 350.0f), sy = sinf(yaw * 0.0174533f), cy = cosf(yaw * 0.0174533f), along = (float)(g_npiece % 4) * 120.0f - 180.0f;
    float at[3] = { c[0] + sy * side + cy * along, c[1] - cy * side + sy * along, c[2] + 60.0f };
    uint32_t piece = g_api->part_spare(veh, k, at);
    if (!piece) return 0;
    money_set(ws, money - price);
    piece_add(piece, veh, k, 1.0f);
    fire("On Part Bought", veh, g_api->part_name(veh, k), piece);
    return piece;
}
static bool install(uint32_t veh, int k, uint32_t piece) {
    float pos[3], pp[3];
    Piece* p = piece_of(piece);
    if (k < 0 || !piece || !g_api->part_pos(veh, k, pos) || !g_api->actor_location(piece, pp)) return false;
    float d = sqrtf((pp[0] - pos[0]) * (pp[0] - pos[0]) + (pp[1] - pos[1]) * (pp[1] - pos[1]) + (pp[2] - pos[2]) * (pp[2] - pos[2]));
    if (d > 300.0f) return false; // (brought to its place first: within 3 m)
    float hp = p ? p->health : 1.0f;
    if (!g_api->part_attach(veh, k, piece, hp)) return false;
    if (p) *p = g_piece[--g_npiece];
    fire("On Part Installed", veh, g_api->part_name(veh, k), piece);
    return true;
}
// the newest piece bought for that part (the shelf's), else the one taken off
static uint32_t piece_for(uint32_t veh, int k) {
    uint32_t got = 0;
    float best = -1.0f;
    for (uint32_t i = 0; i < g_npiece; i++)
        if (g_piece[i].vehicle == veh && g_piece[i].part == k && g_api->actor_valid(g_piece[i].actor) && g_piece[i].health > best) best = g_piece[i].health, got = g_piece[i].actor;
    return got;
}
static void lift(uint32_t ws, bool up) {
    set_f(ws, "Lift Up", up ? 1.0f : 0.0f);
}

// --- the nodes ---
static void n_diag(const RePluginValue* in, RePluginValue* out, void* user) {
    (void)user;
    uint32_t veh = re_value_actor(&in[0]);
    char rep[512];
    float hp = 1.0f;
    int w = diagnose(veh, rep, sizeof rep, &hp);
    g_api->set_string(&out[0], rep);
    g_api->set_string(&out[1], w >= 0 ? g_api->part_name(veh, w) : "");
    out[2].v[0] = hp;
}
static void n_remove(const RePluginValue* in, RePluginValue* out, void* user) {
    (void)user;
    uint32_t veh = re_value_actor(&in[0]);
    re_value_set_actor(&out[0], remove_part(veh, g_api->part_index(veh, re_value_string(&in[1]))));
}
static void n_buy(const RePluginValue* in, RePluginValue* out, void* user) {
    (void)user;
    uint32_t ws = re_value_actor(&in[0]), veh = re_value_actor(&in[1]);
    uint32_t p = buy_part(ws, veh, g_api->part_index(veh, re_value_string(&in[2])));
    re_value_set_actor(&out[0], p);
    out[1].v[0] = p ? 1.0f : 0.0f;
}
static void n_install(const RePluginValue* in, RePluginValue* out, void* user) {
    (void)user;
    uint32_t veh = re_value_actor(&in[0]);
    out[0].v[0] = install(veh, g_api->part_index(veh, re_value_string(&in[1])), re_value_actor(&in[2])) ? 1.0f : 0.0f;
}
static void n_lift(const RePluginValue* in, RePluginValue* out, void* user) {
    (void)user, (void)out;
    lift(re_value_actor(&in[0]), in[1].v[0] != 0.0f);
}

static void on_tick(float dt, bool playing, void* user) {
    (void)user, (void)dt;
    if (!playing) {
        g_npiece = g_nheld = 0;
        return;
    }
    uint32_t ws[MAXW], n = g_api->component_actors(COMP, ws, MAXW);
    for (uint32_t i = 0; i < n && i < MAXW; i++) {
        uint32_t veh = in_bay(ws[i]);
        bool up = get_f(ws[i], "Lift Up", 0.0f) != 0.0f;
        // the lift: the one in the bay held up; the one it held let go when it comes down (or left)
        uint32_t* held = NULL;
        for (uint32_t h = 0; h < g_nheld; h++)
            if (g_held[h].ws == ws[i]) held = &g_held[h].vehicle;
        if (!held && g_nheld < MAXW) g_held[g_nheld].ws = ws[i], g_held[g_nheld].vehicle = 0, held = &g_held[g_nheld++].vehicle;
        if (held) {
            if (up && veh) g_api->vehicle_hold(veh, true, get_f(ws[i], "Lift Height", 120.0f)), *held = veh;
            else if (*held) {
                float r = 0.0f;
                if (!g_api->vehicle_held(*held, &r) || r <= 2.0f) g_api->vehicle_hold(*held, false, 0.0f), *held = 0; // (down: let go)
                else g_api->vehicle_hold(*held, true, 0.0f);                                                          // (coming down)
            }
        }
        // its terminal: the report and the money shown; its buttons
        RePluginValue tv;
        memset(&tv, 0, sizeof tv);
        uint32_t term = g_api->component_get(ws[i], COMP, "Terminal", &tv) ? re_value_actor(&tv) : 0u;
        if (!term || !g_api->actor_valid(term)) continue;
        char rep[512], money[48];
        float hp = 1.0f;
        int worst = veh ? diagnose(veh, rep, sizeof rep, &hp) : -1;
        g_api->widget_text(term, "Report", veh ? rep : "No vehicle in the bay");
        snprintf(money, sizeof money, "%.0f", money_of(ws[i]));
        g_api->widget_text(term, "Money", money);
        if (g_api->widget_clicked(term, "Lift")) lift(ws[i], !up);
        if (veh && worst >= 0 && g_api->widget_clicked(term, "Remove")) remove_part(veh, worst);
        if (veh && worst >= 0 && g_api->widget_clicked(term, "Buy")) buy_part(ws[i], veh, worst);
        if (veh && worst >= 0 && g_api->widget_clicked(term, "Install")) {
            uint32_t p = piece_for(veh, worst);
            float pos[3];
            if (p && g_api->part_pos(veh, worst, pos)) g_api->actor_set_location(p, pos), install(veh, worst, p); // (the mechanic carries it there)
        }
    }
}

RE_PLUGIN_EXPORT int re_plugin_init(const RePluginApi* api) {
    g_api = api;
    if (api->version < 2 || api->size < sizeof(RePluginApi)) return 1; // (an engine without the parts' life)
    const char* me = api->plugin;
    bool ok = api->add_function(me, "Diagnose", "Farm|Workshop", "Every part of Vehicle (its wheels, engine, gearbox, tools): a Report of their health, the Worst Part and its Health.",
                                "i:actor:Vehicle,o:string:Report,o:string:Worst Part,o:float:Health", true, n_diag, NULL);
    ok &= api->add_function(me, "Remove Part", "Farm|Workshop", "Takes Vehicle's Part off (Vehicle stopped): it becomes a loose Piece with physics that falls.",
                            "i:actor:Vehicle,i:string:Part,o:actor:Piece", false, n_remove, NULL);
    ok &= api->add_function(me, "Buy Part", "Farm|Workshop", "A new Part for Vehicle on Workshop's shelf, its price taken from the Workshop's Money (Bought false: not enough money).",
                            "i:actor:Workshop,i:actor:Vehicle,i:string:Part,o:actor:Piece,o:bool:Bought", false, n_buy, NULL);
    ok &= api->add_function(me, "Install Part", "Farm|Workshop", "Puts Piece (a new one, or the one taken off) on Vehicle in Part's place: it must be within 3 m of it.",
                            "i:actor:Vehicle,i:string:Part,i:actor:Piece,o:bool:Installed", false, n_install, NULL);
    ok &= api->add_function(me, "Set Lift", "Farm|Workshop", "Workshop's lift up (the vehicle in its bay held, its wheels free) or down.", "i:actor:Workshop,i:bool:Up", false, n_lift, NULL);
    ok &= api->add_event(me, "On Part Removed", "Farm|Workshop", "Vehicle's Part was taken off: Piece lies where it fell.", "o:actor:Vehicle,o:string:Part,o:actor:Piece");
    ok &= api->add_event(me, "On Part Bought", "Farm|Workshop", "A new Part for Vehicle is on the shelf: Piece.", "o:actor:Vehicle,o:string:Part,o:actor:Piece");
    ok &= api->add_event(me, "On Part Installed", "Farm|Workshop", "Piece was put on Vehicle as its Part.", "o:actor:Vehicle,o:string:Part,o:actor:Piece");
    ok &= api->add_component(me, COMP, "Farm|Workshop",
                             "A workshop's bay (Bay Length x Bay Width cm, along the actor): the lift (Lift Up, Lift Height cm), the shop's Money (the farm's with Farm: Economy) and the prices by kind, the shelf Shelf Side cm to the right; its Terminal (a Widget Component: Report and Money texts, Lift, Remove, Buy and Install buttons).",
                             "float:Bay Length=900,float:Bay Width=500,float:Lift Height=120,bool:Lift Up=0,float:Money=5000,float:Wheel Price=450,float:Engine Price=9000,float:Gearbox Price=4000,float:Tool Price=300,float:Shelf Side=350,actor:Terminal");
    ok &= api->add_tick(me, on_tick, NULL);
    return ok ? 0 : 2;
}
RE_PLUGIN_EXPORT void re_plugin_shutdown(void) {}
