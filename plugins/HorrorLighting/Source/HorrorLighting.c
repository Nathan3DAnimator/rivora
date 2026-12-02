// HorrorLighting (T25, notas-dev/plugins-genero.md; API v2): the lights as a horror tool.
//  - a component, Light Zone (an actor at the zone's middle): its lights are the ones within Radius. Blackout: they
//    flicker and go out (On Blackout); Emergency: dim red (Emergency Color, Emergency Level of their own light, a slow
//    pulse); both off: back as they were (each light's intensity and color kept when the zone first touched it);
//  - a component, Motion Light (on a light): off until the player or a creature (tag Creature) moves within Radius,
//    then on for On Seconds after the last movement (On Motion Light when it comes on);
//  - nodes: Set Zone Blackout, Set Zone Emergency, Get Zone State.
#include <math.h>
#include <stdint.h>
#include <string.h>

#include "plugin_api.h"

static const RePluginApi* g_api;
#define LZ "Light Zone"
#define ML "Motion Light"
#define MAXK 256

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
static void ev(const char* name, uint32_t a) {
    RePluginValue v;
    memset(&v, 0, sizeof v);
    re_value_set_actor(&v, a);
    g_api->fire_event(name, a, &v, 1);
}

// each light's own state (its intensity; its color is white unless the zone saw otherwise), the zone flicker's clock
static struct { uint32_t id; float base; float t_out; } g_k[MAXK];
static uint32_t g_nk;
static int kept(uint32_t light) {
    for (uint32_t i = 0; i < g_nk; i++)
        if (g_k[i].id == light) return (int)i;
    float in;
    if (g_nk >= MAXK || !g_api->light_get(light, &in)) return -1;
    g_k[g_nk].id = light, g_k[g_nk].base = in, g_k[g_nk].t_out = 0.0f;
    return (int)g_nk++;
}
static struct { uint32_t id; float last[3]; float on_t; bool lit, have; } g_m[64];
static uint32_t g_nm;
static double g_time;

static void n_blackout(const RePluginValue* in, RePluginValue* out, void* user) {
    (void)user, (void)out;
    uint32_t z = re_value_actor(&in[0]);
    RePluginValue v;
    if (!z || !g_api->component_get(z, LZ, "Blackout", &v)) return;
    bool on = in[1].v[0] != 0.0f;
    if (on && v.v[0] == 0.0f) {
        float at[3];
        uint32_t ls[MAXK], n = g_api->actor_location(z, at) ? g_api->lights_in(at, get_f(z, LZ, "Radius", 800.0f), ls, MAXK) : 0;
        for (uint32_t i = 0; i < n && i < MAXK; i++) {
            int k = kept(ls[i]);
            if (k >= 0) g_k[k].t_out = 0.001f; // (its flicker begins)
        }
        ev("On Blackout", z);
    }
    set_f(z, LZ, "Blackout", on ? 1.0f : 0.0f);
}
static void n_emergency(const RePluginValue* in, RePluginValue* out, void* user) {
    (void)user, (void)out;
    uint32_t z = re_value_actor(&in[0]);
    RePluginValue v;
    if (z && g_api->component_get(z, LZ, "Emergency", &v)) set_f(z, LZ, "Emergency", in[1].v[0] != 0.0f ? 1.0f : 0.0f);
}
static void n_state(const RePluginValue* in, RePluginValue* out, void* user) {
    (void)user;
    uint32_t z = re_value_actor(&in[0]);
    float at[3];
    out[0].v[0] = get_f(z, LZ, "Blackout", 0.0f), out[1].v[0] = get_f(z, LZ, "Emergency", 0.0f);
    out[2].v[0] = z && g_api->actor_location(z, at) ? (float)g_api->lights_in(at, get_f(z, LZ, "Radius", 800.0f), NULL, 0) : 0.0f;
}

static void zones(float dt) {
    uint32_t zs[32], nz = g_api->component_actors(LZ, zs, 32);
    for (uint32_t z = 0; z < nz && z < 32; z++) {
        float at[3];
        if (!g_api->actor_location(zs[z], at)) continue;
        bool black = get_f(zs[z], LZ, "Blackout", 0.0f) != 0.0f, emer = get_f(zs[z], LZ, "Emergency", 0.0f) != 0.0f;
        static uint32_t zid[32];
        static bool zany[32];
        if (zid[z] != zs[z]) zid[z] = zs[z], zany[z] = false;
        if (!black && !emer && !zany[z]) continue; // (nothing to do: its lights are their own)
        bool restore = !black && !emer; // (once, back as they were)
        zany[z] = !restore;
        uint32_t ls[MAXK], n = g_api->lights_in(at, get_f(zs[z], LZ, "Radius", 800.0f), ls, MAXK);
        RePluginValue cv;
        memset(&cv, 0, sizeof cv);
        float red[3] = { 1.0f, 0.06f, 0.04f };
        if (g_api->component_get(zs[z], LZ, "Emergency Color", &cv) && cv.v[0] + cv.v[1] + cv.v[2] > 0.0f) memcpy(red, cv.v, 12);
        float level = get_f(zs[z], LZ, "Emergency Level", 0.15f);
        for (uint32_t i = 0; i < n && i < MAXK; i++) {
            RePluginValue mv;
            if (g_api->component_get(ls[i], ML, "Radius", &mv)) continue; // (a motion light runs itself)
            int k = kept(ls[i]);
            if (k < 0) continue;
            float want;
            if (black) { // three flickers in half a second, then dark
                g_k[k].t_out += dt;
                float t = g_k[k].t_out;
                want = t > 0.5f ? 0.0f : fmodf(t, 0.16f) < 0.08f ? g_k[k].base * 0.15f : g_k[k].base;
            } else if (emer) { // dim red, pulsing slowly
                g_k[k].t_out = 0.0f;
                want = g_k[k].base * level * (0.75f + 0.25f * sinf((float)g_time * 3.0f));
            } else
                g_k[k].t_out = 0.0f, want = g_k[k].base;
            const float white[3] = { 1.0f, 1.0f, 1.0f };
            g_api->light_color(ls[i], emer && !black ? red : white);
            g_api->light_set(ls[i], want);
        }
    }
}
static void motion_lights(float dt) {
    uint32_t ms[64], n = g_api->component_actors(ML, ms, 64);
    uint32_t who[65], nw = g_api->actors_with_tag("Creature", who, 64);
    uint32_t p = g_api->player_pawn();
    if (p && nw < 65) who[nw++] = p;
    static float last[65][3];
    static uint32_t last_id[65];
    static bool moved[65];
    for (uint32_t j = 0; j < nw; j++) { // who moved this frame (over 5 cm/s)
        float at[3];
        moved[j] = false;
        if (!g_api->actor_location(who[j], at)) continue;
        if (last_id[j] == who[j] && dt > 0.0f) {
            float d = sqrtf((at[0] - last[j][0]) * (at[0] - last[j][0]) + (at[1] - last[j][1]) * (at[1] - last[j][1]) + (at[2] - last[j][2]) * (at[2] - last[j][2]));
            moved[j] = d / dt > 5.0f && d < 500.0f;
        }
        memcpy(last[j], at, 12), last_id[j] = who[j];
    }
    for (uint32_t i = 0; i < n && i < 64; i++) {
        uint32_t l = ms[i];
        int s = -1;
        for (uint32_t q = 0; q < g_nm; q++)
            if (g_m[q].id == l) s = (int)q;
        if (s < 0 && g_nm < 64) s = (int)g_nm++, memset(&g_m[s], 0, sizeof g_m[0]), g_m[s].id = l;
        if (s < 0) continue;
        int k = kept(l);
        float at[3], r = get_f(l, ML, "Radius", 400.0f);
        if (k < 0 || !g_api->actor_location(l, at)) continue;
        bool near_move = false;
        for (uint32_t j = 0; j < nw && !near_move; j++) {
            float q[3];
            if (!moved[j] || !g_api->actor_location(who[j], q)) continue;
            near_move = (q[0] - at[0]) * (q[0] - at[0]) + (q[1] - at[1]) * (q[1] - at[1]) < r * r;
        }
        if (near_move) g_m[s].on_t = get_f(l, ML, "On Seconds", 5.0f);
        else g_m[s].on_t -= dt;
        bool lit = g_m[s].on_t > 0.0f;
        if (lit != g_m[s].lit || !g_m[s].have) {
            g_api->light_set(l, lit ? g_k[k].base : 0.0f);
            set_f(l, ML, "Lit", lit ? 1.0f : 0.0f);
            if (lit && g_m[s].have) set_f(l, ML, "Times", get_f(l, ML, "Times", 0.0f) + 1.0f), ev("On Motion Light", l);
            g_m[s].lit = lit, g_m[s].have = true;
        }
    }
}

static void on_tick(float dt, bool playing, void* user) {
    (void)user;
    if (!playing) {
        g_nk = g_nm = 0, g_time = 0.0; // (the zones' flags: found again by their ids)
        return;
    }
    g_time += dt;
    zones(dt);
    motion_lights(dt);
}

RE_PLUGIN_EXPORT int re_plugin_init(const RePluginApi* api) {
    g_api = api;
    if (api->version < 2 || api->size < sizeof(RePluginApi)) return 1;
    const char* me = api->plugin;
    bool ok = api->add_function(me, "Set Zone Blackout", "Horror|Lighting", "Zone's lights flicker and go out (Blackout), or come back.", "i:actor:Zone,i:bool:Blackout", false, n_blackout, NULL);
    ok &= api->add_function(me, "Set Zone Emergency", "Horror|Lighting", "Zone's lights turn to the dim red emergency light (pulsing), or back to their own.", "i:actor:Zone,i:bool:Emergency", false, n_emergency, NULL);
    ok &= api->add_function(me, "Get Zone State", "Horror|Lighting", "Whether Zone is blacked out, on the emergency light, and its lights.", "i:actor:Zone,o:bool:Blackout,o:bool:Emergency,o:int:Lights", true, n_state, NULL);
    ok &= api->add_event(me, "On Blackout", "Horror|Lighting", "A zone's lights went out.", "o:actor:Zone");
    ok &= api->add_event(me, "On Motion Light", "Horror|Lighting", "A motion light came on: something moved under it.", "o:actor:Light");
    ok &= api->add_component(me, LZ, "Horror|Lighting", "A lighting zone: the lights within Radius go out together (Blackout) or to the dim red Emergency light (Emergency Color, Emergency Level of their own).",
                             "float:Radius=800,bool:Blackout=0,bool:Emergency=0,color:Emergency Color,float:Emergency Level=0.15");
    ok &= api->add_component(me, ML, "Horror|Lighting", "A light that comes on when the player or a creature moves within Radius, for On Seconds after the last movement.",
                             "float:Radius=400,float:On Seconds=5,bool:Lit=0,int:Times=0");
    ok &= api->add_tick(me, on_tick, NULL);
    return ok ? 0 : 2;
}
RE_PLUGIN_EXPORT void re_plugin_shutdown(void) {}
