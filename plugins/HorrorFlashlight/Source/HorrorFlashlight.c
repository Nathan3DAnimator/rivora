// HorrorFlashlight (T9, notas-dev/plugins-genero.md; API v2): a flashlight with a battery.
//  - a component, Flashlight (on a light actor: a spot): it follows the player's view; On, it spends Drain % of its
//    Battery a second; under Flicker Below it flickers (worse as it empties); at 0 it goes dark (On Battery Dead);
//    Reload Battery takes a battery item from the player's inventory (Recharge %), Recharge Battery adds some (a pickup);
//  - the beam: the actors tagged Creature inside its cone (Beam Angle) and Repel Range get the tag Creature.Lit (their
//    AI flees or freezes by it) and On Creature Lit once each time they enter it;
//  - nodes: Toggle Flashlight, Get Battery, Reload Battery, Recharge Battery; events On Battery Dead, On Creature Lit.
#include <math.h>
#include <stdint.h>
#include <string.h>

#include "plugin_api.h"

static const RePluginApi* g_api;
#define FL "Flashlight"
#define MAXC 64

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
static uint32_t light_of(uint32_t id) {
    if (id) return id;
    uint32_t ids[1];
    return g_api->component_actors(FL, ids, 1) ? ids[0] : 0;
}

static struct { uint32_t id; float base; } g_base[8]; // each flashlight's full intensity (noted the first time)
static uint32_t g_nbase;
static uint32_t g_lit[MAXC], g_nlit;
static double g_t;

static float base_of(uint32_t id) {
    for (uint32_t i = 0; i < g_nbase; i++)
        if (g_base[i].id == id) return g_base[i].base;
    float in = 0.0f;
    if (g_nbase < 8 && g_api->light_get(id, &in) && in > 0.0f) g_base[g_nbase].id = id, g_base[g_nbase++].base = in;
    return in;
}

static void n_toggle(const RePluginValue* in, RePluginValue* out, void* user) {
    (void)user;
    uint32_t f = light_of(re_value_actor(&in[0]));
    if (!f) return;
    base_of(f);
    bool on = get_f(f, FL, "On", 0.0f) == 0.0f && get_f(f, FL, "Battery", 0.0f) > 0.0f;
    set_f(f, FL, "On", on ? 1.0f : 0.0f);
    g_api->light_set(f, on ? base_of(f) : 0.0f);
    out[0].v[0] = on ? 1.0f : 0.0f;
}
static void n_get(const RePluginValue* in, RePluginValue* out, void* user) {
    (void)user;
    uint32_t f = light_of(re_value_actor(&in[0]));
    if (!f) return;
    out[0].v[0] = get_f(f, FL, "Battery", 0.0f);
    out[1].v[0] = get_f(f, FL, "On", 0.0f);
    out[2].v[0] = (float)g_api->inventory_count(g_api->player_pawn(), get_s(f, FL, "Battery Item"));
}
static void recharge(uint32_t f, float amount) {
    set_f(f, FL, "Battery", fminf(get_f(f, FL, "Battery", 0.0f) + amount, 100.0f));
}
static void n_reload(const RePluginValue* in, RePluginValue* out, void* user) {
    (void)user;
    uint32_t f = light_of(re_value_actor(&in[0]));
    if (!f || get_f(f, FL, "Battery", 0.0f) >= 99.9f) return;
    if (g_api->inventory_remove(g_api->player_pawn(), get_s(f, FL, "Battery Item"), 1) < 1) return; // (none in the inventory)
    recharge(f, get_f(f, FL, "Recharge", 100.0f));
    out[0].v[0] = 1.0f;
}
static void n_recharge(const RePluginValue* in, RePluginValue* out, void* user) {
    (void)user, (void)out;
    uint32_t f = light_of(re_value_actor(&in[0]));
    if (f) recharge(f, in[1].v[0]);
}

static bool was_lit(uint32_t c) {
    for (uint32_t i = 0; i < g_nlit; i++)
        if (g_lit[i] == c) return true;
    return false;
}

static void on_tick(float dt, bool playing, void* user) {
    (void)user;
    if (!playing) {
        g_nbase = g_nlit = 0, g_t = 0.0;
        return;
    }
    g_t += dt;
    uint32_t ids[8], n = g_api->component_actors(FL, ids, 8);
    float vp[3], vf[3];
    bool view = g_api->player_view(vp, vf);
    uint32_t lit_now[MAXC], nlit_now = 0;
    for (uint32_t i = 0; i < n && i < 8; i++) {
        uint32_t f = ids[i];
        float base = base_of(f);
        if (view && get_f(f, FL, "Follow View", 1.0f) != 0.0f) { // in the player's hand: a little ahead of the eye, along the view
            float at[3] = { vp[0] + vf[0] * 20.0f, vp[1] + vf[1] * 20.0f, vp[2] + vf[2] * 20.0f - 10.0f };
            g_api->actor_set_location(f, at);
            g_api->actor_set_yaw(f, atan2f(vf[1], vf[0]) * 57.29578f);
        }
        if (get_f(f, FL, "On", 0.0f) == 0.0f) continue;
        float b = get_f(f, FL, "Battery", 100.0f) - get_f(f, FL, "Drain", 1.0f) * dt;
        if (b <= 0.0f) { // empty: dark
            set_f(f, FL, "Battery", 0.0f), set_f(f, FL, "On", 0.0f);
            g_api->light_set(f, 0.0f);
            RePluginValue v;
            memset(&v, 0, sizeof v);
            re_value_set_actor(&v, f);
            g_api->fire_event("On Battery Dead", f, &v, 1);
            continue;
        }
        set_f(f, FL, "Battery", b);
        float below = get_f(f, FL, "Flicker Below", 15.0f), k = 1.0f;
        if (b < below && below > 0.0f) { // the flicker: dips that come more often and deeper as it empties
            float e = 1.0f - b / below;
            float s = sinf((float)g_t * 23.0f) * sinf((float)g_t * 7.3f + 1.7f) * sinf((float)g_t * 3.1f);
            k = s > 0.55f - e * 0.6f ? 0.15f + 0.4f * (1.0f - e) : 1.0f - 0.25f * e;
        }
        g_api->light_set(f, base * k);
        // the beam: the creatures in its cone and range
        if (!view || k < 0.5f) continue;
        float range = get_f(f, FL, "Repel Range", 600.0f), cosa = cosf(get_f(f, FL, "Beam Angle", 20.0f) * 0.01745329f);
        uint32_t cs[MAXC], nc = g_api->actors_with_tag("Creature", cs, MAXC);
        for (uint32_t j = 0; j < nc && j < MAXC; j++) {
            float cp[3];
            if (!g_api->actor_location(cs[j], cp)) continue;
            float d[3] = { cp[0] - vp[0], cp[1] - vp[1], cp[2] - vp[2] }, dl = sqrtf(d[0] * d[0] + d[1] * d[1] + d[2] * d[2]);
            if (dl > range || dl < 1.0f || (d[0] * vf[0] + d[1] * vf[1] + d[2] * vf[2]) / dl < cosa) continue;
            if (nlit_now < MAXC) lit_now[nlit_now++] = cs[j];
        }
    }
    for (uint32_t j = 0; j < nlit_now; j++) // entered the beam: tagged, told once
        if (!was_lit(lit_now[j])) {
            g_api->actor_tag_set(lit_now[j], "Creature.Lit", true);
            RePluginValue v;
            memset(&v, 0, sizeof v);
            re_value_set_actor(&v, lit_now[j]);
            g_api->fire_event("On Creature Lit", lit_now[j], &v, 1);
            uint32_t f0 = light_of(0);
            if (f0) set_f(f0, FL, "Creatures Lit", get_f(f0, FL, "Creatures Lit", 0.0f) + 1.0f);
        }
    for (uint32_t j = 0; j < g_nlit; j++) { // left it: the tag off
        bool still = false;
        for (uint32_t q = 0; q < nlit_now && !still; q++) still = lit_now[q] == g_lit[j];
        if (!still) g_api->actor_tag_set(g_lit[j], "Creature.Lit", false);
    }
    memcpy(g_lit, lit_now, sizeof(uint32_t) * nlit_now), g_nlit = nlit_now;
}

RE_PLUGIN_EXPORT int re_plugin_init(const RePluginApi* api) {
    g_api = api;
    if (api->version < 2 || api->size < sizeof(RePluginApi)) return 1;
    const char* me = api->plugin;
    bool ok = api->add_function(me, "Toggle Flashlight", "Horror|Flashlight", "Flashlight (none: the first) on or off (not on with an empty battery). On: true when it is on now.",
                                "i:actor:Flashlight,o:bool:On", false, n_toggle, NULL);
    ok &= api->add_function(me, "Get Battery", "Horror|Flashlight", "Flashlight's Battery (%), whether it is on, and the batteries the player carries.",
                            "i:actor:Flashlight,o:float:Battery,o:bool:On,o:int:Batteries", true, n_get, NULL);
    ok &= api->add_function(me, "Reload Battery", "Horror|Flashlight", "A battery from the player's inventory (the Battery Item) into Flashlight: Recharge % back. Reloaded: false without one.",
                            "i:actor:Flashlight,o:bool:Reloaded", false, n_reload, NULL);
    ok &= api->add_function(me, "Recharge Battery", "Horror|Flashlight", "Amount % into Flashlight's battery (a pickup, a charger).", "i:actor:Flashlight,i:float:Amount", false, n_recharge, NULL);
    ok &= api->add_event(me, "On Battery Dead", "Horror|Flashlight", "The flashlight's battery ran out: it went dark.", "o:actor:Flashlight");
    ok &= api->add_event(me, "On Creature Lit", "Horror|Flashlight", "A creature (tagged Creature) came into the beam: it is tagged Creature.Lit while there.", "o:actor:Creature");
    ok &= api->add_component(me, FL, "Horror|Flashlight", "A flashlight (on a spot light): follows the player's view; Battery % spent by Drain a second; flickers under Flicker Below; its beam (Beam Angle, Repel Range) lights creatures.",
                             "float:Battery=100,float:Drain=1,float:Flicker Below=15,float:Recharge=100,string:Battery Item=DA_Battery,float:Beam Angle=20,float:Repel Range=600,bool:On=0,bool:Follow View=1,int:Creatures Lit=0");
    ok &= api->add_tick(me, on_tick, NULL);
    return ok ? 0 : 2;
}
RE_PLUGIN_EXPORT void re_plugin_shutdown(void) {}
