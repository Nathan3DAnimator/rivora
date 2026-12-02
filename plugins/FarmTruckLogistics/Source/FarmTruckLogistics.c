// FarmTruckLogistics (S21, notas-dev/plugins-genero.md; API v2): loads between companies over the roads.
//  - a component, Company (a depot: a farm, a mill, a store): its cargo, its pay per km and its jobs done;
//  - a component, Logistics (on a truck): Take Job (from a company the truck stands at, Deliver Radius) to another: the
//    route along the traffic's Roads (its length: the pay at the source's Pay Per Km), the GPS (Get Route Next: the next
//    point, the km left, the turn ahead: -1 left, 0 straight, 1 right); stopped within Deliver Radius of the destination
//    it is delivered: Earned grows by the pay, less a late fee past Time Limit game hours (On Delivered);
//  - Get Job Offer lists jobs between the companies (each with the next one, round the list);
//  - nodes: Get Job Offer, Take Job, Cancel Job, Get Route Next, Get Logistics State; events On Delivered, On Job Taken.
#include <math.h>
#include <stdint.h>
#include <string.h>

#include "plugin_api.h"

static const RePluginApi* g_api;
#define CO "Company"
#define LG "Logistics"
#define MAXT 8
#define MAXP 64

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
static uint32_t get_a(uint32_t id, const char* comp, const char* field) {
    RePluginValue v;
    memset(&v, 0, sizeof v);
    return g_api->component_get(id, comp, field, &v) ? re_value_actor(&v) : 0;
}
static void set_a(uint32_t id, const char* comp, const char* field, uint32_t a) {
    RePluginValue v;
    memset(&v, 0, sizeof v);
    re_value_set_actor(&v, a);
    g_api->component_set(id, comp, field, &v);
}
static bool has(uint32_t id, const char* comp, const char* field) {
    RePluginValue v;
    return id && g_api->component_get(id, comp, field, &v);
}
static float d2(const float a[3], const float b[3]) { return sqrtf((a[0] - b[0]) * (a[0] - b[0]) + (a[1] - b[1]) * (a[1] - b[1])); }
static float game_hours(void) {
    float c[8];
    g_api->calendar_get(c);
    return c[7] * 24.0f;
}

// each truck's route (the points along the roads) and when it was asked
static struct { uint32_t id; float pts[MAXP][3]; uint32_t n; float len, t; } g_r[MAXT];
static uint32_t g_nr;
static int rslot(uint32_t id) {
    for (uint32_t i = 0; i < g_nr; i++)
        if (g_r[i].id == id) return (int)i;
    if (g_nr >= MAXT) return -1;
    memset(&g_r[g_nr], 0, sizeof g_r[0]);
    g_r[g_nr].id = id, g_r[g_nr].t = 1e9f;
    return (int)g_nr++;
}
static bool route(uint32_t truck, uint32_t to) {
    int s = rslot(truck);
    float a[3], b[3];
    if (s < 0 || !g_api->actor_location(truck, a) || !g_api->actor_location(to, b)) return false;
    g_r[s].n = g_api->road_route(a, b, g_r[s].pts, MAXP, &g_r[s].len), g_r[s].t = 0.0f;
    if (!g_r[s].n) { // (no roads: straight there)
        memcpy(g_r[s].pts[0], b, 12), g_r[s].n = 1, g_r[s].len = d2(a, b);
    }
    return true;
}

static void n_offer(const RePluginValue* in, RePluginValue* out, void* user) {
    (void)user;
    uint32_t cs[32], n = g_api->component_actors(CO, cs, 32);
    int i = (int)in[0].v[0];
    if (n < 2 || i < 0) return;
    uint32_t from = cs[(uint32_t)i % n], to = cs[((uint32_t)i + 1 + (uint32_t)i / n) % n];
    if (to == from) to = cs[((uint32_t)i + 1) % n];
    float a[3], b[3];
    g_api->actor_location(from, a), g_api->actor_location(to, b);
    float pts[MAXP][3], len = 0.0f;
    if (!g_api->road_route(a, b, pts, MAXP, &len)) len = d2(a, b);
    re_value_set_actor(&out[0], from), re_value_set_actor(&out[1], to);
    out[2].v[0] = len * 1e-5f * get_f(from, CO, "Pay Per Km", 3.0f) + get_f(from, CO, "Base Pay", 100.0f);
    out[3].v[0] = len * 1e-5f;
}
static void n_take(const RePluginValue* in, RePluginValue* out, void* user) {
    (void)user;
    uint32_t t = re_value_actor(&in[0]), from = re_value_actor(&in[1]), to = re_value_actor(&in[2]);
    float a[3], b[3];
    if (!has(t, LG, "On Job") || !has(from, CO, "Pay Per Km") || !has(to, CO, "Pay Per Km") || from == to) return;
    if (get_f(t, LG, "On Job", 0.0f) != 0.0f || !g_api->actor_location(t, a) || !g_api->actor_location(from, b)) return;
    if (d2(a, b) > get_f(t, LG, "Deliver Radius", 1500.0f)) return; // (pick the load up there)
    set_a(t, LG, "From", from), set_a(t, LG, "To", to), set_f(t, LG, "On Job", 1.0f), set_f(t, LG, "Taken At", game_hours());
    route(t, to);
    int s = rslot(t);
    float km = s >= 0 ? g_r[s].len * 1e-5f : 0.0f;
    set_f(t, LG, "Job Pay", km * get_f(from, CO, "Pay Per Km", 3.0f) + get_f(from, CO, "Base Pay", 100.0f));
    out[0].v[0] = 1.0f;
    RePluginValue e[2];
    memset(e, 0, sizeof e);
    re_value_set_actor(&e[0], t), re_value_set_actor(&e[1], to);
    g_api->fire_event("On Job Taken", t, e, 2);
}
static void n_cancel(const RePluginValue* in, RePluginValue* out, void* user) {
    (void)user, (void)out;
    uint32_t t = re_value_actor(&in[0]);
    if (has(t, LG, "On Job")) set_f(t, LG, "On Job", 0.0f), set_a(t, LG, "To", 0);
}
static void n_next(const RePluginValue* in, RePluginValue* out, void* user) {
    (void)user;
    uint32_t t = re_value_actor(&in[0]);
    int s = -1;
    for (uint32_t i = 0; i < g_nr; i++)
        if (g_r[i].id == t) s = (int)i;
    float p[3], rot[3];
    if (s < 0 || !g_r[s].n || get_f(t, LG, "On Job", 0.0f) == 0.0f || !g_api->actor_location(t, p) || !g_api->actor_rotation(t, rot)) return;
    // the next point: the first one not yet passed (within 1500 cm it counts as reached), the km left from there
    uint32_t k = 0;
    float best = 1e30f;
    for (uint32_t i = 0; i < g_r[s].n; i++) {
        float d = d2(p, g_r[s].pts[i]);
        if (d < best) best = d, k = i;
    }
    if (best < 1500.0f && k + 1 < g_r[s].n) k++;
    float left = d2(p, g_r[s].pts[k]);
    for (uint32_t i = k; i + 1 < g_r[s].n; i++) left += d2(g_r[s].pts[i], g_r[s].pts[i + 1]);
    memcpy(out[0].v, g_r[s].pts[k], 12);
    out[1].v[0] = left * 1e-5f;
    // the turn: the way to the point against the heading
    float want = atan2f(g_r[s].pts[k][1] - p[1], g_r[s].pts[k][0] - p[0]) * 57.29578f, dd = want - rot[1];
    while (dd > 180.0f) dd -= 360.0f;
    while (dd < -180.0f) dd += 360.0f;
    out[2].v[0] = dd > 25.0f ? -1.0f : dd < -25.0f ? 1.0f : 0.0f; // (yaw up: to the left)
}
static void n_state(const RePluginValue* in, RePluginValue* out, void* user) {
    (void)user;
    uint32_t t = re_value_actor(&in[0]);
    out[0].v[0] = get_f(t, LG, "On Job", 0.0f);
    re_value_set_actor(&out[1], get_a(t, LG, "To"));
    out[2].v[0] = get_f(t, LG, "Job Pay", 0.0f), out[3].v[0] = get_f(t, LG, "Earned", 0.0f);
}

static void on_tick(float dt, bool playing, void* user) {
    (void)user;
    if (!playing) {
        g_nr = 0;
        return;
    }
    uint32_t ts[MAXT], n = g_api->component_actors(LG, ts, MAXT);
    for (uint32_t i = 0; i < n && i < MAXT; i++) {
        uint32_t t = ts[i], to = get_a(t, LG, "To");
        if (get_f(t, LG, "On Job", 0.0f) == 0.0f || !to) continue;
        int s = rslot(t);
        if (s >= 0 && (g_r[s].t += dt) > 3.0f) route(t, to); // (the route again now and then: the truck took another way)
        float p[3], b[3], st[8];
        if (!g_api->actor_location(t, p) || !g_api->actor_location(to, b) || !g_api->vehicle_state(t, st)) continue;
        if (d2(p, b) > get_f(t, LG, "Deliver Radius", 1500.0f) || fabsf(st[0]) > 5.0f) continue;
        // delivered: the pay, a fee past the time limit
        float pay = get_f(t, LG, "Job Pay", 0.0f), took = game_hours() - get_f(t, LG, "Taken At", game_hours()), lim = get_f(t, LG, "Time Limit", 8.0f);
        if (lim > 0.0f && took > lim) pay *= 0.5f;
        set_f(t, LG, "Earned", get_f(t, LG, "Earned", 0.0f) + pay), set_f(t, LG, "On Job", 0.0f);
        set_f(to, CO, "Jobs Done", get_f(to, CO, "Jobs Done", 0.0f) + 1.0f);
        RePluginValue e[3];
        memset(e, 0, sizeof e);
        re_value_set_actor(&e[0], t), re_value_set_actor(&e[1], to), e[2].v[0] = pay;
        g_api->fire_event("On Delivered", t, e, 3);
    }
}

RE_PLUGIN_EXPORT int re_plugin_init(const RePluginApi* api) {
    g_api = api;
    if (api->version < 2 || api->size < sizeof(RePluginApi)) return 1;
    const char* me = api->plugin;
    bool ok = api->add_function(me, "Get Job Offer", "Farm|Logistics", "Job offer Index (0..): from a company to another, its pay and its km along the roads.",
                                "i:int:Index,o:actor:From,o:actor:To,o:float:Pay,o:float:Km", true, n_offer, NULL);
    ok &= api->add_function(me, "Take Job", "Farm|Logistics", "Truck takes the load from From (standing there, within Deliver Radius) to To. Taken: false otherwise or already on a job.",
                            "i:actor:Truck,i:actor:From,i:actor:To,o:bool:Taken", false, n_take, NULL);
    ok &= api->add_function(me, "Cancel Job", "Farm|Logistics", "Truck's job dropped.", "i:actor:Truck", false, n_cancel, NULL);
    ok &= api->add_function(me, "Get Route Next", "Farm|Logistics", "Truck's GPS: the next point of its route, the km left, the turn ahead (-1 left, 0 straight, 1 right).",
                            "i:actor:Truck,o:vector:Point,o:float:Km Left,o:int:Turn", true, n_next, NULL);
    ok &= api->add_function(me, "Get Logistics State", "Farm|Logistics", "Truck: on a job, its destination, the job's pay, all it earned.",
                            "i:actor:Truck,o:bool:On Job,o:actor:To,o:float:Job Pay,o:float:Earned", true, n_state, NULL);
    ok &= api->add_event(me, "On Job Taken", "Farm|Logistics", "A truck took a job (its destination).", "o:actor:Truck,o:actor:To");
    ok &= api->add_event(me, "On Delivered", "Farm|Logistics", "A truck delivered its load (where, the pay).", "o:actor:Truck,o:actor:To,o:float:Pay");
    ok &= api->add_component(me, CO, "Farm|Logistics", "A company (a farm, a mill, a store): its Cargo, Base Pay plus Pay Per Km for the jobs leaving it, the Jobs Done there.",
                             "string:Cargo=Grain,float:Base Pay=100,float:Pay Per Km=3,int:Jobs Done=0");
    ok &= api->add_component(me, LG, "Farm|Logistics", "A truck's jobs: delivered stopped within Deliver Radius of the destination; half pay past Time Limit game hours.",
                             "float:Deliver Radius=1500,float:Time Limit=8,bool:On Job=0,actor:From,actor:To,float:Job Pay=0,float:Taken At=0,float:Earned=0");
    ok &= api->add_tick(me, on_tick, NULL);
    return ok ? 0 : 2;
}
RE_PLUGIN_EXPORT void re_plugin_shutdown(void) {}
