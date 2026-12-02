// HorrorSecurityCameras (T2, notas-dev/plugins-genero.md; API v2): the security cameras and their monitor.
//  - a component, Security Monitor, on a screen (a mesh whose material has a Capture parameter: Examples/M_Screen): Up,
//    it shows the camera Current of the ones tagged Camera Tag (by their names: "Cam 1 Stage", "Cam 2 Hall"...), live
//    through the engine's Scene Capture (only the shown one renders); down, it is dark. A switch flashes static that
//    fades to Grain over Switch Static seconds. With a Power Load it draws while up; a blackout takes it down;
//  - the cameras: any Camera actor with the tag; a Security Camera component's Working off (Cut Camera, an animatronic
//    tearing it) shows static only. The camera on an Up monitor is what watches (the AI's Observed sense, N8);
//  - nodes: Raise Monitor, Switch Camera, Next Camera, Get Monitor, Cut Camera; event On Camera Switched.
#include <math.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include "plugin_api.h"

static const RePluginApi* g_api;
#define MON "Security Monitor"
#define CAM "Security Camera"
#define MAXM 8
#define MAXC 32

typedef struct Mon { uint32_t id; uint32_t shown; float flash; bool setup; } Mon; // shown: the camera on it now (0: none)
static Mon g_m[MAXM];
static uint32_t g_nm;
static uint32_t g_cut[MAXC];
static float g_cut_t[MAXC];
static uint32_t g_ncut;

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
static Mon* mon(uint32_t id) {
    if (!id) {
        uint32_t ids[1];
        if (!g_api->component_actors(MON, ids, 1)) return NULL;
        id = ids[0];
    }
    for (uint32_t i = 0; i < g_nm; i++)
        if (g_m[i].id == id) return &g_m[i];
    if (g_nm >= MAXM) return NULL;
    g_m[g_nm].id = id, g_m[g_nm].shown = 0, g_m[g_nm].flash = 0.0f, g_m[g_nm].setup = false;
    return &g_m[g_nm++];
}
static int by_name(const void* a, const void* b) {
    return strcmp(g_api->actor_name(*(const uint32_t*)a), g_api->actor_name(*(const uint32_t*)b));
}
// the monitor's cameras, by their names
static uint32_t cameras(uint32_t monitor, uint32_t* out) {
    RePluginValue v;
    memset(&v, 0, sizeof v);
    const char* tag = g_api->component_get(monitor, MON, "Camera Tag", &v) ? re_value_string(&v) : "";
    uint32_t n = g_api->actors_with_tag(tag[0] ? tag : "Security.Camera", out, MAXC);
    if (n > MAXC) n = MAXC;
    qsort(out, n, sizeof *out, by_name);
    return n;
}
static bool power_out(void) {
    uint32_t g[8], n = g_api->component_actors("Power Grid", g, 8);
    for (uint32_t i = 0; i < n && i < 8; i++)
        if (get_f(g[i], "Power Grid", "Out", 0.0f) != 0.0f) return true;
    return false;
}
static bool cut(uint32_t cam) {
    for (uint32_t i = 0; i < g_ncut; i++)
        if (g_cut[i] == cam) return true;
    return get_f(cam, CAM, "Working", 1.0f) == 0.0f;
}
static void switch_to(Mon* m, int index) {
    uint32_t c[MAXC], n = cameras(m->id, c);
    if (!n) return;
    index = ((index % (int)n) + (int)n) % (int)n;
    set_f(m->id, MON, "Current", (float)index);
}

// --- the nodes ---
static void n_raise(const RePluginValue* in, RePluginValue* out, void* user) {
    (void)user, (void)out;
    Mon* m = mon(re_value_actor(&in[0]));
    if (!m) return;
    bool up = in[1].v[0] != 0.0f && !power_out();
    set_f(m->id, MON, "Up", up ? 1.0f : 0.0f);
}
static void n_switch(const RePluginValue* in, RePluginValue* out, void* user) {
    (void)user, (void)out;
    Mon* m = mon(re_value_actor(&in[0]));
    if (m) switch_to(m, (int)floorf(in[1].v[0] + 0.5f));
}
static void n_next(const RePluginValue* in, RePluginValue* out, void* user) {
    (void)user, (void)out;
    Mon* m = mon(re_value_actor(&in[0]));
    int step = (int)floorf(in[1].v[0] + 0.5f);
    if (m) switch_to(m, (int)get_f(m->id, MON, "Current", 0.0f) + (step ? step : 1));
}
static void n_get(const RePluginValue* in, RePluginValue* out, void* user) {
    (void)user;
    Mon* m = mon(re_value_actor(&in[0]));
    if (!m) return;
    uint32_t c[MAXC], n = cameras(m->id, c);
    int cur = (int)get_f(m->id, MON, "Current", 0.0f);
    out[0].v[0] = get_f(m->id, MON, "Up", 0.0f);
    out[1].v[0] = (float)cur;
    if (n && cur >= 0 && cur < (int)n) re_value_set_actor(&out[2], c[cur]);
    out[3].v[0] = (float)n;
}
static void n_cut(const RePluginValue* in, RePluginValue* out, void* user) {
    (void)user, (void)out;
    uint32_t cam = re_value_actor(&in[0]);
    if (!cam) return;
    for (uint32_t i = 0; i < g_ncut; i++)
        if (g_cut[i] == cam) {
            g_cut_t[i] = fmaxf(g_cut_t[i], in[1].v[0]);
            return;
        }
    if (g_ncut < MAXC) g_cut[g_ncut] = cam, g_cut_t[g_ncut++] = in[1].v[0] > 0.0f ? in[1].v[0] : 5.0f;
}

static void on_tick(float dt, bool playing, void* user) {
    (void)user;
    if (!playing) {
        g_nm = g_ncut = 0;
        return;
    }
    for (uint32_t i = 0; i < g_ncut;) // (the cut cameras come back after their seconds)
        if ((g_cut_t[i] -= dt) <= 0.0f) g_cut[i] = g_cut[--g_ncut], g_cut_t[i] = g_cut_t[g_ncut];
        else i++;
    bool out = power_out();
    uint32_t ids[MAXM], n = g_api->component_actors(MON, ids, MAXM);
    for (uint32_t i = 0; i < n && i < MAXM; i++) {
        Mon* m = mon(ids[i]);
        if (!m) continue;
        if (out && get_f(m->id, MON, "Up", 0.0f) != 0.0f) set_f(m->id, MON, "Up", 0.0f); // (the blackout takes it down)
        bool up = get_f(m->id, MON, "Up", 0.0f) != 0.0f;
        set_f(m->id, "Power Load", "On", up ? 1.0f : 0.0f);
        uint32_t c[MAXC], nc = cameras(m->id, c), want = 0;
        if (!m->setup) { // (its cameras capture: then each one watches, for the AI, only while a monitor shows it)
            for (uint32_t k = 0; k < nc; k++) g_api->capture_camera(c[k], 320, 15.0f);
            m->setup = true;
        }
        int cur = (int)get_f(m->id, MON, "Current", 0.0f);
        if (up && nc) want = c[((cur % (int)nc) + (int)nc) % (int)nc];
        if (want != m->shown || (want && m->shown == 0)) {
            if (!g_api->capture_show(m->id, want)) continue; // (its material not ready yet: again next frame)
            bool switched = want && m->shown != want;
            m->shown = want;
            if (switched) {
                m->flash = 1.0f;
                RePluginValue v[2];
                memset(v, 0, sizeof v);
                re_value_set_actor(&v[0], m->id), re_value_set_actor(&v[1], want);
                g_api->fire_event("On Camera Switched", m->id, v, 2);
            }
        }
        // the static: dark when down, all of it on a cut camera, the switch's flash fading to the grain
        float grain = get_f(m->id, MON, "Grain", 0.08f), fade = fmaxf(get_f(m->id, MON, "Switch Static", 0.35f), 0.01f);
        m->flash = fmaxf(m->flash - dt / fade, 0.0f);
        float st = !up ? -1.0f : (want && cut(want)) ? 1.0f : fmaxf(grain, m->flash);
        g_api->capture_static(m->id, st);
    }
}

RE_PLUGIN_EXPORT int re_plugin_init(const RePluginApi* api) {
    g_api = api;
    if (api->version < 2 || api->size < sizeof(RePluginApi)) return 1;
    const char* me = api->plugin;
    bool ok = api->add_function(me, "Raise Monitor", "Horror|Security Cameras", "Monitor (none: the first Security Monitor) up (showing its camera) or down (dark). Not up during a blackout.",
                                "i:actor:Monitor,i:bool:Up", false, n_raise, NULL);
    ok &= api->add_function(me, "Switch Camera", "Horror|Security Cameras", "Monitor shows camera Index (of its cameras, by their names; it wraps around).", "i:actor:Monitor,i:int:Index", false, n_switch, NULL);
    ok &= api->add_function(me, "Next Camera", "Horror|Security Cameras", "Monitor shows the next camera (Step 1) or the one before (-1).", "i:actor:Monitor,i:int:Step", false, n_next, NULL);
    ok &= api->add_function(me, "Get Monitor", "Horror|Security Cameras", "Monitor's state: Up, the camera's Index and Camera, how many it has (Count).",
                            "i:actor:Monitor,o:bool:Up,o:int:Index,o:actor:Camera,o:int:Count", true, n_get, NULL);
    ok &= api->add_function(me, "Cut Camera", "Horror|Security Cameras", "Camera shows only static for Seconds (torn by something, a power surge).", "i:actor:Camera,i:float:Seconds", false, n_cut, NULL);
    ok &= api->add_event(me, "On Camera Switched", "Horror|Security Cameras", "Monitor shows Camera now.", "o:actor:Monitor,o:actor:Camera");
    ok &= api->add_component(me, MON, "Horror|Security Cameras",
                             "A security monitor (a screen: a material with a Capture parameter, as Examples/M_Screen). Up: it shows camera Current of the Camera actors tagged Camera Tag, by name; a switch flashes static.",
                             "string:Camera Tag=Security.Camera,int:Current=0,bool:Up=0,float:Switch Static=0.35,float:Grain=0.08");
    ok &= api->add_component(me, CAM, "Horror|Security Cameras", "A security camera's state: off Working, it shows only static.", "bool:Working=1");
    ok &= api->add_tick(me, on_tick, NULL);
    return ok ? 0 : 2;
}
RE_PLUGIN_EXPORT void re_plugin_shutdown(void) {}
