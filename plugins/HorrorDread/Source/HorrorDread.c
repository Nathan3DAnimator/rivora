// HorrorDread (T24, notas-dev/plugins-genero.md; API v2): the dread soundscape, by the tension (terror.h).
//  - a component, Dread Soundscape (one in the level): four ambient layers (Calm, Uneasy, Tense, Terror: sounds by name),
//    each one's volume a crossfade over the tension (Calm at 0, Uneasy at 1/3, Tense at 2/3, Terror at 1); a heartbeat
//    above Heartbeat From, faster as it rises (one a second at its start, three past the top); a stinger when the
//    tension crosses Stinger At going up (not again for 10 s);
//  - nodes: Set Dread, Get Dread Layers; events On Heartbeat, On Stinger.
#include <math.h>
#include <stdint.h>
#include <string.h>

#include "plugin_api.h"

static const RePluginApi* g_api;
#define DS "Dread Soundscape"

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
static const char* get_s(uint32_t id, const char* comp, const char* field) {
    RePluginValue v;
    memset(&v, 0, sizeof v);
    return g_api->component_get(id, comp, field, &v) ? re_value_string(&v) : "";
}
static uint32_t scape(void) {
    uint32_t ids[1];
    return g_api->component_actors(DS, ids, 1) ? ids[0] : 0;
}

static const char* const k_layer[4] = { "Calm", "Uneasy", "Tense", "Terror" };
static struct { uint32_t h[4]; float vol[4], beat_t, last_tension, stinger_t; bool started; } D;

// A layer's share at tension t: a triangle around its point (0, 1/3, 2/3, 1), the two nearest summing to 1
static float layer_weight(int i, float t) {
    float c = (float)i / 3.0f, w = 1.0f - fabsf(t - c) * 3.0f;
    return w > 0.0f ? w : 0.0f;
}

static void n_set(const RePluginValue* in, RePluginValue* out, void* user) {
    (void)user, (void)out;
    g_api->horror_tension(fminf(fmaxf(in[0].v[0], 0.0f), 1.0f), in[1].v[0]);
}
static void n_layers(const RePluginValue* in, RePluginValue* out, void* user) {
    (void)user, (void)in;
    for (int i = 0; i < 4; i++) out[i].v[0] = D.vol[i];
}

static void start_layers(uint32_t s, float vol) {
    for (int i = 0; i < 4; i++) {
        if (D.h[i]) g_api->sound_stop(D.h[i], 0.5f);
        const char* snd = get_s(s, DS, k_layer[i]);
        D.h[i] = snd[0] ? g_api->sound_play(snd, NULL, 0.0001f + vol * D.vol[i], 1.0f, 0) : 0u;
    }
}

static void on_tick(float dt, bool playing, void* user) {
    (void)user;
    uint32_t s = scape();
    if (!playing || !s) {
        for (int i = 0; i < 4; i++)
            if (D.h[i]) g_api->sound_stop(D.h[i], 0.3f);
        memset(&D, 0, sizeof D);
        return;
    }
    float t = g_api->horror_tension_get(), vol = get_f(s, DS, "Volume", 0.8f);
    for (int i = 0; i < 4; i++) { // the layers' volumes eased toward their shares (no jumps)
        float want = layer_weight(i, t);
        D.vol[i] += (want - D.vol[i]) * fminf(dt * 2.0f, 1.0f);
        if (D.h[i]) g_api->sound_volume(D.h[i], vol * D.vol[i]);
    }
    if (!D.started) start_layers(s, vol), D.started = true, D.stinger_t = 1e9f; // (the layers: Sound Waves that loop)
    // the heartbeat: one a second at Heartbeat From, three a second at the top
    float from = get_f(s, DS, "Heartbeat From", 0.5f);
    if (t >= from) {
        float k = from < 1.0f ? (t - from) / (1.0f - from) : 1.0f, rate = 1.0f + 2.0f * fminf(fmaxf(k, 0.0f), 1.0f);
        D.beat_t += dt * rate;
        if (D.beat_t >= 1.0f) {
            D.beat_t -= 1.0f;
            const char* hb = get_s(s, DS, "Heartbeat");
            if (hb[0]) g_api->sound_play(hb, NULL, vol * (0.5f + 0.5f * k), 1.0f, 0);
            set_f(s, DS, "Heartbeats", get_f(s, DS, "Heartbeats", 0.0f) + 1.0f);
            RePluginValue v;
            memset(&v, 0, sizeof v);
            v.v[0] = rate * 60.0f;
            g_api->fire_event("On Heartbeat", s, &v, 1);
        }
    } else
        D.beat_t = 0.0f;
    // the stinger: crossing Stinger At going up
    float at = get_f(s, DS, "Stinger At", 0.8f);
    D.stinger_t += dt;
    if (D.last_tension < at && t >= at && D.stinger_t >= 10.0f) {
        D.stinger_t = 0.0f;
        const char* st = get_s(s, DS, "Stinger");
        if (st[0]) g_api->sound_play(st, NULL, vol, 1.0f, 0);
        set_f(s, DS, "Stingers", get_f(s, DS, "Stingers", 0.0f) + 1.0f);
        RePluginValue v;
        memset(&v, 0, sizeof v);
        v.v[0] = t;
        g_api->fire_event("On Stinger", s, &v, 1);
    }
    D.last_tension = t;
}

RE_PLUGIN_EXPORT int re_plugin_init(const RePluginApi* api) {
    g_api = api;
    if (api->version < 2 || api->size < sizeof(RePluginApi)) return 1;
    const char* me = api->plugin;
    bool ok = api->add_function(me, "Set Dread", "Horror|Dread", "The tension (0 calm .. 1 terror) reached in Blend s: the soundscape's layers, heartbeat and stingers follow it (the horror kit's Tension Director too).",
                                "i:float:Tension,i:float:Blend", false, n_set, NULL);
    ok &= api->add_function(me, "Get Dread Layers", "Horror|Dread", "The four layers' volumes now (Calm, Uneasy, Tense, Terror: 0-1).", "o:float:Calm,o:float:Uneasy,o:float:Tense,o:float:Terror", true, n_layers, NULL);
    ok &= api->add_event(me, "On Heartbeat", "Horror|Dread", "A heartbeat of the soundscape (its beats a minute).", "o:float:BPM");
    ok &= api->add_event(me, "On Stinger", "Horror|Dread", "The stinger played: the tension crossed Stinger At going up.", "o:float:Tension");
    ok &= api->add_component(me, DS, "Horror|Dread", "The level's dread: four ambient layers by name (Calm, Uneasy, Tense, Terror) crossfaded by the tension, a Heartbeat above Heartbeat From, a Stinger crossing Stinger At.",
                             "string:Calm,string:Uneasy,string:Tense,string:Terror,string:Heartbeat,string:Stinger,float:Volume=0.8,float:Heartbeat From=0.5,float:Stinger At=0.8,int:Heartbeats=0,int:Stingers=0");
    ok &= api->add_tick(me, on_tick, NULL);
    return ok ? 0 : 2;
}
RE_PLUGIN_EXPORT void re_plugin_shutdown(void) {}
