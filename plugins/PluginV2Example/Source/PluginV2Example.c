// PluginV2Example: the plugin API version 2's example (plugin_api.h; notas-dev/editor.md "Plugins" > "API v2"). Built
// with the engine into Plugins/PluginV2Example/ next to it, disabled by default (Edit > Plugins turns it on). It shows:
//  - string and actor pins: Greet (a name in, a greeting out), Actor Label (an actor's name), Distance Between (two
//    actors), Spinners Count (how many actors have its component);
//  - a component, Example Spinner (Speed, On, Label, Target): the actors that have it turn at Speed degrees a second;
//  - an event, On Example Pulse (Count, Source): fired on each spinner's Blueprints twice a second while playing;
//  - a chunk in the progress saves (EXV2: how many pulses there were), and its Content (/Content/Plugins/PluginV2Example).
#include <math.h>
#include <stdint.h>
#include <stdio.h>
#include <string.h>

#include "plugin_api.h"

static const RePluginApi* g_api;
static int32_t g_pulses, g_heard;
static float g_pulse_t;

static void greet(const RePluginValue* in, RePluginValue* out, void* user) {
    (void)user;
    char s[128];
    snprintf(s, sizeof s, "Hello, %s!", re_value_string(&in[0]));
    g_api->set_string(&out[0], s);
}
static void actor_label(const RePluginValue* in, RePluginValue* out, void* user) {
    (void)user;
    g_api->set_string(&out[0], g_api->actor_name(re_value_actor(&in[0])));
}
static void distance_between(const RePluginValue* in, RePluginValue* out, void* user) {
    (void)user;
    float a[3], b[3];
    if (!g_api->actor_location(re_value_actor(&in[0]), a) || !g_api->actor_location(re_value_actor(&in[1]), b)) return;
    float dx = a[0] - b[0], dy = a[1] - b[1], dz = a[2] - b[2];
    out[0].v[0] = sqrtf(dx * dx + dy * dy + dz * dz);
}
static void spinners_count(const RePluginValue* in, RePluginValue* out, void* user) {
    (void)in, (void)user;
    out[0].v[0] = (float)g_api->component_actors("Example Spinner", NULL, 0);
}
static void note_pulse(const RePluginValue* in, RePluginValue* out, void* user) { // (a Graph calls it from On Example Pulse)
    (void)in, (void)out, (void)user;
    g_heard++;
}
static void pulses_heard(const RePluginValue* in, RePluginValue* out, void* user) {
    (void)in, (void)user;
    out[0].v[0] = (float)g_heard;
    out[1].v[0] = (float)g_pulses;
}

// Each frame: the spinners turn; twice a second each one's Blueprints hear On Example Pulse
static void on_tick(float dt, bool playing, void* user) {
    (void)user;
    if (!playing) return;
    uint32_t ids[64];
    uint32_t n = g_api->component_actors("Example Spinner", ids, 64);
    bool pulse = (g_pulse_t += dt) >= 0.5f;
    if (pulse) g_pulse_t = 0.0f, g_pulses++;
    for (uint32_t i = 0; i < n && i < 64; i++) {
        RePluginValue on, speed;
        if (!g_api->component_get(ids[i], "Example Spinner", "On", &on) || on.v[0] == 0.0f) continue;
        g_api->component_get(ids[i], "Example Spinner", "Speed", &speed);
        RePluginValue turned;
        memset(&turned, 0, sizeof turned);
        g_api->component_get(ids[i], "Example Spinner", "Turned", &turned);
        turned.v[0] += speed.v[0] * dt;
        g_api->component_set(ids[i], "Example Spinner", "Turned", &turned);
        if (pulse) {
            RePluginValue v[2];
            memset(v, 0, sizeof v);
            v[0].v[0] = (float)g_pulses;
            re_value_set_actor(&v[1], ids[i]);
            g_api->fire_event("On Example Pulse", ids[i], v, 2);
        }
    }
}

static uint32_t save_write(void* buf, uint32_t cap, void* user) {
    (void)user;
    if (cap < 8) return 0;
    memcpy(buf, &g_pulses, 4), memcpy((char*)buf + 4, &g_heard, 4);
    return 8;
}
static void save_read(const void* buf, uint32_t n, void* user) {
    (void)user;
    if (n >= 8) memcpy(&g_pulses, buf, 4), memcpy(&g_heard, (const char*)buf + 4, 4);
}

RE_PLUGIN_EXPORT int re_plugin_init(const RePluginApi* api) {
    g_api = api;
    if (api->version < 2 || api->size < sizeof(RePluginApi)) return 1; // (an engine before the API v2)
    const char* me = api->plugin;
    bool ok = api->add_function(me, "Greet", "Example V2", "A greeting for Name.", "i:string:Name,o:string:Return Value", true, greet, NULL);
    ok &= api->add_function(me, "Actor Label", "Example V2", "The actor's name.", "i:actor:Actor,o:string:Return Value", true, actor_label, NULL);
    ok &= api->add_function(me, "Distance Between", "Example V2", "The distance between two actors (cm).", "i:actor:A,i:actor:B,o:float:Return Value", true,
                            distance_between, NULL);
    ok &= api->add_function(me, "Spinners Count", "Example V2", "How many actors have an Example Spinner.", "o:int:Return Value", true, spinners_count, NULL);
    ok &= api->add_function(me, "Note Pulse", "Example V2", "Counts a pulse heard (call it from On Example Pulse).", "", false, note_pulse, NULL);
    ok &= api->add_function(me, "Pulses Heard", "Example V2", "The pulses the Graphs heard, and fired.", "o:int:Heard,o:int:Fired", true, pulses_heard, NULL);
    ok &= api->add_event(me, "On Example Pulse", "Example V2", "Twice a second on each Example Spinner while playing: the pulse's Count, the Source actor.",
                         "o:int:Count,o:actor:Source");
    ok &= api->add_component(me, "Example Spinner", "Example V2", "Turns the actor at Speed degrees a second while On (Turned: how far it went).",
                             "float:Speed=90,bool:On=1,string:Label=Spinner,actor:Target,float:Turned=0");
    ok &= api->add_tick(me, on_tick, NULL);
    ok &= api->add_save_chunk(me, "EXV2", save_write, save_read, NULL);
    char line[200];
    snprintf(line, sizeof line, "API v%u: its Content is %s", api->version, api->content_path(me)[0] ? api->content_path(me) : "(not linked yet)");
    api->log(me, line);
    return ok ? 0 : 2;
}
RE_PLUGIN_EXPORT void re_plugin_shutdown(void) {}
