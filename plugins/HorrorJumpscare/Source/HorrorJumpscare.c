// HorrorJumpscare (T8, notas-dev/plugins-genero.md; API v2): the jumpscare director.
//  - a component, Jumpscare (on a creature): its scare: the player's view held in front of its face (Distance, Height)
//    for Duration, a sound there, a montage on it, a filter (the horror kit's: Flash, Static, Hallucination...), a rig on
//    the view (Whip Pan, Dolly Zoom...), the tension to the top;
//  - a component, Jumpscare Director (one in the level): the cooldown between scares, and Avoid Repeat: the same creature
//    doesn't scare twice in a row while another can;
//  - nodes: Play Jumpscare (a creature), Play Random Jumpscare, Can Jumpscare; events On Jumpscare, On Jumpscare End.
#include <math.h>
#include <stdint.h>
#include <string.h>

#include "plugin_api.h"

static const RePluginApi* g_api;
#define JS "Jumpscare"
#define DIR "Jumpscare Director"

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
static const char* get_s(uint32_t id, const char* comp, const char* field) {
    RePluginValue v;
    memset(&v, 0, sizeof v);
    return g_api->component_get(id, comp, field, &v) ? re_value_string(&v) : "";
}
static uint32_t director(void) {
    uint32_t ids[1];
    return g_api->component_actors(DIR, ids, 1) ? ids[0] : 0;
}

static struct { double until, ready_at; uint32_t last, playing; uint32_t played; } J;

static bool can(uint32_t c) {
    if (!c || !g_api->actor_valid(c)) return false;
    RePluginValue v;
    if (!g_api->component_get(c, JS, "Duration", &v)) return false;
    double now = g_api->time_seconds();
    return now >= J.until && now >= J.ready_at;
}
static bool play(uint32_t c) {
    if (!can(c)) return false;
    double now = g_api->time_seconds();
    uint32_t d = director();
    float dur = get_f(c, JS, "Duration", 1.2f);
    g_api->view_lock(c, get_f(c, JS, "Distance", 90.0f), get_f(c, JS, "Height", 160.0f), dur);
    float at[3];
    g_api->actor_location(c, at);
    const char* snd = get_s(c, JS, "Sound");
    if (snd[0]) g_api->sound_play(snd, at, 1.0f, 1.0f, c);
    const char* mt = get_s(c, JS, "Montage");
    if (mt[0]) g_api->anim_montage(c, mt, 1.0f);
    const char* fl = get_s(c, JS, "Filter");
    if (fl[0]) g_api->horror_filter(fl, get_f(c, JS, "Filter Intensity", 1.0f), 0.02f, dur * 0.5f, dur * 0.5f);
    const char* rg = get_s(c, JS, "Rig");
    if (rg[0]) g_api->horror_rig(rg, 1.0f, dur);
    g_api->horror_tension(1.0f, 0.1f);
    J.until = now + dur, J.ready_at = now + dur + (d ? get_f(d, DIR, "Cooldown", 8.0f) : 8.0f), J.last = c, J.playing = c, J.played++;
    set_f(c, JS, "Times", get_f(c, JS, "Times", 0.0f) + 1.0f);
    RePluginValue v;
    memset(&v, 0, sizeof v);
    re_value_set_actor(&v, c);
    g_api->fire_event("On Jumpscare", c, &v, 1);
    return true;
}

static void n_play(const RePluginValue* in, RePluginValue* out, void* user) {
    (void)user;
    out[0].v[0] = play(re_value_actor(&in[0])) ? 1.0f : 0.0f;
}
static void n_random(const RePluginValue* in, RePluginValue* out, void* user) {
    (void)user, (void)in;
    uint32_t ids[64], n = g_api->component_actors(JS, ids, 64), d = director();
    bool avoid = !d || get_f(d, DIR, "Avoid Repeat", 1.0f) != 0.0f;
    // the one scared least often (not the last one while another can), the ties by a turn of the clock
    uint32_t best = 0;
    float best_times = 1e9f;
    uint32_t start = (uint32_t)(g_api->time_seconds() * 7.0) % (n ? n : 1);
    for (uint32_t k = 0; k < n && k < 64; k++) {
        uint32_t c = ids[(start + k) % n];
        if (avoid && c == J.last && n > 1) continue;
        float t = get_f(c, JS, "Times", 0.0f);
        if (t < best_times) best_times = t, best = c;
    }
    bool ok = best && play(best);
    out[0].v[0] = ok ? 1.0f : 0.0f;
    re_value_set_actor(&out[1], ok ? best : 0);
}
static void n_can(const RePluginValue* in, RePluginValue* out, void* user) {
    (void)user;
    uint32_t c = re_value_actor(&in[0]);
    out[0].v[0] = can(c) ? 1.0f : 0.0f;
    double left = J.ready_at - g_api->time_seconds();
    out[1].v[0] = left > 0.0 ? (float)left : 0.0f;
}

static void on_tick(float dt, bool playing, void* user) {
    (void)user, (void)dt;
    if (!playing) {
        memset(&J, 0, sizeof J);
        return;
    }
    if (J.playing && g_api->time_seconds() >= J.until) { // its end: the view back, the tension down a little
        RePluginValue v;
        memset(&v, 0, sizeof v);
        re_value_set_actor(&v, J.playing);
        g_api->horror_tension(0.6f, 3.0f);
        g_api->fire_event("On Jumpscare End", J.playing, &v, 1);
        J.playing = 0;
    }
}

RE_PLUGIN_EXPORT int re_plugin_init(const RePluginApi* api) {
    g_api = api;
    if (api->version < 2 || api->size < sizeof(RePluginApi)) return 1;
    const char* me = api->plugin;
    bool ok = api->add_function(me, "Play Jumpscare", "Horror|Jumpscare", "Creature's jumpscare (its Jumpscare component): the view held on its face, its sound, montage, filter and rig. Played: false during another one or the cooldown.",
                                "i:actor:Creature,o:bool:Played", false, n_play, NULL);
    ok &= api->add_function(me, "Play Random Jumpscare", "Horror|Jumpscare", "The creature scared least often plays its jumpscare (never the last one twice in a row while another can, with Avoid Repeat).",
                            "o:bool:Played,o:actor:Creature", false, n_random, NULL);
    ok &= api->add_function(me, "Can Jumpscare", "Horror|Jumpscare", "Whether Creature can scare now, and the cooldown's seconds left.", "i:actor:Creature,o:bool:Can,o:float:Cooldown Left", true, n_can, NULL);
    ok &= api->add_event(me, "On Jumpscare", "Horror|Jumpscare", "A jumpscare began (the creature).", "o:actor:Creature");
    ok &= api->add_event(me, "On Jumpscare End", "Horror|Jumpscare", "A jumpscare ended: the view is the player's again.", "o:actor:Creature");
    ok &= api->add_component(me, JS, "Horror|Jumpscare", "A creature's jumpscare: the view in front of it (Distance, Height cm) for Duration s; Sound, Montage, Filter (Flash, Static, Hallucination...) and Rig (Whip Pan, Dolly Zoom...) by name.",
                             "float:Duration=1.2,float:Distance=90,float:Height=160,string:Sound,string:Montage,string:Filter=Flash,float:Filter Intensity=1,string:Rig=Whip Pan,int:Times=0");
    ok &= api->add_component(me, DIR, "Horror|Jumpscare", "The level's jumpscare director: Cooldown s between scares; Avoid Repeat: not the same creature twice in a row.", "float:Cooldown=8,bool:Avoid Repeat=1");
    ok &= api->add_tick(me, on_tick, NULL);
    return ok ? 0 : 2;
}
RE_PLUGIN_EXPORT void re_plugin_shutdown(void) {}
