// HorrorAnimatronic (T1, notas-dev/plugins-genero.md; API v2): a machine that walks the building at night.
//  - a component, Animatronic: every Move Seconds it may step to the next room of its Route (a chance of Aggression in 20,
//    plus Per Night for each night past the first: the Night Clock's Night), but never while it is seen (the engine's
//    Observed sense, N8: the player's view, or a security camera on a monitor that is up); a room through a sealed Vent
//    stops it there; at the last room (one with a Door: the office's security door) it waits Attack Seconds: the door
//    closed, it goes back to the first room (On Animatronic Blocked); open, it attacks (On Jumpscare; the Night Clocks
//    stopped: the night is lost). Its steps are in place: it is never seen moving (a cut in the camera's static);
//  - a component, Animatronic Room: a stop on Route (Step 0 the first), its place and facing the actor's own; Door: the
//    Security Door between it and the office; Vent: the duct it is reached through;
//  - nodes: Get Animatronic State, Reset Animatronic, Set Animatronic Active.
// A night clock that stopped (won or lost) stops the animatronics too. Its dice are seeded (Seed): a night replays.
#include <math.h>
#include <stdint.h>
#include <stdio.h>
#include <string.h>

#include "plugin_api.h"

static const RePluginApi* g_api;
#define ANIM "Animatronic"
#define ROOM "Animatronic Room"
#define MAXA 16
#define MAXR 64

typedef struct Anim {
    uint32_t id;
    int step;           // the room it is in (-1: not placed yet)
    float t, at_door;   // the time to its next chance; at the door since
    bool attacked;
    uint32_t moves, frozen, blocked; // its steps; the chances it had while seen; the times a door sent it back
    uint32_t rng;
} Anim;
static Anim g_a[MAXA];
static uint32_t g_na;

static float get_f(uint32_t id, const char* comp, const char* field, float fallback) {
    RePluginValue v;
    memset(&v, 0, sizeof v);
    return g_api->component_get(id, comp, field, &v) ? v.v[0] : fallback;
}
static uint32_t get_actor(uint32_t id, const char* comp, const char* field) {
    RePluginValue v;
    memset(&v, 0, sizeof v);
    uint32_t a = g_api->component_get(id, comp, field, &v) ? re_value_actor(&v) : 0;
    return a && g_api->actor_valid(a) ? a : 0;
}
static void get_s(uint32_t id, const char* comp, const char* field, char* out, size_t cap) {
    RePluginValue v;
    memset(&v, 0, sizeof v);
    snprintf(out, cap, "%s", g_api->component_get(id, comp, field, &v) ? re_value_string(&v) : "");
}
static void set_f(uint32_t id, const char* comp, const char* field, float x) {
    RePluginValue v;
    memset(&v, 0, sizeof v);
    v.v[0] = x;
    g_api->component_set(id, comp, field, &v);
}
static float rnd01(Anim* a) {
    a->rng ^= a->rng << 13, a->rng ^= a->rng >> 17, a->rng ^= a->rng << 5;
    return (float)(a->rng & 0xFFFFFF) / 16777216.0f;
}
static Anim* anim(uint32_t id) {
    for (uint32_t i = 0; i < g_na; i++)
        if (g_a[i].id == id) return &g_a[i];
    if (g_na >= MAXA || !id) return NULL;
    Anim* a = &g_a[g_na++];
    memset(a, 0, sizeof *a);
    a->id = id, a->step = -1;
    uint32_t seed = (uint32_t)get_f(id, ANIM, "Seed", 1.0f);
    a->rng = 0x9E3779B9u ^ (seed * 2654435761u) ^ id;
    if (!a->rng) a->rng = 1;
    return a;
}
// the room of Route at step (0 when none)
static uint32_t room_at(const char* route, int step) {
    uint32_t ids[MAXR], n = g_api->component_actors(ROOM, ids, MAXR);
    char r[64];
    for (uint32_t i = 0; i < n && i < MAXR; i++) {
        get_s(ids[i], ROOM, "Route", r, sizeof r);
        if (!strcmp(r, route) && (int)get_f(ids[i], ROOM, "Step", 0.0f) == step) return ids[i];
    }
    return 0;
}
static uint32_t first_clock(void) {
    uint32_t ids[1];
    return g_api->component_actors("Night Clock", ids, 1) ? ids[0] : 0;
}
static void place(Anim* a, uint32_t room, int step) {
    float p[3], yaw = 0.0f;
    if (!room || !g_api->actor_location(room, p)) return;
    g_api->actor_set_location(a->id, p);
    if (g_api->actor_yaw(room, &yaw)) g_api->actor_set_yaw(a->id, yaw);
    a->step = step, a->at_door = 0.0f;
}
static void fire(const char* ev, uint32_t a, uint32_t room) {
    RePluginValue v[2];
    memset(v, 0, sizeof v);
    re_value_set_actor(&v[0], a);
    re_value_set_actor(&v[1], room);
    g_api->fire_event(ev, a, v, room ? 2 : 1);
}

static void step_anim(Anim* a, float dt) {
    char route[64];
    get_s(a->id, ANIM, "Route", route, sizeof route);
    if (a->step < 0) place(a, room_at(route, 0), 0);
    if (a->step < 0) return;
    uint32_t here = room_at(route, a->step), door = here ? get_actor(here, ROOM, "Door") : 0;
    if (door) { // at the office's door: in, or back to the start
        a->at_door += dt;
        if (a->at_door < get_f(a->id, ANIM, "Attack Seconds", 5.0f)) return;
        if (get_f(door, "Security Door", "Closed", 0.0f) != 0.0f) {
            a->blocked++;
            uint32_t start = room_at(route, 0);
            place(a, start, 0);
            fire("On Animatronic Blocked", a->id, door);
            return;
        }
        a->attacked = true;
        uint32_t ids[8], n = g_api->component_actors("Night Clock", ids, 8);
        for (uint32_t i = 0; i < n && i < 8; i++) set_f(ids[i], "Night Clock", "Running", 0.0f); // (the night is lost)
        fire("On Jumpscare", a->id, 0);
        return;
    }
    a->t += dt;
    float per = fmaxf(get_f(a->id, ANIM, "Move Seconds", 5.0f), 0.05f);
    if (a->t < per) return;
    a->t -= per;
    uint32_t clock = first_clock();
    float night = clock ? fmaxf(get_f(clock, "Night Clock", "Night", 1.0f), 1.0f) : 1.0f;
    float aggr = fminf(get_f(a->id, ANIM, "Aggression", 6.0f) + (night - 1.0f) * get_f(a->id, ANIM, "Per Night", 3.0f), 20.0f);
    if (rnd01(a) * 20.0f >= aggr) return; // (not this time)
    if (g_api->actor_observed(a->id, 0.0f)) { // (seen: it holds still)
        a->frozen++;
        return;
    }
    uint32_t next = room_at(route, a->step + 1);
    if (!next) return;
    uint32_t vent = get_actor(next, ROOM, "Vent");
    if (vent) {
        if (get_f(vent, "Vent", "Sealed", 0.0f) != 0.0f) return; // (sealed: it waits)
        RePluginValue v;
        memset(&v, 0, sizeof v);
        re_value_set_actor(&v, vent);
        g_api->fire_event("On Vent Noise", vent, &v, 1); // (Horror: Doors' event: the crawling heard)
    }
    place(a, next, a->step + 1);
    a->moves++;
    fire("On Animatronic Moved", a->id, next);
}

// --- the nodes ---
static void n_state(const RePluginValue* in, RePluginValue* out, void* user) {
    (void)user;
    Anim* a = anim(re_value_actor(&in[0]));
    if (!a) return;
    out[0].v[0] = (float)a->step;
    out[1].v[0] = a->attacked ? 1.0f : 0.0f;
    out[2].v[0] = (float)a->moves;
    out[3].v[0] = (float)a->frozen;
}
static void n_blocked(const RePluginValue* in, RePluginValue* out, void* user) {
    (void)user;
    Anim* a = anim(re_value_actor(&in[0]));
    if (a) out[0].v[0] = (float)a->blocked;
}
static void n_reset(const RePluginValue* in, RePluginValue* out, void* user) {
    (void)user, (void)out;
    Anim* a = anim(re_value_actor(&in[0]));
    if (!a) return;
    char route[64];
    get_s(a->id, ANIM, "Route", route, sizeof route);
    a->attacked = false, a->t = 0.0f, a->moves = a->frozen = a->blocked = 0;
    place(a, room_at(route, 0), 0);
}
static void n_active(const RePluginValue* in, RePluginValue* out, void* user) {
    (void)user, (void)out;
    set_f(re_value_actor(&in[0]), ANIM, "Active", in[1].v[0] != 0.0f ? 1.0f : 0.0f);
}

static void on_tick(float dt, bool playing, void* user) {
    (void)user;
    if (!playing) {
        g_na = 0;
        return;
    }
    uint32_t clock = first_clock();
    bool night_on = !clock || get_f(clock, "Night Clock", "Running", 1.0f) != 0.0f;
    uint32_t ids[MAXA], n = g_api->component_actors(ANIM, ids, MAXA);
    for (uint32_t i = 0; i < n && i < MAXA; i++) {
        Anim* a = anim(ids[i]);
        if (!a || a->attacked || !night_on || get_f(a->id, ANIM, "Active", 1.0f) == 0.0f) continue;
        step_anim(a, dt);
    }
}

RE_PLUGIN_EXPORT int re_plugin_init(const RePluginApi* api) {
    g_api = api;
    if (api->version < 2 || api->size < sizeof(RePluginApi)) return 1;
    const char* me = api->plugin;
    bool ok = api->add_function(me, "Get Animatronic State", "Horror|Animatronic",
                                "Animatronic's Step (the room of its route: 0 the first), Attacked, its Moves and the chances it held still because it was seen (Frozen).",
                                "i:actor:Animatronic,o:int:Step,o:bool:Attacked,o:int:Moves,o:int:Frozen", true, n_state, NULL);
    ok &= api->add_function(me, "Get Animatronic Blocked", "Horror|Animatronic", "How many times a closed security door sent Animatronic back.", "i:actor:Animatronic,o:int:Blocked", true, n_blocked, NULL);
    ok &= api->add_function(me, "Reset Animatronic", "Horror|Animatronic", "Animatronic back to its route's first room, its attack and counts cleared (a new night).", "i:actor:Animatronic", false, n_reset, NULL);
    ok &= api->add_function(me, "Set Animatronic Active", "Horror|Animatronic", "Animatronic walks (Active) or stays where it is.", "i:actor:Animatronic,i:bool:Active", false, n_active, NULL);
    ok &= api->add_event(me, "On Animatronic Moved", "Horror|Animatronic", "Animatronic stepped into Room (unseen).", "o:actor:Animatronic,o:actor:Room");
    ok &= api->add_event(me, "On Animatronic Blocked", "Horror|Animatronic", "Door was closed: Animatronic went back to its first room.", "o:actor:Animatronic,o:actor:Door");
    ok &= api->add_event(me, "On Jumpscare", "Horror|Animatronic", "Animatronic got in (its door was open): the night is lost.", "o:actor:Animatronic");
    ok &= api->add_component(me, ANIM, "Horror|Animatronic",
                             "A machine that walks Route's rooms (Animatronic Room) at night: every Move Seconds a chance of Aggression in 20 (+ Per Night a night) to step on, never while seen; at the office's door it waits Attack Seconds and gets in if the door is open.",
                             "string:Route=A,float:Move Seconds=5,int:Aggression=6,int:Per Night=3,float:Attack Seconds=5,bool:Active=1,int:Seed=1");
    ok &= api->add_component(me, ROOM, "Horror|Animatronic",
                             "A stop on an Animatronic's Route (Step 0 the first; its place and facing this actor's). Door: the Security Door between it and the office (the last stop). Vent: the duct it is reached through (sealed: no way).",
                             "string:Route=A,int:Step=0,actor:Door,actor:Vent");
    ok &= api->add_tick(me, on_tick, NULL);
    return ok ? 0 : 2;
}
RE_PLUGIN_EXPORT void re_plugin_shutdown(void) {}
