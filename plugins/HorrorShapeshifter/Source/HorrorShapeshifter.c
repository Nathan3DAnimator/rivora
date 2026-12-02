// HorrorShapeshifter (T7, notas-dev/plugins-genero.md; API v2 + N9): a creature that passes for something else.
//  - a component, Shapeshifter (on a creature with a Skeletal Mesh): at the start it takes Disguise's form and voice (an
//    NPC, another creature, a prop with a Skeletal Mesh; N9's Copy Form) and stays put, speaking with that voice every
//    Mimic Interval s (a lure: On Mimic); the player close (Reveal Range) and looking at it for Reveal Seconds, or Reveal
//    Shapeshifter, and it shows its True Form (N9: the pose carried over, Blend s, its size grown), the tension up
//    (On Reveal); then it chases the player at Chase Speed (the AI's move; without an AI agent it walks straight at it)
//    until it is Lose Range away (On Lost Player: it can Disguise As something again);
//  - nodes: Reveal Shapeshifter, Disguise As, Get Shapeshifter State; events On Reveal, On Mimic, On Lost Player.
#include <math.h>
#include <stdint.h>
#include <string.h>

#include "plugin_api.h"

static const RePluginApi* g_api;
#define SS "Shapeshifter"
#define MAXS 16
enum { ST_DISGUISED = 0, ST_REVEALING, ST_CHASING, ST_LOST };

static float get_f(uint32_t id, const char* field, float fallback) {
    RePluginValue v;
    memset(&v, 0, sizeof v);
    return g_api->component_get(id, SS, field, &v) ? v.v[0] : fallback;
}
static void set_f(uint32_t id, const char* field, float x) {
    RePluginValue v;
    memset(&v, 0, sizeof v);
    v.v[0] = x;
    g_api->component_set(id, SS, field, &v);
}
static uint32_t get_a(uint32_t id, const char* field) {
    RePluginValue v;
    memset(&v, 0, sizeof v);
    return g_api->component_get(id, SS, field, &v) ? re_value_actor(&v) : 0;
}
static const char* get_s(uint32_t id, const char* field) {
    RePluginValue v;
    memset(&v, 0, sizeof v);
    return g_api->component_get(id, SS, field, &v) ? re_value_string(&v) : "";
}
static void fire1(const char* ev, uint32_t a) {
    RePluginValue v;
    memset(&v, 0, sizeof v);
    re_value_set_actor(&v, a);
    g_api->fire_event(ev, a, &v, 1);
}

// each one's clocks: watched, the next mimic, the next chase order
static struct { uint32_t id; float watched, mimic, order; bool started; } g_s[MAXS];
static uint32_t g_ns;
static int slot(uint32_t id) {
    for (uint32_t i = 0; i < g_ns; i++)
        if (g_s[i].id == id) return (int)i;
    if (g_ns >= MAXS) return -1;
    memset(&g_s[g_ns], 0, sizeof g_s[0]);
    g_s[g_ns].id = id;
    return (int)g_ns++;
}

static bool reveal(uint32_t c) {
    if (get_f(c, "State", 0.0f) >= (float)ST_REVEALING && get_f(c, "State", 0.0f) <= (float)ST_CHASING) return false;
    if (!g_api->shapeshift(c, get_s(c, "True Form"), "", get_f(c, "Blend", 0.6f), true)) return false;
    set_f(c, "State", (float)ST_REVEALING), set_f(c, "Reveals", get_f(c, "Reveals", 0.0f) + 1.0f);
    g_api->horror_tension(fminf(g_api->horror_tension_get() + 0.5f, 1.0f), 0.2f);
    fire1("On Reveal", c);
    return true;
}
static void n_reveal(const RePluginValue* in, RePluginValue* out, void* user) {
    (void)user;
    uint32_t c = re_value_actor(&in[0]);
    RePluginValue v;
    out[0].v[0] = c && g_api->component_get(c, SS, "State", &v) && reveal(c) ? 1.0f : 0.0f;
}
static void n_disguise(const RePluginValue* in, RePluginValue* out, void* user) {
    (void)user;
    uint32_t c = re_value_actor(&in[0]), as = re_value_actor(&in[1]);
    RePluginValue v;
    if (!c || !as || !g_api->component_get(c, SS, "State", &v)) return;
    g_api->ai_stop(c);
    bool ok = g_api->shapeshift_copy(c, as, in[2].v[0]);
    if (ok) set_f(c, "State", (float)ST_DISGUISED);
    int s = slot(c);
    if (s >= 0) g_s[s].watched = 0.0f;
    out[0].v[0] = ok ? 1.0f : 0.0f;
}
static void n_state(const RePluginValue* in, RePluginValue* out, void* user) {
    (void)user;
    uint32_t c = re_value_actor(&in[0]);
    out[0].v[0] = get_f(c, "State", 0.0f);
    float p = g_api->shapeshift_state(c);
    out[1].v[0] = p < 0.0f ? 1.0f : p; // (no shift going: done)
    out[2].v[0] = get_f(c, "Reveals", 0.0f);
}

static void on_tick(float dt, bool playing, void* user) {
    (void)user;
    if (!playing) {
        g_ns = 0;
        return;
    }
    uint32_t ids[MAXS], n = g_api->component_actors(SS, ids, MAXS);
    uint32_t p = g_api->player_pawn();
    float pp[3], vp[3], vf[3];
    bool have = p && g_api->actor_location(p, pp), view = g_api->player_view(vp, vf);
    for (uint32_t i = 0; i < n && i < MAXS; i++) {
        uint32_t c = ids[i];
        int s = slot(c);
        float cp[3];
        if (s < 0 || !g_api->actor_location(c, cp)) continue;
        if (!g_s[s].started) { // the start: its disguise (instantly), its voice; again next frame until both bodies play
            uint32_t d = get_a(c, "Disguise");
            g_s[s].mimic = get_f(c, "Mimic Interval", 8.0f);
            g_s[s].started = !d || g_api->shapeshift_copy(c, d, 0.0f);
            if (!g_s[s].started) continue;
            set_f(c, "State", (float)ST_DISGUISED);
        }
        int st = (int)get_f(c, "State", 0.0f);
        float dx = have ? pp[0] - cp[0] : 1e9f, dy = have ? pp[1] - cp[1] : 0.0f, d = sqrtf(dx * dx + dy * dy);
        if (st == ST_DISGUISED) {
            // watched: close, and the view on it (25 degrees)
            bool seen = false;
            if (view && d < get_f(c, "Reveal Range", 300.0f)) {
                float to[3] = { cp[0] - vp[0], cp[1] - vp[1], cp[2] + 100.0f - vp[2] }, l = sqrtf(to[0] * to[0] + to[1] * to[1] + to[2] * to[2]);
                seen = l > 1.0f && (to[0] * vf[0] + to[1] * vf[1] + to[2] * vf[2]) / l > 0.906f;
            }
            g_s[s].watched = seen ? g_s[s].watched + dt : fmaxf(g_s[s].watched - dt * 0.5f, 0.0f);
            if (g_s[s].watched >= get_f(c, "Reveal Seconds", 2.0f)) {
                reveal(c);
                continue;
            }
            g_s[s].mimic -= dt;
            if (g_s[s].mimic <= 0.0f) { // the lure: the copied voice
                g_s[s].mimic = get_f(c, "Mimic Interval", 8.0f);
                g_api->voice_play(c, 1.0f);
                fire1("On Mimic", c);
            }
        } else if (st == ST_REVEALING) {
            float prog = g_api->shapeshift_state(c);
            if (prog < 0.0f || prog >= 1.0f) set_f(c, "State", (float)ST_CHASING), g_s[s].order = 0.0f;
        } else if (st == ST_CHASING && have) {
            if (d > get_f(c, "Lose Range", 2500.0f)) {
                g_api->ai_stop(c);
                set_f(c, "State", (float)ST_LOST);
                fire1("On Lost Player", c);
                continue;
            }
            float speed = get_f(c, "Chase Speed", 450.0f);
            g_s[s].order -= dt;
            if (g_s[s].order <= 0.0f) { // the AI's move, again every half second (the player moves)
                g_s[s].order = 0.5f;
                if (g_api->ai_move_to(c, pp, speed)) continue;
                g_s[s].order = -1.0f; // (no AI agent: straight at it, below)
            }
            if (g_s[s].order < 0.0f && d > 60.0f) {
                float k = fminf(speed * dt, d - 60.0f) / d;
                float at[3] = { cp[0] + dx * k, cp[1] + dy * k, cp[2] };
                g_api->actor_set_location(c, at);
                g_api->actor_set_yaw(c, atan2f(dy, dx) * 57.29578f);
            }
        }
    }
}

RE_PLUGIN_EXPORT int re_plugin_init(const RePluginApi* api) {
    g_api = api;
    if (api->version < 2 || api->size < sizeof(RePluginApi)) return 1;
    const char* me = api->plugin;
    bool ok = api->add_function(me, "Reveal Shapeshifter", "Horror|Shapeshifter", "Shifter shows its True Form now and starts the chase. Revealed: false when it already is.",
                                "i:actor:Shifter,o:bool:Revealed", false, n_reveal, NULL);
    ok &= api->add_function(me, "Disguise As", "Horror|Shapeshifter", "Shifter takes Model's form and voice (blended over Blend s) and waits again, disguised.",
                            "i:actor:Shifter,i:actor:Model,i:float:Blend,o:bool:Disguised", false, n_disguise, NULL);
    ok &= api->add_function(me, "Get Shapeshifter State", "Horror|Shapeshifter", "Shifter's State (0 disguised, 1 revealing, 2 chasing, 3 lost the player), the shift's Progress (0-1) and its reveals so far.",
                            "i:actor:Shifter,o:int:State,o:float:Progress,o:int:Reveals", true, n_state, NULL);
    ok &= api->add_event(me, "On Reveal", "Horror|Shapeshifter", "A shapeshifter dropped its disguise.", "o:actor:Shifter");
    ok &= api->add_event(me, "On Mimic", "Horror|Shapeshifter", "A disguised shapeshifter spoke with the voice it copied (a lure).", "o:actor:Shifter");
    ok &= api->add_event(me, "On Lost Player", "Horror|Shapeshifter", "The chasing shapeshifter lost the player (Lose Range).", "o:actor:Shifter");
    ok &= api->add_component(me, SS, "Horror|Shapeshifter", "A creature passing for Disguise (its form and voice) until the player looks at it close (Reveal Range, Reveal Seconds): then its True Form (a Skeletal Mesh's name) and the chase at Chase Speed.",
                             "string:True Form,actor:Disguise,float:Reveal Range=300,float:Reveal Seconds=2,float:Blend=0.6,float:Chase Speed=450,float:Lose Range=2500,float:Mimic Interval=8,int:State=0,int:Reveals=0");
    ok &= api->add_tick(me, on_tick, NULL);
    return ok ? 0 : 2;
}
RE_PLUGIN_EXPORT void re_plugin_shutdown(void) {}
