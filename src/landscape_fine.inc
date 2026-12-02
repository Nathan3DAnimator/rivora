// (N16) The fine blocks (landscape.c's; notas-dev/landscape.md "Chão que deforma"). Where the Ground Field was worked, near
// the camera, the landscape's coarse chunks give way to blocks of a fine grid (about 13 cm near, 26 cm farther) that
// mesh.vert moves by the soil (n16_deform): a furrow, a rut, a hole or a mound has its geometry; far, the soil stays the
// normal map it was (gf_shade). A pool of meshes made once (Content/Landscapes/_Deform: flat grids) is shared by every
// landscape: a block's vertices are made by a worker, then in one frame written on the GPU in place
// (render_mesh_vertices_write), the coarse quads under it cut out of their chunks (their indices made degenerate) and its
// weight faded 0 -> 1. At 0 its surface is the coarse one, so nothing pops; leaving, it fades back to 0, then the quads
// are restored. A block's weight is 0-255 (the GPU's copy: ground_field.c's deform table); a vertex's is the least of its
// block's and of the blocks within FINE_MARGIN (each one's raised by its distance / the margin), so a block meets a
// coarse neighbor undeformed: no crack. The pool's meshes have no BLAS worth tracing (their file's vertices are 10 m under
// the world): the rays and the software rays keep the coarse chunk (the shadows' bias covers the relief)

#define FINE_NEAR 12u        // the pool: near blocks (FINE_Q_NEAR quads a side, 64 800 triangles, Nanite off)
#define FINE_MID 36u         // ... and farther ones (FINE_Q_MID: 16 200)
#define FINE_N (FINE_NEAR + FINE_MID)
#define FINE_Q_NEAR 180u
#define FINE_Q_MID 90u
#define FINE_NODE 0x8000u    // (CAttach.node: a fine block's FINE_NODE + its slot; under LANDSCAPE_PLANT_NODE: a chunk to the GI)
#define FINE_MARGIN 100.0f   // cm: a block's deformation goes to 0 over this toward a coarse neighbor
#define FINE_HYST 1500.0f    // (kept until this much past)
#define FINE_FADE 0.4f       // s
#define FINE_WANT_CM 12.5f   // the near grid's step aimed at
#define FINE_ZB 400.0f       // the pool meshes' bounds (cm about the block's mean height): its culling sphere
#define FINE_EXT 2600.0f     // ... and side (the biggest block). Tight: cull.comp takes a LOD by the distance to the
                             // sphere's surface, and 50 m of bounds kept every block within ~36 m at LOD 0 (+0,67 ms)

typedef struct FineSlot {
    uint8_t kind;          // 0 near, 1 mid
    uint8_t state;         // FS_
    uint8_t land;
    bool written;          // its vertices and its holes on the GPU (a mesh reload clears it: written again)
    bool rebuild;          // (made again in place: its weight kept)
    uint32_t px, py;       // its block
    float f;               // the weight now
    float z;               // the block's mean height (cm over the landscape's actor): its vertices about it
    uint32_t token;        // (a worker's result for an older assignment is dropped)
    uint32_t edits;        // (the landscape's heights it was made from)
    Entity e;
    GpuVertex* v;          // (the vertices and colors made: the CPU copy, written again after a reload)
    uint32_t* col;
    uint32_t nv;
} FineSlot;
enum { FS_FREE = 0, FS_BUILDING, FS_READY, FS_LIVE, FS_LEAVING, FS_RESTORE };

static struct {
    FineSlot s[FINE_N];
    uint32_t mesh[FINE_N];   // the pool's mesh ids
    bool made, has_view;
    float view[3];
    uint32_t gen, token;
    double t_last;
    LandFineStats st;
} F;

static bool g_fine_off; // (landscape_fine_enable(false): none made, the tests' cost measure)
// (by the preset, landscape_fine_quality: Low and Medium none (the normal map as before); High the farther kind alone to
// 40 m, 12 of them; Epic 12 near to 35 m and 36 to 90 m; Cinematic to 45 and 140 m. The farm scene on High lost its 200
// fps with the near ones, ~0.65 ms)
static float g_r_near = 3500.0f, g_r_mid = 9000.0f;
static uint32_t g_n_near = FINE_NEAR, g_n_mid = FINE_MID;
static uint32_t fine_q(uint32_t kind) { return kind ? FINE_Q_MID : FINE_Q_NEAR; }
// (its skirt: a copy of each edge's vertices FINE_SKIRT below them, the strips between them two-sided: two blocks side by
// side at another LOD or another grid meet their surfaces at other points, the gap between hidden by it)
#define FINE_SKIRT 15.0f
static uint32_t fine_nv(uint32_t q) { return (q + 1) * (q + 1) + 4u * (q + 1); }
static uint32_t fine_edge(uint32_t q, uint32_t e, uint32_t i) { // (edge e's i-th grid vertex: 0 y = 0, 1 x = q, 2 y = q, 3 x = 0)
    return e == 0 ? i : e == 1 ? i * (q + 1) + q : e == 2 ? q * (q + 1) + i : i * (q + 1);
}

// --- The pool's files (once; a missing one written again) ---
static bool fine_pool_file(uint32_t k, bool write) {
    // its LODs: the same vertices every s-th one (a near block's ~13, 25, 50, 150 cm; a farther one's ~26, 50, 150, 450),
    // each one's error (cm) 1.2% of its spacing: the renderer takes the next one past a pixel of it (a near block ~26 cm
    // from ~5.5 m, ~50 cm from ~11 m, ~150 cm from ~33 m). Measured on the farm scene, Epic: 4% cost +1.3 ms (the triangles
    // themselves, not mesh.vert's displacement), 1.2% +0.7 ms; past the near ones the soil's relief is the normal map's
    static const uint32_t STEP[2][4] = { { 1, 2, 4, 12 }, { 1, 2, 6, 18 } };
    uint32_t kind = k < FINE_NEAR ? 0u : 1u, q = fine_q(kind), nv = fine_nv(q), ni = 0;
    for (int l = 0; l < 4; l++) ni += (q / STEP[kind][l]) * (q / STEP[kind][l]) * 6u + 4u * (q / STEP[kind][l]) * 12u;
    char p[800], sfx[64];
    snprintf(sfx, sizeof sfx, "/Landscapes/_Deform6/%s_%u.rmesh", kind ? "M" : "N", kind ? k - FINE_NEAR : k);
    snprintf(p, sizeof p, "%s%s", L.root, sfx);
    char vp[96];
    snprintf(vp, sizeof vp, "/Content%s", sfx);
    F.mesh[k] = render_mesh_id_of(vp);
    { // its settings beside it (.rlod): Nanite off (its LOD 0 drawn as it is: the vertices written in place stay its) and
        // its BLAS from its coarsest LOD (fallback 1%: never traced, the coarse chunk is; 64 800 triangles of BLAS made
        // for nothing at each mesh reload otherwise)
        char side[900];
        snprintf(side, sizeof side, "%s/Landscapes/_Deform6/.%s_%u.rmesh.rlod", L.root, kind ? "M" : "N", kind ? k - FINE_NEAR : k);
        FILE* sf = re_fopen(side, "rb");
        char have[64] = "";
        if (sf) have[fread(have, 1, sizeof have - 1, sf)] = 0, fclose(sf);
        if (!strstr(have, "fallback") && (sf = re_fopen(side, "wb")) != NULL) fputs("{ \"nanite\": 0, \"fallback\": 1 }\n", sf), fclose(sf);
    }
    if (!write) {
        FILE* f = re_fopen(p, "rb");
        if (f) fclose(f);
        return f != NULL;
    }
    GpuVertex* v = calloc(nv, sizeof(GpuVertex)); // (once, at a level's start)
    uint32_t* idx = malloc(sizeof(uint32_t) * ni);
    uint32_t* col = malloc(sizeof(uint32_t) * nv);
    bool ok = v && idx && col;
    if (ok) {
        for (uint32_t i = 0; i < nv; i++) { // (10 m under the world: the BLAS and the CPU copies never meet it)
            GpuVertex* g = &v[i];
            g->pos[0] = (float)(i % (q + 1)), g->pos[1] = (float)(i / (q + 1)), g->pos[2] = -1.0e5f;
            float n[3] = { 0.0f, 0.0f, 1.0f };
            g->normal_oct = oct(n);
            col[i] = 0xFFFFFFFFu;
        }
        uint32_t* o = idx;
        RMeshLods lods = { 4, { 0 }, { 0 }, { 0 } };
        for (int l = 0; l < 4; l++) {
            uint32_t st = STEP[kind][l], n = q / st;
            lods.first_index[l] = (uint32_t)(o - idx), lods.index_count[l] = n * n * 6u + 4u * n * 12u;
            static float lodk = -1.0f; // (REALENGINE_FINE_LODK: the errors scaled, the measure of the LODs' share; with REALENGINE_FINE_REWRITE)
            if (lodk < 0.0f) lodk = getenv("REALENGINE_FINE_LODK") ? (float)atof(getenv("REALENGINE_FINE_LODK")) : 1.0f;
            lods.error[l] = l ? 0.012f * FINE_WANT_CM * (kind ? 2.0f : 1.0f) * (float)st * lodk : 0.0f;
            for (uint32_t y = 0; y < n; y++)
                for (uint32_t x = 0; x < n; x++) {
                    uint32_t a = y * st * (q + 1) + x * st, b = a + st, c = a + st * (q + 1), d = c + st;
                    *o++ = a, *o++ = b, *o++ = c, *o++ = b, *o++ = d, *o++ = c; // (land_at's diagonal)
                }
            for (uint32_t e = 0; e < 4; e++) // the skirt along each edge, both faces
                for (uint32_t i = 0; i < n; i++) {
                    uint32_t a = fine_edge(q, e, i * st), b = fine_edge(q, e, (i + 1) * st);
                    uint32_t sa = (q + 1) * (q + 1) + e * (q + 1) + i * st, sb = sa + st;
                    *o++ = a, *o++ = b, *o++ = sa, *o++ = b, *o++ = sb, *o++ = sa;
                    *o++ = a, *o++ = sa, *o++ = b, *o++ = b, *o++ = sa, *o++ = sb;
                }
        }
        RMeshHeader h = { RMESH_MAGIC, RMESH_VERSION, nv, ni, { 0.0f, 0.0f, -FINE_ZB }, { FINE_EXT, FINE_EXT, FINE_ZB }, FINE_EXT * FINE_EXT, RMESH_COLORS };
        FILE* f = re_fopen(p, "wb");
        ok = f && fwrite(&h, sizeof h, 1, f) == 1 && fwrite(&lods, sizeof lods, 1, f) == 1 && fwrite(v, sizeof(GpuVertex), nv, f) == nv &&
             fwrite(idx, 4, ni, f) == ni && fwrite(col, 4, nv, f) == nv;
        if (f) ok = fclose(f) == 0 && ok;
    }
    free(v), free(idx), free(col);
    return ok;
}
// (landscape_update) the pool made once there is a coarse landscape: true when files were written (a mesh reload)
static bool fine_pool_make(void) {
    if (F.made) return false;
    if (getenv("REALENGINE_NO_FINE")) g_fine_off = true; // (the measure's "before": no pool, no blocks)
    if (g_fine_off) return false;
    bool any = false;
    for (uint32_t i = 0; i < L.nland; i++) any |= L.land[i].alive && L.land[i].sub <= 1u && L.land[i].h;
    if (!any) return false;
    if (render_mesh_count() + FINE_N + 32u > RE_MAX_MESHES) { // (a level near the meshes' limit: none, the soil a normal map)
        printf("[RealEngine] Landscape: no fine blocks (%u meshes: the pool's %u would pass the limit)\n", render_mesh_count(), FINE_N);
        F.made = true;
        return false;
    }
    char dir[700];
    static const char* const OLD[] = { "_Deform", "_Deform2", "_Deform3", "_Deform4", "_Deform5" }; // (the older pools' folders: only their files there)
    for (int o = 0; o < 5; o++) {
        snprintf(dir, sizeof dir, "%s/Landscapes/%s", L.root, OLD[o]);
        bool old_dir = false;
        if (re_file_stat(dir, NULL, NULL, &old_dir) && old_dir) re_remove_tree(dir);
    }
    snprintf(dir, sizeof dir, "%s/Landscapes/_Deform6", L.root);
    re_make_dirs(dir);
    bool wrote = false;
    for (uint32_t k = 0; k < FINE_N; k++)
        if (getenv("REALENGINE_FINE_REWRITE") || !fine_pool_file(k, false)) wrote |= fine_pool_file(k, true);
    F.made = true;
    return wrote;
}

// --- A landscape's blocks ---
// (the near grid's step ~FINE_WANT_CM: P coarse quads a block, P dividing both pool sizes)
static void fine_grid(Land* l) {
    uint32_t pp = 0, pw = 0;
    if (l->sub <= 1u && l->res) {
        static const uint32_t div[] = { 1, 2, 3, 5, 6, 9, 10, 15, 18, 30, 45, 90 };
        float step = l->size / (float)l->res, ideal = (float)FINE_Q_NEAR * FINE_WANT_CM / step, best = 1e30f;
        for (uint32_t k = 0; k < sizeof div / sizeof div[0]; k++) {
            float e = fabsf(logf((float)div[k] / ideal));
            if (div[k] <= l->res && (float)div[k] * step <= FINE_EXT && e < best) best = e, pp = div[k]; // (within the pool's bounds)
        }
        pw = pp ? (l->res + pp - 1) / pp : 0;
    }
    if (pp == l->pp && pw == l->pw && (!pw || l->pwt)) return;
    for (uint32_t k = 0; k < FINE_N; k++) // (another grid: its blocks dropped at once, the chunks are written again anyway)
        if (F.s[k].state != FS_FREE && F.s[k].land == (uint8_t)(l - L.land)) {
            free(F.s[k].v), free(F.s[k].col);
            memset(&F.s[k], 0, sizeof F.s[k]);
        }
    free(l->pwt), free(l->pslot), l->pwt = l->pslot = NULL;
    l->pp = pp, l->pw = l->ph = pw, l->pcm = pp ? (float)pp * l->size / (float)l->res : 0.0f, l->pver++;
    if (pw) {
        l->pwt = calloc((size_t)pw * pw, 1), l->pslot = calloc((size_t)pw * pw, 1);
        if (!l->pwt || !l->pslot) free(l->pwt), free(l->pslot), l->pwt = l->pslot = NULL, l->pw = l->ph = 0;
    }
}
static void fine_rect(const Land* l, uint32_t px, uint32_t py, float mn[2], float mx[2]) {
    mn[0] = l->origin[0] - l->size * 0.5f + (float)px * l->pcm, mn[1] = l->origin[1] - l->size * 0.5f + (float)py * l->pcm;
    mx[0] = fminf(mn[0] + l->pcm, l->origin[0] + l->size * 0.5f), mx[1] = fminf(mn[1] + l->pcm, l->origin[1] + l->size * 0.5f);
}

// The weight at (x, y): ground_field.glsl gf_deform_w's twin (the same bytes, the same rule)
// (N17) a grid step this fine or less draws the plow's 32 cm slices without aliasing them
#define FINE_SLICE_CM 16.0f
static bool deform_slices(const Land* l) { return l->sub > 1u && l->size / (float)(l->res * l->sub) <= FINE_SLICE_CM; }
static float fine_byte(uint8_t v, bool near_only) { return near_only && !(v & 128u) ? 0.0f : (float)(v & 127u) / 127.0f; }
// (near_only: the share on a grid that draws the slices)
static float fine_weight(const Land* l, float x, float y, bool near_only) {
    if (l->sub > 1u) return !near_only || deform_slices(l) ? 1.0f : 0.0f; // (Deformable: its chunks are fine, all of it follows the soil)
    if (!l->pwt || !l->pw) return 0.0f;
    float ox = l->origin[0] - l->size * 0.5f, oy = l->origin[1] - l->size * 0.5f;
    float qx = (x - ox) / l->pcm, qy = (y - oy) / l->pcm;
    int cx = (int)floorf(qx), cy = (int)floorf(qy);
    cx = cx < 0 ? 0 : cx >= (int)l->pw ? (int)l->pw - 1 : cx, cy = cy < 0 ? 0 : cy >= (int)l->ph ? (int)l->ph - 1 : cy;
    float w = fine_byte(l->pwt[(uint32_t)cy * l->pw + (uint32_t)cx], near_only);
    if (w <= 0.0f) return 0.0f;
    float lx = x - ox - (float)cx * l->pcm, ly = y - oy - (float)cy * l->pcm;
    if (lx >= FINE_MARGIN && ly >= FINE_MARGIN && lx <= l->pcm - FINE_MARGIN && ly <= l->pcm - FINE_MARGIN) return w;
    for (int dy = -1; dy <= 1; dy++)
        for (int dx = -1; dx <= 1; dx++) {
            int nx = cx + dx, ny = cy + dy;
            if ((!dx && !dy) || nx < 0 || ny < 0 || nx >= (int)l->pw || ny >= (int)l->ph) continue;
            float rx0 = ox + (float)nx * l->pcm, ry0 = oy + (float)ny * l->pcm;
            float ex = fmaxf(fmaxf(rx0 - x, x - (rx0 + l->pcm)), 0.0f), ey = fmaxf(fmaxf(ry0 - y, y - (ry0 + l->pcm)), 0.0f);
            float d = sqrtf(ex * ex + ey * ey);
            if (d >= FINE_MARGIN) continue;
            w = fminf(w, fmaxf(fine_byte(l->pwt[(uint32_t)ny * l->pw + (uint32_t)nx], near_only), d / FINE_MARGIN));
        }
    return w;
}

// --- The worker: a block's vertices (from a copy of the heights about it: the landscape can change meanwhile) ---
typedef struct FineJob {
    uint32_t slot, token, q, sub, res, px, py, pp, bx0, by0, bn;
    float step, size, z;
    float* h;              // (bn x bn heights from (bx0, by0), clamped to the grid)
    uint8_t* wt;           // (the painted layers' weights about it, bn x bn x 3; NULL: none)
    GpuVertex* v;
    uint32_t* col;
    double ms;
    bool ok;
} FineJob;
static float fj_h(const FineJob* j, int x, int y) {
    int n = (int)j->res;
    x = x < 0 ? 0 : x > n ? n : x, y = y < 0 ? 0 : y > n ? n : y;
    x -= (int)j->bx0, y -= (int)j->by0;
    x = x < 0 ? 0 : x >= (int)j->bn ? (int)j->bn - 1 : x, y = y < 0 ? 0 : y >= (int)j->bn ? (int)j->bn - 1 : y;
    return j->h[(uint32_t)y * j->bn + (uint32_t)x];
}
static float fj_sub(const FineJob* j, float gx, float gy) { // (sub_h on the copy)
    int ix = (int)floorf(gx), iy = (int)floorf(gy);
    ix = ix < 0 ? 0 : ix >= (int)j->res ? (int)j->res - 1 : ix, iy = iy < 0 ? 0 : iy >= (int)j->res ? (int)j->res - 1 : iy;
    float fx = gx - (float)ix, fy = gy - (float)iy;
    float h00 = fj_h(j, ix, iy), h10 = fj_h(j, ix + 1, iy), h01 = fj_h(j, ix, iy + 1), h11 = fj_h(j, ix + 1, iy + 1);
    return fx + fy <= 1.0f ? h00 + (h10 - h00) * fx + (h01 - h00) * fy : h11 + (h01 - h11) * (1.0f - fx) + (h10 - h11) * (1.0f - fy);
}
static void fine_work(AsyncTask* t, void* arg) {
    (void)t;
    FineJob* j = arg;
    double t0 = re_time_seconds();
    uint32_t q = j->q, nv = fine_nv(q);
    j->v = malloc(sizeof(GpuVertex) * nv), j->col = malloc(sizeof(uint32_t) * nv); // (a worker's, not a frame's)
    if (!j->v || !j->col) return;
    float fstep = j->step / (float)j->sub, ox = (float)(j->px * j->pp) * j->step, oy = (float)(j->py * j->pp) * j->step;
    float lim = (float)j->res; // (a block past the landscape's edge: its vertices held at the edge, degenerate there)
    for (uint32_t y = 0; y <= q; y++)
        for (uint32_t x = 0; x <= q; x++) {
            float gxf = fminf((float)(j->px * j->pp) + (float)x / (float)j->sub, lim), gyf = fminf((float)(j->py * j->pp) + (float)y / (float)j->sub, lim);
            GpuVertex* g = &j->v[y * (q + 1) + x];
            float lx = gxf * j->step - ox, ly = gyf * j->step - oy; // (about the block's corner)
            g->pos[0] = lx, g->pos[1] = ly, g->pos[2] = fj_sub(j, gxf, gyf) - j->z;
            float n[3] = { fj_sub(j, gxf - 1.0f, gyf) - fj_sub(j, gxf + 1.0f, gyf), fj_sub(j, gxf, gyf - 1.0f) - fj_sub(j, gxf, gyf + 1.0f), 2.0f * j->step };
            float nl = sqrtf(n[0] * n[0] + n[1] * n[1] + n[2] * n[2]);
            for (int k = 0; k < 3; k++) n[k] /= nl;
            g->normal_oct = oct(n);
            float wx = -j->size * 0.5f + gxf * j->step, wy = -j->size * 0.5f + gyf * j->step; // (the landscape's frame: the chunks' UV)
            g->uv[0] = wx / 400.0f, g->uv[1] = wy / 400.0f;
            float pad = 0.5f / (float)(q * 4 + 4);
            g->uv2[0] = pad + (float)x / (float)q * (1.0f - 2.0f * pad), g->uv2[1] = pad + (float)y / (float)q * (1.0f - 2.0f * pad);
            uint32_t c = 0xFFFFFFFFu;
            if (j->wt) { // (the nearest height sample's layers, as write_chunk)
                int sx = (int)lroundf(gxf) - (int)j->bx0, sy = (int)lroundf(gyf) - (int)j->by0;
                sx = sx < 0 ? 0 : sx >= (int)j->bn ? (int)j->bn - 1 : sx, sy = sy < 0 ? 0 : sy >= (int)j->bn ? (int)j->bn - 1 : sy;
                const uint8_t* s = &j->wt[((size_t)sy * j->bn + (size_t)sx) * 3];
                c = 0u;
                for (int k = 0; k < 3; k++) {
                    float lin = (float)s[k] / 255.0f, sr = lin <= 0.0031308f ? lin * 12.92f : 1.055f * powf(lin, 1.0f / 2.4f) - 0.055f;
                    c |= (uint32_t)lroundf(fminf(fmaxf(sr, 0.0f), 1.0f) * 255.0f) << (8 * k);
                }
            }
            j->col[y * (q + 1) + x] = c;
        }
    for (uint32_t e = 0; e < 4; e++) // the skirt: the edges' vertices, FINE_SKIRT lower (mesh.vert moves them as the edge)
        for (uint32_t i = 0; i <= q; i++) {
            uint32_t from = fine_edge(q, e, i), to = (q + 1) * (q + 1) + e * (q + 1) + i;
            j->v[to] = j->v[from], j->v[to].pos[2] -= FINE_SKIRT, j->col[to] = j->col[from];
        }
    j->ok = true;
    j->ms = (re_time_seconds() - t0) * 1000.0;
}
static void fine_done(AsyncTask* t, void* arg, bool ok) {
    (void)t;
    FineJob* j = arg;
    FineSlot* s = j->slot < FINE_N ? &F.s[j->slot] : NULL;
    if (s && s->state == FS_BUILDING && s->token == j->token && ok && j->ok) {
        free(s->v), free(s->col);
        s->v = j->v, s->col = j->col, s->nv = fine_nv(j->q), j->v = NULL, j->col = NULL;
        s->state = FS_READY, s->written = false;
        F.st.job_ms_max = fmax(F.st.job_ms_max, j->ms);
    } else if (s && s->state == FS_BUILDING && s->token == j->token) { // (failed: tried again later)
        Land* l = &L.land[s->land];
        if (s->rebuild) s->state = FS_LIVE;
        else {
            if (l->pslot && s->px < l->pw && s->py < l->ph) l->pslot[s->py * l->pw + s->px] = 0;
            free(s->v), free(s->col), memset(s, 0, sizeof *s);
        }
    }
    free(j->v), free(j->col), free(j->h), free(j->wt), free(j);
    if (F.st.building) F.st.building--;
}
static bool fine_start(Land* l, uint32_t slot, uint32_t kind, uint32_t px, uint32_t py) {
    FineSlot* s = &F.s[slot];
    FineJob* j = calloc(1, sizeof *j);
    if (!j) return false;
    j->slot = slot, j->token = ++F.token, j->q = fine_q(kind), j->sub = j->q / l->pp, j->res = l->res, j->px = px, j->py = py, j->pp = l->pp;
    j->step = l->size / (float)l->res, j->size = l->size;
    j->bx0 = px * l->pp > 0 ? px * l->pp - 1u : 0u, j->by0 = py * l->pp > 0 ? py * l->pp - 1u : 0u, j->bn = l->pp + 4u;
    j->h = malloc(sizeof(float) * j->bn * j->bn);
    if (l->wt) j->wt = malloc((size_t)j->bn * j->bn * 3);
    if (!j->h || (l->wt && !j->wt)) return free(j->h), free(j->wt), free(j), false;
    double zs = 0.0;
    for (uint32_t y = 0; y < j->bn; y++)
        for (uint32_t x = 0; x < j->bn; x++) {
            int gx = (int)(j->bx0 + x), gy = (int)(j->by0 + y);
            float hv = grid_h(l, gx, gy);
            j->h[y * j->bn + x] = hv, zs += hv;
            if (j->wt) {
                int n = (int)l->res + 1, cx = gx >= n ? n - 1 : gx, cy = gy >= n ? n - 1 : gy;
                memcpy(&j->wt[((size_t)y * j->bn + x) * 3], &l->wt[((size_t)cy * n + (size_t)cx) * 3], 3);
            }
        }
    j->z = (float)(zs / (double)(j->bn * j->bn));
    s->rebuild = s->state == FS_BUILDING && s->px == px && s->py == py && s->land == (uint8_t)(l - L.land) && s->v; // (made again in place)
    if (!s->rebuild) s->f = 0.0f;
    s->kind = (uint8_t)kind, s->state = FS_BUILDING, s->land = (uint8_t)(l - L.land), s->px = px, s->py = py, s->z = j->z;
    s->token = j->token, s->edits = l->edits, s->written = false;
    l->pslot[py * l->pw + px] = (uint8_t)(slot + 1u);
    F.st.building++;
    if (!async_ready()) { // (no workers: made at once)
        fine_work(NULL, j);
        fine_done(NULL, j, true);
        return true;
    }
    if (!async_run("Landscape fine block", fine_work, fine_done, j, ASYNC_QUIET)) {
        F.st.building--;
        if (s->rebuild) s->state = FS_LIVE;
        else s->state = FS_FREE, l->pslot[py * l->pw + px] = 0;
        free(j->h), free(j->wt), free(j);
        return false;
    }
    return true;
}

// --- The GPU: the coarse quads under a block cut out (degenerate) or put back; the block's vertices and colors ---
static bool fine_holes(const Land* l, uint32_t px, uint32_t py, bool cut, bool dry) {
    uint32_t qc = l->res / l->chunks, x0 = px * l->pp, y0 = py * l->pp, x1 = x0 + l->pp, y1 = y0 + l->pp;
    if (x1 > l->res) x1 = l->res;
    if (y1 > l->res) y1 = l->res;
    uint32_t idx[6 * 90];
    for (uint32_t gy = y0; gy < y1; gy++)
        for (uint32_t gx = x0; gx < x1;) {
            uint32_t cx = gx / qc, cy = gy / qc, lx = gx % qc, ly = gy % qc, run = qc - lx;
            if (run > x1 - gx) run = x1 - gx;
            if (run > 90u) run = 90u;
            if (!dry) {
                for (uint32_t k = 0; k < run; k++) {
                    uint32_t a = ly * (qc + 1) + lx + k, b = a + 1, c = a + qc + 1, d = c + 1, *o = &idx[k * 6];
                    if (cut) o[0] = o[1] = o[2] = o[3] = o[4] = o[5] = a;
                    else o[0] = a, o[1] = b, o[2] = c, o[3] = b, o[4] = d, o[5] = c;
                }
                if (!render_mesh_indices_write(mesh_id(l, cy * l->chunks + cx), (ly * qc + lx) * 6u, run * 6u, idx)) return false;
            }
            gx += run;
        }
    return true;
}
static bool fine_write(FineSlot* s) {
    const Land* l = &L.land[s->land];
    uint32_t room = render_mesh_write_room();
    uint32_t need = s->nv * (uint32_t)sizeof(GpuVertex) + 16u + l->pp * l->pp * 24u + l->pp * 2u * 16u;
    if (room < need + 4096u) return false; // (all of it in one frame or none: try again next)
    uint32_t id = F.mesh[s - F.s];
    if (!render_mesh_has_colors(id)) return false; // (the pool's mesh not read yet)
    for (uint32_t c = 0; c < l->chunks * l->chunks; c++) {
        uint32_t cm = mesh_id(l, c);
        if (render_mesh_id(render_mesh_slot(cm)) != cm) return false; // (a chunk not read yet: its holes would miss)
    }
    if (!fine_holes(l, s->px, s->py, true, false)) return false;
    render_mesh_vertices_write(id, 0, s->nv, s->v);
    render_mesh_colors_write(id, 0, s->nv, s->col);
    s->written = true;
    return true;
}

static void fine_entity(World* w, FineSlot* s, uint32_t k) {
    Land* l = &L.land[s->land];
    if (s->e && ecs_alive(w, s->e)) return;
    CLandscape* c = ecs_get(w, l->e, COMP_LANDSCAPE);
    const CTransform* t = ecs_get(w, l->e, COMP_TRANSFORM);
    if (!c || !t) return;
    char nm[48];
    snprintf(nm, sizeof nm, "LandscapeFine_%u", k);
    s->e = child(w, l->e, FINE_NODE + k, nm);
    if (s->e == ENTITY_NONE) {
        s->e = 0;
        return;
    }
    CStaticMesh* sm = ecs_get(w, s->e, COMP_STATIC_MESH);
    sm->mesh = F.mesh[k];
    memcpy(sm->base_color, c->color, 12);
    sm->roughness = 0.9f, sm->cast_shadow = 1, sm->material = c->material, sm->uv_scale = 1.0f;
    CTransform* ct = ecs_get(w, s->e, COMP_TRANSFORM);
    ct->location[0] = t->location[0] - l->size * 0.5f + (float)(s->px * l->pp) * l->size / (float)l->res;
    ct->location[1] = t->location[1] - l->size * 0.5f + (float)(s->py * l->pp) * l->size / (float)l->res;
    ct->location[2] = t->location[2] + s->z;
    ct->scale[0] = ct->scale[1] = ct->scale[2] = 1.0f;
    ct->flags = t->flags | TRANSFORM_NO_COLLISION; // (the coarse chunk under it is the ground the physics and traces meet)
    CAttach* at = ecs_get(w, s->e, COMP_ATTACH); // (placed by its location, not by the owner's frame)
    if (at) at->location[0] = ct->location[0] - t->location[0], at->location[1] = ct->location[1] - t->location[1], at->location[2] = s->z;
}
static void fine_free(World* w, FineSlot* s) {
    Land* l = &L.land[s->land];
    if (s->e && ecs_alive(w, s->e)) ecs_destroy(w, s->e);
    if (l->pslot && s->px < l->pw && s->py < l->ph) {
        l->pslot[s->py * l->pw + s->px] = 0;
        if (l->pwt[s->py * l->pw + s->px]) l->pwt[s->py * l->pw + s->px] = 0, l->pver++;
    }
    free(s->v), free(s->col);
    memset(s, 0, sizeof *s);
}

// --- Each frame (landscape_update, after the chunks) ---
typedef struct FineCand { float d; uint16_t land; uint32_t px, py; } FineCand;
static int fine_by_d(const void* a, const void* b) {
    float x = ((const FineCand*)a)->d, y = ((const FineCand*)b)->d;
    return x < y ? -1 : x > y;
}
static float fine_dist(const Land* l, uint32_t px, uint32_t py) {
    float mn[2], mx[2];
    fine_rect(l, px, py, mn, mx);
    float ex = fmaxf(fmaxf(mn[0] - F.view[0], F.view[0] - mx[0]), 0.0f), ey = fmaxf(fmaxf(mn[1] - F.view[1], F.view[1] - mx[1]), 0.0f);
    float ez = fmaxf(fabsf(F.view[2] - l->origin[2]) - 500.0f, 0.0f) * 0.5f; // (high above: farther)
    return sqrtf(ex * ex + ey * ey + ez * ez);
}
static void fine_update(World* w) {
    double now = re_time_seconds(), dt = F.t_last > 0.0 ? now - F.t_last : 0.0;
    F.t_last = now;
    if (dt > 0.25) dt = 0.25;
    double t0 = now;
    uint32_t gen = render_mesh_generation();
    if (gen != F.gen) { // (the meshes read again: the blocks' vertices and holes are the files' now)
        F.gen = gen;
        for (uint32_t k = 0; k < FINE_N; k++) F.s[k].written = false;
    }
    for (uint32_t i = 0; i < L.nland; i++)
        if (L.land[i].alive && L.land[i].h) fine_grid(&L.land[i]);
    if (F.made && F.mesh[0] && !g_fine_off) render_mesh_write_prepare(); // (the staging ready before a first block)
    // the blocks gone with their landscape, or made from heights since changed
    for (uint32_t k = 0; k < FINE_N; k++) {
        FineSlot* s = &F.s[k];
        if (s->state == FS_FREE || s->state == FS_BUILDING) continue;
        Land* l = &L.land[s->land];
        if (!l->alive || !l->pslot) {
            if (s->e && ecs_alive(w, s->e)) ecs_destroy(w, s->e);
            free(s->v), free(s->col), memset(s, 0, sizeof *s);
        } else if (s->edits != l->edits && s->state == FS_LIVE && F.st.building < 2u) {
            s->state = FS_BUILDING; // (made again in place: kept drawn meanwhile with its old vertices, its weight kept)
            if (!fine_start(l, k, s->kind, s->px, s->py)) s->state = FS_LIVE;
        }
    }
    // the wanted blocks: worked (a Ground Field tile within the margin), nearest first
    static FineCand cand[1024];
    uint32_t nc = 0;
    if (F.has_view && !g_fine_off)
        for (uint32_t i = 0; i < L.nland; i++) {
            Land* l = &L.land[i];
            if (!l->alive || !l->pslot || !l->pcm) continue;
            float ox = l->origin[0] - l->size * 0.5f, oy = l->origin[1] - l->size * 0.5f, r = g_r_mid + FINE_HYST;
            int x0 = (int)floorf((F.view[0] - r - ox) / l->pcm), x1 = (int)floorf((F.view[0] + r - ox) / l->pcm);
            int y0 = (int)floorf((F.view[1] - r - oy) / l->pcm), y1 = (int)floorf((F.view[1] + r - oy) / l->pcm);
            x0 = x0 < 0 ? 0 : x0, y0 = y0 < 0 ? 0 : y0, x1 = x1 >= (int)l->pw ? (int)l->pw - 1 : x1, y1 = y1 >= (int)l->ph ? (int)l->ph - 1 : y1;
            for (int py = y0; py <= y1; py++)
                for (int px = x0; px <= x1 && nc < 1024u; px++) {
                    float d = fine_dist(l, (uint32_t)px, (uint32_t)py);
                    if (d > g_r_mid + FINE_HYST) continue;
                    float mn[2], mx[2];
                    fine_rect(l, (uint32_t)px, (uint32_t)py, mn, mx);
                    mn[0] -= FINE_MARGIN, mn[1] -= FINE_MARGIN, mx[0] += FINE_MARGIN, mx[1] += FINE_MARGIN;
                    if (!ground_field_area_touched(mn, mx)) continue;
                    cand[nc++] = (FineCand){ d, (uint16_t)i, (uint32_t)px, (uint32_t)py };
                }
        }
    qsort(cand, nc, sizeof cand[0], fine_by_d);
    // each one's kind: the first g_n_near within g_r_near near, then g_n_mid within g_r_mid (the preset's)
    uint32_t want_near = 0, want_mid = 0;
    static uint8_t want[1024]; // (0 none, 1 near, 2 mid)
    for (uint32_t c = 0; c < nc; c++) {
        Land* l = &L.land[cand[c].land];
        uint8_t cur = l->pslot[cand[c].py * l->pw + cand[c].px];
        const FineSlot* s = cur ? &F.s[cur - 1u] : NULL;
        bool held_near = s && !s->kind && s->state != FS_LEAVING && cand[c].d <= g_r_near + FINE_HYST;
        bool held_mid = s && s->kind && s->state != FS_LEAVING && cand[c].d <= g_r_mid + FINE_HYST;
        want[c] = 0;
        static int mid_only = -1; // (REALENGINE_FINE_MID_ONLY=1: the farther kind alone, the measure of the near grid's share)
        if (mid_only < 0) mid_only = getenv("REALENGINE_FINE_MID_ONLY") != NULL;
        if (!mid_only && want_near < g_n_near && (cand[c].d <= g_r_near || held_near)) want[c] = 1, want_near++;
        else if (want_mid < g_n_mid && (cand[c].d <= g_r_mid || held_mid)) want[c] = 2, want_mid++;
    }
    // the slots no longer wanted (or wanted as the other kind): faded out
    for (uint32_t k = 0; k < FINE_N; k++) {
        FineSlot* s = &F.s[k];
        if (s->state != FS_LIVE && s->state != FS_READY) continue;
        bool keep = false;
        for (uint32_t c = 0; c < nc && !keep; c++)
            keep = cand[c].land == s->land && cand[c].px == s->px && cand[c].py == s->py && want[c] == (s->kind ? 2 : 1);
        if (keep) continue;
        if (s->state == FS_READY) fine_free(w, s); // (never drawn)
        else s->state = FS_LEAVING;
    }
    // the wanted ones without a slot: one started a frame, two at most at work
    for (uint32_t c = 0; c < nc && F.st.building < 2u; c++) {
        if (!want[c]) continue;
        Land* l = &L.land[cand[c].land];
        if (l->pslot[cand[c].py * l->pw + cand[c].px]) continue;
        uint32_t kind = want[c] - 1u, b = kind ? FINE_NEAR : 0u, e = kind ? FINE_N : FINE_NEAR, k = b;
        while (k < e && F.s[k].state != FS_FREE) k++;
        if (k == e) continue;
        fine_start(l, k, kind, cand[c].px, cand[c].py);
        break;
    }
    // the ready ones written (their vertices, colors, holes: one frame), then faded in; the leaving ones out, then put back
    F.st.live = F.st.n_near = F.st.n_mid = F.st.fading = 0;
    for (uint32_t k = 0; k < FINE_N; k++) {
        FineSlot* s = &F.s[k];
        if (s->state == FS_FREE || s->state == FS_BUILDING) continue;
        Land* l = &L.land[s->land];
        if (!l->pslot) continue;
        if ((s->state == FS_READY || s->state == FS_LIVE || s->state == FS_LEAVING) && !s->written && !fine_write(s)) continue;
        if (s->state == FS_READY) s->state = FS_LIVE, s->f = s->rebuild ? s->f : 0.0f, s->rebuild = false;
        fine_entity(w, s, k);
        float f = s->f;
        if (s->state == FS_LIVE) f = fminf(f + (float)dt / FINE_FADE, 1.0f);
        if (s->state == FS_LEAVING) f = fmaxf(f - (float)dt / FINE_FADE, 0.0f);
        s->f = f;
        uint8_t b = (uint8_t)lroundf(f * 127.0f);
        if (b && !s->kind && l->pcm <= FINE_SLICE_CM * (float)FINE_Q_NEAR) b |= 128u; // ((N17) its grid draws the slices)
        uint8_t* pw = &l->pwt[s->py * l->pw + s->px];
        if (*pw != b) *pw = b, l->pver++;
        if (s->state == FS_LEAVING && b == 0u) s->state = FS_RESTORE;
        if (s->state == FS_RESTORE) { // (the coarse quads back the frame its weight is 0: the same surface)
            if (render_mesh_write_room() > l->pp * l->pp * 24u + 4096u && fine_holes(l, s->px, s->py, false, false)) fine_free(w, s);
            continue;
        }
        F.st.live++, F.st.n_near += !s->kind, F.st.n_mid += s->kind, F.st.fading += f < 1.0f;
    }
    F.st.update_ms = (re_time_seconds() - t0) * 1000.0;
    F.st.update_ms_max = fmax(F.st.update_ms_max, F.st.update_ms);
    uint64_t gb = 0;
    for (uint32_t k = 0; k < FINE_N; k++) {
        uint32_t q = fine_q(k < FINE_NEAR ? 0u : 1u);
        gb += (uint64_t)fine_nv(q) * (sizeof(GpuVertex) + 4u) + (uint64_t)q * q * 32u;
    }
    F.st.pool_bytes = F.made ? gb : 0u;
}

// --- The public part (landscape.h) ---
void landscape_fine_enable(bool on) { g_fine_off = !on; }
void landscape_fine_quality(int level) {
    ground_field_set_quality(level); // ((N17) the soil's clods and stones by the same preset)
    g_n_near = level >= 3 ? FINE_NEAR : 0u, g_n_mid = level >= 3 ? FINE_MID : level == 2 ? 12u : 0u;
    g_r_near = level >= 4 ? 4500.0f : 3500.0f, g_r_mid = level >= 4 ? 14000.0f : level == 3 ? 9000.0f : 4000.0f;
}
void landscape_set_view(const float pos[3]) { memcpy(F.view, pos, sizeof F.view), F.has_view = true; }
const LandFineStats* landscape_fine_stats(void) { return &F.st; }
void landscape_fine_reset_stats(void) { F.st.job_ms_max = F.st.update_ms_max = 0.0; }
uint32_t landscape_fine_mesh(uint32_t k) { return k < FINE_N && F.made ? F.mesh[k] : 0u; }
bool landscape_deform_table(uint32_t i, LandDeformTable* o) {
    memset(o, 0, sizeof *o);
    if (i >= L.nland || !L.land[i].alive) return false;
    const Land* l = &L.land[i];
    o->flags = (l->sub > 1u ? 1u : 0u) | (deform_slices(l) ? 2u : 0u);
    o->pw = l->pwt ? l->pw : 0u, o->ph = l->pwt ? l->ph : 0u, o->patch_cm = l->pcm, o->w = l->pwt, o->version = l->pver + (l->sub > 1u ? 0x80000000u : 0u);
    o->margin = FINE_MARGIN;
    return true;
}
float landscape_deform_weight(float x, float y) {
    for (uint32_t i = 0; i < L.nland; i++) {
        const Land* l = &L.land[i];
        if (!l->alive) continue;
        float ox = l->origin[0] - l->size * 0.5f, oy = l->origin[1] - l->size * 0.5f;
        if (x < ox || y < oy || x > ox + l->size || y > oy + l->size) continue;
        return fine_weight(l, x, y, false);
    }
    return 0.0f;
}
float landscape_deform_near(float x, float y) {
    for (uint32_t i = 0; i < L.nland; i++) {
        const Land* l = &L.land[i];
        if (!l->alive) continue;
        float ox = l->origin[0] - l->size * 0.5f, oy = l->origin[1] - l->size * 0.5f;
        if (x < ox || y < oy || x > ox + l->size || y > oy + l->size) continue;
        return fine_weight(l, x, y, true);
    }
    return 0.0f;
}
