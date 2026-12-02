// HorrorChase (T13, notas-dev/plugins-genero.md; API v2): a scripted chase along a route.
//  - a component, Chase (on the chaser): Start Chase puts it on its Route (a Spline actor) Start Gap cm behind the player,
//    and it runs along the route with an elastic speed: faster the further behind (it never falls out of sight), slower
//    when too close (the player keeps a chance) - Base Speed x (1 + Rubber x (gap - Ideal Gap) / Ideal Gap), clamped;
//    within Catch Range it catches the player (On Caught); the player at the route's end (End Margin) escapes (On Escaped);
//  - a component, Chase Door (an Interaction door on the route): it slams shut behind the player (Close Behind cm past
//    it: On Door Slammed, the tension up) and holds the chaser Breach Seconds (it breaks it open);
//  - nodes: Start Chase, Stop Chase, Get Chase State; events On Caught, On Escaped, On Door Slammed.
#include <math.h>
#include <stdint.h>
#include <string.h>

#include "plugin_api.h"

static const RePluginApi* g_api;
#define CH "Chase"
#define CD "Chase Door"
#define MAXD 32
enum { CS_IDLE = 0, CS_CHASING, CS_CAUGHT, CS_ESCAPED };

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
static void ev2(const char* ev, uint32_t a, uint32_t b) {
    RePluginValue v[2];
    memset(v, 0, sizeof v);
    re_value_set_actor(&v[0], a), re_value_set_actor(&v[1], b);
    g_api->fire_event(ev, a, v, 2);
}

// the chase going (one at a time: the scene's)
static struct { uint32_t chaser, route; float s, len, player_s, hold, speed; } C;
// the doors: where on the route, slammed, broken
static struct { uint32_t id; float s, breach; bool slammed, broken; } g_d[MAXD];
static uint32_t g_nd;

static void doors_find(void) {
    uint32_t ids[MAXD], n = g_api->component_actors(CD, ids, MAXD);
    g_nd = 0;
    for (uint32_t i = 0; i < n && i < MAXD; i++) {
        float at[3];
        if (!g_api->actor_location(ids[i], at)) continue;
        g_d[g_nd].id = ids[i], g_d[g_nd].s = g_api->spline_closest(C.route, at), g_d[g_nd].slammed = g_d[g_nd].broken = false, g_d[g_nd].breach = 0.0f;
        set_f(ids[i], CD, "Slammed", 0.0f);
        g_api->device_set(ids[i], true); // (open at the start)
        g_nd++;
    }
}
static void n_start(const RePluginValue* in, RePluginValue* out, void* user) {
    (void)user;
    uint32_t c = re_value_actor(&in[0]), p = g_api->player_pawn();
    uint32_t r = c ? get_a(c, CH, "Route") : 0;
    float pp[3], at[3], len = 0.0f;
    if (!r || !p || !g_api->actor_location(p, pp) || !g_api->spline_sample(r, 0.0f, at, &len) || len <= 0.0f) return;
    memset(&C, 0, sizeof C);
    C.chaser = c, C.route = r, C.len = len;
    C.player_s = g_api->spline_closest(r, pp);
    C.s = fmaxf(C.player_s - get_f(c, CH, "Start Gap", 900.0f), 0.0f);
    C.speed = get_f(c, CH, "Base Speed", 420.0f);
    set_f(c, CH, "State", (float)CS_CHASING);
    doors_find();
    g_api->horror_tension(fmaxf(g_api->horror_tension_get(), 0.7f), 0.5f);
    out[0].v[0] = 1.0f;
}
static void n_stop(const RePluginValue* in, RePluginValue* out, void* user) {
    (void)user, (void)out;
    uint32_t c = re_value_actor(&in[0]);
    if (c && c == C.chaser) set_f(c, CH, "State", (float)CS_IDLE), C.chaser = 0;
}
static void n_state(const RePluginValue* in, RePluginValue* out, void* user) {
    (void)user;
    uint32_t c = re_value_actor(&in[0]);
    out[0].v[0] = get_f(c, CH, "State", 0.0f);
    bool on = c && c == C.chaser;
    out[1].v[0] = on ? C.player_s - C.s : 0.0f;
    out[2].v[0] = on ? C.player_s : 0.0f;
    out[3].v[0] = on ? C.speed : 0.0f;
}

static void on_tick(float dt, bool playing, void* user) {
    (void)user;
    if (!playing) {
        memset(&C, 0, sizeof C), g_nd = 0;
        return;
    }
    uint32_t c = C.chaser, p = g_api->player_pawn();
    float pp[3];
    if (!c || get_f(c, CH, "State", 0.0f) != (float)CS_CHASING || !p || !g_api->actor_location(p, pp)) return;
    // the player's progress: never back more than a little (a step back is not the route turning)
    float ps = g_api->spline_closest(C.route, pp);
    C.player_s = ps;
    // the doors: slammed behind the player; the chaser held at a slammed one until it breaks it
    for (uint32_t i = 0; i < g_nd; i++) {
        if (!g_d[i].slammed && C.player_s > g_d[i].s + get_f(g_d[i].id, CD, "Close Behind", 150.0f) && C.s < g_d[i].s) {
            g_d[i].slammed = true;
            g_api->device_set(g_d[i].id, false);
            set_f(g_d[i].id, CD, "Slammed", 1.0f);
            g_api->horror_tension(fminf(g_api->horror_tension_get() + 0.15f, 1.0f), 0.2f);
            ev2("On Door Slammed", g_d[i].id, c);
        }
        if (g_d[i].slammed && !g_d[i].broken && C.s >= g_d[i].s - 80.0f) { // at it: held, then through
            C.s = g_d[i].s - 80.0f;
            g_d[i].breach += dt;
            if (g_d[i].breach >= get_f(g_d[i].id, CD, "Breach Seconds", 1.5f)) g_d[i].broken = true, g_api->device_set(g_d[i].id, true);
        }
    }
    // the elastic speed
    float ideal = fmaxf(get_f(c, CH, "Ideal Gap", 500.0f), 1.0f), gap = C.player_s - C.s, base = get_f(c, CH, "Base Speed", 420.0f);
    float k = 1.0f + get_f(c, CH, "Rubber", 0.6f) * (gap - ideal) / ideal;
    C.speed = base * fminf(fmaxf(k, 0.4f), 2.0f);
    bool held = false;
    for (uint32_t i = 0; i < g_nd && !held; i++) held = g_d[i].slammed && !g_d[i].broken && C.s >= g_d[i].s - 80.0f - 1.0f;
    if (!held) C.s = fminf(C.s + C.speed * dt, C.len);
    float at[3], ahead[3], len;
    if (g_api->spline_sample(C.route, C.s, at, &len)) {
        float cp[3];
        if (g_api->actor_location(c, cp)) at[2] = cp[2]; // (its own height: the route is the floor's path)
        g_api->actor_set_location(c, at);
        if (g_api->spline_sample(C.route, fminf(C.s + 50.0f, C.len), ahead, &len)) g_api->actor_set_yaw(c, atan2f(ahead[1] - at[1], ahead[0] - at[0]) * 57.29578f);
    }
    // caught / escaped
    float dx = pp[0] - at[0], dy = pp[1] - at[1];
    if (sqrtf(dx * dx + dy * dy) < get_f(c, CH, "Catch Range", 120.0f)) {
        set_f(c, CH, "State", (float)CS_CAUGHT);
        ev2("On Caught", c, p);
    } else if (C.player_s >= C.len - get_f(c, CH, "End Margin", 150.0f)) {
        set_f(c, CH, "State", (float)CS_ESCAPED);
        g_api->horror_tension(0.3f, 3.0f);
        ev2("On Escaped", c, p);
    }
}

RE_PLUGIN_EXPORT int re_plugin_init(const RePluginApi* api) {
    g_api = api;
    if (api->version < 2 || api->size < sizeof(RePluginApi)) return 1;
    const char* me = api->plugin;
    bool ok = api->add_function(me, "Start Chase", "Horror|Chase", "Chaser starts after the player along its Route, Start Gap cm behind; its Chase Doors open. Started: false without a route or a player.",
                                "i:actor:Chaser,o:bool:Started", false, n_start, NULL);
    ok &= api->add_function(me, "Stop Chase", "Horror|Chase", "Chaser stops where it is.", "i:actor:Chaser", false, n_stop, NULL);
    ok &= api->add_function(me, "Get Chase State", "Horror|Chase", "Chaser's State (0 idle, 1 chasing, 2 caught, 3 escaped), the Gap to the player along the route (cm), the player's Progress (cm) and the chaser's Speed.",
                            "i:actor:Chaser,o:int:State,o:float:Gap,o:float:Progress,o:float:Speed", true, n_state, NULL);
    ok &= api->add_event(me, "On Caught", "Horror|Chase", "The chaser caught the player.", "o:actor:Chaser,o:actor:Player");
    ok &= api->add_event(me, "On Escaped", "Horror|Chase", "The player reached the route's end.", "o:actor:Chaser,o:actor:Player");
    ok &= api->add_event(me, "On Door Slammed", "Horror|Chase", "A chase door slammed shut behind the player.", "o:actor:Door,o:actor:Chaser");
    ok &= api->add_component(me, CH, "Horror|Chase", "A chaser on a Route (a Spline actor): Base Speed stretched by Rubber toward Ideal Gap behind the player, never too far nor too close; within Catch Range it catches; the player within End Margin of the end escapes.",
                             "actor:Route,float:Base Speed=420,float:Ideal Gap=500,float:Rubber=0.6,float:Start Gap=900,float:Catch Range=120,float:End Margin=150,int:State=0");
    ok &= api->add_component(me, CD, "Horror|Chase", "A door on a chase's route (an Interaction door): it slams shut Close Behind cm after the player passes and holds the chaser Breach Seconds.",
                             "float:Close Behind=150,float:Breach Seconds=1.5,bool:Slammed=0");
    ok &= api->add_tick(me, on_tick, NULL);
    return ok ? 0 : 2;
}
RE_PLUGIN_EXPORT void re_plugin_shutdown(void) {}
