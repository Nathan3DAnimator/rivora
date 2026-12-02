// (2026-11-26, lote 2) The Modeling Mode's mesh and its operations (modeling.h). CPU only, run when a button is clicked
// (never inside the frame's systems): plain malloc'd arrays, freed with the mesh.
#include "modeling.h"

#include <math.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include "mesh_build.h"
#include "platform_files.h"

#define WELD_Q 1000.0 // (positions welded on a 1e-3 cm grid)
#define CSG_EPS 1e-3f

// --- small helpers ---

static void sub3(const float a[3], const float b[3], float o[3]) { o[0] = a[0] - b[0], o[1] = a[1] - b[1], o[2] = a[2] - b[2]; }
static void cross3(const float a[3], const float b[3], float o[3]) {
    o[0] = a[1] * b[2] - a[2] * b[1], o[1] = a[2] * b[0] - a[0] * b[2], o[2] = a[0] * b[1] - a[1] * b[0];
}
static float dot3(const float a[3], const float b[3]) { return a[0] * b[0] + a[1] * b[1] + a[2] * b[2]; }
static float norm3(float v[3]) {
    float l = sqrtf(dot3(v, v));
    if (l > 1e-20f) v[0] /= l, v[1] /= l, v[2] /= l;
    return l;
}

uint32_t model_oct_encode(const float n[3]) {
    float l1 = fabsf(n[0]) + fabsf(n[1]) + fabsf(n[2]);
    if (l1 < 1e-20f) l1 = 1.0f;
    float x = n[0] / l1, y = n[1] / l1;
    if (n[2] < 0.0f) {
        float ox = (1.0f - fabsf(y)) * (x >= 0.0f ? 1.0f : -1.0f), oy = (1.0f - fabsf(x)) * (y >= 0.0f ? 1.0f : -1.0f);
        x = ox, y = oy;
    }
    int16_t sx = (int16_t)lroundf(fmaxf(-1.0f, fminf(1.0f, x)) * 32767.0f), sy = (int16_t)lroundf(fmaxf(-1.0f, fminf(1.0f, y)) * 32767.0f);
    return (uint32_t)(uint16_t)sx | ((uint32_t)(uint16_t)sy << 16);
}
void model_oct_decode(uint32_t o, float n[3]) {
    float x = (float)(int16_t)(o & 0xFFFFu) / 32767.0f, y = (float)(int16_t)(o >> 16) / 32767.0f;
    float z = 1.0f - fabsf(x) - fabsf(y);
    if (z < 0.0f) {
        float ox = (1.0f - fabsf(y)) * (x >= 0.0f ? 1.0f : -1.0f), oy = (1.0f - fabsf(x)) * (y >= 0.0f ? 1.0f : -1.0f);
        x = ox, y = oy;
    }
    n[0] = x, n[1] = y, n[2] = z;
    norm3(n);
}

// An open-addressing map of 64-bit keys (edges: two vertex indices) to a value
typedef struct EMap {
    uint64_t* k;
    uint32_t* v;
    uint32_t cap;
} EMap;
static bool em_init(EMap* e, uint32_t n) {
    e->cap = 64;
    while (e->cap < n * 2u + 16u) e->cap <<= 1;
    e->k = malloc(8u * (size_t)e->cap), e->v = malloc(4u * (size_t)e->cap);
    if (!e->k || !e->v) {
        free(e->k), free(e->v), e->k = NULL, e->v = NULL;
        return false;
    }
    memset(e->k, 0xFF, 8u * (size_t)e->cap);
    return true;
}
static void em_free(EMap* e) { free(e->k), free(e->v), e->k = NULL, e->v = NULL; }
// The value's slot for key (made, with *fresh true, when absent)
static uint32_t* em_at(EMap* e, uint64_t key, bool* fresh) {
    uint32_t i = (uint32_t)((key * 0x9E3779B97F4A7C15ull) >> 32) & (e->cap - 1u);
    while (e->k[i] != UINT64_MAX && e->k[i] != key) i = (i + 1u) & (e->cap - 1u);
    if (fresh) *fresh = e->k[i] == UINT64_MAX;
    if (e->k[i] == UINT64_MAX) e->k[i] = key, e->v[i] = 0;
    return &e->v[i];
}
static uint32_t em_get(const EMap* e, uint64_t key) {
    uint32_t i = (uint32_t)((key * 0x9E3779B97F4A7C15ull) >> 32) & (e->cap - 1u);
    while (e->k[i] != UINT64_MAX) {
        if (e->k[i] == key) return e->v[i];
        i = (i + 1u) & (e->cap - 1u);
    }
    return UINT32_MAX;
}
static uint64_t ekey(uint32_t a, uint32_t b) { return a < b ? ((uint64_t)a << 32) | b : ((uint64_t)b << 32) | a; }
static uint64_t dkey(uint32_t a, uint32_t b) { return ((uint64_t)a << 32) | b; }

static uint32_t uf_find(uint32_t* p, uint32_t x) {
    while (p[x] != x) p[x] = p[p[x]], x = p[x];
    return x;
}
static void uf_union(uint32_t* p, uint32_t a, uint32_t b) {
    a = uf_find(p, a), b = uf_find(p, b);
    if (a != b) p[a < b ? b : a] = a < b ? a : b;
}

// --- the mesh's arrays ---

void model_free(ModelMesh* m) {
    free(m->p), free(m->t), free(m->uv), free(m->g);
    memset(m, 0, sizeof *m);
}
static bool ensure_p(ModelMesh* m, uint32_t n) {
    if (n <= m->pcap) return true;
    uint32_t c = m->pcap ? m->pcap : 64;
    while (c < n) c *= 2;
    void* p = realloc(m->p, 12u * (size_t)c);
    if (!p) return false;
    m->p = p, m->pcap = c;
    return true;
}
static bool ensure_t(ModelMesh* m, uint32_t n) {
    if (n <= m->tcap) return true;
    uint32_t c = m->tcap ? m->tcap : 64;
    while (c < n) c *= 2;
    void* t = realloc(m->t, 12u * (size_t)c);
    if (t) m->t = t;
    void* uv = realloc(m->uv, 24u * (size_t)c);
    if (uv) m->uv = uv;
    void* g = realloc(m->g, 4u * (size_t)c);
    if (g) m->g = g;
    if (!t || !uv || !g) return false;
    m->tcap = c;
    return true;
}
static uint32_t add_p(ModelMesh* m, const float p[3]) {
    if (!ensure_p(m, m->np + 1u)) return UINT32_MAX;
    memcpy(m->p[m->np], p, 12);
    return m->np++;
}
static bool add_t(ModelMesh* m, uint32_t a, uint32_t b, uint32_t c, const float uv[6], uint32_t g) {
    if (!ensure_t(m, m->nt + 1u)) return false;
    m->t[m->nt][0] = a, m->t[m->nt][1] = b, m->t[m->nt][2] = c;
    if (uv) memcpy(m->uv[m->nt], uv, 24);
    else memset(m->uv[m->nt], 0, 24);
    m->g[m->nt++] = g;
    return true;
}

bool model_copy(ModelMesh* d, const ModelMesh* s) {
    memset(d, 0, sizeof *d);
    if (!ensure_p(d, s->np ? s->np : 1u) || !ensure_t(d, s->nt ? s->nt : 1u)) {
        model_free(d);
        return false;
    }
    memcpy(d->p, s->p, 12u * (size_t)s->np), memcpy(d->t, s->t, 12u * (size_t)s->nt);
    memcpy(d->uv, s->uv, 24u * (size_t)s->nt), memcpy(d->g, s->g, 4u * (size_t)s->nt);
    d->np = s->np, d->nt = s->nt, d->ngroups = s->ngroups;
    return true;
}

static void tri_normal(const ModelMesh* m, uint32_t t, float n[3]) { // (not normalized: twice the area)
    float e1[3], e2[3];
    sub3(m->p[m->t[t][1]], m->p[m->t[t][0]], e1), sub3(m->p[m->t[t][2]], m->p[m->t[t][0]], e2);
    cross3(e1, e2, n);
}

// The positions no triangle uses dropped, the groups renumbered 0..n-1 in their order
static void compact(ModelMesh* m) {
    uint32_t* map = malloc(4u * (size_t)(m->np > m->ngroups ? m->np : m->ngroups) + 4u);
    if (!map) return;
    memset(map, 0xFF, 4u * (size_t)m->np);
    uint32_t n = 0;
    for (uint32_t t = 0; t < m->nt; t++)
        for (int k = 0; k < 3; k++) {
            uint32_t v = m->t[t][k];
            if (map[v] == UINT32_MAX) map[v] = 0;
        }
    for (uint32_t v = 0; v < m->np; v++)
        if (map[v] != UINT32_MAX) memmove(m->p[n], m->p[v], 12), map[v] = n++;
    for (uint32_t t = 0; t < m->nt; t++)
        for (int k = 0; k < 3; k++) m->t[t][k] = map[m->t[t][k]];
    m->np = n;
    uint32_t ng = m->ngroups;
    for (uint32_t t = 0; t < m->nt; t++)
        if (m->g[t] >= ng) ng = m->g[t] + 1u;
    uint32_t* gm = malloc(4u * (size_t)ng + 4u);
    if (gm) {
        memset(gm, 0, 4u * (size_t)ng);
        for (uint32_t t = 0; t < m->nt; t++) gm[m->g[t]] = 1;
        uint32_t c = 0;
        for (uint32_t g = 0; g < ng; g++) gm[g] = gm[g] ? c++ : UINT32_MAX;
        for (uint32_t t = 0; t < m->nt; t++) m->g[t] = gm[m->g[t]];
        m->ngroups = c;
        free(gm);
    }
    free(map);
}

// --- from triangles ---

static const float (*g_sort_p)[3];
static int cmp_q(const void* a, const void* b) {
    const float* x = g_sort_p[*(const uint32_t*)a];
    const float* y = g_sort_p[*(const uint32_t*)b];
    for (int k = 0; k < 3; k++) {
        long long qx = llround(x[k] * WELD_Q), qy = llround(y[k] * WELD_Q);
        if (qx != qy) return qx < qy ? -1 : 1;
    }
    return 0;
}
static bool same_q(const float x[3], const float y[3]) {
    for (int k = 0; k < 3; k++)
        if (llround(x[k] * WELD_Q) != llround(y[k] * WELD_Q)) return false;
    return true;
}

// A triangle soup (3 corners each: position, UV; a group per triangle or NULL) welded into m
static bool from_soup(ModelMesh* m, const float (*cp)[3], const float (*cuv)[2], const uint32_t* tg, uint32_t ntri, bool regroup) {
    memset(m, 0, sizeof *m);
    uint32_t n = ntri * 3u;
    uint32_t* ord = malloc(4u * (size_t)n + 4u), *rep = malloc(4u * (size_t)n + 4u);
    if (!ord || !rep || !ensure_p(m, n + 1u) || !ensure_t(m, ntri + 1u)) {
        free(ord), free(rep), model_free(m);
        return false;
    }
    for (uint32_t i = 0; i < n; i++) ord[i] = i;
    g_sort_p = cp;
    qsort(ord, n, 4, cmp_q);
    for (uint32_t i = 0; i < n; i++) {
        if (!i || !same_q(cp[ord[i]], cp[ord[i - 1]])) add_p(m, cp[ord[i]]);
        rep[ord[i]] = m->np - 1u;
    }
    uint32_t ng = 0;
    for (uint32_t t = 0; t < ntri; t++) {
        uint32_t a = rep[t * 3], b = rep[t * 3 + 1], c = rep[t * 3 + 2];
        if (a == b || b == c || a == c) continue; // (degenerate once welded)
        float uv[6] = { 0 };
        if (cuv)
            for (int k = 0; k < 3; k++) uv[k * 2] = cuv[t * 3 + k][0], uv[k * 2 + 1] = cuv[t * 3 + k][1];
        uint32_t g = tg ? tg[t] : 0u;
        add_t(m, a, b, c, uv, g);
        if (g + 1u > ng) ng = g + 1u;
    }
    m->ngroups = ng;
    free(ord), free(rep);
    if (regroup) model_regroup(m, 1.0f);
    else compact(m);
    return m->nt > 0;
}

bool model_from_vertices(ModelMesh* m, const GpuVertex* v, uint32_t nv, const uint32_t* idx, uint32_t ni) {
    uint32_t ntri = ni / 3u;
    float(*cp)[3] = malloc(12u * (size_t)ntri * 3u + 12u), (*cuv)[2] = malloc(8u * (size_t)ntri * 3u + 8u);
    bool ok = cp && cuv && ntri;
    for (uint32_t i = 0; ok && i < ntri * 3u; i++) {
        uint32_t k = idx[i] < nv ? idx[i] : 0u;
        memcpy(cp[i], v[k].pos, 12), memcpy(cuv[i], v[k].uv, 8);
    }
    ok = ok && from_soup(m, (const float(*)[3])cp, (const float(*)[2])cuv, NULL, ntri, true);
    free(cp), free(cuv);
    return ok;
}

bool model_from_file(ModelMesh* m, const char* path) {
    MeshBuilt mb;
    memset(m, 0, sizeof *m);
    if (!rmesh_read(path, &mb, 1u << 24, 1u << 26)) return false;
    uint32_t f = mb.lods.first_index[0], c = mb.lods.index_count[0];
    bool ok = f + c <= mb.ni && model_from_vertices(m, mb.v, mb.nv, mb.idx + f, c);
    mesh_built_free(&mb);
    return ok;
}

void model_regroup(ModelMesh* m, float angle_deg) {
    uint32_t* par = malloc(4u * (size_t)m->nt + 4u);
    float(*fn)[3] = malloc(12u * (size_t)m->nt + 12u);
    EMap em;
    if (!par || !fn || !em_init(&em, m->nt * 3u)) {
        free(par), free(fn);
        return;
    }
    float c = cosf(angle_deg * 0.017453292f);
    for (uint32_t t = 0; t < m->nt; t++) par[t] = t, tri_normal(m, t, fn[t]), norm3(fn[t]);
    for (uint32_t t = 0; t < m->nt; t++)
        for (int k = 0; k < 3; k++) {
            bool fresh;
            uint32_t* s = em_at(&em, ekey(m->t[t][k], m->t[t][(k + 1) % 3]), &fresh);
            if (fresh) *s = t;
            else if (dot3(fn[*s], fn[t]) >= c) uf_union(par, *s, t);
        }
    for (uint32_t t = 0; t < m->nt; t++) m->g[t] = uf_find(par, t);
    m->ngroups = m->nt;
    em_free(&em), free(par), free(fn);
    compact(m);
}

// --- PolyEdit: the selected region's faces offset (extrude), shrunk (inset) or chamfered (bevel) ---

static bool region_offset(ModelMesh* m, const uint8_t* sel, float width, float height, bool bevel) {
    uint32_t nt0 = m->nt, np0 = m->np, nr = 0;
    for (uint32_t t = 0; t < nt0; t++) nr += m->g[t] < m->ngroups && sel[m->g[t]];
    if (!nr || (width == 0.0f && height == 0.0f)) return false;
    EMap cnt;
    if (!em_init(&cnt, nr * 3u)) return false;
    for (uint32_t t = 0; t < nt0; t++)
        if (sel[m->g[t]])
            for (int k = 0; k < 3; k++) (*em_at(&cnt, ekey(m->t[t][k], m->t[t][(k + 1) % 3]), NULL))++;
    // the boundary: the region's directed edges used once; each vertex's normal (area weighted) and inward perpendiculars
    uint32_t nb = 0, bcap = 64;
    uint32_t(*be)[3] = malloc(12u * bcap); // (a, b, the triangle)
    float(*vn)[3] = calloc(np0 + 1u, 12), (*pin)[3] = calloc(np0 + 1u, 12), (*pout)[3] = calloc(np0 + 1u, 12);
    uint32_t* vmap = malloc(4u * (size_t)np0 + 4u);
    bool ok = be && vn && pin && pout && vmap;
    for (uint32_t t = 0; ok && t < nt0; t++) {
        if (!sel[m->g[t]]) continue;
        float n[3];
        tri_normal(m, t, n);
        for (int k = 0; k < 3; k++) {
            uint32_t a = m->t[t][k], b = m->t[t][(k + 1) % 3];
            for (int q = 0; q < 3; q++) vn[a][q] += n[q];
            if (em_get(&cnt, ekey(a, b)) != 1u) continue;
            if (nb == bcap) {
                void* r = realloc(be, 12u * (bcap *= 2u));
                if (!r) { ok = false; break; }
                be = r;
            }
            be[nb][0] = a, be[nb][1] = b, be[nb][2] = t, nb++;
        }
    }
    for (uint32_t i = 0; ok && i < nb; i++) {
        float d[3], n[3], in[3];
        sub3(m->p[be[i][1]], m->p[be[i][0]], d), norm3(d);
        tri_normal(m, be[i][2], n), norm3(n);
        cross3(n, d, in), norm3(in); // (the region is on the left of its edges, seen from outside)
        memcpy(pout[be[i][0]], in, 12), memcpy(pin[be[i][1]], in, 12);
    }
    if (ok) memset(vmap, 0xFF, 4u * (size_t)np0);
    // the cap's vertices: a copy of each region vertex, moved
    for (uint32_t t = 0; ok && t < nt0; t++) {
        if (!sel[m->g[t]]) continue;
        for (int k = 0; k < 3; k++) {
            uint32_t v = m->t[t][k];
            if (vmap[v] != UINT32_MAX) continue;
            float n[3] = { vn[v][0], vn[v][1], vn[v][2] }, p[3];
            norm3(n);
            memcpy(p, m->p[v], 12);
            for (int q = 0; q < 3; q++) p[q] += n[q] * height;
            float* a = pin[v], *b = pout[v];
            bool ha = dot3(a, a) > 0.5f, hb = dot3(b, b) > 0.5f;
            if (width != 0.0f && (ha || hb)) {
                float s[3];
                if (ha && hb) {
                    float den = fmaxf(1.0f + dot3(a, b), 0.15f);
                    for (int q = 0; q < 3; q++) s[q] = (a[q] + b[q]) / den;
                } else
                    memcpy(s, ha ? a : b, 12);
                for (int q = 0; q < 3; q++) p[q] += s[q] * width;
            }
            vmap[v] = add_p(m, p);
            if (vmap[v] == UINT32_MAX) ok = false;
        }
    }
    // the sides (a quad per boundary edge), grouped where consecutive edges run straight on
    uint32_t* par = ok ? malloc(4u * (size_t)nb + 4u) : NULL;
    EMap start;
    bool st = ok && par && em_init(&start, nb + 1u);
    ok = st;
    for (uint32_t i = 0; ok && i < nb; i++) par[i] = i, *em_at(&start, dkey(be[i][0], 0), NULL) = i;
    for (uint32_t i = 0; ok && i < nb; i++) {
        uint32_t j = em_get(&start, dkey(be[i][1], 0));
        if (j == UINT32_MAX) continue;
        float di[3], dj[3];
        sub3(m->p[be[i][1]], m->p[be[i][0]], di), sub3(m->p[be[j][1]], m->p[be[j][0]], dj), norm3(di), norm3(dj);
        if (dot3(di, dj) > 0.9999f) uf_union(par, i, j);
    }
    for (uint32_t t = 0; ok && t < nt0; t++)
        if (sel[m->g[t]])
            for (int k = 0; k < 3; k++) m->t[t][k] = vmap[m->t[t][k]];
    uint32_t g0 = m->ngroups;
    for (uint32_t i = 0; ok && i < nb; i++) {
        uint32_t a = be[i][0], b = be[i][1], a2 = vmap[a], b2 = vmap[b];
        float d[3], h[3];
        sub3(m->p[b], m->p[a], d), sub3(m->p[a2], m->p[a], h);
        float L = sqrtf(dot3(d, d)) / 100.0f, H = sqrtf(dot3(h, h)) / 100.0f; // (1 UV a meter)
        float uv1[6] = { 0, 0, L, 0, L, H }, uv2[6] = { 0, 0, L, H, 0, H };
        uint32_t g = g0 + uf_find(par, i);
        ok = add_t(m, a, b, b2, uv1, g) && add_t(m, a, b2, a2, uv2, g);
    }
    if (ok) m->ngroups = g0 + nb;
    if (ok && bevel) // the chamfer: the region's outline sinks by the width, its neighbors' faces shortened
        for (uint32_t i = 0; i < nb; i++) {
            uint32_t a = be[i][0];
            if (vmap[a] == UINT32_MAX || pout[a][0] == 1e30f) continue;
            float n[3] = { vn[a][0], vn[a][1], vn[a][2] };
            norm3(n);
            for (int q = 0; q < 3; q++) m->p[a][q] -= n[q] * width;
            pout[a][0] = 1e30f; // (moved once)
        }
    if (st) em_free(&start);
    em_free(&cnt);
    free(be), free(vn), free(pin), free(pout), free(vmap), free(par);
    if (ok) compact(m);
    return ok;
}

bool model_extrude(ModelMesh* m, const uint8_t* sel, float d) { return region_offset(m, sel, 0.0f, d, false); }
bool model_inset(ModelMesh* m, const uint8_t* sel, float w, float h) { return region_offset(m, sel, w, h, false); }
bool model_bevel(ModelMesh* m, const uint8_t* sel, float w) { return w > 0.0f && region_offset(m, sel, w, 0.0f, true); }

bool model_delete_faces(ModelMesh* m, const uint8_t* sel) {
    uint32_t n = 0;
    for (uint32_t t = 0; t < m->nt; t++) {
        if (sel[m->g[t]]) continue;
        if (n != t) memcpy(m->t[n], m->t[t], 12), memcpy(m->uv[n], m->uv[t], 24), m->g[n] = m->g[t];
        n++;
    }
    if (n == m->nt) return false;
    m->nt = n;
    compact(m);
    return true;
}

bool model_merge_faces(ModelMesh* m, const uint8_t* sel) {
    uint32_t to = UINT32_MAX, c = 0;
    for (uint32_t g = 0; g < m->ngroups; g++)
        if (sel[g]) c++, to = to == UINT32_MAX ? g : to;
    if (c < 2) return false;
    for (uint32_t t = 0; t < m->nt; t++)
        if (sel[m->g[t]]) m->g[t] = to;
    compact(m);
    return true;
}

// --- the plane cut (an edge loop) ---

static float plane_d(const ModelMesh* m, uint32_t v, int axis, float at) {
    float d = m->p[v][axis] - at;
    return fabsf(d) < 1e-4f ? 0.0f : d;
}

bool model_loop_cut(ModelMesh* m, int axis, float at) {
    if (axis < 0 || axis > 2) return false;
    EMap em;
    if (!em_init(&em, m->nt * 2u)) return false;
    uint32_t nt0 = m->nt, cut = 0;
    bool ok = true;
    for (uint32_t t = 0; ok && t < nt0; t++) {
        uint32_t c[3];
        float d[3], uv[3][2];
        bool pos = false, neg = false;
        for (int k = 0; k < 3; k++) {
            c[k] = m->t[t][k], d[k] = plane_d(m, c[k], axis, at);
            uv[k][0] = m->uv[t][k * 2], uv[k][1] = m->uv[t][k * 2 + 1];
            pos |= d[k] > 0.0f, neg |= d[k] < 0.0f;
        }
        if (!pos || !neg) continue;
        cut++;
        // the point where the plane crosses edge (i, j): shared with the triangle on its other side
        uint32_t x[3] = { UINT32_MAX, UINT32_MAX, UINT32_MAX };
        float xuv[3][2];
        for (int k = 0; k < 3 && ok; k++) {
            int j = (k + 1) % 3;
            if (!((d[k] > 0.0f && d[j] < 0.0f) || (d[k] < 0.0f && d[j] > 0.0f))) continue;
            float s = d[k] / (d[k] - d[j]);
            xuv[k][0] = uv[k][0] + (uv[j][0] - uv[k][0]) * s, xuv[k][1] = uv[k][1] + (uv[j][1] - uv[k][1]) * s;
            bool fresh;
            uint32_t* slot = em_at(&em, ekey(c[k], c[j]), &fresh);
            if (fresh) {
                float p[3];
                for (int q = 0; q < 3; q++) p[q] = m->p[c[k]][q] + (m->p[c[j]][q] - m->p[c[k]][q]) * s;
                p[axis] = at;
                *slot = add_p(m, p);
                if (*slot == UINT32_MAX) ok = false;
            }
            x[k] = *slot;
        }
        if (!ok) break;
        uint32_t g = m->g[t];
        int z = -1;
        for (int k = 0; k < 3; k++)
            if (d[k] == 0.0f) z = k;
        float tuv[6];
#define TUV(a, b, cc) (tuv[0] = (a)[0], tuv[1] = (a)[1], tuv[2] = (b)[0], tuv[3] = (b)[1], tuv[4] = (cc)[0], tuv[5] = (cc)[1], tuv)
        if (z >= 0) { // a corner on the plane: two triangles, cut through the opposite edge
            int k1 = (z + 1) % 3, k2 = (z + 2) % 3;
            uint32_t X = x[k1];
            m->t[t][0] = c[z], m->t[t][1] = c[k1], m->t[t][2] = X;
            memcpy(m->uv[t], TUV(uv[z], uv[k1], xuv[k1]), 24);
            ok = add_t(m, c[z], X, c[k2], TUV(uv[z], xuv[k1], uv[k2]), g);
        } else { // one corner alone on its side: it, then the quad of the other two
            int a = 0;
            for (int k = 0; k < 3; k++)
                if ((d[k] > 0.0f) != (d[(k + 1) % 3] > 0.0f) && (d[k] > 0.0f) != (d[(k + 2) % 3] > 0.0f)) a = k;
            int b = (a + 1) % 3, cc = (a + 2) % 3;
            uint32_t X = x[a], Y = x[cc]; // (on edges a-b and c-a)
            m->t[t][0] = c[a], m->t[t][1] = X, m->t[t][2] = Y;
            memcpy(m->uv[t], TUV(uv[a], xuv[a], xuv[cc]), 24);
            ok = add_t(m, X, c[b], c[cc], TUV(xuv[a], uv[b], uv[cc]), g) && add_t(m, X, c[cc], Y, TUV(xuv[a], uv[cc], xuv[cc]), g);
        }
#undef TUV
    }
    em_free(&em);
    return ok && cut > 0;
}

// --- mirror ---

bool model_mirror(ModelMesh* m, int axis) {
    if (axis < 0 || axis > 2 || !m->nt) return false;
    uint32_t np0 = m->np, nt0 = m->nt, g0 = m->ngroups;
    uint32_t* mir = malloc(4u * (size_t)np0 + 4u);
    uint8_t* drop = calloc(nt0 * 2u + 1u, 1);
    bool ok = mir && drop;
    for (uint32_t v = 0; ok && v < np0; v++) {
        if (fabsf(m->p[v][axis]) < 1e-3f) {
            m->p[v][axis] = 0.0f, mir[v] = v;
            continue;
        }
        float p[3];
        memcpy(p, m->p[v], 12);
        p[axis] = -p[axis];
        mir[v] = add_p(m, p);
        ok = mir[v] != UINT32_MAX;
    }
    for (uint32_t t = 0; ok && t < nt0; t++) {
        uint32_t a = m->t[t][0], b = m->t[t][1], c = m->t[t][2];
        if (mir[a] == a && mir[b] == b && mir[c] == c) { // (a face on the plane: inside once joined)
            drop[t] = 1;
            continue;
        }
        float uv[6] = { m->uv[t][0], m->uv[t][1], m->uv[t][4], m->uv[t][5], m->uv[t][2], m->uv[t][3] };
        ok = add_t(m, mir[a], mir[c], mir[b], uv, m->g[t] + g0);
    }
    if (ok) {
        uint32_t n = 0;
        for (uint32_t t = 0; t < m->nt; t++) {
            if (t < nt0 && drop[t]) continue;
            if (n != t) memcpy(m->t[n], m->t[t], 12), memcpy(m->uv[n], m->uv[t], 24), m->g[n] = m->g[t];
            n++;
        }
        m->nt = n, m->ngroups = g0 * 2u;
        compact(m);
    }
    free(mir), free(drop);
    return ok;
}

// --- booleans: BSP trees of convex polygons (the classic CSG by clipping one solid's tree against the other's) ---

typedef struct CV { float p[3], uv[2]; } CV;
typedef struct CPoly { float n[3], w; uint32_t g, first, count; } CPoly;
typedef struct IList { uint32_t* a; uint32_t n, cap; } IList;
typedef struct CNode { float n[3], w; int has, front, back; IList polys; } CNode;
typedef struct Csg {
    CV* v;
    uint32_t nv, vcap;
    CPoly* poly;
    uint32_t np, pcap;
    CNode* node;
    uint32_t nn, ncap;
    bool fail;
    CV tmp[3][1024]; // (a polygon's vertices while it splits)
} Csg;

static void il_push(Csg* C, IList* l, uint32_t x) {
    if (l->n == l->cap) {
        uint32_t c = l->cap ? l->cap * 2u : 16u;
        void* r = realloc(l->a, 4u * (size_t)c);
        if (!r) { C->fail = true; return; }
        l->a = r, l->cap = c;
    }
    l->a[l->n++] = x;
}
static void il_free(IList* l) { free(l->a), memset(l, 0, sizeof *l); }

static uint32_t poly_new(Csg* C, const CV* v, uint32_t n, const float pn[3], float pw, uint32_t g) {
    if (C->nv + n > C->vcap) {
        uint32_t c = C->vcap ? C->vcap : 1024;
        while (c < C->nv + n) c *= 2;
        void* r = realloc(C->v, sizeof(CV) * (size_t)c);
        if (!r) { C->fail = true; return 0; }
        C->v = r, C->vcap = c;
    }
    if (C->np == C->pcap) {
        uint32_t c = C->pcap ? C->pcap * 2u : 512u;
        void* r = realloc(C->poly, sizeof(CPoly) * (size_t)c);
        if (!r) { C->fail = true; return 0; }
        C->poly = r, C->pcap = c;
    }
    CPoly* p = &C->poly[C->np];
    memcpy(p->n, pn, 12), p->w = pw, p->g = g, p->first = C->nv, p->count = n;
    memcpy(C->v + C->nv, v, sizeof(CV) * n);
    C->nv += n;
    return C->np++;
}
static int node_new(Csg* C) {
    if (C->nn == C->ncap) {
        uint32_t c = C->ncap ? C->ncap * 2u : 256u;
        void* r = realloc(C->node, sizeof(CNode) * (size_t)c);
        if (!r) { C->fail = true; return -1; }
        C->node = r, C->ncap = c;
    }
    memset(&C->node[C->nn], 0, sizeof(CNode));
    C->node[C->nn].front = C->node[C->nn].back = -1;
    return (int)C->nn++;
}

enum { CO = 0, FR = 1, BK = 2, SP = 3 };
// Polygon pi split by the plane (n, w) into the lists (coplanar ones by their facing)
static void split(Csg* C, uint32_t pi, const float n[3], float w, IList* cf, IList* cb, IList* f, IList* b) {
    CPoly P = C->poly[pi];
    if (P.count > 1000u) { C->fail = true; return; }
    CV* src = C->tmp[0];
    memcpy(src, C->v + P.first, sizeof(CV) * P.count);
    int types[1024], pt = 0;
    for (uint32_t i = 0; i < P.count; i++) {
        float t = dot3(n, src[i].p) - w;
        types[i] = t < -CSG_EPS ? BK : t > CSG_EPS ? FR : CO;
        pt |= types[i];
    }
    if (pt == CO) { il_push(C, dot3(n, P.n) > 0.0f ? cf : cb, pi); return; }
    if (pt == FR) { il_push(C, f, pi); return; }
    if (pt == BK) { il_push(C, b, pi); return; }
    CV* fv = C->tmp[1], *bv = C->tmp[2];
    uint32_t nf = 0, nbk = 0;
    for (uint32_t i = 0; i < P.count; i++) {
        uint32_t j = (i + 1u) % P.count;
        int ti = types[i], tj = types[j];
        if (ti != BK) fv[nf++] = src[i];
        if (ti != FR) bv[nbk++] = src[i];
        if ((ti | tj) == SP) {
            float d[3];
            sub3(src[j].p, src[i].p, d);
            float t = (w - dot3(n, src[i].p)) / dot3(n, d);
            CV x;
            for (int q = 0; q < 3; q++) x.p[q] = src[i].p[q] + d[q] * t;
            for (int q = 0; q < 2; q++) x.uv[q] = src[i].uv[q] + (src[j].uv[q] - src[i].uv[q]) * t;
            fv[nf++] = x, bv[nbk++] = x;
        }
        if (nf > 1020u || nbk > 1020u) { C->fail = true; return; }
    }
    if (nf >= 3) il_push(C, f, poly_new(C, fv, nf, P.n, P.w, P.g));
    if (nbk >= 3) il_push(C, b, poly_new(C, bv, nbk, P.n, P.w, P.g));
}

static void csg_build(Csg* C, int ni, const IList* in) {
    if (!in->n || C->fail) return;
    if (!C->node[ni].has) {
        const CPoly* p = &C->poly[in->a[0]];
        memcpy(C->node[ni].n, p->n, 12), C->node[ni].w = p->w, C->node[ni].has = 1;
    }
    IList f = { 0 }, b = { 0 };
    float n[3], w = C->node[ni].w;
    memcpy(n, C->node[ni].n, 12);
    for (uint32_t i = 0; i < in->n; i++) split(C, in->a[i], n, w, &C->node[ni].polys, &C->node[ni].polys, &f, &b);
    if (f.n) {
        if (C->node[ni].front < 0) { int k = node_new(C); if (k < 0) goto done; C->node[ni].front = k; }
        csg_build(C, C->node[ni].front, &f);
    }
    if (b.n) {
        if (C->node[ni].back < 0) { int k = node_new(C); if (k < 0) goto done; C->node[ni].back = k; }
        csg_build(C, C->node[ni].back, &b);
    }
done:
    il_free(&f), il_free(&b);
}

static IList clip_polys(Csg* C, int ni, const IList* in) {
    IList out = { 0 };
    if (!C->node[ni].has) {
        for (uint32_t i = 0; i < in->n; i++) il_push(C, &out, in->a[i]);
        return out;
    }
    IList f = { 0 }, b = { 0 };
    float n[3], w = C->node[ni].w;
    memcpy(n, C->node[ni].n, 12);
    for (uint32_t i = 0; i < in->n; i++) split(C, in->a[i], n, w, &f, &b, &f, &b);
    if (C->node[ni].front >= 0) {
        IList r = clip_polys(C, C->node[ni].front, &f);
        il_free(&f), f = r;
    }
    if (C->node[ni].back >= 0) {
        IList r = clip_polys(C, C->node[ni].back, &b);
        il_free(&b), b = r;
    } else
        b.n = 0;
    for (uint32_t i = 0; i < f.n; i++) il_push(C, &out, f.a[i]);
    for (uint32_t i = 0; i < b.n; i++) il_push(C, &out, b.a[i]);
    il_free(&f), il_free(&b);
    return out;
}
static void clip_to(Csg* C, int ni, int bsp) {
    IList r = clip_polys(C, bsp, &C->node[ni].polys);
    il_free(&C->node[ni].polys);
    C->node[ni].polys = r;
    if (C->node[ni].front >= 0) clip_to(C, C->node[ni].front, bsp);
    if (C->node[ni].back >= 0) clip_to(C, C->node[ni].back, bsp);
}
static void invert(Csg* C, int ni) {
    CNode* nd = &C->node[ni];
    for (uint32_t i = 0; i < nd->polys.n; i++) {
        CPoly* p = &C->poly[nd->polys.a[i]];
        for (int q = 0; q < 3; q++) p->n[q] = -p->n[q];
        p->w = -p->w;
        CV* v = C->v + p->first;
        for (uint32_t a = 0, b = p->count - 1u; a < b; a++, b--) {
            CV t = v[a];
            v[a] = v[b], v[b] = t;
        }
    }
    for (int q = 0; q < 3; q++) nd->n[q] = -nd->n[q];
    nd->w = -nd->w;
    int f = nd->front, b = nd->back;
    if (f >= 0) invert(C, f);
    if (b >= 0) invert(C, b);
    C->node[ni].front = b, C->node[ni].back = f;
}
static void all_polys(Csg* C, int ni, IList* out) {
    for (uint32_t i = 0; i < C->node[ni].polys.n; i++) il_push(C, out, C->node[ni].polys.a[i]);
    if (C->node[ni].front >= 0) all_polys(C, C->node[ni].front, out);
    if (C->node[ni].back >= 0) all_polys(C, C->node[ni].back, out);
}

static void rows_apply(const float r[3][4], const float p[3], float o[3]) {
    for (int k = 0; k < 3; k++) o[k] = r[k][0] * p[0] + r[k][1] * p[1] + r[k][2] * p[2] + r[k][3];
}
static bool rows_inverse(const float r[3][4], float o[3][4]) {
    float a = r[0][0], b = r[0][1], c = r[0][2], d = r[1][0], e = r[1][1], f = r[1][2], g = r[2][0], h = r[2][1], i = r[2][2];
    float A = e * i - f * h, B = -(d * i - f * g), Cc = d * h - e * g, det = a * A + b * B + c * Cc;
    if (fabsf(det) < 1e-20f) return false;
    float id = 1.0f / det;
    float m[3][3] = { { A * id, -(b * i - c * h) * id, (b * f - c * e) * id },
                      { B * id, (a * i - c * g) * id, -(a * f - c * d) * id },
                      { Cc * id, -(a * h - b * g) * id, (a * e - b * d) * id } };
    for (int k = 0; k < 3; k++) {
        o[k][0] = m[k][0], o[k][1] = m[k][1], o[k][2] = m[k][2];
        o[k][3] = -(m[k][0] * r[0][3] + m[k][1] * r[1][3] + m[k][2] * r[2][3]);
    }
    return true;
}

// A mesh's triangles as polygons in the list (positions through rows, groups + g_add); its tree's root
static int csg_load(Csg* C, const ModelMesh* m, const float rows[3][4], uint32_t g_add, IList* polys) {
    float det = rows[0][0] * (rows[1][1] * rows[2][2] - rows[1][2] * rows[2][1]) - rows[0][1] * (rows[1][0] * rows[2][2] - rows[1][2] * rows[2][0]) +
                rows[0][2] * (rows[1][0] * rows[2][1] - rows[1][1] * rows[2][0]);
    for (uint32_t t = 0; t < m->nt && !C->fail; t++) {
        CV v[3];
        for (int k = 0; k < 3; k++) {
            int kk = det < 0.0f ? 2 - k : k; // (a mirroring transform: the winding kept outward)
            rows_apply(rows, m->p[m->t[t][kk]], v[k].p);
            v[k].uv[0] = m->uv[t][kk * 2], v[k].uv[1] = m->uv[t][kk * 2 + 1];
        }
        float e1[3], e2[3], n[3];
        sub3(v[1].p, v[0].p, e1), sub3(v[2].p, v[0].p, e2), cross3(e1, e2, n);
        if (norm3(n) < 1e-8f) continue;
        il_push(C, polys, poly_new(C, v, 3, n, dot3(n, v[0].p), m->g[t] + g_add));
    }
    int root = node_new(C);
    if (root >= 0) csg_build(C, root, polys);
    return root;
}

void model_bool_roles(const uint32_t* picked, uint32_t n, uint32_t* a, uint32_t* b) {
    *a = n ? picked[0] : 0u, *b = 0u; // (the first picked, not the primary: Shift+click adds the cutter as the last)
    for (uint32_t i = 0; i < n && !*b; i++)
        if (picked[i] != *a) *b = picked[i];
}

bool model_boolean(ModelMesh* out, const ModelMesh* a, const float ra[3][4], const ModelMesh* b, const float rb[3][4], int op) {
    memset(out, 0, sizeof *out);
    float ia[3][4], rel[3][4]; // (B into A's space: A's inverse times B's rows)
    if (!rows_inverse(ra, ia) || op < 0 || op >= MODEL_BOOL_COUNT) return false;
    for (int k = 0; k < 3; k++)
        for (int c = 0; c < 4; c++)
            rel[k][c] = ia[k][0] * rb[0][c] + ia[k][1] * rb[1][c] + ia[k][2] * rb[2][c] + (c == 3 ? ia[k][3] : 0.0f);
    static const float id[3][4] = { { 1, 0, 0, 0 }, { 0, 1, 0, 0 }, { 0, 0, 1, 0 } };
    Csg* C = calloc(1, sizeof *C);
    if (!C) return false;
    IList pa = { 0 }, pb = { 0 }, all = { 0 };
    int A = csg_load(C, a, id, 0, &pa), B = csg_load(C, b, rel, a->ngroups, &pb);
    bool ok = A >= 0 && B >= 0 && !C->fail;
    if (ok) {
        if (op == MODEL_BOOL_UNION) {
            clip_to(C, A, B), clip_to(C, B, A), invert(C, B), clip_to(C, B, A), invert(C, B);
            all_polys(C, B, &all), csg_build(C, A, &all);
        } else if (op == MODEL_BOOL_SUBTRACT) {
            invert(C, A), clip_to(C, A, B), clip_to(C, B, A), invert(C, B), clip_to(C, B, A), invert(C, B);
            all_polys(C, B, &all), csg_build(C, A, &all), invert(C, A);
        } else {
            invert(C, A), clip_to(C, B, A), invert(C, B), clip_to(C, A, B), clip_to(C, B, A);
            all_polys(C, B, &all), csg_build(C, A, &all), invert(C, A);
        }
        il_free(&all);
        all_polys(C, A, &all);
        ok = !C->fail;
    }
    // the polygons as fans of triangles, welded
    uint32_t ntri = 0;
    for (uint32_t i = 0; ok && i < all.n; i++) ntri += C->poly[all.a[i]].count - 2u;
    float(*cp)[3] = ok ? malloc(36u * (size_t)ntri + 36u) : NULL, (*cuv)[2] = ok ? malloc(24u * (size_t)ntri + 24u) : NULL;
    uint32_t* tg = ok ? malloc(4u * (size_t)ntri + 4u) : NULL;
    ok = ok && cp && cuv && tg && ntri;
    uint32_t k = 0;
    for (uint32_t i = 0; ok && i < all.n; i++) {
        const CPoly* p = &C->poly[all.a[i]];
        const CV* v = C->v + p->first;
        for (uint32_t j = 1; j + 1u < p->count; j++, k++) {
            const CV* c3[3] = { &v[0], &v[j], &v[j + 1] };
            for (int q = 0; q < 3; q++) memcpy(cp[k * 3 + q], c3[q]->p, 12), memcpy(cuv[k * 3 + q], c3[q]->uv, 8);
            tg[k] = p->g;
        }
    }
    ok = ok && from_soup(out, (const float(*)[3])cp, (const float(*)[2])cuv, tg, ntri, false);
    free(cp), free(cuv), free(tg);
    il_free(&pa), il_free(&pb), il_free(&all);
    for (uint32_t i = 0; i < C->nn; i++) il_free(&C->node[i].polys);
    free(C->v), free(C->poly), free(C->node), free(C);
    return ok;
}

// --- measures ---

double model_volume(const ModelMesh* m) {
    double v = 0.0;
    for (uint32_t t = 0; t < m->nt; t++) {
        const float* a = m->p[m->t[t][0]], *b = m->p[m->t[t][1]], *c = m->p[m->t[t][2]];
        v += (double)a[0] * ((double)b[1] * c[2] - (double)b[2] * c[1]) - (double)a[1] * ((double)b[0] * c[2] - (double)b[2] * c[0]) +
             (double)a[2] * ((double)b[0] * c[1] - (double)b[1] * c[0]);
    }
    return v / 6.0;
}
double model_area(const ModelMesh* m) {
    double s = 0.0;
    for (uint32_t t = 0; t < m->nt; t++) {
        float n[3];
        tri_normal(m, t, n);
        s += 0.5 * sqrt((double)dot3(n, n));
    }
    return s;
}
uint32_t model_open_edges(const ModelMesh* m) {
    EMap em;
    if (!em_init(&em, m->nt * 3u)) return UINT32_MAX;
    for (uint32_t t = 0; t < m->nt; t++)
        for (int k = 0; k < 3; k++) (*em_at(&em, ekey(m->t[t][k], m->t[t][(k + 1) % 3]), NULL))++;
    uint32_t open = 0;
    for (uint32_t i = 0; i < em.cap; i++) open += em.k[i] != UINT64_MAX && em.v[i] == 1u;
    em_free(&em);
    return open;
}
void model_bounds(const ModelMesh* m, float mn[3], float mx[3]) {
    for (int k = 0; k < 3; k++) mn[k] = 1e30f, mx[k] = -1e30f;
    for (uint32_t t = 0; t < m->nt; t++)
        for (int c = 0; c < 3; c++)
            for (int k = 0; k < 3; k++) mn[k] = fminf(mn[k], m->p[m->t[t][c]][k]), mx[k] = fmaxf(mx[k], m->p[m->t[t][c]][k]);
}
uint32_t model_group_tris(const ModelMesh* m, uint32_t g) {
    uint32_t n = 0;
    for (uint32_t t = 0; t < m->nt; t++) n += m->g[t] == g;
    return n;
}
int model_pick(const ModelMesh* m, const float ro[3], const float rd[3], float* tout) {
    int best = -1;
    float bt = 1e30f;
    for (uint32_t t = 0; t < m->nt; t++) { // (Moller-Trumbore, both sides)
        const float* p0 = m->p[m->t[t][0]];
        float e1[3], e2[3], pv[3], tv[3], qv[3];
        sub3(m->p[m->t[t][1]], p0, e1), sub3(m->p[m->t[t][2]], p0, e2), cross3(rd, e2, pv);
        float det = dot3(e1, pv);
        if (fabsf(det) < 1e-12f) continue;
        float inv = 1.0f / det;
        sub3(ro, p0, tv);
        float u = dot3(tv, pv) * inv;
        if (u < 0.0f || u > 1.0f) continue;
        cross3(tv, e1, qv);
        float v = dot3(rd, qv) * inv;
        if (v < 0.0f || u + v > 1.0f) continue;
        float tt = dot3(e2, qv) * inv;
        if (tt > 0.0f && tt < bt) bt = tt, best = (int)m->g[t];
    }
    if (tout) *tout = bt;
    return best;
}

uint32_t model_edges(const ModelMesh* m, const uint8_t* mark, uint32_t (*out)[2], uint32_t cap) {
    EMap em;
    if (!em_init(&em, m->nt * 3u)) return 0;
    for (uint32_t t = 0; t < m->nt; t++) // (each edge's first triangle; a second one marked as seen with the top bit)
        for (int k = 0; k < 3; k++) {
            bool fresh;
            uint32_t* s = em_at(&em, ekey(m->t[t][k], m->t[t][(k + 1) % 3]), &fresh);
            if (fresh) *s = t;
            else {
                uint32_t u = *s & 0x3FFFFFFFu;
                bool differ = mark ? (mark[m->g[u]] != 0) != (mark[m->g[t]] != 0) : m->g[u] != m->g[t];
                *s = u | (differ ? 0x80000000u : 0x40000000u);
            }
        }
    uint32_t n = 0;
    for (uint32_t i = 0; i < em.cap && n < cap; i++) {
        if (em.k[i] == UINT64_MAX) continue;
        uint32_t v = em.v[i], t = v & 0x3FFFFFFFu;
        bool single = !(v & 0xC0000000u), differ = (v & 0x80000000u) != 0;
        bool draw = mark ? (differ || (single && mark[m->g[t]])) : (differ || single);
        if (draw) out[n][0] = (uint32_t)(em.k[i] >> 32), out[n][1] = (uint32_t)em.k[i], n++;
    }
    em_free(&em);
    return n;
}

// --- out to the renderer's format ---

void model_corners_uv2(GpuVertex* v, uint32_t ntri) {
    uint32_t side = (uint32_t)ceilf(sqrtf((float)ntri * 0.5f));
    if (side < 1) side = 1;
    float cell = 1.0f / (float)side, pad = cell * 0.12f;
    static const float lo[3][2] = { { 0, 0 }, { 1, 0 }, { 0, 1 } }, hi[3][2] = { { 1, 1 }, { 0, 1 }, { 1, 0 } };
    for (uint32_t t = 0; t < ntri; t++) {
        uint32_t c = t / 2, cx = c % side, cy = c / side;
        float x0 = (float)cx * cell, y0 = (float)cy * cell;
        const float(*corner)[2] = t & 1 ? hi : lo;
        for (int k = 0; k < 3; k++) {
            GpuVertex* g = &v[t * 3 + k];
            g->uv2[0] = x0 + pad + corner[k][0] * (cell - 3.0f * pad), g->uv2[1] = y0 + pad + corner[k][1] * (cell - 3.0f * pad);
            if (t & 1) g->uv2[0] += pad, g->uv2[1] += pad;
        }
    }
}

bool model_to_built(const ModelMesh* m, MeshBuilt* out) {
    memset(out, 0, sizeof *out);
    if (!m->nt) return false;
    // each position's triangles (CSR), the faces' normals
    uint32_t* first = calloc(m->np + 2u, 4), *list = malloc(12u * (size_t)m->nt + 4u);
    float(*fn)[3] = malloc(12u * (size_t)m->nt + 12u), (*fu)[3] = malloc(12u * (size_t)m->nt + 12u);
    GpuVertex* c = calloc((size_t)m->nt * 3u, sizeof(GpuVertex));
    bool ok = first && list && fn && fu && c;
    for (uint32_t t = 0; ok && t < m->nt; t++) {
        tri_normal(m, t, fn[t]);
        memcpy(fu[t], fn[t], 12), norm3(fu[t]);
        for (int k = 0; k < 3; k++) first[m->t[t][k] + 2u]++;
    }
    for (uint32_t v = 0; ok && v < m->np; v++) first[v + 2u] += first[v + 1u];
    for (uint32_t t = 0; ok && t < m->nt; t++)
        for (int k = 0; k < 3; k++) list[first[m->t[t][k] + 1u]++] = t;
    const float cs = cosf(40.0f * 0.017453292f); // (smoothed across edges softer than 40 degrees, hard past them)
    for (uint32_t t = 0; ok && t < m->nt; t++)
        for (int k = 0; k < 3; k++) {
            uint32_t v = m->t[t][k];
            float n[3] = { 0, 0, 0 };
            for (uint32_t i = first[v]; i < first[v + 1u]; i++) {
                uint32_t u = list[i];
                if (dot3(fu[u], fu[t]) >= cs)
                    for (int q = 0; q < 3; q++) n[q] += fn[u][q];
            }
            if (norm3(n) < 1e-20f) memcpy(n, fu[t], 12);
            GpuVertex* g = &c[t * 3 + k];
            memcpy(g->pos, m->p[v], 12);
            g->normal_oct = model_oct_encode(n);
            g->uv[0] = m->uv[t][k * 2], g->uv[1] = m->uv[t][k * 2 + 1];
        }
    if (ok) model_corners_uv2(c, m->nt);
    ok = ok && mesh_build_corners(c, m->nt, true, out);
    free(first), free(list), free(fn), free(fu), free(c);
    return ok;
}

bool model_save(const ModelMesh* m, const char* path) {
    MeshBuilt mb;
    if (!model_to_built(m, &mb)) return false;
    char dir[1024];
    snprintf(dir, sizeof dir, "%s", path);
    char* s = strrchr(dir, '/'), *b = strrchr(dir, '\\');
    if (b > s) s = b;
    if (s) *s = 0, re_make_dirs(dir);
    bool ok = rmesh_write(path, &mb);
    mesh_built_free(&mb);
    return ok;
}

#include "modeling_test.inc"
