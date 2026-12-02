// FarmDust (N22, notas-dev/particulas.md "Poeira de trabalho"; API v2 + N2): the dust and the clods the work throws up.
//  - a component, Work Dust, on a vehicle or a tool: moving over the Ground Field, the soil's moisture under it picks
//    what it throws: dry (under Dry Below) a soft cloud of dust, shadowed by the sun's and the clouds' shadows and
//    bright against the sun (forward scattering), growing and drifting behind it; wet (over Mud Above) clods and mud
//    thrown up and falling back; between, less of each. The rate follows the speed (all of it at Full Speed km/h);
//  - Cloud: a big dry cloud also thickens the volumetric fog behind it (a Local Fog Volume: the sun's shafts through
//    it, its shadow on the ground);
//  - the carriers (actors with no mesh) are the plugin's: made when the work starts, stopped when it stops.
//  - node Get Work Dust.
#include <math.h>
#include <stdint.h>
#include <string.h>

#include "plugin_api.h"

static const RePluginApi* g_api;
#define DC "Work Dust"
#define MAXA 16

static float get_f(uint32_t id, const char* field, float fallback) {
    RePluginValue v;
    memset(&v, 0, sizeof v);
    return g_api->component_get(id, DC, field, &v) ? v.v[0] : fallback;
}
static void set_f(uint32_t id, const char* field, float x) {
    RePluginValue v;
    memset(&v, 0, sizeof v);
    v.v[0] = x;
    g_api->component_set(id, DC, field, &v);
}
static float clamp01(float x) { return x < 0.0f ? 0.0f : x > 1.0f ? 1.0f : x; }

static struct { uint32_t id, car[3]; float last[3], kmh, cloud; bool have; } g_a[MAXA];
static uint32_t g_n;

static void n_get(const RePluginValue* in, RePluginValue* out, void* user) {
    (void)user;
    uint32_t a = re_value_actor(&in[0]);
    out[0].v[0] = get_f(a, "Dust", 0.0f), out[1].v[0] = get_f(a, "Clods", 0.0f), out[2].v[0] = get_f(a, "Moisture", 0.0f);
    float kmh = 0.0f;
    for (uint32_t i = 0; i < g_n; i++)
        if (g_a[i].id == a) kmh = g_a[i].kmh;
    out[3].v[0] = kmh;
}

static void stop_all(int s) {
    static const float zero[3] = { 0, 0, -100000.0f };
    for (int k = 0; k < 3; k++)
        if (g_a[s].car[k] && g_api->actor_valid(g_a[s].car[k])) g_api->work_dust(g_a[s].car[k], k, zero, 0.0f, 0.0f, NULL);
}

static void on_tick(float dt, bool playing, void* user) {
    (void)user;
    if (!playing) {
        g_n = 0; // (the Play's carriers went with its world)
        return;
    }
    uint32_t as[MAXA], n = g_api->component_actors(DC, as, MAXA);
    for (uint32_t i = 0; i < n; i++) {
        uint32_t a = as[i];
        int s = -1;
        for (uint32_t k = 0; k < g_n; k++)
            if (g_a[k].id == a) s = (int)k;
        if (s < 0 && g_n < MAXA) s = (int)g_n++, memset(&g_a[s], 0, sizeof g_a[0]), g_a[s].id = a;
        if (s < 0) continue;
        float at[3], yaw = 0.0f, g[8];
        if (!g_api->actor_location(a, at)) continue;
        g_api->actor_yaw(a, &yaw);
        if (!g_a[s].have) {
            memcpy(g_a[s].last, at, 12), g_a[s].have = true;
            continue;
        }
        float dx = at[0] - g_a[s].last[0], dy = at[1] - g_a[s].last[1];
        memcpy(g_a[s].last, at, 12);
        float kmh = dt > 1e-4f ? sqrtf(dx * dx + dy * dy) / dt * 0.036f : 0.0f;
        g_a[s].kmh += (kmh - g_a[s].kmh) * fminf(dt * 4.0f, 1.0f); // (smoothed: a frame's jitter doesn't flicker it)
        float yr = yaw * 0.017453293f, fx = cosf(yr), fy = sinf(yr), back = get_f(a, "Back", 350.0f);
        float px = at[0] - fx * back, py = at[1] - fy * back;
        bool soil = g_api->ground_sample(px, py, g);
        float m = soil ? g[2] : 0.0f;
        float amount = get_f(a, "Amount", 1.0f), speed = clamp01(g_a[s].kmh / fmaxf(get_f(a, "Full Speed", 20.0f), 1.0f));
        float dry_below = fmaxf(get_f(a, "Dry Below", 0.4f), 0.01f), mud_above = get_f(a, "Mud Above", 0.6f);
        float dust = soil ? amount * speed * clamp01((dry_below - m) / dry_below * 1.5f) : 0.0f;
        float clods = soil ? amount * speed * clamp01((m - mud_above) / fmaxf(1.0f - mud_above, 0.05f) * 2.0f) : 0.0f;
        if (g_a[s].kmh < 1.0f) dust = clods = 0.0f;
        float ground = at[2] - 80.0f; // (the wheels' contact: about the body's height under its middle)
        float pos[3] = { px, py, ground + 40.0f };
        float rates[2] = { dust, clods };
        for (int k = 0; k < 2; k++) {
            if (!g_a[s].car[k] && rates[k] <= 0.001f) continue; // (made only when the work starts)
            uint32_t c = g_api->work_dust(g_a[s].car[k], k, pos, yaw, rates[k], NULL);
            if (c) g_a[s].car[k] = c;
        }
        // the big cloud: dry and fast, a Local Fog Volume trailing a few meters further back
        float cl = get_f(a, "Cloud", 1.0f) > 0.5f ? dust * 0.06f : 0.0f;
        g_a[s].cloud += (cl - g_a[s].cloud) * fminf(dt * 0.7f, 1.0f); // (it thickens and settles slowly)
        if (g_a[s].car[2] || g_a[s].cloud > 0.002f) {
            float cp[3] = { at[0] - fx * (back + 450.0f), at[1] - fy * (back + 450.0f), ground + 150.0f };
            uint32_t c = g_api->work_dust(g_a[s].car[2], RE_DUST_CLOUD, cp, yaw, g_a[s].cloud > 0.002f ? g_a[s].cloud : 0.0f, NULL);
            if (c) g_a[s].car[2] = c;
        }
        set_f(a, "Dust", dust), set_f(a, "Clods", clods), set_f(a, "Moisture", m);
    }
    for (uint32_t k = 0; k < g_n; k++) { // (an actor whose Work Dust went: its carriers stop)
        bool seen = false;
        for (uint32_t i = 0; i < n; i++) seen |= as[i] == g_a[k].id;
        if (!seen) stop_all((int)k), g_a[k] = g_a[--g_n], k--;
    }
}

RE_PLUGIN_EXPORT int re_plugin_init(const RePluginApi* api) {
    g_api = api;
    if (api->version < 2 || api->size < sizeof(RePluginApi)) return 1;
    const char* me = api->plugin;
    bool ok = api->add_function(me, "Get Work Dust", "Farm|Work Dust", "Vehicle's dust and clods now (0-1 of its Amount), the soil's moisture behind it and its speed (km/h).",
                                "i:actor:Vehicle,o:float:Dust,o:float:Clods,o:float:Moisture,o:float:Speed", true, n_get, NULL);
    ok &= api->add_component(me, DC, "Farm|Work Dust",
                             "Dust and clods behind a vehicle or a tool at work: dry soil (under Dry Below) a cloud of dust, wet (over Mud Above) clods and mud; more the faster (all of it at Full Speed km/h).",
                             "float:Amount=1,float:Dry Below=0.4,float:Mud Above=0.6,float:Full Speed=20,float:Back=350,bool:Cloud=1,float:Dust=0,float:Clods=0,float:Moisture=0");
    ok &= api->add_tick(me, on_tick, NULL);
    return ok ? 0 : 2;
}
RE_PLUGIN_EXPORT void re_plugin_shutdown(void) {}
