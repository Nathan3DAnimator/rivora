// (2026-11-26, N2) The Ground Field (--ground-field-test, the suite's ground_field; notas-dev/landscape.md "Ground Field"),
// on a flat 60 m landscape:
//   1. the editor: an untouched cell's state; a plow strip (Plowed inside, furrows along it, Raw beside it), a wheel's rut
//      (sunk, compacted), wet soil, the coverage of the strip; the brushes' time;
//   2. the file: the field written to its .rgf, everything dropped and read again (the strip and the rut back);
//   3. the workers: 2000 stamps from re_parallel_for, applied at the next frame;
//   4. Play: a second strip plowed in play (a copy: the level's tiles untouched); its progress chunk (GRND) written; Stop
//      gives the editor's field back (no second strip); the chunk read in another play brings it back;
//   5. the GPU: the tiles up, the frame's fields; the main pass's meshes with and without the field drawn (its cost);
//   6. (N29) the field's edge grids (edge_test).
#include "ground_field_test.h"

#include <math.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include "calendar.h"
#include "components.h"
#include "content.h"
#include "crops.h"
#include "ecs.h"
#include "editor.h"
#include "ground_field.h"
#include "landscape.h"
#include "platform.h"
#include "platform_files.h"
#include "render.h"
#include "save_progress.h"
#include "game_settings.h"
#include "vehicle.h"
#include "vkctx.h"
#include "water.h"

#define LAND_NAME "GroundFieldTestLand"

static struct {
    bool fail;
    int frame;
    Entity land;
    uint32_t stamps_sent;
    bool stamps_ok, play_strip, chunk_ok;
    double on_sum, off_sum;
    int on_n, off_n;
    uint32_t chunk_bytes;
    uint8_t* chunk;
} T;

#define CHECK(c, ...) do { if (!(c)) { printf("[RealEngine] FAIL: ground_field: " __VA_ARGS__); printf("\n"); T.fail = true; } } while (0)

static Entity actor(World* w, uint64_t extra, const char* name, float x, float y, float z) {
    Entity e = ecs_create(w, COMP_BIT(COMP_NAME) | COMP_BIT(COMP_TRANSFORM) | extra);
    if (!e) return e;
    snprintf(((CName*)ecs_get(w, e, COMP_NAME))->text, RE_NAME_MAX, "%s", name);
    CTransform* t = ecs_get(w, e, COMP_TRANSFORM);
    t->location[0] = x, t->location[1] = y, t->location[2] = z, t->flags = MOBILITY_STATIC;
    t->scale[0] = t->scale[1] = t->scale[2] = 1.0f;
    return e;
}

static GroundSample at(float x, float y) {
    GroundSample s;
    ground_field_sample(x, y, &s);
    return s;
}

static void stamp_job(void* arg, int i) {
    (void)arg;
    GroundBrush b = { GF_OP_WET, { -2500.0f + (float)(i % 50) * 20.0f, 2000.0f + (float)(i / 50) * 20.0f }, { 1, 0 }, 20.0f, 20.0f, 0.5f, 0.0f };
    ground_field_stamp(&b);
}

static void remove_files(void) {
    const char* ext[] = { ".rland", ".rlw", ".rgf" };
    char p[1200];
    for (int k = 0; k < 3; k++) snprintf(p, sizeof p, "%s/Landscapes/%s%s", content_root(), LAND_NAME, ext[k]), remove(p);
    for (int i = 0; i < 4; i++) snprintf(p, sizeof p, "%s/Landscapes/%s_%d.rmesh", content_root(), LAND_NAME, i), remove(p);
}

static void lay_brush(int op, float x, float y, float width, float len, float strength, float value) {
    GroundBrush b = { op, { x, y }, { -1.0f, 0.0f }, width, len, strength, value };
    ground_field_brush(&b);
}

// The 60 m test field rounds up to eight tiles per side.
static float lay_cell(int i) { return -3000.0f + ((float)i + 0.5f) * (6000.0f / (8 * GF_TILE)); }

static void lay_setup(void) {
    const float x = lay_cell(158), y = lay_cell(180);
    lay_brush(GF_OP_SET_STAGE, x, y, 200, 300, 1, GF_STAGE_RIPE);
    lay_brush(GF_OP_RUT, x, y, 40, 200, 1, 0);
    GroundSample core = at(x, y), edge = at(x, y + 25);
    CHECK(core.stage == GF_STAGE_RIPE && core.lodge == 1.0f && fabsf(core.lodge_dir - 3.14159265f) < 0.01f &&
          fabsf(edge.lodge - 2.0f / 3.0f) < 0.01f, "lay: RUT core %.2f edge %.2f, fall angle %.2f", core.lodge, edge.lodge, core.lodge_dir);
    float mn[2] = { x - 50, y - 25 }, mx[2] = { x + 50, y + 25 };
    uint32_t total, straw;
    uint32_t ripe = ground_field_count_stages(mn, mx, GF_STAGE_RIPE, GF_STAGE_RIPE, &total);
    CHECK(ripe == total && total > 0 && ground_field_count_lay(mn, mx, &straw, NULL) == total && straw == 0,
          "lay: lodged cells still ripe, %u of %u", ripe, total);
    lay_brush(GF_OP_LODGE, x, y + 50, 25, 25, 0.25f, 0);
    CHECK(fabsf(at(x, y + 50).lodge - 1.0f / 3.0f) < 0.01f, "lay: LODGE strength rounds up");
    lay_brush(GF_OP_STAGE_IF, x, y, 25, 25, 1, GF_STAGE_RIPE + GF_STAGE_HARVESTED * 16);
    GroundSample cut = at(x, y);
    CHECK(cut.stage == GF_STAGE_HARVESTED && cut.lodge == 0 && cut.straw == 0, "lay: STAGE_IF clears the nibble");
    lay_brush(GF_OP_RUT, x, y, 25, 25, 1, 0);
    CHECK(at(x, y).straw == 0, "lay: RUT on harvested leaves the nibble alone");

    const float row = lay_cell(201);
    lay_brush(GF_OP_SET_STAGE, x, row, 200, 300, 1, GF_STAGE_HARVESTED);
    lay_brush(GF_OP_WINDROW, x, row, 200, 300, 1, 0);
    GroundSample center = at(x, row), side = at(x, row + 75);
    CHECK(center.straw_cm == 35 && !center.straw_across && side.straw > 0 && center.straw > side.straw,
          "lay: WINDROW center %.2f compared to edge %.2f", center.straw, side.straw);
    lay_brush(GF_OP_WINDROW, x, row, 25, 25, 0.4f, 1);
    CHECK(at(x, row).straw_cm == 20, "lay: WINDROW value 1 reduced 35 cm to %.1f cm", at(x, row).straw_cm);
    lay_brush(GF_OP_PLOW, x, row + 75, 25, 25, 1, 25);
    CHECK(at(x, row + 75).stage == GF_STAGE_PLOWED && at(x, row + 75).straw == 0, "lay: PLOW clears the nibble");
    printf("[RealEngine] ground_field: lay: %u ripe, RUT %.2f / %.2f, fall %.2f rad, straw %.0f / %.0f cm, pickup %.0f cm\n",
           ripe, core.lodge, edge.lodge, core.lodge_dir, center.straw_cm, side.straw_cm, at(x, row).straw_cm);
}

static bool rgf_plow_cleared_lay(const char* path) {
    uint32_t header[7], record[2];
    uint32_t tile[2 * GF_TILE * GF_TILE] = { 0 };
    uint8_t delta[sizeof tile * 2 + 64];
    const uint32_t cx = 158, cy = 204; // the plowed edge of the windrow
    FILE* fp = re_fopen(path, "rb");
    if (!fp) return false;
    bool ok = false;
    if (fread(header, 4, 7, fp) == 7) {
        uint32_t index = (cy / GF_TILE) * header[3] + cx / GF_TILE;
        for (uint32_t i = 0; i < header[6]; i++) {
            if (fread(record, 4, 2, fp) != 2 || record[1] > sizeof delta ||
                fread(delta, 1, record[1], fp) != record[1]) break;
            if (record[0] != index) continue;
            if (progress_delta_apply(tile, sizeof tile, delta, record[1])) {
                uint32_t w1 = tile[2 * ((cy % GF_TILE) * GF_TILE + cx % GF_TILE) + 1];
                ok = GF_W1_STAGE(w1) == GF_STAGE_PLOWED && GF_W1_LAY(w1) == 0;
            }
            break;
        }
    }
    fclose(fp);
    return ok;
}

static bool rgf_version(const char* path, uint32_t* old, uint32_t version) {
    FILE* fp = re_fopen(path, "r+b");
    if (!fp) return false;
    bool ok = fseek(fp, 4, SEEK_SET) == 0 && fread(old, 4, 1, fp) == 1 &&
              fseek(fp, 4, SEEK_SET) == 0 && fwrite(&version, 4, 1, fp) == 1;
    return fclose(fp) == 0 && ok;
}

// Play: the second strip on the first frames, the workers' stamps, then the draw on and off in turns (the cost)
static void step(Editor* ed, double dt) {
    (void)dt;
    (void)ed;
    T.frame++;
    if (T.frame == 3) { // (4) a strip plowed in play, across the first
        GroundBrush b = { GF_OP_PLOW, { 0.0f, -1500.0f }, { 0.0f, 1.0f }, 300.0f, 1500.0f, 1.0f, 25.0f };
        T.play_strip = ground_field_brush(&b) > 0;
        lay_brush(GF_OP_SET_STAGE, 12.5f, -1512.5f, 25, 25, 1, GF_STAGE_RIPE);
        lay_brush(GF_OP_LODGE, 12.5f, -1512.5f, 25, 25, 1, 0);
    }
    if (T.frame == 5) { // (3) the workers' stamps
        T.stamps_sent = 2000;
        re_parallel_for((int)T.stamps_sent, stamp_job, NULL);
    }
    if (T.frame == 7) T.stamps_ok = ground_field_stats()->stamps_total >= T.stamps_sent && at(-2490.0f, 2010.0f).moisture > 0.4f;
    // (5) the cost: 40-frame windows, the field drawn, then not (the first frames of each window skipped)
    if (T.frame >= 60 && T.frame < 380) {
        int win = (T.frame - 60) / 40, in = (T.frame - 60) % 40;
        bool on = (win & 1) == 0;
        ground_field_set_draw(on);
        double ms = render_stats()->gpu_main_ms; // (the main pass: the meshes drawn and shaded)
        if (in >= 8 && ms > 0.0) {
            if (on) T.on_sum += ms, T.on_n++;
            else T.off_sum += ms, T.off_n++;
        }
    }
    if (T.frame == 380) ground_field_set_draw(true);
}

bool ground_field_test_setup(Editor* ed) {
    memset(&T, 0, sizeof T);
    remove_files();
    World* w = &ed->world;
    ecs_shutdown(w);
    ecs_init(w);
    ed->selected = ENTITY_NONE;
    T.land = actor(w, COMP_BIT(COMP_LANDSCAPE), "Landscape", 0, 0, 0);
    CLandscape* lc = ecs_get(w, T.land, COMP_LANDSCAPE);
    snprintf(lc->name, sizeof lc->name, LAND_NAME);
    lc->size = 6000.0f, lc->res = 128, lc->chunks = 2, lc->height = 0.0f, lc->roughness = 0.0f, lc->seed = 3;
    lc->color[0] = 0.16f, lc->color[1] = 0.20f, lc->color[2] = 0.09f;
    Entity s = actor(w, COMP_BIT(COMP_LIGHT), "Sun", 0, 0, 5000);
    CLight* sl = ecs_get(w, s, COMP_LIGHT);
    sl->type = LIGHT_DIRECTIONAL, sl->intensity = 120000.0f, sl->cast_shadows = 1; // (the editor's sun: editor.c spawn_actor)
    sl->color[0] = sl->color[1] = sl->color[2] = 1.0f;
    CTransform* st = ecs_get(w, s, COMP_TRANSFORM);
    st->rotation[0] = -40.0f, st->rotation[1] = 20.0f;
    Entity k = actor(w, COMP_BIT(COMP_LIGHT), "Sky", 0, 0, 4800);
    CLight* kl = ecs_get(w, k, COMP_LIGHT);
    kl->type = LIGHT_SKY, kl->intensity = 1.0f, kl->color[0] = kl->color[1] = kl->color[2] = 1.0f;
    landscape_update(w, ed->vk);
    ground_field_update(w);
    const GroundStats* gs = ground_field_stats();
    CHECK(gs->fields == 1, "the landscape's field (%u fields)", gs->fields);
    if (T.fail) return false;

    // (1) the editor
    GroundSample u = at(100.0f, 100.0f);
    CHECK(u.stage == GF_STAGE_RAW && fabsf(u.height_cm) < 0.01f && fabsf(u.moisture - GF_DEF_MOIST / 255.0f) < 0.01f && gs->tiles == 0,
          "an untouched cell (stage %u, height %.2f, moisture %.2f, %u tiles)", u.stage, u.height_cm, u.moisture, gs->tiles);
    double t0 = re_time_seconds();
    GroundBrush plow = { GF_OP_PLOW, { 0.0f, 0.0f }, { 1.0f, 0.0f }, 300.0f, 2000.0f, 1.0f, 25.0f };
    uint32_t np = ground_field_brush(&plow);
    double plow_ms = (re_time_seconds() - t0) * 1000.0;
    GroundSample in = at(500.0f, 60.0f), out = at(500.0f, 400.0f);
    CHECK(in.stage == GF_STAGE_PLOWED && fabsf(in.furrow_dir) < 0.02f && in.compaction < 0.15f && in.height_cm > 3.0f && out.stage == GF_STAGE_RAW,
          "the plow strip (in: stage %u, dir %.2f, compaction %.2f, height %.2f; beside: stage %u)", in.stage, in.furrow_dir, in.compaction, in.height_cm, out.stage);
    t0 = re_time_seconds();
    GroundBrush rut = { GF_OP_RUT, { 0.0f, 900.0f }, { 1.0f, 0.0f }, 40.0f, 1000.0f, 1.0f, 8.0f };
    uint32_t nr = ground_field_brush(&rut);
    double rut_ms = (re_time_seconds() - t0) * 1000.0;
    GroundSample r = at(0.0f, 900.0f);
    CHECK(r.height_cm < -7.0f && r.compaction > 0.95f, "the rut (height %.2f, compaction %.2f)", r.height_cm, r.compaction);
    GroundBrush wet = { GF_OP_WET, { -300.0f, 500.0f }, { 1.0f, 0.0f }, 400.0f, 400.0f, 1.0f, 0.0f };
    ground_field_brush(&wet);
    GroundSample wt = at(-300.0f, 500.0f);
    CHECK(wt.moisture > 0.99f, "wet soil (moisture %.2f)", wt.moisture);
    uint32_t total = 0, plowed = ground_field_count_stage((float[2]){ -990.0f, -140.0f }, (float[2]){ 990.0f, 140.0f }, GF_STAGE_PLOWED, &total);
    CHECK(total > 0 && plowed == total, "the strip's coverage (%u of %u cells)", plowed, total);
    printf("[RealEngine] ground_field: the editor: plow 3 x 20 m %u cells in %.3f ms, rut 10 m %u cells in %.3f ms; %u tiles; in the strip stage %u "
           "height %.1f cm, the rut %.1f cm compaction %.2f, wet %.2f\n", np, plow_ms, nr, rut_ms, gs->tiles, in.stage, in.height_cm, r.height_cm, r.compaction, wt.moisture);

    lay_setup();

    // (2) the file, read again from nothing
    t0 = re_time_seconds();
    ground_field_save_files();
    double write_ms = (re_time_seconds() - t0) * 1000.0;
    char path[1200];
    snprintf(path, sizeof path, "%s/Landscapes/%s.rgf", content_root(), LAND_NAME);
    FILE* f = re_fopen(path, "rb");
    long fsize = 0;
    if (f) fseek(f, 0, SEEK_END), fsize = ftell(f), fclose(f);
    uint32_t tiles_before = gs->tiles;
    ground_field_init(content_root());
    landscape_update(w, ed->vk);
    t0 = re_time_seconds();
    ground_field_update(w);
    double read_ms = (re_time_seconds() - t0) * 1000.0;
    GroundSample in2 = at(500.0f, 60.0f), r2 = at(0.0f, 900.0f);
    CHECK(fsize > 0 && ground_field_stats()->tiles == tiles_before && in2.stage == GF_STAGE_PLOWED && fabsf(r2.height_cm - r.height_cm) < 0.01f,
          "the .rgf read again (%ld bytes, %u of %u tiles, stage %u, rut %.2f)", fsize, ground_field_stats()->tiles, tiles_before, in2.stage, r2.height_cm);
    printf("[RealEngine] ground_field: the .rgf %ld bytes for %u tiles (%.0f KB raw): written in %.3f ms, read in %.3f ms\n", fsize, tiles_before,
           tiles_before * 8.0, write_ms, read_ms);

    CHECK(rgf_plow_cleared_lay(path), "lay: PLOW cleared the serialized nibble");
    CHECK(at(lay_cell(159), lay_cell(180)).lodge == 1 && at(lay_cell(158), lay_cell(201)).straw_cm == 20, "lay: RGF v2 round trip");
    uint32_t version = 0;
    // Keep nonzero bits in the v1 fixture on purpose so the assertion exercises the migration.
    CHECK(rgf_version(path, &version, 1) && version == GF_FILE_VERSION, "lay: RGF v2 header");
    ground_field_init(content_root());
    ground_field_update(w);
    GroundSample old_ripe = at(737.5f, 1212.5f), old_cut = at(712.5f, 1712.5f);
    CHECK(old_ripe.stage == GF_STAGE_RIPE && old_ripe.lodge == 0 && old_cut.stage == GF_STAGE_HARVESTED && old_cut.straw == 0,
          "lay: RGF v1 clears the nibble");
    CHECK(rgf_version(path, &version, GF_FILE_VERSION) && version == 1, "lay: restore RGF test fixture");

    // the camera low over the strips (the furrows, the rut, the wet patch: --shot)
    ed->cam.pos[0] = -900.0f, ed->cam.pos[1] = -900.0f, ed->cam.pos[2] = 420.0f;
    ed->cam.yaw = 45.0f, ed->cam.pitch = -22.0f;
    ed->test_step = step;
    editor_play(ed, 0.0);
    return !T.fail;
}

// (N29) the field's edge grids (ground_field.h GroundCropTile.edge): a ripe square of cells 40..199 (its left outline on
// tile 1's corner column 2); the corner on the line 0, 1 m inside 50 +- 1 (2 cm steps), a tile deep inside none; in Play a
// harvest (a copy of the tiles) builds nothing; a patch back to Raw rebuilds; every grid against a brute force over the
// cells; the stages' mask; the builds' cost; crops.h's edge clamped
static GroundCropTile g_et[64];
static uint32_t edge_tiles_now(void) { return ground_field_crop_tiles(0.0f, 0.0f, 100000.0f, g_et, 64); }
static uint32_t edge_settle(uint32_t* most) { // (calls until one builds nothing: the builds made, the most in a call)
    uint32_t all = 0;
    if (most) *most = 0;
    for (int i = 0; i < 40; i++) {
        uint32_t b0 = ground_field_stats()->edge_builds;
        edge_tiles_now();
        uint32_t b = ground_field_stats()->edge_builds - b0;
        if (most && b > *most) *most = b;
        all += b;
        if (!b) break;
    }
    return all;
}
static const GroundCropTile* edge_tile_at(uint32_t n, float x, float y) {
    for (uint32_t i = 0; i < n; i++) {
        const float s = g_et[i].cell * (float)GF_TILE;
        if (x >= g_et[i].min[0] && y >= g_et[i].min[1] && x < g_et[i].min[0] + s && y < g_et[i].min[1] + s) return &g_et[i];
    }
    return NULL;
}
static float edge_units(const GroundCropTile* t, float x, float y) { // (bilinear, as crop.glsl crop_edge)
    float gx = (x - t->min[0]) / (4.0f * t->cell), gy = (y - t->min[1]) / (4.0f * t->cell);
    int i = (int)fminf(gx, 7.0f), j = (int)fminf(gy, 7.0f);
    float fx = gx - (float)i, fy = gy - (float)j;
    const uint8_t* g = t->edge + j * (int)GF_EDGE_N + i;
    return (g[0] * (1.0f - fx) + g[1] * fx) * (1.0f - fy) + (g[GF_EDGE_N] * (1.0f - fx) + g[GF_EDGE_N + 1] * fx) * fy;
}
static int edge_brute_bad(uint32_t n) { // (the corners that differ from every cell near looked at one by one)
    const uint32_t mask = ground_field_edge_outside();
    int bad = 0;
    for (uint32_t a = 0; a < n; a++) {
        const GroundCropTile* t = &g_et[a];
        const int tx = (int)lroundf((t->min[0] + 3000.0f) / t->cell), ty = (int)lroundf((t->min[1] + 3000.0f) / t->cell);
        static uint8_t out[60][60];
        for (int y = -13; y < 45; y++)
            for (int x = -13; x < 45; x++) {
                const int cx = tx + x, cy = ty + y;
                bool o = cx < 0 || cy < 0 || cx >= 256 || cy >= 256;
                if (!o) {
                    GroundSample s = at(lay_cell(cx), lay_cell(cy));
                    o = !s.touched || (mask >> s.stage & 1u);
                }
                out[y + 13][x + 13] = o;
            }
        for (int j = 0; j < 9; j++)
            for (int i = 0; i < 9; i++) {
                const int px = 4 * i, py = 4 * j;
                int best = 1 << 20;
                for (int y = py - 13; y < py + 13; y++)
                    for (int x = px - 13; x < px + 13; x++) {
                        if (!out[y + 13][x + 13]) continue;
                        const int dx = x > px ? x - px : px > x + 1 ? px - x - 1 : 0, dy = y > py ? y - py : py > y + 1 ? py - y - 1 : 0;
                        if (dx * dx + dy * dy < best) best = dx * dx + dy * dy;
                    }
                const float cm = best <= 144 ? sqrtf((float)best) * t->cell : 1e9f;
                const int want = cm <= GF_EDGE_MAX_CM + 0.01f ? (int)(cm / GF_EDGE_UNIT_CM + 0.5f) : (int)GF_EDGE_FAR;
                const int got = t->edge ? t->edge[j * 9 + i] : (int)GF_EDGE_FAR;
                bad += got != want;
            }
    }
    return bad;
}
static int edge_cmp(const void* a, const void* b) { return *(const double*)a < *(const double*)b ? -1 : *(const double*)a > *(const double*)b; }

static void edge_test(World* w) {
    const float cell = 6000.0f / 256.0f, line = -3000.0f + 40.0f * cell, mid = -3000.0f + 120.0f * cell;
    lay_brush(GF_OP_RESET, 0, 0, 6100, 6100, 1, 0);
    lay_brush(GF_OP_SET_STAGE, mid, mid, 160.0f * cell, 160.0f * cell, 1, GF_STAGE_RIPE);
    uint32_t most = 0, built = edge_settle(&most), n = edge_tiles_now();
    CHECK(n == 36 && built >= n && most <= GF_EDGE_BUILDS_PER_CALL, "edge: %u crop tiles, %u grids built, %u at most a call", n, built, most);
    const float y = -3000.0f + 112.0f * cell;
    const GroundCropTile* t = edge_tile_at(n, line + 100.0f, y);
    int on_line = -1;
    float inside = -1.0f;
    if (t && t->edge) on_line = t->edge[4 * 9 + 2], inside = edge_units(t, line + 100.0f, y);
    CHECK(on_line == 0 && fabsf(inside - 50.0f) <= 1.0f, "edge: the corner on the outline %d (0), 1 m inside %.2f (50 +- 1)", on_line, inside);
    const GroundCropTile* deep = edge_tile_at(n, -3000.0f + 112.0f * cell, -3000.0f + 112.0f * cell);
    CHECK(deep && !deep->edge, "edge: a tile deep inside the field has a grid");
    CHECK(edge_brute_bad(n) == 0, "edge: %d corners differ from the brute force", edge_brute_bad(n));
    // Play: a harvest on copies of the level's tiles changes no outside class: nothing built, the grids kept
    ground_field_begin_play();
    lay_brush(GF_OP_STAGE_IF, line + 400.0f, mid, 160.0f * cell, 800.0f, 1, GF_STAGE_RIPE + GF_STAGE_HARVESTED * 16);
    CHECK(at(line + 200.0f, y).stage == GF_STAGE_HARVESTED, "edge: the strip not harvested");
    ground_field_update(w);
    uint32_t after = edge_settle(NULL);
    n = edge_tiles_now();
    t = edge_tile_at(n, line + 100.0f, y);
    CHECK(after == 0 && t && t->edge && t->edge[4 * 9 + 2] == 0, "edge: a harvest built %u grids (0), the copy's grid %s", after, t && t->edge ? "kept" : "lost");
    // a patch back to Raw (turned): its tiles rebuilt, the same as the brute force
    GroundBrush hole = { GF_OP_SET_STAGE, { -3000.0f + 117.0f * cell, -3000.0f + 108.0f * cell }, { 1.0f, 0.6f }, 90.0f, 380.0f, 1.0f, (float)GF_STAGE_RAW };
    ground_field_brush(&hole);
    after = edge_settle(NULL), n = edge_tiles_now();
    deep = edge_tile_at(n, -3000.0f + 112.0f * cell, -3000.0f + 112.0f * cell);
    int bad = edge_brute_bad(n);
    CHECK(after > 0 && deep && deep->edge && bad == 0, "edge: Raw again built %u grids, the tile %s, %d corners off", after, deep && deep->edge ? "has one" : "has none", bad);
    // the mask: the harvested strip outside too; the standing stages never
    ground_field_set_edge_outside(GF_EDGE_OUTSIDE_DEFAULT | 1u << GF_STAGE_HARVESTED);
    after = edge_settle(NULL), n = edge_tiles_now(), bad = edge_brute_bad(n);
    t = edge_tile_at(n, line + 100.0f, y);
    CHECK(after > 0 && bad == 0 && t && t->edge && edge_units(t, line + 100.0f, y) == 0.0f, "edge: the harvested outside: %u built, %d corners off", after, bad);
    ground_field_set_edge_outside(~0u);
    const uint32_t standing = 1u << GF_STAGE_SEEDED | 1u << GF_STAGE_SPROUTED | 1u << GF_STAGE_GROWING | 1u << GF_STAGE_RIPE | 1u << GF_STAGE_WEEDY;
    CHECK(!(ground_field_edge_outside() & standing), "edge: a standing stage outside (mask %x)", ground_field_edge_outside());
    // the cost: every grid stale (the mask), the calls of 8 builds; then calls with none
    double ms[128];
    int nms = 0;
    for (int round = 0; round < 16; round++) {
        ground_field_set_edge_outside(round & 1 ? GF_EDGE_OUTSIDE_DEFAULT : GF_EDGE_OUTSIDE_DEFAULT | 1u << GF_STAGE_MULCHED);
        for (int i = 0; i < 8; i++) {
            const uint32_t b0 = ground_field_stats()->edge_builds;
            const double m0 = ground_field_stats()->edge_ms;
            edge_tiles_now();
            if (ground_field_stats()->edge_builds - b0 == GF_EDGE_BUILDS_PER_CALL && nms < 128) ms[nms++] = ground_field_stats()->edge_ms - m0;
        }
    }
    ground_field_set_edge_outside(GF_EDGE_OUTSIDE_DEFAULT);
    edge_settle(NULL);
    ground_field_update(w);
    const uint32_t kept = ground_field_stats()->edge_tiles;
    edge_tiles_now();
    CHECK(ground_field_stats()->edge_builds == 0 && ground_field_stats()->edge_ms == 0.0 && kept > 0, "edge: a still frame built %u (%u grids kept)",
          ground_field_stats()->edge_builds, kept);
    qsort(ms, (size_t)nms, sizeof ms[0], edge_cmp);
    const double med = nms ? ms[nms / 2] : 1e9;
    CHECK(nms > 8 && med <= 0.15, "edge: %u builds cost %.3f ms (median of %d calls; budget 0.15)", GF_EDGE_BUILDS_PER_CALL, med, nms);
    ground_field_end_play();
    CHECK(edge_settle(NULL) > 0 && edge_brute_bad(edge_tiles_now()) == 0, "edge: Stop's grids");
    CropEdge e = { 1000.0f, 2.0f, 0.0f, -1.0f, 500.0f, 1.0f }, was, got;
    CHECK(crops_get_edge(3, &was) && was.width_cm == 120.0f && was.jag_scale_cm == 220.0f && crops_set_edge(3, &e) && crops_get_edge(3, &got) &&
          got.width_cm == 300.0f && got.sparse == 1.0f && got.height == 0.1f && got.weeds == 0.0f && got.jag_cm == 300.0f && got.jag_scale_cm == 50.0f &&
          !crops_set_edge(CROP_EDGE_KINDS, &e) && !crops_get_edge(CROP_EDGE_KINDS, &got), "edge: crops_set_edge's clamp");
    crops_set_edge(3, &was);
    printf("[RealEngine] ground_field: edge: %u grids kept, the outline's corner %d, 1 m inside %.2f; %u builds %.3f ms (median of %d)\n",
           kept, on_line, inside, GF_EDGE_BUILDS_PER_CALL, med, nms);
}

bool ground_field_test_check(Editor* ed) {
    const GroundStats* gs = ground_field_stats();
    // (4) Play: the second strip there; its chunk; Stop; read back in another play
    GroundSample ps = at(0.0f, -1500.0f);
    CHECK(T.play_strip && ps.stage == GF_STAGE_PLOWED && fabsf(ps.furrow_dir - 1.5708f) < 0.02f, "the strip plowed in play (stage %u, dir %.2f)", ps.stage, ps.furrow_dir);
    CHECK(T.stamps_ok, "the workers' %u stamps (%u applied)", T.stamps_sent, gs->stamps_total);
    static uint8_t buf[4u << 20];
    double t0 = re_time_seconds();
    uint32_t cn = ground_field_save_write(buf, sizeof buf);
    double cw_ms = (re_time_seconds() - t0) * 1000.0;
    uint32_t gpu_fields = gs->gpu_fields;
    uint64_t gpu_bytes = gs->gpu_bytes;
    editor_stop(ed, 0.0);
    GroundSample after = at(0.0f, -1500.0f), keep = at(500.0f, 60.0f);
    CHECK(cn > 0 && after.stage == GF_STAGE_RAW && keep.stage == GF_STAGE_PLOWED, "Stop: the play's strip gone (stage %u), the editor's kept (stage %u); chunk %u bytes",
          after.stage, keep.stage, cn);
    ground_field_begin_play();
    t0 = re_time_seconds();
    bool rd = ground_field_save_read(buf, cn);
    double cr_ms = (re_time_seconds() - t0) * 1000.0;
    GroundSample back = at(0.0f, -1500.0f), wet_back = at(-2490.0f, 2010.0f);
    CHECK(rd && back.stage == GF_STAGE_PLOWED && wet_back.moisture > 0.4f, "the progress chunk read back (strip stage %u, the stamps' moisture %.2f)", back.stage, wet_back.moisture);
    uint32_t version = 0;
    memcpy(&version, buf, sizeof version);
    CHECK(version == GF_SAVE_VERSION && at(12.5f, -1512.5f).lodge == 1.0f, "lay: GRND v2 round trip");
    version = 1;
    memcpy(buf, &version, sizeof version);
    CHECK(ground_field_save_read(buf, cn), "lay: GRND v1 opens");
    GroundSample old = at(12.5f, -1512.5f);
    CHECK(old.stage == GF_STAGE_RIPE && old.lodge == 0.0f, "lay: GRND v1 clears the nibble");
    ground_field_end_play();
    CHECK(at(0.0f, -1500.0f).stage == GF_STAGE_RAW, "the editor's field after that play");
    printf("[RealEngine] ground_field: Play on a copy: its strip and the stamps in a %u byte chunk (written %.3f ms, read %.3f ms); Stop: the editor's field back\n",
           cn, cw_ms, cr_ms);
    edge_test(&ed->world); // (N29)
    ground_field_save_files(); // (nothing left to write at exit: the files go below)
    // (5) the GPU
    double on = T.on_n ? T.on_sum / T.on_n : 0.0, off = T.off_n ? T.off_sum / T.off_n : 0.0;
    CHECK(gpu_fields == 1 && gpu_bytes > 0, "the field on the GPU (%u fields, %llu bytes)", gpu_fields, (unsigned long long)gpu_bytes);
    CHECK(T.on_n > 20 && T.off_n > 20, "the cost's frames (%d on, %d off)", T.on_n, T.off_n);
    printf("[RealEngine] ground_field: GPU %u field(s), %.0f KB; the main pass %.3f ms drawn, %.3f ms not: the field costs %.3f ms; update %.3f ms\n",
           gpu_fields, gpu_bytes / 1024.0, on, off, on - off, gs->update_ms);
    remove_files();
    printf("[RealEngine] ground_field: %s\n", T.fail ? "failed" : "Ground Field OK");
    return !T.fail;
}

#include "ground_field_rain_test.inc"
