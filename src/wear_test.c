// (N23) --wear-test (wear.h's list). First wear_selftest: the bake on shapes whose answer is known, the .rmesh v6 and .rmat
// v2 round trips (a v5 mesh and a v1 material opening without wear), the presets and the dirt words. Then the scene
// "machine_wear": a tractor of four materials (paint, metal, tire, glass) made here, its wear baked, photographed new and
// worn + dirty (against tests/data/machine_wear_ref.png, REALENGINE_WEAR_REF; the photos into REALENGINE_WEAR_SHOT), and
// the main pass's GPU time with the wear and the dirt on and off at High, Epic and Cinematic against the budget
#include "wear.h"
#include "wear_test.h"

#include <math.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include "components.h"
#include "content.h"
#include "dirt.h"
#include "ecs.h"
#include "editor.h"
#include "material.h"
#include "mesh_build.h"
#include "platform.h"
#include "platform_files.h"
#include "project.h"
#include "render.h"
#include "vkctx.h"

uint8_t* mat_load_image_rgba(const char* path, uint32_t* w, uint32_t* h); // mat_image.c

#define BAD(...) do { printf("[RealEngine] FAIL: wear_test: "); printf(__VA_ARGS__); printf("\n"); ok = false; } while (0)

// ----- meshes: one corner per triangle, flat normals -----
typedef struct Soup { GpuVertex* v; uint32_t n, cap; } Soup;
static uint32_t oct_pack(const float n[3]) {
    float l1 = fabsf(n[0]) + fabsf(n[1]) + fabsf(n[2]);
    if (l1 < 1e-9f) return 0;
    float x = n[0] / l1, y = n[1] / l1;
    if (n[2] < 0.0f) {
        float ox = (1.0f - fabsf(y)) * (x >= 0.0f ? 1.0f : -1.0f), oy = (1.0f - fabsf(x)) * (y >= 0.0f ? 1.0f : -1.0f);
        x = ox, y = oy;
    }
    int16_t ix = (int16_t)lroundf(x * 32767.0f), iy = (int16_t)lroundf(y * 32767.0f);
    return (uint16_t)ix | ((uint32_t)(uint16_t)iy << 16);
}
static void tri(Soup* s, const float a[3], const float b[3], const float c[3]) {
    if (s->n + 3 > s->cap) {
        uint32_t nc = s->cap ? s->cap * 2u : 1024u;
        GpuVertex* nv = realloc(s->v, sizeof *nv * nc);
        if (!nv) return;
        s->v = nv, s->cap = nc;
    }
    float e1[3] = { b[0] - a[0], b[1] - a[1], b[2] - a[2] }, e2[3] = { c[0] - a[0], c[1] - a[1], c[2] - a[2] };
    float nr[3] = { e1[1] * e2[2] - e1[2] * e2[1], e1[2] * e2[0] - e1[0] * e2[2], e1[0] * e2[1] - e1[1] * e2[0] };
    float l = sqrtf(nr[0] * nr[0] + nr[1] * nr[1] + nr[2] * nr[2]);
    if (l > 0.0f) nr[0] /= l, nr[1] /= l, nr[2] /= l;
    const float* p[3] = { a, b, c };
    for (int k = 0; k < 3; k++) {
        GpuVertex* g = &s->v[s->n++];
        memset(g, 0, sizeof *g);
        memcpy(g->pos, p[k], 12);
        g->normal_oct = oct_pack(nr);
        g->uv[0] = p[k][0] * 0.01f, g->uv[1] = (p[k][1] + p[k][2]) * 0.01f;
    }
}
static void quad(Soup* s, const float a[3], const float b[3], const float c[3], const float d[3]) { tri(s, a, b, c), tri(s, a, c, d); }
// a box by its middle and half sides, turned about +Y by ang (the axle's direction: a wheel's lugs)
static void box_at(Soup* s, float cx, float cy, float cz, float hx, float hy, float hz, float ang) {
    float c = cosf(ang), sn = sinf(ang);
    float p[8][3];
    for (int i = 0; i < 8; i++) {
        float x = (i & 1 ? hx : -hx), y = (i & 2 ? hy : -hy), z = (i & 4 ? hz : -hz);
        p[i][0] = cx + x * c - z * sn, p[i][1] = cy + y, p[i][2] = cz + x * sn + z * c;
    }
    static const int f[6][4] = { { 0, 2, 3, 1 }, { 4, 5, 7, 6 }, { 0, 1, 5, 4 }, { 2, 6, 7, 3 }, { 0, 4, 6, 2 }, { 1, 3, 7, 5 } };
    for (int i = 0; i < 6; i++) quad(s, p[f[i][0]], p[f[i][1]], p[f[i][2]], p[f[i][3]]);
}
static void box(Soup* s, float cx, float cy, float cz, float hx, float hy, float hz) { box_at(s, cx, cy, cz, hx, hy, hz, 0.0f); }
// a cylinder along Y, closed
static void drum(Soup* s, float cx, float cy, float cz, float r, float half, int seg) {
    for (int i = 0; i < seg; i++) {
        float a0 = 6.2831853f * (float)i / (float)seg, a1 = 6.2831853f * (float)(i + 1) / (float)seg;
        float p0[3] = { cx + r * cosf(a0), cy - half, cz + r * sinf(a0) }, p1[3] = { cx + r * cosf(a1), cy - half, cz + r * sinf(a1) };
        float q0[3] = { p0[0], cy + half, p0[2] }, q1[3] = { p1[0], cy + half, p1[2] };
        float m0[3] = { cx, cy - half, cz }, m1[3] = { cx, cy + half, cz };
        quad(s, p0, p1, q1, q0);
        tri(s, m0, p1, p0);
        tri(s, m1, q0, q1);
    }
}
// a tire: its drum and the tread's lugs, grooves between them
static void wheel(Soup* s, float x, float y, float r, float half) {
    drum(s, x, y, r, r - 5.0f, half, 32);
    for (int i = 0; i < 22; i++) {
        float a = 6.2831853f * (float)i / 22.0f, rr = r - 3.5f;
        float len = 6.2831853f * r / 22.0f * 0.30f;
        box_at(s, x + rr * cosf(a), y, r + rr * sinf(a), 3.5f, half, len, a);
    }
}

static bool soup_build(Soup* s, MeshBuilt* out) {
    bool ok = s->n && mesh_build_corners(s->v, s->n / 3u, false, out);
    free(s->v);
    memset(s, 0, sizeof *s);
    return ok;
}
static bool attach_bake(MeshBuilt* m, const WearBakeOptions* o) {
    uint32_t* w = malloc(sizeof(uint32_t) * WEAR_WORDS * (size_t)m->nv);
    if (!w || !wear_bake(m, o, w)) return free(w), false;
    m->wear = w, m->flags |= RMESH_WEAR;
    return true;
}

static void principled_set(Material* m, const float color[3], float metal, float rough, float coat);

// ----- the unit tests -----
static int find_at(const MeshBuilt* m, float x, float y, float z, int from) {
    for (uint32_t i = (uint32_t)from; i < m->nv; i++)
        if (fabsf(m->v[i].pos[0] - x) + fabsf(m->v[i].pos[1] - y) + fabsf(m->v[i].pos[2] - z) < 0.01f) return (int)i;
    return -1;
}
static float half_f(uint16_t h) {
    int e = (h >> 10) & 31, m = h & 1023;
    return e ? ldexpf((float)(m + 1024), e - 25) : ldexpf((float)m, -24);
}
#define W_CONVEX(w) ((float)((w) & 255u) / 255.0f)
#define W_CAVITY(w) ((float)(((w) >> 8) & 255u) / 255.0f)
#define W_AO(w) ((float)(((w) >> 16) & 255u) / 255.0f)

static bool test_cube(void) {
    bool ok = true;
    Soup s = { 0 };
    box(&s, 0, 0, 0, 50, 50, 50);
    MeshBuilt m;
    if (!soup_build(&s, &m) || !attach_bake(&m, NULL)) {
        BAD("the cube was not baked");
        return false;
    }
    float minx = 1, maxy = 0, minz = 1;
    int wrong = 0;
    for (uint32_t i = 0; i < m.nv; i++) {
        uint32_t w0 = m.wear[i * 2], w1 = m.wear[i * 2 + 1];
        minx = fminf(minx, W_CONVEX(w0)), maxy = fmaxf(maxy, W_CAVITY(w0)), minz = fminf(minz, W_AO(w0));
        uint32_t corner = (w1 >> 16) & 3u, cr = (w1 >> 18) & 7u;
        float alt = half_f((uint16_t)w1);
        // each face's triangle: the two legs are the cube's edges (creases), the diagonal not
        if (corner > 2u || ((cr & 1u) + ((cr >> 1) & 1u) + ((cr >> 2) & 1u)) != 2u || (fabsf(alt - 100.0f) > 0.2f && fabsf(alt - 70.71f) > 0.2f)) wrong++;
        else if ((fabsf(alt - 70.71f) < 0.2f) == ((cr & (1u << corner)) != 0u)) wrong++; // (the right angle faces the diagonal)
    }
    printf("[RealEngine] wear_test cube: %u vertices, convexity min %.2f, cavity max %.2f, AO min %.2f, wrong exact edges %d\n", m.nv, minx, maxy, minz, wrong);
    if (minx < 0.9f || maxy > 0.05f || minz < 0.95f) BAD("the cube's convexity / cavity / AO");
    if (wrong) BAD("the cube's exact edge words (%d vertices)", wrong);
    mesh_built_free(&m);
    return ok;
}

static bool test_l_block(void) {
    bool ok = true;
    static const float p[6][2] = { { 0, 0 }, { 40, 0 }, { 40, 20 }, { 20, 20 }, { 20, 40 }, { 0, 40 } };
    static const int cap[4][3] = { { 0, 1, 2 }, { 0, 2, 3 }, { 0, 3, 4 }, { 0, 4, 5 } };
    Soup s = { 0 };
    for (int i = 0; i < 6; i++)
        for (int k = 0; k < 3; k++) {
            const float *a = p[i], *b = p[(i + 1) % 6];
            float q[4][3] = { { a[0], a[1], k * 20.0f }, { b[0], b[1], k * 20.0f }, { b[0], b[1], (k + 1) * 20.0f }, { a[0], a[1], (k + 1) * 20.0f } };
            quad(&s, q[0], q[1], q[2], q[3]);
        }
    for (int i = 0; i < 4; i++) {
        float t[3][3], u[3][3];
        for (int k = 0; k < 3; k++) {
            t[k][0] = p[cap[i][k]][0], t[k][1] = p[cap[i][k]][1], t[k][2] = 60.0f;
            memcpy(u[k], t[k], 12), u[k][2] = 0.0f;
        }
        tri(&s, t[0], t[1], t[2]);
        tri(&s, u[0], u[2], u[1]);
    }
    MeshBuilt m;
    if (!soup_build(&s, &m) || !attach_bake(&m, NULL)) {
        BAD("the L block was not baked");
        return false;
    }
    int in = find_at(&m, 20, 20, 20, 0), out = find_at(&m, 40, 0, 20, 0);
    if (in < 0 || out < 0) BAD("the L block's corners not found");
    else {
        uint32_t wi = m.wear[in * 2], wo = m.wear[out * 2];
        printf("[RealEngine] wear_test L: inner corner convex %.2f cavity %.2f AO %.2f; outer convex %.2f cavity %.2f AO %.2f\n", W_CONVEX(wi), W_CAVITY(wi), W_AO(wi),
               W_CONVEX(wo), W_CAVITY(wo), W_AO(wo));
        if (W_CAVITY(wi) < 0.8f || W_CONVEX(wi) > 0.2f || W_AO(wi) >= 0.8f) BAD("the L's inner corner (cavity, AO < 0.8)");
        if (W_CONVEX(wo) < 0.9f || W_CAVITY(wo) > 0.1f || W_AO(wo) < 0.95f) BAD("the L's outer corner");
        for (uint32_t i = 0; i < m.nv; i++) // (every vertex at the inner place: the same word)
            if (find_at(&m, 20, 20, 20, (int)i) == (int)i && m.wear[i * 2] != wi) {
                BAD("the same place got different values");
                break;
            }
    }
    mesh_built_free(&m);
    return ok;
}

// two triangles folded 90 degrees along their shared side (convex); flat: no crease at all
static bool test_quad(bool folded) {
    bool ok = true;
    const float a[3] = { 0, 0, 0 }, b[3] = { 100, 0, 0 }, c[3] = { 0, 100, 0 };
    const float d[3] = { folded ? 50.0f : 100.0f, folded ? 50.0f : 100.0f, folded ? -70.71f : 0.0f };
    Soup s = { 0 };
    tri(&s, a, b, c);
    tri(&s, b, d, c);
    MeshBuilt m;
    if (!soup_build(&s, &m) || !attach_bake(&m, NULL) || m.nv != 6) {
        BAD("the quad was not baked");
        return false;
    }
    const float* lone[2] = { a, d }; // (each triangle's vertex off the shared side)
    for (int t = 0; t < 2; t++) {
        int v = find_at(&m, lone[t][0], lone[t][1], lone[t][2], 0);
        if (v < 0) {
            BAD("a quad's vertex not found");
            continue;
        }
        uint32_t w1 = m.wear[v * 2 + 1], corner = (w1 >> 16) & 3u, cr = (w1 >> 18) & 7u;
        uint32_t want = folded ? 1u << corner : 0u;
        // the others of its triangle: other corners, the same bits
        uint32_t seen = 1u << corner;
        int others = 0;
        for (uint32_t tr = 0; tr < 2; tr++) {
            const uint32_t* ix = m.idx + tr * 3;
            if (ix[0] != (uint32_t)v && ix[1] != (uint32_t)v && ix[2] != (uint32_t)v) continue;
            for (int k = 0; k < 3; k++)
                if (ix[k] != (uint32_t)v) {
                    uint32_t o = m.wear[ix[k] * 2 + 1];
                    seen |= 1u << ((o >> 16) & 3u);
                    others += ((o >> 18) & 7u) == cr;
                }
        }
        if (corner > 2u || cr != want || seen != 7u || others != 2)
            BAD("the %s quad's corner %u creases %u (wanted %u), corners seen %u, %d others agree", folded ? "folded" : "flat", corner, cr, want, seen, others);
        float alt = half_f((uint16_t)w1);
        if (folded && t == 0 && fabsf(alt - 70.71f) > 0.2f) BAD("the quad's altitude %.2f", alt);
    }
    mesh_built_free(&m);
    return ok;
}

static bool patch_version(const char* path, uint32_t ver) {
    FILE* f = re_fopen(path, "r+b");
    bool ok = f && fseek(f, 4, SEEK_SET) == 0 && fwrite(&ver, 4, 1, f) == 1;
    if (f) fclose(f);
    return ok;
}
static bool test_rmesh(const char* dir) {
    bool ok = true;
    Soup s = { 0 };
    box(&s, 0, 0, 0, 20, 30, 40);
    MeshBuilt m[2], back[2];
    memset(m, 0, sizeof m), memset(back, 0, sizeof back);
    if (!soup_build(&s, &m[0]) || !attach_bake(&m[0], NULL)) return false;
    box(&s, 100, 0, 0, 10, 10, 10);
    if (!soup_build(&s, &m[1]) || !attach_bake(&m[1], NULL)) return false;
    char path[1200];
    snprintf(path, sizeof path, "%s/WearRound.rmesh", dir);
    uint32_t n = rmesh_write_sections(path, m, 2) ? rmesh_read_all(path, back, 2, 1u << 20, 1u << 22) : 0;
    if (n != 2) BAD("two sections with wear read back %u", n);
    for (uint32_t k = 0; k < n; k++)
        if (!back[k].wear || !(back[k].flags & RMESH_WEAR) || memcmp(back[k].wear, m[k].wear, sizeof(uint32_t) * WEAR_WORDS * (size_t)m[k].nv))
            BAD("section %u's wear didn't read back the same", k);
    for (uint32_t k = 0; k < n; k++) mesh_built_free(&back[k]);
    // a v5 file (no wear block): opens, no wear
    free(m[0].wear), m[0].wear = NULL;
    MeshBuilt old;
    if (!rmesh_write(path, &m[0]) || !patch_version(path, 5u) || !rmesh_read(path, &old, 1u << 20, 1u << 22)) BAD("a v5 .rmesh didn't open");
    else {
        if (old.wear || (old.flags & RMESH_WEAR) || old.ni != m[0].ni) BAD("a v5 .rmesh opened with wear or changed");
        mesh_built_free(&old);
    }
    mesh_built_free(&m[0]), mesh_built_free(&m[1]);
    remove(path);
    return ok;
}

static bool wear_same(const MatWear* a, const MatWear* b) {
    bool s = a->kind == b->kind;
    const float x[] = { a->edge_wear, a->edge_width_cm, a->chip_scale_cm, a->chip_contrast, a->bare_color[0], a->bare_color[2], a->bare_rough,
                        a->rust_amount, a->rust_cavity, a->rust_color[0], a->rust_color[2], a->cavity_dirt, a->age, a->clog_strength };
    const float y[] = { b->edge_wear, b->edge_width_cm, b->chip_scale_cm, b->chip_contrast, b->bare_color[0], b->bare_color[2], b->bare_rough,
                        b->rust_amount, b->rust_cavity, b->rust_color[0], b->rust_color[2], b->cavity_dirt, b->age, b->clog_strength };
    for (size_t i = 0; i < sizeof x / sizeof *x; i++) s = s && fabsf(x[i] - y[i]) < 1e-4f;
    return s;
}
static bool test_rmat(const char* dir) {
    bool ok = true;
    char path[1200], ipath[1200], v1[1200];
    snprintf(path, sizeof path, "%s/M_WearRound.rmat", dir);
    snprintf(ipath, sizeof ipath, "%s/MI_WearRound.rmi", dir);
    snprintf(v1, sizeof v1, "%s/M_WearV1.rmat", dir);
    Material* m = mat_create(path, false, NULL);
    if (!m) {
        BAD("the .rmat was not made");
        return false;
    }
    if (m->wear.kind != WEAR_NONE || mat_ext(m)) BAD("a new material has wear");
    mat_wear_preset(&m->wear, WEAR_PRESET_OLD_PAINT);
    m->wear.edge_width_cm = 3.25f, m->wear.rust_color[2] = 0.5f;
    MatWear want = m->wear;
    if (!mat_ext(m)) BAD("a worn material isn't RE_EXT");
    if (!mat_save(m) || !mat_reload_file(m->path) || !wear_same(&m->wear, &want)) BAD("the .rmat's wear didn't read back");
    char vp[1200];
    Material* mi = mat_vpath(m, vp, sizeof vp) ? mat_create(ipath, true, vp) : NULL;
    if (!mi || !mi->parent) BAD("the instance was not made");
    else {
        if (mi->wear_own || !wear_same(mat_wear_values(mi), &want) || !mat_ext(mi)) BAD("an instance doesn't take its parent's wear");
        mi->wear_own = true;
        mat_wear_preset(&mi->wear, WEAR_PRESET_TIRE);
        MatWear tire = mi->wear;
        if (!mat_save(mi) || !mat_reload_file(mi->path) || !mi->wear_own || !wear_same(mat_wear_values(mi), &tire)) BAD("the instance's own wear didn't read back");
    }
    FILE* f = re_fopen(v1, "wb");
    if (f) {
        fputs("{ \"format\": \"RealEngine Material\", \"version\": 1, \"resolution\": 256, \"nodes\": [], \"links\": [] }\n", f);
        fclose(f);
    }
    Material* o = mat_load(v1);
    if (!o || o->wear.kind != WEAR_NONE || o->wear_own) BAD("a v1 .rmat didn't open without wear");
    return ok;
}

static bool test_presets_and_dirt(void) {
    bool ok = true;
    static const int kinds[WEAR_PRESET_COUNT] = { WEAR_PAINT, WEAR_PAINT, WEAR_PAINT, WEAR_METAL, WEAR_METAL, WEAR_RUBBER, WEAR_TIRE, WEAR_GLASS };
    float prev_edge = -1.0f;
    for (int i = 0; i < WEAR_PRESET_COUNT; i++) {
        MatWear w;
        mat_wear_preset(&w, i);
        GpuMatWear g;
        mat_wear_pack(&w, &g);
        if (w.kind != kinds[i] || (int)g.w0[0] != kinds[i] || !mat_wear_preset_name(i)[0]) BAD("preset %d", i);
        if (i < 3) {
            if (w.edge_wear <= prev_edge) BAD("the paint presets don't wear more from new to old");
            prev_edge = w.edge_wear;
        }
    }
    MatWear d;
    mat_wear_defaults(&d);
    GpuMatWear z, zero;
    memset(&zero, 0, sizeof zero);
    mat_wear_pack(&d, &z);
    if (d.kind != WEAR_NONE || memcmp(&z, &zero, sizeof z)) BAD("the default wear isn't none / packed as 0");
    DirtLevels l = { 0, 0, 0, 0, 120 };
    if (dirt_pack(&l) != 0u) BAD("clean levels pack to %08x", dirt_pack(&l));
    l = (DirtLevels){ 1.0f, 0.5f, 0.25f, 1.0f, 150.0f };
    if (dirt_pack(&l) != (255u | 128u << 8 | 64u << 16 | 15u << 24 | 6u << 28)) BAD("the dirt word is %08x", dirt_pack(&l));
    Entity e = (Entity)0x100001u;
    DirtLevels r;
    dirt_clear();
    dirt_set_levels(e, &l);
    if (!dirt_get_levels(e, &r) || r.caked != 0.25f || r.clog != 1.0f || r.splash_height_cm != 150.0f) BAD("dirt_set_levels / get");
    dirt_set(e, 0.0f, 0.0f);
    if (!dirt_get_levels(e, &r) || r.caked != 0.25f) BAD("dirt_set dropped the caked mud");
    r = (DirtLevels){ 0 };
    dirt_set_levels(e, &r);
    if (dirt_get_levels(e, &r) || dirt_count()) BAD("a clean actor kept");
    float c = 0.0f;
    for (int i = 0; i < 600; i++) c = dirt_clog_next(c, 0.8f, 1.0f, 1.0f, 1.0f / 60.0f);
    float filled = c;
    for (int i = 0; i < 600; i++) c = dirt_clog_next(c, 0.0f, 0.0f, 10.0f, 1.0f / 60.0f);
    if (filled < 0.5f || c > filled * 0.6f || dirt_clog_next(0.0f, 1.0f, 0.0f, 0.0f, 0.1f) != 0.0f) BAD("the clog: filled %.2f, after the road %.2f", filled, c);
    DirtLevels w = { 0, 0.8f, 0.0f, 0, 0 };
    dirt_dry_step(&w, 30.0f, 30.0f);
    if (fabsf(w.splash - 0.4f) > 1e-4f || fabsf(w.caked - 0.4f) > 1e-4f) BAD("drying: splash %.3f caked %.3f", w.splash, w.caked);
    return ok;
}

// The example materials of the Farm plugin (plugins/FarmMudDirt/Content/Materials), made again by running the test with
// REALENGINE_WEAR_PRESETS=<folder>: one per preset, over a Principled BSDF of its usual color
static void presets_write(const char* out) {
    static const char* file[WEAR_PRESET_COUNT] = { "M_MachinePaint_New", "M_MachinePaint_Worked", "M_MachinePaint_Old", "M_BareMetal", "M_RustyMetal", "M_AgedRubber",
                                                   "M_Tire", "M_DustyGlass" };
    static const float color[WEAR_PRESET_COUNT][3] = { { 0.02f, 0.18f, 0.04f }, { 0.02f, 0.18f, 0.04f }, { 0.35f, 0.04f, 0.02f }, { 0.35f, 0.34f, 0.33f },
                                                       { 0.16f, 0.15f, 0.14f }, { 0.022f, 0.022f, 0.022f }, { 0.018f, 0.018f, 0.018f }, { 0.05f, 0.08f, 0.1f } };
    static const float metal[WEAR_PRESET_COUNT] = { 0, 0, 0, 1, 1, 0, 0, 0 }, rough[WEAR_PRESET_COUNT] = { 0.35f, 0.42f, 0.55f, 0.35f, 0.5f, 0.8f, 0.75f, 0.06f };
    static const float coat[WEAR_PRESET_COUNT] = { 1.0f, 0.8f, 0.4f, 0, 0, 0, 0, 0 };
    re_make_dirs(out);
    for (int i = 0; i < WEAR_PRESET_COUNT; i++) {
        char p[1200];
        snprintf(p, sizeof p, "%s/%s.rmat", out, file[i]);
        remove(p);
        Material* m = mat_create(p, false, NULL);
        if (!m) continue;
        principled_set(m, color[i], metal[i], rough[i], coat[i]);
        mat_wear_preset(&m->wear, i);
        mat_save(m);
    }
    printf("[RealEngine] wear_test: the preset materials written into %s\n", out);
}

// the test's own files (in the open project's Content): removed before and after, so no other test sees them
static void drop_entry(void* user, const ReDirEntry* e) {
    if (e->is_dir) return;
    char p[1400];
    snprintf(p, sizeof p, "%s/%s", (const char*)user, e->name);
    remove(p);
}
static void files_drop(void) {
    char dir[1200];
    snprintf(dir, sizeof dir, "%s/WearTest", content_root());
    re_dir_walk(dir, drop_entry, dir);
}

bool wear_selftest(void) {
    files_drop();
    bool ok = true;
    const char* po = getenv("REALENGINE_WEAR_PRESETS");
    if (po && po[0]) presets_write(po);
    char dir[1200];
    snprintf(dir, sizeof dir, "%s/WearTest", content_root());
    re_make_dirs(dir);
    ok = test_cube() && ok;
    ok = test_l_block() && ok;
    ok = test_quad(true) && ok;
    ok = test_quad(false) && ok;
    ok = test_rmesh(dir) && ok;
    ok = test_rmat(dir) && ok;
    ok = test_presets_and_dirt() && ok;
    if (ok) printf("[RealEngine] wear_test: bake, formats, presets and dirt words ok\n");
    return ok;
}

// ----- the scene "machine_wear" -----
enum { P_PAINT = 0, P_METAL, P_TIRE, P_GLASS, P_COUNT };
static const char* const k_names[P_COUNT] = { "Paint", "Metal", "Tire", "Glass" };
#define ROUNDS 6
#define FRAMES 30
static const int k_levels[3] = { 2, 3, 4 }; // High, Epic, Cinematic
static const float k_budget[3] = { 0.10f, 0.15f, 0.20f };
static struct {
    Material* mat[P_COUNT];
    MatWear wear[P_COUNT];
    Entity part[P_COUNT];
    int phase, frame, level, sub, n, round, wait, asked;
    double sum[2], rm[2][ROUNDS], cost[3][2], dlt[3];
    double px;       // the render's pixels at the measure
    uint8_t* shot[2]; // new, worn + dirty
    uint32_t sw, sh;
    bool done, fail;
} T;
#define CHECK(c, ...) do { if (!(c)) { printf("[RealEngine] FAIL: wear_test machine_wear: "); printf(__VA_ARGS__); printf("\n"); T.fail = true; } } while (0)

static Entity actor(World* w, uint64_t extra, const char* name, float x, float y, float z) {
    Entity e = ecs_create(w, COMP_BIT(COMP_NAME) | COMP_BIT(COMP_TRANSFORM) | extra);
    if (!e) return e;
    snprintf(((CName*)ecs_get(w, e, COMP_NAME))->text, RE_NAME_MAX, "%s", name);
    CTransform* t = ecs_get(w, e, COMP_TRANSFORM);
    t->location[0] = x, t->location[1] = y, t->location[2] = z, t->flags = MOBILITY_MOVABLE;
    t->scale[0] = t->scale[1] = t->scale[2] = 1.0f;
    return e;
}

static void parts_soup(Soup s[P_COUNT]) {
    // paint: the hood, the grille's frame, the rear body, the fenders, the cab's roof and posts
    box(&s[P_PAINT], 95, 0, 135, 75, 38, 28);
    box(&s[P_PAINT], 95, 0, 165, 70, 30, 3);
    box(&s[P_PAINT], -55, 0, 110, 75, 45, 22);
    for (int side = -1; side <= 1; side += 2) {
        box(&s[P_PAINT], -75, side * 78.0f, 177, 62, 26, 5);
        box_at(&s[P_PAINT], -2, side * 78.0f, 150, 28, 26, 5, -0.9f);
        box(&s[P_PAINT], 125, side * 62.0f, 118, 34, 17, 4);
        box(&s[P_PAINT], 5, side * 46.0f, 215, 4, 4, 70);
        box(&s[P_PAINT], -105, side * 46.0f, 215, 4, 4, 70);
    }
    box(&s[P_PAINT], -50, 0, 291, 70, 58, 7);
    // bare metal: the chassis, the axles, the grille's bars, the exhaust, the front weights, the rims
    box(&s[P_METAL], 40, 0, 92, 140, 24, 12);
    drum(&s[P_METAL], 125, 0, 55, 9, 60, 12);
    drum(&s[P_METAL], -75, 0, 80, 14, 70, 12);
    for (int i = 0; i < 7; i++) box(&s[P_METAL], 172, 0, 114 + i * 7.0f, 2.5f, 31, 2);
    box(&s[P_METAL], 190, 0, 90, 12, 34, 16);
    box(&s[P_METAL], 45, -34, 215, 5, 5, 55);
    for (int side = -1; side <= 1; side += 2) {
        drum(&s[P_METAL], -75, side * 99.0f, 80, 38, 3, 16);
        drum(&s[P_METAL], 125, side * 82.0f, 55, 24, 3, 16);
    }
    // the tires
    for (int side = -1; side <= 1; side += 2) {
        wheel(&s[P_TIRE], -75, side * 76.0f, 80, 20);
        wheel(&s[P_TIRE], 125, side * 66.0f, 55, 13);
    }
    // the cab's panes
    box(&s[P_GLASS], 3, 0, 215, 1.5f, 42, 66);
    box(&s[P_GLASS], -103, 0, 215, 1.5f, 42, 66);
    for (int side = -1; side <= 1; side += 2) box(&s[P_GLASS], -50, side * 46.0f, 215, 50, 1.5f, 66);
}

static void principled_set(Material* m, const float color[3], float metal, float rough, float coat) {
    MatGraph* g = m->graph;
    for (int i = 0; g && i < g->node_count; i++) {
        MatNode* n = &g->nodes[i];
        const MatNodeDef* d = mat_node_def(n->type);
        if (!d || strcmp(d->idname, "ShaderNodeBsdfPrincipled")) continue;
        for (int s = 0; s < d->nin; s++) {
            const char* nm = d->in[s].name;
            if (!strcmp(nm, "Base Color")) memcpy(n->in[s], color, 12), n->in[s][3] = 1.0f;
            else if (!strcmp(nm, "Metallic")) n->in[s][0] = metal;
            else if (!strcmp(nm, "Roughness")) n->in[s][0] = rough;
            else if (!strcmp(nm, "Coat Weight")) n->in[s][0] = coat;
            else if (!strcmp(nm, "Coat Roughness")) n->in[s][0] = 0.06f;
        }
    }
}

// the tractor's meshes (their wear baked) and materials in Content/WearTest, in T.mat / T.wear; the
// materials saved with no wear (apply() and wear_test_tractor_spawn set it)
static bool tractor_assets(Editor* ed) {
    static const int presets[P_COUNT] = { WEAR_PRESET_OLD_PAINT, WEAR_PRESET_RUSTY_METAL, WEAR_PRESET_TIRE, WEAR_PRESET_GLASS };
    static const float color[P_COUNT][3] = { { 0.02f, 0.18f, 0.04f }, { 0.12f, 0.12f, 0.12f }, { 0.018f, 0.018f, 0.018f }, { 0.05f, 0.08f, 0.1f } };
    static const float metal[P_COUNT] = { 0.0f, 1.0f, 0.0f, 0.0f }, rough[P_COUNT] = { 0.42f, 0.4f, 0.75f, 0.06f }, coat[P_COUNT] = { 1.0f, 0.0f, 0.0f, 0.0f };
    char dir[1200], path[1400];
    snprintf(dir, sizeof dir, "%s/WearTest", content_root());
    re_make_dirs(dir);
    Soup s[P_COUNT];
    memset(s, 0, sizeof s);
    parts_soup(s);
    double bake_ms = 0.0;
    uint32_t verts = 0;
    for (int p = 0; p < P_COUNT; p++) {
        MeshBuilt m;
        if (!soup_build(&s[p], &m)) return false;
        double t0 = re_time_seconds();
        if (!attach_bake(&m, NULL)) return false;
        bake_ms += (re_time_seconds() - t0) * 1000.0, verts += m.nv;
        snprintf(path, sizeof path, "%s/SM_Wear%s.rmesh", dir, k_names[p]);
        bool wrote = rmesh_write(path, &m);
        mesh_built_free(&m);
        if (!wrote) return false;
        snprintf(path, sizeof path, "%s/M_Wear%s.rmat", dir, k_names[p]);
        remove(path);
        T.mat[p] = mat_create(path, false, NULL);
        if (!T.mat[p]) return false;
        principled_set(T.mat[p], color[p], metal[p], rough[p], coat[p]);
        mat_wear_preset(&T.wear[p], presets[p]);
        T.mat[p]->wear.kind = WEAR_NONE;
        mat_save(T.mat[p]);
        mat_mark_dirty(T.mat[p]);
    }
    printf("[RealEngine] machine_wear: %u vertices baked in %.0f ms\n", verts, bake_ms);
    if (!render_meshes_reload(ed->vk)) return false;
    return true;
}
// the four parts as static actors at `at`, turned by yaw (their meshes are built around the origin)
static bool tractor_actors(World* w, const float at[3], float yaw) {
    for (int p = 0; p < P_COUNT; p++) {
        char vp[200];
        snprintf(vp, sizeof vp, "/Content/WearTest/SM_Wear%s.rmesh", k_names[p]);
        T.part[p] = actor(w, COMP_BIT(COMP_STATIC_MESH), k_names[p], at[0], at[1], at[2]);
        CStaticMesh* sm = ecs_get(w, T.part[p], COMP_STATIC_MESH);
        CTransform* pt = ecs_get(w, T.part[p], COMP_TRANSFORM);
        if (!sm || !pt) return false;
        pt->rotation[1] = yaw;
        sm->mesh = render_mesh_id_of(vp), sm->material = T.mat[p]->hash, sm->cast_shadow = 1;
        sm->base_color[0] = sm->base_color[1] = sm->base_color[2] = 0.7f, sm->roughness = 0.5f;
        CHECK(render_mesh_has_wear(sm->mesh), "%s's mesh has no wear on the GPU", k_names[p]);
    }
    return true;
}

static bool scene_make(Editor* ed) {
    World* w = &ed->world;
    if (!tractor_assets(ed)) return false;
    ecs_shutdown(w);
    ecs_init(w);
    ed->selected = ENTITY_NONE;
    Entity ground = actor(w, COMP_BIT(COMP_STATIC_MESH), "Ground", 0, 0, -10);
    CStaticMesh* gm = ecs_get(w, ground, COMP_STATIC_MESH);
    gm->mesh = SHAPE_CUBE, gm->base_color[0] = 0.14f, gm->base_color[1] = 0.11f, gm->base_color[2] = 0.075f, gm->roughness = 0.9f, gm->cast_shadow = 1;
    CTransform* gt = ecs_get(w, ground, COMP_TRANSFORM);
    gt->scale[0] = gt->scale[1] = 40.0f, gt->scale[2] = 0.2f, gt->flags = MOBILITY_STATIC;
    Entity sun = actor(w, COMP_BIT(COMP_LIGHT), "Sun", 0, 0, 2000);
    CLight* sl = ecs_get(w, sun, COMP_LIGHT);
    sl->type = LIGHT_DIRECTIONAL, sl->intensity = 60000.0f, sl->cast_shadows = 1, sl->color[0] = sl->color[1] = sl->color[2] = 1.0f;
    CTransform* st = ecs_get(w, sun, COMP_TRANSFORM);
    st->rotation[0] = -42.0f, st->rotation[1] = 108.0f;
    Entity sky = actor(w, COMP_BIT(COMP_LIGHT), "Sky", 0, 0, 1800);
    CLight* kl = ecs_get(w, sky, COMP_LIGHT);
    kl->type = LIGHT_SKY, kl->intensity = 1.0f, kl->color[0] = kl->color[1] = kl->color[2] = 1.0f;
    { const float at[3] = { 0.0f, 0.0f, 0.0f }; if (!tractor_actors(w, at, 0.0f)) return false; }
    // the tractor filling the view, from the front left, a little above
    ed->cam.pos[0] = 390.0f, ed->cam.pos[1] = -330.0f, ed->cam.pos[2] = 255.0f;
    ed->cam.yaw = 138.5f, ed->cam.pitch = -13.0f;
    return true;
}

// the wear and the dirt on (the materials' kinds and the actors' levels) or off
static void apply(bool on) {
    for (int p = 0; p < P_COUNT; p++) {
        T.mat[p]->wear = T.wear[p];
        if (!on) T.mat[p]->wear.kind = WEAR_NONE;
        T.mat[p]->live_until = re_time_seconds() + 5.0; // (the wear alone: the slot written, no bake)
        mat_mark_dirty(T.mat[p]);
        DirtLevels l = { 0.35f, 0.45f, 0.55f, p == P_TIRE ? 0.9f : 0.0f, 125.0f };
        if (!on) memset(&l, 0, sizeof l);
        dirt_set_levels(T.part[p], &l);
    }
}

static void set_level(Editor* ed, int level) { render_scalability(level, &ed->msaa, &ed->gi), ed->scalability = level; }

static bool grab(Editor* ed, int i, const char* name) {
    if (!T.asked) {
        const float all[4] = { 0.0f, 0.0f, 100000.0f, 100000.0f };
        ed->vk->grab_ready = false;
        vkctx_request_grab(ed->vk, all);
        T.asked = 1;
        return false;
    }
    if (!ed->vk->grab_ready) return false;
    // (the viewport's rectangle of the window, so the reference doesn't hold the editor's panels)
    uint32_t gw = ed->vk->grab_w, gh = ed->vk->grab_h;
    const RenderView* rv = &ed->render_view;
    uint32_t x0 = (uint32_t)rv->x, y0 = (uint32_t)rv->y, w = (uint32_t)rv->w, h = (uint32_t)rv->h;
    if (!w || !h || x0 + w > gw || y0 + h > gh) x0 = y0 = 0, w = gw, h = gh;
    T.shot[i] = malloc((size_t)w * h * 3);
    for (uint32_t y = 0; T.shot[i] && y < h; y++) memcpy(T.shot[i] + (size_t)y * w * 3, ed->vk->grab_px + ((size_t)(y0 + y) * gw + x0) * 3, (size_t)w * 3);
    T.sw = w, T.sh = h;
    const char* dir = getenv("REALENGINE_WEAR_SHOT");
    if (dir && dir[0] && T.shot[i]) {
        char p[1200];
        re_make_dirs(dir);
        snprintf(p, sizeof p, "%s/%s.png", dir, name);
        vkctx_png_write_rgb(p, T.shot[i], w, h);
    }
    ed->vk->grab_ready = false, T.asked = 0;
    return true;
}

static int by_double(const void* a, const void* b) { double x = *(const double*)a, y = *(const double*)b; return x < y ? -1 : x > y; }
static double median(const double* v, int n) {
    double t[ROUNDS];
    memcpy(t, v, sizeof(double) * (size_t)n);
    qsort(t, (size_t)n, sizeof(double), by_double);
    return (t[(n - 1) / 2] + t[n / 2]) * 0.5;
}

static void step(Editor* ed, double dt) {
    (void)dt;
    T.frame++;
    if (T.done) return;
    switch (T.phase) {
    case 0: // new (no wear, clean): photographed after the bakes and the exposure settled
        if (T.frame < 200 || render_pipelines_pending() || !grab(ed, 0, "antes")) break;
        apply(true);
        T.phase = 1, T.frame = 0;
        break;
    case 1:
        { // (the wear's RE_EXT pipelines made: its runs drawn with them)
            uint32_t plain = 0, ext = 0, meshes = 0;
            render_ext_runs(&plain, &ext, &meshes);
            if (!ext || render_pipelines_pending()) T.frame = T.frame > 20 ? 20 : T.frame;
        }
        if (T.frame < 160 || !grab(ed, 1, "depois")) break;
        T.phase = 2, T.frame = 0, T.level = 0, T.sub = 0, T.n = 0, T.round = 0, T.wait = 120;
        set_level(ed, k_levels[0]);
        break;
    case 2: { // on (sub 0) against off (sub 1) in rounds of a few frames each: the GPU's clock drifts
        if (render_pipelines_pending()) break;
        if (T.wait > 0) {
            T.wait--;
            break;
        }
        T.sum[T.sub] += render_stats()->gpu_main_ms;
        if (++T.n < FRAMES) break;
        T.rm[T.sub][T.round] = T.sum[T.sub] / T.n, T.sum[T.sub] = 0.0, T.n = 0, T.wait = 16;
        if (++T.sub > 1) T.sub = 0, T.round++;
        if (T.round >= ROUNDS) {
            double d[ROUNDS];
            for (int r = 0; r < ROUNDS; r++) d[r] = T.rm[0][r] - T.rm[1][r];
            const RenderView* rv = &ed->render_view;
            T.px = fmax((double)rv->w * rv->h, 1.0);
            T.dlt[T.level] = median(d, ROUNDS) * (2560.0 * 1440.0) / T.px;
            T.cost[T.level][0] = median(T.rm[0], ROUNDS), T.cost[T.level][1] = median(T.rm[1], ROUNDS);
            T.round = 0;
            if (++T.level >= 3) {
                T.done = true;
                break;
            }
            set_level(ed, k_levels[T.level]);
            T.wait = 150;
        }
        apply(T.sub == 0);
        break;
    }
    default: break;
    }
}

bool wear_scene_setup(Editor* ed) {
    memset(&T, 0, sizeof T);
    render_set_detail(true);
    project()->dyn_res = false; // (a fixed render size: the on / off rounds measured at the same pixels)
    set_level(ed, 3);
    ed->auto_exposure = false, ed->exposure_ev100 = 14.0f; // (held: the pictures compare the surfaces, not the exposure)
    if (!scene_make(ed)) {
        printf("[RealEngine] FAIL: wear_test: the scene machine_wear was not made\n");
        return false;
    }
    ed->test_step = step; // (called while playing)
    editor_play(ed, 0.0);
    return !T.fail;
}

// (N31) the tractor for another test's scene (farm_realism): see wear_test.h
bool wear_test_tractor_assets(Editor* ed) {
    memset(&T, 0, sizeof T);
    return tractor_assets(ed);
}
bool wear_test_tractor_spawn(World* w, const float at[3], float yaw) {
    if (!tractor_actors(w, at, yaw)) return false;
    for (int p = 0; p < P_COUNT; p++) {
        T.mat[p]->wear = T.wear[p];
        T.mat[p]->live_until = re_time_seconds() + 5.0;
        mat_mark_dirty(T.mat[p]);
    }
    return !T.fail;
}
void wear_test_tractor_dirt(void) {
    for (int p = 0; p < P_COUNT; p++) {
        DirtLevels l = { 0.35f, 0.45f, 0.55f, p == P_TIRE ? 0.9f : 0.0f, 125.0f };
        dirt_set_levels(T.part[p], &l);
    }
}
void wear_test_tractor_drop(void) { files_drop(); }

// the mean difference per channel of two pictures, each averaged down to 320 x 180 first
#define RW 320
#define RH 180
static void shrink(const uint8_t* px, uint32_t w, uint32_t h, uint32_t comps, uint8_t* out) {
    for (uint32_t y = 0; y < RH; y++)
        for (uint32_t x = 0; x < RW; x++) {
            uint32_t x0 = x * w / RW, x1 = (x + 1) * w / RW, y0 = y * h / RH, y1 = (y + 1) * h / RH;
            uint32_t sum[3] = { 0 }, n = 0;
            for (uint32_t b = y0; b < y1; b++)
                for (uint32_t a = x0; a < x1; a++, n++)
                    for (int c = 0; c < 3; c++) sum[c] += px[((size_t)b * w + a) * comps + c];
            for (int c = 0; c < 3; c++) out[(y * RW + x) * 3 + c] = (uint8_t)(n ? sum[c] / n : 0);
        }
}
static double mean_diff(const uint8_t* a, const uint8_t* b) {
    double s = 0.0;
    for (size_t i = 0; i < (size_t)RW * RH * 3; i++) s += abs((int)a[i] - (int)b[i]);
    return s / ((double)RW * RH * 3);
}

bool wear_scene_check(Editor* ed) {
    (void)ed;
    CHECK(T.done, "the bench ended first (phase %d, level %d, frame %d, grab asked %d)", T.phase, T.level, T.frame, T.asked);
    CHECK(T.shot[0] && T.shot[1], "the photos were not taken");
    if (T.shot[0] && T.shot[1]) {
        static uint8_t a[RW * RH * 3], b[RW * RH * 3], r[RW * RH * 3];
        shrink(T.shot[0], T.sw, T.sh, 3, a), shrink(T.shot[1], T.sw, T.sh, 3, b);
        double d = mean_diff(a, b);
        printf("[RealEngine] machine_wear: new against worn and dirty: mean difference %.2f of 255\n", d);
        CHECK(d > 2.0, "the wear and the dirt barely change the picture (%.2f)", d);
        const char* ref = getenv("REALENGINE_WEAR_REF");
        if (ref && ref[0]) {
            uint32_t w = 0, h = 0;
            uint8_t* px = mat_load_image_rgba(ref, &w, &h);
            if (!px) {
                const char* make = getenv("REALENGINE_WEAR_REF_WRITE");
                CHECK(make != NULL, "the reference %s was not read", ref);
                if (make) vkctx_png_write_rgb(ref, b, RW, RH), printf("[RealEngine] machine_wear: reference written: %s\n", ref);
            } else {
                shrink(px, w, h, 4, r);
                double dr = mean_diff(r, b), dn = mean_diff(r, a);
                printf("[RealEngine] machine_wear: against the reference: %.2f of 255 (the new machine: %.2f)\n", dr, dn);
                CHECK(dr < 4.0 && dr < dn * 0.6, "the worn machine's picture left its reference (%.2f; the new one %.2f)", dr, dn);
                free(px);
            }
        }
    }
    int64_t spill = render_shader_spill();
    printf("[RealEngine] machine_wear: shader spill %lld bytes\n", (long long)spill);
    CHECK(spill <= 64, "the main pass's shaders spill %lld bytes (64 allowed)", (long long)spill); // (shader_spill's limit; the user's ok, 2026-11-27)
    for (int l = 0; l < 3 && T.done; l++) {
        printf("[RealEngine] machine_wear at %s: main pass %.3f ms with wear and dirt, %.3f without: +%.3f ms at 1440p (budget %.2f)\n",
               render_scalability_name(k_levels[l]), T.cost[l][0], T.cost[l][1], T.dlt[l], k_budget[l]);
        CHECK(T.dlt[l] <= k_budget[l], "the wear and the dirt cost %.3f ms at 1440p on %s (budget %.2f)", T.dlt[l], render_scalability_name(k_levels[l]), k_budget[l]);
    }
    for (int i = 0; i < 2; i++) free(T.shot[i]), T.shot[i] = NULL;
    files_drop();
    if (!T.fail) printf("[RealEngine] wear_test: PASSED\n");
    return !T.fail;
}
