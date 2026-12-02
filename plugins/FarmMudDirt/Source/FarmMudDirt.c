// FarmMudDirt (S29, notas-dev/plugins-genero.md; API v2, N15's dirt by actor): mud and dust on the machines, and washing.
//  - a component, Mud & Dirt, on a vehicle (or any actor): driving on the soil it gets muddy by the soil's wetness (the
//    Ground Field's moisture), its wheels' slip and sinkage, faster the faster it goes (Mud Rate); on dry soil, dusty
//    (Dust Rate); the rain washes some off (Rain Wash, Farm: Seasons & Field Weather's or the regional weather);
//  - a component, Washer (a pressure washer, a wash bay), on an actor: a vehicle stopped within its Range is washed clean
//    over Wash Time seconds while it is Active (or its device is on); On Washed once clean;
//  - nodes: Get Dirt, Set Dirt, Wash Actor; a chunk in the progress saves (S29D): each one's dirt and mud by name.
#include <math.h>
#include <stdint.h>
#include <stdio.h>
#include <string.h>

#include "plugin_api.h"

static const RePluginApi* g_api;
#define COMP "Mud & Dirt"
#define WASH "Washer"
#define MAXA 64

typedef struct Da { uint32_t id; char name[64]; float dirt, mud; bool washing; } Da;
static Da g_a[MAXA];
static uint32_t g_na;
static struct { char name[64]; float dirt, mud; } g_pending[MAXA];
static uint32_t g_npending;

static float get_f(uint32_t id, const char* comp, const char* field, float fb) {
    RePluginValue v;
    memset(&v, 0, sizeof v);
    return g_api->component_get(id, comp, field, &v) ? v.v[0] : fb;
}
static float clamp01(float x) { return x < 0.0f ? 0.0f : x > 1.0f ? 1.0f : x; }
static Da* da(uint32_t id) {
    for (uint32_t i = 0; i < g_na; i++)
        if (g_a[i].id == id) return &g_a[i];
    if (g_na >= MAXA || !id) return NULL;
    Da* a = &g_a[g_na++];
    memset(a, 0, sizeof *a);
    a->id = id;
    snprintf(a->name, sizeof a->name, "%s", g_api->actor_name(id));
    for (uint32_t q = 0; q < g_npending; q++) // (a save loaded before it played)
        if (!strncmp(g_pending[q].name, a->name, 64)) {
            a->dirt = g_pending[q].dirt, a->mud = g_pending[q].mud;
            g_pending[q] = g_pending[--g_npending];
            break;
        }
    return a;
}

// --- the nodes ---
static void n_get(const RePluginValue* in, RePluginValue* out, void* user) {
    (void)user;
    Da* a = da(re_value_actor(&in[0]));
    out[0].v[0] = a ? a->dirt : 0.0f, out[1].v[0] = a ? a->mud : 0.0f;
}
static void n_set(const RePluginValue* in, RePluginValue* out, void* user) {
    (void)user, (void)out;
    Da* a = da(re_value_actor(&in[0]));
    if (a) a->dirt = clamp01(in[1].v[0]), a->mud = clamp01(in[2].v[0]), g_api->actor_dirt(a->id, a->dirt, a->mud);
}
static void n_wash(const RePluginValue* in, RePluginValue* out, void* user) {
    (void)user, (void)out;
    Da* a = da(re_value_actor(&in[0]));
    if (a) a->dirt = a->mud = 0.0f, g_api->actor_dirt(a->id, 0.0f, 0.0f);
}

static void on_tick(float dt, bool playing, void* user) {
    (void)user;
    if (!playing) {
        g_na = 0;
        return;
    }
    uint32_t ids[MAXA], n = g_api->component_actors(COMP, ids, MAXA);
    uint32_t wr[16], nw = g_api->component_actors(WASH, wr, 16);
    for (uint32_t i = 0; i < n && i < MAXA; i++) {
        Da* a = da(ids[i]);
        float p[3], st[8] = { 0 };
        if (!a || !g_api->actor_location(a->id, p)) continue;
        bool vehicle = g_api->vehicle_state(a->id, st);
        float speed = fabsf(st[0]) / 3.6f; // (m/s)
        // on the soil: mud by its wetness, the slip and the sinkage; dust when it is dry
        if (vehicle && st[5] > 0.0f && speed > 0.2f) {
            float s[8] = { 0 };
            float wet = g_api->ground_sample(p[0], p[1], s) ? clamp01(s[2]) : 0.3f;
            float churn = speed / 6.0f + st[7] * 2.0f + st[6] / 8.0f;
            a->mud = clamp01(a->mud + dt * 0.012f * get_f(a->id, COMP, "Mud Rate", 1.0f) * wet * wet * churn);
            a->dirt = clamp01(a->dirt + dt * 0.006f * get_f(a->id, COMP, "Dust Rate", 1.0f) * (1.0f - wet) * speed / 6.0f);
        }
        // the rain washes some off
        float wx[4] = { 0 };
        bool weather = g_api->weather_at(p[0], p[1], wx);
        float rain = weather ? wx[0] : 0.0f;
        if (!weather) { // (the farm's own weather: Farm: Seasons & Field Weather's Raining)
            uint32_t fw[1];
            if (g_api->component_actors("Field Weather", fw, 1) && get_f(fw[0], "Field Weather", "Raining", 0.0f) != 0.0f) rain = 4.0f;
        }
        if (rain > 0.5f) {
            float wash = dt * 0.002f * fminf(rain, 20.0f) * get_f(a->id, COMP, "Rain Wash", 1.0f);
            a->dirt = clamp01(a->dirt - wash * 2.0f), a->mud = clamp01(a->mud - wash * 0.5f);
        }
        // the washers: stopped within its range
        bool washed_now = false;
        for (uint32_t k = 0; k < nw && k < 16; k++) {
            RePluginValue av;
            memset(&av, 0, sizeof av);
            bool active = (g_api->component_get(wr[k], WASH, "Active", &av) && av.v[0] != 0.0f) || g_api->device_active(wr[k]);
            float c[3];
            if (!active || !g_api->actor_location(wr[k], c) || hypotf(p[0] - c[0], p[1] - c[1]) > get_f(wr[k], WASH, "Range", 500.0f) || speed > 0.3f) continue;
            float rate = dt / fmaxf(get_f(wr[k], WASH, "Wash Time", 8.0f), 0.1f);
            a->dirt = clamp01(a->dirt - rate), a->mud = clamp01(a->mud - rate);
            washed_now = true;
        }
        if (washed_now) a->washing = true;
        if (a->washing && a->dirt < 0.01f && a->mud < 0.01f) {
            a->washing = false;
            RePluginValue v;
            memset(&v, 0, sizeof v);
            re_value_set_actor(&v, a->id);
            g_api->fire_event("On Washed", a->id, &v, 1);
        }
        g_api->actor_dirt(a->id, a->dirt, a->mud);
    }
}

static uint32_t save_write(void* buf, uint32_t cap, void* user) {
    (void)user;
    uint32_t at = 4, k = 0;
    for (uint32_t i = 0; i < g_na && at + 72 <= cap; i++, k++) {
        memcpy((char*)buf + at, g_a[i].name, 64), memcpy((char*)buf + at + 64, &g_a[i].dirt, 4), memcpy((char*)buf + at + 68, &g_a[i].mud, 4);
        at += 72;
    }
    if (cap < 4 || !k) return 0;
    memcpy(buf, &k, 4);
    return at;
}
static void save_read(const void* buf, uint32_t n, void* user) {
    (void)user;
    if (n < 4) return;
    uint32_t k;
    memcpy(&k, buf, 4);
    g_npending = 0, g_na = 0;
    for (uint32_t i = 0; i < k && 4 + (i + 1) * 72 <= n && g_npending < MAXA; i++) {
        const char* r = (const char*)buf + 4 + i * 72;
        memcpy(g_pending[g_npending].name, r, 64), g_pending[g_npending].name[63] = 0;
        memcpy(&g_pending[g_npending].dirt, r + 64, 4), memcpy(&g_pending[g_npending].mud, r + 68, 4);
        g_npending++;
    }
}

RE_PLUGIN_EXPORT int re_plugin_init(const RePluginApi* api) {
    g_api = api;
    if (api->version < 2 || api->size < sizeof(RePluginApi)) return 1; // (an engine without the dirt by actor)
    const char* me = api->plugin;
    bool ok = api->add_function(me, "Get Dirt", "Farm|Mud & Dirt", "Actor's Dirt (dust) and Mud (0 clean .. 1 caked).", "i:actor:Actor,o:float:Dirt,o:float:Mud", true, n_get, NULL);
    ok &= api->add_function(me, "Set Dirt", "Farm|Mud & Dirt", "Actor's Dirt and Mud set (0 clean .. 1 caked).", "i:actor:Actor,i:float:Dirt,i:float:Mud", false, n_set, NULL);
    ok &= api->add_function(me, "Wash Actor", "Farm|Mud & Dirt", "Actor washed clean at once.", "i:actor:Actor", false, n_wash, NULL);
    ok &= api->add_event(me, "On Washed", "Farm|Mud & Dirt", "Actor was washed clean at a Washer.", "o:actor:Actor");
    ok &= api->add_component(me, COMP, "Farm|Mud & Dirt",
                             "It gets muddy driving on the soil (Mud Rate: by the soil's wetness, the slip, the sinkage, the speed) and dusty on dry soil (Dust Rate); the rain washes some off (Rain Wash).",
                             "float:Mud Rate=1,float:Dust Rate=1,float:Rain Wash=1");
    ok &= api->add_component(me, WASH, "Farm|Mud & Dirt", "A pressure washer: a vehicle stopped within Range (cm) is washed clean over Wash Time (s) while it is Active (or its device is on).",
                             "float:Range=500,float:Wash Time=8,bool:Active=1");
    ok &= api->add_tick(me, on_tick, NULL);
    ok &= api->add_save_chunk(me, "S29D", save_write, save_read, NULL);
    return ok ? 0 : 2;
}
RE_PLUGIN_EXPORT void re_plugin_shutdown(void) {}
