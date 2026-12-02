// HorrorHide (T6, notas-dev/plugins-genero.md; API v2): hiding places and holding the breath.
//  - a component, Hiding Spot (a locker, under a bed, under a table): Enter Hiding Spot moves the player into it (its
//    place kept, tagged Player.Hidden: the creatures' sight skips it), Exit Hiding Spot back out;
//  - a component, Breath (on the player): hidden, the player breathes a little noise now and then (the AI hears it near);
//    Hold Breath stops the noise and spends the breath; at 0 the player gasps (a loud noise there: the AI comes to
//    search) and breathes again; out of breath it comes back by Recover a second;
//  - nodes: Enter Hiding Spot, Exit Hiding Spot, Hold Breath, Get Breath; events On Hidden, On Left Hiding, On Gasp.
#include <math.h>
#include <stdint.h>
#include <string.h>

#include "plugin_api.h"

static const RePluginApi* g_api;
#define SPOT "Hiding Spot"
#define BREATH "Breath"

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
static void fire(const char* ev, uint32_t a, uint32_t b) {
    RePluginValue v[2];
    memset(v, 0, sizeof v);
    re_value_set_actor(&v[0], a), re_value_set_actor(&v[1], b);
    g_api->fire_event(ev, a, v, 2);
}
// The breather: the player's Breath (none: the player, given it on first use is the component's job; 0: none)
static uint32_t breather(void) {
    uint32_t p = g_api->player_pawn();
    RePluginValue v;
    return p && g_api->component_get(p, BREATH, "Breath", &v) ? p : 0;
}
static float g_back[3]; // (where the player stood before hiding)
static float g_breath_t;

static void n_enter(const RePluginValue* in, RePluginValue* out, void* user) {
    (void)user;
    uint32_t spot = re_value_actor(&in[0]), p = breather();
    float at[3];
    if (!p || !spot || !g_api->actor_location(spot, at) || get_f(p, BREATH, "Hidden", 0.0f) != 0.0f) return;
    g_api->actor_location(p, g_back);
    g_api->actor_set_location(p, at);
    g_api->actor_tag_set(p, "Player.Hidden", true);
    set_f(p, BREATH, "Hidden", 1.0f), set_a(p, BREATH, "Spot", spot);
    g_breath_t = 0.0f;
    fire("On Hidden", p, spot);
    out[0].v[0] = 1.0f;
}
static void leave(uint32_t p) {
    uint32_t spot = get_a(p, BREATH, "Spot");
    g_api->actor_set_location(p, g_back);
    g_api->actor_tag_set(p, "Player.Hidden", false);
    set_f(p, BREATH, "Hidden", 0.0f), set_f(p, BREATH, "Holding", 0.0f), set_a(p, BREATH, "Spot", 0);
    fire("On Left Hiding", p, spot);
}
static void n_exit(const RePluginValue* in, RePluginValue* out, void* user) {
    (void)user, (void)in;
    uint32_t p = breather();
    if (p && get_f(p, BREATH, "Hidden", 0.0f) != 0.0f) leave(p), out[0].v[0] = 1.0f;
}
static void n_hold(const RePluginValue* in, RePluginValue* out, void* user) {
    (void)user, (void)out;
    uint32_t p = breather();
    if (!p) return;
    bool on = in[0].v[0] != 0.0f && get_f(p, BREATH, "Breath", 0.0f) > 1.0f;
    set_f(p, BREATH, "Holding", on ? 1.0f : 0.0f);
}
static void n_get(const RePluginValue* in, RePluginValue* out, void* user) {
    (void)user, (void)in;
    uint32_t p = breather();
    if (!p) return;
    out[0].v[0] = get_f(p, BREATH, "Breath", 0.0f);
    out[1].v[0] = get_f(p, BREATH, "Holding", 0.0f);
    out[2].v[0] = get_f(p, BREATH, "Hidden", 0.0f);
    re_value_set_actor(&out[3], get_a(p, BREATH, "Spot"));
}

static void on_tick(float dt, bool playing, void* user) {
    (void)user;
    if (!playing) {
        g_breath_t = 0.0f;
        return;
    }
    uint32_t p = breather();
    if (!p) return;
    float b = get_f(p, BREATH, "Breath", 100.0f), mx = 100.0f; // (the breath in %: the component holds 11 fields)
    bool holding = get_f(p, BREATH, "Holding", 0.0f) != 0.0f, hidden = get_f(p, BREATH, "Hidden", 0.0f) != 0.0f;
    float at[3];
    g_api->actor_location(p, at);
    if (holding) {
        b -= get_f(p, BREATH, "Drain", 25.0f) * dt;
        if (b <= 0.0f) { // the gasp: a loud noise where the player is, the breath let go
            b = 0.0f;
            set_f(p, BREATH, "Holding", 0.0f);
            g_api->ai_noise(at, get_f(p, BREATH, "Gasp Loudness", 1.0f), p);
            set_f(p, BREATH, "Gasps", get_f(p, BREATH, "Gasps", 0.0f) + 1.0f);
            fire("On Gasp", p, get_a(p, BREATH, "Spot"));
        }
    } else {
        b = fminf(b + get_f(p, BREATH, "Recover", 15.0f) * dt, mx);
        if (hidden) { // breathing in the dark: a small noise every Interval (the creatures near hear it)
            g_breath_t += dt;
            float iv = get_f(p, BREATH, "Breath Interval", 1.5f);
            if (g_breath_t >= iv) {
                g_breath_t -= iv;
                g_api->ai_noise(at, get_f(p, BREATH, "Breath Loudness", 0.08f) * (b < mx * 0.3f ? 3.0f : 1.0f), p); // (panting: louder)
                set_f(p, BREATH, "Noises", get_f(p, BREATH, "Noises", 0.0f) + 1.0f);
            }
        }
    }
    set_f(p, BREATH, "Breath", b);
}

RE_PLUGIN_EXPORT int re_plugin_init(const RePluginApi* api) {
    g_api = api;
    if (api->version < 2 || api->size < sizeof(RePluginApi)) return 1;
    const char* me = api->plugin;
    bool ok = api->add_function(me, "Enter Hiding Spot", "Horror|Hide", "The player into Spot (an actor with a Hiding Spot: a locker, under a bed, under a table): tagged Player.Hidden, out of the creatures' sight. Entered: false when hidden already.",
                                "i:actor:Spot,o:bool:Entered", false, n_enter, NULL);
    ok &= api->add_function(me, "Exit Hiding Spot", "Horror|Hide", "The player out of its hiding spot, back where it stood. Left: false when not hidden.", "o:bool:Left", false, n_exit, NULL);
    ok &= api->add_function(me, "Hold Breath", "Horror|Hide", "Holding (true) stops the breathing's noise and spends the breath; at 0 the player gasps (a loud noise).", "i:bool:Hold", false, n_hold, NULL);
    ok &= api->add_function(me, "Get Breath", "Horror|Hide", "The player's Breath (0-100), whether it is held, whether the player is hidden and where.",
                            "o:float:Breath,o:bool:Holding,o:bool:Hidden,o:actor:Spot", true, n_get, NULL);
    ok &= api->add_event(me, "On Hidden", "Horror|Hide", "The player went into a hiding spot.", "o:actor:Player,o:actor:Spot");
    ok &= api->add_event(me, "On Left Hiding", "Horror|Hide", "The player came out of its hiding spot.", "o:actor:Player,o:actor:Spot");
    ok &= api->add_event(me, "On Gasp", "Horror|Hide", "The player ran out of breath and gasped: a loud noise the creatures come to.", "o:actor:Player,o:actor:Spot");
    ok &= api->add_component(me, SPOT, "Horror|Hide", "A place to hide (a locker, under a bed, under a table): Enter Hiding Spot puts the player in it. Kind: 0 locker, 1 bed, 2 table.",
                             "int:Kind=0");
    ok &= api->add_component(me, BREATH, "Horror|Hide", "The player's breath: Drain a second while held, Recover a second while not; hidden, a small noise each Breath Interval (louder when panting); out of breath, a gasp of Gasp Loudness.",
                             "float:Breath=100,float:Drain=25,float:Recover=15,float:Breath Interval=1.5,float:Breath Loudness=0.08,float:Gasp Loudness=1,bool:Holding=0,bool:Hidden=0,actor:Spot,int:Gasps=0,int:Noises=0");
    ok &= api->add_tick(me, on_tick, NULL);
    return ok ? 0 : 2;
}
RE_PLUGIN_EXPORT void re_plugin_shutdown(void) {}
