// HorrorNoise (T21, notas-dev/plugins-genero.md; API v2): the player's noise and the lures.
//  - a component, Noise Maker (on the player): a footstep every Step Length cm walked is a noise the AI hears (Walk
//    Loudness; past Run Speed, Run Loudness), times the Surface Zone it is in;
//  - a component, Surface Zone (a volume: Radius): its floor's loudness (metal 1.5, wood 1, carpet 0.4, water 1.3);
//  - a component, Lure (a bottle, a can, a brick): Throw Lure pushes it; where it lands (it stops moving) a noise of Landing
//    Loudness that draws the creatures there; On Lure Landed;
//  - nodes: Throw Lure, Make Noise, Get Player Noise; events On Footstep, On Lure Landed.
#include <math.h>
#include <stdint.h>
#include <string.h>

#include "plugin_api.h"

static const RePluginApi* g_api;
#define NM "Noise Maker"
#define SZ "Surface Zone"
#define LURE "Lure"
#define MAXL 32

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

static struct { float last[3], walked, last_loud; bool have; } N;
static struct { uint32_t id; float last[3], t, still; } g_fly[MAXL]; // the lures in the air
static uint32_t g_nfly;

static float surface_at(const float p[3]) {
    uint32_t ids[64], n = g_api->component_actors(SZ, ids, 64);
    float k = 1.0f, best = 1e30f;
    for (uint32_t i = 0; i < n && i < 64; i++) {
        float at[3];
        if (!g_api->actor_location(ids[i], at)) continue;
        float r = get_f(ids[i], SZ, "Radius", 300.0f), d2 = (p[0] - at[0]) * (p[0] - at[0]) + (p[1] - at[1]) * (p[1] - at[1]);
        if (d2 <= r * r && d2 < best) best = d2, k = get_f(ids[i], SZ, "Loudness", 1.0f); // (the nearest zone it's in)
    }
    return k;
}

static void n_throw(const RePluginValue* in, RePluginValue* out, void* user) {
    (void)user;
    uint32_t a = re_value_actor(&in[0]);
    RePluginValue v;
    if (!a || !g_api->component_get(a, LURE, "Landing Loudness", &v) || g_nfly >= MAXL) return;
    float d[3] = { in[1].v[0], in[1].v[1], in[1].v[2] }, l = sqrtf(d[0] * d[0] + d[1] * d[1] + d[2] * d[2]), f = in[2].v[0] > 0.0f ? in[2].v[0] : 800.0f;
    if (l < 1e-4f) d[0] = 1.0f, l = 1.0f;
    float imp[3] = { d[0] / l * f, d[1] / l * f, d[2] / l * f + f * 0.35f }; // (thrown up a little)
    g_api->physics_impulse(a, imp);
    g_fly[g_nfly].id = a, g_fly[g_nfly].t = 0.0f, g_fly[g_nfly].still = 0.0f;
    g_api->actor_location(a, g_fly[g_nfly].last), g_nfly++;
    out[0].v[0] = 1.0f;
}
static void n_noise(const RePluginValue* in, RePluginValue* out, void* user) {
    (void)user, (void)out;
    float at[3] = { in[0].v[0], in[0].v[1], in[0].v[2] };
    g_api->ai_noise(at, in[1].v[0], g_api->player_pawn());
}
static void n_get(const RePluginValue* in, RePluginValue* out, void* user) {
    (void)user, (void)in;
    uint32_t p = g_api->player_pawn();
    out[0].v[0] = N.last_loud;
    out[1].v[0] = p ? get_f(p, NM, "Steps", 0.0f) : 0.0f;
    float pp[3] = { 0, 0, 0 };
    if (p) g_api->actor_location(p, pp);
    out[2].v[0] = surface_at(pp);
}

static void on_tick(float dt, bool playing, void* user) {
    (void)user;
    if (!playing) {
        memset(&N, 0, sizeof N), g_nfly = 0;
        return;
    }
    uint32_t p = g_api->player_pawn();
    RePluginValue v;
    float pp[3];
    if (p && g_api->component_get(p, NM, "Step Length", &v) && g_api->actor_location(p, pp) && dt > 0.0f) {
        if (N.have) { // the steps: by the ground covered (a fall doesn't count)
            float dx = pp[0] - N.last[0], dy = pp[1] - N.last[1], d = sqrtf(dx * dx + dy * dy);
            if (d < 2000.0f * dt) N.walked += d; // (a teleport isn't a walk)
            float speed = d / dt, step = get_f(p, NM, "Step Length", 120.0f);
            if (N.walked >= step) {
                N.walked -= step;
                float loud = (speed > get_f(p, NM, "Run Speed", 400.0f) ? get_f(p, NM, "Run Loudness", 0.6f) : get_f(p, NM, "Walk Loudness", 0.2f)) * surface_at(pp);
                g_api->ai_noise(pp, loud, p);
                N.last_loud = loud;
                set_f(p, NM, "Steps", get_f(p, NM, "Steps", 0.0f) + 1.0f);
                RePluginValue ev[2];
                memset(ev, 0, sizeof ev);
                re_value_set_actor(&ev[0], p), ev[1].v[0] = loud;
                g_api->fire_event("On Footstep", p, ev, 2);
            }
        }
        memcpy(N.last, pp, 12), N.have = true;
    }
    for (uint32_t i = 0; i < g_nfly;) { // the lures in the air: landed once still for a fifth of a second
        float at[3];
        uint32_t a = g_fly[i].id;
        if (!g_api->actor_location(a, at)) {
            g_fly[i] = g_fly[--g_nfly];
            continue;
        }
        g_fly[i].t += dt;
        float dx = at[0] - g_fly[i].last[0], dy = at[1] - g_fly[i].last[1], dz = at[2] - g_fly[i].last[2];
        g_fly[i].still = (dx * dx + dy * dy + dz * dz < 0.25f && g_fly[i].t > 0.25f) ? g_fly[i].still + dt : 0.0f;
        memcpy(g_fly[i].last, at, 12);
        if (g_fly[i].still >= 0.2f || g_fly[i].t > 6.0f) {
            float loud = get_f(a, LURE, "Landing Loudness", 1.0f) * surface_at(at);
            g_api->ai_noise(at, loud, p);
            set_f(a, LURE, "Landings", get_f(a, LURE, "Landings", 0.0f) + 1.0f);
            RePluginValue ev[3];
            memset(ev, 0, sizeof ev);
            re_value_set_actor(&ev[0], a), ev[1].v[0] = at[0], ev[1].v[1] = at[1], ev[1].v[2] = at[2], ev[2].v[0] = loud;
            g_api->fire_event("On Lure Landed", a, ev, 3);
            g_fly[i] = g_fly[--g_nfly];
            continue;
        }
        i++;
    }
}

RE_PLUGIN_EXPORT int re_plugin_init(const RePluginApi* api) {
    g_api = api;
    if (api->version < 2 || api->size < sizeof(RePluginApi)) return 1;
    const char* me = api->plugin;
    bool ok = api->add_function(me, "Throw Lure", "Horror|Noise", "Lure (an actor with a Lure) thrown along Direction with Force: where it lands, a noise the creatures come to. Thrown: false when it isn't a lure.",
                                "i:actor:Lure,i:vector:Direction,i:float:Force,o:bool:Thrown", false, n_throw, NULL);
    ok &= api->add_function(me, "Make Noise", "Horror|Noise", "A noise at Location the AI hears (Loudness 0-1+, made by the player).", "i:vector:Location,i:float:Loudness", false, n_noise, NULL);
    ok &= api->add_function(me, "Get Player Noise", "Horror|Noise", "The player's last footstep's loudness, its steps so far and the floor's loudness where it stands.",
                            "o:float:Loudness,o:int:Steps,o:float:Surface", true, n_get, NULL);
    ok &= api->add_event(me, "On Footstep", "Horror|Noise", "The player took a step (its loudness).", "o:actor:Player,o:float:Loudness");
    ok &= api->add_event(me, "On Lure Landed", "Horror|Noise", "A thrown lure landed: a noise there.", "o:actor:Lure,o:vector:Location,o:float:Loudness");
    ok &= api->add_component(me, NM, "Horror|Noise", "The player's footsteps as noises: one every Step Length cm, Walk Loudness (Run Loudness past Run Speed cm/s), times the floor's.",
                             "float:Step Length=120,float:Walk Loudness=0.2,float:Run Loudness=0.6,float:Run Speed=400,int:Steps=0");
    ok &= api->add_component(me, SZ, "Horror|Noise", "A floor's loudness within Radius (metal 1.5, wood 1, carpet 0.4, water 1.3): the footsteps and the lures there.", "float:Radius=300,float:Loudness=1.5");
    ok &= api->add_component(me, LURE, "Horror|Noise", "Something to throw (a bottle, a can): where it lands, a noise of Landing Loudness.", "float:Landing Loudness=1,int:Landings=0");
    ok &= api->add_tick(me, on_tick, NULL);
    return ok ? 0 : 2;
}
RE_PLUGIN_EXPORT void re_plugin_shutdown(void) {}
