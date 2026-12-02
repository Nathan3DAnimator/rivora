// FarmVehicleLights (S20, notas-dev/plugins-genero.md; API v2): a vehicle's lights, switched as a driver does.
//  - a component, Vehicle Lights (on the vehicle): Headlights, Work Lights, Beacon, Turn (-1 left, 0 off, 1 right),
//    Hazard; Blink Hz for the turn signals, Beacon RPM for the beacon's turn;
//  - a component, Vehicle Light (on each light actor: a spot, a point): its Vehicle, its Role (0 headlight, 1 work light,
//    2 beacon, 3 turn left, 4 turn right, 5 brake, 6 tail), its Offset (cm in the vehicle: forward, right, up) and Pitch:
//    it rides there, turned with the vehicle, lit by its switch (its own intensity kept): the turn signals blink, the
//    beacon flashes as it spins, the brake lights when the vehicle slows hard, the tail lights with the headlights;
//  - nodes: Set Vehicle Lights, Set Turn Signal, Get Vehicle Lights; event On Lights Changed.
#include <math.h>
#include <stdint.h>
#include <string.h>

#include "plugin_api.h"

static const RePluginApi* g_api;
#define VL "Vehicle Lights"
#define LT "Vehicle Light"
#define MAXL 64
enum { R_HEAD = 0, R_WORK, R_BEACON, R_TURN_L, R_TURN_R, R_BRAKE, R_TAIL };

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
static uint32_t get_a(uint32_t id, const char* comp, const char* field) {
    RePluginValue v;
    memset(&v, 0, sizeof v);
    return g_api->component_get(id, comp, field, &v) ? re_value_actor(&v) : 0;
}
static bool has(uint32_t id, const char* comp) {
    RePluginValue v;
    return id && g_api->component_get(id, comp, "Headlights", &v);
}

static struct { uint32_t id; float base, yaw0; bool have; } g_l[MAXL];
static uint32_t g_nl;
static struct { uint32_t id; float speed, brake_t; bool have; } g_v[16];
static uint32_t g_nv;
static double g_t;

static void changed(uint32_t v) {
    RePluginValue e;
    memset(&e, 0, sizeof e);
    re_value_set_actor(&e, v);
    g_api->fire_event("On Lights Changed", v, &e, 1);
}
static void n_set(const RePluginValue* in, RePluginValue* out, void* user) {
    (void)user, (void)out;
    uint32_t v = re_value_actor(&in[0]);
    if (!has(v, VL)) return;
    set_f(v, VL, "Headlights", in[1].v[0] != 0.0f ? 1.0f : 0.0f);
    set_f(v, VL, "Work Lights", in[2].v[0] != 0.0f ? 1.0f : 0.0f);
    set_f(v, VL, "Beacon", in[3].v[0] != 0.0f ? 1.0f : 0.0f);
    changed(v);
}
static void n_turn(const RePluginValue* in, RePluginValue* out, void* user) {
    (void)user, (void)out;
    uint32_t v = re_value_actor(&in[0]);
    if (!has(v, VL)) return;
    float t = in[1].v[0];
    set_f(v, VL, "Turn", t < -0.5f ? -1.0f : t > 0.5f ? 1.0f : 0.0f);
    set_f(v, VL, "Hazard", in[2].v[0] != 0.0f ? 1.0f : 0.0f);
    changed(v);
}
static void n_get(const RePluginValue* in, RePluginValue* out, void* user) {
    (void)user;
    uint32_t v = re_value_actor(&in[0]);
    out[0].v[0] = get_f(v, VL, "Headlights", 0.0f), out[1].v[0] = get_f(v, VL, "Work Lights", 0.0f), out[2].v[0] = get_f(v, VL, "Beacon", 0.0f);
    out[3].v[0] = get_f(v, VL, "Turn", 0.0f);
}

// a vehicle's braking: its speed falling over 8 km/h a second (held 0.3 s)
static bool braking(uint32_t v, float dt) {
    int s = -1;
    for (uint32_t i = 0; i < g_nv; i++)
        if (g_v[i].id == v) s = (int)i;
    if (s < 0 && g_nv < 16) s = (int)g_nv++, memset(&g_v[s], 0, sizeof g_v[0]), g_v[s].id = v;
    float st[8];
    if (s < 0 || !g_api->vehicle_state(v, st) || dt <= 0.0f) return false;
    float sp = fabsf(st[0]);
    if (g_v[s].have && (g_v[s].speed - sp) / dt > 8.0f) g_v[s].brake_t = 0.3f;
    else g_v[s].brake_t -= dt;
    g_v[s].speed = sp, g_v[s].have = true;
    return g_v[s].brake_t > 0.0f;
}

static void on_tick(float dt, bool playing, void* user) {
    (void)user;
    if (!playing) {
        g_nl = g_nv = 0, g_t = 0.0;
        return;
    }
    g_t += dt;
    uint32_t ids[MAXL], n = g_api->component_actors(LT, ids, MAXL);
    for (uint32_t i = 0; i < n && i < MAXL; i++) {
        uint32_t l = ids[i], v = get_a(l, LT, "Vehicle");
        float vp[3], vr[3];
        if (!v || !g_api->actor_location(v, vp) || !g_api->actor_rotation(v, vr)) continue;
        int s = -1;
        for (uint32_t k = 0; k < g_nl; k++)
            if (g_l[k].id == l) s = (int)k;
        if (s < 0 && g_nl < MAXL) {
            s = (int)g_nl++;
            g_l[s].id = l, g_l[s].have = g_api->light_get(l, &g_l[s].base);
        }
        if (s < 0) continue;
        // its place: the offset turned by the vehicle's yaw and pitch
        RePluginValue ov;
        memset(&ov, 0, sizeof ov);
        g_api->component_get(l, LT, "Offset", &ov);
        float y = vr[1] * 0.01745329f, p = vr[0] * 0.01745329f;
        float fw[3] = { cosf(p) * cosf(y), cosf(p) * sinf(y), sinf(p) }, rt[3] = { sinf(y), -cosf(y), 0.0f };
        float up[3] = { fw[1] * rt[2] - fw[2] * rt[1], fw[2] * rt[0] - fw[0] * rt[2], fw[0] * rt[1] - fw[1] * rt[0] };
        if (up[2] < 0.0f) up[0] = -up[0], up[1] = -up[1], up[2] = -up[2];
        float at[3];
        for (int k = 0; k < 3; k++) at[k] = vp[k] + fw[k] * ov.v[0] + rt[k] * ov.v[1] + up[k] * ov.v[2];
        g_api->actor_set_location(l, at);
        int role = (int)get_f(l, LT, "Role", 0.0f);
        float rot[3] = { vr[0] + get_f(l, LT, "Pitch", 0.0f), vr[1] + (role == R_BRAKE || role == R_TAIL ? 180.0f : 0.0f), 0.0f };
        // lit by its switch
        bool head = get_f(v, VL, "Headlights", 0.0f) != 0.0f, hazard = get_f(v, VL, "Hazard", 0.0f) != 0.0f;
        int turn = (int)get_f(v, VL, "Turn", 0.0f);
        bool blink = fmod(g_t * get_f(v, VL, "Blink Hz", 1.5f), 1.0) < 0.5;
        float k = 0.0f;
        switch (role) {
        case R_HEAD: k = head ? 1.0f : 0.0f; break;
        case R_TAIL: k = head ? 0.4f : 0.0f; break;
        case R_WORK: k = get_f(v, VL, "Work Lights", 0.0f) != 0.0f ? 1.0f : 0.0f; break;
        case R_BEACON:
            if (get_f(v, VL, "Beacon", 0.0f) != 0.0f) { // spinning: its beam sweeps round, a flash each turn
                float a = (float)fmod(g_t * get_f(v, VL, "Beacon RPM", 120.0f) / 60.0 * 360.0, 360.0);
                rot[1] = a, k = 0.6f + 0.4f * cosf(a * 0.01745329f * 2.0f);
            }
            break;
        case R_TURN_L: k = (hazard || turn < 0) && blink ? 1.0f : 0.0f; break;
        case R_TURN_R: k = (hazard || turn > 0) && blink ? 1.0f : 0.0f; break;
        case R_BRAKE: k = braking(v, dt) ? 1.0f : 0.0f; break;
        default: break;
        }
        g_api->actor_set_rotation(l, rot);
        if (g_l[s].have) g_api->light_set(l, g_l[s].base * k);
        set_f(l, LT, "Lit", k > 0.0f ? 1.0f : 0.0f);
    }
}

RE_PLUGIN_EXPORT int re_plugin_init(const RePluginApi* api) {
    g_api = api;
    if (api->version < 2 || api->size < sizeof(RePluginApi)) return 1;
    const char* me = api->plugin;
    bool ok = api->add_function(me, "Set Vehicle Lights", "Farm|Vehicle Lights", "Vehicle's headlights (and tail lights), work lights and beacon on or off.",
                                "i:actor:Vehicle,i:bool:Headlights,i:bool:Work Lights,i:bool:Beacon", false, n_set, NULL);
    ok &= api->add_function(me, "Set Turn Signal", "Farm|Vehicle Lights", "Vehicle's turn signal: Direction -1 left, 0 off, 1 right; Hazard: both blink.", "i:actor:Vehicle,i:int:Direction,i:bool:Hazard", false, n_turn, NULL);
    ok &= api->add_function(me, "Get Vehicle Lights", "Farm|Vehicle Lights", "Vehicle's switches: headlights, work lights, beacon, the turn signal.",
                            "i:actor:Vehicle,o:bool:Headlights,o:bool:Work Lights,o:bool:Beacon,o:int:Turn", true, n_get, NULL);
    ok &= api->add_event(me, "On Lights Changed", "Farm|Vehicle Lights", "A vehicle's light switches changed.", "o:actor:Vehicle");
    ok &= api->add_component(me, VL, "Farm|Vehicle Lights", "A vehicle's light switches: Headlights, Work Lights, Beacon, Turn (-1, 0, 1), Hazard; the signals blink at Blink Hz, the beacon turns at Beacon RPM.",
                             "bool:Headlights=0,bool:Work Lights=0,bool:Beacon=0,int:Turn=0,bool:Hazard=0,float:Blink Hz=1.5,float:Beacon RPM=120");
    ok &= api->add_component(me, LT, "Farm|Vehicle Lights", "A light on a vehicle: its Role (0 headlight, 1 work, 2 beacon, 3 turn left, 4 turn right, 5 brake, 6 tail), its Offset (cm: forward, right, up) and Pitch; lit by the vehicle's switches.",
                             "actor:Vehicle,int:Role=0,vector:Offset,float:Pitch=0,bool:Lit=0");
    ok &= api->add_tick(me, on_tick, NULL);
    return ok ? 0 : 2;
}
RE_PLUGIN_EXPORT void re_plugin_shutdown(void) {}
