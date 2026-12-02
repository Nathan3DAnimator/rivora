// (2026-11-26, lote 3) The particles' events, User Parameters and scalability tests (--particle-test events|params|
// scalability; ctest particle_events, particle_params, particle_scalability). Systems made through the API, played in
// the editor's view, the GPU's counts read back per emitter (particles_inst), the simulation's GPU time from the pass
// timing ("particulas"). notas-dev/particulas.md "Eventos, sub-emissores, parâmetros e escalabilidade".
#include <math.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include "bp_internal.h"
#include "components.h"
#include "content.h"
#include "editor.h"
#include "particles.h"
#include "particles_lote3_test.h"
#include "platform.h"
#include "platform_files.h"
#include "render_gpu.h"
#include "vkctx.h"

static int g_mode, g_phase, g_frames, g_fail;
static bool g_done;
static Entity g_a, g_b;
static uint32_t g_ha, g_hb;
static double g_gpu_sum;
static uint32_t g_gpu_n;
#define TFAIL(...) (printf("[RealEngine] FAIL: particle-test: " __VA_ARGS__), printf("\n"), g_fail++)

static void chk(bool ok, const char* what, double got, double want) {
    printf("[RealEngine] particle-test: %-50s %10.2f (expected %.2f) %s\n", what, got, want, ok ? "ok" : "FAIL");
    if (!ok) g_fail++;
}

static ParticleSystemAsset* make_system(const char* name) {
    char nm[64];
    snprintf(nm, sizeof nm, "%s%u", name, (unsigned)(re_time_seconds() * 1000.0) % 100000u);
    uint32_t h = ps_create("/Content/ParticleTest", nm, PST_EMPTY);
    ParticleSystemAsset* a = h ? ps_find_hash(h) : NULL;
    if (!a) return TFAIL("the system %s", nm), NULL;
    a->nemitters = 0, a->nparams = 0;
    return a;
}
static PsEmitter* add_emitter(ParticleSystemAsset* a, const char* name, uint32_t seed) {
    PsEmitter* e = &a->e[a->nemitters++];
    memset(e, 0, sizeof *e);
    snprintf(e->name, sizeof e->name, "%s", name);
    e->on = 1, e->seed = seed;
    return e;
}
static PsModule* mod(PsEmitter* e, int kind, const float* p, int n) {
    PsModule* m = ps_add_module(e, kind);
    for (int i = 0; m && i < n; i++) m->p[i] = p[i];
    return m;
}
static uint32_t drawn(Entity e, uint32_t k) {
    uint32_t d = 0;
    particles_inst(e, k, NULL, &d);
    return d;
}
static float clock_of(Entity e, uint32_t k) {
    float t = -1.0f;
    particles_inst(e, k, &t, NULL);
    return t;
}
static double gpu_ms(void) { // the simulation's pass this frame
    const GpuPassStat* st;
    uint32_t n = vkctx_pass_stats(&st, NULL);
    for (uint32_t i = 0; i < n; i++)
        if (!strcmp(st[i].name, "particulas")) return st[i].last_ms;
    return 0.0;
}
static void sample_gpu(void) {
    double m = gpu_ms();
    if (m > 0.0) g_gpu_sum += m, g_gpu_n++;
}
static void view(Editor* ed, float x, float y, float z) { ed->cam.pos[0] = x, ed->cam.pos[1] = y, ed->cam.pos[2] = z, ed->cam.yaw = 0, ed->cam.pitch = 0; }

// ===================================================================== events
// A: 100 born at once, 0.5 s. B: 4 per death of A (Receive Event, Death), 3 s. C: a Sub Emitter of A, 3 along each life.
// D: 50 falling onto the ground (bounce); E: 2 per collision of D. After A's life: A 0, B 400, C 300; E 100.
// Then PS_Reuse (100 born at t = 0, still; 100 at 1000 cm/s sideways) played behind the camera, destroyed, and played
// again in view: the new emitter takes the same pool slots with the same birth (t = 0, index 0) and must be born at its own
// place (not inherit the old one's particles). The movers after 0.3 .. 0.5 s are still in view: the simulation's step is the
// frame's, not the frame rate's (a step of 0.1 s a frame throws them out)
static uint32_t g_hreuse, g_old_drawn, g_new_still, g_new_moved;
static bool events_setup(Editor* ed) {
    ParticleSystemAsset* a = make_system("PS_Events");
    if (!a) return false;
    PsEmitter* e = add_emitter(a, "Source", 11);
    mod(e, PM_SPAWN_BURST, (float[]){ 100, 0, 0 }, 3), mod(e, PM_LIFETIME, (float[]){ 0.5f, 0.5f }, 2);
    mod(e, PM_SHAPE, (float[]){ 1, 60 }, 2), mod(e, PM_INIT_VELOCITY, (float[]){ 0, 0, 1, 40, 30, 0, 0 }, 7), mod(e, PM_INIT_SIZE, (float[]){ 12, 12 }, 2);
    mod(e, PM_SPRITE, (float[]){ 1, 1.5f, 0, 1, 500, 1, 0, 0 }, 8);
    e = add_emitter(a, "On Death", 12);
    mod(e, PM_EVENT_RECEIVER, (float[]){ 1, 1, 4, 0, 60 }, 5), mod(e, PM_LIFETIME, (float[]){ 3, 3 }, 2), mod(e, PM_INIT_SIZE, (float[]){ 10, 10 }, 2);
    mod(e, PM_DRAG, (float[]){ 3 }, 1), mod(e, PM_SPRITE, (float[]){ 1, 1.5f, 0, 1, 500, 1, 0, 0 }, 8);
    e = add_emitter(a, "Trail", 13);
    mod(e, PM_SUB_EMITTER, (float[]){ 1, 3, 0, 5 }, 4), mod(e, PM_LIFETIME, (float[]){ 3, 3 }, 2), mod(e, PM_INIT_SIZE, (float[]){ 10, 10 }, 2);
    mod(e, PM_SPRITE, (float[]){ 1, 1.5f, 0, 1, 500, 1, 0, 0 }, 8);
    e = add_emitter(a, "Rain", 14);
    mod(e, PM_SPAWN_BURST, (float[]){ 50, 0, 0 }, 3), mod(e, PM_LIFETIME, (float[]){ 2.5f, 2.5f }, 2), mod(e, PM_SHAPE, (float[]){ 2, 0, 200, 200, 1 }, 5);
    mod(e, PM_INIT_VELOCITY, (float[]){ 0, 0, -1, 10, 0, 0, 0 }, 7), mod(e, PM_GRAVITY, (float[]){ 0, 0, -980 }, 3);
    mod(e, PM_COLLISION, (float[]){ 0, 0.3f, 0.2f, 0 }, 4), mod(e, PM_INIT_SIZE, (float[]){ 10, 10 }, 2), mod(e, PM_SPRITE, (float[]){ 1, 1.5f, 0, 1, 500, 1, 0, 0 }, 8);
    e = add_emitter(a, "Splash", 15);
    mod(e, PM_EVENT_RECEIVER, (float[]){ 4, 2, 2, 0.2f, 80 }, 5), mod(e, PM_LIFETIME, (float[]){ 3, 3 }, 2), mod(e, PM_INIT_SIZE, (float[]){ 10, 10 }, 2);
    mod(e, PM_DRAG, (float[]){ 4 }, 1), mod(e, PM_SPRITE, (float[]){ 1, 1.5f, 0, 1, 500, 1, 0, 0 }, 8);
    if (!ps_save(a)) return TFAIL("save"), false;
    ps_touch(a);
    g_ha = a->hash;
    ParticleSystemAsset* r = make_system("PS_Reuse");
    if (!r) return false;
    e = add_emitter(r, "Still", 16);
    mod(e, PM_SPAWN_BURST, (float[]){ 100, 0, 0 }, 3), mod(e, PM_LIFETIME, (float[]){ 10, 10 }, 2), mod(e, PM_SHAPE, (float[]){ 1, 60 }, 2);
    mod(e, PM_INIT_SIZE, (float[]){ 12, 12 }, 2), mod(e, PM_SPRITE, (float[]){ 1, 1.5f, 0, 1, 500, 1, 0, 0 }, 8);
    e = add_emitter(r, "Mover", 17);
    mod(e, PM_SPAWN_BURST, (float[]){ 100, 0, 0 }, 3), mod(e, PM_LIFETIME, (float[]){ 10, 10 }, 2), mod(e, PM_SHAPE, (float[]){ 1, 60 }, 2);
    mod(e, PM_INIT_VELOCITY, (float[]){ 0, 1, 0, 1000, 0, 0, 0 }, 7), mod(e, PM_INIT_SIZE, (float[]){ 12, 12 }, 2);
    mod(e, PM_SPRITE, (float[]){ 1, 1.5f, 0, 1, 500, 1, 0, 0 }, 8);
    if (!ps_save(r)) return TFAIL("save"), false;
    ps_touch(r);
    g_hreuse = r->hash;
    a = ps_find_hash(g_ha);
    g_a = particles_spawn(&ed->world, g_ha, (float[3]){ 0, 0, 200 }, NULL, false);
    view(ed, -1500, 0, 200);
    vkctx_pass_timing(true);
    return g_a != ENTITY_NONE;
}
static uint32_t g_b400, g_c300, g_e100, g_a0;
static void events_frame(Editor* ed) {
    float t = clock_of(g_a, 0);
    sample_gpu();
    if (g_phase == 0 && t > 0.05f && t < 0.3f) g_phase = 1; // (the first cycle started)
    if (g_phase == 1 && t >= 0.75f && t < 0.98f) { // A's dead, B and C full (read back 2 frames late: well inside the window)
        uint32_t a0 = drawn(g_a, 0), b = drawn(g_a, 1), c = drawn(g_a, 2), e = drawn(g_a, 4);
        if (b > g_b400) g_b400 = b;
        if (c > g_c300) g_c300 = c;
        if (e > g_e100) g_e100 = e;
        g_a0 = a0;
        g_frames++;
    }
    if (g_phase == 1 && t >= 0.98f && g_frames > 3) { // behind the camera: its particles stay in the pool's first slots
        ecs_destroy(&ed->world, g_a);
        g_a = particles_spawn(&ed->world, g_hreuse, (float[3]){ -5000, 0, 200 }, NULL, false);
        g_phase = 2, g_frames = 0;
    } else if (g_phase == 2 && ++g_frames > 8 && clock_of(g_a, 0) > 0.2f) {
        g_old_drawn = drawn(g_a, 0);
        ecs_destroy(&ed->world, g_a);
        g_a = particles_spawn(&ed->world, g_hreuse, (float[3]){ 0, 0, 200 }, NULL, false);
        g_phase = 3, g_frames = 0;
    } else if (g_phase == 3 && ++g_frames > 8 && clock_of(g_a, 0) > 0.3f) {
        g_new_still = drawn(g_a, 0), g_new_moved = drawn(g_a, 1);
        printf("[RealEngine] particle-test: the movers read at %.2f s\n", clock_of(g_a, 0));
        g_phase = 4, g_done = true;
    }
}
static bool events_check(void) {
    chk(g_done, "the first cycle measured", g_done, 1);
    chk(g_a0 == 0, "source after its life (drawn)", g_a0, 0);
    chk(g_b400 == 400, "Receive Event (Death, 4 each): drawn", g_b400, 400);
    chk(g_c300 == 300, "Sub Emitter (3 along each life): drawn", g_c300, 300);
    chk(g_e100 == 100, "Receive Event (Collision, 2 each): drawn", g_e100, 100);
    chk(g_old_drawn == 0, "reused slots: the old one behind the camera", g_old_drawn, 0);
    chk(g_new_still == 100, "reused slots: the new one born at its place", g_new_still, 100);
    chk(g_new_moved == 100, "1000 cm/s for 0.3 s: still in view (the frame's step)", g_new_moved, 100);
    return true;
}

// ===================================================================== User Parameters
// One emitter: Spawn Rate bound to "Rate" (100), Initial Color bound to "Tint" (white), Wind bound to "Gust". Two actors:
// the second's Rate 1000, Tint red, Gust (500, 0, 0): its block changes, its clock goes on; the first's stays. A v1 file
// (the same system without parameters) opens and compiles to the same block as before.
static float g_tb_before;
static bool params_setup(Editor* ed) {
    ParticleSystemAsset* a = make_system("PS_Params");
    if (!a) return false;
    PsEmitter* e = add_emitter(a, "Main", 21);
    mod(e, PM_SPAWN_RATE, (float[]){ 100, 0 }, 2), mod(e, PM_LIFETIME, (float[]){ 1, 1 }, 2), mod(e, PM_INIT_COLOR, (float[]){ 1, 1, 1, 1, 1, 1, 1, 1 }, 8);
    mod(e, PM_WIND, (float[]){ 0, 0, 0, 1 }, 4), mod(e, PM_SPRITE, (float[]){ 1, 1.5f, 0, 1, 500, 1, 0, 0 }, 8);
    PsUserParam* up = &a->params[a->nparams++];
    memset(up, 0, sizeof *up), snprintf(up->name, sizeof up->name, "Rate"), up->type = PSP_FLOAT, up->value[0] = 100;
    up->bind[up->nbinds++] = (PsParamBind){ 0, 0, 0, 0 }; // (Spawn Rate's Rate)
    up = &a->params[a->nparams++];
    memset(up, 0, sizeof *up), snprintf(up->name, sizeof up->name, "Tint"), up->type = PSP_COLOR;
    up->value[0] = up->value[1] = up->value[2] = up->value[3] = 1;
    up->bind[up->nbinds++] = (PsParamBind){ 0, 2, 0, 0 }, up->bind[up->nbinds++] = (PsParamBind){ 0, 2, 4, 0 }; // (both colors)
    up = &a->params[a->nparams++];
    memset(up, 0, sizeof *up), snprintf(up->name, sizeof up->name, "Gust"), up->type = PSP_VECTOR;
    up->bind[up->nbinds++] = (PsParamBind){ 0, 3, 0, 0 };
    if (!ps_save(a)) return TFAIL("save"), false;
    ps_touch(a);
    g_ha = a->hash;
    // the file: version 2 with its parameters, read back
    char buf[4096] = "";
    FILE* f = re_fopen(a->path, "rb");
    if (f) buf[fread(buf, 1, sizeof buf - 1, f)] = 0, fclose(f);
    chk(strstr(buf, "\"version\": 2") || strstr(buf, "\"version\":2"), "the file says version 2", 1, 1);
    chk(strstr(buf, "\"Gust\"") != NULL, "the User Parameters are in the file", strstr(buf, "\"Gust\"") != NULL, 1);
    g_a = particles_spawn(&ed->world, g_ha, (float[3]){ 0, -300, 200 }, NULL, false);
    g_b = particles_spawn(&ed->world, g_ha, (float[3]){ 0, 300, 200 }, NULL, false);
    view(ed, -1500, 0, 200);
    vkctx_pass_timing(true);
    return g_a && g_b;
}
static void params_frame(Editor* ed) {
    sample_gpu();
    g_frames++;
    if (g_phase == 0 && g_frames == 30) {
        g_tb_before = clock_of(g_b, 0);
        double t0 = re_time_seconds();
        bool ok = particles_set_param(&ed->world, g_b, "Rate", (float[4]){ 1000, 0, 0, 0 }) &&
                  particles_set_param(&ed->world, g_b, "Tint", (float[4]){ 1, 0, 0, 1 }) &&
                  particles_set_param(&ed->world, g_b, "Gust", (float[4]){ 500, 0, 0, 0 });
        printf("[RealEngine] particle-test: three parameters set on the second actor in %.3f ms\n", (re_time_seconds() - t0) * 1000.0);
        chk(ok, "Set Niagara Float / Color / Vector on one actor", ok, 1);
        chk(!particles_set_param(&ed->world, g_b, "Nope", (float[4]){ 0 }), "an unknown name is refused", 1, 1);
        g_phase = 1, g_frames = 0;
    } else if (g_phase == 1 && g_frames == 30) {
        const GpuEmitter* ga = particles_inst(g_a, 0, NULL, NULL), *gb = particles_inst(g_b, 0, NULL, NULL);
        float tb = clock_of(g_b, 0);
        chk(ga && fabsf(ga->rate - 100.0f) < 0.01f, "first actor: Rate (default)", ga ? ga->rate : -1, 100);
        chk(gb && fabsf(gb->rate - 1000.0f) < 0.01f, "second actor: Rate (set)", gb ? gb->rate : -1, 1000);
        chk(gb && gb->capacity > 1000 && ga && ga->capacity < 110, "its slots follow the rate (second, first)", gb ? gb->capacity : 0, 1022);
        chk(gb && gb->color0[1] == 0.0f && gb->color1[1] == 0.0f && gb->color0[0] == 1.0f, "second actor: Tint red (both colors)", gb ? gb->color0[1] : -1, 0);
        chk(ga && ga->color0[1] == 1.0f, "first actor: Tint white", ga ? ga->color0[1] : -1, 1);
        chk(gb && gb->wind[0] == 500.0f && ga && ga->wind[0] == 0.0f, "Gust on the second only (wind X)", gb ? gb->wind[0] : -1, 500);
        chk(tb > g_tb_before, "the second's clock went on (not started over)", tb, g_tb_before);
        float pv[4];
        chk(particles_get_param(&ed->world, g_b, "Rate", pv) && pv[0] == 1000.0f, "Get the actor's Rate", pv[0], 1000);
        // the Blueprint nodes: Set Niagara Float / Vector / Color Parameter (Target, Parameter, Value) compile in a class
        char cn[48];
        snprintf(cn, sizeof cn, "BP_PsParams%u", (unsigned)(re_time_seconds() * 1000.0) % 100000u);
        BpAsset* c = bp_create(BPA_CLASS, "/Content/ParticleTest", cn, "Actor");
        bool pins = false, comp = false;
        if (c) {
            BpGraph* g = &c->graphs[0];
            while (g->nnodes) bp_remove_node(g, g->nodes[0].id);
            BpNode* ev = bp_add_node(c, g, BPK_EVENT_CUSTOM, 0, 0, "Go", NULL);
            uint32_t evid = ev ? ev->id : 0;
            BpNode* n1 = bp_add_node(c, g, BPK_SET_NIAGARA_FLOAT, 300, 0, NULL, NULL);
            uint32_t id1 = n1 ? n1->id : 0;
            BpNode* n2 = bp_add_node(c, g, BPK_SET_NIAGARA_COLOR, 600, 0, NULL, NULL);
            uint32_t id2 = n2 ? n2->id : 0;
            n1 = bp_node(g, id1), n2 = bp_node(g, id2);
            pins = n1 && n1->npins == 5 && n2 && n2->npins == 5; // (exec in, Target, Parameter, Value, exec out)
            if (evid && id1 && id2) bp_link(g, evid, 0, id1, 0), bp_link(g, id1, 4, id2, 0);
            c = bp_save(c) ? (bp_find_hash(c->hash) ? bp_find_hash(c->hash) : c) : c;
            comp = bp_compile(c);
            if (!comp) printf("[RealEngine] particle-test: the class's error: %s\n", c->error);
        }
        chk(pins, "Set Niagara Float / Color Parameter: their pins", pins, 1);
        chk(comp, "a class with them compiles", comp, 1);
        g_phase = 2, g_done = true;
    }
}
// A version 1 file (no parameters) opens and compiles to the same block as the same system written as version 2
static bool params_check(void) {
    char p1[1024], p2[1024];
    snprintf(p1, sizeof p1, "%s/ParticleTest/PS_V1.rparticle", content_root());
    FILE* f = re_fopen(p1, "wb");
    if (f) {
        fputs("{\"version\": 1, \"emitters\": [{\"name\": \"Fire\", \"on\": true, \"local\": false, \"seed\": 3, \"max\": 0, \"modules\": ["
              "{\"kind\": \"Spawn Rate\", \"on\": true, \"p\": [250, 0]}, {\"kind\": \"Lifetime\", \"on\": true, \"p\": [0.5, 1.5]},"
              "{\"kind\": \"Gravity Force\", \"on\": true, \"p\": [0, 0, 300]}, {\"kind\": \"Sprite Renderer\", \"on\": true, \"p\": [0, 1.5, 0, 1, 2000, 1, 0, 0.02]}]}]}",
              f);
        fclose(f);
    }
    ps_rescan();
    ParticleSystemAsset* a = ps_load("/Content/ParticleTest/PS_V1.rparticle");
    GpuEmitter g1, g2;
    bool ok = a && a->nemitters == 1 && a->nparams == 0;
    if (ok) ps_compile_cpu(&a->e[0], &g1);
    snprintf(p2, sizeof p2, "%s", a ? a->path : "");
    ok = ok && ps_save(a); // (written as version 2)
    char buf[2048] = "";
    f = ok ? re_fopen(p2, "rb") : NULL;
    if (f) buf[fread(buf, 1, sizeof buf - 1, f)] = 0, fclose(f);
    chk(ok && fabsf(g1.rate - 250.0f) < 1e-3f && g1.life_min == 0.5f && g1.life_max == 1.5f && g1.gravity[2] == 300.0f && (g1.flags & PF_GRAVITY),
        "v1: its values read (rate, life, gravity)", ok ? g1.rate : -1, 250);
    // the re-saved v2 as a new asset (another name: read from the disk, not the cache) compiles to the same block
    char p3[1024];
    snprintf(p3, sizeof p3, "%s/ParticleTest/PS_V1copy.rparticle", content_root());
    FILE* fo = re_fopen(p3, "wb");
    if (fo) fputs(buf, fo), fclose(fo);
    ParticleSystemAsset* b = ps_load("/Content/ParticleTest/PS_V1copy.rparticle");
    if (b && b->nemitters == 1) ps_compile_cpu(&b->e[0], &g2);
    bool same = ok && b && b->nemitters == 1 && !memcmp(&g1, &g2, sizeof g1);
    chk(same, "a v1 file opens and compiles the same (saved as v2)", same, 1);
    chk(strstr(buf, "\"version\": 2") || strstr(buf, "\"version\":2"), "re-saved as version 2", 1, 1);
    return true;
}

// ===================================================================== scalability
// System S: 100 000 a second for 1 s (a Scalability module: cull past 6000 cm, Low 25 %, Medium 50 %, High 75 %, Epic
// 100 %). Epic then Low: its drawn particles follow the share; the camera far: culled; then two systems without the module
// over a budget of 100 000: each at about half (one factor), drawn under the budget.
static uint32_t g_epic, g_low, g_far, g_budget, g_budget_cap;
static float g_t0;
static float g_bscale;
static double g_ms[3];
static uint32_t g_msn[3];
static bool scal_setup(Editor* ed) {
    ParticleSystemAsset* a = make_system("PS_Scal");
    if (!a) return false;
    PsEmitter* e = add_emitter(a, "Many", 31);
    mod(e, PM_SPAWN_RATE, (float[]){ 100000, 0 }, 2), mod(e, PM_LIFETIME, (float[]){ 1, 1 }, 2), mod(e, PM_SHAPE, (float[]){ 1, 150 }, 2);
    mod(e, PM_INIT_VELOCITY, (float[]){ 0, 0, 1, 0, 0, 0, 0 }, 7), mod(e, PM_INIT_SIZE, (float[]){ 8, 8 }, 2);
    mod(e, PM_SCALABILITY, (float[]){ 6000, 0.25f, 0.5f, 0.75f, 1 }, 5), mod(e, PM_SPRITE, (float[]){ 1, 1.5f, 0, 1, 500, 1, 0, 0 }, 8);
    if (!ps_save(a)) return TFAIL("save"), false;
    ps_touch(a);
    g_ha = a->hash;
    ParticleSystemAsset* b = make_system("PS_Budget");
    if (!b) return false;
    e = add_emitter(b, "Many", 32);
    mod(e, PM_SPAWN_RATE, (float[]){ 100000, 0 }, 2), mod(e, PM_LIFETIME, (float[]){ 1, 1 }, 2), mod(e, PM_SHAPE, (float[]){ 1, 150 }, 2);
    mod(e, PM_INIT_VELOCITY, (float[]){ 0, 0, 1, 0, 0, 0, 0 }, 7), mod(e, PM_INIT_SIZE, (float[]){ 8, 8 }, 2), mod(e, PM_SPRITE, (float[]){ 1, 1.5f, 0, 1, 500, 1, 0, 0 }, 8);
    if (!ps_save(b)) return TFAIL("save"), false;
    ps_touch(b);
    g_hb = b->hash;
    g_a = particles_spawn(&ed->world, g_ha, (float[3]){ 0, 0, 200 }, NULL, false);
    view(ed, -1200, 0, 200);
    particles_set_quality(3);
    vkctx_pass_timing(true);
    return g_a != ENTITY_NONE;
}
static void scal_frame(Editor* ed) {
    g_frames++;
    double m = gpu_ms();
    switch (g_phase) {
    case 0: // Epic: 100 % (a full life of births: 1.3 s of its clock)
        if (clock_of(g_a, 0) > 1.1f) g_ms[0] += m, g_msn[0]++;
        if (clock_of(g_a, 0) > 1.3f) g_epic = drawn(g_a, 0), particles_set_quality(0), g_t0 = clock_of(g_a, 0), g_phase = 1, g_frames = 0;
        break;
    case 1: // Low: 25 % (another full life)
        if (clock_of(g_a, 0) > g_t0 + 1.1f) g_ms[1] += m, g_msn[1]++;
        if (clock_of(g_a, 0) > g_t0 + 1.3f) g_low = drawn(g_a, 0), particles_set_quality(3), view(ed, -9000, 0, 200), g_phase = 2, g_frames = 0;
        break;
    case 2: // the camera 90 m away (past 60 m): culled
        if (g_frames == 20) {
            g_far = particles_stats()->culled;
            view(ed, -1200, 0, 200);
            ecs_destroy(&ed->world, g_a);
            g_a = particles_spawn(&ed->world, g_hb, (float[3]){ 0, -200, 200 }, NULL, false);
            g_b = particles_spawn(&ed->world, g_hb, (float[3]){ 0, 200, 200 }, NULL, false);
            particles_set_budget(100000);
            g_phase = 3, g_frames = 0;
        }
        break;
    case 3: // two of 102 000 over a budget of 100 000 (a full life)
        if (clock_of(g_a, 0) > 1.1f) g_ms[2] += m, g_msn[2]++;
        if (clock_of(g_a, 0) > 1.3f && clock_of(g_b, 0) > 1.3f) {
            g_budget = drawn(g_a, 0) + drawn(g_b, 0), g_bscale = particles_stats()->budget_scale, g_budget_cap = particles_stats()->capacity;
            particles_set_budget(0);
            g_phase = 4, g_done = true;
        }
        break;
    }
}
static bool scal_check(void) {
    double r = g_epic ? (double)g_low / (double)g_epic : 0.0;
    printf("[RealEngine] particle-test: drawn Epic %u, Low %u (%.1f %%), culled %u, budget: drawn %u of %u slots, scale %.3f\n", g_epic, g_low, r * 100.0,
           g_far, g_budget, g_budget_cap, g_bscale);
    chk(g_epic > 90000, "Epic: drawn (100 % of ~102 000)", g_epic, 102000);
    chk(fabs(r - 0.25) < 0.03, "Low / Epic (the Scalability share)", r, 0.25);
    chk(g_far == 1, "past the cull distance: culled emitters", g_far, 1);
    chk(g_bscale > 0.45f && g_bscale < 0.52f, "the budget's scale (100 000 of ~204 000)", g_bscale, 0.49);
    chk(g_budget <= 100000 && g_budget > 90000, "drawn under the budget", g_budget, 100000);
    printf("[RealEngine] particle-test: measure: the particles' GPU pass %.3f ms at Epic (102 k), %.3f ms at Low, %.3f ms two over the budget\n",
           g_msn[0] ? g_ms[0] / g_msn[0] : 0.0, g_msn[1] ? g_ms[1] / g_msn[1] : 0.0, g_msn[2] ? g_ms[2] / g_msn[2] : 0.0);
    return true;
}

// ===================================================================== the modes
bool particle_test_setup(Editor* ed, int mode) {
    g_mode = mode, g_phase = 0, g_frames = 0, g_fail = 0, g_done = false, g_gpu_sum = 0, g_gpu_n = 0;
    char dir[1024];
    snprintf(dir, sizeof dir, "%s/ParticleTest", content_root());
    re_remove_tree(dir);
    re_make_dirs(dir);
    ps_rescan();
    bool ok = mode == PT_EVENTS ? events_setup(ed) : mode == PT_PARAMS ? params_setup(ed) : mode == PT_SCALABILITY ? scal_setup(ed) : false;
    if (!ok) g_fail++;
    return ok;
}
void particle_test_frame(Editor* ed) {
    if (g_done || g_fail) return;
    if (g_mode == PT_EVENTS) events_frame(ed);
    else if (g_mode == PT_PARAMS) params_frame(ed);
    else if (g_mode == PT_SCALABILITY) scal_frame(ed);
}
bool particle_test_check(Editor* ed) {
    (void)ed;
    static const char* const nm[] = { "", "particle_events", "particle_params", "particle_scalability" };
    if (g_mode == PT_EVENTS) events_check();
    else if (g_mode == PT_PARAMS) params_check();
    else if (g_mode == PT_SCALABILITY) scal_check();
    if (!g_done) TFAIL("the steps didn't all run (phase %d)", g_phase);
    if (g_gpu_n) printf("[RealEngine] particle-test: measure: the particles' GPU pass %.3f ms a frame (mean of %u)\n", g_gpu_sum / g_gpu_n, g_gpu_n);
    vkctx_pass_timing(false);
    char dir[1024];
    snprintf(dir, sizeof dir, "%s/ParticleTest", content_root());
    re_remove_tree(dir);
    ps_rescan();
    printf("[RealEngine] %s test: %s (%d failures)\n", nm[g_mode & 3], g_fail ? "FAILED" : "PASSED", g_fail);
    return !g_fail;
}
