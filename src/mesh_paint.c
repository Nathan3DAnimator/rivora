// (2026-11-26, lote 2) Mesh Paint (mesh_paint.h): the open mesh's sections as the file has them (rmesh_read_all: the
// renderer's vertex order), their colors painted on the CPU and written to the GPU's copy by the changed range.
#include "mesh_paint.h"

#include <math.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include "mesh_build.h"
#include "platform.h"
#include "platform_files.h"
#include "render.h"

#define PAINT_UNDO 32

static struct {
    char path[1024];
    MeshBuilt sec[RMESH_MAX_SECTIONS];
    uint32_t ids[RMESH_MAX_SECTIONS], n, total;
    uint32_t* undo[PAINT_UNDO], *redo[PAINT_UNDO]; // (every section's colors, one after the other)
    int nundo, nredo;
    bool stroke, changed, dirty;
    double ms;
    // each section's vertices in a grid (CSR by cell): a dab visits the cells under the brush only
    struct { float mn[3], cell; uint32_t dim[3], *first, *list; } grid[RMESH_MAX_SECTIONS];
} P;

static void grid_build(uint32_t s) {
    const MeshBuilt* m = &P.sec[s];
    float mn[3] = { 1e30f, 1e30f, 1e30f }, mx[3] = { -1e30f, -1e30f, -1e30f };
    for (uint32_t v = 0; v < m->nv; v++)
        for (int k = 0; k < 3; k++) mn[k] = fminf(mn[k], m->v[v].pos[k]), mx[k] = fmaxf(mx[k], m->v[v].pos[k]);
    float ext = fmaxf(fmaxf(mx[0] - mn[0], mx[1] - mn[1]), fmaxf(mx[2] - mn[2], 1e-3f));
    // ~16 vertices a cell over the mesh's largest side (at most 64 cells a side)
    float side = cbrtf((float)m->nv / 16.0f);
    float cell = ext / fminf(fmaxf(side, 1.0f), 64.0f);
    uint32_t dim[3], nc = 1;
    for (int k = 0; k < 3; k++) dim[k] = (uint32_t)((mx[k] - mn[k]) / cell) + 1u, nc *= dim[k];
    uint32_t* first = calloc((size_t)nc + 2u, 4), *list = malloc(4u * (size_t)m->nv + 4u);
    if (!first || !list || nc > (1u << 22)) {
        free(first), free(list);
        return;
    }
    uint32_t* cid = malloc(4u * (size_t)m->nv + 4u);
    if (!cid) { free(first), free(list); return; }
    for (uint32_t v = 0; v < m->nv; v++) {
        uint32_t c[3];
        for (int k = 0; k < 3; k++) {
            uint32_t q = (uint32_t)((m->v[v].pos[k] - mn[k]) / cell);
            c[k] = q < dim[k] ? q : dim[k] - 1u;
        }
        cid[v] = (c[2] * dim[1] + c[1]) * dim[0] + c[0];
        first[cid[v] + 2u]++;
    }
    for (uint32_t c = 0; c < nc; c++) first[c + 2u] += first[c + 1u];
    for (uint32_t v = 0; v < m->nv; v++) list[first[cid[v] + 1u]++] = v;
    free(cid);
    memcpy(P.grid[s].mn, mn, 12), P.grid[s].cell = cell, memcpy(P.grid[s].dim, dim, 12), P.grid[s].first = first, P.grid[s].list = list;
}

static uint32_t* colors_take(void) {
    uint32_t* c = malloc(4u * (size_t)P.total + 4u);
    if (!c) return NULL;
    for (uint32_t s = 0, o = 0; s < P.n; o += P.sec[s].nv, s++) memcpy(c + o, P.sec[s].col, 4u * (size_t)P.sec[s].nv);
    return c;
}
static void colors_put(const uint32_t* c) {
    for (uint32_t s = 0, o = 0; s < P.n; o += P.sec[s].nv, s++) {
        memcpy(P.sec[s].col, c + o, 4u * (size_t)P.sec[s].nv);
        if (P.ids[s]) render_mesh_colors_write(P.ids[s], 0, P.sec[s].nv, P.sec[s].col);
    }
}
static void push(uint32_t** st, int* n, uint32_t* c) {
    if (*n == PAINT_UNDO) free(st[0]), memmove(st, st + 1, sizeof(st[0]) * (PAINT_UNDO - 1)), (*n)--;
    st[(*n)++] = c;
}
static void clear_stack(uint32_t** st, int* n) {
    for (int i = 0; i < *n; i++) free(st[i]);
    *n = 0;
}

void mesh_paint_close(void) {
    if (P.changed) mesh_paint_save();
    for (uint32_t s = 0; s < P.n; s++) mesh_built_free(&P.sec[s]), free(P.grid[s].first), free(P.grid[s].list);
    clear_stack(P.undo, &P.nundo), clear_stack(P.redo, &P.nredo);
    memset(&P, 0, sizeof P);
}

bool mesh_paint_begin(const char* path, const uint32_t* ids, uint32_t nsec, bool* added) {
    if (added) *added = false;
    if (P.n && !strcmp(P.path, path)) return true;
    mesh_paint_close();
    uint32_t n = rmesh_read_all(path, P.sec, RMESH_MAX_SECTIONS, 1u << 24, 1u << 26);
    if (!n) return false;
    if (P.sec[0].flags & RMESH_SKINNED) { // (a skin: its colors come from its import)
        for (uint32_t s = 0; s < n; s++) mesh_built_free(&P.sec[s]);
        return false;
    }
    P.n = n;
    snprintf(P.path, sizeof P.path, "%s", path);
    bool none = false;
    for (uint32_t s = 0; s < n; s++) {
        P.ids[s] = ids && s < nsec ? ids[s] : 0u;
        P.total += P.sec[s].nv;
        if (!P.sec[s].col) {
            P.sec[s].col = malloc(4u * (size_t)P.sec[s].nv);
            if (!P.sec[s].col) {
                mesh_paint_close();
                return false;
            }
            memset(P.sec[s].col, 0xFF, 4u * (size_t)P.sec[s].nv);
            none = true;
        }
    }
    for (uint32_t s = 0; s < n; s++) grid_build(s);
    if (none) mesh_paint_save(); // (white everywhere: the look unchanged, the renderer gets room for the colors)
    if (added) *added = none;
    return true;
}

bool mesh_paint_active(const char* path) { return P.n && (!path || !strcmp(P.path, path)); }
uint32_t mesh_paint_vertices(void) { return P.total; }
uint32_t mesh_paint_color(uint32_t s, uint32_t v) { return s < P.n && v < P.sec[s].nv ? P.sec[s].col[v] : 0u; }
const float* mesh_paint_position(uint32_t s, uint32_t v) { return s < P.n && v < P.sec[s].nv ? P.sec[s].v[v].pos : NULL; }
double mesh_paint_last_ms(void) { return P.ms; }

static bool inv_rows(const float r[3][4], float o[3][4]) {
    float a = r[0][0], b = r[0][1], c = r[0][2], d = r[1][0], e = r[1][1], f = r[1][2], g = r[2][0], h = r[2][1], i = r[2][2];
    float A = e * i - f * h, B = -(d * i - f * g), C = d * h - e * g, det = a * A + b * B + c * C;
    if (fabsf(det) < 1e-20f) return false;
    float id = 1.0f / det, m[3][3] = { { A * id, -(b * i - c * h) * id, (b * f - c * e) * id }, { B * id, (a * i - c * g) * id, -(a * f - c * d) * id },
                                       { C * id, -(a * h - b * g) * id, (a * e - b * d) * id } };
    for (int k = 0; k < 3; k++) {
        o[k][0] = m[k][0], o[k][1] = m[k][1], o[k][2] = m[k][2];
        o[k][3] = -(m[k][0] * r[0][3] + m[k][1] * r[1][3] + m[k][2] * r[2][3]);
    }
    return true;
}

uint32_t mesh_paint_dab(const float rows[3][4], const float hit[3], const PaintBrush* b, float dt) {
    if (!P.n || b->radius <= 0.0f) return 0;
    double t0 = re_time_seconds();
    if (!P.stroke) {
        uint32_t* c = colors_take();
        if (!c) return 0;
        push(P.undo, &P.nundo, c);
        P.stroke = true, P.dirty = false;
    }
    uint32_t mask = b->mode == PAINT_BLEND ? 1u << (b->blend_channel & 3) : b->channels & 15u;
    uint8_t target[4];
    for (int k = 0; k < 4; k++)
        target[k] = b->mode == PAINT_BLEND ? (b->erase ? 0 : 255) : b->erase ? 255 : b->color[k];
    float a = fminf(fmaxf(b->strength, 0.0f), 1.0f), inner = b->radius * (1.0f - fminf(fmaxf(b->falloff, 0.0f), 1.0f));
    float steps = fmaxf(dt, 0.0f) * 30.0f;
    // the brush in the mesh's space when its scale is the same on every axis (no transform per vertex), else in the world
    float sx = sqrtf(rows[0][0] * rows[0][0] + rows[1][0] * rows[1][0] + rows[2][0] * rows[2][0]);
    float sy = sqrtf(rows[0][1] * rows[0][1] + rows[1][1] * rows[1][1] + rows[2][1] * rows[2][1]);
    float sz = sqrtf(rows[0][2] * rows[0][2] + rows[1][2] * rows[1][2] + rows[2][2] * rows[2][2]);
    float inv[3][4], lh[3];
    bool local = fabsf(sx - sy) < 1e-4f * sx && fabsf(sx - sz) < 1e-4f * sx && sx > 1e-8f && inv_rows(rows, inv);
    if (local)
        for (int k = 0; k < 3; k++) lh[k] = inv[k][0] * hit[0] + inv[k][1] * hit[1] + inv[k][2] * hit[2] + inv[k][3];
    float scale = local ? 1.0f / sx : 1.0f, r = b->radius * scale, r2 = r * r, in = inner * scale;
    const float* h = local ? lh : hit;
    uint32_t changed = 0;
    // the brush's box in the mesh's space (a sphere through the inverse rows: its half sides)
    float ibox[3][2];
    bool boxed = inv_rows(rows, inv);
    if (boxed && !local)
        for (int k = 0; k < 3; k++) lh[k] = inv[k][0] * hit[0] + inv[k][1] * hit[1] + inv[k][2] * hit[2] + inv[k][3];
    for (int k = 0; boxed && k < 3; k++) {
        float e = b->radius * sqrtf(inv[k][0] * inv[k][0] + inv[k][1] * inv[k][1] + inv[k][2] * inv[k][2]);
        ibox[k][0] = lh[k] - e, ibox[k][1] = lh[k] + e;
    }
    for (uint32_t s = 0; s < P.n; s++) {
        MeshBuilt* m = &P.sec[s];
        uint32_t lo = UINT32_MAX, hi = 0;
        uint32_t c0[3] = { 0, 0, 0 }, c1[3] = { 0, 0, 0 };
        bool grid = boxed && P.grid[s].first;
        if (grid) {
            bool out = false;
            for (int k = 0; k < 3; k++) {
                float a0 = (ibox[k][0] - P.grid[s].mn[k]) / P.grid[s].cell, a1 = (ibox[k][1] - P.grid[s].mn[k]) / P.grid[s].cell;
                if (a1 < 0.0f || a0 >= (float)P.grid[s].dim[k]) out = true;
                c0[k] = a0 < 0.0f ? 0u : (uint32_t)a0, c1[k] = a1 >= (float)P.grid[s].dim[k] ? P.grid[s].dim[k] - 1u : (uint32_t)a1;
            }
            if (out) continue;
        }
        uint32_t cx = c0[0], cy = c0[1], cz = c0[2], li = 0, lend = 0;
        for (;;) {
            uint32_t v;
            if (grid) { // (the next vertex of the cells in the box, cell after cell)
                while (li == lend) {
                    if (cz > c1[2]) break;
                    uint32_t c = (cz * P.grid[s].dim[1] + cy) * P.grid[s].dim[0] + cx;
                    li = P.grid[s].first[c], lend = P.grid[s].first[c + 1u];
                    if (++cx > c1[0]) cx = c0[0], ++cy > c1[1] ? (cy = c0[1], cz++) : 0;
                }
                if (li == lend) break;
                v = P.grid[s].list[li++];
            } else {
                if (li >= m->nv) break;
                v = li++;
            }
            const float* p = m->v[v].pos;
            float w[3];
            if (local) w[0] = p[0], w[1] = p[1], w[2] = p[2];
            else
                for (int k = 0; k < 3; k++) w[k] = rows[k][0] * p[0] + rows[k][1] * p[1] + rows[k][2] * p[2] + rows[k][3];
            float dx = w[0] - h[0], dy = w[1] - h[1], dz = w[2] - h[2], d2 = dx * dx + dy * dy + dz * dz;
            if (d2 >= r2) continue;
            float d = sqrtf(d2), wt = d <= in ? 1.0f : 1.0f - (d - in) / fmaxf(r - in, 1e-6f);
            float aa = a * wt, alpha = aa >= 1.0f ? 1.0f : 1.0f - powf(1.0f - aa, steps);
            if (alpha <= 0.0f) continue;
            uint32_t c = m->col[v], o = c;
            for (int k = 0; k < 4; k++) {
                if (!(mask >> k & 1u)) continue;
                float cur = (float)((c >> (8 * k)) & 255u), nv = cur + ((float)target[k] - cur) * alpha;
                uint32_t q = (uint32_t)lroundf(fminf(fmaxf(nv, 0.0f), 255.0f));
                c = (c & ~(255u << (8 * k))) | (q << (8 * k));
            }
            if (c == o) continue;
            m->col[v] = c, changed++;
            if (v < lo) lo = v;
            if (v > hi) hi = v;
        }
        if (lo <= hi && P.ids[s]) render_mesh_colors_write(P.ids[s], lo, hi - lo + 1u, m->col + lo);
    }
    if (changed) P.dirty = true, P.changed = true;
    P.ms = (re_time_seconds() - t0) * 1000.0;
    return changed;
}

bool mesh_paint_stroke_end(void) {
    if (!P.stroke) return false;
    P.stroke = false;
    if (!P.dirty) { // (nothing painted: no step)
        free(P.undo[--P.nundo]);
        return false;
    }
    clear_stack(P.redo, &P.nredo);
    mesh_paint_save();
    return true;
}

bool mesh_paint_fill(const PaintBrush* b) {
    if (!P.n) return false;
    if (P.stroke) mesh_paint_stroke_end();
    // a dab as big as the mesh: every vertex at the brush's middle
    static const float id[3][4] = { { 1, 0, 0, 0 }, { 0, 1, 0, 0 }, { 0, 0, 1, 0 } };
    PaintBrush f = *b;
    f.radius = 1e9f, f.falloff = 0.0f;
    float at[3] = { 0, 0, 0 };
    mesh_paint_dab(id, at, &f, 1.0f / 30.0f);
    return mesh_paint_stroke_end();
}

bool mesh_paint_undo(void) {
    if (!P.n || !P.nundo) return false;
    if (P.stroke) mesh_paint_stroke_end();
    uint32_t* now = colors_take();
    if (!now) return false;
    uint32_t* c = P.undo[--P.nundo];
    colors_put(c), free(c);
    push(P.redo, &P.nredo, now);
    P.changed = true;
    mesh_paint_save();
    return true;
}
bool mesh_paint_redo(void) {
    if (!P.n || !P.nredo) return false;
    uint32_t* now = colors_take();
    if (!now) return false;
    uint32_t* c = P.redo[--P.nredo];
    colors_put(c), free(c);
    push(P.undo, &P.nundo, now);
    P.changed = true;
    mesh_paint_save();
    return true;
}

void mesh_paint_sync_gpu(void) {
    for (uint32_t s = 0; s < P.n; s++)
        if (P.ids[s]) render_mesh_colors_write(P.ids[s], 0, P.sec[s].nv, P.sec[s].col);
}

bool mesh_paint_save(void) {
    if (!P.n) return false;
    bool ok = P.n > 1 ? rmesh_write_sections(P.path, P.sec, P.n) : rmesh_write(P.path, &P.sec[0]);
    if (ok) P.changed = false;
    return ok;
}

bool mesh_paint_trace(const float rows[3][4], const float ro[3], const float rd[3], float* tout) {
    float inv[3][4], o[3], d[3];
    if (!P.n || !inv_rows(rows, inv)) return false;
    for (int k = 0; k < 3; k++) {
        o[k] = inv[k][0] * ro[0] + inv[k][1] * ro[1] + inv[k][2] * ro[2] + inv[k][3];
        d[k] = inv[k][0] * rd[0] + inv[k][1] * rd[1] + inv[k][2] * rd[2];
    }
    float best = 1e30f;
    for (uint32_t s = 0; s < P.n; s++) {
        const MeshBuilt* m = &P.sec[s];
        uint32_t f = m->lods.first_index[0], c = m->lods.index_count[0];
        for (uint32_t i = f; i + 2u < f + c + 1u && i + 2u < m->ni; i += 3) {
            const float* p0 = m->v[m->idx[i]].pos, *p1 = m->v[m->idx[i + 1]].pos, *p2 = m->v[m->idx[i + 2]].pos;
            float e1[3] = { p1[0] - p0[0], p1[1] - p0[1], p1[2] - p0[2] }, e2[3] = { p2[0] - p0[0], p2[1] - p0[1], p2[2] - p0[2] };
            float pv[3] = { d[1] * e2[2] - d[2] * e2[1], d[2] * e2[0] - d[0] * e2[2], d[0] * e2[1] - d[1] * e2[0] };
            float det = e1[0] * pv[0] + e1[1] * pv[1] + e1[2] * pv[2];
            if (fabsf(det) < 1e-12f) continue;
            float iv = 1.0f / det, tv[3] = { o[0] - p0[0], o[1] - p0[1], o[2] - p0[2] };
            float u = (tv[0] * pv[0] + tv[1] * pv[1] + tv[2] * pv[2]) * iv;
            if (u < 0.0f || u > 1.0f) continue;
            float qv[3] = { tv[1] * e1[2] - tv[2] * e1[1], tv[2] * e1[0] - tv[0] * e1[2], tv[0] * e1[1] - tv[1] * e1[0] };
            float v = (d[0] * qv[0] + d[1] * qv[1] + d[2] * qv[2]) * iv;
            if (v < 0.0f || u + v > 1.0f) continue;
            float t = (e2[0] * qv[0] + e2[1] * qv[1] + e2[2] * qv[2]) * iv;
            if (t > 0.0f && t < best) best = t;
        }
    }
    if (best >= 1e30f) return false;
    if (tout) *tout = best;
    return true;
}

// --- the test ---

static int g_pf;
static void pchk(bool ok, const char* what, double got, double want) {
    printf("[RealEngine] mesh_paint: %-46s %10.3f (expected %.3f) %s\n", what, got, want, ok ? "ok" : "FAIL");
    if (!ok) g_pf++;
}
static uint32_t nearest(float x, float y) { // (section 0's vertex nearest (x, y, 0))
    uint32_t best = 0;
    float bd = 1e30f;
    for (uint32_t v = 0; v < P.sec[0].nv; v++) {
        const float* p = P.sec[0].v[v].pos;
        float d = (p[0] - x) * (p[0] - x) + (p[1] - y) * (p[1] - y);
        if (d < bd) bd = d, best = v;
    }
    return best;
}

bool mesh_paint_selftest(const char* scratch) {
    g_pf = 0;
    re_make_dirs(scratch);
    char path[1024];
    snprintf(path, sizeof path, "%s/paint_grid.rmesh", scratch);
    // a 10 x 10 m grid of 317 x 317 vertices (100 489), 3.16 cm apart, at z 0
    const uint32_t N = 317;
    GpuVertex* v = calloc((size_t)N * N, sizeof(GpuVertex));
    uint32_t* idx = malloc(4u * (N - 1) * (N - 1) * 6u);
    if (!v || !idx) return false;
    float up[3] = { 0, 0, 1 };
    uint32_t oct = 0;
    { // (+Z in the octahedral layout: x = y = 0)
        (void)up;
        oct = 0;
    }
    for (uint32_t y = 0; y < N; y++)
        for (uint32_t x = 0; x < N; x++) {
            GpuVertex* g = &v[y * N + x];
            g->pos[0] = -500.0f + 1000.0f * (float)x / (float)(N - 1), g->pos[1] = -500.0f + 1000.0f * (float)y / (float)(N - 1);
            g->normal_oct = oct, g->uv[0] = (float)x / (float)(N - 1), g->uv[1] = (float)y / (float)(N - 1), g->uv2[0] = g->uv2[1] = -1.0f;
        }
    uint32_t ni = 0;
    for (uint32_t y = 0; y + 1 < N; y++)
        for (uint32_t x = 0; x + 1 < N; x++) {
            uint32_t a = y * N + x, b2 = a + 1, c = a + N, d = c + 1;
            idx[ni++] = a, idx[ni++] = b2, idx[ni++] = d, idx[ni++] = a, idx[ni++] = d, idx[ni++] = c;
        }
    MeshBuilt mb;
    bool ok = mesh_build_indexed(v, N * N, idx, ni, false, false, &mb) && rmesh_write(path, &mb);
    if (ok) mesh_built_free(&mb);
    free(v), free(idx);
    pchk(ok, "a 100 489 vertex grid written", ok, 1);
    bool added = false;
    ok = ok && mesh_paint_begin(path, NULL, 0, &added);
    pchk(ok && added && mesh_paint_vertices() == N * N, "opened, white colors added", mesh_paint_vertices(), N * N);
    if (!ok) return false;
    MeshBuilt chk;
    bool has = rmesh_read(path, &chk, 1u << 24, 1u << 26);
    pchk(has && chk.col && chk.col[0] == 0xFFFFFFFFu, "the file has its colors (white)", has && chk.col ? 1 : 0, 1);
    if (has) mesh_built_free(&chk);
    // a red dab at the middle: radius 100, falloff 0.5 (full red to 50 cm, then fading), one frame
    static const float id[3][4] = { { 1, 0, 0, 0 }, { 0, 1, 0, 0 }, { 0, 0, 1, 0 } };
    PaintBrush b = { .radius = 100, .strength = 1, .falloff = 0.5f, .color = { 255, 0, 0, 255 }, .channels = 7, .mode = PAINT_COLOR };
    float hit[3] = { 0, 0, 0 }, t = 0;
    float ro[3] = { 3, 3, 1000 }, rd[3] = { 0, 0, -1 };
    pchk(mesh_paint_trace(id, ro, rd, &t) && fabsf(t - 1000.0f) < 0.01f, "trace onto the grid (cm)", t, 1000);
    uint32_t n = mesh_paint_dab(id, hit, &b, 1.0f / 30.0f);
    double dab_ms = mesh_paint_last_ms();
    mesh_paint_stroke_end();
    uint32_t c0 = mesh_paint_color(0, nearest(0, 0)), cfar = mesh_paint_color(0, nearest(200, 0));
    uint32_t vm = nearest(75, 0);
    const float* pm = mesh_paint_position(0, vm);
    float dm = sqrtf(pm[0] * pm[0] + pm[1] * pm[1]), wm = 1.0f - (dm - 50.0f) / 50.0f;
    uint32_t cm = mesh_paint_color(0, vm);
    double gwant = 255.0 - 255.0 * wm;
    pchk(c0 == 0xFF0000FFu, "middle: red (RGBA8)", c0 == 0xFF0000FFu, 1);
    pchk(cfar == 0xFFFFFFFFu, "2 m away: white", cfar == 0xFFFFFFFFu, 1);
    pchk(fabs((double)((cm >> 8) & 255u) - gwant) <= 1.0 && (cm & 255u) == 255u, "75 cm: green by the falloff", (double)((cm >> 8) & 255u), gwant);
    // the vertices inside the radius (the dab's count): pi r^2 / 3.16^2 ~ 3 140
    pchk(n > 2900 && n < 3300, "vertices changed by the dab", n, 3140);
    // undo: white again; redo: red again
    mesh_paint_undo();
    pchk(mesh_paint_color(0, nearest(0, 0)) == 0xFFFFFFFFu, "undo: white", mesh_paint_color(0, nearest(0, 0)) == 0xFFFFFFFFu, 1);
    mesh_paint_redo();
    pchk(mesh_paint_color(0, nearest(0, 0)) == 0xFF0000FFu, "redo: red", mesh_paint_color(0, nearest(0, 0)) == 0xFF0000FFu, 1);
    // Texture Blend: the green channel erased to 0 everywhere (the weight of a second texture), one step
    PaintBrush tb = { .radius = 50, .strength = 1, .mode = PAINT_BLEND, .blend_channel = 1, .erase = true };
    mesh_paint_fill(&tb);
    uint32_t cf = mesh_paint_color(0, nearest(300, 300));
    pchk(cf == 0xFFFF00FFu, "Texture Blend fill: G 0, the rest kept", cf == 0xFFFF00FFu, 1);
    // half strength over 3 frames: 1 - 0.5^3 of the way
    PaintBrush half = { .radius = 30, .strength = 0.5f, .falloff = 0, .mode = PAINT_BLEND, .blend_channel = 1 };
    float h2[3] = { 300, 300, 0 };
    mesh_paint_dab(id, h2, &half, 3.0f / 30.0f);
    mesh_paint_stroke_end();
    uint32_t ch = mesh_paint_color(0, nearest(300, 300));
    pchk(fabs((double)((ch >> 8) & 255u) - 255.0 * 0.875) <= 1.0, "blend dab at strength 0.5, 3 frames", (double)((ch >> 8) & 255u), 255.0 * 0.875);
    mesh_paint_undo(), mesh_paint_undo();
    pchk(mesh_paint_color(0, nearest(300, 300)) == 0xFFFFFFFFu, "two undos: the fill gone", mesh_paint_color(0, nearest(300, 300)) == 0xFFFFFFFFu, 1);
    // saved: the file's colors are the painted ones
    mesh_paint_save();
    has = rmesh_read(path, &chk, 1u << 24, 1u << 26);
    bool same = has && chk.col && chk.nv == P.sec[0].nv && !memcmp(chk.col, P.sec[0].col, 4u * chk.nv);
    pchk(same, "saved .rmesh read back: the same colors", same, 1);
    if (has) mesh_built_free(&chk);
    // the measure: a 1 m dab on 100 k vertices
    double worst = 0.0;
    for (int i = 0; i < 20; i++) {
        float hh[3] = { -300.0f + 30.0f * (float)i, 0, 0 };
        mesh_paint_dab(id, hh, &b, 1.0f / 60.0f);
        worst = fmax(worst, mesh_paint_last_ms());
    }
    mesh_paint_stroke_end();
    printf("[RealEngine] mesh_paint: measure: a dab on %u vertices %.3f ms (the first), the slowest of 20 %.3f ms (< 0.5)\n", N * N, dab_ms, worst);
    if (worst > 0.5) printf("[RealEngine] FAIL: mesh_paint: a dab took %.3f ms (0.5)\n", worst), g_pf++;
    mesh_paint_close();
    printf("[RealEngine] mesh_paint: %s (%d failures)\n", g_pf ? "FAILED" : "PASSED", g_pf);
    return g_pf == 0;
}
