// HorrorMask (T16, notas-dev/plugins-genero.md; API v2): a mask or a costume that fools the creatures' eyes.
//  - a component, Mask (on the player): worn (Wear Mask), the player is tagged Player.Disguised and the AI sees it only
//    within Sight Scale x its sight radius (a creature right beside it still does: the AI's sight rules); running (over
//    Run Speed) gives it away while it runs (On Mask Broken), Uses counts the times it was put on;
//  - nodes: Wear Mask, Is Masked; events On Mask Worn, On Mask Broken.
#include <math.h>
#include <stdint.h>
#include <string.h>

#include "plugin_api.h"

static const RePluginApi* g_api;
#define MK "Mask"
#define TAG "Player.Disguised"

static float get_f(uint32_t id, const char* field, float fallback) {
    RePluginValue v;
    memset(&v, 0, sizeof v);
    return g_api->component_get(id, MK, field, &v) ? v.v[0] : fallback;
}
static void set_f(uint32_t id, const char* field, float x) {
    RePluginValue v;
    memset(&v, 0, sizeof v);
    v.v[0] = x;
    g_api->component_set(id, MK, field, &v);
}
static uint32_t wearer(void) {
    uint32_t p = g_api->player_pawn();
    RePluginValue v;
    return p && g_api->component_get(p, MK, "Worn", &v) ? p : 0;
}
static void ev(const char* name, uint32_t a) {
    RePluginValue v;
    memset(&v, 0, sizeof v);
    re_value_set_actor(&v, a);
    g_api->fire_event(name, a, &v, 1);
}

static struct { float last[3], scale; bool have, effective, broken; } M;

static void n_wear(const RePluginValue* in, RePluginValue* out, void* user) {
    (void)user, (void)out;
    uint32_t p = wearer();
    if (!p) return;
    bool on = in[0].v[0] != 0.0f, was = get_f(p, "Worn", 0.0f) != 0.0f;
    set_f(p, "Worn", on ? 1.0f : 0.0f);
    if (on && !was) set_f(p, "Uses", get_f(p, "Uses", 0.0f) + 1.0f), ev("On Mask Worn", p);
}
static void n_is(const RePluginValue* in, RePluginValue* out, void* user) {
    (void)user, (void)in;
    uint32_t p = wearer();
    out[0].v[0] = p ? get_f(p, "Worn", 0.0f) : 0.0f;
    out[1].v[0] = M.effective ? 1.0f : 0.0f;
}

static void on_tick(float dt, bool playing, void* user) {
    (void)user;
    if (!playing) {
        memset(&M, 0, sizeof M);
        return;
    }
    uint32_t p = wearer();
    float at[3];
    if (!p || !g_api->actor_location(p, at)) return;
    float sc = fminf(fmaxf(get_f(p, "Sight Scale", 0.2f), 0.0f), 1.0f);
    if (sc != M.scale) M.scale = sc, g_api->ai_sight_rule(TAG, sc); // (the rule: seen only that close)
    float speed = 0.0f;
    if (M.have && dt > 0.0f) speed = sqrtf((at[0] - M.last[0]) * (at[0] - M.last[0]) + (at[1] - M.last[1]) * (at[1] - M.last[1])) / dt;
    memcpy(M.last, at, 12), M.have = true;
    bool worn = get_f(p, "Worn", 0.0f) != 0.0f;
    bool running = speed > get_f(p, "Run Speed", 350.0f) && speed < 5000.0f; // (a teleport isn't a run)
    bool eff = worn && !running;
    if (worn && running && !M.broken) M.broken = true, ev("On Mask Broken", p);
    if (!running) M.broken = false;
    if (eff != M.effective) g_api->actor_tag_set(p, TAG, eff), M.effective = eff;
}

RE_PLUGIN_EXPORT int re_plugin_init(const RePluginApi* api) {
    g_api = api;
    if (api->version < 2 || api->size < sizeof(RePluginApi)) return 1;
    const char* me = api->plugin;
    bool ok = api->add_function(me, "Wear Mask", "Horror|Mask", "The player puts the mask on (Worn) or takes it off.", "i:bool:Worn", false, n_wear, NULL);
    ok &= api->add_function(me, "Is Masked", "Horror|Mask", "Whether the mask is worn, and whether it fools the creatures now (not while running).", "o:bool:Worn,o:bool:Effective", true, n_is, NULL);
    ok &= api->add_event(me, "On Mask Worn", "Horror|Mask", "The player put the mask on.", "o:actor:Player");
    ok &= api->add_event(me, "On Mask Broken", "Horror|Mask", "The player ran with the mask on: the creatures see through it while it runs.", "o:actor:Player");
    ok &= api->add_component(me, MK, "Horror|Mask", "A mask or costume: worn, the player is tagged Player.Disguised and the AI sees it only within Sight Scale x its sight radius; running over Run Speed gives it away.",
                             "bool:Worn=0,float:Sight Scale=0.2,float:Run Speed=350,int:Uses=0");
    ok &= api->add_tick(me, on_tick, NULL);
    return ok ? 0 : 2;
}
RE_PLUGIN_EXPORT void re_plugin_shutdown(void) {}
