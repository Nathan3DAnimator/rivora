// HorrorSaveRoom (T19, notas-dev/plugins-genero.md; API v2): saves that cost something, rooms where nothing hunts you.
//  - a component, Save Room (a room's middle): within Radius the player is safe: tagged Player.Safe, which the AI's sight
//    never sees (its sight rule), the tension eased to Calm (On Enter Safe Room, On Leave Safe Room);
//  - a component, Save Point (the room's typewriter, tape recorder, desk): Save At Point saves the progress to Slot when
//    the player stands within Use Range, spending one Save Item from its inventory (none: On Save Denied; Save Item
//    empty: free saves); Saves counts them;
//  - nodes: Save At Point, Is Safe; events On Game Saved, On Save Denied, On Enter Safe Room, On Leave Safe Room.
#include <math.h>
#include <stdint.h>
#include <stdio.h>
#include <string.h>

#include "plugin_api.h"

static const RePluginApi* g_api;
#define RM "Save Room"
#define PT "Save Point"
#define SAFE "Player.Safe"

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
static void ev(const char* name, uint32_t a, uint32_t b) {
    RePluginValue v[2];
    memset(v, 0, sizeof v);
    re_value_set_actor(&v[0], a), re_value_set_actor(&v[1], b);
    g_api->fire_event(name, a, v, 2);
}
static float dist2(const float a[3], const float b[3]) { return (a[0] - b[0]) * (a[0] - b[0]) + (a[1] - b[1]) * (a[1] - b[1]) + (a[2] - b[2]) * (a[2] - b[2]); }

static struct { uint32_t room; bool rule; } S;

static void n_save(const RePluginValue* in, RePluginValue* out, void* user) {
    (void)user;
    uint32_t pt = re_value_actor(&in[0]), p = g_api->player_pawn();
    float a[3], b[3];
    RePluginValue v;
    if (!pt || !p || !g_api->component_get(pt, PT, "Use Range", &v) || !g_api->actor_location(pt, a) || !g_api->actor_location(p, b)) return;
    if (dist2(a, b) > v.v[0] * v.v[0]) return; // (too far: not denied, just not there)
    const char* item = get_s(pt, PT, "Save Item");
    if (item[0] && g_api->inventory_count(p, item) < 1) {
        ev("On Save Denied", pt, p);
        return;
    }
    const char* slot = get_s(pt, PT, "Slot");
    char disp[96];
    snprintf(disp, sizeof disp, "%s", g_api->actor_name(pt));
    if (!g_api->progress_save(slot[0] ? slot : "SaveRoom", disp)) return;
    if (item[0]) g_api->inventory_remove(p, item, 1);
    set_f(pt, PT, "Saves", get_f(pt, PT, "Saves", 0.0f) + 1.0f);
    out[0].v[0] = 1.0f;
    ev("On Game Saved", pt, p);
}
static void n_safe(const RePluginValue* in, RePluginValue* out, void* user) {
    (void)user, (void)in;
    out[0].v[0] = S.room ? 1.0f : 0.0f;
    re_value_set_actor(&out[1], S.room);
}

static void on_tick(float dt, bool playing, void* user) {
    (void)user, (void)dt;
    if (!playing) {
        memset(&S, 0, sizeof S);
        return;
    }
    if (!S.rule) S.rule = g_api->ai_sight_rule(SAFE, 0.0f); // (nothing sees into a safe room)
    uint32_t p = g_api->player_pawn();
    float pp[3];
    if (!p || !g_api->actor_location(p, pp)) return;
    uint32_t ids[32], n = g_api->component_actors(RM, ids, 32), in_room = 0;
    for (uint32_t i = 0; i < n && i < 32 && !in_room; i++) {
        float at[3], r = get_f(ids[i], RM, "Radius", 400.0f);
        if (g_api->actor_location(ids[i], at) && dist2(at, pp) <= r * r) in_room = ids[i];
    }
    if (in_room != S.room) {
        if (S.room) ev("On Leave Safe Room", S.room, p);
        g_api->actor_tag_set(p, SAFE, in_room != 0);
        if (in_room) g_api->horror_tension(get_f(in_room, RM, "Calm", 0.0f), 2.0f), ev("On Enter Safe Room", in_room, p);
        S.room = in_room;
    }
}

RE_PLUGIN_EXPORT int re_plugin_init(const RePluginApi* api) {
    g_api = api;
    if (api->version < 2 || api->size < sizeof(RePluginApi)) return 1;
    const char* me = api->plugin;
    bool ok = api->add_function(me, "Save At Point", "Horror|Save Room", "The progress saved at Point (a Save Point) if the player stands within its Use Range, spending one Save Item. Saved: false without the item (On Save Denied) or too far.",
                                "i:actor:Point,o:bool:Saved", false, n_save, NULL);
    ok &= api->add_function(me, "Is Safe", "Horror|Save Room", "Whether the player is in a safe room now, and which.", "o:bool:Safe,o:actor:Room", true, n_safe, NULL);
    ok &= api->add_event(me, "On Game Saved", "Horror|Save Room", "The progress was saved at a save point.", "o:actor:Point,o:actor:Player");
    ok &= api->add_event(me, "On Save Denied", "Horror|Save Room", "A save point refused: no save item.", "o:actor:Point,o:actor:Player");
    ok &= api->add_event(me, "On Enter Safe Room", "Horror|Save Room", "The player came into a safe room.", "o:actor:Room,o:actor:Player");
    ok &= api->add_event(me, "On Leave Safe Room", "Horror|Save Room", "The player left a safe room.", "o:actor:Room,o:actor:Player");
    ok &= api->add_component(me, RM, "Horror|Save Room", "A safe room: within Radius the player is tagged Player.Safe (the AI never sees it) and the tension eases to Calm.", "float:Radius=400,float:Calm=0");
    ok &= api->add_component(me, PT, "Horror|Save Room", "A save point: Save At Point within Use Range saves to Slot, spending one Save Item (empty: free).",
                             "string:Slot=SaveRoom,string:Save Item=DA_InkRibbon,float:Use Range=150,int:Saves=0");
    ok &= api->add_tick(me, on_tick, NULL);
    return ok ? 0 : 2;
}
RE_PLUGIN_EXPORT void re_plugin_shutdown(void) {}
