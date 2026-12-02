// FarmHarvester (S4, notas-dev/plugins-genero.md; API v2): a harvester's work.
//  - a component, Harvester, on a vehicle with a Bin (its grain tank: N10): its header (Header Width cm, Header Ahead cm
//    in front of the actor) lowered cuts the ripe crop it sweeps (the Ground Field's ripe cells: harvested, stubble), the
//    grain into its tank by the plot's yield (a Crop Plot's Yield, Farm: Crop Types; else Default Yield t/ha) less its
//    Losses (%); the straw it throws out forms a windrow or is chopped behind it; a wet field (moisture over the Field Weather's
//    Harvest Moisture, or rain: Farm: Seasons & Field Weather) is not cut; the tank full, it stops cutting;
//  - its pipe (the Bin's outlet) unloads into a trailer's bin under it, or onto the ground;
//  - nodes: Lower Header, Unload Grain, Get Harvester; events On Tank Full, On Harvest Blocked;
//  - a chunk in the progress saves (S4HV): each harvester's area and grain, by its actor's name.
// Its Content: VH_Harvester (a 6 m header, a 9 m3 tank, its pipe to the left).
#include <math.h>
#include <stdint.h>
#include <stdio.h>
#include <string.h>

#include "plugin_api.h"

static const RePluginApi* g_api;
#define COMP "Harvester"
#define MAXH 16
#define CELL_M2 0.0625f

typedef struct Hv {
    uint32_t id;
    char name[64];
    bool have_last;
    float last[2];          // the header's middle last frame (cm)
    float area_ha, grain_kg, lost_kg;
    float straw_travel;    // how far the rear outlet still has to sweep after the header cuts
    bool full_said, blocked_said;
} Hv;
static Hv g_h[MAXH];
static uint32_t g_nh;

static float get_f(uint32_t id, const char* comp, const char* field, float fb) {
    RePluginValue v;
    memset(&v, 0, sizeof v);
    return g_api->component_get(id, comp, field, &v) ? v.v[0] : fb;
}
static void set_f(uint32_t id, const char* comp, const char* field, float x) {
    RePluginValue v;
    memset(&v, 0, sizeof v);
    v.v[0] = x;
    g_api->component_set(id, comp, field, &v);
}
static Hv* hv(uint32_t id) {
    for (uint32_t i = 0; i < g_nh; i++)
        if (g_h[i].id == id) return &g_h[i];
    if (g_nh >= MAXH || !id) return NULL;
    Hv* h = &g_h[g_nh++];
    memset(h, 0, sizeof *h);
    h->id = id;
    snprintf(h->name, sizeof h->name, "%s", g_api->actor_name(id));
    return h;
}
// the yield (t/ha) where it cuts: the Crop Plot whose rectangle holds the point, else its Default Yield
static float yield_at(uint32_t id, float x, float y) {
    uint32_t plots[64], n = g_api->component_actors("Crop Plot", plots, 64);
    for (uint32_t i = 0; i < n && i < 64; i++) {
        float c[3];
        if (!g_api->actor_location(plots[i], c)) continue;
        float w = get_f(plots[i], "Crop Plot", "Width", 4000.0f) * 0.5f, l = get_f(plots[i], "Crop Plot", "Length", 4000.0f) * 0.5f;
        float yv = get_f(plots[i], "Crop Plot", "Yield", 0.0f);
        if (fabsf(x - c[0]) <= w && fabsf(y - c[1]) <= l && yv > 0.0f) return yv;
    }
    return get_f(id, COMP, "Default Yield", 7.0f);
}
// too wet to cut there: raining on the fields, or the soil wetter than the weather's Harvest Moisture
static bool too_wet(float x, float y) {
    uint32_t wx[1];
    float limit = 0.65f;
    if (g_api->component_actors("Field Weather", wx, 1)) {
        if (get_f(wx[0], "Field Weather", "Raining", 0.0f) != 0.0f) return true;
        limit = get_f(wx[0], "Field Weather", "Harvest Moisture", 0.65f);
    } else return false; // (no field weather: always dry enough)
    float s[8] = { 0 };
    return g_api->ground_sample(x, y, s) && s[2] > limit;
}
static void fire(const char* ev, uint32_t id) {
    RePluginValue v;
    memset(&v, 0, sizeof v);
    re_value_set_actor(&v, id);
    g_api->fire_event(ev, id, &v, 1);
}

// --- the nodes ---
static void n_lower(const RePluginValue* in, RePluginValue* out, void* user) {
    (void)user, (void)out;
    set_f(re_value_actor(&in[0]), COMP, "Header Down", in[1].v[0] != 0.0f ? 1.0f : 0.0f);
}
static void n_unload(const RePluginValue* in, RePluginValue* out, void* user) {
    (void)user, (void)out;
    uint32_t id = re_value_actor(&in[0]);
    g_api->bin_unload(id, in[1].v[0] != 0.0f, get_f(id, COMP, "Unload Rate", 0.0f));
}
static void n_get(const RePluginValue* in, RePluginValue* out, void* user) {
    (void)user;
    uint32_t id = re_value_actor(&in[0]);
    Hv* h = hv(id);
    float b[8] = { 0 };
    g_api->bin_info(id, b);
    out[0].v[0] = b[0], out[1].v[0] = b[2];
    out[2].v[0] = h ? h->area_ha : 0.0f, out[3].v[0] = h ? h->lost_kg : 0.0f;
}

static void on_tick(float dt, bool playing, void* user) {
    (void)user, (void)dt;
    if (!playing) {
        g_nh = 0;
        return;
    }
    uint32_t ids[MAXH], n = g_api->component_actors(COMP, ids, MAXH);
    for (uint32_t i = 0; i < n && i < MAXH; i++) {
        Hv* h = hv(ids[i]);
        float p[3], yaw = 0.0f;
        if (!h || !g_api->actor_location(h->id, p) || !g_api->actor_yaw(h->id, &yaw)) continue;
        float fx = cosf(yaw * 0.0174533f), fy = sinf(yaw * 0.0174533f);
        float ahead = get_f(h->id, COMP, "Header Ahead", 380.0f), width = get_f(h->id, COMP, "Header Width", 600.0f);
        float hx = p[0] + fx * ahead, hy = p[1] + fy * ahead;
        bool down = get_f(h->id, COMP, "Header Down", 0.0f) != 0.0f;
        if (!down || !h->have_last) {
            h->last[0] = hx, h->last[1] = hy, h->have_last = true;
            if (!down) h->straw_travel = 0.0f;
            continue;
        }
        float dx = hx - h->last[0], dy = hy - h->last[1], len = sqrtf(dx * dx + dy * dy);
        if (len < 5.0f) continue; // (a step of at least 5 cm: the brush sweeps it whole)
        h->last[0] = hx, h->last[1] = hy;
        float bin[8] = { 0 };
        g_api->bin_info(h->id, bin);
        if (bin[1] > 0.0f && bin[2] >= 0.995f) { // (the tank full: it cuts no more)
            if (!h->full_said) h->full_said = true, fire("On Tank Full", h->id);
            continue;
        }
        h->full_said = false;
        float mid[2] = { hx - dx * 0.5f, hy - dy * 0.5f }, dir[2] = { fx, fy };
        if (too_wet(mid[0], mid[1])) {
            if (!h->blocked_said) h->blocked_said = true, fire("On Harvest Blocked", h->id);
            continue;
        }
        h->blocked_said = false;
        uint32_t cells = g_api->ground_brush(RE_GROUND_STAGE_IF, mid, dir, width, len + 1.0f, 1.0f, (float)(RE_STAGE_RIPE + RE_STAGE_HARVESTED * 16));
        float offset = ahead + 600.0f;
        if (cells) h->straw_travel = offset;
        else if (dx * fx + dy * fy <= 0.0f) h->straw_travel = 0.0f;
        if (h->straw_travel > 0.0f) {
            float back[2] = { mid[0] - fx * offset, mid[1] - fy * offset };
            bool windrow = get_f(h->id, COMP, "Straw Output", 0.0f) != 0.0f;
            int op = windrow ? RE_GROUND_WINDROW : RE_GROUND_STAGE_IF;
            float value = windrow ? 0.0f : (float)(RE_STAGE_HARVESTED + RE_STAGE_MULCHED * 16);
            g_api->ground_brush(op, back, dir, width / 3.0f, len + 1.0f, 1.0f, value);
            if (!cells) h->straw_travel -= len;
        }
        if (!cells) continue;
        // the grain: the cells' area (ha) times the yield (t/ha), less the losses; into its tank
        float ha = (float)cells * CELL_M2 / 10000.0f, kg = ha * yield_at(h->id, mid[0], mid[1]) * 1000.0f;
        float loss = kg * fminf(fmaxf(get_f(h->id, COMP, "Losses", 2.0f), 0.0f), 100.0f) / 100.0f;
        float took = g_api->bin_add(h->id, RE_CARGO_GRAIN, kg - loss, NULL);
        h->area_ha += ha, h->grain_kg += took, h->lost_kg += loss + (kg - loss - took);
    }
}

// --- the progress saves: each harvester's area and grain by its actor's name ---
static uint32_t save_write(void* buf, uint32_t cap, void* user) {
    (void)user;
    uint32_t at = 4, k = 0;
    for (uint32_t i = 0; i < g_nh && at + 76 <= cap; i++, k++) {
        memcpy((char*)buf + at, g_h[i].name, 64);
        memcpy((char*)buf + at + 64, &g_h[i].area_ha, 4), memcpy((char*)buf + at + 68, &g_h[i].grain_kg, 4), memcpy((char*)buf + at + 72, &g_h[i].lost_kg, 4);
        at += 76;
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
    uint32_t ids[MAXH], na = g_api->component_actors(COMP, ids, MAXH);
    for (uint32_t i = 0; i < k && 4 + (i + 1) * 76 <= n; i++) {
        const char* rec = (const char*)buf + 4 + i * 76;
        for (uint32_t j = 0; j < na && j < MAXH; j++)
            if (!strncmp(g_api->actor_name(ids[j]), rec, 64)) {
                Hv* h = hv(ids[j]);
                if (h) memcpy(&h->area_ha, rec + 64, 4), memcpy(&h->grain_kg, rec + 68, 4), memcpy(&h->lost_kg, rec + 72, 4);
            }
    }
}

RE_PLUGIN_EXPORT int re_plugin_init(const RePluginApi* api) {
    g_api = api;
    if (api->version < 2 || api->size < sizeof(RePluginApi)) return 1; // (an engine without the bins)
    const char* me = api->plugin;
    bool ok = api->add_function(me, "Lower Header", "Farm|Harvester", "Harvester's header down (it cuts the ripe crop it sweeps) or up (driving to the field).", "i:actor:Harvester,i:bool:Down", false, n_lower, NULL);
    ok &= api->add_function(me, "Unload Grain", "Farm|Harvester", "Harvester's pipe on (its grain into the trailer under it, or onto the ground) or off.", "i:actor:Harvester,i:bool:On", false, n_unload, NULL);
    ok &= api->add_function(me, "Get Harvester", "Farm|Harvester", "Harvester's Grain in its tank (kg), its Fill (0-1), the Area it cut (ha) and the grain Lost (kg).",
                            "i:actor:Harvester,o:float:Grain,o:float:Fill,o:float:Area,o:float:Lost", true, n_get, NULL);
    ok &= api->add_event(me, "On Tank Full", "Farm|Harvester", "Harvester's tank is full: it cuts no more until it unloads.", "o:actor:Harvester");
    ok &= api->add_event(me, "On Harvest Blocked", "Farm|Harvester", "The field under Harvester's header is too wet to cut (rain, a soaked soil).", "o:actor:Harvester");
    ok &= api->add_component(me, COMP, "Farm|Harvester",
                             "A harvester (a vehicle with a Bin: its grain tank): its header (Header Width cm, Header Ahead cm in front) lowered cuts the ripe crop by the plot's yield (or Default Yield t/ha) less its Losses (%); the straw lies behind; Unload Rate (kg/s, 0: the bin's).",
                             "float:Header Width=600,float:Header Ahead=380,bool:Header Down=0,float:Losses=2,float:Default Yield=7,float:Unload Rate=0,bool:Straw Output=0");
    ok &= api->add_tick(me, on_tick, NULL);
    ok &= api->add_save_chunk(me, "S4HV", save_write, save_read, NULL);
    return ok ? 0 : 2;
}
RE_PLUGIN_EXPORT void re_plugin_shutdown(void) {}
