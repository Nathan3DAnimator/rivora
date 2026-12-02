// HorrorLore (T17, notas-dev/plugins-genero.md; API v2): the notes, tapes and diary pages the player finds.
//  - a component, Lore Item: Title, Text, Kind (0 note, 1 tape, 2 diary page), Audio (a tape's recording: played when
//    found); the player within Pickup Range takes it (0: only Collect Lore, from an Interactable's event), it is hidden,
//    the order it was found in kept (Order), On Lore Collected;
//  - the journal: Get Lore Count (all, and by kind), Get Lore Entry (the Index-th found: title, text, kind, the item),
//    Show Lore On Widget (a Widget Component's "Title" and "Text" elements: N7);
//  - its state is the components' (saved with the level's actors).
#include <math.h>
#include <stdint.h>
#include <string.h>

#include "plugin_api.h"

static const RePluginApi* g_api;
#define LI "Lore Item"
#define MAXL 256

static float get_f(uint32_t id, const char* field, float fallback) {
    RePluginValue v;
    memset(&v, 0, sizeof v);
    return g_api->component_get(id, LI, field, &v) ? v.v[0] : fallback;
}
static void set_f(uint32_t id, const char* field, float x) {
    RePluginValue v;
    memset(&v, 0, sizeof v);
    v.v[0] = x;
    g_api->component_set(id, LI, field, &v);
}
static const char* get_s(uint32_t id, const char* field) {
    RePluginValue v;
    memset(&v, 0, sizeof v);
    return g_api->component_get(id, LI, field, &v) ? re_value_string(&v) : "";
}

// the found items in their order (from their Order fields: rebuilt when asked)
static uint32_t found(uint32_t* out) {
    uint32_t ids[MAXL], n = g_api->component_actors(LI, ids, MAXL), k = 0;
    for (uint32_t i = 0; i < n && i < MAXL; i++)
        if (get_f(ids[i], "Collected", 0.0f) != 0.0f) out[k++] = ids[i];
    for (uint32_t i = 1; i < k; i++) // (by Order: a few dozen, insertion)
        for (uint32_t j = i; j > 0 && get_f(out[j - 1], "Order", 0.0f) > get_f(out[j], "Order", 0.0f); j--) {
            uint32_t x = out[j];
            out[j] = out[j - 1], out[j - 1] = x;
        }
    return k;
}
static bool collect(uint32_t it) {
    RePluginValue v;
    if (!it || !g_api->component_get(it, LI, "Collected", &v) || v.v[0] != 0.0f) return false;
    uint32_t f[MAXL];
    set_f(it, "Order", (float)found(f) + 1.0f);
    set_f(it, "Collected", 1.0f);
    g_api->actor_set_hidden(it, true);
    const char* au = get_s(it, "Audio");
    if (au[0]) g_api->sound_play(au, NULL, 1.0f, 1.0f, 0); // (a tape: heard where the player is)
    RePluginValue e[2];
    memset(e, 0, sizeof e);
    re_value_set_actor(&e[0], it), e[1].v[0] = get_f(it, "Kind", 0.0f);
    g_api->fire_event("On Lore Collected", it, e, 2);
    return true;
}
static void n_collect(const RePluginValue* in, RePluginValue* out, void* user) {
    (void)user;
    out[0].v[0] = collect(re_value_actor(&in[0])) ? 1.0f : 0.0f;
}
static void n_count(const RePluginValue* in, RePluginValue* out, void* user) {
    (void)user, (void)in;
    uint32_t f[MAXL], n = found(f), k[3] = { 0, 0, 0 };
    for (uint32_t i = 0; i < n; i++) {
        int kind = (int)get_f(f[i], "Kind", 0.0f);
        if (kind >= 0 && kind < 3) k[kind]++;
    }
    out[0].v[0] = (float)n, out[1].v[0] = (float)k[0], out[2].v[0] = (float)k[1], out[3].v[0] = (float)k[2];
}
static void n_entry(const RePluginValue* in, RePluginValue* out, void* user) {
    (void)user;
    uint32_t f[MAXL], n = found(f);
    int i = (int)in[0].v[0];
    if (i < 0 || i >= (int)n) return;
    g_api->set_string(&out[0], get_s(f[i], "Title"));
    g_api->set_string(&out[1], get_s(f[i], "Text"));
    out[2].v[0] = get_f(f[i], "Kind", 0.0f);
    re_value_set_actor(&out[3], f[i]);
}
static void n_widget(const RePluginValue* in, RePluginValue* out, void* user) {
    (void)user;
    uint32_t wa = re_value_actor(&in[0]), f[MAXL], n = found(f);
    int i = (int)in[1].v[0];
    if (!wa || i < 0 || i >= (int)n) return;
    bool a = g_api->widget_text(wa, "Title", get_s(f[i], "Title"));
    bool b = g_api->widget_text(wa, "Text", get_s(f[i], "Text"));
    out[0].v[0] = a || b ? 1.0f : 0.0f;
}

static void on_tick(float dt, bool playing, void* user) {
    (void)user, (void)dt;
    if (!playing) return;
    uint32_t p = g_api->player_pawn();
    float pp[3];
    if (!p || !g_api->actor_location(p, pp)) return;
    uint32_t ids[MAXL], n = g_api->component_actors(LI, ids, MAXL);
    for (uint32_t i = 0; i < n && i < MAXL; i++) {
        float r = get_f(ids[i], "Pickup Range", 150.0f), at[3];
        if (r <= 0.0f || get_f(ids[i], "Collected", 0.0f) != 0.0f || !g_api->actor_location(ids[i], at)) continue;
        float d2 = (pp[0] - at[0]) * (pp[0] - at[0]) + (pp[1] - at[1]) * (pp[1] - at[1]) + (pp[2] - at[2]) * (pp[2] - at[2]);
        if (d2 < r * r) collect(ids[i]);
    }
}

RE_PLUGIN_EXPORT int re_plugin_init(const RePluginApi* api) {
    g_api = api;
    if (api->version < 2 || api->size < sizeof(RePluginApi)) return 1;
    const char* me = api->plugin;
    bool ok = api->add_function(me, "Collect Lore", "Horror|Lore", "Item (a Lore Item) taken into the journal: hidden, its tape played. Collected: false when it was already.", "i:actor:Item,o:bool:Collected", false, n_collect, NULL);
    ok &= api->add_function(me, "Get Lore Count", "Horror|Lore", "How many lore items were found: all, the notes, the tapes and the diary pages.", "o:int:Total,o:int:Notes,o:int:Tapes,o:int:Diary", true, n_count, NULL);
    ok &= api->add_function(me, "Get Lore Entry", "Horror|Lore", "The Index-th item found (0 the first): its Title, Text, Kind (0 note, 1 tape, 2 diary) and the Item.",
                            "i:int:Index,o:string:Title,o:string:Text,o:int:Kind,o:actor:Item", true, n_entry, NULL);
    ok &= api->add_function(me, "Show Lore On Widget", "Horror|Lore", "The Index-th item found on Widget (an actor with a Widget Component): its \"Title\" and \"Text\" elements set. Shown: false without them.",
                            "i:actor:Widget,i:int:Index,o:bool:Shown", false, n_widget, NULL);
    ok &= api->add_event(me, "On Lore Collected", "Horror|Lore", "A lore item went into the journal (the item, its kind).", "o:actor:Item,o:int:Kind");
    ok &= api->add_component(me, LI, "Horror|Lore", "A note, a tape or a diary page (Kind 0, 1, 2): Title and Text for the journal, Audio a tape's recording; taken within Pickup Range (0: by Collect Lore only).",
                             "string:Title,string:Text,int:Kind=0,string:Audio,float:Pickup Range=150,bool:Collected=0,int:Order=0");
    ok &= api->add_tick(me, on_tick, NULL);
    return ok ? 0 : 2;
}
RE_PLUGIN_EXPORT void re_plugin_shutdown(void) {}
