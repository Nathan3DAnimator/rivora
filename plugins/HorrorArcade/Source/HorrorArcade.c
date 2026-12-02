// HorrorArcade (T23, notas-dev/plugins-genero.md; API v2 + N7): an arcade machine in the world, its game on its own screen.
//  - a component, Arcade Machine (an actor with a Widget Component: N7's screen in the world): Insert Coin starts a reflex
//    game: a prompt (LEFT, RIGHT or JUMP) and a time bar; the right button within Window seconds scores (the window
//    shrinks by Speed Up each point), a wrong one or the time out costs a life (Lives); at 0 the game is over and High
//    Score kept. Its widget's elements, when it has them: "Prompt" and "Score" (texts), "Lives" (text), "Time" (a Progress
//    Bar), buttons "Left", "Right", "Jump" (clicked by the player's pointer on the screen, N7);
//  - nodes: Insert Coin, Arcade Input (a button 0-2 from the player's own keys), Get Arcade State; events On Arcade Score,
//    On Arcade Game Over.
#include <stdint.h>
#include <stdio.h>
#include <string.h>

#include "plugin_api.h"

static const RePluginApi* g_api;
#define AM "Arcade Machine"
#define MAXM 16

static float get_f(uint32_t id, const char* field, float fallback) {
    RePluginValue v;
    memset(&v, 0, sizeof v);
    return g_api->component_get(id, AM, field, &v) ? v.v[0] : fallback;
}
static void set_f(uint32_t id, const char* field, float x) {
    RePluginValue v;
    memset(&v, 0, sizeof v);
    v.v[0] = x;
    g_api->component_set(id, AM, field, &v);
}
static const char* const k_prompt[3] = { "LEFT", "RIGHT", "JUMP" };
static const char* const k_button[3] = { "Left", "Right", "Jump" };

static struct { uint32_t id, seed; int prompt, lives; float left, window; bool on; } g_m[MAXM];
static uint32_t g_nm;
static int slot(uint32_t id) {
    for (uint32_t i = 0; i < g_nm; i++)
        if (g_m[i].id == id) return (int)i;
    if (g_nm >= MAXM) return -1;
    memset(&g_m[g_nm], 0, sizeof g_m[0]);
    g_m[g_nm].id = id, g_m[g_nm].seed = id * 2654435761u + 1u;
    return (int)g_nm++;
}
static void show(int s) {
    uint32_t a = g_m[s].id;
    char b[32];
    g_api->widget_text(a, "Prompt", g_m[s].on ? k_prompt[g_m[s].prompt] : "GAME OVER");
    snprintf(b, sizeof b, "%d", (int)get_f(a, "Score", 0.0f));
    g_api->widget_text(a, "Score", b);
    snprintf(b, sizeof b, "%d", g_m[s].lives);
    g_api->widget_text(a, "Lives", b);
}
static void next_prompt(int s) {
    g_m[s].seed = g_m[s].seed * 1664525u + 1013904223u;
    int p = (int)((g_m[s].seed >> 16) % 3u);
    if (p == g_m[s].prompt) p = (p + 1) % 3; // (never the same twice: the player sees it change)
    g_m[s].prompt = p, g_m[s].left = g_m[s].window;
}
static void ev(const char* name, uint32_t a, float x, float y) {
    RePluginValue v[3];
    memset(v, 0, sizeof v);
    re_value_set_actor(&v[0], a), v[1].v[0] = x, v[2].v[0] = y;
    g_api->fire_event(name, a, v, 3);
}
static void lose(int s) {
    uint32_t a = g_m[s].id;
    if (--g_m[s].lives > 0) {
        next_prompt(s), show(s);
        return;
    }
    g_m[s].on = false;
    float sc = get_f(a, "Score", 0.0f);
    if (sc > get_f(a, "High Score", 0.0f)) set_f(a, "High Score", sc);
    set_f(a, "Playing", 0.0f);
    show(s);
    ev("On Arcade Game Over", a, sc, get_f(a, "High Score", 0.0f));
}
static void press(int s, int b) {
    if (!g_m[s].on || b < 0 || b > 2) return;
    uint32_t a = g_m[s].id;
    if (b != g_m[s].prompt) {
        lose(s);
        return;
    }
    float sc = get_f(a, "Score", 0.0f) + 1.0f;
    set_f(a, "Score", sc);
    float w = g_m[s].window * (1.0f - get_f(a, "Speed Up", 0.05f));
    g_m[s].window = w < 0.35f ? 0.35f : w;
    next_prompt(s), show(s);
    ev("On Arcade Score", a, sc, (float)g_m[s].lives);
}

static void n_coin(const RePluginValue* in, RePluginValue* out, void* user) {
    (void)user;
    uint32_t a = re_value_actor(&in[0]);
    RePluginValue v;
    int s = a && g_api->component_get(a, AM, "Window", &v) ? slot(a) : -1;
    if (s < 0 || g_m[s].on) return;
    g_m[s].on = true, g_m[s].lives = (int)get_f(a, "Lives", 3.0f), g_m[s].window = v.v[0] > 0.1f ? v.v[0] : 1.5f, g_m[s].prompt = -1;
    set_f(a, "Score", 0.0f), set_f(a, "Playing", 1.0f), set_f(a, "Plays", get_f(a, "Plays", 0.0f) + 1.0f);
    next_prompt(s), show(s);
    out[0].v[0] = 1.0f;
}
static void n_input(const RePluginValue* in, RePluginValue* out, void* user) {
    (void)user, (void)out;
    uint32_t a = re_value_actor(&in[0]);
    for (uint32_t i = 0; i < g_nm; i++)
        if (g_m[i].id == a) press((int)i, (int)in[1].v[0]);
}
static void n_state(const RePluginValue* in, RePluginValue* out, void* user) {
    (void)user;
    uint32_t a = re_value_actor(&in[0]);
    out[1].v[0] = get_f(a, "Score", 0.0f), out[3].v[0] = -1.0f;
    for (uint32_t i = 0; i < g_nm; i++)
        if (g_m[i].id == a) out[0].v[0] = g_m[i].on ? 1.0f : 0.0f, out[2].v[0] = (float)g_m[i].lives, out[3].v[0] = g_m[i].on ? (float)g_m[i].prompt : -1.0f;
}

static void on_tick(float dt, bool playing, void* user) {
    (void)user;
    if (!playing) {
        g_nm = 0;
        return;
    }
    for (uint32_t i = 0; i < g_nm; i++) {
        if (!g_m[i].on) continue;
        uint32_t a = g_m[i].id;
        for (int b = 0; b < 3 && g_m[i].on; b++) // (its screen's buttons clicked by the player's pointer)
            if (g_api->widget_clicked(a, k_button[b])) press((int)i, b);
        if (!g_m[i].on) continue;
        g_m[i].left -= dt;
        g_api->widget_percent(a, "Time", g_m[i].window > 0.0f ? g_m[i].left / g_m[i].window : 0.0f);
        if (g_m[i].left <= 0.0f) lose((int)i);
    }
}

RE_PLUGIN_EXPORT int re_plugin_init(const RePluginApi* api) {
    g_api = api;
    if (api->version < 2 || api->size < sizeof(RePluginApi)) return 1;
    const char* me = api->plugin;
    bool ok = api->add_function(me, "Insert Coin", "Horror|Arcade", "Machine's game starts (its score to 0, its lives full). Started: false when it is already running.", "i:actor:Machine,o:bool:Started", false, n_coin, NULL);
    ok &= api->add_function(me, "Arcade Input", "Horror|Arcade", "A button pressed on Machine (0 left, 1 right, 2 jump): the player's own keys, as its screen's buttons.", "i:actor:Machine,i:int:Button", false, n_input, NULL);
    ok &= api->add_function(me, "Get Arcade State", "Horror|Arcade", "Whether Machine's game runs, its Score, the Lives left and the Prompt shown (0 left, 1 right, 2 jump; -1 none).",
                            "i:actor:Machine,o:bool:Playing,o:int:Score,o:int:Lives,o:int:Prompt", true, n_state, NULL);
    ok &= api->add_event(me, "On Arcade Score", "Horror|Arcade", "A point scored (the score, the lives).", "o:actor:Machine,o:int:Score,o:int:Lives");
    ok &= api->add_event(me, "On Arcade Game Over", "Horror|Arcade", "The game ended (the score, the high score).", "o:actor:Machine,o:int:Score,o:int:High Score");
    ok &= api->add_component(me, AM, "Horror|Arcade", "An arcade machine (with a Widget Component): a reflex game, the right button within Window s (faster by Speed Up each point), Lives lives; High Score kept.",
                             "float:Window=1.5,float:Speed Up=0.05,int:Lives=3,int:Score=0,int:High Score=0,bool:Playing=0,int:Plays=0");
    ok &= api->add_tick(me, on_tick, NULL);
    return ok ? 0 : 2;
}
RE_PLUGIN_EXPORT void re_plugin_shutdown(void) {}
