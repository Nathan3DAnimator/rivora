// HorrorSanity (T10, notas-dev/plugins-genero.md; API v2): fear that builds in the dark and at the sight of the creatures.
//  - a component, Sanity (on the player): Sanity (0-100) drops Dark Drain a second where the local lights give it less
//    than Dark Below lux, Sight Drain a second while a creature (tagged Creature) is in view within Sight Range; it
//    comes back Recover a second in the light with none in view. The horror kit's tension follows it (its curves: the
//    grain, the vignette, the muffled sound); under Hallucinate Below, hallucinations (the Hallucination filter, stronger
//    the lower it is: On Hallucination); On Sanity Low crossing it, On Sanity Lost at 0;
//  - nodes: Get Sanity, Restore Sanity.
#include <math.h>
#include <stdint.h>
#include <string.h>

#include "plugin_api.h"

static const RePluginApi* g_api;
#define SN "Sanity"

static float get_f(uint32_t id, const char* field, float fallback) {
    RePluginValue v;
    memset(&v, 0, sizeof v);
    return g_api->component_get(id, SN, field, &v) ? v.v[0] : fallback;
}
static void set_f(uint32_t id, const char* field, float x) {
    RePluginValue v;
    memset(&v, 0, sizeof v);
    v.v[0] = x;
    g_api->component_set(id, SN, field, &v);
}
static uint32_t holder(void) {
    uint32_t p = g_api->player_pawn();
    RePluginValue v;
    if (p && g_api->component_get(p, SN, "Sanity", &v)) return p;
    uint32_t ids[1];
    return g_api->component_actors(SN, ids, 1) ? ids[0] : 0;
}
static void ev(const char* name, uint32_t a, float x) {
    RePluginValue v[2];
    memset(v, 0, sizeof v);
    re_value_set_actor(&v[0], a), v[1].v[0] = x;
    g_api->fire_event(name, a, v, 2);
}

static struct { float next_halluc, lux; bool dark, seeing, low, lost, have; uint32_t seed; } S;

static bool creature_in_view(const float vp[3], const float vf[3], float range) {
    uint32_t cs[64], n = g_api->actors_with_tag("Creature", cs, 64);
    for (uint32_t i = 0; i < n && i < 64; i++) {
        float c[3];
        if (!g_api->actor_location(cs[i], c)) continue;
        float d[3] = { c[0] - vp[0], c[1] - vp[1], c[2] + 90.0f - vp[2] }, l = sqrtf(d[0] * d[0] + d[1] * d[1] + d[2] * d[2]);
        if (l > 1.0f && l < range && (d[0] * vf[0] + d[1] * vf[1] + d[2] * vf[2]) / l > 0.866f) return true; // (30 degrees)
    }
    return false;
}

static void n_get(const RePluginValue* in, RePluginValue* out, void* user) {
    (void)user, (void)in;
    uint32_t p = holder();
    out[0].v[0] = p ? get_f(p, "Sanity", 100.0f) : 100.0f;
    out[1].v[0] = S.dark ? 1.0f : 0.0f;
    out[2].v[0] = S.seeing ? 1.0f : 0.0f;
    out[3].v[0] = S.lux;
}
static void n_restore(const RePluginValue* in, RePluginValue* out, void* user) {
    (void)user, (void)out;
    uint32_t p = holder();
    if (p) set_f(p, "Sanity", fminf(get_f(p, "Sanity", 100.0f) + in[0].v[0], 100.0f));
}

static void on_tick(float dt, bool playing, void* user) {
    (void)user;
    if (!playing) {
        memset(&S, 0, sizeof S);
        return;
    }
    uint32_t p = holder();
    float vp[3], vf[3];
    if (!p || !g_api->player_view(vp, vf)) return;
    if (!S.have) S.have = true, S.seed = p * 2654435761u, S.next_halluc = 2.0f;
    S.lux = g_api->light_level(vp);
    S.dark = S.lux < get_f(p, "Dark Below", 5.0f);
    S.seeing = creature_in_view(vp, vf, get_f(p, "Sight Range", 1500.0f));
    float s = get_f(p, "Sanity", 100.0f), d = 0.0f;
    if (S.dark) d -= get_f(p, "Dark Drain", 2.0f);
    if (S.seeing) d -= get_f(p, "Sight Drain", 6.0f);
    if (!S.dark && !S.seeing) d += get_f(p, "Recover", 3.0f);
    float s2 = fminf(fmaxf(s + d * dt, 0.0f), 100.0f);
    if (s2 != s) set_f(p, "Sanity", s2);
    g_api->horror_tension(1.0f - s2 / 100.0f, 1.0f); // (the kit's curves: grain, vignette, the sound muffled)
    float below = get_f(p, "Hallucinate Below", 50.0f);
    if (s2 < below && !S.low) S.low = true, ev("On Sanity Low", p, s2);
    if (s2 >= below + 5.0f) S.low = false;
    if (s2 <= 0.0f && !S.lost) S.lost = true, ev("On Sanity Lost", p, 0.0f);
    if (s2 > 10.0f) S.lost = false;
    S.next_halluc -= dt;
    if (S.low && S.next_halluc <= 0.0f) { // a hallucination: 1.5 s, stronger the lower; the next in 2-6 s (sooner when low)
        float k = below > 0.0f ? 1.0f - s2 / below : 1.0f;
        g_api->horror_filter("Hallucination", 0.3f + 0.7f * k, 0.3f, 1.5f, 1.0f);
        set_f(p, "Episodes", get_f(p, "Episodes", 0.0f) + 1.0f);
        S.seed = S.seed * 1664525u + 1013904223u;
        S.next_halluc = 2.0f + 4.0f * (1.0f - k) * (float)(S.seed >> 8) / 16777216.0f + 1.0f;
        ev("On Hallucination", p, k);
    }
}

RE_PLUGIN_EXPORT int re_plugin_init(const RePluginApi* api) {
    g_api = api;
    if (api->version < 2 || api->size < sizeof(RePluginApi)) return 1;
    const char* me = api->plugin;
    bool ok = api->add_function(me, "Get Sanity", "Horror|Sanity", "The player's Sanity (0-100), whether it stands in the dark, whether it sees a creature, and the light where its eyes are (lux).",
                                "o:float:Sanity,o:bool:In Dark,o:bool:Sees Creature,o:float:Light", true, n_get, NULL);
    ok &= api->add_function(me, "Restore Sanity", "Horror|Sanity", "Amount back to the player's Sanity (a pill, a safe room).", "i:float:Amount", false, n_restore, NULL);
    ok &= api->add_event(me, "On Sanity Low", "Horror|Sanity", "Sanity fell under Hallucinate Below.", "o:actor:Player,o:float:Sanity");
    ok &= api->add_event(me, "On Sanity Lost", "Horror|Sanity", "Sanity reached 0.", "o:actor:Player,o:float:Sanity");
    ok &= api->add_event(me, "On Hallucination", "Horror|Sanity", "A hallucination began (its strength 0-1).", "o:actor:Player,o:float:Strength");
    ok &= api->add_component(me, SN, "Horror|Sanity", "The player's fear: Sanity drops in the dark (under Dark Below lux) and at the sight of creatures (tag Creature, within Sight Range), comes back in the light; the tension follows; hallucinations under Hallucinate Below.",
                             "float:Sanity=100,float:Dark Below=5,float:Dark Drain=2,float:Sight Drain=6,float:Sight Range=1500,float:Recover=3,float:Hallucinate Below=50,int:Episodes=0");
    ok &= api->add_tick(me, on_tick, NULL);
    return ok ? 0 : 2;
}
RE_PLUGIN_EXPORT void re_plugin_shutdown(void) {}
