// HorrorWeakSpots (T27, notas-dev/plugins-genero.md; API v2): damage by the body part hit, limbs that come off.
//  - a component, Weak Spots (a creature with a Skeletal Mesh and a Health component): a hit on its Head bone does Head
//    Multiplier x the damage, on one of its Limbs (bone names, by semicolons) Limb Multiplier x and wears that limb's own
//    Limb Health: at 0 the limb comes off (the bone and the ones below it hidden; a leg lost: it crawls at half its Walk
//    Speed; On Limb Lost); anywhere else Body Multiplier x;
//  - Hit At finds the part from where the shot landed (the nearest of its head and limbs within 45 cm, else the body);
//  - nodes: Hit Part, Hit At, Get Weak Spots State; events On Weak Spot Hit, On Limb Lost.
#include <ctype.h>
#include <math.h>
#include <stdint.h>
#include <stdio.h>
#include <string.h>

#include "plugin_api.h"

static const RePluginApi* g_api;
#define WS "Weak Spots"
#define MAXC 32
#define MAXL 6

static float get_f(uint32_t id, const char* field, float fallback) {
    RePluginValue v;
    memset(&v, 0, sizeof v);
    return g_api->component_get(id, WS, field, &v) ? v.v[0] : fallback;
}
static void set_f(uint32_t id, const char* field, float x) {
    RePluginValue v;
    memset(&v, 0, sizeof v);
    v.v[0] = x;
    g_api->component_set(id, WS, field, &v);
}
static const char* get_s(uint32_t id, const char* field) {
    RePluginValue v;
    memset(&v, 0, sizeof v);
    return g_api->component_get(id, WS, field, &v) ? re_value_string(&v) : "";
}

// each creature's limbs: their names and health (from Limbs and Limb Health at the first hit), lost
static struct { uint32_t id; int n; char name[MAXL][32]; float hp[MAXL]; bool lost[MAXL], slowed; } g_c[MAXC];
static uint32_t g_nc;
static int cslot(uint32_t id) {
    for (uint32_t i = 0; i < g_nc; i++)
        if (g_c[i].id == id) return (int)i;
    if (g_nc >= MAXC) return -1;
    memset(&g_c[g_nc], 0, sizeof g_c[0]);
    g_c[g_nc].id = id;
    const char* s = get_s(id, "Limbs");
    float hp = get_f(id, "Limb Health", 40.0f);
    for (const char* p = s; *p && g_c[g_nc].n < MAXL;) { // "a;b;c" (or commas)
        while (*p == ' ' || *p == ',' || *p == ';') p++;
        int k = 0;
        char* dst = g_c[g_nc].name[g_c[g_nc].n];
        while (*p && *p != ',' && *p != ';' && k < 31) dst[k++] = *p++;
        while (k && dst[k - 1] == ' ') k--;
        dst[k] = 0;
        if (k) g_c[g_nc].hp[g_c[g_nc].n++] = hp;
    }
    return (int)g_nc++;
}
static bool has_ci(const char* s, const char* sub) {
    for (; *s; s++) {
        size_t k = 0;
        while (sub[k] && s[k] && tolower((unsigned char)s[k]) == tolower((unsigned char)sub[k])) k++;
        if (!sub[k]) return true;
    }
    return false;
}

// a hit on part (a bone name; "" the body): the damage done
static float hit(uint32_t c, const char* part, float amount, uint32_t inst) {
    int s = cslot(c);
    if (s < 0) return 0.0f;
    float mult = get_f(c, "Body Multiplier", 1.0f);
    int limb = -1;
    bool head = part[0] && !strcmp(part, get_s(c, "Head"));
    if (head) mult = get_f(c, "Head Multiplier", 3.0f), set_f(c, "Head Hits", get_f(c, "Head Hits", 0.0f) + 1.0f);
    for (int i = 0; i < g_c[s].n && !head && part[0]; i++)
        if (!strcmp(part, g_c[s].name[i])) limb = i;
    if (limb >= 0) {
        if (g_c[s].lost[limb]) return 0.0f; // (nothing there any more)
        mult = get_f(c, "Limb Multiplier", 0.6f);
        g_c[s].hp[limb] -= amount;
        if (g_c[s].hp[limb] <= 0.0f) { // off: the bone hidden; a leg: it crawls
            g_c[s].lost[limb] = true;
            g_api->hide_bone(c, g_c[s].name[limb], true);
            set_f(c, "Limbs Lost", get_f(c, "Limbs Lost", 0.0f) + 1.0f);
            const char* nm = g_c[s].name[limb];
            if (!g_c[s].slowed && (has_ci(nm, "thigh") || has_ci(nm, "leg") || has_ci(nm, "calf") || has_ci(nm, "shin"))) {
                g_c[s].slowed = true;
                g_api->character_speed(c, get_f(c, "Walk Speed", 400.0f) * 0.5f);
            }
            RePluginValue v[2];
            memset(v, 0, sizeof v);
            re_value_set_actor(&v[0], c), g_api->set_string(&v[1], nm);
            g_api->fire_event("On Limb Lost", c, v, 2);
        }
    }
    float done = g_api->apply_damage(c, amount * mult, head ? "Head" : limb >= 0 ? "Limb" : "Body", inst);
    RePluginValue v[3];
    memset(v, 0, sizeof v);
    re_value_set_actor(&v[0], c), g_api->set_string(&v[1], head ? part : limb >= 0 ? part : ""), v[2].v[0] = done;
    g_api->fire_event("On Weak Spot Hit", c, v, 3);
    return done;
}

static void n_part(const RePluginValue* in, RePluginValue* out, void* user) {
    (void)user;
    uint32_t c = re_value_actor(&in[0]);
    RePluginValue v;
    if (!c || !g_api->component_get(c, WS, "Head Multiplier", &v)) return;
    out[0].v[0] = hit(c, re_value_string(&in[1]), in[2].v[0], re_value_actor(&in[3]));
}
static void n_at(const RePluginValue* in, RePluginValue* out, void* user) {
    (void)user;
    uint32_t c = re_value_actor(&in[0]);
    RePluginValue v;
    if (!c || !g_api->component_get(c, WS, "Head Multiplier", &v)) return;
    int s = cslot(c);
    const float* at = in[1].v;
    char best[32] = "";
    float best_d = 45.0f, b[3];
    const char* head = get_s(c, "Head");
    if (head[0] && g_api->bone_location(c, head, b)) {
        float d = sqrtf((b[0] - at[0]) * (b[0] - at[0]) + (b[1] - at[1]) * (b[1] - at[1]) + (b[2] - at[2]) * (b[2] - at[2]));
        if (d < best_d) best_d = d, snprintf(best, sizeof best, "%s", head);
    }
    for (int i = 0; s >= 0 && i < g_c[s].n; i++) {
        if (g_c[s].lost[i] || !g_api->bone_location(c, g_c[s].name[i], b)) continue;
        float d = sqrtf((b[0] - at[0]) * (b[0] - at[0]) + (b[1] - at[1]) * (b[1] - at[1]) + (b[2] - at[2]) * (b[2] - at[2]));
        if (d < best_d) best_d = d, snprintf(best, sizeof best, "%s", g_c[s].name[i]);
    }
    out[0].v[0] = hit(c, best, in[2].v[0], re_value_actor(&in[3]));
    g_api->set_string(&out[1], best);
}
static void n_state(const RePluginValue* in, RePluginValue* out, void* user) {
    (void)user;
    uint32_t c = re_value_actor(&in[0]);
    out[0].v[0] = get_f(c, "Head Hits", 0.0f), out[1].v[0] = get_f(c, "Limbs Lost", 0.0f);
    for (uint32_t i = 0; i < g_nc; i++)
        if (g_c[i].id == c) out[2].v[0] = g_c[i].slowed ? 1.0f : 0.0f;
}

static void on_tick(float dt, bool playing, void* user) {
    (void)user, (void)dt;
    if (!playing) g_nc = 0;
}

RE_PLUGIN_EXPORT int re_plugin_init(const RePluginApi* api) {
    g_api = api;
    if (api->version < 2 || api->size < sizeof(RePluginApi)) return 1;
    const char* me = api->plugin;
    bool ok = api->add_function(me, "Hit Part", "Horror|Weak Spots", "Amount of damage on Target's Part (a bone: its Head, one of its Limbs; empty: the body), by that part's multiplier. Damage: what it took.",
                                "i:actor:Target,i:string:Part,i:float:Amount,i:actor:Instigator,o:float:Damage", false, n_part, NULL);
    ok &= api->add_function(me, "Hit At", "Horror|Weak Spots", "Amount of damage where a shot landed on Target (Location): the part nearest it (head, limbs) within 45 cm, else the body. Damage taken and the Part hit.",
                            "i:actor:Target,i:vector:Location,i:float:Amount,i:actor:Instigator,o:float:Damage,o:string:Part", false, n_at, NULL);
    ok &= api->add_function(me, "Get Weak Spots State", "Horror|Weak Spots", "Target's head hits, limbs lost, and whether a lost leg slowed it.", "i:actor:Target,o:int:Head Hits,o:int:Limbs Lost,o:bool:Crawling", true, n_state, NULL);
    ok &= api->add_event(me, "On Weak Spot Hit", "Horror|Weak Spots", "A part was hit (the part: empty for the body; the damage).", "o:actor:Target,o:string:Part,o:float:Damage");
    ok &= api->add_event(me, "On Limb Lost", "Horror|Weak Spots", "A limb came off.", "o:actor:Target,o:string:Limb");
    ok &= api->add_component(me, WS, "Horror|Weak Spots", "Damage by part: Head (bone) x Head Multiplier, Limbs (bones, by semicolons) x Limb Multiplier, each with Limb Health before it comes off (a leg: half Walk Speed), the rest x Body Multiplier.",
                             "string:Head=head,float:Head Multiplier=3,string:Limbs=upperarm_l;upperarm_r;thigh_l;thigh_r,float:Limb Multiplier=0.6,float:Limb Health=40,float:Body Multiplier=1,float:Walk Speed=400,int:Head Hits=0,int:Limbs Lost=0");
    ok &= api->add_tick(me, on_tick, NULL);
    return ok ? 0 : 2;
}
RE_PLUGIN_EXPORT void re_plugin_shutdown(void) {}
