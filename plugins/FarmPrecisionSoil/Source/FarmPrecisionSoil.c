// FarmPrecisionSoil (S28, notas-dev/plugins-genero.md; API v2 + N2): the soil cell by cell: pH, nitrogen, the yield map.
//  - a component, Precision Field (a field's middle): a grid of Cell cm over Size cm (up to 64 x 64): each cell its pH and
//    its nitrogen (kg/ha), from pH Base and N Base with patches of Variation (by Seed: the same field each time);
//  - its harvest is watched in the Ground Field: a cell turning harvested (from ripe) yields Base Yield t/ha times its pH's
//    factor (best at 6.5) and its nitrogen's (full from 140 kg/ha), into the yield map, and its crop takes N Uptake kg/ha;
//  - Apply Lime raises the pH, Apply Nitrogen the nitrogen, in a radius (a spreader, a sprayer); Sample Soil reads a
//    cell; Get Yield Stats the map's mean, best and worst and the cells harvested;
//  - the grids are saved with the progress (only what changed from the field's start: the plugin's delta);
//  - nodes: Sample Soil, Apply Lime, Apply Nitrogen, Get Yield Stats; event On Yield Recorded.
#include <math.h>
#include <stdint.h>
#include <string.h>

#include "plugin_api.h"

static const RePluginApi* g_api;
#define PF "Precision Field"
#define MAXF 4
#define G 64

static float get_f(uint32_t id, const char* field, float fallback) {
    RePluginValue v;
    memset(&v, 0, sizeof v);
    return g_api->component_get(id, PF, field, &v) ? v.v[0] : fallback;
}
static bool has(uint32_t id) {
    RePluginValue v;
    return id && g_api->component_get(id, PF, "Cell", &v);
}

typedef struct Grid { float ph[G * G], n[G * G], yield[G * G]; uint8_t stage[G * G]; } Grid;
static struct { uint32_t id; int side; float cell, x0, y0; uint32_t scan; bool made; Grid g; } g_f[MAXF];
static uint32_t g_nf;

static float noise(uint32_t seed, float x, float y) { // a few soft patches: value noise on a 6-cell lattice
    int ix = (int)floorf(x / 6.0f), iy = (int)floorf(y / 6.0f);
    float fx = x / 6.0f - (float)ix, fy = y / 6.0f - (float)iy;
    float v[4];
    for (int k = 0; k < 4; k++) {
        uint32_t h = seed ^ ((uint32_t)(ix + (k & 1)) * 73856093u) ^ ((uint32_t)(iy + (k >> 1)) * 19349663u);
        h ^= h >> 13, h *= 0x5bd1e995u, h ^= h >> 15;
        v[k] = (float)(h & 0xFFFF) / 65535.0f * 2.0f - 1.0f;
    }
    fx = fx * fx * (3.0f - 2.0f * fx), fy = fy * fy * (3.0f - 2.0f * fy);
    return (v[0] + (v[1] - v[0]) * fx) + ((v[2] + (v[3] - v[2]) * fx) - (v[0] + (v[1] - v[0]) * fx)) * fy;
}
static void base_of(uint32_t f, int side, Grid* g) {
    uint32_t seed = (uint32_t)get_f(f, "Seed", 7.0f) * 2654435761u + 1u;
    float ph = get_f(f, "pH Base", 6.0f), nb = get_f(f, "N Base", 80.0f), var = get_f(f, "Variation", 0.3f);
    for (int y = 0; y < side; y++)
        for (int x = 0; x < side; x++) {
            g->ph[y * G + x] = ph * (1.0f + var * 0.25f * noise(seed, (float)x, (float)y));
            g->n[y * G + x] = fmaxf(nb * (1.0f + var * noise(seed ^ 0x9E3779B9u, (float)x, (float)y)), 0.0f);
            g->yield[y * G + x] = 0.0f, g->stage[y * G + x] = 0xFF;
        }
}
static int fslot(uint32_t f) {
    for (uint32_t i = 0; i < g_nf; i++)
        if (g_f[i].id == f) return (int)i;
    float at[3];
    if (g_nf >= MAXF || !has(f) || !g_api->actor_location(f, at)) return -1;
    int s = (int)g_nf++;
    float size = get_f(f, "Size", 4000.0f), cell = fmaxf(get_f(f, "Cell", 200.0f), 25.0f);
    int side = (int)(size / cell);
    if (side > G) side = G, cell = size / (float)G;
    if (side < 1) side = 1;
    g_f[s].id = f, g_f[s].side = side, g_f[s].cell = cell, g_f[s].x0 = at[0] - size * 0.5f, g_f[s].y0 = at[1] - size * 0.5f, g_f[s].scan = 0;
    base_of(f, side, &g_f[s].g);
    g_f[s].made = true;
    return s;
}
static int cell_at(int s, const float p[3]) {
    int x = (int)((p[0] - g_f[s].x0) / g_f[s].cell), y = (int)((p[1] - g_f[s].y0) / g_f[s].cell);
    return x < 0 || y < 0 || x >= g_f[s].side || y >= g_f[s].side ? -1 : y * G + x;
}
static float factor_ph(float ph) { return fminf(fmaxf(1.0f - fabsf(ph - 6.5f) * 0.35f, 0.2f), 1.0f); }
static float factor_n(float n) { return 0.4f + 0.6f * fminf(n / 140.0f, 1.0f); }

static void n_sample(const RePluginValue* in, RePluginValue* out, void* user) {
    (void)user;
    int s = fslot(re_value_actor(&in[0]));
    int c = s >= 0 ? cell_at(s, in[1].v) : -1;
    if (c < 0) return;
    out[0].v[0] = g_f[s].g.ph[c], out[1].v[0] = g_f[s].g.n[c], out[2].v[0] = g_f[s].g.yield[c];
    out[3].v[0] = 8.0f * factor_ph(g_f[s].g.ph[c]) * factor_n(g_f[s].g.n[c]); // (what it would yield now at the default base)
}
static void apply(const RePluginValue* in, RePluginValue* out, bool lime) {
    int s = fslot(re_value_actor(&in[0]));
    if (s < 0) return;
    float r = in[2].v[0], amt = in[3].v[0];
    int changed = 0;
    for (int y = 0; y < g_f[s].side; y++)
        for (int x = 0; x < g_f[s].side; x++) {
            float cx = g_f[s].x0 + ((float)x + 0.5f) * g_f[s].cell, cy = g_f[s].y0 + ((float)y + 0.5f) * g_f[s].cell;
            if ((cx - in[1].v[0]) * (cx - in[1].v[0]) + (cy - in[1].v[1]) * (cy - in[1].v[1]) > r * r) continue;
            int c = y * G + x;
            if (lime) g_f[s].g.ph[c] = fminf(g_f[s].g.ph[c] + amt * 0.25f, 8.0f); // (a tonne a hectare: +0.25 pH)
            else g_f[s].g.n[c] = fminf(g_f[s].g.n[c] + amt, 300.0f);
            changed++;
        }
    out[0].v[0] = (float)changed;
}
static void n_lime(const RePluginValue* in, RePluginValue* out, void* user) { (void)user, apply(in, out, true); }
static void n_nitro(const RePluginValue* in, RePluginValue* out, void* user) { (void)user, apply(in, out, false); }
static void n_stats(const RePluginValue* in, RePluginValue* out, void* user) {
    (void)user;
    int s = fslot(re_value_actor(&in[0]));
    if (s < 0) return;
    float sum = 0.0f, mx = 0.0f, mn = 1e9f;
    int k = 0;
    for (int y = 0; y < g_f[s].side; y++)
        for (int x = 0; x < g_f[s].side; x++) {
            float v = g_f[s].g.yield[y * G + x];
            if (v <= 0.0f) continue;
            sum += v, mx = fmaxf(mx, v), mn = fminf(mn, v), k++;
        }
    out[0].v[0] = k ? sum / (float)k : 0.0f, out[1].v[0] = mx, out[2].v[0] = k ? mn : 0.0f, out[3].v[0] = (float)k;
}

// the harvest watched: a few hundred cells a frame read from the Ground Field (each cell's middle)
static void on_tick(float dt, bool playing, void* user) {
    (void)user, (void)dt;
    if (!playing) {
        g_nf = 0;
        return;
    }
    uint32_t fs[MAXF], n = g_api->component_actors(PF, fs, MAXF);
    for (uint32_t i = 0; i < n && i < MAXF; i++) {
        int s = fslot(fs[i]);
        if (s < 0) continue;
        int total = g_f[s].side * g_f[s].side;
        float base = get_f(fs[i], "Base Yield", 8.0f), up = get_f(fs[i], "N Uptake", 60.0f);
        for (int k = 0; k < 256 && k < total; k++) {
            int idx = (int)(g_f[s].scan++ % (uint32_t)total), x = idx % g_f[s].side, y = idx / g_f[s].side, c = y * G + x;
            float o[8];
            if (!g_api->ground_sample(g_f[s].x0 + ((float)x + 0.5f) * g_f[s].cell, g_f[s].y0 + ((float)y + 0.5f) * g_f[s].cell, o)) continue;
            uint8_t st = (uint8_t)o[5], was = g_f[s].g.stage[c];
            g_f[s].g.stage[c] = st;
            if (st != RE_STAGE_HARVESTED || (was != RE_STAGE_GROWING && was != RE_STAGE_RIPE)) continue; // (a crop cut: from growing or ripe)
            float yv = base * factor_ph(g_f[s].g.ph[c]) * factor_n(g_f[s].g.n[c]);
            g_f[s].g.yield[c] = yv, g_f[s].g.n[c] = fmaxf(g_f[s].g.n[c] - up, 0.0f);
            RePluginValue v[3];
            memset(v, 0, sizeof v);
            re_value_set_actor(&v[0], fs[i]), v[1].v[0] = yv, v[2].v[0] = (float)c;
            g_api->fire_event("On Yield Recorded", fs[i], v, 3);
        }
    }
}

// the saves: each field's grids as what changed from its start (the plugin API's delta)
static uint32_t save_write(void* buf, uint32_t cap, void* user) {
    (void)user;
    static Grid base;
    uint8_t* b = buf;
    uint32_t at = 4, nf = 0;
    for (uint32_t i = 0; i < g_nf && at + 12 < cap; i++) {
        base_of(g_f[i].id, g_f[i].side, &base);
        memcpy(base.stage, g_f[i].g.stage, sizeof base.stage); // (the stages: not saved, read again from the Ground Field)
        uint32_t n = g_api->delta_write(&base, &g_f[i].g, sizeof(Grid), b + at + 8, cap - at - 8);
        if (!n) break;
        memcpy(b + at, &g_f[i].id, 4), memcpy(b + at + 4, &n, 4), at += 8 + n, nf++;
    }
    memcpy(b, &nf, 4);
    return nf ? at : 0;
}
static void save_read(const void* buf, uint32_t len, void* user) {
    (void)user;
    const uint8_t* b = buf;
    uint32_t nf = 0, at = 4;
    if (len < 4) return;
    memcpy(&nf, b, 4);
    for (uint32_t i = 0; i < nf && at + 8 <= len; i++) {
        uint32_t id, n;
        memcpy(&id, b + at, 4), memcpy(&n, b + at + 4, 4);
        int s = fslot(id);
        if (s >= 0 && at + 8 + n <= len) {
            base_of(id, g_f[s].side, &g_f[s].g);
            g_api->delta_apply(&g_f[s].g, sizeof(Grid), b + at + 8, n);
        }
        at += 8 + n;
    }
}

RE_PLUGIN_EXPORT int re_plugin_init(const RePluginApi* api) {
    g_api = api;
    if (api->version < 2 || api->size < sizeof(RePluginApi)) return 1;
    const char* me = api->plugin;
    bool ok = api->add_function(me, "Sample Soil", "Farm|Precision Soil", "Field's cell at Location: its pH, its nitrogen (kg/ha), the yield it gave (t/ha) and the yield it would give now.",
                                "i:actor:Field,i:vector:Location,o:float:pH,o:float:Nitrogen,o:float:Yield,o:float:Potential", true, n_sample, NULL);
    ok &= api->add_function(me, "Apply Lime", "Farm|Precision Soil", "Lime (t/ha) on Field within Radius of Location: the pH up 0.25 a tonne. Cells: how many.",
                            "i:actor:Field,i:vector:Location,i:float:Radius,i:float:Tonnes,o:int:Cells", false, n_lime, NULL);
    ok &= api->add_function(me, "Apply Nitrogen", "Farm|Precision Soil", "Nitrogen (kg/ha) on Field within Radius of Location. Cells: how many.",
                            "i:actor:Field,i:vector:Location,i:float:Radius,i:float:Kg,o:int:Cells", false, n_nitro, NULL);
    ok &= api->add_function(me, "Get Yield Stats", "Farm|Precision Soil", "Field's yield map: the mean, best and worst yields (t/ha) and the cells harvested.",
                            "i:actor:Field,o:float:Mean,o:float:Best,o:float:Worst,o:int:Cells", true, n_stats, NULL);
    ok &= api->add_event(me, "On Yield Recorded", "Farm|Precision Soil", "A cell was harvested (its yield, t/ha, and its index).", "o:actor:Field,o:float:Yield,o:float:Cell");
    ok &= api->add_component(me, PF, "Farm|Precision Soil", "Precision farming on a field: a grid of Cell cm over Size cm, each cell's pH and nitrogen (from pH Base, N Base, Variation, Seed); its harvest's yield (Base Yield t/ha) mapped.",
                             "float:Size=4000,float:Cell=200,float:pH Base=6,float:N Base=80,float:Variation=0.3,int:Seed=7,float:Base Yield=8,float:N Uptake=60");
    ok &= api->add_save_chunk(me, "PSOL", save_write, save_read, NULL);
    ok &= api->add_tick(me, on_tick, NULL);
    return ok ? 0 : 2;
}
RE_PLUGIN_EXPORT void re_plugin_shutdown(void) {}
