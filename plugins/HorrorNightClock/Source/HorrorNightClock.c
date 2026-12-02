// HorrorNightClock (T4, notas-dev/plugins-genero.md; API v2): the night shift's clock.
//  - a component, Night Clock: the night runs from Start Hour to End Hour (12 h clock: 12 AM to 6 AM by default), an
//    hour every Hour Seconds of play while Running; On Hour at each new hour, On Night Won at the end (Running off);
//  - nodes: Get Night Time (the hour shown, the minute, the night, its state: 0 running, 1 won, 2 stopped), Start Night
//    (from the start again, the night's number: the other plugins read it as the difficulty), Stop Night (lost: the clock
//    stands still; the Animatronic stops it on its attack).
// Other plugins read and write its fields (Night, Running) by the component's name: no plugin links another.
#include <math.h>
#include <stdint.h>
#include <stdio.h>
#include <string.h>

#include "plugin_api.h"

static const RePluginApi* g_api;
#define COMP "Night Clock"
#define MAXC 8

typedef struct Clk { uint32_t id; float t; int hour; int state; } Clk; // t: seconds into the night; hour: the hours passed
static Clk g_c[MAXC];
static uint32_t g_n;

static float comp_f(uint32_t id, const char* field, float fallback) {
    RePluginValue v;
    memset(&v, 0, sizeof v);
    return g_api->component_get(id, COMP, field, &v) ? v.v[0] : fallback;
}
static void comp_set(uint32_t id, const char* field, float x) {
    RePluginValue v;
    memset(&v, 0, sizeof v);
    v.v[0] = x;
    g_api->component_set(id, COMP, field, &v);
}
static uint32_t first_clock(void) {
    uint32_t ids[1];
    return g_api->component_actors(COMP, ids, 1) ? ids[0] : 0;
}
static Clk* clk(uint32_t id) {
    if (!id) id = first_clock();
    for (uint32_t i = 0; i < g_n; i++)
        if (g_c[i].id == id) return &g_c[i];
    if (!id || g_n >= MAXC) return NULL;
    Clk* c = &g_c[g_n++];
    memset(c, 0, sizeof *c);
    c->id = id;
    return c;
}
static int hours_long(uint32_t id) {
    int s = (int)comp_f(id, "Start Hour", 12.0f) % 12, e = (int)comp_f(id, "End Hour", 6.0f) % 12;
    int h = (e - s + 12) % 12;
    return h ? h : 12;
}
static int shown_hour(uint32_t id, int passed) {
    int h = ((int)comp_f(id, "Start Hour", 12.0f) + passed) % 12;
    return h ? h : 12;
}

// --- the nodes ---
static void n_time(const RePluginValue* in, RePluginValue* out, void* user) {
    (void)user;
    Clk* c = clk(re_value_actor(&in[0]));
    if (!c) return;
    float hs = fmaxf(comp_f(c->id, "Hour Seconds", 60.0f), 0.01f);
    int passed = (int)(c->t / hs);
    out[0].v[0] = (float)shown_hour(c->id, passed);
    out[1].v[0] = c->state == 1 ? 0.0f : floorf(fmodf(c->t, hs) / hs * 60.0f);
    out[2].v[0] = comp_f(c->id, "Night", 1.0f);
    out[3].v[0] = (float)(c->state ? c->state : comp_f(c->id, "Running", 1.0f) == 0.0f ? 2 : 0);
}
static void n_start(const RePluginValue* in, RePluginValue* out, void* user) {
    (void)user, (void)out;
    Clk* c = clk(re_value_actor(&in[0]));
    if (!c) return;
    c->t = 0.0f, c->hour = 0, c->state = 0;
    if (in[1].v[0] >= 1.0f) comp_set(c->id, "Night", floorf(in[1].v[0]));
    comp_set(c->id, "Running", 1.0f);
}
static void n_stop(const RePluginValue* in, RePluginValue* out, void* user) {
    (void)user, (void)out;
    Clk* c = clk(re_value_actor(&in[0]));
    if (!c || c->state == 1) return;
    c->state = 2;
    comp_set(c->id, "Running", 0.0f);
}

static void on_tick(float dt, bool playing, void* user) {
    (void)user;
    if (!playing) {
        g_n = 0;
        return;
    }
    uint32_t ids[MAXC], n = g_api->component_actors(COMP, ids, MAXC);
    for (uint32_t i = 0; i < n && i < MAXC; i++) {
        Clk* c = clk(ids[i]);
        if (!c || c->state) continue;
        if (comp_f(c->id, "Running", 1.0f) == 0.0f) { // (stopped by someone: lost)
            c->state = 2;
            continue;
        }
        float hs = fmaxf(comp_f(c->id, "Hour Seconds", 60.0f), 0.01f);
        c->t += dt;
        int passed = (int)(c->t / hs), total = hours_long(c->id);
        RePluginValue v[2];
        while (c->hour < passed && c->hour < total) {
            c->hour++;
            memset(v, 0, sizeof v);
            re_value_set_actor(&v[0], c->id);
            v[1].v[0] = (float)shown_hour(c->id, c->hour);
            g_api->fire_event("On Hour", c->id, v, 2);
        }
        if (passed >= total) {
            c->state = 1, c->t = (float)total * hs;
            comp_set(c->id, "Running", 0.0f);
            memset(v, 0, sizeof v);
            re_value_set_actor(&v[0], c->id);
            v[1].v[0] = comp_f(c->id, "Night", 1.0f);
            g_api->fire_event("On Night Won", c->id, v, 2);
        }
    }
}

RE_PLUGIN_EXPORT int re_plugin_init(const RePluginApi* api) {
    g_api = api;
    if (api->version < 2 || api->size < sizeof(RePluginApi)) return 1;
    const char* me = api->plugin;
    bool ok = api->add_function(me, "Get Night Time", "Horror|Night Clock",
                                "Clock's time (none: the first Night Clock): the Hour shown (12, 1, 2...), the Minute, the Night, its State (0 running, 1 won: the end hour came, 2 stopped: lost).",
                                "i:actor:Clock,o:int:Hour,o:int:Minute,o:int:Night,o:int:State", true, n_time, NULL);
    ok &= api->add_function(me, "Start Night", "Horror|Night Clock", "Clock (none: the first) from its Start Hour again, as night Night (0: the same; the difficulty the other plugins read).",
                            "i:actor:Clock,i:int:Night", false, n_start, NULL);
    ok &= api->add_function(me, "Stop Night", "Horror|Night Clock", "Clock (none: the first) stands still: the night is lost (an attack, the player's death).",
                            "i:actor:Clock", false, n_stop, NULL);
    ok &= api->add_event(me, "On Hour", "Horror|Night Clock", "A new hour on Clock (Hour: the one shown).", "o:actor:Clock,o:int:Hour");
    ok &= api->add_event(me, "On Night Won", "Horror|Night Clock", "Clock reached its End Hour: night Night survived.", "o:actor:Clock,o:int:Night");
    ok &= api->add_component(me, COMP, "Horror|Night Clock",
                             "The night shift's clock: from Start Hour to End Hour (a 12 hour clock), an hour every Hour Seconds while Running; Night: the difficulty the other horror plugins read.",
                             "float:Hour Seconds=60,int:Night=1,int:Start Hour=12,int:End Hour=6,bool:Running=1");
    ok &= api->add_tick(me, on_tick, NULL);
    return ok ? 0 : 2;
}
RE_PLUGIN_EXPORT void re_plugin_shutdown(void) {}
