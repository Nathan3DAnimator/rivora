// FarmTachograph (S22, notas-dev/plugins-genero.md; API v2 + N13): a driver's hours, rest, sleep and fines.
//  - a component, Tachograph (on a truck): game hours (the calendar's) count while it moves: since the last rest and in
//    the day; standing still Rest Needed hours is a rest (the count since rest back to 0); past Driving Limit since a
//    rest or Daily Limit in a day it is over the rules: Fine Per Hour accrues (On Tacho Violation the first time);
//  - fatigue (0-1) grows while driving (a full day's limit to about 0.6, faster past the limits), falls a little at rest;
//    it darkens the view (the horror kit's tension: the vignette) and past 0.8 the driver nods off for a moment now and
//    then (a black dip: On Microsleep); Sleep skips hours (the calendar) and clears it;
//  - nodes: Sleep, Get Tacho State; events On Tacho Violation, On Microsleep.
#include <math.h>
#include <stdint.h>
#include <string.h>

#include "plugin_api.h"

static const RePluginApi* g_api;
#define TC "Tachograph"

static float get_f(uint32_t id, const char* field, float fallback) {
    RePluginValue v;
    memset(&v, 0, sizeof v);
    return g_api->component_get(id, TC, field, &v) ? v.v[0] : fallback;
}
static void set_f(uint32_t id, const char* field, float x) {
    RePluginValue v;
    memset(&v, 0, sizeof v);
    v.v[0] = x;
    g_api->component_set(id, TC, field, &v);
}
static bool has(uint32_t id) {
    RePluginValue v;
    return id && g_api->component_get(id, TC, "Fatigue", &v);
}
static float game_hours(void) {
    float c[8];
    g_api->calendar_get(c);
    return c[7] * 24.0f;
}
static void ev(const char* name, uint32_t a, float x) {
    RePluginValue v[2];
    memset(v, 0, sizeof v);
    re_value_set_actor(&v[0], a), v[1].v[0] = x;
    g_api->fire_event(name, a, v, 2);
}

static struct { uint32_t id, seed; float last_h, rest_h, nod_t; bool have, warned; } g_t[8];
static uint32_t g_nt;

static void n_sleep(const RePluginValue* in, RePluginValue* out, void* user) {
    (void)user, (void)out;
    uint32_t t = re_value_actor(&in[0]);
    float h = in[1].v[0];
    if (!has(t) || h <= 0.0f) return;
    g_api->calendar_skip(h);
    set_f(t, "Fatigue", fmaxf(get_f(t, "Fatigue", 0.0f) - h / 8.0f, 0.0f));
    set_f(t, "Since Rest", 0.0f);
    if (h >= 7.0f) set_f(t, "Driven Today", 0.0f); // (a night's sleep: a new day of driving)
    for (uint32_t i = 0; i < g_nt; i++)
        if (g_t[i].id == t) g_t[i].last_h = game_hours(), g_t[i].warned = false; // (the skipped hours are not driving)
}
static void n_state(const RePluginValue* in, RePluginValue* out, void* user) {
    (void)user;
    uint32_t t = re_value_actor(&in[0]);
    out[0].v[0] = get_f(t, "Since Rest", 0.0f), out[1].v[0] = get_f(t, "Driven Today", 0.0f), out[2].v[0] = get_f(t, "Fatigue", 0.0f), out[3].v[0] = get_f(t, "Fines", 0.0f);
}

static void on_tick(float dt, bool playing, void* user) {
    (void)user, (void)dt;
    if (!playing) {
        g_nt = 0;
        return;
    }
    uint32_t ts[8], n = g_api->component_actors(TC, ts, 8);
    float now = game_hours();
    for (uint32_t i = 0; i < n && i < 8; i++) {
        uint32_t t = ts[i];
        int s = -1;
        for (uint32_t k = 0; k < g_nt; k++)
            if (g_t[k].id == t) s = (int)k;
        if (s < 0 && g_nt < 8) s = (int)g_nt++, memset(&g_t[s], 0, sizeof g_t[0]), g_t[s].id = t, g_t[s].seed = t * 2654435761u + 3u;
        if (s < 0) continue;
        if (!g_t[s].have) {
            g_t[s].last_h = now, g_t[s].have = true;
            continue;
        }
        float dh = now - g_t[s].last_h, st[8];
        g_t[s].last_h = now;
        if (dh <= 0.0f || dh > 2.0f || !g_api->vehicle_state(t, st)) continue; // (a jump: a sleep, a load)
        bool moving = fabsf(st[0]) > 3.0f;
        float since = get_f(t, "Since Rest", 0.0f), day = get_f(t, "Driven Today", 0.0f), f = get_f(t, "Fatigue", 0.0f);
        float lim = get_f(t, "Driving Limit", 4.5f), dlim = get_f(t, "Daily Limit", 9.0f);
        if (moving) {
            since += dh, day += dh, g_t[s].rest_h = 0.0f;
            bool over = since > lim || day > dlim;
            f += dh / 15.0f * (over ? 2.0f : 1.0f);
            if (over) {
                set_f(t, "Fines", get_f(t, "Fines", 0.0f) + get_f(t, "Fine Per Hour", 200.0f) * dh);
                if (!g_t[s].warned) g_t[s].warned = true, ev("On Tacho Violation", t, since);
            }
        } else {
            g_t[s].rest_h += dh, f -= dh / 20.0f;
            if (g_t[s].rest_h >= get_f(t, "Rest Needed", 0.75f)) since = 0.0f, g_t[s].warned = false;
        }
        f = fminf(fmaxf(f, 0.0f), 1.0f);
        set_f(t, "Since Rest", since), set_f(t, "Driven Today", day), set_f(t, "Fatigue", f);
        if (g_api->vehicle_driven() == t) g_api->horror_tension(f * 0.6f, 1.0f); // (the vignette darkens with it)
        // nodding off: past 0.8, a moment of black now and then (sooner when worse)
        g_t[s].nod_t -= dt;
        if (moving && f > 0.8f && g_t[s].nod_t <= 0.0f) {
            g_t[s].seed = g_t[s].seed * 1664525u + 1013904223u;
            g_t[s].nod_t = 4.0f + 10.0f * (1.0f - f) + 4.0f * (float)(g_t[s].seed >> 8) / 16777216.0f;
            if (g_api->vehicle_driven() == t) g_api->horror_dip(0.0f, 0.0f, 0.0f, 0.15f, 0.5f, 0.35f);
            set_f(t, "Microsleeps", get_f(t, "Microsleeps", 0.0f) + 1.0f);
            ev("On Microsleep", t, f);
        }
    }
}

RE_PLUGIN_EXPORT int re_plugin_init(const RePluginApi* api) {
    g_api = api;
    if (api->version < 2 || api->size < sizeof(RePluginApi)) return 1;
    const char* me = api->plugin;
    bool ok = api->add_function(me, "Sleep", "Farm|Tachograph", "Truck's driver sleeps Hours (the calendar skips them): rested; 7 h or more, a new day of driving.", "i:actor:Truck,i:float:Hours", false, n_sleep, NULL);
    ok &= api->add_function(me, "Get Tacho State", "Farm|Tachograph", "Truck's driving hours since the last rest and today, its fatigue (0-1) and its fines.",
                            "i:actor:Truck,o:float:Since Rest,o:float:Today,o:float:Fatigue,o:float:Fines", true, n_state, NULL);
    ok &= api->add_event(me, "On Tacho Violation", "Farm|Tachograph", "A driver went past its driving limits (the hours since its rest).", "o:actor:Truck,o:float:Hours");
    ok &= api->add_event(me, "On Microsleep", "Farm|Tachograph", "A tired driver nodded off for a moment (the fatigue).", "o:actor:Truck,o:float:Fatigue");
    ok &= api->add_component(me, TC, "Farm|Tachograph", "A tachograph: Driving Limit hours since a rest (a rest: Rest Needed hours stopped), Daily Limit hours a day; past them Fine Per Hour; the driver's fatigue.",
                             "float:Driving Limit=4.5,float:Rest Needed=0.75,float:Daily Limit=9,float:Fine Per Hour=200,float:Since Rest=0,float:Driven Today=0,float:Fatigue=0,float:Fines=0,int:Microsleeps=0");
    ok &= api->add_tick(me, on_tick, NULL);
    return ok ? 0 : 2;
}
RE_PLUGIN_EXPORT void re_plugin_shutdown(void) {}
