// (N23) The machines' wear (wear.h): the bake of a mesh's edges, cavities and occlusion, the presets and the GPU block.
#include "wear.h"

#include <math.h>
#include <stdlib.h>
#include <string.h>

#include "meshoptimizer.h"
#include "mesh_build.h"
#include "platform.h"

#define WEAR_PI 3.14159265358979f
#define WEAR_MAX_SAMPLES (4u << 20)
#define WEAR_BVH_LEAF 4u

void wear_bake_defaults(WearBakeOptions* o) {
    o->radius_cm = 2.0f;
    o->crease_deg = 30.0f;
    o->ao_rays = 32u;
    o->ao_dist_cm = 50.0f;
}

static void v_sub(const float a[3], const float b[3], float o[3]) { o[0] = a[0] - b[0], o[1] = a[1] - b[1], o[2] = a[2] - b[2]; }
static float v_dot(const float a[3], const float b[3]) { return a[0] * b[0] + a[1] * b[1] + a[2] * b[2]; }
static void v_cross(const float a[3], const float b[3], float o[3]) {
    o[0] = a[1] * b[2] - a[2] * b[1], o[1] = a[2] * b[0] - a[0] * b[2], o[2] = a[0] * b[1] - a[1] * b[0];
}
static float v_norm(float v[3]) {
    float l = sqrtf(v_dot(v, v));
    if (l > 1e-12f) v[0] /= l, v[1] /= l, v[2] /= l;
    else v[0] = v[1] = v[2] = 0.0f;
    return l;
}

static uint16_t to_half(float f) { // (>= 0 only: an altitude)
    if (!(f > 0.0f)) return 0;
    if (f >= 65504.0f) return 0x7BFFu;
    union { float f; uint32_t u; } c = { f };
    int e = (int)(c.u >> 23) - 127 + 15;
    uint32_t m = c.u & 0x7FFFFFu;
    if (e <= 0) {
        if (e < -10) return 0;
        m = (m | 0x800000u) >> (1 - e);
        return (uint16_t)((m + 0x1000u) >> 13);
    }
    uint32_t h = ((uint32_t)e << 10) + ((m + 0x1000u) >> 13);
    return (uint16_t)(h > 0x7BFFu ? 0x7BFFu : h);
}

// --- the edges' creases, spread as samples along each one into cells of 0.65 radius ---
typedef struct Edge { uint32_t a, b, tri; uint8_t faces, side; } Edge; // (side: tri's corner opposite it)
typedef struct Cell { int32_t k[3]; float len, vx, cv, p[3]; } Cell;     // (p: weighted by len; len 0: empty)

// --- the BVH of LOD 0 (the AO's rays) ---
typedef struct Node { float mn[3], mx[3]; uint32_t first, count; } Node; // (count 0: first is the left child, first + 1 the right)

typedef struct Bake {
    const MeshBuilt* m;
    WearBakeOptions o;
    uint32_t npos;
    float (*pos)[3];
    float (*nrm)[3];
    uint8_t* used; // (a place LOD 0 has)
    uint32_t* tri; // LOD 0's triangles as places
    uint32_t ntri;
    Cell* cells;
    uint32_t cell_mask;
    float cell;
    Node* nodes;
    uint32_t* order;
    float (*dirs)[3];
    uint32_t* word0; // per place
} Bake;

static uint32_t cell_hash(int32_t x, int32_t y, int32_t z) {
    uint32_t h = (uint32_t)x * 73856093u ^ (uint32_t)y * 19349663u ^ (uint32_t)z * 83492791u;
    h ^= h >> 15, h *= 0x2C1B3C6Du, h ^= h >> 13;
    return h;
}
static Cell* cell_at(Bake* b, int32_t x, int32_t y, int32_t z, bool make) {
    for (uint32_t h = cell_hash(x, y, z) & b->cell_mask;; h = (h + 1u) & b->cell_mask) {
        Cell* c = &b->cells[h];
        if (c->len == 0.0f) {
            if (!make) return NULL;
            c->k[0] = x, c->k[1] = y, c->k[2] = z;
            return c;
        }
        if (c->k[0] == x && c->k[1] == y && c->k[2] == z) return c;
    }
}

static void tri_bounds(const Bake* b, uint32_t t, float mn[3], float mx[3]) {
    for (int k = 0; k < 3; k++) {
        float a = b->pos[b->tri[t * 3]][k], c = b->pos[b->tri[t * 3 + 1]][k], d = b->pos[b->tri[t * 3 + 2]][k];
        mn[k] = fminf(mn[k], fminf(a, fminf(c, d)));
        mx[k] = fmaxf(mx[k], fmaxf(a, fmaxf(c, d)));
    }
}
static float tri_mid(const Bake* b, uint32_t t, int k) { return b->pos[b->tri[t * 3]][k] + b->pos[b->tri[t * 3 + 1]][k] + b->pos[b->tri[t * 3 + 2]][k]; }

static void bvh_build(Bake* b, uint32_t node, uint32_t first, uint32_t count, uint32_t* nnodes, int depth) {
    Node* n = &b->nodes[node];
    float cmn[3] = { 1e30f, 1e30f, 1e30f }, cmx[3] = { -1e30f, -1e30f, -1e30f };
    for (int k = 0; k < 3; k++) n->mn[k] = 1e30f, n->mx[k] = -1e30f;
    for (uint32_t i = first; i < first + count; i++) {
        uint32_t t = b->order[i];
        tri_bounds(b, t, n->mn, n->mx);
        for (int k = 0; k < 3; k++) {
            float c = tri_mid(b, t, k);
            cmn[k] = fminf(cmn[k], c), cmx[k] = fmaxf(cmx[k], c);
        }
    }
    int ax = cmx[1] - cmn[1] > cmx[0] - cmn[0] ? 1 : 0;
    if (cmx[2] - cmn[2] > cmx[ax] - cmn[ax]) ax = 2;
    if (count <= WEAR_BVH_LEAF || depth >= 60) {
        n->first = first, n->count = count;
        return;
    }
    // split at the centers' middle; a side left empty: the median by half
    float mid = (cmn[ax] + cmx[ax]) * 0.5f;
    uint32_t i = first, j = first + count;
    while (i < j) {
        if (tri_mid(b, b->order[i], ax) < mid) i++;
        else {
            uint32_t s = b->order[i];
            b->order[i] = b->order[--j], b->order[j] = s;
        }
    }
    uint32_t left = i - first;
    if (!left || left == count) left = count / 2u;
    uint32_t child = *nnodes;
    *nnodes += 2u;
    n->first = child, n->count = 0;
    bvh_build(b, child, first, left, nnodes, depth + 1);
    bvh_build(b, child + 1u, first + left, count - left, nnodes, depth + 1);
}

static bool ray_box(const Node* n, const float o[3], const float inv[3], float tmax) {
    float t0 = 0.0f, t1 = tmax;
    for (int k = 0; k < 3; k++) {
        float a = (n->mn[k] - o[k]) * inv[k], c = (n->mx[k] - o[k]) * inv[k];
        t0 = fmaxf(t0, fminf(a, c)), t1 = fminf(t1, fmaxf(a, c));
    }
    return t0 <= t1;
}
static bool ray_tri(const float o[3], const float d[3], const float* a, const float* b, const float* c, float tmax) {
    float e1[3], e2[3], p[3], s[3], q[3];
    v_sub(b, a, e1), v_sub(c, a, e2);
    v_cross(d, e2, p);
    float det = v_dot(e1, p);
    if (fabsf(det) < 1e-10f) return false;
    float inv = 1.0f / det;
    v_sub(o, a, s);
    float u = v_dot(s, p) * inv;
    if (u < -1e-5f || u > 1.00001f) return false;
    v_cross(s, e1, q);
    float v = v_dot(d, q) * inv;
    if (v < -1e-5f || u + v > 1.00001f) return false;
    float t = v_dot(e2, q) * inv;
    return t > 1e-4f && t < tmax;
}
static bool occluded(const Bake* b, const float o[3], const float d[3], float tmax) {
    float inv[3];
    for (int k = 0; k < 3; k++) inv[k] = 1.0f / (fabsf(d[k]) > 1e-8f ? d[k] : 1e-8f);
    uint32_t stack[128];
    int sp = 0;
    stack[sp++] = 0;
    while (sp) {
        const Node* n = &b->nodes[stack[--sp]];
        if (!ray_box(n, o, inv, tmax)) continue;
        if (!n->count) {
            if (sp + 2 <= 128) stack[sp++] = n->first, stack[sp++] = n->first + 1u;
            continue;
        }
        for (uint32_t i = n->first; i < n->first + n->count; i++) {
            const uint32_t* t = b->tri + 3u * b->order[i];
            if (ray_tri(o, d, b->pos[t[0]], b->pos[t[1]], b->pos[t[2]], tmax)) return true;
        }
    }
    return false;
}

#define WEAR_CHUNK 256u
static void bake_chunk(void* arg, int index) {
    Bake* b = arg;
    uint32_t a = (uint32_t)index * WEAR_CHUNK, end = a + WEAR_CHUNK < b->npos ? a + WEAR_CHUNK : b->npos;
    float r = b->o.radius_cm;
    for (uint32_t p = a; p < end; p++) {
        if (!b->used[p]) {
            b->word0[p] = wear_pack0(0.0f, 0.0f, 1.0f);
            continue;
        }
        const float* P = b->pos[p];
        // the creases around it: each cell's length counted whole within 0.75 r, fading to 1.25 r (a straight crease
        // through the place: 2 r of it, its angle over 90 degrees the value)
        float vx = 0.0f, cv = 0.0f;
        if (b->cells) {
            int32_t c[3];
            for (int k = 0; k < 3; k++) c[k] = (int32_t)floorf(P[k] / b->cell);
            for (int32_t z = c[2] - 2; z <= c[2] + 2; z++)
                for (int32_t y = c[1] - 2; y <= c[1] + 2; y++)
                    for (int32_t x = c[0] - 2; x <= c[0] + 2; x++) {
                        const Cell* e = cell_at(b, x, y, z, false);
                        if (!e) continue;
                        float d[3] = { e->p[0] / e->len - P[0], e->p[1] / e->len - P[1], e->p[2] / e->len - P[2] };
                        float w = (1.25f * r - sqrtf(v_dot(d, d))) / (0.5f * r);
                        if (w <= 0.0f) continue;
                        if (w > 1.0f) w = 1.0f;
                        vx += w * e->vx, cv += w * e->cv;
                    }
        }
        float norm = 2.0f * r * (WEAR_PI * 0.5f);
        float ao = 1.0f;
        const float* N = b->nrm[p];
        if (b->o.ao_rays && v_dot(N, N) > 0.5f) {
            float up[3] = { 0, 0, 1 }, t[3], s[3], org[3];
            if (fabsf(N[2]) > 0.9f) up[0] = 1.0f, up[2] = 0.0f;
            v_cross(up, N, t), v_norm(t), v_cross(N, t, s);
            for (int k = 0; k < 3; k++) org[k] = P[k] + N[k] * 0.02f;
            uint32_t hit = 0;
            for (uint32_t i = 0; i < b->o.ao_rays; i++) {
                const float* l = b->dirs[i];
                float d[3];
                for (int k = 0; k < 3; k++) d[k] = t[k] * l[0] + s[k] * l[1] + N[k] * l[2];
                hit += occluded(b, org, d, b->o.ao_dist_cm) ? 1u : 0u;
            }
            ao = 1.0f - (float)hit / (float)b->o.ao_rays;
        }
        b->word0[p] = wear_pack0(vx / norm, cv / norm, ao);
    }
}

static uint32_t pow2_at_least(uint64_t n) {
    uint32_t c = 16u;
    while ((uint64_t)c < n && c < (1u << 30)) c <<= 1;
    return c;
}

bool wear_bake(const struct MeshBuilt* m, const WearBakeOptions* opt, uint32_t* out) {
    if (!m || !out || !m->v || !m->idx || !m->nv) return false;
    uint32_t f0 = m->lods.count ? m->lods.first_index[0] : 0u, ni = m->lods.count ? m->lods.index_count[0] : m->ni;
    uint32_t ntri = ni / 3u;
    if (!ntri || (uint64_t)f0 + ni > m->ni) return false;
    Bake b;
    memset(&b, 0, sizeof b);
    b.m = m;
    if (opt) b.o = *opt;
    else wear_bake_defaults(&b.o);
    if (!(b.o.radius_cm > 0.05f)) b.o.radius_cm = 0.05f;
    if (!(b.o.ao_dist_cm > 0.0f)) b.o.ao_rays = 0;
    if (b.o.ao_rays > 256u) b.o.ao_rays = 256u;
    const uint32_t* src = m->idx + f0;

    bool ok = false;
    uint32_t* remap = malloc(sizeof(uint32_t) * (size_t)m->nv);
    uint32_t* uses = calloc(m->nv, sizeof(uint32_t));
    uint32_t* vtri = malloc(sizeof(uint32_t) * (size_t)m->nv); // (a vertex's triangle and corner: t * 4 + k)
    float (*fn)[3] = malloc(sizeof *fn * (size_t)ntri);
    uint8_t* conv = calloc(ntri, 1); // (bit i: the side opposite corner i is a convex crease)
    Edge* edges = NULL;
    float (*esamp)[2] = NULL; // per edge: the angle (rad, > 0 convex, < 0 concave)
    if (!remap || !uses || !vtri || !fn || !conv) goto done;

    struct meshopt_Stream ps = { m->v[0].pos, 12, sizeof(GpuVertex) };
    b.npos = (uint32_t)meshopt_generateVertexRemapMulti(remap, NULL, m->nv, m->nv, &ps, 1);
    b.pos = malloc(sizeof *b.pos * (size_t)b.npos);
    b.nrm = calloc(b.npos, sizeof *b.nrm);
    b.used = calloc(b.npos, 1);
    b.tri = malloc(sizeof(uint32_t) * 3u * (size_t)ntri);
    b.word0 = malloc(sizeof(uint32_t) * (size_t)b.npos);
    if (!b.pos || !b.nrm || !b.used || !b.tri || !b.word0) goto done;
    b.ntri = ntri;
    for (uint32_t i = 0; i < m->nv; i++) memcpy(b.pos[remap[i]], m->v[i].pos, 12);
    for (uint32_t t = 0; t < ntri; t++) {
        for (int k = 0; k < 3; k++) {
            uint32_t v = src[t * 3 + k];
            if (v >= m->nv) goto done;
            b.tri[t * 3 + k] = remap[v], b.used[remap[v]] = 1;
            uses[v]++, vtri[v] = t * 4u + (uint32_t)k;
        }
        const float *p0 = b.pos[b.tri[t * 3]], *p1 = b.pos[b.tri[t * 3 + 1]], *p2 = b.pos[b.tri[t * 3 + 2]];
        float e1[3], e2[3];
        v_sub(p1, p0, e1), v_sub(p2, p0, e2);
        v_cross(e1, e2, fn[t]);
        if (v_norm(fn[t]) < 1e-10f) continue;
        for (int k = 0; k < 3; k++) { // the place's normal: each face's by its angle there
            const float* P = b.pos[b.tri[t * 3 + k]];
            float a[3], c[3];
            v_sub(b.pos[b.tri[t * 3 + (k + 1) % 3]], P, a), v_sub(b.pos[b.tri[t * 3 + (k + 2) % 3]], P, c);
            v_norm(a), v_norm(c);
            float d = v_dot(a, c), ang = acosf(d < -1.0f ? -1.0f : d > 1.0f ? 1.0f : d);
            for (int q = 0; q < 3; q++) b.nrm[b.tri[t * 3 + k]][q] += fn[t][q] * ang;
        }
    }
    for (uint32_t p = 0; p < b.npos; p++) v_norm(b.nrm[p]);

    // the edges by their two places; the second face of one gives its angle
    uint32_t ecap = pow2_at_least((uint64_t)ntri * 4u), emask = ecap - 1u;
    edges = calloc(ecap, sizeof *edges);
    esamp = calloc(ecap, sizeof *esamp);
    if (!edges || !esamp) goto done;
    float crease = b.o.crease_deg * WEAR_PI / 180.0f;
    for (uint32_t t = 0; t < ntri; t++) {
        if (v_dot(fn[t], fn[t]) < 0.5f) continue;
        for (int k = 0; k < 3; k++) { // the side opposite corner k
            uint32_t a = b.tri[t * 3 + (k + 1) % 3], c = b.tri[t * 3 + (k + 2) % 3];
            if (a == c) continue;
            if (a > c) { uint32_t s = a; a = c, c = s; }
            uint32_t h = cell_hash((int32_t)a, (int32_t)c, 7) & emask;
            while (edges[h].faces && (edges[h].a != a || edges[h].b != c)) h = (h + 1u) & emask;
            Edge* e = &edges[h];
            if (!e->faces) {
                e->a = a, e->b = c, e->tri = t, e->side = (uint8_t)k, e->faces = 1;
                continue;
            }
            if (e->faces++ > 1) continue; // (non-manifold: the first two)
            uint32_t o = e->tri;
            float d = v_dot(fn[o], fn[t]);
            float ang = acosf(d < -1.0f ? -1.0f : d > 1.0f ? 1.0f : d);
            if (ang < 0.0175f || ang > 2.97f) continue; // (flat; or a card's two sides)
            float to[3];
            v_sub(b.pos[b.tri[t * 3 + k]], b.pos[a], to);
            bool convex = v_dot(fn[o], to) < 0.0f;
            esamp[h][0] = convex ? ang : -ang;
            if (convex && ang > crease) conv[t] |= (uint8_t)(1u << k), conv[o] |= (uint8_t)(1u << e->side);
        }
    }

    // the creases' samples into cells
    {
        double total = 0.0;
        for (uint32_t h = 0; h < ecap; h++) {
            if (esamp[h][0] == 0.0f) continue;
            float d[3];
            v_sub(b.pos[edges[h].b], b.pos[edges[h].a], d);
            total += sqrtf(v_dot(d, d));
        }
        float step = b.o.radius_cm * 0.5f;
        if (total / step > (double)WEAR_MAX_SAMPLES) step = (float)(total / (double)WEAR_MAX_SAMPLES);
        uint64_t ns = 0;
        for (uint32_t h = 0; h < ecap; h++) {
            if (esamp[h][0] == 0.0f) continue;
            float d[3];
            v_sub(b.pos[edges[h].b], b.pos[edges[h].a], d);
            ns += (uint64_t)ceilf(sqrtf(v_dot(d, d)) / step) + 1u;
        }
        if (ns) {
            b.cell = b.o.radius_cm * 0.65f;
            uint32_t cc = pow2_at_least(ns * 2u);
            b.cells = calloc(cc, sizeof *b.cells);
            if (!b.cells) goto done;
            b.cell_mask = cc - 1u;
            for (uint32_t h = 0; h < ecap; h++) {
                float ang = esamp[h][0];
                if (ang == 0.0f) continue;
                const float* A = b.pos[edges[h].a];
                float d[3];
                v_sub(b.pos[edges[h].b], A, d);
                float len = sqrtf(v_dot(d, d));
                if (!(len > 0.0f)) continue;
                uint32_t n = (uint32_t)ceilf(len / step);
                if (!n) n = 1;
                float ds = len / (float)n;
                for (uint32_t i = 0; i < n; i++) {
                    float q[3], f = ((float)i + 0.5f) / (float)n;
                    for (int k = 0; k < 3; k++) q[k] = A[k] + d[k] * f;
                    Cell* e = cell_at(&b, (int32_t)floorf(q[0] / b.cell), (int32_t)floorf(q[1] / b.cell), (int32_t)floorf(q[2] / b.cell), true);
                    e->len += ds;
                    if (ang > 0.0f) e->vx += ang * ds;
                    else e->cv += -ang * ds;
                    for (int k = 0; k < 3; k++) e->p[k] += q[k] * ds;
                }
            }
        }
    }

    if (b.o.ao_rays) {
        b.nodes = malloc(sizeof *b.nodes * (size_t)ntri * 2u);
        b.order = malloc(sizeof(uint32_t) * (size_t)ntri);
        b.dirs = malloc(sizeof *b.dirs * (size_t)b.o.ao_rays);
        if (!b.nodes || !b.order || !b.dirs) goto done;
        for (uint32_t t = 0; t < ntri; t++) b.order[t] = t;
        uint32_t nn = 1;
        bvh_build(&b, 0, 0, ntri, &nn, 0);
        for (uint32_t i = 0; i < b.o.ao_rays; i++) { // cosine-weighted, Hammersley (the same for every place)
            uint32_t r = i;
            r = (r << 16) | (r >> 16);
            r = ((r & 0x55555555u) << 1) | ((r & 0xAAAAAAAAu) >> 1);
            r = ((r & 0x33333333u) << 2) | ((r & 0xCCCCCCCCu) >> 2);
            r = ((r & 0x0F0F0F0Fu) << 4) | ((r & 0xF0F0F0F0u) >> 4);
            r = ((r & 0x00FF00FFu) << 8) | ((r & 0xFF00FF00u) >> 8);
            float u = ((float)i + 0.5f) / (float)b.o.ao_rays, v = (float)r * 2.3283064365386963e-10f + 0.013f;
            float rad = sqrtf(u), phi = 2.0f * WEAR_PI * v;
            b.dirs[i][0] = rad * cosf(phi), b.dirs[i][1] = rad * sinf(phi), b.dirs[i][2] = sqrtf(fmaxf(1.0f - u, 0.0f));
        }
    }

    re_parallel_for((int)((b.npos + WEAR_CHUNK - 1u) / WEAR_CHUNK), bake_chunk, &b);

    {
        // the exact edge: a triangle whose three vertices are its alone (a small mesh's: MESH_ATLAS_MAX_TRIS)
        bool exact = ntri <= MESH_ATLAS_MAX_TRIS && !(m->flags & RMESH_SKINNED);
        for (uint32_t v = 0; v < m->nv; v++) {
            out[v * WEAR_WORDS] = b.word0[remap[v]];
            uint32_t w1 = 0;
            if (!uses[v]) w1 = wear_pack1(0, WEAR_CORNER_NONE, 0); // (a LOD's own vertex: the simplified triangles')
            else if (exact && uses[v] == 1u) {
                uint32_t t = vtri[v] / 4u, k = vtri[v] & 3u;
                if (uses[src[t * 3]] == 1u && uses[src[t * 3 + 1]] == 1u && uses[src[t * 3 + 2]] == 1u) {
                    const float *P = b.pos[b.tri[t * 3 + k]], *A = b.pos[b.tri[t * 3 + (k + 1u) % 3u]], *C = b.pos[b.tri[t * 3 + (k + 2u) % 3u]];
                    float e[3], d[3], cr[3];
                    v_sub(C, A, e), v_sub(P, A, d), v_cross(e, d, cr);
                    float el = sqrtf(v_dot(e, e));
                    if (el > 1e-6f) w1 = wear_pack1(to_half(sqrtf(v_dot(cr, cr)) / el), k, conv[t]);
                }
            }
            out[v * WEAR_WORDS + 1u] = w1;
        }
    }
    ok = true;
done:
    free(remap), free(uses), free(vtri), free(fn), free(conv), free(edges), free(esamp);
    free(b.pos), free(b.nrm), free(b.used), free(b.tri), free(b.word0), free(b.cells), free(b.nodes), free(b.order), free(b.dirs);
    return ok;
}

// --- the material's part ---
void mat_wear_preset(MatWear* w, int preset) {
    MatWear p = { 0 };
    p.kind = WEAR_PAINT;
    p.edge_wear = 0.55f, p.edge_width_cm = 1.2f, p.chip_scale_cm = 3.0f, p.chip_contrast = 0.7f;
    p.bare_color[0] = 0.42f, p.bare_color[1] = 0.40f, p.bare_color[2] = 0.38f, p.bare_rough = 0.38f;
    p.rust_amount = 0.2f, p.rust_cavity = 0.4f;
    p.rust_color[0] = 0.22f, p.rust_color[1] = 0.075f, p.rust_color[2] = 0.025f;
    p.cavity_dirt = 0.35f, p.age = 0.25f, p.clog_strength = 1.0f;
    switch (preset) {
    case WEAR_PRESET_NEW_PAINT:
        p.edge_wear = 0.15f, p.edge_width_cm = 0.5f, p.rust_amount = 0.0f, p.rust_cavity = 0.0f, p.cavity_dirt = 0.05f, p.age = 0.0f;
        break;
    case WEAR_PRESET_OLD_PAINT:
        p.edge_wear = 0.85f, p.edge_width_cm = 2.5f, p.chip_scale_cm = 5.0f, p.rust_amount = 0.65f, p.rust_cavity = 0.75f, p.cavity_dirt = 0.7f, p.age = 0.8f;
        break;
    case WEAR_PRESET_BARE_METAL:
        p.kind = WEAR_METAL, p.edge_wear = 0.6f, p.bare_rough = 0.25f, p.rust_amount = 0.05f, p.rust_cavity = 0.25f, p.cavity_dirt = 0.4f;
        p.bare_color[0] = 0.56f, p.bare_color[1] = 0.55f, p.bare_color[2] = 0.53f;
        break;
    case WEAR_PRESET_RUSTY_METAL:
        p.kind = WEAR_METAL, p.edge_wear = 0.45f, p.rust_amount = 0.65f, p.rust_cavity = 0.8f, p.cavity_dirt = 0.5f, p.chip_scale_cm = 6.0f;
        break;
    case WEAR_PRESET_RUBBER:
        p.kind = WEAR_RUBBER, p.age = 0.45f, p.cavity_dirt = 0.5f, p.rust_amount = 0.0f, p.rust_cavity = 0.0f, p.edge_wear = 0.3f;
        break;
    case WEAR_PRESET_TIRE:
        p.kind = WEAR_TIRE, p.age = 0.35f, p.cavity_dirt = 0.6f, p.rust_amount = 0.0f, p.rust_cavity = 0.0f, p.edge_wear = 0.35f, p.clog_strength = 1.0f;
        break;
    case WEAR_PRESET_GLASS:
        p.kind = WEAR_GLASS, p.edge_wear = 0.0f, p.rust_amount = 0.0f, p.rust_cavity = 0.0f, p.cavity_dirt = 0.15f, p.age = 0.0f, p.clog_strength = 0.8f;
        break;
    default: break; // (WEAR_PRESET_WORKED_PAINT: the values above)
    }
    *w = p;
}

const char* mat_wear_preset_name(int preset) {
    static const char* const n[WEAR_PRESET_COUNT] = { "New Paint", "Worked Paint", "Old Paint", "Bare Metal", "Rusty Metal", "Aged Rubber", "Tire", "Dusty Glass" };
    return n[preset < 0 || preset >= WEAR_PRESET_COUNT ? WEAR_PRESET_WORKED_PAINT : preset];
}

void mat_wear_defaults(MatWear* w) {
    mat_wear_preset(w, WEAR_PRESET_WORKED_PAINT);
    w->kind = WEAR_NONE;
}

static float clamp_to(float x, float lo, float hi) { return !(x > lo) ? lo : x > hi ? hi : x; }

void mat_wear_pack(const MatWear* w, GpuMatWear* out) {
    memset(out, 0, sizeof *out);
    if (!w || w->kind == WEAR_NONE || w->kind >= WEAR_KIND_COUNT) return;
    out->w0[0] = (float)w->kind, out->w0[1] = clamp_to(w->edge_wear, 0.0f, 1.0f);
    out->w0[2] = clamp_to(w->edge_width_cm, 0.2f, 5.0f), out->w0[3] = clamp_to(w->chip_scale_cm, 0.5f, 20.0f);
    for (int k = 0; k < 3; k++) out->w1[k] = clamp_to(w->bare_color[k], 0.0f, 1.0f), out->w2[k] = clamp_to(w->rust_color[k], 0.0f, 1.0f);
    out->w1[3] = clamp_to(w->bare_rough, 0.0f, 1.0f), out->w2[3] = clamp_to(w->rust_amount, 0.0f, 1.0f);
    out->w3[0] = clamp_to(w->rust_cavity, 0.0f, 1.0f), out->w3[1] = clamp_to(w->cavity_dirt, 0.0f, 1.0f);
    out->w3[2] = clamp_to(w->age, 0.0f, 1.0f), out->w3[3] = clamp_to(w->clog_strength, 0.0f, 1.0f);
    out->w4[0] = clamp_to(w->chip_contrast, 0.0f, 1.0f);
}
