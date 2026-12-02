// HorrorTablet (T28, notas-dev/plugins-genero.md; API v2): a monitor tablet held up in front of the player.
//  - a component, Monitor Tablet (on a screen: an actor whose material has a Capture parameter, N7's Scene Capture):
//    Raise Tablet holds it Distance cm in front of the player's eyes, facing them, and shows the cameras tagged Camera
//    Tag one at a time (Next / Previous Tablet Camera, a burst of snow at each switch, as the security monitors); lowered,
//    it is hidden and shows nothing (its camera stops capturing: N7 renders only what a screen in view shows);
//  - the map: Get Tablet Camera gives the camera's place and name (the HUD draws the map's dots and buttons from it);
//  - nodes: Raise Tablet, Next Tablet Camera, Previous Tablet Camera, Get Tablet State, Get Tablet Camera; events
//    On Tablet Raised, On Tablet Camera.
#include <math.h>
#include <stdint.h>
#include <string.h>

#include "plugin_api.h"

static const RePluginApi* g_api;
#define TB "Monitor Tablet"
#define MAXC 32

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
static uint32_t tablet_of(uint32_t id) {
    if (id) return id;
    uint32_t ids[1];
    return g_api->component_actors(TB, ids, 1) ? ids[0] : 0;
}
// The tablet's cameras in a stable order (by name: "Cam 1", "Cam 2"...)
static uint32_t cameras(uint32_t t, uint32_t* out) {
    const char* tag = get_s(t, TB, "Camera Tag");
    uint32_t n = g_api->actors_with_tag(tag[0] ? tag : "Security.Camera", out, MAXC);
    if (n > MAXC) n = MAXC;
    for (uint32_t i = 1; i < n; i++) // (a few: insertion)
        for (uint32_t j = i; j > 0 && strcmp(g_api->actor_name(out[j - 1]), g_api->actor_name(out[j])) > 0; j--) {
            uint32_t x = out[j];
            out[j] = out[j - 1], out[j - 1] = x;
        }
    return n;
}

static float g_static_t[8];
static void show(uint32_t t, bool snow) {
    uint32_t cs[MAXC], n = cameras(t, cs);
    bool up = get_f(t, TB, "Up", 0.0f) != 0.0f;
    int idx = n ? ((int)get_f(t, TB, "Index", 0.0f) % (int)n + (int)n) % (int)n : 0;
    set_f(t, TB, "Index", (float)idx);
    uint32_t cam = up && n ? cs[idx] : 0;
    g_api->capture_show(t, cam);
    if (cam) g_api->capture_camera(cam, (uint32_t)get_f(t, TB, "Width", 512.0f), get_f(t, TB, "Rate", 15.0f));
    if (snow) {
        g_api->capture_static(t, 1.0f);
        uint32_t ids[8], m = g_api->component_actors(TB, ids, 8);
        for (uint32_t i = 0; i < m && i < 8; i++)
            if (ids[i] == t) g_static_t[i] = get_f(t, TB, "Static Seconds", 0.3f);
        RePluginValue v[2];
        memset(v, 0, sizeof v);
        re_value_set_actor(&v[0], cam), v[1].v[0] = (float)idx;
        g_api->fire_event("On Tablet Camera", t, v, 2);
    }
}
static void n_raise(const RePluginValue* in, RePluginValue* out, void* user) {
    (void)user, (void)out;
    uint32_t t = tablet_of(re_value_actor(&in[0]));
    if (!t) return;
    bool up = in[1].v[0] != 0.0f;
    set_f(t, TB, "Up", up ? 1.0f : 0.0f);
    g_api->actor_set_hidden(t, !up);
    show(t, up);
    RePluginValue v;
    memset(&v, 0, sizeof v);
    v.v[0] = up ? 1.0f : 0.0f;
    g_api->fire_event("On Tablet Raised", t, &v, 1);
}
static void step_cam(const RePluginValue* in, int d) {
    uint32_t t = tablet_of(re_value_actor(&in[0]));
    if (!t || get_f(t, TB, "Up", 0.0f) == 0.0f) return;
    set_f(t, TB, "Index", get_f(t, TB, "Index", 0.0f) + (float)d);
    show(t, true);
}
static void n_next(const RePluginValue* in, RePluginValue* out, void* user) { (void)user, (void)out, step_cam(in, 1); }
static void n_prev(const RePluginValue* in, RePluginValue* out, void* user) { (void)user, (void)out, step_cam(in, -1); }
static void n_state(const RePluginValue* in, RePluginValue* out, void* user) {
    (void)user;
    uint32_t t = tablet_of(re_value_actor(&in[0]));
    if (!t) return;
    uint32_t cs[MAXC], n = cameras(t, cs);
    int idx = (int)get_f(t, TB, "Index", 0.0f);
    out[0].v[0] = get_f(t, TB, "Up", 0.0f);
    out[1].v[0] = (float)idx;
    out[2].v[0] = (float)n;
    re_value_set_actor(&out[3], n && idx >= 0 && idx < (int)n ? cs[idx] : 0);
}
static void n_camera(const RePluginValue* in, RePluginValue* out, void* user) {
    (void)user;
    uint32_t t = tablet_of(re_value_actor(&in[0]));
    if (!t) return;
    uint32_t cs[MAXC], n = cameras(t, cs);
    int i = (int)in[1].v[0];
    if (i < 0 || i >= (int)n) return;
    re_value_set_actor(&out[0], cs[i]);
    g_api->actor_location(cs[i], out[1].v);
    g_api->set_string(&out[2], g_api->actor_name(cs[i]));
}

static void on_tick(float dt, bool playing, void* user) {
    (void)user;
    uint32_t ids[8], n = g_api->component_actors(TB, ids, 8);
    if (!playing) {
        memset(g_static_t, 0, sizeof g_static_t);
        return;
    }
    float vp[3], vf[3];
    bool view = g_api->player_view(vp, vf);
    for (uint32_t i = 0; i < n && i < 8; i++) {
        uint32_t t = ids[i];
        if (g_static_t[i] > 0.0f) { // the switch's snow fading
            g_static_t[i] -= dt;
            float s = get_f(t, TB, "Static Seconds", 0.3f);
            g_api->capture_static(t, g_static_t[i] > 0.0f && s > 0.0f ? g_static_t[i] / s : get_f(t, TB, "Static", 0.05f));
        }
        if (get_f(t, TB, "Up", 0.0f) == 0.0f || !view) continue;
        // held up: Distance in front of the eyes, a little low, facing the player
        float d = get_f(t, TB, "Distance", 45.0f);
        float at[3] = { vp[0] + vf[0] * d, vp[1] + vf[1] * d, vp[2] + vf[2] * d - get_f(t, TB, "Drop", 6.0f) };
        g_api->actor_set_location(t, at);
        g_api->actor_set_yaw(t, atan2f(vf[1], vf[0]) * 57.29578f + 180.0f);
    }
}

RE_PLUGIN_EXPORT int re_plugin_init(const RePluginApi* api) {
    g_api = api;
    if (api->version < 2 || api->size < sizeof(RePluginApi)) return 1;
    const char* me = api->plugin;
    bool ok = api->add_function(me, "Raise Tablet", "Horror|Tablet", "Tablet (none: the first Monitor Tablet) up in front of the player (Up) showing its camera, or down: hidden, showing nothing.",
                                "i:actor:Tablet,i:bool:Up", false, n_raise, NULL);
    ok &= api->add_function(me, "Next Tablet Camera", "Horror|Tablet", "The tablet's next camera (a burst of snow).", "i:actor:Tablet", false, n_next, NULL);
    ok &= api->add_function(me, "Previous Tablet Camera", "Horror|Tablet", "The tablet's previous camera (a burst of snow).", "i:actor:Tablet", false, n_prev, NULL);
    ok &= api->add_function(me, "Get Tablet State", "Horror|Tablet", "Whether the tablet is up, the camera shown (its index and actor) and how many there are.",
                            "i:actor:Tablet,o:bool:Up,o:int:Index,o:int:Cameras,o:actor:Camera", true, n_state, NULL);
    ok &= api->add_function(me, "Get Tablet Camera", "Horror|Tablet", "The tablet's camera Index: its actor, where it is and its name (the map's dots and buttons).",
                            "i:actor:Tablet,i:int:Index,o:actor:Camera,o:vector:Location,o:string:Name", true, n_camera, NULL);
    ok &= api->add_event(me, "On Tablet Raised", "Horror|Tablet", "The tablet went up or down.", "o:bool:Up");
    ok &= api->add_event(me, "On Tablet Camera", "Horror|Tablet", "The tablet switched camera (the camera, its index).", "o:actor:Camera,o:int:Index");
    ok &= api->add_component(me, TB, "Horror|Tablet", "A monitor tablet (a screen with a Capture material): up, Distance cm in front of the eyes, it shows the cameras tagged Camera Tag one at a time; their capture at Width px, Rate a second.",
                             "string:Camera Tag=Security.Camera,float:Distance=45,float:Drop=6,float:Width=512,float:Rate=15,float:Static=0.05,float:Static Seconds=0.3,bool:Up=0,int:Index=0");
    ok &= api->add_tick(me, on_tick, NULL);
    return ok ? 0 : 2;
}
RE_PLUGIN_EXPORT void re_plugin_shutdown(void) {}
