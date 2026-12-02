// FarmFieldFog (N28, notas-dev/luz.md "Neblina do campo"; API v2 + N2 + N13 + S17): the low morning fog over the fields.
//  - a component, Field Fog, on an actor scaled over a field (100 cm a unit of scale each way, as a Local Fog Volume): the
//    plugin gives the actor a Local Fog Volume (box, thinning upward, with the drifting noise: patches and wisps) and
//    sets its density every frame from
//      the hour (the calendar's, N13): it forms after Form Hour, is thickest at Peak Hour (dawn) and the sun burns it off
//      by Clear Hour;
//      the soil's moisture (the Ground Field's, under the actor: five samples; Moisture Weight how much it counts);
//      the cold (the calendar's temperature: a warm night makes little) and the wind (the regional weather's, S17: at
//      Wind Clears m/s none);
//    eased (a few seconds), so a skip of the clock thickens or clears it smoothly;
//  - lit by the volumetric fog (Medium and up): the sun's shafts and the lamps' halos go through it;
//  - node Get Field Fog; events On Fog Formed, On Fog Cleared.
#include <math.h>
#include <stdint.h>
#include <string.h>

#include "plugin_api.h"

static const RePluginApi* g_api;
#define FC "Field Fog"

static float get_f(uint32_t id, const char* field, float fallback) {
    RePluginValue v;
    memset(&v, 0, sizeof v);
    return g_api->component_get(id, FC, field, &v) ? v.v[0] : fallback;
}
static void set_f(uint32_t id, const char* field, float x) {
    RePluginValue v;
    memset(&v, 0, sizeof v);
    v.v[0] = x;
    g_api->component_set(id, FC, field, &v);
}
static void ev(const char* name, uint32_t a, float x) {
    RePluginValue v[2];
    memset(v, 0, sizeof v);
    re_value_set_actor(&v[0], a), v[1].v[0] = x;
    g_api->fire_event(name, a, v, 2);
}
static float smooth01(float x) {
    x = x < 0.0f ? 0.0f : x > 1.0f ? 1.0f : x;
    return x * x * (3.0f - 2.0f * x);
}
static float wrap24(float h) { return fmodf(fmodf(h, 24.0f) + 24.0f, 24.0f); }

// 0..1 by the hour: rising from Form to Peak, falling from Peak to Clear, none the rest of the day
static float hour_factor(float h, float form, float peak, float clear) {
    float t = wrap24(h - form), up = wrap24(peak - form), down = wrap24(clear - peak);
    if (up < 0.01f) up = 0.01f;
    if (down < 0.01f) down = 0.01f;
    if (t < up) return smooth01(t / up);
    if (t < up + down) return 1.0f - smooth01((t - up) / down);
    return 0.0f;
}
// the soil's moisture under the actor (0-1; -1: no Ground Field there)
static float moisture_at(uint32_t a) {
    float at[3], g[8];
    if (!g_api->actor_location(a, at)) return -1.0f;
    static const float k[5][2] = { { 0, 0 }, { 0.3f, 0.3f }, { -0.3f, 0.3f }, { 0.3f, -0.3f }, { -0.3f, -0.3f } };
    float s = 0.0f, r = 2000.0f; // (cm around its middle)
    int n = 0;
    for (int i = 0; i < 5; i++)
        if (g_api->ground_sample(at[0] + k[i][0] * r, at[1] + k[i][1] * r, g)) s += g[2], n++;
    return n ? s / (float)n : -1.0f;
}

static struct { uint32_t id; float dens; bool formed; } g_f[16];
static uint32_t g_n;

static float target_of(uint32_t a, float* hf, float* moist) {
    float c[8], w[4];
    g_api->calendar_get(c);
    *hf = hour_factor(c[3], get_f(a, "Form Hour", 21.0f), get_f(a, "Peak Hour", 6.0f), get_f(a, "Clear Hour", 10.0f));
    float m = moisture_at(a);
    *moist = m;
    float mf = m < 0.0f ? 0.6f : fminf(fmaxf(0.15f + get_f(a, "Moisture Weight", 1.0f) * m, 0.0f), 1.5f);
    float cold = fminf(fmaxf((26.0f - c[6]) / 16.0f, 0.5f), 1.2f); // (a warm night: less dew, less fog; the hour leads)
    float wind = 0.0f, at[3];
    if (g_api->actor_location(a, at) && g_api->weather_at(at[0], at[1], w)) wind = w[2];
    float clears = get_f(a, "Wind Clears", 6.0f);
    float wf = clears > 0.0f ? fmaxf(1.0f - wind / clears, 0.0f) : 1.0f;
    return get_f(a, "Max Density", 0.35f) * *hf * mf * cold * wf;
}

static void n_get(const RePluginValue* in, RePluginValue* out, void* user) {
    (void)user;
    uint32_t a = re_value_actor(&in[0]);
    float hf = 0.0f, m = 0.0f;
    float t = g_api->component_get(a, FC, "Density", &out[0]) ? target_of(a, &hf, &m) : 0.0f;
    out[0].v[0] = get_f(a, "Density", 0.0f), out[1].v[0] = t, out[2].v[0] = hf, out[3].v[0] = m;
}

static void on_tick(float dt, bool playing, void* user) {
    (void)user;
    uint32_t as[16], n = g_api->component_actors(FC, as, 16);
    if (!n) {
        g_n = 0;
        return;
    }
    float ease = playing ? fminf(dt * 0.8f, 1.0f) : 1.0f; // (in the editor at once: what the hour gives)
    for (uint32_t i = 0; i < n && i < 16; i++) {
        uint32_t a = as[i];
        int s = -1;
        for (uint32_t k = 0; k < g_n; k++)
            if (g_f[k].id == a) s = (int)k;
        if (s < 0 && g_n < 16) s = (int)g_n++, memset(&g_f[s], 0, sizeof g_f[0]), g_f[s].id = a, g_f[s].dens = -1.0f;
        if (s < 0) continue;
        float hf, m, t = target_of(a, &hf, &m), mx = get_f(a, "Max Density", 0.35f);
        float d = g_f[s].dens < 0.0f ? t : g_f[s].dens + (t - g_f[s].dens) * ease;
        g_f[s].dens = d;
        float fv[8] = { d, get_f(a, "Height Falloff", 3.0f), 0.35f, get_f(a, "Noise", 0.6f), get_f(a, "Noise Size", 900.0f), -1.0f, -1.0f, -1.0f };
        g_api->fog_volume_set(a, fv);
        set_f(a, "Density", d), set_f(a, "Moisture", m < 0.0f ? 0.0f : m);
        if (playing && !g_f[s].formed && d > 0.5f * mx) g_f[s].formed = true, ev("On Fog Formed", a, d);
        if (playing && g_f[s].formed && d < 0.05f * mx) g_f[s].formed = false, ev("On Fog Cleared", a, d);
    }
}

RE_PLUGIN_EXPORT int re_plugin_init(const RePluginApi* api) {
    g_api = api;
    if (api->version < 2 || api->size < sizeof(RePluginApi)) return 1;
    const char* me = api->plugin;
    bool ok = api->add_function(me, "Get Field Fog", "Farm|Field Fog", "Field's fog now (1/m), what the hour, the soil and the weather ask for, the hour's share (0-1) and the soil's moisture.",
                                "i:actor:Field,o:float:Density,o:float:Target,o:float:Hour Factor,o:float:Moisture", true, n_get, NULL);
    ok &= api->add_event(me, "On Fog Formed", "Farm|Field Fog", "The fog over a field grew past half its Max Density (the night, the moisture).", "o:actor:Field,o:float:Density");
    ok &= api->add_event(me, "On Fog Cleared", "Farm|Field Fog", "The sun or the wind cleared the fog over a field.", "o:actor:Field,o:float:Density");
    ok &= api->add_component(me, FC, "Farm|Field Fog",
                             "Low morning fog over a field (scale the actor over it): forms after Form Hour, thickest at Peak Hour, gone by Clear Hour; more over wet soil and cold nights, none in the wind.",
                             "float:Max Density=0.35,float:Form Hour=21,float:Peak Hour=6,float:Clear Hour=10,float:Moisture Weight=1,float:Wind Clears=6,float:Height Falloff=3,float:Noise=0.6,float:Noise Size=900,float:Density=0,float:Moisture=0");
    ok &= api->add_tick(me, on_tick, NULL);
    return ok ? 0 : 2;
}
RE_PLUGIN_EXPORT void re_plugin_shutdown(void) {}
