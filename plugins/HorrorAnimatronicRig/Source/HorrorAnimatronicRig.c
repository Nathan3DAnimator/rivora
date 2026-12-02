// HorrorAnimatronicRig (T14, notas-dev/plugins-genero.md; API v2): a machine's body, not a living one.
//  - a component, Servo Rig (on an actor with a Skeletal Mesh): its animation moves in servo steps (Steps a second, the
//    pose held between: N9's anim_servo), a joint that catches now and then (Stall: a step hangs 2-4 times as long), a
//    creak at the steps (Creak Sound, every Creak Every steps), eyes that light up (its parts whose name has Eye Part:
//    Eye Color x Eye Glow; Set Eyes, or by themselves when the player is within Eye Range) and a power-down (Power Rig
//    off: smooth and still, eyes dark);
//  - nodes: Power Rig, Set Eyes, Get Rig State; events On Eyes Lit, On Servo Stall.
#include <math.h>
#include <stdint.h>
#include <string.h>

#include "plugin_api.h"

static const RePluginApi* g_api;
#define SR "Servo Rig"
#define MAXR 32

static float get_f(uint32_t id, const char* field, float fallback) {
    RePluginValue v;
    memset(&v, 0, sizeof v);
    return g_api->component_get(id, SR, field, &v) ? v.v[0] : fallback;
}
static bool get_v(uint32_t id, const char* field, float out[3]) {
    RePluginValue v;
    memset(&v, 0, sizeof v);
    if (!g_api->component_get(id, SR, field, &v)) return false;
    memcpy(out, v.v, 12);
    return true;
}
static void set_f(uint32_t id, const char* field, float x) {
    RePluginValue v;
    memset(&v, 0, sizeof v);
    v.v[0] = x;
    g_api->component_set(id, SR, field, &v);
}
static const char* get_s(uint32_t id, const char* field) {
    RePluginValue v;
    memset(&v, 0, sizeof v);
    return g_api->component_get(id, SR, field, &v) ? re_value_string(&v) : "";
}

static struct { uint32_t id, last_steps, creak_at; float lit, step_t, eyes_set; bool eyes, forced; } g_r[MAXR]; // eyes_set: -1 auto
static uint32_t g_nr;
static int slot(uint32_t id) {
    for (uint32_t i = 0; i < g_nr; i++)
        if (g_r[i].id == id) return (int)i;
    if (g_nr >= MAXR) return -1;
    memset(&g_r[g_nr], 0, sizeof g_r[0]);
    g_r[g_nr].id = id, g_r[g_nr].eyes_set = -1.0f, g_r[g_nr].lit = -1.0f;
    return (int)g_nr++;
}
static void eyes(uint32_t a, float k) {
    float c[3] = { 0, 0, 0 };
    if (!get_v(a, "Eye Color", c) || c[0] + c[1] + c[2] <= 0.0f) c[0] = 1.0f, c[1] = 0.15f, c[2] = 0.05f; // (unset: a red glow)
    float g = get_f(a, "Eye Glow", 40.0f) * k, rgb[3] = { c[0] * g, c[1] * g, c[2] * g };
    const char* part = get_s(a, "Eye Part");
    g_api->actor_emissive(a, part[0] ? part : "eye", rgb);
}

static void n_power(const RePluginValue* in, RePluginValue* out, void* user) {
    (void)user, (void)out;
    uint32_t a = re_value_actor(&in[0]);
    RePluginValue v;
    if (a && g_api->component_get(a, SR, "Powered", &v)) set_f(a, "Powered", in[1].v[0] != 0.0f ? 1.0f : 0.0f);
}
static void n_eyes(const RePluginValue* in, RePluginValue* out, void* user) {
    (void)user, (void)out;
    uint32_t a = re_value_actor(&in[0]);
    int s = a ? slot(a) : -1;
    if (s >= 0) g_r[s].eyes_set = in[1].v[0] != 0.0f ? 1.0f : 0.0f; // (from now on: as set)
}
static void n_state(const RePluginValue* in, RePluginValue* out, void* user) {
    (void)user;
    uint32_t a = re_value_actor(&in[0]);
    int s = a ? slot(a) : -1;
    out[0].v[0] = get_f(a, "Powered", 0.0f);
    out[1].v[0] = s >= 0 && g_r[s].eyes ? 1.0f : 0.0f;
    out[2].v[0] = s >= 0 ? (float)g_r[s].last_steps : 0.0f;
    out[3].v[0] = get_f(a, "Stalls", 0.0f);
}

static void on_tick(float dt, bool playing, void* user) {
    (void)user;
    if (!playing) {
        g_nr = 0;
        return;
    }
    uint32_t ids[MAXR], n = g_api->component_actors(SR, ids, MAXR), p = g_api->player_pawn();
    float pp[3];
    bool have = p && g_api->actor_location(p, pp);
    for (uint32_t i = 0; i < n && i < MAXR; i++) {
        uint32_t a = ids[i];
        int s = slot(a);
        if (s < 0) continue;
        bool on = get_f(a, "Powered", 1.0f) != 0.0f;
        float fps = get_f(a, "Steps", 8.0f);
        uint32_t steps = g_api->anim_step(a, on ? (fps > 0.0f ? fps : 8.0f) : 0.0f, get_f(a, "Stall", 0.15f));
        // (Steps is the rate; the count goes out through Get Rig State: kept apart)
        if (on && steps != g_r[s].last_steps) { // a step: its length tells a stall (over 1.8 steps' time)
            float len = g_r[s].step_t;
            g_r[s].step_t = 0.0f;
            if (g_r[s].last_steps && len > 1.8f / (fps > 0.0f ? fps : 8.0f)) {
                set_f(a, "Stalls", get_f(a, "Stalls", 0.0f) + 1.0f);
                RePluginValue v;
                memset(&v, 0, sizeof v);
                re_value_set_actor(&v, a);
                g_api->fire_event("On Servo Stall", a, &v, 1);
            }
            uint32_t every = (uint32_t)get_f(a, "Creak Every", 3.0f);
            const char* snd = get_s(a, "Creak Sound");
            if (snd[0] && (every <= 1 || steps % every == 0)) { // the creak: a little higher or lower each time
                float at[3];
                g_api->actor_location(a, at);
                g_api->sound_play(snd, at, get_f(a, "Creak Volume", 0.6f), 0.85f + 0.3f * (float)((steps * 2654435761u) >> 24) / 255.0f, a);
            }
            g_r[s].last_steps = steps;
        }
        g_r[s].step_t += dt;
        // the eyes: set, else lit while the player is within Eye Range
        bool want = on;
        if (g_r[s].eyes_set >= 0.0f) want = on && g_r[s].eyes_set > 0.0f;
        else {
            float at[3];
            want = on && have && g_api->actor_location(a, at) &&
                   (pp[0] - at[0]) * (pp[0] - at[0]) + (pp[1] - at[1]) * (pp[1] - at[1]) < get_f(a, "Eye Range", 600.0f) * get_f(a, "Eye Range", 600.0f);
        }
        float k = g_r[s].lit < 0.0f ? (want ? 1.0f : 0.0f) : g_r[s].lit + ((want ? 1.0f : 0.0f) - g_r[s].lit) * fminf(dt * 8.0f, 1.0f); // (a quick ramp, a bulb's)
        if (k != g_r[s].lit) eyes(a, k);
        if (want && !g_r[s].eyes) {
            RePluginValue v;
            memset(&v, 0, sizeof v);
            re_value_set_actor(&v, a);
            g_api->fire_event("On Eyes Lit", a, &v, 1);
        }
        g_r[s].eyes = want, g_r[s].lit = k;
    }
}

RE_PLUGIN_EXPORT int re_plugin_init(const RePluginApi* api) {
    g_api = api;
    if (api->version < 2 || api->size < sizeof(RePluginApi)) return 1;
    const char* me = api->plugin;
    bool ok = api->add_function(me, "Power Rig", "Horror|Animatronic Rig", "Rig powered (servo steps, creaks, eyes) or off (its animation smooth, its eyes dark).", "i:actor:Rig,i:bool:Powered", false, n_power, NULL);
    ok &= api->add_function(me, "Set Eyes", "Horror|Animatronic Rig", "Rig's eyes lit or dark from now on (instead of by the player's distance).", "i:actor:Rig,i:bool:Lit", false, n_eyes, NULL);
    ok &= api->add_function(me, "Get Rig State", "Horror|Animatronic Rig", "Whether Rig is powered and its eyes lit, its servo steps and stalls so far.",
                            "i:actor:Rig,o:bool:Powered,o:bool:Eyes Lit,o:int:Steps,o:int:Stalls", true, n_state, NULL);
    ok &= api->add_event(me, "On Eyes Lit", "Horror|Animatronic Rig", "A rig's eyes lit up.", "o:actor:Rig");
    ok &= api->add_event(me, "On Servo Stall", "Horror|Animatronic Rig", "A rig's joint caught: a step hung.", "o:actor:Rig");
    ok &= api->add_component(me, SR, "Horror|Animatronic Rig", "A machine's body: its animation in servo Steps a second with Stall (a joint that catches), a Creak Sound every Creak Every steps, eyes (its parts named Eye Part) lit Eye Color x Eye Glow within Eye Range.",
                             "bool:Powered=1,float:Steps=8,float:Stall=0.15,string:Creak Sound,float:Creak Volume=0.6,float:Creak Every=3,string:Eye Part=eye,color:Eye Color,float:Eye Glow=40,float:Eye Range=600,int:Stalls=0");
    ok &= api->add_tick(me, on_tick, NULL);
    return ok ? 0 : 2;
}
RE_PLUGIN_EXPORT void re_plugin_shutdown(void) {}
