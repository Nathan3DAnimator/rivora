// FarmFieldWeather (S17, notas-dev/plugins-genero.md; API v2): the seasons on the fields.
//  - a component, Field Weather, on one actor (the farm's): each new day of the calendar (N13) may bring rain by its
//    season (Rain Chance times the season's share, a few hours long; seeded: a year replays), or, when the level's
//    regional weather is on (a Rain actor's Regional Weather, Q27.6), the storms' rain where each plot is;
//  - the plots (Farm: Crop Types' Crop Plot): the rain wets their soil (the Ground Field's moisture), the sun dries it by
//    the temperature; a frost (the calendar's temperature below 0) kills a young crop that is not Frost Hardy (sprouted or
//    growing: flattened, mulched); a wet field can't be harvested (Can Harvest: the harvesters ask);
//  - nodes: Get Field Weather, Can Harvest, Set Rain; events On Rain Started, On Rain Stopped, On Frost.
#include <math.h>
#include <stdint.h>
#include <stdio.h>
#include <string.h>

#include "plugin_api.h"

static const RePluginApi* g_api;
#define COMP "Field Weather"
#define PLOT "Crop Plot"
#define MAXP 64

static struct {
    bool on;            // playing with a Field Weather
    uint32_t id;
    int day;            // the calendar's day last seen (-1: none)
    float rain_from, rain_to; // today's rain (hours; from >= to: none)
    double forced_until; // Set Rain: the calendar's days it rains until (a set of the date isn't time passing)
    bool raining, frost;
    double days_prev;
    uint32_t rng;
} W = { .day = -1 };

static float get_f(uint32_t id, const char* comp, const char* field, float fb) {
    RePluginValue v;
    memset(&v, 0, sizeof v);
    return g_api->component_get(id, comp, field, &v) ? v.v[0] : fb;
}
static void set_f(uint32_t id, const char* comp, const char* field, float x) {
    RePluginValue v;
    memset(&v, 0, sizeof v);
    v.v[0] = x;
    g_api->component_set(id, comp, field, &v);
}
static float rnd(void) {
    W.rng ^= W.rng << 13, W.rng ^= W.rng >> 17, W.rng ^= W.rng << 5;
    return (float)(W.rng & 0xFFFFFF) / 16777216.0f;
}
static uint32_t plot_brush(uint32_t id, int op, float strength, float value) {
    float c[3] = { 0, 0, 0 }, dir[2] = { 1, 0 };
    g_api->actor_location(id, c);
    float at[2] = { c[0], c[1] };
    return g_api->ground_brush(op, at, dir, get_f(id, PLOT, "Width", 4000.0f), get_f(id, PLOT, "Length", 4000.0f), strength, value);
}
static float plot_moisture(uint32_t id) {
    float c[3] = { 0, 0, 0 }, s[8] = { 0 };
    g_api->actor_location(id, c);
    return g_api->ground_sample(c[0], c[1], s) ? s[2] : 0.0f;
}
// raining over a plot now: the regional weather's storms there, else today's rain (or Set Rain's)
static float rain_at(uint32_t plot, float hour) {
    if (get_f(W.id, COMP, "Regional", 1.0f) != 0.0f) {
        float c[3] = { 0, 0, 0 }, o[4];
        g_api->actor_location(plot, c);
        if (g_api->weather_at(c[0], c[1], o)) return o[0];
    }
    float cal[8] = { 0 };
    g_api->calendar_get(cal);
    if ((double)cal[7] < W.forced_until || (hour >= W.rain_from && hour < W.rain_to)) return get_f(W.id, COMP, "Rain Rate", 4.0f);
    return 0.0f;
}

// --- the nodes ---
static void n_get(const RePluginValue* in, RePluginValue* out, void* user) {
    (void)user, (void)in;
    float cal[8] = { 0 };
    g_api->calendar_get(cal);
    out[0].v[0] = W.raining ? 1.0f : 0.0f;
    out[1].v[0] = cal[6];
    out[2].v[0] = cal[6] < 0.0f ? 1.0f : 0.0f;
    out[3].v[0] = W.rain_to > W.rain_from ? 1.0f : 0.0f;
}
static void n_can(const RePluginValue* in, RePluginValue* out, void* user) {
    (void)user;
    uint32_t id = re_value_actor(&in[0]);
    float m = plot_moisture(id), cal[8] = { 0 };
    g_api->calendar_get(cal);
    float limit = W.id ? get_f(W.id, COMP, "Harvest Moisture", 0.65f) : 0.65f;
    out[0].v[0] = m < limit && rain_at(id, cal[3]) <= 0.0f ? 1.0f : 0.0f;
    out[1].v[0] = m;
}
static void n_rain(const RePluginValue* in, RePluginValue* out, void* user) {
    (void)user, (void)out;
    float cal[8] = { 0 };
    g_api->calendar_get(cal);
    W.forced_until = in[0].v[0] != 0.0f ? (double)cal[7] + fmaxf(in[1].v[0], 0.1f) / 24.0 : 0.0;
    if (in[0].v[0] == 0.0f) W.rain_to = W.rain_from; // (and today's rain over)
}

static void fire(const char* ev, uint32_t a) {
    RePluginValue v;
    memset(&v, 0, sizeof v);
    re_value_set_actor(&v, a);
    g_api->fire_event(ev, a, &v, 1);
}

static void on_tick(float dt, bool playing, void* user) {
    (void)user, (void)dt;
    uint32_t ids[MAXP];
    if (!playing || !g_api->component_actors(COMP, ids, 1)) {
        memset(&W, 0, sizeof W), W.day = -1;
        return;
    }
    if (!W.on) W.on = true, W.id = ids[0], W.rng = 0x2545F491u ^ (uint32_t)get_f(ids[0], COMP, "Seed", 1.0f) * 2654435761u, W.days_prev = -1.0;
    float cal[8] = { 0 };
    g_api->calendar_get(cal);
    int day = (int)cal[0];
    double days = cal[7];
    // a new day: its rain, by the season (spring and autumn wetter)
    if (day != W.day) {
        static const float share[4] = { 1.2f, 0.7f, 1.3f, 0.9f };
        float chance = get_f(W.id, COMP, "Rain Chance", 0.3f) * share[(int)cal[1] & 3];
        W.rain_from = W.rain_to = 0.0f;
        if (rnd() < chance) W.rain_from = 2.0f + rnd() * 16.0f, W.rain_to = fminf(W.rain_from + 2.0f + rnd() * 6.0f, 24.0f);
        W.day = day;
    }
    float dh = W.days_prev >= 0.0 ? (float)((days - W.days_prev) * 24.0) : 0.0f; // (game hours since the last frame)
    W.days_prev = days;
    if (dh < 0.0f) dh = 0.0f;
    if (dh > 72.0f) dh = 72.0f; // (the date set far ahead: at most three days of weather on the soil)
    float temp = cal[6];
    uint32_t np = g_api->component_actors(PLOT, ids, MAXP);
    bool any_rain = false;
    for (uint32_t i = 0; i < np && i < MAXP; i++) {
        float r = rain_at(ids[i], cal[3]);
        any_rain |= r > 0.0f;
        if (dh <= 0.0f) continue;
        if (r > 0.0f) plot_brush(ids[i], RE_GROUND_WET, fminf(r * dh * 0.02f, 1.0f), 0.0f);       // (4 mm/h: +8% an hour)
        else plot_brush(ids[i], RE_GROUND_DRY, fminf(dh * 0.006f * (1.0f + fmaxf(temp, 0.0f) / 15.0f), 1.0f), 0.0f); // (a warm day dries it)
    }
    any_rain |= rain_at(W.id, cal[3]) > 0.0f; // (raining on the farm, plots or not)
    if (any_rain != W.raining) W.raining = any_rain, fire(any_rain ? "On Rain Started" : "On Rain Stopped", W.id);
    set_f(W.id, COMP, "Raining", W.raining ? 1.0f : 0.0f);
    // the frost: the young crops that it doesn't spare
    bool frost = temp < 0.0f;
    if (frost && !W.frost) {
        for (uint32_t i = 0; i < np && i < MAXP; i++) {
            if (get_f(ids[i], PLOT, "Frost Hardy", 1.0f) != 0.0f || get_f(ids[i], PLOT, "Sown Day", -1.0f) < 0.0f) continue;
            uint32_t n = plot_brush(ids[i], RE_GROUND_STAGE_IF, 1.0f, (float)(RE_STAGE_SPROUTED + RE_STAGE_MULCHED * 16));
            n += plot_brush(ids[i], RE_GROUND_STAGE_IF, 1.0f, (float)(RE_STAGE_GROWING + RE_STAGE_MULCHED * 16));
            if (n) set_f(ids[i], PLOT, "Sown Day", -1.0f), fire("On Frost", ids[i]); // (dead: it grows no more)
        }
    }
    W.frost = frost;
}

RE_PLUGIN_EXPORT int re_plugin_init(const RePluginApi* api) {
    g_api = api;
    if (api->version < 2 || api->size < sizeof(RePluginApi)) return 1; // (an engine without the calendar and the weather)
    const char* me = api->plugin;
    bool ok = api->add_function(me, "Get Field Weather", "Farm|Field Weather", "The fields' weather now: Raining, the Temperature (C, the calendar's), Frost (below 0), Rain Today.",
                                "o:bool:Raining,o:float:Temperature,o:bool:Frost,o:bool:Rain Today", true, n_get, NULL);
    ok &= api->add_function(me, "Can Harvest", "Farm|Field Weather", "Plot (a Crop Plot) is dry enough to harvest (not raining there; its soil's moisture under Harvest Moisture). Moisture: 0-1.",
                            "i:actor:Plot,o:bool:Can Harvest,o:float:Moisture", true, n_can, NULL);
    ok &= api->add_function(me, "Set Rain", "Farm|Field Weather", "Rain on the fields for Hours (game hours) now, or stop today's rain.", "i:bool:Raining,i:float:Hours", false, n_rain, NULL);
    ok &= api->add_event(me, "On Rain Started", "Farm|Field Weather", "It started raining on the fields.", "o:actor:Weather");
    ok &= api->add_event(me, "On Rain Stopped", "Farm|Field Weather", "The rain on the fields stopped.", "o:actor:Weather");
    ok &= api->add_event(me, "On Frost", "Farm|Field Weather", "A frost killed Plot's young crop (not frost hardy).", "o:actor:Plot");
    ok &= api->add_component(me, COMP, "Farm|Field Weather",
                             "The fields' weather (one, on the farm): a day's rain by Rain Chance and the season (Rain Rate mm/h), or the regional weather's storms (Regional); the soil wets and dries, frost kills young crops, Harvest Moisture the wettest field a harvester may cut.",
                             "float:Rain Chance=0.3,float:Rain Rate=4,bool:Regional=1,float:Harvest Moisture=0.65,int:Seed=1,bool:Raining=0");
    ok &= api->add_tick(me, on_tick, NULL);
    return ok ? 0 : 2;
}
RE_PLUGIN_EXPORT void re_plugin_shutdown(void) {}
