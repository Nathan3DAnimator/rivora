// FarmTrafficRules (S23, notas-dev/plugins-genero.md; API v2): the road's rules for the player's vehicles.
//  - a component, Traffic Rules (on a vehicle): on the traffic's Roads it knows the limit of the lane it drives; over it by
//    more than Speed Tolerance for 2 s, a speeding ticket (Speed Fine; again only after 10 s); crossing a stop line on
//    red, a red light ticket (Red Fine); driving against a one-way lane 3 s, a wrong-way ticket (Red Fine); Fines and the
//    tickets counted (On Ticket: the kind 0 speed, 1 red light, 2 wrong way, 3 speed camera, and the amount);
//  - a component, Speed Camera (a pole by a road): a vehicle with Traffic Rules passing within Radius over its Limit gets
//    a ticket (once a pass);
//  - nodes: Get Road Info, Get Traffic Record, Pay Fines.
#include <math.h>
#include <stdint.h>
#include <string.h>

#include "plugin_api.h"

static const RePluginApi* g_api;
#define TR_ "Traffic Rules"
#define SC "Speed Camera"
enum { K_SPEED = 0, K_RED, K_WRONG, K_CAMERA };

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
static bool has(uint32_t id) {
    RePluginValue v;
    return id && g_api->component_get(id, TR_, "Fines", &v);
}

static struct { uint32_t id; float over_t, since_speed, wrong_t, last_line; bool have_line, cam_in[16]; } g_v[8];
static uint32_t g_nv;

static void ticket(uint32_t v, int kind, float amount) {
    set_f(v, TR_, "Fines", get_f(v, TR_, "Fines", 0.0f) + amount);
    set_f(v, TR_, "Tickets", get_f(v, TR_, "Tickets", 0.0f) + 1.0f);
    if (kind == K_RED) set_f(v, TR_, "Red Lights", get_f(v, TR_, "Red Lights", 0.0f) + 1.0f);
    RePluginValue e[3];
    memset(e, 0, sizeof e);
    re_value_set_actor(&e[0], v), e[1].v[0] = (float)kind, e[2].v[0] = amount;
    g_api->fire_event("On Ticket", v, e, 3);
}

static void n_info(const RePluginValue* in, RePluginValue* out, void* user) {
    (void)user;
    uint32_t v = re_value_actor(&in[0]);
    float p[3], r[3], o[8];
    if (!v || !g_api->actor_location(v, p) || !g_api->actor_rotation(v, r) || !g_api->road_info(p, r[1], o)) return;
    out[0].v[0] = 1.0f, out[1].v[0] = o[0], out[2].v[0] = o[3], out[3].v[0] = o[2];
}
static void n_record(const RePluginValue* in, RePluginValue* out, void* user) {
    (void)user;
    uint32_t v = re_value_actor(&in[0]);
    out[0].v[0] = get_f(v, TR_, "Fines", 0.0f), out[1].v[0] = get_f(v, TR_, "Tickets", 0.0f), out[2].v[0] = get_f(v, TR_, "Red Lights", 0.0f);
}
static void n_pay(const RePluginValue* in, RePluginValue* out, void* user) {
    (void)user;
    uint32_t v = re_value_actor(&in[0]);
    if (!has(v)) return;
    out[0].v[0] = get_f(v, TR_, "Fines", 0.0f);
    set_f(v, TR_, "Fines", 0.0f);
}

static void on_tick(float dt, bool playing, void* user) {
    (void)user;
    if (!playing) {
        g_nv = 0;
        return;
    }
    uint32_t vs[8], n = g_api->component_actors(TR_, vs, 8), cams[16], nc = g_api->component_actors(SC, cams, 16);
    for (uint32_t i = 0; i < n && i < 8; i++) {
        uint32_t v = vs[i];
        int s = -1;
        for (uint32_t k = 0; k < g_nv; k++)
            if (g_v[k].id == v) s = (int)k;
        if (s < 0 && g_nv < 8) s = (int)g_nv++, memset(&g_v[s], 0, sizeof g_v[0]), g_v[s].id = v, g_v[s].since_speed = 1e9f;
        float p[3], r[3], st[8], o[8];
        if (s < 0 || !g_api->actor_location(v, p) || !g_api->actor_rotation(v, r) || !g_api->vehicle_state(v, st)) continue;
        float kmh = fabsf(st[0]);
        g_v[s].since_speed += dt;
        bool on_road = g_api->road_info(p, r[1], o) && fabsf(o[1]) < 600.0f;
        if (on_road) {
            // speeding: over the limit by the tolerance for 2 s; a ticket at most every 10 s
            if (kmh > o[0] + get_f(v, TR_, "Speed Tolerance", 10.0f)) g_v[s].over_t += dt;
            else g_v[s].over_t = 0.0f;
            if (g_v[s].over_t > 2.0f && g_v[s].since_speed > 10.0f) g_v[s].since_speed = 0.0f, ticket(v, K_SPEED, get_f(v, TR_, "Speed Fine", 100.0f));
            // the stop line crossed (its distance from + to -) on red
            if (g_v[s].have_line && g_v[s].last_line > 0.0f && o[2] <= 0.0f && o[2] > -800.0f && o[3] == 0.0f && kmh > 3.0f) ticket(v, K_RED, get_f(v, TR_, "Red Fine", 300.0f));
            g_v[s].last_line = o[2], g_v[s].have_line = true;
            // the wrong way
            if (o[4] != 0.0f && kmh > 3.0f) g_v[s].wrong_t += dt;
            else g_v[s].wrong_t = 0.0f;
            if (g_v[s].wrong_t > 3.0f) g_v[s].wrong_t = -30.0f, ticket(v, K_WRONG, get_f(v, TR_, "Red Fine", 300.0f));
        } else
            g_v[s].have_line = false, g_v[s].over_t = 0.0f;
        // the speed cameras: once a pass within their radius over their limit
        for (uint32_t c = 0; c < nc && c < 16; c++) {
            float cp[3];
            if (!g_api->actor_location(cams[c], cp)) continue;
            float d = sqrtf((cp[0] - p[0]) * (cp[0] - p[0]) + (cp[1] - p[1]) * (cp[1] - p[1]));
            bool in = d < get_f(cams[c], SC, "Radius", 1500.0f);
            if (in && !g_v[s].cam_in[c] && kmh > get_f(cams[c], SC, "Limit", 50.0f)) {
                ticket(v, K_CAMERA, get_f(v, TR_, "Speed Fine", 100.0f));
                set_f(cams[c], SC, "Flashes", get_f(cams[c], SC, "Flashes", 0.0f) + 1.0f);
            }
            g_v[s].cam_in[c] = in;
        }
    }
}

RE_PLUGIN_EXPORT int re_plugin_init(const RePluginApi* api) {
    g_api = api;
    if (api->version < 2 || api->size < sizeof(RePluginApi)) return 1;
    const char* me = api->plugin;
    bool ok = api->add_function(me, "Get Road Info", "Farm|Traffic Rules", "The road under Vehicle: whether it is on one, its speed limit (km/h), its signal ahead (1 green, 0 red, -1 none) and the cm to its stop line.",
                                "i:actor:Vehicle,o:bool:On Road,o:float:Limit,o:int:Signal,o:float:To Stop Line", true, n_info, NULL);
    ok &= api->add_function(me, "Get Traffic Record", "Farm|Traffic Rules", "Vehicle's fines to pay, its tickets and its red lights run.", "i:actor:Vehicle,o:float:Fines,o:int:Tickets,o:int:Red Lights", true, n_record, NULL);
    ok &= api->add_function(me, "Pay Fines", "Farm|Traffic Rules", "Vehicle's fines paid (Paid: how much; the game takes it from the money).", "i:actor:Vehicle,o:float:Paid", false, n_pay, NULL);
    ok &= api->add_event(me, "On Ticket", "Farm|Traffic Rules", "A ticket: its Kind (0 speeding, 1 red light, 2 wrong way, 3 speed camera) and the amount.", "o:actor:Vehicle,o:int:Kind,o:float:Amount");
    ok &= api->add_component(me, TR_, "Farm|Traffic Rules", "The road's rules for a vehicle: speeding past Speed Tolerance (Speed Fine), red lights and the wrong way (Red Fine); its Fines and Tickets.",
                             "float:Speed Tolerance=10,float:Speed Fine=100,float:Red Fine=300,float:Fines=0,int:Tickets=0,int:Red Lights=0");
    ok &= api->add_component(me, SC, "Farm|Traffic Rules", "A speed camera: a vehicle passing within Radius over Limit (km/h) gets a ticket.", "float:Radius=1500,float:Limit=50,int:Flashes=0");
    ok &= api->add_tick(me, on_tick, NULL);
    return ok ? 0 : 2;
}
RE_PLUGIN_EXPORT void re_plugin_shutdown(void) {}
