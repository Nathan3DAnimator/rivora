// HorrorCrawler (T20, notas-dev/plugins-genero.md; API v2): a creature that crawls on walls and ceilings and through vents.
//  - a component, Wall Crawler: it follows its Route (a Spline actor drawn over the floor, up a wall, across the ceiling)
//    at Speed, its body turned to the way (pitched up a wall: the route's slope), upside down between Ceiling From and
//    Ceiling To (cm along the route), hidden inside a vent between Vent From and Vent To (On Enter Vent, On Exit Vent),
//    looping or stopping at the end (Loop); its gait broken: it freezes and lurches (Twitch: how often, how much) and its
//    animation moves in uneven steps (the servo steps, a crooked body);
//  - nodes: Set Crawler Active, Get Crawler State; events On Enter Vent, On Exit Vent.
#include <math.h>
#include <stdint.h>
#include <string.h>

#include "plugin_api.h"

static const RePluginApi* g_api;
#define WC "Wall Crawler"
#define MAXC 16

static float get_f(uint32_t id, const char* field, float fallback) {
    RePluginValue v;
    memset(&v, 0, sizeof v);
    return g_api->component_get(id, WC, field, &v) ? v.v[0] : fallback;
}
static void set_f(uint32_t id, const char* field, float x) {
    RePluginValue v;
    memset(&v, 0, sizeof v);
    v.v[0] = x;
    g_api->component_set(id, WC, field, &v);
}
static uint32_t get_a(uint32_t id, const char* field) {
    RePluginValue v;
    memset(&v, 0, sizeof v);
    return g_api->component_get(id, WC, field, &v) ? re_value_actor(&v) : 0;
}
static bool between(float s, float a, float b) { return a >= 0.0f && b > a && s >= a && s <= b; }

static struct { uint32_t id, seed; float freeze, lurch, next; bool in_vent; } g_c[MAXC];
static uint32_t g_nc;
static int slot(uint32_t id) {
    for (uint32_t i = 0; i < g_nc; i++)
        if (g_c[i].id == id) return (int)i;
    if (g_nc >= MAXC) return -1;
    memset(&g_c[g_nc], 0, sizeof g_c[0]);
    g_c[g_nc].id = id, g_c[g_nc].seed = id * 2654435761u + 7u, g_c[g_nc].next = 1.0f;
    return (int)g_nc++;
}
static float rnd(int s) {
    g_c[s].seed = g_c[s].seed * 1664525u + 1013904223u;
    return (float)(g_c[s].seed >> 8) / 16777216.0f;
}

static void n_active(const RePluginValue* in, RePluginValue* out, void* user) {
    (void)user, (void)out;
    uint32_t c = re_value_actor(&in[0]);
    RePluginValue v;
    if (c && g_api->component_get(c, WC, "Active", &v)) set_f(c, "Active", in[1].v[0] != 0.0f ? 1.0f : 0.0f);
}
static void n_state(const RePluginValue* in, RePluginValue* out, void* user) {
    (void)user;
    uint32_t c = re_value_actor(&in[0]);
    float s = get_f(c, "Progress", 0.0f);
    out[0].v[0] = s;
    out[1].v[0] = between(s, get_f(c, "Vent From", -1.0f), get_f(c, "Vent To", -1.0f)) ? 1.0f : 0.0f;
    out[2].v[0] = between(s, get_f(c, "Ceiling From", -1.0f), get_f(c, "Ceiling To", -1.0f)) ? 1.0f : 0.0f;
    out[3].v[0] = get_f(c, "Vent Entries", 0.0f);
}

static void on_tick(float dt, bool playing, void* user) {
    (void)user;
    if (!playing) {
        g_nc = 0;
        return;
    }
    uint32_t ids[MAXC], n = g_api->component_actors(WC, ids, MAXC);
    for (uint32_t i = 0; i < n && i < MAXC; i++) {
        uint32_t c = ids[i], route = get_a(c, "Route");
        int s = slot(c);
        float len = 0.0f, here[3];
        if (s < 0 || !route || !g_api->spline_sample(route, 0.0f, here, &len) || len <= 1.0f) continue;
        float tw = fminf(fmaxf(get_f(c, "Twitch", 0.3f), 0.0f), 1.0f);
        g_api->anim_step(c, get_f(c, "Active", 1.0f) != 0.0f ? 14.0f : 0.0f, tw * 0.6f); // (the crooked, uneven body)
        if (get_f(c, "Active", 1.0f) == 0.0f) continue;
        // the gait: now and then it freezes, then lurches ahead
        g_c[s].next -= dt;
        if (g_c[s].next <= 0.0f && tw > 0.0f) g_c[s].freeze = 0.15f + 0.35f * rnd(s) * tw, g_c[s].lurch = 0.25f, g_c[s].next = 0.6f + 2.0f * (1.0f - tw) + rnd(s);
        float k = 1.0f;
        if (g_c[s].freeze > 0.0f) g_c[s].freeze -= dt, k = 0.0f;
        else if (g_c[s].lurch > 0.0f) g_c[s].lurch -= dt, k = 1.0f + 2.0f * tw;
        float sp = get_f(c, "Progress", 0.0f) + get_f(c, "Speed", 250.0f) * k * dt;
        if (sp >= len) sp = get_f(c, "Loop", 1.0f) != 0.0f ? fmodf(sp, len) : len;
        set_f(c, "Progress", sp);
        float at[3], ahead[3], back[3], l2;
        g_api->spline_sample(route, sp, at, &l2);
        g_api->spline_sample(route, fminf(sp + 20.0f, len), ahead, &l2);
        g_api->spline_sample(route, fmaxf(sp - 20.0f, 0.0f), back, &l2);
        float d[3] = { ahead[0] - back[0], ahead[1] - back[1], ahead[2] - back[2] }, h = sqrtf(d[0] * d[0] + d[1] * d[1]);
        bool ceil = between(sp, get_f(c, "Ceiling From", -1.0f), get_f(c, "Ceiling To", -1.0f));
        float rot[3] = { atan2f(d[2], h > 1e-3f ? h : 1e-3f) * 57.29578f, h > 1e-3f ? atan2f(d[1], d[0]) * 57.29578f : 0.0f, ceil ? 180.0f : 0.0f };
        if (h <= 1e-3f) g_api->actor_rotation(c, rot), rot[0] = d[2] > 0.0f ? 90.0f : -90.0f; // (straight up: its yaw kept)
        g_api->actor_set_location(c, at);
        g_api->actor_set_rotation(c, rot);
        bool vent = between(sp, get_f(c, "Vent From", -1.0f), get_f(c, "Vent To", -1.0f));
        if (vent != g_c[s].in_vent) {
            g_c[s].in_vent = vent;
            g_api->actor_set_hidden(c, vent);
            if (vent) set_f(c, "Vent Entries", get_f(c, "Vent Entries", 0.0f) + 1.0f), g_api->ai_noise(at, 0.5f, c); // (a scrape in the duct)
            RePluginValue v;
            memset(&v, 0, sizeof v);
            re_value_set_actor(&v, c);
            g_api->fire_event(vent ? "On Enter Vent" : "On Exit Vent", c, &v, 1);
        }
    }
}

RE_PLUGIN_EXPORT int re_plugin_init(const RePluginApi* api) {
    g_api = api;
    if (api->version < 2 || api->size < sizeof(RePluginApi)) return 1;
    const char* me = api->plugin;
    bool ok = api->add_function(me, "Set Crawler Active", "Horror|Crawler", "Crawler moves along its route (Active) or holds still where it is.", "i:actor:Crawler,i:bool:Active", false, n_active, NULL);
    ok &= api->add_function(me, "Get Crawler State", "Horror|Crawler", "Crawler's Progress along its route (cm), whether it is inside a vent or on the ceiling, and its vent entries.",
                            "i:actor:Crawler,o:float:Progress,o:bool:In Vent,o:bool:On Ceiling,o:int:Vent Entries", true, n_state, NULL);
    ok &= api->add_event(me, "On Enter Vent", "Horror|Crawler", "The crawler went into a vent (hidden).", "o:actor:Crawler");
    ok &= api->add_event(me, "On Exit Vent", "Horror|Crawler", "The crawler came out of a vent.", "o:actor:Crawler");
    ok &= api->add_component(me, WC, "Horror|Crawler", "A creature crawling along Route (a Spline over the floor, the walls, the ceiling) at Speed: turned to the way, upside down from Ceiling From to Ceiling To, hidden in a vent from Vent From to Vent To (cm), a broken gait (Twitch).",
                             "actor:Route,float:Speed=250,float:Twitch=0.3,bool:Loop=1,float:Vent From=-1,float:Vent To=-1,float:Ceiling From=-1,float:Ceiling To=-1,float:Progress=0,int:Vent Entries=0,bool:Active=1");
    ok &= api->add_tick(me, on_tick, NULL);
    return ok ? 0 : 2;
}
RE_PLUGIN_EXPORT void re_plugin_shutdown(void) {}
