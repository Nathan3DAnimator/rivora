// HorrorScareTriggers (T15, notas-dev/plugins-genero.md; API v2): one-shot scare volumes.
//  - a component, Scare Trigger: the player within Radius of it (after Delay s) sets it off once (Once; else again after
//    Rearm s): Action 0 drops Target (its physics on, a push down), 1 puts Target's light out (a flicker first),
//    2 plays Sound there, 3 all of them; the tension up by Tension; On Scare;
//  - nodes: Reset Scare Trigger, Fire Scare Trigger; event On Scare.
#include <math.h>
#include <stdint.h>
#include <string.h>

#include "plugin_api.h"

static const RePluginApi* g_api;
#define ST "Scare Trigger"
#define MAXT 128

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
static const char* get_s(uint32_t id, const char* comp, const char* field) {
    RePluginValue v;
    memset(&v, 0, sizeof v);
    return g_api->component_get(id, comp, field, &v) ? re_value_string(&v) : "";
}

// each trigger's clock: the time the player has been in it (its Delay), since it fired (its Rearm), a light going out
static struct { uint32_t id; float in_t, since, out_t, base; bool inside; } g_t[MAXT];
static uint32_t g_nt;
static int slot(uint32_t id) {
    for (uint32_t i = 0; i < g_nt; i++)
        if (g_t[i].id == id) return (int)i;
    if (g_nt >= MAXT) return -1;
    memset(&g_t[g_nt], 0, sizeof g_t[0]);
    g_t[g_nt].id = id, g_t[g_nt].since = 1e9f, g_t[g_nt].out_t = -1.0f;
    return (int)g_nt++;
}

static void fire(uint32_t tr) {
    int s = slot(tr);
    int act = (int)get_f(tr, ST, "Action", 3.0f);
    uint32_t target = get_a(tr, ST, "Target");
    float at[3];
    g_api->actor_location(tr, at);
    if ((act == 0 || act == 3) && target) { // the object falls: its physics on, pushed down and a little toward the player
        float push[3] = { 0.0f, 0.0f, -get_f(tr, ST, "Push", 150.0f) };
        g_api->physics_impulse(target, push);
    }
    if ((act == 1 || act == 3) && target && s >= 0) { // the light: a flicker, then out
        float in;
        if (g_api->light_get(target, &in)) g_t[s].base = in, g_t[s].out_t = 0.0f;
    }
    if (act == 2 || act == 3) {
        const char* snd = get_s(tr, ST, "Sound");
        if (snd[0]) g_api->sound_play(snd, at, get_f(tr, ST, "Volume", 1.0f), 1.0f, 0);
    }
    g_api->horror_tension(fminf(g_api->horror_tension_get() + get_f(tr, ST, "Tension", 0.3f), 1.0f), 0.3f);
    set_f(tr, ST, "Fired", get_f(tr, ST, "Fired", 0.0f) + 1.0f);
    if (s >= 0) g_t[s].since = 0.0f;
    RePluginValue v[2];
    memset(v, 0, sizeof v);
    re_value_set_actor(&v[0], tr), re_value_set_actor(&v[1], target);
    g_api->fire_event("On Scare", tr, v, 2);
}

static void n_reset(const RePluginValue* in, RePluginValue* out, void* user) {
    (void)user, (void)out;
    uint32_t tr = re_value_actor(&in[0]);
    set_f(tr, ST, "Fired", 0.0f);
    int s = slot(tr);
    if (s >= 0) g_t[s].since = 1e9f, g_t[s].in_t = 0.0f;
}
static void n_fire(const RePluginValue* in, RePluginValue* out, void* user) {
    (void)user, (void)out;
    uint32_t tr = re_value_actor(&in[0]);
    RePluginValue v;
    if (tr && g_api->component_get(tr, ST, "Radius", &v)) fire(tr);
}

static void on_tick(float dt, bool playing, void* user) {
    (void)user;
    if (!playing) {
        g_nt = 0;
        return;
    }
    uint32_t p = g_api->player_pawn();
    float pp[3];
    bool have = p && g_api->actor_location(p, pp);
    uint32_t ids[MAXT], n = g_api->component_actors(ST, ids, MAXT);
    for (uint32_t i = 0; i < n && i < MAXT; i++) {
        uint32_t tr = ids[i];
        int s = slot(tr);
        if (s < 0) continue;
        g_t[s].since += dt;
        if (g_t[s].out_t >= 0.0f) { // the light going out: three flickers in half a second, then dark
            g_t[s].out_t += dt;
            uint32_t target = get_a(tr, ST, "Target");
            float t = g_t[s].out_t;
            g_api->light_set(target, t > 0.5f ? 0.0f : (fmodf(t, 0.16f) < 0.08f ? g_t[s].base * 0.15f : g_t[s].base));
            if (t > 0.5f) g_t[s].out_t = -1.0f;
        }
        float at[3];
        if (!have || !g_api->actor_location(tr, at)) continue;
        float r = get_f(tr, ST, "Radius", 200.0f), d2 = (pp[0] - at[0]) * (pp[0] - at[0]) + (pp[1] - at[1]) * (pp[1] - at[1]) + (pp[2] - at[2]) * (pp[2] - at[2]);
        bool inside = d2 <= r * r;
        g_t[s].in_t = inside ? g_t[s].in_t + dt : 0.0f;
        bool once = get_f(tr, ST, "Once", 1.0f) != 0.0f, fired = get_f(tr, ST, "Fired", 0.0f) > 0.0f;
        bool ready = !fired || (!once && g_t[s].since >= get_f(tr, ST, "Rearm", 20.0f));
        if (inside && ready && g_t[s].in_t >= get_f(tr, ST, "Delay", 0.0f) && (!g_t[s].inside || g_t[s].in_t > 0.0f)) fire(tr);
        g_t[s].inside = inside;
    }
}

RE_PLUGIN_EXPORT int re_plugin_init(const RePluginApi* api) {
    g_api = api;
    if (api->version < 2 || api->size < sizeof(RePluginApi)) return 1;
    const char* me = api->plugin;
    bool ok = api->add_function(me, "Reset Scare Trigger", "Horror|Scare", "Trigger can go off again.", "i:actor:Trigger", false, n_reset, NULL);
    ok &= api->add_function(me, "Fire Scare Trigger", "Horror|Scare", "Sets Trigger off now, wherever the player is.", "i:actor:Trigger", false, n_fire, NULL);
    ok &= api->add_event(me, "On Scare", "Horror|Scare", "A scare trigger went off (the trigger, its target).", "o:actor:Trigger,o:actor:Target");
    ok &= api->add_component(me, ST, "Horror|Scare", "A scare volume: the player within Radius (after Delay s) sets it off once (Once; else again after Rearm s). Action: 0 drop Target, 1 put Target's light out, 2 play Sound, 3 all; the tension up by Tension.",
                             "float:Radius=200,float:Delay=0,int:Action=3,actor:Target,string:Sound,float:Volume=1,float:Push=150,float:Tension=0.3,bool:Once=1,float:Rearm=20,int:Fired=0");
    ok &= api->add_tick(me, on_tick, NULL);
    return ok ? 0 : 2;
}
RE_PLUGIN_EXPORT void re_plugin_shutdown(void) {}
