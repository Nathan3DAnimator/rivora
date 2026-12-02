// FarmGPS (S26, notas-dev/plugins-genero.md; API v2): guidance lines across the field, a tractor that steers itself.
//  - a component, GPS Steering (on a tractor): Set A Point and Set B Point (where the tractor stands) draw the AB line;
//    the field is its parallels Line Spacing apart (the implement's working width). Get GPS State gives the nearest
//    line, the cross-track error (cm, + to the right) and the heading error; Auto Steer holds the tractor on that line
//    (a pure pursuit Look Ahead cm ahead, either way along it: the vehicle's steering overridden), at Cruise Throttle;
//    Shift Line moves to the next parallel (a headland turn's end);
//  - nodes: Set A Point, Set B Point, Set Auto Steer, Shift Line, Get GPS State; events On Auto Steer, On Line Changed.
#include <math.h>
#include <stdint.h>
#include <string.h>

#include "plugin_api.h"

static const RePluginApi* g_api;
#define GP "GPS Steering"

static float get_f(uint32_t id, const char* field, float fallback) {
    RePluginValue v;
    memset(&v, 0, sizeof v);
    return g_api->component_get(id, GP, field, &v) ? v.v[0] : fallback;
}
static void set_f(uint32_t id, const char* field, float x) {
    RePluginValue v;
    memset(&v, 0, sizeof v);
    v.v[0] = x;
    g_api->component_set(id, GP, field, &v);
}
static bool get_v(uint32_t id, const char* field, float out[3]) {
    RePluginValue v;
    memset(&v, 0, sizeof v);
    if (!g_api->component_get(id, GP, field, &v)) return false;
    memcpy(out, v.v, 12);
    return true;
}
static void set_v(uint32_t id, const char* field, const float p[3]) {
    RePluginValue v;
    memset(&v, 0, sizeof v);
    memcpy(v.v, p, 12);
    g_api->component_set(id, GP, field, &v);
}
static bool has(uint32_t id) {
    RePluginValue v;
    return id && g_api->component_get(id, GP, "Line Spacing", &v);
}
static void ev(const char* name, uint32_t a, float x) {
    RePluginValue v[2];
    memset(v, 0, sizeof v);
    re_value_set_actor(&v[0], a), v[1].v[0] = x;
    g_api->fire_event(name, a, v, 2);
}

// the line's frame: A, its direction u (unit, xy) and its normal n (to the right of u); false: no AB yet
static bool frame(uint32_t t, float a[3], float u[2], float n[2]) {
    float b[3];
    if (get_f(t, "Has AB", 0.0f) == 0.0f || !get_v(t, "A", a) || !get_v(t, "B", b)) return false;
    float dx = b[0] - a[0], dy = b[1] - a[1], l = sqrtf(dx * dx + dy * dy);
    if (l < 100.0f) return false;
    u[0] = dx / l, u[1] = dy / l, n[0] = u[1], n[1] = -u[0];
    return true;
}
// where the tractor is: its line index, the error from it (cm, + right of u), the heading error (deg, to the way it goes)
static bool where(uint32_t t, int* line, float* err, float* head, float* dir_sign) {
    float a[3], u[2], n[2], p[3], st[8];
    if (!frame(t, a, u, n) || !g_api->actor_location(t, p) || !g_api->vehicle_state(t, st)) return false;
    float sp = fmaxf(get_f(t, "Line Spacing", 600.0f), 50.0f), o = (p[0] - a[0]) * n[0] + (p[1] - a[1]) * n[1];
    int k = (int)floorf(o / sp + 0.5f); // (the nearest; auto steer follows its locked Target instead)
    if (get_f(t, "Auto Steer", 0.0f) != 0.0f) k = (int)get_f(t, "Target", (float)k);
    *line = k, *err = o - (float)k * sp;
    float hy = st[4] * 0.01745329f, hx[2] = { cosf(hy), sinf(hy) };
    float s = hx[0] * u[0] + hx[1] * u[1] >= 0.0f ? 1.0f : -1.0f; // (along u or back)
    float want = atan2f(u[1] * s, u[0] * s), d = st[4] * 0.01745329f - want;
    while (d > 3.14159265f) d -= 6.2831853f;
    while (d < -3.14159265f) d += 6.2831853f;
    *head = d * 57.29578f, *dir_sign = s;
    return true;
}

static void n_a(const RePluginValue* in, RePluginValue* out, void* user) {
    (void)user, (void)out;
    uint32_t t = re_value_actor(&in[0]);
    float p[3];
    if (has(t) && g_api->actor_location(t, p)) set_v(t, "A", p), set_f(t, "Has AB", 0.0f);
}
static void n_b(const RePluginValue* in, RePluginValue* out, void* user) {
    (void)user;
    uint32_t t = re_value_actor(&in[0]);
    float p[3], a[3];
    if (!has(t) || !g_api->actor_location(t, p) || !get_v(t, "A", a)) return;
    bool ok = (p[0] - a[0]) * (p[0] - a[0]) + (p[1] - a[1]) * (p[1] - a[1]) > 100.0f * 100.0f;
    if (ok) set_v(t, "B", p), set_f(t, "Has AB", 1.0f), set_f(t, "Target", 0.0f);
    out[0].v[0] = ok ? 1.0f : 0.0f;
}
static void n_auto(const RePluginValue* in, RePluginValue* out, void* user) {
    (void)user, (void)out;
    uint32_t t = re_value_actor(&in[0]);
    if (!has(t)) return;
    bool on = in[1].v[0] != 0.0f && get_f(t, "Has AB", 0.0f) != 0.0f;
    set_f(t, "Auto Steer", 0.0f);
    int line;
    float err, head, sg;
    if (on && where(t, &line, &err, &head, &sg)) set_f(t, "Target", (float)line); // (the line it locks on: the nearest now)
    set_f(t, "Auto Steer", on ? 1.0f : 0.0f);
    if (!on) g_api->vehicle_steer(t, 0.0f, 0.0f, false);
    ev("On Auto Steer", t, on ? 1.0f : 0.0f);
}
static void n_shift(const RePluginValue* in, RePluginValue* out, void* user) {
    (void)user, (void)out;
    uint32_t t = re_value_actor(&in[0]);
    if (!has(t)) return;
    set_f(t, "Target", get_f(t, "Target", 0.0f) + (in[1].v[0] < 0.0f ? -1.0f : 1.0f));
}
static void n_state(const RePluginValue* in, RePluginValue* out, void* user) {
    (void)user;
    uint32_t t = re_value_actor(&in[0]);
    int line = 0;
    float err = 0.0f, head = 0.0f, s = 1.0f;
    bool ok = has(t) && where(t, &line, &err, &head, &s);
    out[0].v[0] = ok ? (float)line : 0.0f, out[1].v[0] = err, out[2].v[0] = head, out[3].v[0] = get_f(t, "Auto Steer", 0.0f);
}

static void on_tick(float dt, bool playing, void* user) {
    (void)user;
    if (!playing) return;
    uint32_t ids[16], n = g_api->component_actors(GP, ids, 16);
    for (uint32_t i = 0; i < n && i < 16; i++) {
        uint32_t t = ids[i];
        int line;
        float err, head, s;
        if (!where(t, &line, &err, &head, &s)) continue;
        if ((float)line != get_f(t, "Line", -1e9f)) set_f(t, "Line", (float)line), ev("On Line Changed", t, (float)line);
        if (get_f(t, "Auto Steer", 0.0f) == 0.0f) {
            set_f(t, "Integral", 0.0f);
            continue;
        }
        // pure pursuit: the point Look Ahead along the line from the tractor's foot on it; the steering to it
        float look = fmaxf(get_f(t, "Look Ahead", 700.0f), 50.0f);
        // (an integral of the error a little: what a slope or the implement's pull leaves, taken out)
        float integ = get_f(t, "Integral", 0.0f);
        if (fabsf(err) < 100.0f) integ = fminf(fmaxf(integ + err * dt, -3000.0f), 3000.0f); // (only near the line: no windup while it swings over)
        set_f(t, "Integral", integ);
        float aim = s * (atan2f(err, look) * 57.29578f + 0.002f * integ); // (deg, + to the left: back onto the line; going back along it, the sides swap)
        float turn = aim - head, max_deg = fmaxf(get_f(t, "Max Steer", 35.0f), 1.0f);
        float steer = fminf(fmaxf(turn / max_deg, -1.0f), 1.0f); // (the vehicle's steer: + toward a bigger yaw, as the measured run showed)
        g_api->vehicle_steer(t, steer, get_f(t, "Cruise Throttle", 0.4f), true);
    }
}

RE_PLUGIN_EXPORT int re_plugin_init(const RePluginApi* api) {
    g_api = api;
    if (api->version < 2 || api->size < sizeof(RePluginApi)) return 1;
    const char* me = api->plugin;
    bool ok = api->add_function(me, "Set A Point", "Farm|GPS", "Tractor's A point: where it stands now (the line's start).", "i:actor:Tractor", false, n_a, NULL);
    ok &= api->add_function(me, "Set B Point", "Farm|GPS", "Tractor's B point: where it stands now; with A, the AB line and its parallels. Set: false when too near A.", "i:actor:Tractor,o:bool:Set", false, n_b, NULL);
    ok &= api->add_function(me, "Set Auto Steer", "Farm|GPS", "Tractor steers itself along its nearest guidance line (On), or the driver takes over.", "i:actor:Tractor,i:bool:On", false, n_auto, NULL);
    ok &= api->add_function(me, "Shift Line", "Farm|GPS", "The guidance one line over (Direction 1 right, -1 left): the next pass after a headland turn.", "i:actor:Tractor,i:int:Direction", false, n_shift, NULL);
    ok &= api->add_function(me, "Get GPS State", "Farm|GPS", "Tractor's guidance line, its cross-track error (cm, + right), its heading error (deg) and whether auto steer is on.",
                            "i:actor:Tractor,o:int:Line,o:float:Error,o:float:Heading Error,o:bool:Auto Steer", true, n_state, NULL);
    ok &= api->add_event(me, "On Auto Steer", "Farm|GPS", "Auto steer engaged (1) or released (0).", "o:actor:Tractor,o:float:On");
    ok &= api->add_event(me, "On Line Changed", "Farm|GPS", "The tractor is now nearest another guidance line.", "o:actor:Tractor,o:float:Line");
    ok &= api->add_component(me, GP, "Farm|GPS", "GPS guidance: the AB line (Set A Point, Set B Point) and its parallels Line Spacing apart; Auto Steer at Cruise Throttle, a pure pursuit Look Ahead cm, steering up to Max Steer degrees.",
                             "float:Line Spacing=600,float:Look Ahead=700,float:Max Steer=35,float:Cruise Throttle=0.4,bool:Auto Steer=0,vector:A,vector:B,bool:Has AB=0,float:Target=0,float:Integral=0,float:Line=0");
    ok &= api->add_tick(me, on_tick, NULL);
    return ok ? 0 : 2;
}
RE_PLUGIN_EXPORT void re_plugin_shutdown(void) {}
