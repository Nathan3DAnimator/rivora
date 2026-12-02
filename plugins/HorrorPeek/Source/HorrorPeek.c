// HorrorPeek (T22, notas-dev/plugins-genero.md; API v2): peek through a door ajar, lean out at a corner.
//  - a component, Lean (on the player): Set Lean (-1 left .. 1 right) eases the view Lean Distance cm sideways, a little
//    down, rolled Lean Roll degrees (Lean Speed), back to 0 when let go; On Lean when it starts leaning;
//  - a component, Peek Door (on an Interaction door): Peek Door holds it ajar (Peek Amount of its opening) while closed,
//    to look through the gap; Get Door Peek gives how open it is now;
//  - nodes: Set Lean, Get Lean, Peek Door, Get Door Peek.
#include <math.h>
#include <stdint.h>
#include <string.h>

#include "plugin_api.h"

static const RePluginApi* g_api;
#define LN "Lean"
#define PD "Peek Door"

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
static uint32_t leaner(void) {
    uint32_t p = g_api->player_pawn();
    RePluginValue v;
    return p && g_api->component_get(p, LN, "Lean", &v) ? p : 0;
}

static struct { float want, now; bool leaning; } L;

static void n_set(const RePluginValue* in, RePluginValue* out, void* user) {
    (void)user, (void)out;
    L.want = fminf(fmaxf(in[0].v[0], -1.0f), 1.0f);
}
static void n_get(const RePluginValue* in, RePluginValue* out, void* user) {
    (void)user, (void)in;
    out[0].v[0] = L.now;
}
static void n_peek(const RePluginValue* in, RePluginValue* out, void* user) {
    (void)user;
    uint32_t d = re_value_actor(&in[0]);
    RePluginValue v;
    if (!d || !g_api->component_get(d, PD, "Peek Amount", &v)) return;
    bool on = in[1].v[0] != 0.0f;
    out[0].v[0] = g_api->device_peek(d, on ? v.v[0] : 0.0f) ? 1.0f : 0.0f;
    set_f(d, PD, "Peeking", on ? 1.0f : 0.0f);
}
static void n_amount(const RePluginValue* in, RePluginValue* out, void* user) {
    (void)user;
    out[0].v[0] = g_api->device_amount(re_value_actor(&in[0]));
}

static void on_tick(float dt, bool playing, void* user) {
    (void)user;
    if (!playing) {
        if (L.now != 0.0f || L.want != 0.0f) g_api->view_lean(0.0f, 0.0f, 0.0f);
        memset(&L, 0, sizeof L);
        return;
    }
    uint32_t p = leaner();
    if (!p) return;
    float k = fminf(dt * get_f(p, LN, "Lean Speed", 6.0f), 1.0f), was = L.now;
    L.now += (L.want - L.now) * k;
    if (fabsf(L.now - L.want) < 1e-3f) L.now = L.want;
    if (L.now == was && L.now == 0.0f) return;
    float a = L.now;
    g_api->view_lean(a * get_f(p, LN, "Lean Distance", 35.0f), -fabsf(a) * 4.0f, a * get_f(p, LN, "Lean Roll", 12.0f));
    set_f(p, LN, "Lean", a);
    bool leaning = fabsf(a) > 0.5f;
    if (leaning && !L.leaning) {
        RePluginValue v[2];
        memset(v, 0, sizeof v);
        re_value_set_actor(&v[0], p), v[1].v[0] = a > 0.0f ? 1.0f : -1.0f;
        g_api->fire_event("On Lean", p, v, 2);
    }
    L.leaning = leaning;
}

RE_PLUGIN_EXPORT int re_plugin_init(const RePluginApi* api) {
    g_api = api;
    if (api->version < 2 || api->size < sizeof(RePluginApi)) return 1;
    const char* me = api->plugin;
    bool ok = api->add_function(me, "Set Lean", "Horror|Peek", "The player leans: Direction -1 left, 1 right, 0 back upright (eased by Lean Speed).", "i:float:Direction", false, n_set, NULL);
    ok &= api->add_function(me, "Get Lean", "Horror|Peek", "How far the player leans now (-1 .. 1).", "o:float:Lean", true, n_get, NULL);
    ok &= api->add_function(me, "Peek Door", "Horror|Peek", "Door (a Peek Door) held ajar by Peek Amount while closed (Peeking), or shut again. Done: false when it isn't a door.",
                            "i:actor:Door,i:bool:Peeking,o:bool:Done", false, n_peek, NULL);
    ok &= api->add_function(me, "Get Door Peek", "Horror|Peek", "How open Door is now (0 shut .. 1 open).", "i:actor:Door,o:float:Open", true, n_amount, NULL);
    ok &= api->add_event(me, "On Lean", "Horror|Peek", "The player leaned out (Direction -1 left, 1 right).", "o:actor:Player,o:float:Direction");
    ok &= api->add_component(me, LN, "Horror|Peek", "The player's lean at corners: the view Lean Distance cm aside, rolled Lean Roll degrees, eased by Lean Speed.",
                             "float:Lean Distance=35,float:Lean Roll=12,float:Lean Speed=6,float:Lean=0");
    ok &= api->add_component(me, PD, "Horror|Peek", "A door to peek through: Peek Door holds it Peek Amount open while closed.", "float:Peek Amount=0.12,bool:Peeking=0");
    ok &= api->add_tick(me, on_tick, NULL);
    return ok ? 0 : 2;
}
RE_PLUGIN_EXPORT void re_plugin_shutdown(void) {}
