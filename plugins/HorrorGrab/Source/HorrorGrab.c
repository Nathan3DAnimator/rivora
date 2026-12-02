// HorrorGrab (T12, notas-dev/plugins-genero.md; API v2): hands that reach out and pull.
//  - a component, Grab Tool (on the player): Grab reaches Reach cm along the view (a cone of 15 degrees) for the nearest
//    thing it can take: an actor tagged Grabbable or with a Cable Plug is pulled to the hands and held Hold Distance in
//    front of the view (Release lets it go, thrown with Force); an actor tagged SwingPoint flings the player toward it and up
//    (Swing Speed: a swing across a gap);
//  - a component, Cable Plug (a plug on a cable): held within Socket Range of a Power Socket it plugs in;
//  - a component, Power Socket: plugged, it powers its Target (an Interaction device set active: a door, a lift, a light
//    switch) and fires On Powered;
//  - nodes: Grab, Release, Get Grab State; events On Grabbed, On Powered, On Swing.
#include <math.h>
#include <stdint.h>
#include <string.h>

#include "plugin_api.h"

static const RePluginApi* g_api;
#define GT "Grab Tool"
#define CP "Cable Plug"
#define PS "Power Socket"
#define MAXG 64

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
static uint32_t tool(void) {
    uint32_t p = g_api->player_pawn();
    return has(p, GT, "Reach") ? p : 0;
}
static void ev2(const char* name, uint32_t a, uint32_t b) {
    RePluginValue v[2];
    memset(v, 0, sizeof v);
    re_value_set_actor(&v[0], a), re_value_set_actor(&v[1], b);
    g_api->fire_event(name, a, v, 2);
}

// the best target in the cone: score by the angle and the distance
static uint32_t pick(const float vp[3], const float vf[3], float reach, bool* swing) {
    uint32_t cand[MAXG * 2], n = g_api->actors_with_tag("Grabbable", cand, MAXG), best = 0;
    n += g_api->component_actors(CP, cand + (n < MAXG ? n : MAXG), MAXG);
    uint32_t sw[MAXG], ns = g_api->actors_with_tag("SwingPoint", sw, MAXG);
    float best_s = 1e30f;
    for (uint32_t i = 0; i < n + ns && i < MAXG * 2 + MAXG; i++) {
        uint32_t a = i < n ? cand[i] : sw[i - n];
        float at[3];
        if (!g_api->actor_location(a, at)) continue;
        float d[3] = { at[0] - vp[0], at[1] - vp[1], at[2] - vp[2] }, l = sqrtf(d[0] * d[0] + d[1] * d[1] + d[2] * d[2]);
        if (l < 1.0f || l > reach) continue;
        float c = (d[0] * vf[0] + d[1] * vf[1] + d[2] * vf[2]) / l;
        if (c < 0.966f) continue; // (15 degrees)
        float score = l * (2.0f - c);
        if (score < best_s) best_s = score, best = a, *swing = i >= n;
    }
    return best;
}

static void n_grab(const RePluginValue* in, RePluginValue* out, void* user) {
    (void)user, (void)in;
    uint32_t p = tool();
    float vp[3], vf[3];
    if (!p || get_a(p, GT, "Held") || !g_api->player_view(vp, vf)) return;
    bool swing = false;
    uint32_t t = pick(vp, vf, get_f(p, GT, "Reach", 600.0f), &swing);
    if (!t) return;
    set_f(p, GT, "Grabs", get_f(p, GT, "Grabs", 0.0f) + 1.0f);
    re_value_set_actor(&out[1], t);
    out[0].v[0] = 1.0f;
    if (swing) { // flung toward it and up
        float at[3], pp[3];
        g_api->actor_location(t, at), g_api->actor_location(p, pp);
        float d[3] = { at[0] - pp[0], at[1] - pp[1], 0.0f }, l = sqrtf(d[0] * d[0] + d[1] * d[1]), sp = get_f(p, GT, "Swing Speed", 900.0f);
        float v[3] = { l > 1.0f ? d[0] / l * sp : 0.0f, l > 1.0f ? d[1] / l * sp : 0.0f, sp * 0.55f };
        g_api->character_launch(p, v);
        set_f(p, GT, "Swings", get_f(p, GT, "Swings", 0.0f) + 1.0f);
        ev2("On Swing", p, t);
        return;
    }
    // (a plug pulled out of its socket: the socket unpowered)
    uint32_t sock = has(t, CP, "Socket Range") ? get_a(t, CP, "Plugged Into") : 0;
    if (sock) {
        set_a(t, CP, "Plugged Into", 0), set_f(sock, PS, "Powered", 0.0f);
        uint32_t tg = get_a(sock, PS, "Target");
        if (tg) g_api->device_set(tg, false);
    }
    set_a(p, GT, "Held", t);
    ev2("On Grabbed", p, t);
}
static void release(uint32_t p, float force) {
    uint32_t h = get_a(p, GT, "Held");
    if (!h) return;
    set_a(p, GT, "Held", 0);
    float vp[3], vf[3];
    if (force > 0.0f && g_api->player_view(vp, vf)) {
        float imp[3] = { vf[0] * force, vf[1] * force, vf[2] * force + force * 0.2f };
        g_api->physics_impulse(h, imp);
    }
}
static void n_release(const RePluginValue* in, RePluginValue* out, void* user) {
    (void)user, (void)out;
    uint32_t p = tool();
    if (p) release(p, in[0].v[0]);
}
static void n_state(const RePluginValue* in, RePluginValue* out, void* user) {
    (void)user, (void)in;
    uint32_t p = tool();
    re_value_set_actor(&out[0], p ? get_a(p, GT, "Held") : 0);
    out[1].v[0] = p ? get_f(p, GT, "Grabs", 0.0f) : 0.0f;
    out[2].v[0] = p ? get_f(p, GT, "Swings", 0.0f) : 0.0f;
}

static void on_tick(float dt, bool playing, void* user) {
    (void)user;
    if (!playing) return;
    uint32_t p = tool(), h = p ? get_a(p, GT, "Held") : 0;
    float vp[3], vf[3];
    if (!h || !g_api->player_view(vp, vf)) return;
    // the held thing pulled to the hands: eased toward Hold Distance in front of the view
    float hd = get_f(p, GT, "Hold Distance", 120.0f), want[3] = { vp[0] + vf[0] * hd, vp[1] + vf[1] * hd, vp[2] + vf[2] * hd - 20.0f }, at[3];
    if (!g_api->actor_location(h, at)) {
        set_a(p, GT, "Held", 0);
        return;
    }
    float k = fminf(dt * get_f(p, GT, "Pull Speed", 10.0f), 1.0f);
    for (int q = 0; q < 3; q++) at[q] += (want[q] - at[q]) * k;
    g_api->actor_set_location(h, at);
    // a plug near a socket: in
    if (!has(h, CP, "Socket Range")) return;
    uint32_t ss[MAXG], n = g_api->component_actors(PS, ss, MAXG);
    float r = get_f(h, CP, "Socket Range", 60.0f);
    for (uint32_t i = 0; i < n && i < MAXG; i++) {
        float s[3];
        if (get_f(ss[i], PS, "Powered", 0.0f) != 0.0f || !g_api->actor_location(ss[i], s)) continue;
        if ((s[0] - at[0]) * (s[0] - at[0]) + (s[1] - at[1]) * (s[1] - at[1]) + (s[2] - at[2]) * (s[2] - at[2]) > r * r) continue;
        g_api->actor_set_location(h, s);
        set_a(p, GT, "Held", 0), set_a(h, CP, "Plugged Into", ss[i]), set_f(ss[i], PS, "Powered", 1.0f);
        uint32_t tg = get_a(ss[i], PS, "Target");
        if (tg) g_api->device_set(tg, true);
        ev2("On Powered", ss[i], h);
        break;
    }
}

RE_PLUGIN_EXPORT int re_plugin_init(const RePluginApi* api) {
    g_api = api;
    if (api->version < 2 || api->size < sizeof(RePluginApi)) return 1;
    const char* me = api->plugin;
    bool ok = api->add_function(me, "Grab", "Horror|Grab", "The hands reach along the view (Reach, 15 degrees): a Grabbable thing or a Cable Plug pulled in and held, an actor tagged SwingPoint swings the player. Grabbed: what it took.",
                                "o:bool:Grabbed,o:actor:Target", false, n_grab, NULL);
    ok &= api->add_function(me, "Release", "Horror|Grab", "The held thing let go, thrown along the view with Force (0: dropped).", "i:float:Force", false, n_release, NULL);
    ok &= api->add_function(me, "Get Grab State", "Horror|Grab", "What the hands hold now, the grabs and the swings so far.", "o:actor:Held,o:int:Grabs,o:int:Swings", true, n_state, NULL);
    ok &= api->add_event(me, "On Grabbed", "Horror|Grab", "The hands took something.", "o:actor:Player,o:actor:Target");
    ok &= api->add_event(me, "On Swing", "Horror|Grab", "The player swung toward a SwingPoint.", "o:actor:Player,o:actor:Point");
    ok &= api->add_event(me, "On Powered", "Horror|Grab", "A plug went into a power socket: its Target is on.", "o:actor:Socket,o:actor:Plug");
    ok &= api->add_component(me, GT, "Horror|Grab", "The player's grabbing hands: Reach cm along the view, held Hold Distance in front (pulled at Pull Speed), Swing Speed toward a SwingPoint.",
                             "float:Reach=600,float:Hold Distance=120,float:Pull Speed=10,float:Swing Speed=900,actor:Held,int:Grabs=0,int:Swings=0");
    ok &= api->add_component(me, CP, "Horror|Grab", "A cable's plug: carried within Socket Range of a Power Socket, it plugs in.", "float:Socket Range=60,actor:Plugged Into");
    ok &= api->add_component(me, PS, "Horror|Grab", "A power socket: a plug in it powers Target (an Interaction device set active).", "actor:Target,bool:Powered=0");
    ok &= api->add_tick(me, on_tick, NULL);
    return ok ? 0 : 2;
}
RE_PLUGIN_EXPORT void re_plugin_shutdown(void) {}
