// HorrorPuzzle (T11, notas-dev/plugins-genero.md; API v2): the puzzles of the genre, each one opening its Target (a door,
// a hatch, a lift: an Interaction device set active) when solved, with On Puzzle Solved.
//  - Combination Lock: Code (digits); Enter Digit / Try Code; a wrong one On Wrong Code (and Max Attempts: locked out);
//  - Fuse Box: Needed fuses (Fuse Item from the player's inventory, Insert Fuse); powered at the last one;
//  - Lever Sequence: its Puzzle Levers (Interaction levers, each with an Index and the Sequence) pulled in Order ("2,1,3");
//    a wrong pull resets them all (On Wrong Order);
//  - Piece Socket: the actor tagged Piece Tag set down within Snap Range snaps in (On Piece Placed); the Group's sockets
//    all filled solve it (the first socket of the group opens its Target);
//  - Locked Door: Key Item in the player's inventory unlocks it (Unlock With Key; Consume: the key is used up).
#include <math.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include "plugin_api.h"

static const RePluginApi* g_api;
#define CL "Combination Lock"
#define FB "Fuse Box"
#define LS "Lever Sequence"
#define PL "Puzzle Lever"
#define PS "Piece Socket"
#define LD "Locked Door"
#define MAXA 64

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
static void set_s(uint32_t id, const char* comp, const char* field, const char* s) {
    RePluginValue v;
    memset(&v, 0, sizeof v);
    g_api->set_string(&v, s);
    g_api->component_set(id, comp, field, &v);
}
static bool has(uint32_t id, const char* comp) {
    RePluginValue v;
    return id && g_api->component_get(id, comp, "Solved", &v);
}
static void ev1(const char* ev, uint32_t a) {
    RePluginValue v;
    memset(&v, 0, sizeof v);
    re_value_set_actor(&v, a);
    g_api->fire_event(ev, a, &v, 1);
}
// solved: its Target opened, On Puzzle Solved
static void solve(uint32_t a, const char* comp) {
    if (get_f(a, comp, "Solved", 0.0f) != 0.0f) return;
    set_f(a, comp, "Solved", 1.0f);
    uint32_t t = get_a(a, comp, "Target");
    if (t) g_api->device_set(t, true);
    ev1("On Puzzle Solved", a);
}

// --- the combination lock ---
static void wrong(uint32_t a) {
    set_f(a, CL, "Attempts", get_f(a, CL, "Attempts", 0.0f) + 1.0f);
    set_s(a, CL, "Entered", "");
    ev1("On Wrong Code", a);
}
static bool locked_out(uint32_t a) {
    float mx = get_f(a, CL, "Max Attempts", 0.0f);
    return mx > 0.0f && get_f(a, CL, "Attempts", 0.0f) >= mx;
}
static void n_digit(const RePluginValue* in, RePluginValue* out, void* user) {
    (void)user;
    uint32_t a = re_value_actor(&in[0]);
    if (!has(a, CL) || get_f(a, CL, "Solved", 0.0f) != 0.0f || locked_out(a)) return;
    const char* code = get_s(a, CL, "Code");
    char e[64];
    snprintf(e, sizeof e, "%s%d", get_s(a, CL, "Entered"), ((int)in[1].v[0] % 10 + 10) % 10);
    set_s(a, CL, "Entered", e);
    if (strlen(e) < strlen(code)) return; // (more to come)
    if (!strcmp(e, code)) solve(a, CL), out[0].v[0] = 1.0f;
    else wrong(a);
}
static void n_try(const RePluginValue* in, RePluginValue* out, void* user) {
    (void)user;
    uint32_t a = re_value_actor(&in[0]);
    if (!has(a, CL) || locked_out(a)) return;
    if (!strcmp(re_value_string(&in[1]), get_s(a, CL, "Code"))) solve(a, CL), out[0].v[0] = 1.0f;
    else wrong(a);
}
// --- the fuse box ---
static void n_fuse(const RePluginValue* in, RePluginValue* out, void* user) {
    (void)user;
    uint32_t a = re_value_actor(&in[0]);
    if (!has(a, FB) || get_f(a, FB, "Solved", 0.0f) != 0.0f) return;
    if (g_api->inventory_remove(g_api->player_pawn(), get_s(a, FB, "Fuse Item"), 1) < 1) return; // (none carried)
    float fitted = get_f(a, FB, "Fitted", 0.0f) + 1.0f;
    set_f(a, FB, "Fitted", fitted);
    out[0].v[0] = 1.0f;
    if (fitted >= get_f(a, FB, "Needed", 3.0f)) solve(a, FB);
}
// --- the locked door ---
static void n_key(const RePluginValue* in, RePluginValue* out, void* user) {
    (void)user;
    uint32_t a = re_value_actor(&in[0]), p = g_api->player_pawn();
    if (!has(a, LD) || get_f(a, LD, "Solved", 0.0f) != 0.0f) return;
    const char* key = get_s(a, LD, "Key Item");
    if (g_api->inventory_count(p, key) < 1) return;
    if (get_f(a, LD, "Consume", 0.0f) != 0.0f) g_api->inventory_remove(p, key, 1);
    solve(a, LD);
    if (!get_a(a, LD, "Target")) g_api->device_set(a, true); // (the door itself)
    out[0].v[0] = 1.0f;
}
static void n_reset(const RePluginValue* in, RePluginValue* out, void* user) {
    (void)user, (void)out;
    uint32_t a = re_value_actor(&in[0]);
    const char* comps[] = { CL, FB, LS, PS, LD };
    for (int k = 0; k < 5; k++)
        if (has(a, comps[k])) set_f(a, comps[k], "Solved", 0.0f);
    if (has(a, CL)) set_s(a, CL, "Entered", ""), set_f(a, CL, "Attempts", 0.0f);
    if (has(a, FB)) set_f(a, FB, "Fitted", 0.0f);
    if (has(a, LS)) set_s(a, LS, "Progress", "");
    if (has(a, PS)) set_f(a, PS, "Filled", 0.0f);
}
static void n_state(const RePluginValue* in, RePluginValue* out, void* user) {
    (void)user;
    uint32_t a = re_value_actor(&in[0]);
    const char* comps[] = { CL, FB, LS, PS, LD };
    for (int k = 0; k < 5; k++)
        if (has(a, comps[k])) {
            out[0].v[0] = get_f(a, comps[k], "Solved", 0.0f);
            out[1].v[0] = k == 0 ? get_f(a, CL, "Attempts", 0.0f) : k == 1 ? get_f(a, FB, "Fitted", 0.0f) : k == 2 ? get_f(a, LS, "Mistakes", 0.0f) : k == 3 ? get_f(a, PS, "Filled", 0.0f) : 0.0f;
            return;
        }
}

// --- the levers and the pieces (each frame) ---
static struct { uint32_t id; bool was; } g_lv[MAXA];
static uint32_t g_nlv;
static bool lever_was(uint32_t id, bool now) {
    for (uint32_t i = 0; i < g_nlv; i++)
        if (g_lv[i].id == id) {
            bool w = g_lv[i].was;
            g_lv[i].was = now;
            return w;
        }
    if (g_nlv < MAXA) g_lv[g_nlv].id = id, g_lv[g_nlv++].was = now;
    return now; // (the first look: no pull)
}
static void lever_pulled(uint32_t lever) {
    uint32_t sq = get_a(lever, PL, "Sequence");
    if (!has(sq, LS) || get_f(sq, LS, "Solved", 0.0f) != 0.0f) return;
    char prog[64];
    const char* p0 = get_s(sq, LS, "Progress");
    snprintf(prog, sizeof prog, "%s%s%d", p0, p0[0] ? "," : "", (int)get_f(lever, PL, "Index", 0.0f));
    const char* order = get_s(sq, LS, "Order");
    size_t n = strlen(prog);
    if (strncmp(order, prog, n) || (order[n] && order[n] != ',')) { // wrong: every lever of the sequence back up
        set_f(sq, LS, "Mistakes", get_f(sq, LS, "Mistakes", 0.0f) + 1.0f);
        set_s(sq, LS, "Progress", "");
        uint32_t ls[MAXA], m = g_api->component_actors(PL, ls, MAXA);
        for (uint32_t i = 0; i < m && i < MAXA; i++)
            if (get_a(ls[i], PL, "Sequence") == sq) g_api->device_set(ls[i], false), lever_was(ls[i], false);
        ev1("On Wrong Order", sq);
        return;
    }
    set_s(sq, LS, "Progress", prog);
    if (!order[n]) solve(sq, LS);
}
static void on_tick(float dt, bool playing, void* user) {
    (void)user, (void)dt;
    if (!playing) {
        g_nlv = 0;
        return;
    }
    uint32_t ls[MAXA], n = g_api->component_actors(PL, ls, MAXA);
    for (uint32_t i = 0; i < n && i < MAXA; i++) {
        bool now = g_api->device_active(ls[i]), was = lever_was(ls[i], now); // (every frame: its last state kept)
        if (now && !was) lever_pulled(ls[i]);
    }
    uint32_t ps[MAXA], np = g_api->component_actors(PS, ps, MAXA);
    for (uint32_t i = 0; i < np && i < MAXA; i++) { // a piece set down close snaps in
        uint32_t s = ps[i];
        if (get_f(s, PS, "Filled", 0.0f) != 0.0f) continue;
        float at[3], r = get_f(s, PS, "Snap Range", 40.0f);
        if (!g_api->actor_location(s, at)) continue;
        uint32_t pc[MAXA], m = g_api->actors_with_tag(get_s(s, PS, "Piece Tag"), pc, MAXA);
        for (uint32_t k = 0; k < m && k < MAXA; k++) {
            float q[3];
            if (!g_api->actor_location(pc[k], q)) continue;
            float d2 = (q[0] - at[0]) * (q[0] - at[0]) + (q[1] - at[1]) * (q[1] - at[1]) + (q[2] - at[2]) * (q[2] - at[2]);
            if (d2 > r * r) continue;
            g_api->actor_set_location(pc[k], at);
            g_api->actor_tag_set(pc[k], get_s(s, PS, "Piece Tag"), false); // (in place: not a loose piece any more)
            set_f(s, PS, "Filled", 1.0f);
            RePluginValue v[2];
            memset(v, 0, sizeof v);
            re_value_set_actor(&v[0], s), re_value_set_actor(&v[1], pc[k]);
            g_api->fire_event("On Piece Placed", s, v, 2);
            // the group: all its sockets filled solve it (on its first socket: the one with the Target)
            const char* grp = get_s(s, PS, "Group");
            bool all = true;
            uint32_t first = 0;
            for (uint32_t j = 0; j < np && j < MAXA; j++)
                if (!strcmp(get_s(ps[j], PS, "Group"), grp)) {
                    if (!first && get_a(ps[j], PS, "Target")) first = ps[j];
                    all &= get_f(ps[j], PS, "Filled", 0.0f) != 0.0f;
                }
            if (all) solve(first ? first : s, PS);
            break;
        }
    }
}

RE_PLUGIN_EXPORT int re_plugin_init(const RePluginApi* api) {
    g_api = api;
    if (api->version < 2 || api->size < sizeof(RePluginApi)) return 1;
    const char* me = api->plugin;
    bool ok = api->add_function(me, "Enter Digit", "Horror|Puzzle", "A digit (0-9) into Lock: at the code's length it opens (Opened) or it's a wrong code.", "i:actor:Lock,i:int:Digit,o:bool:Opened", false, n_digit, NULL);
    ok &= api->add_function(me, "Try Code", "Horror|Puzzle", "The whole Code tried on Lock (a keypad's Enter).", "i:actor:Lock,i:string:Code,o:bool:Opened", false, n_try, NULL);
    ok &= api->add_function(me, "Insert Fuse", "Horror|Puzzle", "A fuse from the player's inventory into Box (its Fuse Item). Inserted: false without one or when it's full.", "i:actor:Box,o:bool:Inserted", false, n_fuse, NULL);
    ok &= api->add_function(me, "Unlock With Key", "Horror|Puzzle", "Door unlocked with its Key Item from the player's inventory. Unlocked: false without the key.", "i:actor:Door,o:bool:Unlocked", false, n_key, NULL);
    ok &= api->add_function(me, "Reset Puzzle", "Horror|Puzzle", "Puzzle back to unsolved (its code, fuses, levers' progress, piece).", "i:actor:Puzzle", false, n_reset, NULL);
    ok &= api->add_function(me, "Get Puzzle State", "Horror|Puzzle", "Whether Puzzle is solved, and its count (a lock's wrong attempts, a box's fuses, a sequence's mistakes, a socket filled).",
                            "i:actor:Puzzle,o:bool:Solved,o:int:Count", true, n_state, NULL);
    ok &= api->add_event(me, "On Puzzle Solved", "Horror|Puzzle", "A puzzle was solved: its Target opened.", "o:actor:Puzzle");
    ok &= api->add_event(me, "On Wrong Code", "Horror|Puzzle", "A wrong code on a combination lock.", "o:actor:Lock");
    ok &= api->add_event(me, "On Wrong Order", "Horror|Puzzle", "A lever pulled out of order: the sequence starts over.", "o:actor:Sequence");
    ok &= api->add_event(me, "On Piece Placed", "Horror|Puzzle", "A piece snapped into its socket.", "o:actor:Socket,o:actor:Piece");
    ok &= api->add_component(me, CL, "Horror|Puzzle", "A combination lock: Code (digits) entered by Enter Digit or Try Code opens Target; Max Attempts (0: no limit) wrong ones lock it out.",
                             "string:Code=1234,actor:Target,float:Max Attempts=0,string:Entered,int:Attempts=0,bool:Solved=0");
    ok &= api->add_component(me, FB, "Horror|Puzzle", "A fuse box: Needed fuses (Fuse Item from the player's inventory) power Target.", "string:Fuse Item=DA_Fuse,float:Needed=3,actor:Target,int:Fitted=0,bool:Solved=0");
    ok &= api->add_component(me, LS, "Horror|Puzzle", "A lever puzzle: its Puzzle Levers pulled in Order (their Index, \"2,1,3\") open Target; a wrong pull resets them.",
                             "string:Order=1,actor:Target,string:Progress,int:Mistakes=0,bool:Solved=0");
    ok &= api->add_component(me, PL, "Horror|Puzzle", "A lever of a Lever Sequence (an Interaction Lever): its Index in the order.", "int:Index=1,actor:Sequence");
    ok &= api->add_component(me, PS, "Horror|Puzzle", "A socket: the actor tagged Piece Tag set within Snap Range snaps in; every socket of its Group filled opens the Target (set it on one of them).",
                             "string:Piece Tag=Piece,float:Snap Range=40,string:Group=A,actor:Target,bool:Filled=0,bool:Solved=0");
    ok &= api->add_component(me, LD, "Horror|Puzzle", "A locked door: Key Item in the player's inventory unlocks it (Unlock With Key) and opens Target (none: itself); Consume uses the key up.",
                             "string:Key Item=DA_Key,bool:Consume=0,actor:Target,bool:Solved=0");
    ok &= api->add_tick(me, on_tick, NULL);
    return ok ? 0 : 2;
}
RE_PLUGIN_EXPORT void re_plugin_shutdown(void) {}
