// FarmCropTypes (S2, notas-dev/plugins-genero.md; API v2): the crops as data, growing by the calendar's days.
//  - its Content/Crops.txt: each crop's look (the GPU's crops: crop.glsl), its days to sprout, grow and ripen, its yield
//    (t/ha), the seasons it may be sown in, whether frost spares it (Seasons & Field Weather reads Frost Hardy);
//  - a component, Crop Plot: a field (a rectangle Width x Length cm centered on its actor), its Crop and the day it was
//    sown (the calendar's days: N13); while sown, its cells move on seeded -> sprouted -> growing -> ripe as the days pass
//    (a time skip, sleeping: the stages it reached, at once); its Yield (t/ha) the harvesters read, Frost Hardy the field weather's frost;
//  - nodes: Sow Crop (in its season, on prepared soil: the cells seeded, the crop's kind written), Get Crop Plot, Get Crop
//    Type, Set Crop Edge (N29: a look's field edge); event On Crop Stage (the plot reached a stage);
//  - a chunk in the progress saves (S2CP): each plot's day sown and stage, by its actor's name.
#include <math.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include "plugin_api.h"

static const RePluginApi* g_api;
#define COMP "Crop Plot"
#define MAXP 64
#define MAXC 32
static const char* const STAGES[10] = { "Raw", "Plowed", "Harrowed", "Seeded", "Sprouted", "Growing", "Ripe", "Harvested", "Mulched", "Weedy" };

typedef struct Crop { char name[32]; int look; float d_sprout, d_grow, d_ripe, yield; uint32_t seasons; int hardy; } Crop;
static Crop g_c[MAXC];
static uint32_t g_nc;
typedef struct Plot { uint32_t id; char name[64]; int stage; float check_t; } Plot; // stage: the one its days reached (3..6)
static Plot g_p[MAXP];
static uint32_t g_np;

static float get_f(uint32_t id, const char* field, float fb) {
    RePluginValue v;
    memset(&v, 0, sizeof v);
    return g_api->component_get(id, COMP, field, &v) ? v.v[0] : fb;
}
static void set_f(uint32_t id, const char* field, float x) {
    RePluginValue v;
    memset(&v, 0, sizeof v);
    v.v[0] = x;
    g_api->component_set(id, COMP, field, &v);
}
static void get_s(uint32_t id, const char* field, char* out, size_t cap) {
    RePluginValue v;
    memset(&v, 0, sizeof v);
    snprintf(out, cap, "%s", g_api->component_get(id, COMP, field, &v) ? re_value_string(&v) : "");
}
static bool ci_eq(const char* a, const char* b) {
    for (; *a && *b; a++, b++)
        if ((*a | 32) != (*b | 32)) return false;
    return *a == *b;
}
static const Crop* crop(const char* name) {
    for (uint32_t i = 0; i < g_nc; i++)
        if (ci_eq(g_c[i].name, name)) return &g_c[i];
    return NULL;
}
static void load_crops(void) {
    char p[1024];
    snprintf(p, sizeof p, "%s/Crops.txt", g_api->content_dir(g_api->plugin));
    FILE* f = fopen(p, "rb");
    g_nc = 0;
    if (f) {
        char line[256];
        while (g_nc < MAXC && fgets(line, sizeof line, f)) {
            if (line[0] == '#' || line[0] == '\n' || line[0] == '\r') continue;
            Crop c;
            char seasons[16];
            memset(&c, 0, sizeof c);
            if (sscanf(line, "%31s %d %f %f %f %f %15s %d", c.name, &c.look, &c.d_sprout, &c.d_grow, &c.d_ripe, &c.yield, seasons, &c.hardy) != 8) continue;
            for (const char* s = seasons; *s; s++)
                c.seasons |= *s == 'S' ? 1u : *s == 'U' ? 2u : *s == 'A' ? 4u : *s == 'W' ? 8u : 0u;
            g_c[g_nc++] = c;
        }
        fclose(f);
    }
    if (!g_nc) { // (no file: wheat as it ships)
        Crop w = { "Wheat", 0, 3, 12, 10, 7.5f, 1u | 4u, 1 };
        g_c[g_nc++] = w;
    }
}
static Plot* plot(uint32_t id) {
    for (uint32_t i = 0; i < g_np; i++)
        if (g_p[i].id == id) return &g_p[i];
    if (g_np >= MAXP || !id) return NULL;
    Plot* p = &g_p[g_np++];
    memset(p, 0, sizeof *p);
    p->id = id, p->stage = -1;
    snprintf(p->name, sizeof p->name, "%s", g_api->actor_name(id));
    return p;
}
static void rect(uint32_t id, float at[2], float* w, float* l) {
    float c[3] = { 0, 0, 0 };
    g_api->actor_location(id, c);
    at[0] = c[0], at[1] = c[1];
    *w = get_f(id, "Width", 4000.0f), *l = get_f(id, "Length", 4000.0f);
}
static uint32_t brush(uint32_t id, int op, float value) {
    float at[2], w, l, dir[2] = { 1, 0 };
    rect(id, at, &w, &l);
    return g_api->ground_brush(op, at, dir, w, l, 1.0f, value);
}
// the stage the days since sowing reach (3 seeded .. 6 ripe)
static int stage_for(const Crop* c, float days) {
    return days >= c->d_sprout + c->d_grow + c->d_ripe ? 6 : days >= c->d_sprout + c->d_grow ? 5 : days >= c->d_sprout ? 4 : 3;
}
static float calendar_days(void) {
    float cal[8] = { 0 };
    g_api->calendar_get(cal);
    return cal[7];
}

// --- the nodes ---
static void n_sow(const RePluginValue* in, RePluginValue* out, void* user) {
    (void)user;
    uint32_t id = re_value_actor(&in[0]);
    const Crop* c = crop(re_value_string(&in[1]));
    Plot* p = plot(id);
    if (!c || !p) return;
    float cal[8] = { 0 };
    g_api->calendar_get(cal);
    bool season = (c->seasons >> (uint32_t)cal[1] & 1u) != 0;
    out[1].v[0] = season ? 1.0f : 0.0f;
    if (!season) return; // (out of its window: nothing sown)
    uint32_t n = brush(id, RE_GROUND_SEED, 0.0f);
    if (!n) return; // (no prepared soil there)
    brush(id, RE_GROUND_SET_KIND, (float)c->look);
    RePluginValue s;
    memset(&s, 0, sizeof s);
    g_api->set_string(&s, c->name);
    g_api->component_set(id, COMP, "Crop", &s);
    set_f(id, "Sown Day", cal[7]), set_f(id, "Yield", c->yield), set_f(id, "Frost Hardy", c->hardy ? 1.0f : 0.0f);
    p->stage = 3;
    out[0].v[0] = (float)n;
}
static void n_plot(const RePluginValue* in, RePluginValue* out, void* user) {
    (void)user;
    uint32_t id = re_value_actor(&in[0]);
    char name[64];
    get_s(id, "Crop", name, sizeof name);
    const Crop* c = crop(name);
    float sown = get_f(id, "Sown Day", -1.0f);
    Plot* p = plot(id);
    g_api->set_string(&out[0], name);
    out[1].v[0] = sown >= 0.0f ? calendar_days() - sown : 0.0f;
    g_api->set_string(&out[2], p && p->stage >= 0 ? STAGES[p->stage] : "Raw");
    out[3].v[0] = c && sown >= 0.0f ? fmaxf(c->d_sprout + c->d_grow + c->d_ripe - out[1].v[0], 0.0f) : 0.0f;
}
static void n_type(const RePluginValue* in, RePluginValue* out, void* user) {
    (void)user;
    const Crop* c = crop(re_value_string(&in[0]));
    if (!c) return;
    out[0].v[0] = c->d_sprout + c->d_grow + c->d_ripe, out[1].v[0] = c->yield, out[2].v[0] = (float)c->seasons, out[3].v[0] = (float)c->hardy;
}

static void n_edge(const RePluginValue* in, RePluginValue* out, void* user) {
    (void)user;
    const Crop* c = crop(re_value_string(&in[0]));
    if (!c) return;
    float e[6] = { in[1].v[0], in[2].v[0], in[3].v[0], in[4].v[0], in[5].v[0], in[6].v[0] };
    out[0].v[0] = g_api->crop_edge_set(c->look, e, -1) ? 1.0f : 0.0f;
}

// --- the days: each sown plot's cells move on to the stage its days reached ---
static void on_tick(float dt, bool playing, void* user) {
    (void)user;
    if (!playing) {
        g_np = 0;
        return;
    }
    uint32_t ids[MAXP], n = g_api->component_actors(COMP, ids, MAXP);
    float now = calendar_days();
    for (uint32_t i = 0; i < n && i < MAXP; i++) {
        Plot* p = plot(ids[i]);
        if (!p) continue;
        float sown = get_f(p->id, "Sown Day", -1.0f);
        if (sown < 0.0f) continue;
        if ((p->check_t += dt) < 0.25f && p->stage >= 0) continue; // (four times a second: the days move slowly)
        p->check_t = 0.0f;
        char name[64];
        get_s(p->id, "Crop", name, sizeof name);
        const Crop* c = crop(name);
        if (!c) continue;
        if (p->stage < 3) p->stage = 3;
        int want = stage_for(c, now - sown);
        while (p->stage < want) { // (a stage at a time: skipped days reach several)
            brush(p->id, RE_GROUND_STAGE_IF, (float)(p->stage + (p->stage + 1) * 16));
            p->stage++;
            RePluginValue v[2];
            memset(v, 0, sizeof v);
            re_value_set_actor(&v[0], p->id);
            g_api->set_string(&v[1], STAGES[p->stage]);
            g_api->fire_event("On Crop Stage", p->id, v, 2);
        }
    }
}

// --- the progress saves: each plot's stage by its actor's name (its day sown is its component's) ---
static uint32_t save_write(void* buf, uint32_t cap, void* user) {
    (void)user;
    uint32_t at = 4, k = 0;
    for (uint32_t i = 0; i < g_np && at + 68 <= cap; i++, k++) {
        memcpy((char*)buf + at, g_p[i].name, 64);
        int32_t st = g_p[i].stage;
        memcpy((char*)buf + at + 64, &st, 4);
        at += 68;
    }
    if (cap < 4 || !k) return 0;
    memcpy(buf, &k, 4);
    return at;
}
static void save_read(const void* buf, uint32_t n, void* user) {
    (void)user;
    if (n < 4) return;
    uint32_t k;
    memcpy(&k, buf, 4);
    uint32_t ids[MAXP], na = g_api->component_actors(COMP, ids, MAXP);
    for (uint32_t i = 0; i < k && 4 + (i + 1) * 68 <= n; i++) {
        const char* rec = (const char*)buf + 4 + i * 68;
        for (uint32_t j = 0; j < na && j < MAXP; j++)
            if (!strncmp(g_api->actor_name(ids[j]), rec, 64)) {
                Plot* p = plot(ids[j]);
                int32_t st;
                memcpy(&st, rec + 64, 4);
                if (p) p->stage = st;
            }
    }
}

RE_PLUGIN_EXPORT int re_plugin_init(const RePluginApi* api) {
    g_api = api;
    if (api->version < 2 || api->size < sizeof(RePluginApi)) return 1; // (an engine without the calendar)
    load_crops();
    const char* me = api->plugin;
    bool ok = api->add_function(me, "Sow Crop", "Farm|Crops",
                                "Plot (a Crop Plot) sown with Crop (Crops.txt: Wheat, Barley, Corn, Canola, Grass) where the soil is plowed or harrowed, if this season is one of its sowing seasons. Cells: the cells sown (0: none); In Season: the season allows it.",
                                "i:actor:Plot,i:string:Crop,o:int:Cells,o:bool:In Season", false, n_sow, NULL);
    ok &= api->add_function(me, "Get Crop Plot", "Farm|Crops", "Plot's Crop, the Days it has grown since sown, the Stage its days reached and the Days to Ripe left.",
                            "i:actor:Plot,o:string:Crop,o:float:Days,o:string:Stage,o:float:Days to Ripe", true, n_plot, NULL);
    ok &= api->add_function(me, "Get Crop Type", "Farm|Crops", "Crop's data (Crops.txt): its Days to Ripe from sowing, Yield (t/ha), Seasons (bits: 1 spring, 2 summer, 4 autumn, 8 winter) and Frost Hardy.",
                            "i:string:Crop,o:float:Days to Ripe,o:float:Yield,o:int:Seasons,o:bool:Frost Hardy", true, n_type, NULL);
    ok &= api->add_function(me, "Set Crop Edge", "Farm|Crops",
                            "Edge of the fields of Crop's look (not saved). Width cm (0 off, to 300), Sparse 0-1, Height 0.1-1 and Weeds 0-1 at the outline, Jag cm, Jag Scale cm (50-2000). Fill all; engine's: 120, .55, .55, .25, 45, 220.",
                            "i:string:Crop,i:float:Width,i:float:Sparse,i:float:Height,i:float:Weeds,i:float:Jag,i:float:Jag Scale,o:bool:Set", false, n_edge, NULL);
    ok &= api->add_event(me, "On Crop Stage", "Farm|Crops", "Plot's crop reached Stage (Sprouted, Growing, Ripe) by the days.", "o:actor:Plot,o:string:Stage");
    ok &= api->add_component(me, COMP, "Farm|Crops",
                             "A field for a crop: a rectangle Width x Length (cm) centered on the actor. Sown (Sow Crop: its Crop, its Sown Day on the calendar), it grows by the days; Yield (t/ha) is its crop's, for the harvesters.",
                             "float:Width=4000,float:Length=4000,string:Crop=Wheat,float:Sown Day=-1,float:Yield=0,bool:Frost Hardy=1");
    ok &= api->add_tick(me, on_tick, NULL);
    ok &= api->add_save_chunk(me, "S2CP", save_write, save_read, NULL);
    return ok ? 0 : 2;
}
RE_PLUGIN_EXPORT void re_plugin_shutdown(void) {}
