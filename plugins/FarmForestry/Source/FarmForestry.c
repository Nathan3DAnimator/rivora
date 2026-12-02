// FarmForestry (S24, notas-dev/plugins-genero.md; API v2): felling, cutting into logs, a crane's grapple.
//  - a component, Tree (a standing trunk: its height Height cm): Chop takes Health; at 0 it falls away from the one
//    chopping (its base kept, swung down over Fall Seconds; On Tree Felled); Cut Into Logs cuts a felled tree into logs
//    of Log Length cm along where it lies (actors with physics, tagged Log; the tree gone; On Logs Cut);
//  - a component, Grapple (a forwarder's crane on a vehicle): Grab Log takes the nearest Log within Reach and holds it up
//    in front (Lift cm); Release Log drops it: within a Log Pile's Radius it is stacked there (On Log Stacked);
//  - a component, Log Pile (a landing by the road): Radius, its logs;
//  - nodes: Chop, Cut Into Logs, Grab Log, Release Log, Get Forestry State; events On Tree Felled, On Logs Cut,
//    On Log Stacked.
#include <math.h>
#include <stdint.h>
#include <stdio.h>
#include <string.h>

#include "plugin_api.h"

static const RePluginApi* g_api;
#define TRE "Tree"
#define GR "Grapple"
#define LP "Log Pile"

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
static void ev(const char* name, uint32_t a, uint32_t b, float x) {
    RePluginValue v[3];
    memset(v, 0, sizeof v);
    re_value_set_actor(&v[0], a), re_value_set_actor(&v[1], b), v[2].v[0] = x;
    g_api->fire_event(name, a, v, 3);
}

// the trees falling: their base, the way they fall (yaw), the time
static struct { uint32_t id; float base[3], yaw, t; } g_f[16];
static uint32_t g_nf;
static float g_stacked;

static void n_chop(const RePluginValue* in, RePluginValue* out, void* user) {
    (void)user;
    uint32_t t = re_value_actor(&in[0]), by = re_value_actor(&in[2]);
    if (!has(t, TRE, "Health") || get_f(t, TRE, "Felled", 0.0f) != 0.0f) return;
    float h = get_f(t, TRE, "Health", 100.0f) - in[1].v[0];
    set_f(t, TRE, "Health", h > 0.0f ? h : 0.0f);
    if (h > 0.0f || g_nf >= 16) return;
    // falling: away from the one chopping, about its base
    float c[3], b[3] = { 0, 0, 0 };
    g_api->actor_location(t, c);
    if (by) g_api->actor_location(by, b);
    float yaw = by ? atan2f(c[1] - b[1], c[0] - b[0]) : 0.0f, hh = get_f(t, TRE, "Height", 800.0f) * 0.5f;
    g_f[g_nf].id = t, g_f[g_nf].base[0] = c[0], g_f[g_nf].base[1] = c[1], g_f[g_nf].base[2] = c[2] - hh, g_f[g_nf].yaw = yaw, g_f[g_nf].t = 0.0f, g_nf++;
    set_f(t, TRE, "Felled", 1.0f), set_f(t, TRE, "Fall Yaw", yaw * 57.29578f);
    out[0].v[0] = 1.0f;
}
static void n_cut(const RePluginValue* in, RePluginValue* out, void* user) {
    (void)user;
    uint32_t t = re_value_actor(&in[0]);
    if (!has(t, TRE, "Health") || get_f(t, TRE, "Felled", 0.0f) < 2.0f) return; // (lying: Felled 2)
    float c[3], len = fmaxf(get_f(t, TRE, "Log Length", 400.0f), 50.0f), h = get_f(t, TRE, "Height", 800.0f), yaw = get_f(t, TRE, "Fall Yaw", 0.0f);
    float rad = get_f(t, TRE, "Radius", 25.0f);
    if (!g_api->actor_location(t, c)) return;
    int n = (int)(h / len);
    if (n < 1) n = 1;
    float dx = cosf(yaw * 0.01745329f), dy = sinf(yaw * 0.01745329f), seg = h / (float)n;
    int made = 0;
    for (int k = 0; k < n; k++) { // the logs along it, lying (a cylinder's length on its X: turned up 90 degrees)
        float off = ((float)k - (float)(n - 1) * 0.5f) * seg;
        float at[3] = { c[0] + dx * off, c[1] + dy * off, c[2] }, rot[3] = { 90.0f, yaw, 0.0f };
        float sc[3] = { rad / 50.0f, rad / 50.0f, seg * 0.95f / 100.0f }, col[3] = { 0.35f, 0.24f, 0.14f };
        char nm[48];
        snprintf(nm, sizeof nm, "Log_%u_%d", t, k);
        uint32_t lg = g_api->actor_spawn("", RE_SHAPE_CYLINDER, at, rot, sc, col, 3.14f * rad * rad * seg * 6e-4f, nm);
        if (lg) g_api->actor_tag_set(lg, "Log", true), made++;
    }
    g_api->actor_destroy(t);
    out[0].v[0] = (float)made;
    ev("On Logs Cut", t, 0, (float)made);
}
static uint32_t nearest_log(const float p[3], float reach) {
    uint32_t ls[64], n = g_api->actors_with_tag("Log", ls, 64), best = 0;
    float bd = reach;
    for (uint32_t i = 0; i < n && i < 64; i++) {
        float q[3];
        if (!g_api->actor_location(ls[i], q)) continue;
        float d = sqrtf((q[0] - p[0]) * (q[0] - p[0]) + (q[1] - p[1]) * (q[1] - p[1]));
        if (d < bd) bd = d, best = ls[i];
    }
    return best;
}
static void n_grab(const RePluginValue* in, RePluginValue* out, void* user) {
    (void)user;
    uint32_t v = re_value_actor(&in[0]);
    float p[3];
    if (!has(v, GR, "Reach") || get_a(v, GR, "Held") || !g_api->actor_location(v, p)) return;
    uint32_t lg = nearest_log(p, get_f(v, GR, "Reach", 800.0f));
    if (!lg) return;
    set_a(v, GR, "Held", lg);
    re_value_set_actor(&out[0], lg);
}
static void n_release(const RePluginValue* in, RePluginValue* out, void* user) {
    (void)user;
    uint32_t v = re_value_actor(&in[0]), lg = get_a(v, GR, "Held");
    if (!lg) return;
    set_a(v, GR, "Held", 0);
    float down[3] = { 0.0f, 0.0f, -10.0f }, q[3];
    g_api->physics_impulse(lg, down); // (it falls where it is)
    uint32_t ps[16], n = g_api->component_actors(LP, ps, 16);
    if (!g_api->actor_location(lg, q)) return;
    for (uint32_t i = 0; i < n && i < 16; i++) {
        float c[3];
        if (!g_api->actor_location(ps[i], c)) continue;
        if (sqrtf((q[0] - c[0]) * (q[0] - c[0]) + (q[1] - c[1]) * (q[1] - c[1])) > get_f(ps[i], LP, "Radius", 600.0f)) continue;
        set_f(ps[i], LP, "Logs", get_f(ps[i], LP, "Logs", 0.0f) + 1.0f);
        set_f(v, GR, "Loaded", get_f(v, GR, "Loaded", 0.0f) + 1.0f);
        g_api->actor_tag_set(lg, "Log", false), g_api->actor_tag_set(lg, "Log.Stacked", true);
        g_stacked += 1.0f;
        out[0].v[0] = 1.0f;
        ev("On Log Stacked", ps[i], lg, get_f(ps[i], LP, "Logs", 0.0f));
        return;
    }
}
static void n_state(const RePluginValue* in, RePluginValue* out, void* user) {
    (void)user, (void)in;
    uint32_t ls[64];
    out[0].v[0] = (float)g_api->actors_with_tag("Log", ls, 64), out[1].v[0] = g_stacked;
    uint32_t ts[64], n = g_api->component_actors(TRE, ts, 64), standing = 0;
    for (uint32_t i = 0; i < n && i < 64; i++) standing += get_f(ts[i], TRE, "Felled", 0.0f) == 0.0f;
    out[2].v[0] = (float)standing;
}

static void on_tick(float dt, bool playing, void* user) {
    (void)user;
    if (!playing) {
        g_nf = 0, g_stacked = 0.0f;
        return;
    }
    for (uint32_t i = 0; i < g_nf;) { // the falls: swung down about the base, faster as they go (a quarter turn)
        uint32_t t = g_f[i].id;
        float dur = fmaxf(get_f(t, TRE, "Fall Seconds", 1.6f), 0.1f), hh = get_f(t, TRE, "Height", 800.0f) * 0.5f, rad = get_f(t, TRE, "Radius", 25.0f);
        g_f[i].t += dt;
        float k = fminf(g_f[i].t / dur, 1.0f), a = k * k * 1.5707963f;
        float dx = cosf(g_f[i].yaw), dy = sinf(g_f[i].yaw);
        float at[3] = { g_f[i].base[0] + dx * sinf(a) * hh, g_f[i].base[1] + dy * sinf(a) * hh, g_f[i].base[2] + cosf(a) * hh + sinf(a) * rad };
        float rot[3] = { a * 57.29578f, g_f[i].yaw * 57.29578f, 0.0f };
        g_api->actor_set_location(t, at), g_api->actor_set_rotation(t, rot);
        if (k >= 1.0f) {
            set_f(t, TRE, "Felled", 2.0f);
            ev("On Tree Felled", t, 0, g_f[i].yaw * 57.29578f);
            g_f[i] = g_f[--g_nf];
            continue;
        }
        i++;
    }
    uint32_t vs[8], n = g_api->component_actors(GR, vs, 8);
    for (uint32_t i = 0; i < n && i < 8; i++) { // a held log: up in front of the crane
        uint32_t lg = get_a(vs[i], GR, "Held");
        float p[3], r[3];
        if (!lg || !g_api->actor_location(vs[i], p) || !g_api->actor_rotation(vs[i], r)) continue;
        float y = r[1] * 0.01745329f, f = get_f(vs[i], GR, "Hold Ahead", 300.0f);
        float at[3] = { p[0] + cosf(y) * f, p[1] + sinf(y) * f, p[2] + get_f(vs[i], GR, "Lift", 250.0f) }, rot[3] = { 90.0f, r[1] + 90.0f, 0.0f };
        g_api->actor_set_location(lg, at), g_api->actor_set_rotation(lg, rot);
    }
}

RE_PLUGIN_EXPORT int re_plugin_init(const RePluginApi* api) {
    g_api = api;
    if (api->version < 2 || api->size < sizeof(RePluginApi)) return 1;
    const char* me = api->plugin;
    bool ok = api->add_function(me, "Chop", "Farm|Forestry", "Damage to Tree (a saw's, an axe's) by By: at 0 health it falls away from By. Felled: it started falling now.",
                                "i:actor:Tree,i:float:Damage,i:actor:By,o:bool:Felled", false, n_chop, NULL);
    ok &= api->add_function(me, "Cut Into Logs", "Farm|Forestry", "A felled Tree, lying, cut into logs of its Log Length (actors with physics, tagged Log). Logs: how many.", "i:actor:Tree,o:int:Logs", false, n_cut, NULL);
    ok &= api->add_function(me, "Grab Log", "Farm|Forestry", "Vehicle's grapple takes the nearest log within Reach. Log: the one taken (none: nothing near).", "i:actor:Vehicle,o:actor:Log", false, n_grab, NULL);
    ok &= api->add_function(me, "Release Log", "Farm|Forestry", "Vehicle's grapple lets its log go: on a Log Pile, it is stacked. Stacked: true there.", "i:actor:Vehicle,o:bool:Stacked", false, n_release, NULL);
    ok &= api->add_function(me, "Get Forestry State", "Farm|Forestry", "The loose logs, the logs stacked, the trees still standing.", "o:int:Logs,o:int:Stacked,o:int:Standing", true, n_state, NULL);
    ok &= api->add_event(me, "On Tree Felled", "Farm|Forestry", "A tree lies on the ground (the way it fell, deg).", "o:actor:Tree,o:actor:By,o:float:Yaw");
    ok &= api->add_event(me, "On Logs Cut", "Farm|Forestry", "A tree was cut into logs (how many).", "o:actor:Tree,o:actor:By,o:float:Logs");
    ok &= api->add_event(me, "On Log Stacked", "Farm|Forestry", "A log was put on a pile (the pile's count).", "o:actor:Pile,o:actor:Log,o:float:Logs");
    ok &= api->add_component(me, TRE, "Farm|Forestry", "A tree to fell: Health, its Height and Radius (cm), Fall Seconds, Log Length for its logs.",
                             "float:Health=100,float:Height=800,float:Radius=25,float:Fall Seconds=1.6,float:Log Length=400,int:Felled=0,float:Fall Yaw=0");
    ok &= api->add_component(me, GR, "Farm|Forestry", "A forwarder's grapple: logs within Reach taken and held Hold Ahead cm in front, Lift cm up; Loaded counts the ones stacked.",
                             "float:Reach=800,float:Hold Ahead=300,float:Lift=250,actor:Held,int:Loaded=0");
    ok &= api->add_component(me, LP, "Farm|Forestry", "A log pile (a landing): logs dropped within Radius are stacked there.", "float:Radius=600,int:Logs=0");
    ok &= api->add_tick(me, on_tick, NULL);
    return ok ? 0 : 2;
}
RE_PLUGIN_EXPORT void re_plugin_shutdown(void) {}
