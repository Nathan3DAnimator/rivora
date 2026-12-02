// FarmFieldStates (S1, notas-dev/plugins-genero.md; API v2): a field's life on the Ground Field (ground_field.h N2:
// each 25 cm cell's stage: raw, plowed, harrowed, seeded, sprouted, growing, ripe, harvested, mulched, weedy):
//  - a component, Crop Field, on an actor (the field: a rectangle Width x Length cm centered on it): its crop grows a
//    stage every Stage Seconds (seeded -> sprouted -> growing -> ripe), a harvested field turns weedy after Weeds After
//    seconds (0: never); On Field Stage Changed when most of it moves on;
//  - nodes: Get Field Progress (the shares worked, seeded, ripe, harvested), Get Field Main Stage, Grow Field, Harvest
//    Area (ripe -> harvested: the cells and the grain by Yield t/ha), Mulch Area (harvested or weedy -> mulched);
//  - a chunk in the progress saves (S1FD): each field's growth clock, by its actor's name.
#include <math.h>
#include <stdint.h>
#include <stdio.h>
#include <string.h>

#include "plugin_api.h"

static const RePluginApi* g_api;
#define COMP "Crop Field"
#define MAXF 64
static const char* const STAGES[10] = { "Raw", "Plowed", "Harrowed", "Seeded", "Sprouted", "Growing", "Ripe", "Harvested", "Mulched", "Weedy" };
#define CELL_M2 0.0625f // (a 25 cm cell)

typedef struct Fld { uint32_t id; char name[64]; float grow_t, weed_t, check_t; int main_stage; } Fld;
static Fld g_f[MAXF];
static uint32_t g_nf;

static Fld* fld(uint32_t id) {
    for (uint32_t i = 0; i < g_nf; i++)
        if (g_f[i].id == id) return &g_f[i];
    if (g_nf >= MAXF || !id) return NULL;
    Fld* f = &g_f[g_nf++];
    memset(f, 0, sizeof *f), f->id = id, f->main_stage = -1;
    snprintf(f->name, sizeof f->name, "%s", g_api->actor_name(id));
    return f;
}
static float comp_f(uint32_t id, const char* field, float fallback) {
    RePluginValue v;
    memset(&v, 0, sizeof v);
    return g_api->component_get(id, COMP, field, &v) ? v.v[0] : fallback;
}
// the field's rectangle (world cm): its corners and its center
static bool rect_of(uint32_t id, float mn[2], float mx[2], float c[3]) {
    if (!g_api->actor_location(id, c)) return false;
    float w = comp_f(id, "Width", 4000.0f) * 0.5f, l = comp_f(id, "Length", 4000.0f) * 0.5f;
    mn[0] = c[0] - w, mn[1] = c[1] - l, mx[0] = c[0] + w, mx[1] = c[1] + l;
    return true;
}
// every cell of the rectangle at stage `from` becomes `to`
static uint32_t step_rect(const float mn[2], const float mx[2], int from, int to) {
    float at[2] = { (mn[0] + mx[0]) * 0.5f, (mn[1] + mx[1]) * 0.5f }, dir[2] = { 1, 0 };
    return g_api->ground_brush(RE_GROUND_STAGE_IF, at, dir, mx[1] - mn[1], mx[0] - mn[0], 1.0f, (float)(from + to * 16));
}
static uint32_t grow(uint32_t id, int steps) {
    float mn[2], mx[2], c[3];
    uint32_t n = 0;
    if (!rect_of(id, mn, mx, c)) return 0;
    for (int s = 0; s < steps; s++) // (the top first: a cell moves one stage a step)
        n += step_rect(mn, mx, RE_STAGE_GROWING, RE_STAGE_RIPE) + step_rect(mn, mx, RE_STAGE_SPROUTED, RE_STAGE_GROWING) +
             step_rect(mn, mx, RE_STAGE_SEEDED, RE_STAGE_SPROUTED);
    return n;
}
static float share(const float mn[2], const float mx[2], uint32_t lo, uint32_t hi) {
    uint32_t total = 0, n = g_api->ground_count_stages(mn, mx, lo, hi, &total);
    return total ? (float)n / (float)total : 0.0f;
}
static int main_stage(uint32_t id) {
    float mn[2], mx[2], c[3];
    if (!rect_of(id, mn, mx, c)) return -1;
    int best = 0;
    uint32_t bn = 0;
    for (uint32_t s = 0; s < 10; s++) {
        uint32_t total = 0, n = g_api->ground_count_stages(mn, mx, s, s, &total);
        if (n > bn) bn = n, best = (int)s;
    }
    return best;
}
// a rotated rectangle's bounds (the counts are over its box)
static void box_of(const float at[3], const float dir[3], float width, float length, float mn[2], float mx[2]) {
    float dl = sqrtf(dir[0] * dir[0] + dir[1] * dir[1]);
    float dx = dl > 1e-4f ? dir[0] / dl : 1.0f, dy = dl > 1e-4f ? dir[1] / dl : 0.0f;
    float ex = fabsf(dx) * length * 0.5f + fabsf(dy) * width * 0.5f, ey = fabsf(dy) * length * 0.5f + fabsf(dx) * width * 0.5f;
    mn[0] = at[0] - ex, mn[1] = at[1] - ey, mx[0] = at[0] + ex, mx[1] = at[1] + ey;
}
static uint32_t area_step(const RePluginValue* in, int from, int to) {
    float mn[2], mx[2];
    box_of(in[0].v, in[1].v, in[2].v[0], in[3].v[0], mn, mx);
    uint32_t t0 = 0, before = g_api->ground_count_stages(mn, mx, (uint32_t)from, (uint32_t)from, &t0);
    float at[2] = { in[0].v[0], in[0].v[1] }, dir[2] = { in[1].v[0], in[1].v[1] };
    g_api->ground_brush(RE_GROUND_STAGE_IF, at, dir, in[2].v[0], in[3].v[0], 1.0f, (float)(from + to * 16));
    uint32_t t1 = 0, after = g_api->ground_count_stages(mn, mx, (uint32_t)from, (uint32_t)from, &t1);
    return before > after ? before - after : 0u;
}

// --- the nodes ---
// Field -> Worked (plowed or more), Seeded (seeded .. ripe), Ripe, Harvested (harvested or mulched): shares 0-1
static void n_progress(const RePluginValue* in, RePluginValue* out, void* u) {
    (void)u;
    float mn[2], mx[2], c[3];
    if (!rect_of(re_value_actor(&in[0]), mn, mx, c)) return;
    out[0].v[0] = share(mn, mx, RE_STAGE_PLOWED, RE_STAGE_MULCHED), out[1].v[0] = share(mn, mx, RE_STAGE_SEEDED, RE_STAGE_RIPE);
    out[2].v[0] = share(mn, mx, RE_STAGE_RIPE, RE_STAGE_RIPE), out[3].v[0] = share(mn, mx, RE_STAGE_HARVESTED, RE_STAGE_MULCHED);
}
static void n_main(const RePluginValue* in, RePluginValue* out, void* u) {
    (void)u;
    int s = main_stage(re_value_actor(&in[0]));
    g_api->set_string(&out[0], s >= 0 ? STAGES[s] : "");
}
static void n_grow(const RePluginValue* in, RePluginValue* out, void* u) {
    (void)u;
    int steps = (int)in[1].v[0];
    out[0].v[0] = (float)grow(re_value_actor(&in[0]), steps < 1 ? 1 : steps > 8 ? 8 : steps);
}
// Location, Direction, Width, Length, Yield (t/ha) -> Cells, Grain (kg)
static void n_harvest(const RePluginValue* in, RePluginValue* out, void* u) {
    (void)u;
    uint32_t n = area_step(in, RE_STAGE_RIPE, RE_STAGE_HARVESTED);
    out[0].v[0] = (float)n, out[1].v[0] = (float)n * CELL_M2 * in[4].v[0] * 0.1f; // (t/ha = 0.1 kg/m2)
}
static void n_mulch(const RePluginValue* in, RePluginValue* out, void* u) {
    (void)u;
    out[0].v[0] = (float)(area_step(in, RE_STAGE_HARVESTED, RE_STAGE_MULCHED) + area_step(in, RE_STAGE_WEEDY, RE_STAGE_MULCHED));
}

// --- each frame: the fields grow ---
static void on_tick(float dt, bool playing, void* user) {
    (void)user;
    if (!playing) {
        g_nf = 0;
        return;
    }
    uint32_t ids[MAXF];
    uint32_t n = g_api->component_actors(COMP, ids, MAXF);
    for (uint32_t i = 0; i < n && i < MAXF; i++) {
        Fld* f = fld(ids[i]);
        if (!f) continue;
        float per = comp_f(ids[i], "Stage Seconds", 60.0f), weeds = comp_f(ids[i], "Weeds After", 0.0f);
        if (comp_f(ids[i], "Grow", 1.0f) != 0.0f && per > 0.0f && (f->grow_t += dt) >= per) f->grow_t = 0.0f, grow(ids[i], 1);
        if (weeds > 0.0f && (f->weed_t += dt) >= weeds) {
            float mn[2], mx[2], c[3];
            f->weed_t = 0.0f;
            if (rect_of(ids[i], mn, mx, c)) step_rect(mn, mx, RE_STAGE_HARVESTED, RE_STAGE_WEEDY);
        }
        if ((f->check_t += dt) >= 1.0f) { // (once a second: the stage most of it is at)
            f->check_t = 0.0f;
            int s = main_stage(ids[i]);
            if (s >= 0 && s != f->main_stage) {
                bool first = f->main_stage < 0;
                f->main_stage = s;
                if (!first) {
                    RePluginValue v[2];
                    memset(v, 0, sizeof v);
                    re_value_set_actor(&v[0], ids[i]);
                    g_api->set_string(&v[1], STAGES[s]);
                    g_api->fire_event("On Field Stage Changed", ids[i], v, 2);
                }
            }
        }
    }
}

// --- the progress saves: each field's clocks by its actor's name ---
static uint32_t save_write(void* buf, uint32_t cap, void* user) {
    (void)user;
    uint32_t at = 4, k = 0;
    for (uint32_t i = 0; i < g_nf && at + 72 <= cap; i++, k++) {
        memcpy((char*)buf + at, g_f[i].name, 64), memcpy((char*)buf + at + 64, &g_f[i].grow_t, 4), memcpy((char*)buf + at + 68, &g_f[i].weed_t, 4);
        at += 72;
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
    uint32_t ids[MAXF], na = g_api->component_actors(COMP, ids, MAXF);
    for (uint32_t i = 0; i < k && 4 + (i + 1) * 72 <= n; i++) {
        const char* rec = (const char*)buf + 4 + i * 72;
        for (uint32_t j = 0; j < na && j < MAXF; j++)
            if (!strncmp(g_api->actor_name(ids[j]), rec, 64)) {
                Fld* f = fld(ids[j]);
                if (f) memcpy(&f->grow_t, rec + 64, 4), memcpy(&f->weed_t, rec + 68, 4);
            }
    }
}

RE_PLUGIN_EXPORT int re_plugin_init(const RePluginApi* api) {
    g_api = api;
    if (api->version < 2 || api->size < sizeof(RePluginApi)) return 1; // (an engine without the farm's API)
    const char* me = api->plugin;
    bool ok = api->add_function(me, "Get Field Progress", "Farm|Fields", "Field's soil (its Crop Field's rectangle): the shares (0-1) Worked (plowed or more), Seeded (seeded to ripe), Ripe and Harvested (harvested or mulched).",
                                "i:actor:Field,o:float:Worked,o:float:Seeded,o:float:Ripe,o:float:Harvested", true, n_progress, NULL);
    ok &= api->add_function(me, "Get Field Main Stage", "Farm|Fields", "The stage most of Field is at (Raw, Plowed, Harrowed, Seeded, Sprouted, Growing, Ripe, Harvested, Mulched, Weedy).", "i:actor:Field,o:string:Stage", true, n_main, NULL);
    ok &= api->add_function(me, "Grow Field", "Farm|Fields", "Field's crop grows Steps stages now (seeded -> sprouted -> growing -> ripe; a sleep, a skipped week). Cells: the ones that moved.",
                            "i:actor:Field,i:int:Steps,o:int:Cells", false, n_grow, NULL);
    ok &= api->add_function(me, "Harvest Area", "Farm|Fields", "The ripe crop in a rectangle (Location its center, Length along Direction, Width across, cm) cut: those cells harvested (stubble). Cells: how many; Grain: the kg by Yield (t/ha).",
                            "i:vector:Location,i:vector:Direction,i:float:Width,i:float:Length,i:float:Yield,o:int:Cells,o:float:Grain", false, n_harvest, NULL);
    ok &= api->add_function(me, "Mulch Area", "Farm|Fields", "The stubble and the weeds in a rectangle (as Harvest Area's) cut down: mulched. Cells: how many.",
                            "i:vector:Location,i:vector:Direction,i:float:Width,i:float:Length,o:int:Cells", false, n_mulch, NULL);
    ok &= api->add_event(me, "On Field Stage Changed", "Farm|Fields", "Most of Field moved on to Stage (it sprouted, it is ripe, it was harvested).", "o:actor:Field,o:string:Stage");
    ok &= api->add_component(me, "Crop Field", "Farm|Fields", "A field on the soil: a rectangle Width x Length (cm) centered on the actor. Its Crop grows a stage every Stage Seconds while Grow; harvested, it turns weedy after Weeds After seconds (0: never).",
                             "float:Width=4000,float:Length=4000,string:Crop=Wheat,float:Stage Seconds=60,bool:Grow=1,float:Weeds After=0");
    ok &= api->add_tick(me, on_tick, NULL);
    ok &= api->add_save_chunk(me, "S1FD", save_write, save_read, NULL);
    return ok ? 0 : 2;
}
RE_PLUGIN_EXPORT void re_plugin_shutdown(void) {}
