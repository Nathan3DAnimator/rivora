// (2026-11-26, N22/N27/N28, builder-basic) --realism-test <dof|fog|dust> (realism_test.c): the realism plan's items, each
// with its cost on the GPU (scaled to 1440p) at High, Epic and Cinematic against the plan's budget (dossiê N22/N27/N28):
//   dof:  a Cine Camera in Play over a field of posts at 2-60 m (turning: the shutter's blur has something to blur): each
//         preset (camera_preset.h: Game, Cinematic, Drone) sets the lens and shutter it should; the post's cost (the
//         composite's and the post pass's GPU time with the preset minus a plain camera): under 0.1 / 0.15 / 0.4 ms
//   fog:  the plugin FarmFieldFog: two Field Fog actors, over wet soil and over dry soil; at dawn the wet field's fog is
//         dense and thicker than the dry one's, by noon it is gone, at 3 h it is forming; the cost (the shadows' interval,
//         the froxels in it, with the fog minus with none, an Exponential Height Fog's volumetric froxels running in both): under
//         0.1 / 0.2 / 0.3 ms
//   dust: the plugin FarmDust: a tool with Work Dust driven at 25 km/h over dry soil raises dust (its particles drawn,
//         the big cloud's Local Fog Volume in the level's volumetric height fog), over wet soil throws clods and no dust; the cost (the main pass after its meshes and
//         the shadows' interval with the froxels, with the dust minus with none, the particles gone): under 0.3 / 0.6 / 0.9 ms
//         (R3) soft particles: their cost (with them minus the hard sprites, the main pass's cut included) under 0.05 ms,
//         and a probe, one big red puff half under the ground, photographed soft, hard and gone: the sprites' hard line on
//         the ground (the largest step between two rows where it crosses) at most a third as large soft
#include "realism_test.h"
// (N25) fineocc: a rough metal sphere in a roofed corner out of the sun, sunk 10 cm into the floor, another in the open. In a still picture
//         (Low, no TSR, no probes) r.SpecularOcclusion off / on / off without GTAO: off the same bytes before and after;
//         with GTAO the strip over the corner sphere's crease with the floor (metal: its light there is the indirect specular alone) 30%+ darker with
//         it, the open sphere within 2%. The sun's penumbra on the ground 2 m under an edge (straight down), from the
//         picture's profile across it (a disk source's 10-90% width x 2 / 1.374: its full width) = 2 m x tan(the sun's
//         angle) +-25% on the maps' PCSS and on the traced sun, growing with the angle. The cost under 0.15 / 0.25 / 0.35
//         ms (the main pass and GTAO) at 1440p. The headlight's contact shadow (GI_CONTACT_LOCAL) is N25b's: not here
// (N24) skyocc: a bowl 600 m across (floor flat to 110 m, walls to 140 m at 200 m), a low sun under the rim: farview_sky_at at
//         the floor's middle and on the rim; in a still picture (Low, no probes) r.SkyOcclusion.Terrain off / on / off: off
//         the same bytes, on the floor darker by 1 - farview_sky_at (+-10%); the sky's pass once (never when the sun turns);
//         Field Haze 0 / on / 0 in an analytic height fog: 0 the same bytes, on thicker far than near; the cost (the main
//         pass and the GI) under 0.05 / 0.1 / 0.1 ms at 1440p
// (N26) tone: a sunlit yard under the sky, a garage in shadow on the left, a checker floor in the sun on the right. In a
//         still picture (no TSR, no probes): off (no values, values 0, r.LocalTone off) the same bytes as without it;
//         Local Tone 1 lifts the garage floor 0.5+ stop and keeps the sky within 0.1; Structure 1 raises the checker's
//         contrast and leaves the sky's bytes; at High the flicker no worse; the cost under 0.2 / 0.25 / 0.3 ms at 1440p
//         (REALENGINE_REALISM_SHOT=<folder>: the photos)

#include <math.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include "calendar.h"
#include "camera_preset.h"
#include "components.h"
#include "content.h"
#include "ecs.h"
#include "editor.h"
#include "farview.h"
#include "ground_field.h"
#include "landscape.h"
#include "platform.h"
#include "plugin_api.h"
#include "plugins.h"
#include "particles.h"
#include "post.h"
#include "render.h"
#include "tone.h"
#include "vkctx.h"

#define LAND "RealismTestLand"
enum { M_DOF = 1, M_FOG, M_DUST, M_TONE, M_OCC, M_SKY };
static const char* const k_mode[] = { "", "dof", "fog", "dust", "tone", "fineocc", "skyocc" };
static const int k_levels[3] = { 2, 3, 4 }; // High, Epic, Cinematic
#define AB_ROUNDS 8
#define SOFT_BUDGET 0.05 // ms at 1440p (measured 0.01: the cut of the main pass and a depth fetch a pixel)
static const float k_budget[7][3] = { { 0, 0, 0 }, { 0.1f, 0.15f, 0.4f }, { 0.1f, 0.2f, 0.3f }, { 0.3f, 0.6f, 0.9f }, { 0.2f, 0.25f, 0.3f }, { 0.15f, 0.25f, 0.35f }, { 0.05f, 0.1f, 0.1f } };

static struct {
    int mode, phase, frame, level, sub, n;
    bool fail, done;
    double t0, t_phase, acc;
    Entity cam, a[4];
    double base[3], cost[3][4]; // [level][config]
    double sacc, shadow[3][4];  // (dust: the shadows' interval alone: the cloud's froxels)
    // the A/B rounds (the GPU's clock drifts with its load: each config measured in 30 frames turns, 4 rounds, averaged)
    double sum[3][4], ssum[3][4];
    int cnt[3][4], round, wait;
    double rm[3][4][AB_ROUNDS], rs[3][4][AB_ROUNDS]; // (each round's means)
    double dlt[3][4], dsh[3][4];                       // the median of the rounds' differences to config 0 (ms)
    float f[16];
    // (dust: the soft particles' probe) the grabs: soft, hard, without the puff
    Entity probe;
    uint8_t* shot[3];
    uint32_t shot_w, shot_h;
    int asked;
} T;

#define CHECK(c, ...) do { if (!(c)) { printf("[RealEngine] FAIL: realism_test %s: ", k_mode[T.mode]); printf(__VA_ARGS__); printf("\n"); T.fail = true; } } while (0)

static Entity actor(World* w, uint64_t extra, const char* name, float x, float y, float z) {
    Entity e = ecs_create(w, COMP_BIT(COMP_NAME) | COMP_BIT(COMP_TRANSFORM) | extra);
    if (!e) return e;
    snprintf(((CName*)ecs_get(w, e, COMP_NAME))->text, RE_NAME_MAX, "%s", name);
    CTransform* t = ecs_get(w, e, COMP_TRANSFORM);
    t->location[0] = x, t->location[1] = y, t->location[2] = z, t->flags = MOBILITY_MOVABLE;
    t->scale[0] = t->scale[1] = t->scale[2] = 1.0f;
    return e;
}
static Entity post(World* w, float x, float y, float h) {
    Entity e = actor(w, COMP_BIT(COMP_STATIC_MESH), "Post", x, y, h * 50.0f);
    if (!e) return e;
    CStaticMesh* m = ecs_get(w, e, COMP_STATIC_MESH);
    m->mesh = SHAPE_CUBE, m->base_color[0] = 0.7f, m->base_color[1] = 0.45f, m->base_color[2] = 0.25f, m->roughness = 0.7f, m->cast_shadow = 1;
    CTransform* t = ecs_get(w, e, COMP_TRANSFORM);
    t->scale[0] = t->scale[1] = 0.3f, t->scale[2] = h, t->flags = MOBILITY_STATIC;
    return e;
}
static float pget(World* w, Entity e, const char* comp, const char* field) {
    RePluginValue v;
    memset(&v, 0, sizeof v);
    return plugin_comp_get(w, e, comp, field, &v) ? v.v[0] : -1.0f;
}
static void pset(World* w, Entity e, const char* comp, const char* field, float x) {
    RePluginValue v;
    memset(&v, 0, sizeof v);
    v.v[0] = x;
    plugin_comp_set(w, e, comp, field, &v);
}

// (N24) the bowl's heights as a .r16: the floor flat to 110 m, the walls up to SKY_RIM_CM at 200 m, the rim flat past it
#define SKY_LAND_CM 60000.0f
#define SKY_RIM_CM 14000.0f
#define SKY_R16 257
static bool sky_heightmap(const char* path) {
    FILE* f = fopen(path, "wb");
    if (!f) return false;
    uint16_t row[SKY_R16];
    bool ok = true;
    for (int y = 0; y < SKY_R16; y++) {
        for (int x = 0; x < SKY_R16; x++) {
            float px = ((float)x / (SKY_R16 - 1) - 0.5f) * SKY_LAND_CM, py = ((float)y / (SKY_R16 - 1) - 0.5f) * SKY_LAND_CM;
            float t = fminf(fmaxf((sqrtf(px * px + py * py) - 11000.0f) / 9000.0f, 0.0f), 1.0f);
            row[x] = (uint16_t)(t * 65535.0f + 0.5f);
        }
        ok &= fwrite(row, sizeof row, 1, f) == 1;
    }
    return fclose(f) == 0 && ok;
}

static bool world_make(Editor* ed, bool fog) {
    World* w = &ed->world;
    char p[1200];
    const char* ext[] = { ".rland", ".rlw", ".rgf" };
    for (int k = 0; k < 3; k++) snprintf(p, sizeof p, "%s/Landscapes/%s%s", content_root(), LAND, ext[k]), remove(p);
    for (int i = 0; i < 16; i++) snprintf(p, sizeof p, "%s/Landscapes/%s_%d.rmesh", content_root(), LAND, i), remove(p);
    ecs_shutdown(w);
    ecs_init(w);
    ed->selected = ENTITY_NONE;
    Entity land = actor(w, COMP_BIT(COMP_LANDSCAPE), "Landscape", 0, 0, 0);
    ((CTransform*)ecs_get(w, land, COMP_TRANSFORM))->flags = MOBILITY_STATIC;
    CLandscape* lc = ecs_get(w, land, COMP_LANDSCAPE);
    snprintf(lc->name, sizeof lc->name, LAND);
    lc->size = 30000.0f, lc->res = 128, lc->chunks = 2, lc->height = 0.0f, lc->roughness = 0.0f, lc->seed = 5;
    lc->color[0] = 0.16f, lc->color[1] = 0.20f, lc->color[2] = 0.09f;
    if (T.mode == M_SKY) lc->size = SKY_LAND_CM, lc->res = 256, lc->chunks = 4, lc->height = SKY_RIM_CM;
    Entity s = actor(w, COMP_BIT(COMP_LIGHT), "Sun", 0, 0, 5000);
    CLight* sl = ecs_get(w, s, COMP_LIGHT);
    sl->type = LIGHT_DIRECTIONAL, sl->intensity = 60000.0f, sl->cast_shadows = 1, sl->color[0] = sl->color[1] = sl->color[2] = 1.0f;
    ((CTransform*)ecs_get(w, s, COMP_TRANSFORM))->rotation[0] = fog ? -12.0f : -40.0f; // (fog: a low morning sun)
    Entity k = actor(w, COMP_BIT(COMP_LIGHT), "Sky", 0, 0, 4800);
    CLight* kl = ecs_get(w, k, COMP_LIGHT);
    kl->type = LIGHT_SKY, kl->intensity = 1.0f, kl->color[0] = kl->color[1] = kl->color[2] = 1.0f;
    if (fog) { // (a farm's usual height fog: its volumetric froxels run with and without the field's)
        Entity hf = actor(w, COMP_BIT(COMP_FOG), "Height Fog", 0, 0, 0);
        CFog* f = ecs_get(w, hf, COMP_FOG);
        f->density = 0.002f, f->height_falloff = 0.2f, f->albedo[0] = f->albedo[1] = f->albedo[2] = 0.9f, f->anisotropy = 0.6f;
        f->max_opacity = 1.0f, f->volumetric = 1, f->volumetric_distance = 8000.0f, f->sky_atmosphere_ambient = 1.0f;
    }
    landscape_update(w, ed->vk);
    if (T.mode == M_SKY) {
        snprintf(p, sizeof p, "%s/Landscapes/%s_bowl.r16", content_root(), LAND);
        if (!sky_heightmap(p)) return false;
        landscape_import_heightmap(land, p, false);
        landscape_update(w, ed->vk);
        landscape_update(w, ed->vk);
        remove(p);
    }
    ground_field_update(w);
    ed->cam.pos[0] = -3000.0f, ed->cam.pos[1] = 0.0f, ed->cam.pos[2] = 250.0f, ed->cam.yaw = 0.0f, ed->cam.pitch = -3.0f;
    return ground_field_stats()->fields == 1;
}
static void set_level(Editor* ed, int level) { render_scalability(level, &ed->msaa, &ed->gi), ed->scalability = level; }
static double at1440(Editor* ed, double ms) {
    const RenderView* rv = &ed->render_view;
    return ms * (2560.0 * 1440.0) / fmax((double)rv->w * rv->h, 1.0);
}

// --- dof (N27) ---
static bool dof_setup(World* w, Editor* ed) {
    for (int i = 0; i < 40; i++) { // (posts from 2 m to 60 m, left and right of the view)
        float d = 200.0f + 1500.0f * (float)(i / 2) / 19.0f * (1.0f + (float)(i / 2) / 6.0f);
        post(w, -3000.0f + d, (i & 1 ? 1.0f : -1.0f) * (60.0f + 0.25f * d), 2.0f + (float)(i % 5) * 0.5f);
    }
    T.cam = actor(w, COMP_BIT(COMP_CAMERA), "Cine Camera", ed->cam.pos[0], ed->cam.pos[1], ed->cam.pos[2]);
    CCamera* c = ecs_get(w, T.cam, COMP_CAMERA);
    CTransform* t = ecs_get(w, T.cam, COMP_TRANSFORM);
    if (!c || !t) return false;
    c->fov_deg = 90.0f, c->auto_activate = 1;
    t->rotation[0] = ed->cam.pitch, t->rotation[1] = ed->cam.yaw;
    // the presets' values (no GPU needed)
    CCamera k = *c;
    camera_apply_preset(&k, CAMP_CINEMATIC, 0.0f);
    CHECK((k.cine & (CINE_LENS | CINE_SHUTTER_BLUR)) == (CINE_LENS | CINE_SHUTTER_BLUR) && fabsf(k.shutter_s - 1.0f / 48.0f) < 1e-5f && k.aperture == 2.0f && k.blades == 7 &&
              fabsf(k.fov_deg - 39.2f) < 0.5f, "Cinematic: flags %u, 1/%.0f s, f/%.1f, %u blades, %.1f deg", k.cine, 1.0f / k.shutter_s, k.aperture, k.blades, k.fov_deg);
    k = *c, camera_apply_preset(&k, CAMP_GAME, 0.0f);
    CHECK(!(k.cine & CINE_LENS) && (k.cine & CINE_SHUTTER_BLUR) && k.focus_cm == 0.0f && fabsf(k.shutter_s - 1.0f / 120.0f) < 1e-5f, "Game: flags %u, focus %.0f, 1/%.0f s", k.cine, k.focus_cm, 1.0f / k.shutter_s);
    k = *c, camera_apply_preset(&k, CAMP_DRONE, 0.0f);
    CHECK((k.cine & CINE_LENS) && k.sensor_mm < 18.0f && k.fov_deg > 70.0f && k.focus_cm >= 5000.0f, "Drone: sensor %.1f mm, %.1f deg, focus %.0f", k.sensor_mm, k.fov_deg, k.focus_cm);
    CHECK(camera_preset_find("cinem\xc3\xa1tico") == CAMP_CINEMATIC && camera_preset_find("Drone") == CAMP_DRONE && camera_preset_find("Jogo") == CAMP_GAME && camera_preset_find("x") < 0, "camera_preset_find");
    return true;
}
static void dof_config(World* w, int cfg) { // 0: a plain camera, 1 Game, 2 Cinematic, 3 Drone
    CCamera* c = ecs_get(w, T.cam, COMP_CAMERA);
    if (!c) return;
    if (!cfg) c->cine = 0, c->fov_deg = 90.0f, c->focus_cm = 0.0f;
    else camera_apply_preset(c, cfg, cfg == CAMP_CINEMATIC ? 600.0f : 0.0f); // (Cinematic focused on a post at 6 m: near and far blurred)
}
// One frame of the A/B rounds over nconf configs: ms (and ms2) into the current one's sums; after 30 frames the next
// config (set by the caller from T.sub), after 4 rounds the level's means. Returns 1: switch to config T.sub, 2: the
// level is done (next level or the end), 0: keep measuring
static double median(double* v, int n) {
    for (int i = 1; i < n; i++)
        for (int j = i; j > 0 && v[j] < v[j - 1]; j--) {
            double t = v[j];
            v[j] = v[j - 1], v[j - 1] = t;
        }
    return n & 1 ? v[n / 2] : 0.5 * (v[n / 2 - 1] + v[n / 2]);
}
static int ab_frame(int nconf, double ms, double ms2) {
    if (T.wait > 0) {
        T.wait--;
        return 0;
    }
    int l = T.level, c = T.sub;
    T.sum[l][c] += ms, T.ssum[l][c] += ms2, T.cnt[l][c]++;
    if (++T.n < 30) return 0;
    T.rm[l][c][T.round] = T.sum[l][c] / T.cnt[l][c], T.rs[l][c][T.round] = T.ssum[l][c] / T.cnt[l][c];
    T.sum[l][c] = T.ssum[l][c] = 0.0, T.cnt[l][c] = 0;
    T.n = 0, T.wait = 8; // (a config settles: the TAA, the exposure)
    if (++T.sub < nconf) return 1;
    T.sub = 0;
    if (++T.round < AB_ROUNDS) return 1;
    T.round = 0;
    for (int k = 0; k < nconf; k++) { // (the medians: a round the GPU's clock moved in doesn't count)
        double a[AB_ROUNDS], b[AB_ROUNDS], m[AB_ROUNDS], s[AB_ROUNDS];
        for (int r = 0; r < AB_ROUNDS; r++)
            a[r] = T.rm[l][k][r] - T.rm[l][0][r], b[r] = T.rs[l][k][r] - T.rs[l][0][r], m[r] = T.rm[l][k][r], s[r] = T.rs[l][k][r];
        T.dlt[l][k] = median(a, AB_ROUNDS), T.dsh[l][k] = median(b, AB_ROUNDS);
        T.cost[l][k] = median(m, AB_ROUNDS), T.shadow[l][k] = median(s, AB_ROUNDS);
    }
    T.wait = 40;
    return 2;
}
// Photos instead of the measure (REALENGINE_REALISM_SHOT=<folder>, to compare two builds by eye): per level (High, Epic,
// Cinematic) the Cinematic preset still, then in the middle of a turn of 0.35 degrees a frame (the same frames in every run)
static void dof_photos(Editor* ed, World* w, const char* dir) {
    CTransform* t = ecs_get(w, T.cam, COMP_TRANSFORM);
    if (T.level >= 3) {
        if (T.n++ > 30) T.done = true;
        return;
    }
    if (!T.n) set_level(ed, k_levels[T.level]), dof_config(w, CAMP_CINEMATIC);
    int n = T.n++;
    if (t) t->rotation[1] = ed->cam.yaw + (n > 700 ? 0.35f * (float)(n - 700) : 0.0f);
    char p[1200];
    if (n == 700 || n == 760) {
        snprintf(p, sizeof p, "%s/dof_%d_%s.png", dir, k_levels[T.level], n == 700 ? "still" : "motion");
        vkctx_request_shot(ed->vk, p);
    }
    if (n >= 800) T.level++, T.n = 0;
}
static void dof_step(Editor* ed, World* w, double el, float dt) {
    const char* dir = getenv("REALENGINE_REALISM_SHOT");
    if (dir) {
        dof_photos(ed, w, dir);
        return;
    }
    CTransform* t = ecs_get(w, T.cam, COMP_TRANSFORM);
    if (t) t->rotation[1] = ed->cam.yaw + 12.0f * sinf((float)el * 0.9f); // (turning: the shutter's blur)
    (void)dt;
    const RenderStats* rs = render_stats();
    int r = ab_frame(4, rs->gpu_post_ms + rs->gpu_composite_ms + rs->gpu_sky_ms, 0.0); // (N27: High and Epic gather before the TSR, in the main pass after its meshes)
    if (r == 2) {
        if (++T.level >= 3) {
            T.done = true;
            return;
        }
        set_level(ed, k_levels[T.level]);
    }
    if (r) dof_config(w, T.sub);
}
static void dof_check(Editor* ed) {
    static const char* const names[4] = { "plain", "Game", "Cinematic", "Drone" };
    for (int l = 0; l < 3; l++) {
        double worst = 0.0;
        printf("[RealEngine] Camera presets at %s: post+composite+the main pass after its meshes %.3f ms plain", render_scalability_name(k_levels[l]), T.cost[l][0]);
        for (int c = 1; c < 4; c++) {
            double d = at1440(ed, T.dlt[l][c]);
            printf(", %s %+.3f ms at 1440p", names[c], d);
            if (d > worst) worst = d;
        }
        printf(" (budget %.2f)\n", k_budget[M_DOF][l]);
        CHECK(worst <= k_budget[M_DOF][l], "a camera preset costs %.3f ms at 1440p on %s (budget %.2f)", worst, render_scalability_name(k_levels[l]), k_budget[M_DOF][l]);
        CHECK(T.dlt[l][2] > 0.0, "the Cinematic preset's depth of field didn't run on %s (%.3f vs %.3f ms)", render_scalability_name(k_levels[l]), T.cost[l][2], T.cost[l][0]);
    }
}

// --- fog (N28) ---
static bool fog_setup(World* w) {
    int ci = plugin_comp_find("Field Fog");
    CHECK(ci >= 0, "the plugin FarmFieldFog is not enabled (no Field Fog component)");
    if (ci < 0) return false;
    GroundBrush b = { GF_OP_WET, { -4000.0f, 0.0f }, { 1.0f, 0.0f }, 6000.0f, 6000.0f, 1.0f, 0.0f };
    for (int i = 0; i < 4; i++) ground_field_brush(&b); // (the wet field, the other left as it is)
    GroundSample gw, gd;
    ground_field_sample(-4000.0f, 0.0f, &gw), ground_field_sample(4000.0f, 0.0f, &gd);
    T.f[0] = gw.moisture, T.f[1] = gd.moisture;
    CHECK(gw.moisture > gd.moisture + 0.2f, "the brush didn't wet the soil (%.2f vs %.2f)", gw.moisture, gd.moisture);
    const float xs[2] = { -4000.0f, 4000.0f };
    for (int i = 0; i < 2; i++) {
        T.a[i] = actor(w, 0, i ? "Dry Field" : "Wet Field", xs[i], 0.0f, 150.0f);
        CTransform* t = ecs_get(w, T.a[i], COMP_TRANSFORM);
        t->scale[0] = t->scale[1] = 60.0f, t->scale[2] = 4.0f, t->flags = MOBILITY_STATIC; // (60 x 60 m, 4 m deep)
        if (!plugin_comp_add(w, T.a[i], ci)) return false;
    }
    return true;
}
static void fog_step(Editor* ed, World* w, double el) {
    double ph = el - T.t_phase;
    switch (T.phase) {
    case 0: // dawn (6 h): the fog is thickest, the wet field's denser
        calendar_set(40, 0, 6.0f);
        T.phase = 1, T.t_phase = el;
        break;
    case 1:
        calendar_set(40, 0, 6.0f); // (held: the clock runs)
        if (ph < 6.0) break;
        T.f[2] = pget(w, T.a[0], "Field Fog", "Density"), T.f[3] = pget(w, T.a[1], "Field Fog", "Density");
        { const CFogVolume* fv = ecs_get(w, T.a[0], COMP_FOG_VOLUME); T.f[4] = fv ? fv->density : -1.0f, T.f[5] = fv ? fv->noise : -1.0f; }
        T.phase = 2, T.t_phase = el, T.level = 0, T.sub = 0, T.n = 0, T.acc = 0.0, T.wait = 40;
        set_level(ed, k_levels[0]);
        break;
    case 2: { // the cost per level: the fields' fog shown (sub 0) and hidden (sub 1: no volume), in A/B rounds
        calendar_set(40, 0, 6.0f);
        int r = ab_frame(2, render_stats()->gpu_shadow_ms, 0.0); // (the froxels run in the shadows' interval, after the sun's maps)
        if (r == 2) {
            if (++T.level >= 3) T.phase = 3, T.t_phase = el, set_level(ed, k_levels[0]);
            else set_level(ed, k_levels[T.level]);
        }
        if (r || T.phase == 3)
            for (int i = 0; i < 2; i++) {
                CTransform* t = ecs_get(w, T.a[i], COMP_TRANSFORM);
                if (t) t->flags = T.sub == 1 && T.phase == 2 ? t->flags | TRANSFORM_HIDDEN_GAME : t->flags & ~TRANSFORM_HIDDEN_GAME;
            }
        break;
    }
    case 3: // noon: burned off
        calendar_set(40, 0, 13.0f);
        if (ph < 6.0) break;
        T.f[6] = pget(w, T.a[0], "Field Fog", "Density");
        T.phase = 4, T.t_phase = el;
        break;
    case 4: // 3 h: forming (between none and dawn's)
        calendar_set(40, 0, 3.0f);
        if (ph < 6.0) break;
        T.f[7] = pget(w, T.a[0], "Field Fog", "Density");
        T.done = true;
        break;
    default: break;
    }
}
static void fog_check(Editor* ed) {
    printf("[RealEngine] Field fog: soil moisture wet %.2f dry %.2f; dawn density wet %.3f /m dry %.3f (the volume's %.3f, noise %.2f); noon %.4f; 3 h %.3f\n",
           T.f[0], T.f[1], T.f[2], T.f[3], T.f[4], T.f[5], T.f[6], T.f[7]);
    CHECK(T.f[2] > 0.1f && T.f[2] > T.f[3] * 1.4f, "dawn: the wet field's fog %.3f, the dry one's %.3f", T.f[2], T.f[3]);
    CHECK(fabsf(T.f[4] - T.f[2]) < 0.02f && T.f[5] > 0.3f, "the Local Fog Volume doesn't follow (%.3f vs %.3f, noise %.2f)", T.f[4], T.f[2], T.f[5]);
    CHECK(T.f[6] < 0.01f, "noon: the fog wasn't burned off (%.4f)", T.f[6]);
    CHECK(T.f[7] > 0.02f && T.f[7] < T.f[2] * 0.95f, "3 h: not forming (%.3f, dawn %.3f)", T.f[7], T.f[2]);
    for (int l = 0; l < 3; l++) {
        double d = at1440(ed, -T.dlt[l][1]);
        printf("[RealEngine] Field fog at %s: shadows + froxels %.3f ms with, %.3f ms without: +%.3f ms at 1440p (budget %.2f)\n", render_scalability_name(k_levels[l]),
               T.cost[l][0], T.cost[l][1], d, k_budget[M_FOG][l]);
        CHECK(d <= k_budget[M_FOG][l], "the field fog costs %.3f ms at 1440p on %s (budget %.2f)", d, render_scalability_name(k_levels[l]), k_budget[M_FOG][l]);
    }
}

// --- dust (N22) ---
static bool dust_setup(World* w) {
    int ci = plugin_comp_find("Work Dust");
    CHECK(ci >= 0, "the plugin FarmDust is not enabled (no Work Dust component)");
    if (ci < 0) return false;
    GroundBrush wet = { GF_OP_WET, { -4000.0f, 0.0f }, { 1.0f, 0.0f }, 3000.0f, 8000.0f, 1.0f, 0.0f };
    GroundBrush dry = { GF_OP_DRY, { 4000.0f, 0.0f }, { 1.0f, 0.0f }, 3000.0f, 8000.0f, 1.0f, 0.0f };
    for (int i = 0; i < 4; i++) ground_field_brush(&wet), ground_field_brush(&dry);
    GroundSample gw, gd;
    ground_field_sample(-3000.0f, 0.0f, &gw), ground_field_sample(3000.0f, 0.0f, &gd);
    T.f[0] = gw.moisture, T.f[1] = gd.moisture;
    CHECK(gw.moisture > 0.7f && gd.moisture < 0.25f, "the soil wasn't wetted / dried (%.2f, %.2f)", gw.moisture, gd.moisture);
    T.a[0] = actor(w, COMP_BIT(COMP_STATIC_MESH), "Tool", 800.0f, 0.0f, 100.0f);
    CStaticMesh* m = ecs_get(w, T.a[0], COMP_STATIC_MESH);
    m->mesh = SHAPE_CUBE, m->base_color[0] = 0.8f, m->base_color[1] = 0.2f, m->base_color[2] = 0.1f, m->roughness = 0.6f, m->cast_shadow = 1;
    CTransform* t = ecs_get(w, T.a[0], COMP_TRANSFORM);
    t->scale[0] = 2.5f, t->scale[1] = 2.0f, t->scale[2] = 1.5f;
    T.f[15] = 1.0f; // (its heading: +1 along +x)
    return plugin_comp_add(w, T.a[0], ci) != 0;
}
// drives the tool at 25 km/h back and forth between x0 and x1
static void dust_drive(World* w, float x0, float x1, float dt) {
    CTransform* t = ecs_get(w, T.a[0], COMP_TRANSFORM);
    if (!t) return;
    t->location[0] += T.f[15] * 700.0f * dt;
    if (t->location[0] > x1) t->location[0] = x1, T.f[15] = -1.0f;
    if (t->location[0] < x0) t->location[0] = x0, T.f[15] = 1.0f;
    t->rotation[1] = T.f[15] > 0.0f ? 0.0f : 180.0f;
}
static double gpu_frame_ms(void) {
    const RenderStats* r = render_stats();
    return r->gpu_sky_ms + r->gpu_shadow_ms; // (the particles: the main pass after its meshes; the cloud: the froxels, in the shadows')
}
// the dust's carriers hidden (drawn and in the froxels: none at once) or shown: the A/B's "without"
static void dust_hide(World* w, bool hide) {
    for (uint32_t ai = 0; ai < w->archetype_count; ai++) {
        EcsArchetype* a = &w->archetypes[ai];
        if (!a->count || !(a->mask & COMP_BIT(COMP_NAME)) || !(a->mask & COMP_BIT(COMP_TRANSFORM))) continue;
        const CName* nm = ecs_arch_column(a, COMP_NAME);
        CTransform* t = ecs_arch_column(a, COMP_TRANSFORM);
        for (uint32_t r = 0; r < a->count; r++)
            if (!strncmp(nm[r].text, "Work ", 5)) t[r].flags = hide ? t[r].flags | TRANSFORM_HIDDEN_GAME : t[r].flags & ~TRANSFORM_HIDDEN_GAME;
    }
}
// (R3) The sprites hard (the A/B's "before" and the probe's reference): render.c reads it each frame
static void soft_off(bool off) {
#ifdef _WIN32
    _putenv(off ? "REALENGINE_NO_SOFT_PARTICLES=1" : "REALENGINE_NO_SOFT_PARTICLES=");
#else
    if (off) setenv("REALENGINE_NO_SOFT_PARTICLES", "1", 1);
    else unsetenv("REALENGINE_NO_SOFT_PARTICLES");
#endif
}
// One still red puff 3 m across, centered on the ground 8 m in front of the camera
static bool probe_spawn(Editor* ed, World* w) {
    uint32_t h = ps_create("/Content/Generated/WorkDust", "PS_SoftProbe", PST_EMPTY);
    ParticleSystemAsset* a = h ? ps_find_hash(h) : NULL;
    if (!a) return false;
    a->nemitters = 1;
    PsEmitter* e = &a->e[0];
    memset(e, 0, sizeof *e);
    snprintf(e->name, sizeof e->name, "Puff");
    e->on = 1, e->seed = 1;
    // (the burst at a time of its own: a slot another emitter used, holding a birth at the same time and index, is taken
    // for this one's and keeps its place, particles.glsl p_birth)
    const struct { int kind, n; float p[8]; } m[] = {
        { PM_SPAWN_BURST, 3, { 1, 0.137f, 0 } }, { PM_LIFETIME, 2, { 10000, 10000 } }, { PM_INIT_VELOCITY, 7, { 0, 0, 1, 0, 0, 0, 0 } }, { PM_INIT_SIZE, 2, { 300, 300 } },
        { PM_INIT_COLOR, 8, { 1, 0.02f, 0.02f, 1, 1, 0.02f, 0.02f, 1 } }, { PM_SPRITE, 8, { 0, 0.05f, 0, 0, 20000, 1, 0, 0 } },
    };
    for (int i = 0; i < (int)(sizeof m / sizeof *m); i++) {
        PsModule* md = ps_add_module(e, m[i].kind);
        if (!md) return false;
        memcpy(md->p, m[i].p, (size_t)m[i].n * sizeof(float));
    }
    ps_touch(a);
    const RenderView* rv = &ed->render_view; // (8 m ahead of the view itself, on the ground)
    const float flat = fmaxf(sqrtf(rv->fwd[0] * rv->fwd[0] + rv->fwd[1] * rv->fwd[1]), 0.1f);
    const float loc[3] = { rv->pos[0] + 800.0f * rv->fwd[0] / flat, rv->pos[1] + 800.0f * rv->fwd[1] / flat, 0.0f }, rot[3] = { 0, 0, 0 };
    printf("[RealEngine] probe: view at %.0f %.0f %.0f fwd %.2f %.2f %.2f, the editor camera %.0f %.0f %.0f\n", rv->pos[0], rv->pos[1], rv->pos[2], rv->fwd[0], rv->fwd[1], rv->fwd[2],
           ed->cam.pos[0], ed->cam.pos[1], ed->cam.pos[2]);
    T.probe = particles_spawn(w, h, loc, rot, false);
    return T.probe != 0;
}
// A grab into T.shot[i] after the picture settled: true once it is there
static bool probe_grab(Editor* ed, int i, double ph) {
    if (ph < 2.0) return false;
    if (!T.asked) {
        const float all[4] = { 0.0f, 0.0f, 100000.0f, 100000.0f };
        ed->vk->grab_ready = false;
        vkctx_request_grab(ed->vk, all);
        T.asked = 1;
        return false;
    }
    if (!ed->vk->grab_ready) return false;
    size_t n = (size_t)ed->vk->grab_w * ed->vk->grab_h * 3;
    if (!T.shot_w) T.shot_w = ed->vk->grab_w, T.shot_h = ed->vk->grab_h;
    if (ed->vk->grab_w == T.shot_w && ed->vk->grab_h == T.shot_h && (T.shot[i] = malloc(n)) != NULL) memcpy(T.shot[i], ed->vk->grab_px, n);
    const char* dir = getenv("REALENGINE_REALISM_SHOT");
    if (dir && T.shot[i]) {
        static const char* const nm[3] = { "soft", "hard", "none" };
        char p[1200];
        snprintf(p, sizeof p, "%s/probe_%s.png", dir, nm[i]);
        vkctx_png_write_rgb(p, T.shot[i], T.shot_w, T.shot_h);
    }
    ed->vk->grab_ready = false, T.asked = 0;
    return true;
}
// How much the puff's own color adds at a pixel: its green over the picture without it (the puff is red, tone mapped to a
// pink core; the bloom's halo, which spills past its edges, is saturated red: little green)
static int probe_core(int i, uint32_t x, uint32_t y) {
    size_t o = ((size_t)y * T.shot_w + x) * 3 + 1;
    int a = T.shot[i][o], b = T.shot[2][o];
    return a > b ? a - b : 0;
}
// The hard puff's lower border is where the ground cuts it: per column, its lowest row of its core, and the largest step
// between two rows around there (soft: the fade spreads it over dozens of rows). Medians of the columns near its middle
static void probe_check(void) {
    CHECK(T.shot[0] && T.shot[1] && T.shot[2], "the soft particles' probe was not photographed");
    if (!T.shot[0] || !T.shot[1] || !T.shot[2]) return;
    // the puff's middle column: the mean x of the hard one's core
    double sx = 0.0, n = 0.0;
    for (uint32_t y = 2; y + 2 < T.shot_h; y += 2)
        for (uint32_t x = 2; x + 2 < T.shot_w; x += 2)
            if (probe_core(1, x, y) > 40) sx += x, n += 1.0;
    CHECK(n > 400.0, "the probe's puff isn't seen (%.0f pixels)", n);
    if (n <= 400.0) return;
    uint32_t mid = (uint32_t)(sx / n);
    double hard[41], soft[41], area[2] = { 0, 0 };
    int nc = 0;
    for (int k = -20; k <= 20; k++) {
        uint32_t x = (uint32_t)((int)mid + k * 3), low = 0;
        for (uint32_t y = 2; y + 2 < T.shot_h; y++)
            if (probe_core(1, x, y) > 40) low = y;
        if (low < 80 || low + 12 >= T.shot_h) continue;
        int mh = 0, ms = 0;
        for (uint32_t y = low - 70; y < low + 8; y++) {
            int dh = probe_core(1, x, y) - probe_core(1, x, y + 2), ds = probe_core(0, x, y) - probe_core(0, x, y + 2);
            if (dh > mh) mh = dh;
            if (ds > ms) ms = ds;
            area[0] += probe_core(0, x, y), area[1] += probe_core(1, x, y);
        }
        hard[nc] = mh, soft[nc] = ms, nc++;
    }
    CHECK(nc >= 20, "the probe's crossing with the ground wasn't found (%d columns)", nc);
    if (nc < 20) return;
    double h = median(hard, nc), s = median(soft, nc);
    printf("[RealEngine] Soft particles' probe: the line where the puff crosses the ground, the largest step of 2 rows: hard %.0f, soft %.0f (of 255); "
           "the soft one keeps %.0f%% of its color above it\n", h, s, 100.0 * area[0] / fmax(area[1], 1.0));
    CHECK(h > 18.0, "the hard puff has no line on the ground (%.0f): the probe measures nothing", h);
    CHECK(s * 3.0 <= h, "soft particles: the line on the ground is still there (%.0f soft, %.0f hard)", s, h);
    CHECK(area[0] > 0.15 * area[1] && area[0] < 0.97 * area[1], "soft particles: the puff above the ground kept %.0f%%", 100.0 * area[0] / fmax(area[1], 1.0));
}
static void dust_step(Editor* ed, World* w, double el, float dt) {
    double ph = el - T.t_phase;
    switch (T.phase) {
    case 0: // over dry soil: dust, no clods
        dust_drive(w, 800.0f, 6500.0f, dt);
        if (getenv("REALENGINE_REALISM_SHOT")) { // (photos: the dust soft, then hard a moment later)
            const double at[2] = { 3.0, 3.35 };
            for (int i = 0; i < 2; i++)
                if (ph >= at[i] && T.asked == i) {
                    char p[1200];
                    snprintf(p, sizeof p, "%s/dust_%s.png", getenv("REALENGINE_REALISM_SHOT"), i ? "hard" : "soft");
                    vkctx_request_shot(ed->vk, p), T.asked = i + 1;
                }
            soft_off(ph >= 3.05 && ph < 3.45);
        }
        if (ph < 3.5) break;
        T.asked = 0, soft_off(false);
        T.f[2] = pget(w, T.a[0], "Work Dust", "Dust"), T.f[3] = pget(w, T.a[0], "Work Dust", "Clods"), T.f[4] = (float)particles_stats()->sprites;
        { // the carriers: a particle system playing, the cloud's fog volume
            uint32_t ps = 0, fv = 0;
            for (uint32_t ai = 0; ai < w->archetype_count; ai++) {
                const EcsArchetype* a = &w->archetypes[ai];
                if (!a->count) continue;
                if (a->mask & COMP_BIT(COMP_PARTICLE_SYSTEM)) {
                    const CParticleSystem* c = ecs_arch_column(a, COMP_PARTICLE_SYSTEM);
                    for (uint32_t r = 0; r < a->count; r++) ps += c[r].active != 0;
                }
                if (a->mask & COMP_BIT(COMP_FOG_VOLUME)) {
                    const CFogVolume* c = ecs_arch_column(a, COMP_FOG_VOLUME);
                    for (uint32_t r = 0; r < a->count; r++) fv += c[r].density > 0.001f;
                }
            }
            T.f[5] = (float)ps, T.f[6] = (float)fv;
        }
        T.phase = 1, T.t_phase = el;
        { CTransform* t = ecs_get(w, T.a[0], COMP_TRANSFORM); t->location[0] = -6500.0f, T.f[15] = 1.0f; }
        break;
    case 1: // over wet soil: clods, no dust
        dust_drive(w, -6500.0f, -800.0f, dt);
        if (ph < 3.0) break;
        T.f[7] = pget(w, T.a[0], "Work Dust", "Dust"), T.f[8] = pget(w, T.a[0], "Work Dust", "Clods");
        T.phase = 2, T.t_phase = el, T.level = 0, T.sub = 0, T.n = 0, T.acc = 0.0, T.wait = 300; // (the dust builds up again: ~2 s)
        { CTransform* t = ecs_get(w, T.a[0], COMP_TRANSFORM); t->location[0] = 800.0f, T.f[15] = 1.0f; }
        break;
    case 2: { // the cost per level: the dust shown (sub 0) and hidden (sub 1), in A/B rounds
        dust_drive(w, 800.0f, 6500.0f, dt);
        int r = ab_frame(3, gpu_frame_ms(), render_stats()->gpu_shadow_ms); // (sub 2: the dust with hard sprites)
        if (r == 2) {
            if (++T.level >= 3) { // then the probe, alone: the tool and the dust hidden
                dust_hide(w, true), soft_off(false), set_level(ed, k_levels[0]);
                CTransform* t = ecs_get(w, T.a[0], COMP_TRANSFORM);
                if (t) t->flags |= TRANSFORM_HIDDEN_GAME;
                CHECK(probe_spawn(ed, w), "the probe's puff was not made");
                T.phase = 3, T.t_phase = el;
                break;
            }
            set_level(ed, k_levels[T.level]);
        }
        if (r) dust_hide(w, T.sub == 1), soft_off(T.sub == 2);
        break;
    }
    case 3: // the probe soft
    case 4: // ... hard
    case 5: // ... gone
        dust_hide(w, true);
        if (!probe_grab(ed, T.phase - 3, ph)) break;
        if (T.phase == 3) soft_off(true);
        if (T.phase == 4) {
            CTransform* t = ecs_get(w, T.probe, COMP_TRANSFORM);
            if (t) t->flags |= TRANSFORM_HIDDEN_GAME;
        }
        if (++T.phase == 6) soft_off(false), T.done = true;
        T.t_phase = el;
        break;
    default: break;
    }
}
static void dust_check(Editor* ed) {
    printf("[RealEngine] Work dust: soil wet %.2f dry %.2f; over dry soil dust %.2f clods %.2f (%.0f sprites, %.0f systems playing, %.0f dust clouds); "
           "over wet soil dust %.2f clods %.2f\n", T.f[0], T.f[1], T.f[2], T.f[3], T.f[4], T.f[5], T.f[6], T.f[7], T.f[8]);
    CHECK(T.f[2] > 0.6f && T.f[3] < 0.01f, "dry soil: dust %.2f, clods %.2f", T.f[2], T.f[3]);
    CHECK(T.f[4] > 50.0f && T.f[5] >= 1.0f && T.f[6] >= 1.0f, "the dust isn't drawn: %.0f sprites, %.0f systems, %.0f clouds", T.f[4], T.f[5], T.f[6]);
    CHECK(T.f[8] > 0.4f && T.f[7] < 0.01f, "wet soil: clods %.2f, dust %.2f", T.f[8], T.f[7]);
    for (int l = 0; l < 3; l++) {
        double d = at1440(ed, -T.dlt[l][1]);
        printf("[RealEngine] Work dust at %s: main pass after the meshes + shadows %.3f ms with, %.3f ms without: +%.3f ms at 1440p (the cloud's froxels +%.3f) (budget %.2f)\n",
               render_scalability_name(k_levels[l]), T.cost[l][0], T.cost[l][1], d, at1440(ed, -T.dsh[l][1]), k_budget[M_DUST][l]);
        CHECK(d <= k_budget[M_DUST][l], "the work dust costs %.3f ms at 1440p on %s (budget %.2f)", d, render_scalability_name(k_levels[l]), k_budget[M_DUST][l]);
        double sd = at1440(ed, -T.dlt[l][2]);
        printf("[RealEngine] Soft particles at %s: %+.3f ms at 1440p over the hard sprites (budget %.2f)\n", render_scalability_name(k_levels[l]), sd, SOFT_BUDGET);
        CHECK(sd <= SOFT_BUDGET, "soft particles cost %.3f ms at 1440p on %s (budget %.2f)", sd, render_scalability_name(k_levels[l]), SOFT_BUDGET);
    }
    probe_check();
    for (int i = 0; i < 3; i++) free(T.shot[i]), T.shot[i] = NULL;
}

// --- tone (N26) ---
#define TONE_SHOTS 6 // 0 no values, 1 the same again, 2 values 0, 3 values 1 with r.LocalTone off, 4 Local Tone 1, 5 Structure 1
static struct {
    Entity vol;
    uint8_t* shot[TONE_SHOTS];
    uint32_t w, h;
    float view_x, view_y, view_w, view_h; // the grabbed rectangle
    double flicker[2], pass_ms[3];
    bool state_ok[TONE_SHOTS];
} TT;

static Entity block(World* w, float x, float y, float z, float sx, float sy, float sz, float albedo) {
    Entity e = post(w, x, y, 1.0f);
    if (!e) return e;
    CStaticMesh* m = ecs_get(w, e, COMP_STATIC_MESH);
    m->base_color[0] = m->base_color[1] = m->base_color[2] = albedo, m->roughness = 0.9f;
    CTransform* t = ecs_get(w, e, COMP_TRANSFORM);
    t->location[0] = x, t->location[1] = y, t->location[2] = z;
    t->scale[0] = sx / 100.0f, t->scale[1] = sy / 100.0f, t->scale[2] = sz / 100.0f;
    return e;
}
static void tone_values(World* w, float local, float structure) {
    CPostProcess* p = ecs_get(w, TT.vol, COMP_POST_PROCESS);
    if (!p) return;
    p->tone.v[PPT_LOCAL_TONE] = local, p->tone.v[PPT_STRUCTURE] = structure;
    p->tone_overrides = 3u;
}
// the picture with nothing that changes by itself: the same bytes frame after frame
static void tone_still(Editor* ed) {
    set_level(ed, 0);
    GiSettings* g = &ed->gi;
    g->tsr_scale = 0.0f, g->ssr = false, g->contact_shadows = false, g->volumetric_fog = false, g->surface_cache = false;
    g->local_tone = true;
}
static bool tone_setup(World* w, Editor* ed) {
    CTransform* st = NULL;
    for (uint32_t ai = 0; ai < w->archetype_count; ai++) { // (the sun from the side: nothing of it into the garage's front)
        const EcsArchetype* a = &w->archetypes[ai];
        if (!a->count || !(a->mask & COMP_BIT(COMP_LIGHT))) continue;
        const CLight* l = ecs_arch_column(a, COMP_LIGHT);
        CTransform* t = ecs_arch_column(a, COMP_TRANSFORM);
        for (uint32_t r = 0; r < a->count; r++)
            if (l[r].type == LIGHT_DIRECTIONAL) st = &t[r];
    }
    if (!st) return false;
    st->rotation[1] = 90.0f;
    // the garage: x -2200..-1500, y -1100..-100, open toward the camera
    block(w, -1850.0f, -600.0f, 310.0f, 700.0f, 1020.0f, 20.0f, 0.4f);
    block(w, -1490.0f, -600.0f, 150.0f, 20.0f, 1020.0f, 300.0f, 0.4f);
    block(w, -1850.0f, -1110.0f, 150.0f, 700.0f, 20.0f, 300.0f, 0.4f);
    block(w, -1850.0f, -90.0f, 150.0f, 700.0f, 20.0f, 300.0f, 0.4f);
    block(w, -1850.0f, -600.0f, 1.0f, 700.0f, 1000.0f, 2.0f, 0.18f);
    for (int i = 0; i < 24; i++)
        for (int j = 0; j < 16; j++) // (40 cm tiles in the sun)
            block(w, -2580.0f + 40.0f * (float)i, 100.0f + 40.0f * (float)j, 1.0f, 40.0f, 40.0f, 2.0f, (i + j) & 1 ? 0.14f : 0.07f);
    TT.vol = actor(w, COMP_BIT(COMP_POST_PROCESS), "Post Process Volume", 0.0f, 0.0f, 0.0f);
    CPostProcess* p = ecs_get(w, TT.vol, COMP_POST_PROCESS);
    if (!p) return false;
    post_volume_defaults(p);
    p->s.v[PP_VIGNETTE] = 0.0f, p->s.v[PP_BLOOM_INTENSITY] = 0.0f, p->s.v[PP_MB_AMOUNT] = 0.0f; // (the measures read the tone alone)
    p->overrides = 1u << PP_VIGNETTE | 1u << PP_BLOOM_INTENSITY | 1u << PP_MB_AMOUNT;
    ed->auto_exposure = false, ed->exposure_ev100 = 12.3f, ed->exposure_comp = 0.0f;
    // the looks write their fields and override bits (no GPU needed)
    for (int k = 0; k < POST_LOOK_COUNT; k++) {
        CPostProcess q;
        post_volume_defaults(&q);
        post_look_apply(&q, (PostLook)k);
        CHECK(post_look_name((PostLook)k) && q.tone_overrides == 3u && (q.overrides >> PP_TEMPERATURE & 1u) && (q.overrides >> PP_GAIN & 1u) &&
                  q.tone.v[PPT_LOCAL_TONE] > 0.0f && q.tone.v[PPT_STRUCTURE] > 0.0f && !(q.overrides >> PP_BLOOM_INTENSITY & 1u),
              "the look %d wrote %08x / %u", k, q.overrides, q.tone_overrides);
    }
    CHECK(post_tone_field_index("local tone") == PPT_LOCAL_TONE && post_tone_field_index("Structure") == PPT_STRUCTURE && post_tone_field_index("Bloom Intensity") < 0 &&
              !post_look_name(POST_LOOK_COUNT), "the tone fields by name");
    GiSettings g = { 0 };
    int msaa = 0;
    for (int l = 0; l < RENDER_SCALABILITY_LEVELS; l++) {
        render_scalability(l, &msaa, &g);
        CHECK(g.local_tone == (l >= 2), "local_tone at %s: %d", render_scalability_name(l), (int)g.local_tone);
    }
    tone_still(ed);
    return true;
}
static void tone_photo(const char* name, const uint8_t* px, uint32_t w, uint32_t h) {
    const char* dir = getenv("REALENGINE_REALISM_SHOT");
    if (!dir) return;
    char p[1200];
    snprintf(p, sizeof p, "%s/tone_%s.png", dir, name);
    vkctx_png_write_rgb(p, px, w, h);
}
// The viewport's picture after wait seconds in this phase: true once it is in ed->vk->grab_px
static bool tone_grab(Editor* ed, double ph, double wait) {
    if (ph < wait) return false;
    if (!T.asked) {
        const RenderView* rv = &ed->render_view;
        TT.view_x = rv->x, TT.view_y = rv->y, TT.view_w = rv->w, TT.view_h = rv->h;
        const float rect[4] = { rv->x, rv->y, rv->w, rv->h };
        ed->vk->grab_ready = false;
        vkctx_request_grab(ed->vk, rect);
        T.asked = 1;
        return false;
    }
    if (!ed->vk->grab_ready) return false;
    ed->vk->grab_ready = false, T.asked = 0;
    return true;
}
static void tone_next(double el) { T.phase++, T.t_phase = el; }
static void tone_step(Editor* ed, World* w, double el) {
    double ph = el - T.t_phase;
    if (T.phase < TONE_SHOTS) {
        if (!tone_grab(ed, ph, T.phase == 0 ? 5.0 : 0.8)) return;
        int i = T.phase;
        size_t n = (size_t)ed->vk->grab_w * ed->vk->grab_h * 3;
        if (!TT.w) TT.w = ed->vk->grab_w, TT.h = ed->vk->grab_h;
        if (ed->vk->grab_w == TT.w && ed->vk->grab_h == TT.h && (TT.shot[i] = malloc(n)) != NULL) memcpy(TT.shot[i], ed->vk->grab_px, n);
        const ToneStats* s = tone_stats();
        TT.state_ok[i] = i >= 4 ? s->on && s->views >= 1 : !s->on && s->views == 0 && s->gpu_ms == 0.0;
        static const char* const nm[TONE_SHOTS] = { "before", "before_again", "zero", "cvar_off", "local", "structure" };
        if (TT.shot[i]) tone_photo(nm[i], TT.shot[i], TT.w, TT.h);
        // the next one's state
        ed->gi.local_tone = i + 1 != 3;
        if (i + 1 == 2) tone_values(w, 0.0f, 0.0f);
        else if (i + 1 == 3) tone_values(w, 1.0f, 1.0f);
        else if (i + 1 == 4) tone_values(w, 1.0f, 0.0f);
        else if (i + 1 == 5) tone_values(w, 0.0f, 1.0f);
        tone_next(el);
        if (T.phase == TONE_SHOTS) tone_values(w, 0.0f, 0.0f), set_level(ed, k_levels[0]);
        return;
    }
    switch (T.phase - TONE_SHOTS) {
    case 0:   // High, off: the flicker's baseline (a still camera)
    case 1: { // ... and with both
        int k = T.phase - TONE_SHOTS;
        if (!T.asked && ph > 4.0 && T.n == 0) render_flicker_reset(), T.n = 1;
        if (ph < 8.0) return;
        if (!T.asked) TT.flicker[k] = render_flicker();
        if (!tone_grab(ed, ph, 8.0)) return;
        tone_photo(k ? "high_after" : "high_before", ed->vk->grab_px, ed->vk->grab_w, ed->vk->grab_h);
        T.n = 0;
        tone_values(w, k ? 0.0f : 1.0f, k ? 0.0f : 1.0f);
        tone_next(el);
        break;
    }
    case 2:
    case 3:
    case 4: { // the looks' photos at High (the test's own overrides kept)
        int k = T.phase - TONE_SHOTS - 2;
        CPostProcess* p = ecs_get(w, TT.vol, COMP_POST_PROCESS);
        if (!p) return;
        if (T.n == 0) post_look_apply(p, (PostLook)k), T.n = 1;
        if (!tone_grab(ed, ph, 1.5)) return;
        static const char* const nm[3] = { "look_late_afternoon", "look_morning", "look_overcast" };
        tone_photo(nm[k], ed->vk->grab_px, ed->vk->grab_w, ed->vk->grab_h);
        T.n = 0;
        tone_next(el);
        if (k == 2) { // then the cost, with the plain grading back
            p->overrides = 1u << PP_VIGNETTE | 1u << PP_BLOOM_INTENSITY | 1u << PP_MB_AMOUNT;
            post_defaults(&p->s);
            p->s.v[PP_VIGNETTE] = 0.0f, p->s.v[PP_BLOOM_INTENSITY] = 0.0f, p->s.v[PP_MB_AMOUNT] = 0.0f;
            tone_values(w, 0.0f, 0.0f);
            T.level = 0, T.sub = 0, T.n = 0, T.round = 0, T.wait = 90;
        }
        break;
    }
    case 5: { // the cost per level: off (sub 0) and both on (sub 1) in A/B rounds
        if (T.sub == 1 && tone_stats()->gpu_ms > TT.pass_ms[T.level < 3 ? T.level : 2]) TT.pass_ms[T.level < 3 ? T.level : 2] = tone_stats()->gpu_ms;
        int r = ab_frame(2, render_stats()->gpu_composite_ms, 0.0); // (the grid's passes, the bloom and the composite)
        if (r == 2) {
            if (++T.level >= 3) {
                T.done = true;
                return;
            }
            set_level(ed, k_levels[T.level]);
        }
        if (r) tone_values(w, T.sub ? 1.0f : 0.0f, T.sub ? 1.0f : 0.0f);
        break;
    }
    default: break;
    }
}

// A patch of the picture (its center and half size as shares of it): the mean and the spread of the pixels' scene light in
// stops (the sRGB and the ACES curve undone: the vignette, the bloom and the grain are off in this test)
typedef struct Patch { float cx, cy, hx, hy; } Patch;
static double scene_of(uint8_t v) {
    double s = v / 255.0, y = s <= 0.04045 ? s / 12.92 : pow((s + 0.055) / 1.055, 2.4);
    if (y > 0.999) y = 0.999;
    double a = 2.51 - 2.43 * y, b = 0.03 - 0.59 * y, c = -0.14 * y;
    return (-b + sqrt(b * b - 4.0 * a * c)) / (2.0 * a) / 0.6;
}
static void patch_stops(const uint8_t* px, Patch q, double* mean, double* spread, double* top) {
    int x0 = (int)((q.cx - q.hx) * TT.w), x1 = (int)((q.cx + q.hx) * TT.w), y0 = (int)((q.cy - q.hy) * TT.h), y1 = (int)((q.cy + q.hy) * TT.h);
    x0 = x0 < 0 ? 0 : x0, y0 = y0 < 0 ? 0 : y0, x1 = x1 > (int)TT.w ? (int)TT.w : x1, y1 = y1 > (int)TT.h ? (int)TT.h : y1;
    double lut[256], s = 0.0, s2 = 0.0, hi = 0.0;
    for (int i = 0; i < 256; i++) lut[i] = scene_of((uint8_t)i);
    int n = 0;
    for (int y = y0; y < y1; y++)
        for (int x = x0; x < x1; x++) {
            const uint8_t* c = px + ((size_t)y * TT.w + x) * 3;
            double l = 0.2126 * lut[c[0]] + 0.7152 * lut[c[1]] + 0.0722 * lut[c[2]], e = log2(l > 1e-4 ? l : 1e-4);
            s += e, s2 += e * e, n++;
            for (int k = 0; k < 3; k++)
                if (c[k] > hi) hi = c[k];
        }
    *mean = n ? s / n : 0.0;
    *spread = n ? sqrt(fmax(s2 / n - *mean * *mean, 0.0)) : 0.0;
    *top = hi;
}
// Where a world point shows in the picture (shares of it)
static Patch patch_at(Editor* ed, float x, float y, float z, float hx, float hy) {
    const RenderView* rv = &ed->render_view;
    float d[3] = { x - rv->pos[0], y - rv->pos[1], z - rv->pos[2] }, f = 0, r = 0, u = 0;
    for (int k = 0; k < 3; k++) f += d[k] * rv->fwd[k], r += d[k] * rv->right[k], u += d[k] * rv->up[k];
    float th = tanf(rv->fov_deg * 0.5f * 3.14159265f / 180.0f), tv = th * rv->h / fmaxf(rv->w, 1.0f);
    f = fmaxf(f, 1.0f);
    Patch p = { 0.5f + 0.5f * r / (f * th), 0.5f - 0.5f * u / (f * tv), hx, hy };
    return p;
}
// FNV-1a of the picture inside its border (the viewport's overlays out)
static uint64_t shot_hash(const uint8_t* px) {
    uint64_t h = 1469598103934665603ull;
    for (uint32_t y = TT.h * 8 / 100; y < TT.h * 92 / 100; y++)
        for (size_t x = (size_t)(TT.w * 4 / 100) * 3; x < (size_t)(TT.w * 96 / 100) * 3; x++) h = (h ^ px[(size_t)y * TT.w * 3 + x]) * 1099511628211ull;
    return h;
}
static void tone_check(Editor* ed) {
    bool all = true;
    for (int i = 0; i < TONE_SHOTS; i++) all &= TT.shot[i] != NULL;
    CHECK(all, "the pictures were not taken");
    if (!all) return;
    uint64_t h[TONE_SHOTS];
    for (int i = 0; i < TONE_SHOTS; i++) h[i] = shot_hash(TT.shot[i]);
    printf("[RealEngine] Structure and Tone, the still picture's hash: no values %016llx, again %016llx, values 0 %016llx, r.LocalTone off %016llx, Local %016llx, Structure %016llx\n",
           (unsigned long long)h[0], (unsigned long long)h[1], (unsigned long long)h[2], (unsigned long long)h[3], (unsigned long long)h[4], (unsigned long long)h[5]);
    CHECK(h[0] == h[1], "the picture is not still: no A/B of its bytes");
    CHECK(h[2] == h[0], "values 0 changed the picture");
    CHECK(h[3] == h[0], "r.LocalTone off with values 1 changed the picture");
    CHECK(h[4] != h[0] && h[5] != h[0], "the tone did nothing");
    for (int i = 0; i < TONE_SHOTS; i++) CHECK(TT.state_ok[i], "picture %d: tone_stats doesn't match (off: nothing recorded; on: a grid a view)", i);
    const Patch sky = { 0.5f, 0.2f, 0.35f, 0.09f };
    const Patch shade = patch_at(ed, -1850.0f, -500.0f, 2.0f, 0.04f, 0.025f);
    const Patch ground = patch_at(ed, -2150.0f, 400.0f, 2.0f, 0.07f, 0.05f);
    double m[3][3], s[3][3], top[3][3]; // [no values, Local, Structure][sky, shade, checker]
    const int pic[3] = { 0, 4, 5 };
    for (int i = 0; i < 3; i++) {
        patch_stops(TT.shot[pic[i]], sky, &m[i][0], &s[i][0], &top[i][0]);
        patch_stops(TT.shot[pic[i]], shade, &m[i][1], &s[i][1], &top[i][1]);
        patch_stops(TT.shot[pic[i]], ground, &m[i][2], &s[i][2], &top[i][2]);
    }
    const double gray = log2(0.18);
    printf("[RealEngine] Scene stops from middle gray without it: sky %+.2f (brightest byte %.0f), garage %+.2f, checker %+.2f (spread %.3f)\n",
           m[0][0] - gray, top[0][0], m[0][1] - gray, m[0][2] - gray, s[0][2]);
    printf("[RealEngine] Local Tone 1: garage %+.2f stop, sky %+.3f stop, checker %+.2f\n", m[1][1] - m[0][1], m[1][0] - m[0][0], m[1][2] - m[0][2]);
    printf("[RealEngine] Structure 1: the checker's spread %.3f -> %.3f stop (x%.2f), mean %+.3f; sky %+.4f stop\n", s[0][2], s[2][2], s[2][2] / fmax(s[0][2], 1e-6),
           m[2][2] - m[0][2], m[2][0] - m[0][0]);
    CHECK(top[0][0] < 250.0 && m[0][0] > gray && m[0][1] < gray - 1.0 && s[0][2] > 0.15,
          "the yard isn't as meant: a bright unclipped sky, a garage in shadow, a checker in the sun");
    CHECK(m[1][1] - m[0][1] >= 0.5, "Local Tone 1 lifted the shadow only %.2f stop", m[1][1] - m[0][1]);
    CHECK(fabs(m[1][0] - m[0][0]) <= 0.1, "Local Tone 1 moved the sky %.3f stop", m[1][0] - m[0][0]);
    CHECK(s[2][2] >= s[0][2] * 1.15, "Structure 1 raised the checker's contrast only x%.2f", s[2][2] / fmax(s[0][2], 1e-6));
    CHECK(fabs(m[2][0] - m[0][0]) < 0.01 && fabs(s[2][0] - s[0][0]) < 0.01, "Structure 1 changed the sky (%+.4f stop, spread %+.4f)", m[2][0] - m[0][0], s[2][0] - s[0][0]);
    { // the halo: the plain ground beside the checker (the green pixels under and left of it) with Structure
        double worst = 0.0;
        for (uint32_t y = TT.h * 72 / 100; y < TT.h * 99 / 100; y += 4)
            for (uint32_t x = TT.w * 2 / 100; x < TT.w * 62 / 100; x += 4) {
                const uint8_t* a = TT.shot[0] + ((size_t)y * TT.w + x) * 3;
                const uint8_t* b = TT.shot[5] + ((size_t)y * TT.w + x) * 3;
                if (a[1] <= a[0] + 3 || a[1] <= a[2] + 20) continue;
                double la = 0.2126 * scene_of(a[0]) + 0.7152 * scene_of(a[1]) + 0.0722 * scene_of(a[2]);
                double lb = 0.2126 * scene_of(b[0]) + 0.7152 * scene_of(b[1]) + 0.0722 * scene_of(b[2]);
                double d = fabs(log2(fmax(lb, 1e-4) / fmax(la, 1e-4)));
                if (d > worst) worst = d;
            }
        printf("[RealEngine] Structure 1 on the plain ground beside the checker (the halo): at most %.3f stop\n", worst);
        CHECK(worst <= 0.13, "Structure draws a halo on the plain ground: %.3f stop", worst);
    }
    printf("[RealEngine] Flicker at High (still camera): off %.5f, on %.5f\n", TT.flicker[0], TT.flicker[1]);
    CHECK(TT.flicker[1] <= TT.flicker[0] * 1.15 + 0.0003, "the flicker got worse: %.5f against %.5f", TT.flicker[1], TT.flicker[0]);
    for (int l = 0; l < 3; l++) {
        double d = at1440(ed, T.dlt[l][1]);
        printf("[RealEngine] Structure and Tone at %s: grid + bloom + composite %.3f ms off, %.3f ms on: %+.3f ms at 1440p (the grid's passes up to %.3f ms) (budget %.2f)\n",
               render_scalability_name(k_levels[l]), T.cost[l][0], T.cost[l][1], d, TT.pass_ms[l], k_budget[M_TONE][l]);
        CHECK(d <= k_budget[M_TONE][l], "Structure and Tone costs %.3f ms at 1440p on %s (budget %.2f)", d, render_scalability_name(k_levels[l]), k_budget[M_TONE][l]);
        CHECK(TT.pass_ms[l] > 0.0, "the grid's passes didn't run on %s", render_scalability_name(k_levels[l]));
    }
    for (int i = 0; i < TONE_SHOTS; i++) free(TT.shot[i]), TT.shot[i] = NULL;
}

// --- fineocc (N25) ---
#define OCC_SHOTS 6 // 0 off, 1 off again, 2 on, 3 off again (all without GTAO); 4 off, 5 on (with it)
#define PEN_CASES 5
#define OCC_CAM -2990.0f, 40.0f, 120.0f, -13.0f // (under the roof's line: the corner's ball whole)
static const struct { bool traced; float angle; } k_pen[PEN_CASES] = { { false, 0.5357f }, { false, 2.0f }, { false, 4.0f }, { true, 2.0f }, { true, 4.0f } };
static const float k_ball[3] = { -2692.0f, -18.0f, 40.0f }, k_open[3] = { -2650.0f, 260.0f, 150.0f };
static struct {
    Entity sun;
    double pen[PEN_CASES], contrast[PEN_CASES], corner[2], open[2];
    Patch cq, whole, oq;
    double all[2];
} OC;

static Entity ball(World* w, const float at[3]) {
    Entity e = block(w, at[0], at[1], at[2], 100.0f, 100.0f, 100.0f, 0.85f);
    if (!e) return e;
    CStaticMesh* m = ecs_get(w, e, COMP_STATIC_MESH);
    m->mesh = SHAPE_SPHERE, m->metallic = 1.0f, m->roughness = 0.7f;
    return e;
}
static void occ_sun(World* w, float pitch, float yaw) {
    CTransform* t = ecs_get(w, OC.sun, COMP_TRANSFORM);
    if (t) t->rotation[0] = pitch, t->rotation[1] = yaw;
}
static void occ_camera(World* w, float x, float y, float z, float pitch) { // (the Play view's Camera: moved)
    CTransform* t = ecs_get(w, T.cam, COMP_TRANSFORM);
    if (t) t->location[0] = x, t->location[1] = y, t->location[2] = z, t->rotation[0] = pitch, t->rotation[1] = 0.0f;
}
static void occ_still(Editor* ed, bool gtao, bool occ) {
    set_level(ed, 0);
    GiSettings* g = &ed->gi;
    g->tsr_scale = 0.0f, g->ssr = false, g->contact_shadows = false, g->volumetric_fog = false, g->surface_cache = false;
    g->gtao = gtao, g->spec_occlusion = occ;
}
static void occ_penumbra_case(Editor* ed, World* w, int i) {
    set_level(ed, 2);
    GiSettings* g = &ed->gi;
    g->tsr_scale = 0.0f, g->gtao = false, g->volumetric_fog = false;
    g->vsm_sun = !k_pen[i].traced, g->vsm_sun_angle = k_pen[i].angle;
    occ_sun(w, -90.0f, 0.0f);
    occ_camera(w, 1850.0f, 0.0f, 150.0f, -38.0f);
}
static bool occ_setup(World* w, Editor* ed) {
    for (uint32_t ai = 0; ai < w->archetype_count; ai++) {
        const EcsArchetype* a = &w->archetypes[ai];
        if (!a->count || !(a->mask & COMP_BIT(COMP_LIGHT))) continue;
        const CLight* l = ecs_arch_column(a, COMP_LIGHT);
        for (uint32_t r = 0; r < a->count; r++)
            if (l[r].type == LIGHT_DIRECTIONAL) OC.sun = ecs_arch_entities(a)[r];
    }
    if (!OC.sun) return false;
    occ_sun(w, -40.0f, 90.0f); // (from -y: the corner's side wall and roof keep the sun off its ball)
    // the corner: the back wall's face at x -2640, the side wall's at y -70, the roof at 2 m; the ball 2 cm from the walls,
    // its bottom 10 cm under the floor (a crease all around: its contact)
    block(w, -2630.0f, 40.0f, 100.0f, 20.0f, 260.0f, 200.0f, 0.2f);
    block(w, -2760.0f, -80.0f, 100.0f, 260.0f, 20.0f, 200.0f, 0.2f);
    block(w, -2760.0f, 30.0f, 210.0f, 280.0f, 240.0f, 20.0f, 0.2f);
    ball(w, k_ball), ball(w, k_open);
    // the penumbra's edge: a slab 2 m up over y < 0, 40 m ahead of the corner
    block(w, 2100.0f, -300.0f, 201.0f, 600.0f, 600.0f, 2.0f, 0.2f);
    TT.vol = actor(w, COMP_BIT(COMP_POST_PROCESS), "Post Process Volume", 0.0f, 0.0f, 0.0f);
    CPostProcess* p = ecs_get(w, TT.vol, COMP_POST_PROCESS);
    if (!p) return false;
    post_volume_defaults(p);
    p->s.v[PP_VIGNETTE] = 0.0f, p->s.v[PP_BLOOM_INTENSITY] = 0.0f, p->s.v[PP_MB_AMOUNT] = 0.0f;
    p->overrides = 1u << PP_VIGNETTE | 1u << PP_BLOOM_INTENSITY | 1u << PP_MB_AMOUNT;
    ed->auto_exposure = false, ed->exposure_ev100 = 12.0f, ed->exposure_comp = 0.0f;
    GiSettings g = { 0 };
    int msaa = 0;
    for (int l = 0; l < RENDER_SCALABILITY_LEVELS; l++) {
        render_scalability(l, &msaa, &g);
        CHECK(g.spec_occlusion == (l >= 2), "spec_occlusion at %s: %d", render_scalability_name(l), (int)g.spec_occlusion);
    }
    T.cam = actor(w, COMP_BIT(COMP_CAMERA), "Camera", 0.0f, 0.0f, 0.0f);
    CCamera* c = ecs_get(w, T.cam, COMP_CAMERA);
    if (!c) return false;
    c->fov_deg = 90.0f, c->auto_activate = 1;
    occ_camera(w, OCC_CAM);
    occ_still(ed, false, false);
    return true;
}
static void occ_photo(const char* name, const uint8_t* px, uint32_t w, uint32_t h) {
    const char* dir = getenv("REALENGINE_REALISM_SHOT");
    if (!dir) return;
    char p[1200];
    snprintf(p, sizeof p, "%s/fineocc_%s.png", dir, name);
    vkctx_png_write_rgb(p, px, w, h);
}
static double scene_y(const uint8_t* c) { return 0.2126 * scene_of(c[0]) + 0.7152 * scene_of(c[1]) + 0.0722 * scene_of(c[2]); }
static double patch_linear(const uint8_t* px, Patch q) {
    int x0 = (int)((q.cx - q.hx) * TT.w), x1 = (int)((q.cx + q.hx) * TT.w), y0 = (int)((q.cy - q.hy) * TT.h), y1 = (int)((q.cy + q.hy) * TT.h);
    double s = 0.0;
    int n = 0;
    for (int y = y0 < 0 ? 0 : y0; y < y1 && y < (int)TT.h; y++)
        for (int x = x0 < 0 ? 0 : x0; x < x1 && x < (int)TT.w; x++) s += scene_y(px + ((size_t)y * TT.w + x) * 3), n++;
    return n ? s / n : 0.0;
}
// a point of a ball's surface, toward (x, y, z) from its center, and the patch around it
static Patch ball_patch(Editor* ed, const float c[3], float x, float y, float z, float hx, float hy) {
    float k = 50.0f / sqrtf(x * x + y * y + z * z);
    return patch_at(ed, c[0] + x * k, c[1] + y * k, c[2] + z * k, hx, hy);
}
// The penumbra's full width (cm) on the ground under the edge (y 0, lit past it): the profile across it, 0.25 cm steps
// of 20 cm of ground each side, each averaged along 60 cm of the edge; 10-90% of the way from shadow to lit
static double penumbra_width(Editor* ed, const uint8_t* px, double* contrast) {
    enum { N = 161 };
    double v[N];
    for (int i = 0; i < N; i++) {
        float y = -20.0f + 0.25f * (float)i;
        double s = 0.0;
        int n = 0;
        for (float x = 1985.0f; x <= 2045.0f; x += 0.5f) { // (the ground ahead of the camera, under the slab's edge)
            Patch q = patch_at(ed, x, y, 0.0f, 0.0f, 0.0f);
            float fx = q.cx * (float)TT.w - 0.5f, fy = q.cy * (float)TT.h - 0.5f;
            int ix = (int)floorf(fx), iy = (int)floorf(fy);
            if (ix < 0 || iy < 0 || ix + 1 >= (int)TT.w || iy + 1 >= (int)TT.h) continue;
            double ax = fx - (float)ix, ay = fy - (float)iy;
            const uint8_t* c = px + ((size_t)iy * TT.w + ix) * 3;
            s += (scene_y(c) * (1.0 - ax) + scene_y(c + 3) * ax) * (1.0 - ay) + (scene_y(c + TT.w * 3) * (1.0 - ax) + scene_y(c + TT.w * 3 + 3) * ax) * ay;
            n++;
        }
        v[i] = n ? s / n : 0.0;
    }
    double a = 0.0, b = 0.0;
    for (int i = 0; i < 24; i++) a += v[i] / 24.0, b += v[N - 1 - i] / 24.0;
    bool up = b > a; // (which side is the lit one)
    double lo = up ? a : b, hi = up ? b : a, at[2] = { 0.0, 0.0 };
    *contrast = hi / fmax(lo, 1e-4);
    for (int k = 0; k < 2; k++) {
        double level = lo + (k ? 0.9 : 0.1) * (hi - lo);
        for (int j = 1; j < N; j++) { // (from the shadow side)
            int i = up ? j : N - 1 - j, prev = up ? i - 1 : i + 1;
            if (v[i] >= level) {
                double t = (level - v[prev]) / fmax(v[i] - v[prev], 1e-9);
                at[k] = 0.25 * (j - 1 + (t < 0.0 ? 0.0 : t > 1.0 ? 1.0 : t));
                break;
            }
        }
    }
    return (at[1] - at[0]) * 2.0 / 1.374;
}
static void occ_step(Editor* ed, World* w, double el) {
    double ph = el - T.t_phase;
    if (T.phase < OCC_SHOTS) {
        if (!tone_grab(ed, ph, T.phase == 0 ? 7.0 : 1.5)) return;
        int i = T.phase;
        size_t n = (size_t)ed->vk->grab_w * ed->vk->grab_h * 3;
        if (!TT.w) TT.w = ed->vk->grab_w, TT.h = ed->vk->grab_h;
        if (ed->vk->grab_w == TT.w && ed->vk->grab_h == TT.h && (TT.shot[i] = malloc(n)) != NULL) memcpy(TT.shot[i], ed->vk->grab_px, n);
        static const char* const nm[OCC_SHOTS] = { "still_off", "still_off_again", "still_on", "still_off_after", "off", "on" };
        if (TT.shot[i]) occ_photo(nm[i], TT.shot[i], TT.w, TT.h);
        // (the corner's patches by this camera: the penumbra moves it)
        OC.cq = ball_patch(ed, k_ball, -0.66f, 0.0f, -0.75f, 0.02f, 0.005f); // (just over the crease with the floor, facing the camera)
        OC.whole = ball_patch(ed, k_ball, -0.97f, 0.19f, 0.15f, 0.04f, 0.062f); // (the square inside its outline)
        OC.oq = ball_patch(ed, k_open, -0.75f, -0.35f, 0.45f, 0.012f, 0.016f); // (up, toward the sun and the camera)
        int next = i + 1;
        if (next < OCC_SHOTS) occ_still(ed, next >= 4, next == 2 || next == 5);
        tone_next(el);
        if (next == OCC_SHOTS) set_level(ed, k_levels[0]), ed->gi.spec_occlusion = false;
        return;
    }
    int k = T.phase - OCC_SHOTS;
    if (k < 2) { // the photos at High as it ships: off, on
        if (!tone_grab(ed, ph, 8.0)) return;
        occ_photo(k ? "high_after" : "high_before", ed->vk->grab_px, ed->vk->grab_w, ed->vk->grab_h);
        ed->gi.spec_occlusion = true;
        tone_next(el);
        if (k == 1) occ_penumbra_case(ed, w, 0);
        return;
    }
    k -= 2;
    if (k < PEN_CASES) {
        if (!tone_grab(ed, ph, k == 0 ? 5.0 : 3.0)) return;
        char nm[64];
        snprintf(nm, sizeof nm, "penumbra_%s_%.2f", k_pen[k].traced ? "traced" : "maps", k_pen[k].angle);
        occ_photo(nm, ed->vk->grab_px, ed->vk->grab_w, ed->vk->grab_h);
        if (ed->vk->grab_w == TT.w && ed->vk->grab_h == TT.h) OC.pen[k] = penumbra_width(ed, ed->vk->grab_px, &OC.contrast[k]);
        tone_next(el);
        if (k + 1 < PEN_CASES) {
            occ_penumbra_case(ed, w, k + 1);
            return;
        }
        occ_sun(w, -40.0f, 90.0f);
        occ_camera(w, OCC_CAM);
        ed->gi.vsm_sun_angle = 0.5357f;
        set_level(ed, k_levels[0]);
        ed->gi.spec_occlusion = false;
        T.level = 0, T.sub = 0, T.n = 0, T.round = 0, T.wait = 90;
        return;
    }
    // the cost per level: off (sub 0) and on (sub 1) in A/B rounds
    int r = ab_frame(2, render_stats()->gpu_main_ms + render_stats()->gpu_gtao_ms, 0.0);
    if (r == 2) {
        if (++T.level >= 3) {
            T.done = true;
            return;
        }
        set_level(ed, k_levels[T.level]);
    }
    if (r) ed->gi.spec_occlusion = T.sub != 0;
}
static void occ_check(Editor* ed) {
    bool all = true;
    for (int i = 0; i < OCC_SHOTS; i++) all &= TT.shot[i] != NULL;
    CHECK(all, "the pictures were not taken");
    if (!all) return;
    uint64_t h[OCC_SHOTS];
    for (int i = 0; i < OCC_SHOTS; i++) h[i] = shot_hash(TT.shot[i]);
    printf("[RealEngine] Specular occlusion, the still picture's hash without GTAO: off %016llx, again %016llx, on %016llx, off after %016llx\n",
           (unsigned long long)h[0], (unsigned long long)h[1], (unsigned long long)h[2], (unsigned long long)h[3]);
    CHECK(h[0] == h[1], "the picture is not still: no A/B of its bytes");
    CHECK(h[3] == h[0], "r.SpecularOcclusion off after on didn't give the same bytes");
    for (int i = 0; i < 2; i++) {
        OC.corner[i] = patch_linear(TT.shot[4 + i], OC.cq), OC.open[i] = patch_linear(TT.shot[4 + i], OC.oq);
        OC.all[i] = patch_linear(TT.shot[4 + i], OC.whole);
    }
    printf("[RealEngine] Specular occlusion: the square inside the corner ball's outline %.4f -> %.4f (%+.1f%%)\n", OC.all[0], OC.all[1],
           100.0 * (OC.all[1] / fmax(OC.all[0], 1e-6) - 1.0));
    printf("[RealEngine] Specular occlusion: the corner ball's contact with the floor (patch %.3f %.3f) %.4f -> %.4f (%+.1f%%); the open ball's lit side (%.3f %.3f) %.4f -> %.4f (%+.2f%%)\n",
           OC.cq.cx, OC.cq.cy, OC.corner[0], OC.corner[1], 100.0 * (OC.corner[1] / fmax(OC.corner[0], 1e-6) - 1.0), OC.oq.cx, OC.oq.cy, OC.open[0], OC.open[1],
           100.0 * (OC.open[1] / fmax(OC.open[0], 1e-6) - 1.0));
    CHECK(OC.corner[0] > 0.004, "the corner's patch is black without it (%.4f): nothing to measure", OC.corner[0]);
    CHECK(OC.corner[1] <= OC.corner[0] * 0.70, "the contact's specular only %.1f%% lower (30%%+)", 100.0 * (1.0 - OC.corner[1] / fmax(OC.corner[0], 1e-6)));
    CHECK(fabs(OC.open[1] / fmax(OC.open[0], 1e-6) - 1.0) <= 0.02, "the lit side moved %.2f%%", 100.0 * (OC.open[1] / fmax(OC.open[0], 1e-6) - 1.0));
    for (int i = 0; i < PEN_CASES; i++) {
        double want = 200.0 * tan(k_pen[i].angle * 3.14159265 / 180.0);
        printf("[RealEngine] Sun penumbra 2 m under the edge, %s, %.2f deg: %.2f cm (2 m x tan: %.2f cm, %+.0f%%), lit / shadow %.2f\n",
               k_pen[i].traced ? "traced" : "maps (PCSS)", k_pen[i].angle, OC.pen[i], want, 100.0 * (OC.pen[i] / want - 1.0), OC.contrast[i]);
        CHECK(OC.contrast[i] > 1.5, "case %d: no shadow edge (%.2f)", i, OC.contrast[i]);
        if (k_pen[i].angle > 1.0f) // (the real sun's 1.9 cm: under the maps' filter and the picture's pixels, printed alone)
            CHECK(fabs(OC.pen[i] / want - 1.0) <= 0.25, "case %d: the penumbra is %.2f cm, %.2f expected", i, OC.pen[i], want);
    }
    CHECK(OC.pen[0] < OC.pen[1] && OC.pen[1] < OC.pen[2] && OC.pen[3] < OC.pen[4], "the penumbra doesn't grow with the sun");
    for (int l = 0; l < 3; l++) {
        double d = at1440(ed, T.dlt[l][1]);
        printf("[RealEngine] Specular occlusion at %s: main pass + GTAO %.3f ms off: %+.3f ms at 1440p (budget %.2f)\n", render_scalability_name(k_levels[l]), T.cost[l][0], d,
               k_budget[M_OCC][l]);
        CHECK(d <= k_budget[M_OCC][l], "specular occlusion costs %.3f ms at 1440p on %s (budget %.2f)", d, render_scalability_name(k_levels[l]), k_budget[M_OCC][l]);
    }
    for (int i = 0; i < TONE_SHOTS; i++) free(TT.shot[i]), TT.shot[i] = NULL;
}

// --- skyocc (N24) ---
#define SKY_SHOTS 4  // 0 off, 1 off again, 2 on, 3 off again (the still picture)
#define HAZE_SHOTS 3 // 0 Field Haze 0, 1 Field Haze 0.006, 2 0 again
#define HAZE_ON 0.0015f
static struct {
    Entity sun, fog;
    uint8_t* haze[HAZE_SHOTS];
    float ref_floor, ref_probe, ref_crest, rim_z;
    bool got_floor, got_crest, off_before;
    uint32_t runs0, sun_runs0, runs1, sun_runs1, sky_res;
    double pass_ms, high[2];
} SK;

static void sky_still(Editor* ed, float occ) {
    // (High's shaders with everything traced or accumulated off: Low's GI fallback takes the landscape chunks' boxes for
    // walls and leaves the bowl's floor black)
    set_level(ed, 2);
    GiSettings* g = &ed->gi;
    g->tsr_scale = 0.0f, g->ssr = false, g->contact_shadows = false, g->volumetric_fog = false, g->surface_cache = false;
    g->gtao = false, g->spec_occlusion = false, g->probes = false, g->reflections = false, g->rt_shadows = false;
    g->restir_gi = false, g->contact_ao = false, g->vrs = false, g->screen_clouds = false, g->local_tone = false;
    g->far_shadow = true, g->far_res = 1024, g->far_sky_occ = occ;
}
static bool sky_setup(World* w, Editor* ed) {
    for (uint32_t ai = 0; ai < w->archetype_count; ai++) {
        const EcsArchetype* a = &w->archetypes[ai];
        if (!a->count || !(a->mask & COMP_BIT(COMP_LIGHT))) continue;
        const CLight* l = ecs_arch_column(a, COMP_LIGHT);
        for (uint32_t r = 0; r < a->count; r++)
            if (l[r].type == LIGHT_DIRECTIONAL) SK.sun = ecs_arch_entities(a)[r];
    }
    if (!SK.sun) return false;
    // (a low sun: under the rim's horizon, the floor lit by the sky alone)
    ((CTransform*)ecs_get(w, SK.sun, COMP_TRANSFORM))->rotation[0] = -14.0f;
    TT.vol = actor(w, COMP_BIT(COMP_POST_PROCESS), "Post Process Volume", 0.0f, 0.0f, 0.0f);
    CPostProcess* p = ecs_get(w, TT.vol, COMP_POST_PROCESS);
    if (!p) return false;
    post_volume_defaults(p);
    p->s.v[PP_VIGNETTE] = 0.0f, p->s.v[PP_BLOOM_INTENSITY] = 0.0f, p->s.v[PP_MB_AMOUNT] = 0.0f;
    p->overrides = 1u << PP_VIGNETTE | 1u << PP_BLOOM_INTENSITY | 1u << PP_MB_AMOUNT;
    ed->auto_exposure = false, ed->exposure_ev100 = 8.0f, ed->exposure_comp = 0.0f;
    GiSettings g = { 0 };
    int msaa = 0;
    for (int l = 0; l < RENDER_SCALABILITY_LEVELS; l++) {
        render_scalability(l, &msaa, &g);
        CHECK(g.far_sky_occ == (l >= 2 ? 1.0f : 0.0f), "far_sky_occ at %s: %.2f", render_scalability_name(l), g.far_sky_occ);
    }
    T.cam = actor(w, COMP_BIT(COMP_CAMERA), "Camera", -2500.0f, 0.0f, 900.0f);
    CCamera* c = ecs_get(w, T.cam, COMP_CAMERA);
    CTransform* t = ecs_get(w, T.cam, COMP_TRANSFORM);
    if (!c || !t) return false;
    c->fov_deg = 90.0f, c->auto_activate = 1;
    t->rotation[0] = -14.0f, t->rotation[1] = 0.0f;
    sky_still(ed, 0.0f);
    return true;
}
static void sky_photo(const char* name, const uint8_t* px, uint32_t w, uint32_t h) {
    const char* dir = getenv("REALENGINE_REALISM_SHOT");
    if (!dir) return;
    char p[1200];
    snprintf(p, sizeof p, "%s/skyocc_%s.png", dir, name);
    vkctx_png_write_rgb(p, px, w, h);
}
static uint8_t* sky_keep(Editor* ed) {
    size_t n = (size_t)ed->vk->grab_w * ed->vk->grab_h * 3;
    if (!TT.w) TT.w = ed->vk->grab_w, TT.h = ed->vk->grab_h;
    if (ed->vk->grab_w != TT.w || ed->vk->grab_h != TT.h) return NULL;
    uint8_t* px = malloc(n);
    if (px) memcpy(px, ed->vk->grab_px, n);
    return px;
}
static void sky_step(Editor* ed, World* w, double el) {
    double ph = el - T.t_phase;
    if (T.phase < SKY_SHOTS) {
        if (!tone_grab(ed, ph, T.phase == 0 ? 14.0 : 2.5)) return;
        int i = T.phase;
        static const char* const nm[SKY_SHOTS] = { "still_off", "still_off_again", "still_on", "still_off_after" };
        if ((TT.shot[i] = sky_keep(ed)) != NULL) sky_photo(nm[i], TT.shot[i], TT.w, TT.h);
        const FarviewStats* fv = farview_stats();
        const float floor_at[3] = { 0.0f, 0.0f, 0.0f }, crest_at[3] = { 25000.0f, 0.0f, SKY_RIM_CM };
        float v = 0.0f;
        if (i == 1) SK.off_before = !farview_sky_at(floor_at, &v) && v == 1.0f && !fv->sky_on && fv->sky_runs == 0;
        if (i == 2) {
            SK.got_floor = farview_sky_at(floor_at, &SK.ref_floor);
            SK.got_crest = farview_sky_at(crest_at, &SK.ref_crest);
            landscape_height(25000.0f, 0.0f, &SK.rim_z);
            SK.runs0 = fv->sky_runs, SK.sun_runs0 = fv->shadow_runs, SK.sky_res = fv->sky_res, SK.pass_ms = fv->shadow_gpu_ms;
        }
        if (i + 1 < SKY_SHOTS) sky_still(ed, i + 1 == 2 ? 1.0f : 0.0f);
        tone_next(el);
        if (T.phase == SKY_SHOTS) set_level(ed, k_levels[0]), ed->gi.far_sky_occ = 0.0f;
        return;
    }
    switch (T.phase - SKY_SHOTS) {
    case 0:   // High as it ships: off
    case 1: { // ... on
        int k = T.phase - SKY_SHOTS;
        if (!tone_grab(ed, ph, 9.0)) return;
        sky_photo(k ? "high_after" : "high_before", ed->vk->grab_px, ed->vk->grab_w, ed->vk->grab_h);
        if (!TT.w) TT.w = ed->vk->grab_w, TT.h = ed->vk->grab_h;
        SK.high[k] = patch_linear(ed->vk->grab_px, patch_at(ed, 0.0f, 0.0f, 0.0f, 0.03f, 0.02f));
        if (!k) ed->gi.far_sky_occ = 1.0f;
        else { // the sun turns: the horizon pass again, never the sky's
            CTransform* t = ecs_get(w, SK.sun, COMP_TRANSFORM);
            if (t) t->rotation[1] += 4.0f;
        }
        tone_next(el);
        break;
    }
    case 2: { // the sky's runs after the sun turned; then the fog
        if (ph < 2.0) return;
        SK.runs1 = farview_stats()->sky_runs, SK.sun_runs1 = farview_stats()->shadow_runs;
        SK.fog = actor(w, COMP_BIT(COMP_FOG), "Height Fog", 0.0f, 0.0f, 0.0f);
        CFog* f = ecs_get(w, SK.fog, COMP_FOG);
        if (!f) return;
        f->density = 0.0002f, f->height_falloff = 0.01f, f->albedo[0] = f->albedo[1] = f->albedo[2] = 0.9f;
        f->max_opacity = 1.0f, f->volumetric = 0, f->sky_atmosphere_ambient = 1.0f, f->field_haze = 0.0f;
        sky_still(ed, 0.0f);
        tone_next(el);
        break;
    }
    case 3:
    case 4:
    case 5: { // Field Haze 0, on, 0 again
        int k = T.phase - SKY_SHOTS - 3;
        if (!tone_grab(ed, ph, k == 0 ? 5.0 : 3.0)) return;
        static const char* const nm[HAZE_SHOTS] = { "haze_off", "haze_on", "haze_off_after" };
        if ((SK.haze[k] = sky_keep(ed)) != NULL) sky_photo(nm[k], SK.haze[k], TT.w, TT.h);
        CFog* f = ecs_get(w, SK.fog, COMP_FOG);
        if (f) f->field_haze = k == 0 ? HAZE_ON : 0.0f;
        tone_next(el);
        if (k == HAZE_SHOTS - 1) {
            ecs_destroy(w, SK.fog);
            set_level(ed, k_levels[0]);
            ed->gi.far_sky_occ = 0.0f;
            T.level = 0, T.sub = 0, T.n = 0, T.round = 0, T.wait = 120;
        }
        break;
    }
    case 6: { // the cost per level: off (sub 0) and on (sub 1) in A/B rounds
        int r = ab_frame(2, render_stats()->gpu_main_ms + render_stats()->gpu_gi_ms, 0.0);
        if (r == 2) {
            if (++T.level >= 3) {
                T.done = true;
                return;
            }
            set_level(ed, k_levels[T.level]);
        }
        if (r) ed->gi.far_sky_occ = T.sub ? 1.0f : 0.0f;
        break;
    }
    default: break;
    }
}
static void sky_check(Editor* ed) {
    bool all = true;
    for (int i = 0; i < SKY_SHOTS; i++) all &= TT.shot[i] != NULL;
    for (int i = 0; i < HAZE_SHOTS; i++) all &= SK.haze[i] != NULL;
    CHECK(all, "the pictures were not taken");
    if (!all) return;
    uint64_t h[SKY_SHOTS], hz[HAZE_SHOTS];
    for (int i = 0; i < SKY_SHOTS; i++) h[i] = shot_hash(TT.shot[i]);
    for (int i = 0; i < HAZE_SHOTS; i++) hz[i] = shot_hash(SK.haze[i]);
    printf("[RealEngine] Terrain sky occlusion, the still picture's hash: off %016llx, again %016llx, on %016llx, off after %016llx\n",
           (unsigned long long)h[0], (unsigned long long)h[1], (unsigned long long)h[2], (unsigned long long)h[3]);
    CHECK(h[0] == h[1], "the picture is not still: no A/B of its bytes");
    CHECK(h[3] == h[0], "r.SkyOcclusion.Terrain off after on didn't give the same bytes");
    CHECK(h[2] != h[0], "the sky occlusion did nothing");
    CHECK(SK.off_before, "off: farview_sky_at or the stats say it is on, or its pass ran");
    printf("[RealEngine] Terrain sky occlusion: %u texels a side, farview_sky_at floor %.3f, crest %.3f (rim %.0f cm), the pass's GPU time (with the horizon's) %.3f ms; "
           "sky runs %u -> %u, horizon runs %u -> %u after the sun turned\n", SK.sky_res, SK.ref_floor, SK.ref_crest, SK.rim_z, SK.pass_ms, SK.runs0, SK.runs1, SK.sun_runs0, SK.sun_runs1);
    CHECK(SK.got_floor && SK.ref_floor >= 0.55f && SK.ref_floor <= 0.8f, "the valley's floor sees %.3f of the sky (0.55..0.8)", SK.ref_floor);
    CHECK(SK.got_crest && SK.ref_crest > 0.95f, "the crest sees %.3f of the sky (> 0.95)", SK.ref_crest);
    CHECK(SK.runs0 == 1 && SK.runs1 == 1, "the sky's pass ran %u then %u times (once: the heightfield alone)", SK.runs0, SK.runs1);
    CHECK(SK.sun_runs1 > SK.sun_runs0, "the sun turned and the horizon's pass didn't run");
    const Patch fq = patch_at(ed, 0.0f, 0.0f, 0.0f, 0.03f, 0.02f);
    double off = patch_linear(TT.shot[0], fq), on = patch_linear(TT.shot[2], fq), ratio = on / fmax(off, 1e-6);
    printf("[RealEngine] Terrain sky occlusion: the floor's sky light (patch %.3f %.3f) %.4f -> %.4f: x%.3f (farview_sky_at x%.3f, %+.1f%%); darker by %.3f (%.3f)\n", fq.cx, fq.cy, off, on,
           ratio, SK.ref_floor, 100.0 * (ratio / SK.ref_floor - 1.0), 1.0 - ratio, 1.0 - SK.ref_floor);
    printf("[RealEngine] Terrain sky occlusion at High as it ships (probes): the floor %.4f -> %.4f (x%.3f)\n", SK.high[0], SK.high[1], SK.high[1] / fmax(SK.high[0], 1e-6));
    CHECK(off > 0.01, "the floor is black without it (%.4f): nothing to measure", off);
    // (darker by the hidden share: both the light left and what was taken, +-10%)
    CHECK(fabs(ratio / SK.ref_floor - 1.0) <= 0.1 && fabs((1.0 - ratio) / fmax(1.0 - SK.ref_floor, 1e-3) - 1.0) <= 0.1,
          "the floor's sky light x%.3f, farview_sky_at %.3f: darker by %.3f, %.3f expected (+-10%%)", ratio, SK.ref_floor, 1.0 - ratio, 1.0 - SK.ref_floor);
    const Patch nearq = patch_at(ed, -1200.0f, 0.0f, 0.0f, 0.03f, 0.02f), farq = patch_at(ed, 13500.0f, 0.0f, 3890.0f, 0.04f, 0.02f);
    // (the scene's light the haze changed: bytes would weigh a dark surface's change more)
    double dn = fabs(patch_linear(SK.haze[1], nearq) - patch_linear(SK.haze[0], nearq)), df = fabs(patch_linear(SK.haze[1], farq) - patch_linear(SK.haze[0], farq));
    printf("[RealEngine] Field Haze %.3f /m over dry soil: the picture's light changed %.4f near (%.3f %.3f), %.4f far (%.3f %.3f); hash 0 %016llx, on %016llx, 0 again %016llx\n", HAZE_ON, dn,
           nearq.cx, nearq.cy, df, farq.cx, farq.cy, (unsigned long long)hz[0], (unsigned long long)hz[1], (unsigned long long)hz[2]);
    CHECK(hz[2] == hz[0], "Field Haze back to 0 didn't give the same bytes");
    CHECK(df >= 0.005 && df >= dn * 2.0, "Field Haze isn't thicker far away: %.4f near, %.4f far", dn, df);
    for (int l = 0; l < 3; l++) {
        double d = at1440(ed, T.dlt[l][1]);
        printf("[RealEngine] Terrain sky occlusion at %s: main pass + GI %.3f ms off: %+.3f ms at 1440p (budget %.2f)\n", render_scalability_name(k_levels[l]), T.cost[l][0], d,
               k_budget[M_SKY][l]);
        CHECK(d <= k_budget[M_SKY][l], "the sky occlusion costs %.3f ms at 1440p on %s (budget %.2f)", d, render_scalability_name(k_levels[l]), k_budget[M_SKY][l]);
    }
    for (int i = 0; i < SKY_SHOTS; i++) free(TT.shot[i]), TT.shot[i] = NULL;
    for (int i = 0; i < HAZE_SHOTS; i++) free(SK.haze[i]), SK.haze[i] = NULL;
}

static void step(Editor* ed, double dt) {
    World* w = &ed->world;
    T.frame++;
    double now = re_time_seconds();
    if (T.frame == 1) T.t0 = now;
    double el = now - T.t0;
    if (T.done || T.frame < 3) return;
    switch (T.mode) {
    case M_DOF: dof_step(ed, w, el, (float)dt); break;
    case M_FOG: fog_step(ed, w, el); break;
    case M_DUST: dust_step(ed, w, el, (float)dt); break;
    case M_TONE: tone_step(ed, w, el); break;
    case M_OCC: occ_step(ed, w, el); break;
    case M_SKY: sky_step(ed, w, el); break;
    default: break;
    }
}

bool realism_test_setup(Editor* ed, const char* mode) {
    memset(&T, 0, sizeof T);
    memset(&TT, 0, sizeof TT);
    memset(&OC, 0, sizeof OC);
    memset(&SK, 0, sizeof SK);
    for (int i = 1; i <= M_SKY; i++)
        if (!strcmp(mode, k_mode[i])) T.mode = i;
    if (!T.mode) {
        printf("[RealEngine] FAIL: realism_test: no such mode %s\n", mode);
        return false;
    }
    if (!world_make(ed, T.mode == M_FOG || T.mode == M_DUST)) { // (a farm's height fog: the field fog's and the dust cloud's froxels)
        printf("[RealEngine] FAIL: realism_test: the landscape's Ground Field was not made\n");
        return false;
    }
    World* w = &ed->world;
    render_set_detail(true); // (the main pass after its meshes: the particles)
    set_level(ed, k_levels[0]);
    T.wait = 90; // (the first measure after the level settles)
    bool ok = T.mode == M_DOF ? dof_setup(w, ed) : T.mode == M_FOG ? fog_setup(w) : T.mode == M_TONE ? tone_setup(w, ed)
              : T.mode == M_OCC ? occ_setup(w, ed) : T.mode == M_SKY ? sky_setup(w, ed) : dust_setup(w);
    if (!ok || T.fail) return false;
    ed->test_step = step;
    editor_play(ed, 0.0);
    return true;
}

bool realism_test_check(Editor* ed) {
    if (getenv("REALENGINE_REALISM_SHOT") && T.mode == M_DOF) return T.done;
    CHECK(T.done, "the test's time was not reached (phase %d, level %d)", T.phase, T.level);
    if (!T.fail) switch (T.mode) {
        case M_DOF: dof_check(ed); break;
        case M_FOG: fog_check(ed); break;
        case M_DUST: dust_check(ed); break;
        case M_TONE: tone_check(ed); break;
        case M_OCC: occ_check(ed); break;
        case M_SKY: sky_check(ed); break;
        default: break;
        }
    if (!T.fail) printf("[RealEngine] realism_test %s: PASSED\n", k_mode[T.mode]);
    return !T.fail;
}
