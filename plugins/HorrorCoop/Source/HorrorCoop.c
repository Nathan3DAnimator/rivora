// HorrorCoop (T26, notas-dev/plugins-genero.md; API v2): horror for several players.
//  - a component, Co-op Player (each player's pawn, with a Health component whose death is an event): at 0 health it is
//    downed, not dead (tagged Player.Downed: the creatures leave it; On Downed); a teammate holding Revive within Revive
//    Range for Revive Seconds brings it back with Revive Health (On Revived). Its voice (its voice chat Talker) is heard
//    at its pawn, fading to nothing at Voice Range from the local player (the proximity voice);
//  - a component, Hunter (a creature): every Retarget Seconds it picks its prey among the players up: the nearest, much
//    more the one alone (no teammate within 800 cm) and the hurt; it goes after it (the AI's move, else straight) and
//    hurts it Contact Damage a second within 120 cm (On Target Chosen);
//  - nodes: Revive, Get Co-op State, Get Hunter Target; events On Downed, On Revived, On Target Chosen.
#include <math.h>
#include <stdint.h>
#include <string.h>

#include "plugin_api.h"

static const RePluginApi* g_api;
#define CP "Co-op Player"
#define HU "Hunter"
#define MAXP 8
#define DOWN "Player.Downed"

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
static void set_a(uint32_t id, const char* comp, const char* field, uint32_t a) {
    RePluginValue v;
    memset(&v, 0, sizeof v);
    re_value_set_actor(&v, a);
    g_api->component_set(id, comp, field, &v);
}
static void ev(const char* name, uint32_t a, uint32_t b) {
    RePluginValue v[2];
    memset(v, 0, sizeof v);
    re_value_set_actor(&v[0], a), re_value_set_actor(&v[1], b);
    g_api->fire_event(name, a, v, 2);
}
static float d2d(const float a[3], const float b[3]) { return sqrtf((a[0] - b[0]) * (a[0] - b[0]) + (a[1] - b[1]) * (a[1] - b[1])); }

static struct { uint32_t id, reviver; float progress; bool down, holding; } g_p[MAXP];
static uint32_t g_np;
static struct { uint32_t id; float t, order; } g_h[16];
static uint32_t g_nh;
static bool g_rule;

static int pslot(uint32_t id) {
    for (uint32_t i = 0; i < g_np; i++)
        if (g_p[i].id == id) return (int)i;
    if (g_np >= MAXP) return -1;
    memset(&g_p[g_np], 0, sizeof g_p[0]);
    g_p[g_np].id = id;
    return (int)g_np++;
}

static void n_revive(const RePluginValue* in, RePluginValue* out, void* user) {
    (void)user;
    uint32_t r = re_value_actor(&in[0]), d = re_value_actor(&in[1]);
    int s = d ? pslot(d) : -1;
    if (s < 0 || !g_p[s].down || r == d) return;
    float a[3], b[3];
    bool near_ = g_api->actor_location(r, a) && g_api->actor_location(d, b) && d2d(a, b) <= get_f(d, CP, "Revive Range", 150.0f);
    g_p[s].holding = in[2].v[0] != 0.0f && near_, g_p[s].reviver = r;
    out[0].v[0] = g_p[s].progress;
}
static void n_state(const RePluginValue* in, RePluginValue* out, void* user) {
    (void)user;
    uint32_t a = re_value_actor(&in[0]);
    float mx = 0.0f;
    out[2].v[0] = g_api->health(a, &mx);
    for (uint32_t i = 0; i < g_np; i++)
        if (g_p[i].id == a) out[0].v[0] = g_p[i].down ? 1.0f : 0.0f, out[1].v[0] = g_p[i].progress;
    out[3].v[0] = get_f(a, CP, "Revives", 0.0f);
}
static void n_target(const RePluginValue* in, RePluginValue* out, void* user) {
    (void)user;
    uint32_t h = re_value_actor(&in[0]);
    RePluginValue v;
    memset(&v, 0, sizeof v);
    if (g_api->component_get(h, HU, "Target", &v)) out[0] = v;
    out[1].v[0] = get_f(h, HU, "Retargets", 0.0f);
}

static void players_tick(float dt, uint32_t* ids, uint32_t n) {
    uint32_t me = g_api->player_pawn();
    float mp[3];
    bool have_me = me && g_api->actor_location(me, mp);
    for (uint32_t i = 0; i < n; i++) {
        uint32_t p = ids[i];
        int s = pslot(p);
        if (s < 0) continue;
        float h = g_api->health(p, NULL);
        if (!g_p[s].down && h <= 0.0f) { // downed
            g_p[s].down = true, g_p[s].progress = 0.0f;
            g_api->actor_tag_set(p, DOWN, true);
            g_api->character_speed(p, 0.0f);
            set_f(p, CP, "Downed", 1.0f);
            ev("On Downed", p, 0);
        }
        if (g_p[s].down) { // the revive: held within range, else it drains back
            if (g_p[s].holding) g_p[s].progress += dt / fmaxf(get_f(p, CP, "Revive Seconds", 3.0f), 0.05f);
            else g_p[s].progress = fmaxf(g_p[s].progress - dt, 0.0f);
            g_p[s].holding = false; // (Revive is called every frame it is held)
            if (g_p[s].progress >= 1.0f) {
                g_api->revive(p, get_f(p, CP, "Revive Health", 30.0f));
                g_api->actor_tag_set(p, DOWN, false);
                g_api->character_speed(p, get_f(p, CP, "Walk Speed", 400.0f));
                g_p[s].down = false, g_p[s].progress = 0.0f;
                set_f(p, CP, "Downed", 0.0f), set_f(p, CP, "Revives", get_f(p, CP, "Revives", 0.0f) + 1.0f);
                ev("On Revived", p, g_p[s].reviver);
            }
        }
        // the proximity voice: its talker heard at its pawn, by the distance to this player
        int talker = (int)get_f(p, CP, "Talker", -1.0f);
        float at[3];
        if (talker >= 0 && p != me && have_me && g_api->actor_location(p, at)) {
            float range = fmaxf(get_f(p, CP, "Voice Range", 2000.0f), 1.0f), k = 1.0f - d2d(at, mp) / range;
            g_api->voice_talker(talker, p, k > 0.0f ? k : 0.0f);
        }
    }
}
static void hunters_tick(float dt, const uint32_t* ps, uint32_t np) {
    uint32_t hs[16], n = g_api->component_actors(HU, hs, 16);
    for (uint32_t i = 0; i < n && i < 16; i++) {
        uint32_t h = hs[i];
        int s = -1;
        for (uint32_t k = 0; k < g_nh; k++)
            if (g_h[k].id == h) s = (int)k;
        if (s < 0 && g_nh < 16) s = (int)g_nh++, g_h[s].id = h, g_h[s].t = 0.0f, g_h[s].order = 0.0f;
        if (s < 0) continue;
        float hp[3];
        if (!g_api->actor_location(h, hp)) continue;
        g_h[s].t -= dt;
        RePluginValue tv;
        memset(&tv, 0, sizeof tv);
        g_api->component_get(h, HU, "Target", &tv);
        uint32_t cur = re_value_actor(&tv);
        bool cur_down = cur && g_api->actor_has_tag(cur, DOWN);
        if (g_h[s].t <= 0.0f || !cur || cur_down) { // the prey: near, alone, hurt
            g_h[s].t = get_f(h, HU, "Retarget Seconds", 2.0f);
            uint32_t best = 0;
            float best_s = 1e30f, range = get_f(h, HU, "Sense Range", 3000.0f);
            for (uint32_t a = 0; a < np; a++) {
                float pa[3], mx = 1.0f;
                if (g_api->actor_has_tag(ps[a], DOWN) || !g_api->actor_location(ps[a], pa)) continue;
                float d = d2d(pa, hp);
                if (d > range) continue;
                float mate = 1e9f;
                for (uint32_t b = 0; b < np; b++) {
                    float pb[3];
                    if (b != a && !g_api->actor_has_tag(ps[b], DOWN) && g_api->actor_location(ps[b], pb)) mate = fminf(mate, d2d(pa, pb));
                }
                float hl = g_api->health(ps[a], &mx), frac = mx > 0.0f ? hl / mx : 1.0f;
                float score = d * (mate > 800.0f ? 0.5f : 1.0f) * (0.5f + 0.5f * frac); // (alone: twice as tempting; hurt: up to twice)
                if (score < best_s) best_s = score, best = ps[a];
            }
            if (best != cur) {
                set_a(h, HU, "Target", best);
                if (best) set_f(h, HU, "Retargets", get_f(h, HU, "Retargets", 0.0f) + 1.0f), ev("On Target Chosen", h, best);
                cur = best, g_h[s].order = 0.0f;
            }
        }
        float tp[3];
        if (!cur || !g_api->actor_location(cur, tp)) continue;
        float d = d2d(tp, hp), speed = get_f(h, HU, "Speed", 400.0f);
        g_h[s].order -= dt;
        bool ai = false;
        if (g_h[s].order <= 0.0f) g_h[s].order = 0.5f, ai = g_api->ai_move_to(h, tp, speed);
        if (!ai && d > 100.0f) { // (no AI agent: straight at it)
            float k = fminf(speed * dt, d - 100.0f) / d;
            float at[3] = { hp[0] + (tp[0] - hp[0]) * k, hp[1] + (tp[1] - hp[1]) * k, hp[2] };
            g_api->actor_set_location(h, at);
            g_api->actor_set_yaw(h, atan2f(tp[1] - hp[1], tp[0] - hp[0]) * 57.29578f);
        }
        if (d < 120.0f) g_api->apply_damage(cur, get_f(h, HU, "Contact Damage", 10.0f) * dt, "Bite", h);
    }
}

static void on_tick(float dt, bool playing, void* user) {
    (void)user;
    if (!playing) {
        g_np = g_nh = 0;
        return;
    }
    if (!g_rule) g_rule = g_api->ai_sight_rule(DOWN, 0.0f); // (a downed player is left alone)
    uint32_t ids[MAXP], n = g_api->component_actors(CP, ids, MAXP);
    if (n > MAXP) n = MAXP;
    players_tick(dt, ids, n);
    hunters_tick(dt, ids, n);
}

RE_PLUGIN_EXPORT int re_plugin_init(const RePluginApi* api) {
    g_api = api;
    if (api->version < 2 || api->size < sizeof(RePluginApi)) return 1;
    const char* me = api->plugin;
    bool ok = api->add_function(me, "Revive", "Horror|Co-op", "Reviver works on Downed while Holding (call it every frame the key is held, within Revive Range). Progress: 0-1 (at 1 it's up).",
                                "i:actor:Reviver,i:actor:Downed,i:bool:Holding,o:float:Progress", false, n_revive, NULL);
    ok &= api->add_function(me, "Get Co-op State", "Horror|Co-op", "Whether Player is downed, its revive's progress, its health and the times it was revived.",
                            "i:actor:Player,o:bool:Downed,o:float:Revive,o:float:Health,o:int:Revives", true, n_state, NULL);
    ok &= api->add_function(me, "Get Hunter Target", "Horror|Co-op", "The player Hunter goes after now and how many times it changed prey.", "i:actor:Hunter,o:actor:Target,o:int:Retargets", true, n_target, NULL);
    ok &= api->add_event(me, "On Downed", "Horror|Co-op", "A player went down (0 health): a teammate can revive it.", "o:actor:Player,o:actor:By");
    ok &= api->add_event(me, "On Revived", "Horror|Co-op", "A downed player is up again (who revived it).", "o:actor:Player,o:actor:Reviver");
    ok &= api->add_event(me, "On Target Chosen", "Horror|Co-op", "A hunter picked its prey.", "o:actor:Hunter,o:actor:Target");
    ok &= api->add_component(me, CP, "Horror|Co-op", "A co-op player: downed at 0 health (revived by a teammate within Revive Range in Revive Seconds, with Revive Health); its voice chat Talker heard at its pawn up to Voice Range.",
                             "float:Revive Range=150,float:Revive Seconds=3,float:Revive Health=30,float:Walk Speed=400,float:Voice Range=2000,int:Talker=-1,bool:Downed=0,int:Revives=0");
    ok &= api->add_component(me, HU, "Horror|Co-op", "A creature that picks its prey among the players: the nearest, the one alone, the hurt (every Retarget Seconds, within Sense Range), chased at Speed, Contact Damage a second up close.",
                             "float:Sense Range=3000,float:Speed=400,float:Retarget Seconds=2,float:Contact Damage=10,actor:Target,int:Retargets=0");
    ok &= api->add_tick(me, on_tick, NULL);
    return ok ? 0 : 2;
}
RE_PLUGIN_EXPORT void re_plugin_shutdown(void) {}
