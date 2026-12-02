// HorrorDoors (T5, notas-dev/plugins-genero.md; API v2): security doors, vents and hatches.
//  - a component, Security Door: closes Door (an Interaction Door device; none: the actor's own) when Closed; with a
//    Power Load (Horror: Power) it draws while closed; in a blackout (a Power Grid's Out) every security door opens and
//    none closes again until the power is back;
//  - a component, Vent (a duct or a hatch): Sealed blocks it (the Animatronic doesn't come through a sealed one); noise
//    in it (Make Vent Noise, or the Animatronic crawling) fires On Vent Noise;
//  - nodes: Set Security Door, Toggle Security Door, Is Door Closed, Seal Vent, Make Vent Noise.
#include <math.h>
#include <stdint.h>
#include <stdio.h>
#include <string.h>

#include "plugin_api.h"

static const RePluginApi* g_api;
#define DOOR "Security Door"
#define VENT "Vent"
#define MAXD 64

typedef struct Dr { uint32_t id; int applied; } Dr; // applied: the state the device was last given (-1: none yet)
static Dr g_d[MAXD];
static uint32_t g_nd;
static bool g_was_out;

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
static bool power_out(void) {
    uint32_t g[8], n = g_api->component_actors("Power Grid", g, 8);
    for (uint32_t i = 0; i < n && i < 8; i++)
        if (get_f(g[i], "Power Grid", "Out", 0.0f) != 0.0f) return true;
    return false;
}
static Dr* dr(uint32_t id) {
    for (uint32_t i = 0; i < g_nd; i++)
        if (g_d[i].id == id) return &g_d[i];
    if (g_nd >= MAXD || !id) return NULL;
    g_d[g_nd].id = id, g_d[g_nd].applied = -1;
    return &g_d[g_nd++];
}
static uint32_t device_of(uint32_t id) {
    RePluginValue v;
    memset(&v, 0, sizeof v);
    uint32_t d = g_api->component_get(id, DOOR, "Door", &v) ? re_value_actor(&v) : 0;
    return d && g_api->actor_valid(d) ? d : id;
}
// the door's state onto its device (open: the device active) and its power load
static void apply(uint32_t id, bool closed) {
    Dr* d = dr(id);
    if (!d || d->applied == (int)closed) return;
    bool first = d->applied < 0;
    d->applied = closed;
    g_api->device_set(device_of(id), !closed);
    set_f(id, "Power Load", "On", closed ? 1.0f : 0.0f);
    if (first) return;
    RePluginValue v[2];
    memset(v, 0, sizeof v);
    re_value_set_actor(&v[0], id);
    v[1].v[0] = closed ? 1.0f : 0.0f;
    g_api->fire_event("On Security Door Changed", id, v, 2);
}
static bool set_door(uint32_t id, bool closed) {
    if (!id || !dr(id)) return false;
    if (closed && power_out()) return false; // (no power: it stays open)
    set_f(id, DOOR, "Closed", closed ? 1.0f : 0.0f);
    apply(id, closed);
    return true;
}

// --- the nodes ---
static void n_set(const RePluginValue* in, RePluginValue* out, void* user) {
    (void)user;
    out[0].v[0] = set_door(re_value_actor(&in[0]), in[1].v[0] != 0.0f) ? 1.0f : 0.0f;
}
static void n_toggle(const RePluginValue* in, RePluginValue* out, void* user) {
    (void)user;
    uint32_t id = re_value_actor(&in[0]);
    bool closed = get_f(id, DOOR, "Closed", 0.0f) == 0.0f;
    out[0].v[0] = set_door(id, closed) ? (closed ? 1.0f : 0.0f) : get_f(id, DOOR, "Closed", 0.0f);
}
static void n_closed(const RePluginValue* in, RePluginValue* out, void* user) {
    (void)user;
    out[0].v[0] = get_f(re_value_actor(&in[0]), DOOR, "Closed", 0.0f) != 0.0f ? 1.0f : 0.0f;
}
static void n_seal(const RePluginValue* in, RePluginValue* out, void* user) {
    (void)user, (void)out;
    set_f(re_value_actor(&in[0]), VENT, "Sealed", in[1].v[0] != 0.0f ? 1.0f : 0.0f);
}
static void n_noise(const RePluginValue* in, RePluginValue* out, void* user) {
    (void)user, (void)out;
    RePluginValue v;
    memset(&v, 0, sizeof v);
    uint32_t id = re_value_actor(&in[0]);
    re_value_set_actor(&v, id);
    g_api->fire_event("On Vent Noise", id, &v, 1);
}

static void on_tick(float dt, bool playing, void* user) {
    (void)user, (void)dt;
    if (!playing) {
        g_nd = 0, g_was_out = false;
        return;
    }
    bool out = power_out();
    uint32_t ids[MAXD], n = g_api->component_actors(DOOR, ids, MAXD);
    for (uint32_t i = 0; i < n && i < MAXD; i++) {
        bool closed = get_f(ids[i], DOOR, "Closed", 0.0f) != 0.0f;
        if (out && closed) set_f(ids[i], DOOR, "Closed", 0.0f), closed = false; // (the blackout opens them all)
        apply(ids[i], closed);
    }
    if (out && !g_was_out) g_api->fire_event("On Doors Failed", 0, NULL, 0);
    g_was_out = out;
}

RE_PLUGIN_EXPORT int re_plugin_init(const RePluginApi* api) {
    g_api = api;
    if (api->version < 2 || api->size < sizeof(RePluginApi)) return 1;
    const char* me = api->plugin;
    bool ok = api->add_function(me, "Set Security Door", "Horror|Doors", "Door (an actor with a Security Door) closed or open. Done: false when it can't close (no power).",
                                "i:actor:Door,i:bool:Closed,o:bool:Done", false, n_set, NULL);
    ok &= api->add_function(me, "Toggle Security Door", "Horror|Doors", "Door closed if open, open if closed (a button by the door). Closed: how it is now.", "i:actor:Door,o:bool:Closed", false, n_toggle, NULL);
    ok &= api->add_function(me, "Is Door Closed", "Horror|Doors", "Door's Security Door is closed.", "i:actor:Door,o:bool:Closed", true, n_closed, NULL);
    ok &= api->add_function(me, "Seal Vent", "Horror|Doors", "Vent (a duct or a hatch) sealed or open: nothing crawls through a sealed one.", "i:actor:Vent,i:bool:Sealed", false, n_seal, NULL);
    ok &= api->add_function(me, "Make Vent Noise", "Horror|Doors", "A noise in Vent (something crawling, a thrown can): On Vent Noise.", "i:actor:Vent", false, n_noise, NULL);
    ok &= api->add_event(me, "On Security Door Changed", "Horror|Doors", "Door closed or opened.", "o:actor:Door,o:bool:Closed");
    ok &= api->add_event(me, "On Doors Failed", "Horror|Doors", "The blackout opened every security door.", "");
    ok &= api->add_event(me, "On Vent Noise", "Horror|Doors", "Something in Vent (the Animatronic crawling, Make Vent Noise).", "o:actor:Vent");
    ok &= api->add_component(me, DOOR, "Horror|Doors", "A security door: Door (an Interaction Door; none: this actor's) shut while Closed. With a Power Load it draws while closed; a blackout opens it.",
                             "actor:Door,bool:Closed=0");
    ok &= api->add_component(me, VENT, "Horror|Doors", "A duct or a hatch the Animatronic can crawl through, unless Sealed.", "bool:Sealed=0");
    ok &= api->add_tick(me, on_tick, NULL);
    return ok ? 0 : 2;
}
RE_PLUGIN_EXPORT void re_plugin_shutdown(void) {}
