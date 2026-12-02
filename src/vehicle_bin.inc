// (N10, 2026-11-26) Bulk cargo in a vehicle's Bin (vehicle.h VP_BIN: a trailer's box, a harvester's grain tank, a
// tipper): the material's height over a 12 x 6 grid of the bin's floor. Poured in at a point it heaps there and slides
// down to its angle of repose (as tilted by the vehicle: on a slope it runs to the low side), over the walls it spills to
// the ground; its mass and its center weigh on the vehicle's physics (step: gravity, torque, inertia; the hitches and the
// collisions); unloading takes it from the outlet's corner (the rest slides there) at the bin's rate into the bin under
// the outlet (another vehicle's: a harvester's pipe over a trailer) or onto the ground: a heap (a cone the size of its
// volume at the material's angle, merged with a heap of the same there). Seen in the bin as its mean level (a box) and
// its peak (a cone). Included by vehicle.c after vehicle_play.inc.

static const struct { const char* name; float density, repose_deg, color[3]; } g_cargo[CARGO_COUNT] = {
    { "Grain", 780.0f, 26.0f, { 0.55f, 0.42f, 0.16f } },
    { "Silage", 650.0f, 40.0f, { 0.22f, 0.24f, 0.08f } },
    { "Manure", 900.0f, 35.0f, { 0.11f, 0.075f, 0.04f } },
    { "Soil", 1500.0f, 34.0f, { 0.20f, 0.13f, 0.08f } },
    { "Gravel", 1700.0f, 38.0f, { 0.33f, 0.32f, 0.30f } },
};
const char* cargo_name(int type) { return type >= 0 && type < CARGO_COUNT ? g_cargo[type].name : ""; }
static VehBinStats g_bst;
const VehBinStats* vehicle_bin_stats(void) { return &g_bst; }

typedef struct Heap { Entity e; int type; float kg, x, y, z; } Heap;
static Heap g_heap[64];
static uint32_t g_nheap;
static void heaps_reset(void) { g_nheap = 0, memset(&g_bst, 0, sizeof g_bst); }

static int bin_part(const VehicleAsset* a) {
    for (uint32_t i = 0; i < a->nparts; i++)
        if (a->parts[i].kind == VP_BIN) return (int)i;
    return -1;
}
// the bin's cell (cm) sizes and capacity (m3) from its part: Length, Width, Wall Height
static void bin_dims(const VehPart* p, float* cx, float* cy, float* wall) {
    *cx = fmaxf(p->p[0], 20.0f) / BIN_NX, *cy = fmaxf(p->p[1], 20.0f) / BIN_NY, *wall = fmaxf(p->p[2], 5.0f);
}
// a cell's center in the vehicle (cm), the bin's floor
static void bin_cell_pos(const VehPart* p, int i, int j, float out[3]) {
    float cx, cy, wall;
    bin_dims(p, &cx, &cy, &wall);
    out[0] = p->pos[0] + ((float)i + 0.5f) * cx - p->p[0] * 0.5f, out[1] = p->pos[1] + ((float)j + 0.5f) * cy - p->p[1] * 0.5f, out[2] = p->pos[2];
}
// the cargo's mass, its center (vehicle cm), its mean level and peak (cm)
static void bin_sum(VState* s) {
    s->cargo_kg = 0.0f;
    if (s->bin < 0 || s->cargo_type < 0) return;
    const VehPart* p = &s->a->parts[s->bin];
    float cx, cy, wall, vol = 0.0f, c[3] = { 0, 0, 0 }, peak = 0.0f;
    bin_dims(p, &cx, &cy, &wall);
    for (int j = 0; j < BIN_NY; j++)
        for (int i = 0; i < BIN_NX; i++) {
            float h = s->bin_h[j * BIN_NX + i];
            if (h <= 0.0f) continue;
            float q[3], v = h * cx * cy;
            bin_cell_pos(p, i, j, q);
            vol += v, c[0] += q[0] * v, c[1] += q[1] * v, c[2] += (q[2] + h * 0.5f) * v;
            peak = fmaxf(peak, h);
        }
    s->cargo_kg = vol * 1e-6f * g_cargo[s->cargo_type].density;
    s->cargo_level = vol / (cx * cy * BIN_NX * BIN_NY), s->cargo_peak = peak;
    if (vol > 0.0f) s->cargo_com[0] = c[0] / vol, s->cargo_com[1] = c[1] / vol, s->cargo_com[2] = c[2] / vol;
    else s->cargo_type = -1;
}
// the material slides to its angle of repose (the bin tilted: the low side), a few sweeps; over a wall, it spills: the kg
// spilled and where (vehicle cm) into out
static float bin_relax(VState* s, const Mat* R, float spill_at[3]) {
    const VehPart* p = &s->a->parts[s->bin];
    float cx, cy, wall;
    bin_dims(p, &cx, &cy, &wall);
    float tn = tanf(g_cargo[s->cargo_type].repose_deg * (VS_PI / 180.0f));
    Vec g = vv(R->m[2][0], R->m[2][1], R->m[2][2]); // (the world's up in the vehicle: its rotation's third row)
    float gz = fmaxf(g.z, 0.3f), tx = g.x / gz, ty = g.y / gz;   // (the floor's rise per cm along x and y, as gravity sees it)
    float* h = s->bin_h;
    for (int it = 0; it < 6; it++)
        for (int j = 0; j < BIN_NY; j++)
            for (int i = 0; i < BIN_NX; i++) {
                int a = j * BIN_NX + i;
                for (int d = 0; d < 2; d++) {
                    int ni = i + (d == 0), nj = j + (d == 1);
                    if (ni >= BIN_NX || nj >= BIN_NY) continue;
                    int b = nj * BIN_NX + ni;
                    float dist = d == 0 ? cx : cy, rise = d == 0 ? tx * cx : ty * cy;
                    float diff = (h[a] - h[b]) - rise; // (a's surface above b's, as gravity sees them: b's floor higher by rise)
                    float lim = tn * dist;
                    if (fabsf(diff) <= lim) continue;
                    float m = (fabsf(diff) - lim) * 0.25f;
                    if (diff > 0.0f) m = fminf(m, h[a]), h[a] -= m, h[b] += m;
                    else m = fminf(m, h[b]), h[b] -= m, h[a] += m;
                }
            }
    // over the walls: the edge cells above the wall spill (heaped higher than the wall by more than one cell's repose)
    float spilled = 0.0f, sx = 0.0f, sy = 0.0f;
    for (int j = 0; j < BIN_NY; j++)
        for (int i = 0; i < BIN_NX; i++) {
            if (i && j && i < BIN_NX - 1 && j < BIN_NY - 1) continue;
            int a = j * BIN_NX + i;
            float over = h[a] - wall;
            if (over <= 0.0f) continue;
            h[a] = wall;
            float kg = over * cx * cy * 1e-6f * g_cargo[s->cargo_type].density, q[3];
            bin_cell_pos(p, i, j, q);
            spilled += kg, sx += (q[0] + (i == 0 ? -cx : i == BIN_NX - 1 ? cx : 0.0f)) * kg, sy += (q[1] + (j == 0 ? -cy : j == BIN_NY - 1 ? cy : 0.0f)) * kg;
        }
    if (spilled > 0.0f) spill_at[0] = sx / spilled, spill_at[1] = sy / spilled, spill_at[2] = p->pos[2] + wall;
    return spilled;
}

// a heap on the ground: the one of that material near, or a new cone
static void heap_add(World* w, int type, float kg, float x, float y) {
    if (kg <= 0.0f || type < 0) return;
    float z = 0.0f;
    float a[3] = { x, y, 100000.0f }, b[3] = { x, y, -100000.0f };
    float f = g_trace(a, b, 0.0f);
    if (f < 1.0f) z = a[2] + (b[2] - a[2]) * f;
    Heap* hp = NULL;
    for (uint32_t i = 0; i < g_nheap && !hp; i++) {
        Heap* q = &g_heap[i];
        if (q->type != type || !ecs_alive(w, q->e)) continue;
        float vol = q->kg / g_cargo[type].density, tn = tanf(g_cargo[type].repose_deg * (VS_PI / 180.0f));
        float r = cbrtf(3.0f * vol / (VS_PI * tn)) * 100.0f;
        if (hypotf(q->x - x, q->y - y) < r + 60.0f) hp = q;
    }
    if (!hp && g_nheap < 64) {
        Entity e = ecs_create(w, COMP_BIT(COMP_NAME) | COMP_BIT(COMP_TRANSFORM) | COMP_BIT(COMP_STATIC_MESH));
        if (!e) return;
        snprintf(((CName*)ecs_get(w, e, COMP_NAME))->text, RE_NAME_MAX, "Heap_%s", g_cargo[type].name);
        CStaticMesh* m = ecs_get(w, e, COMP_STATIC_MESH);
        m->mesh = SHAPE_CONE, m->roughness = 0.95f, m->cast_shadow = 1, m->uv_scale = 1.0f;
        memcpy(m->base_color, g_cargo[type].color, 12);
        CTransform* t = ecs_get(w, e, COMP_TRANSFORM);
        t->flags = MOBILITY_MOVABLE | TRANSFORM_NO_COLLISION;
        hp = &g_heap[g_nheap++];
        hp->e = e, hp->type = type, hp->kg = 0.0f, hp->x = x, hp->y = y, hp->z = z;
    }
    if (!hp) return;
    hp->x = (hp->x * hp->kg + x * kg) / (hp->kg + kg), hp->y = (hp->y * hp->kg + y * kg) / (hp->kg + kg); // (its center drifts to where it pours)
    hp->kg += kg;
    float vol = hp->kg / g_cargo[type].density, tn = tanf(g_cargo[type].repose_deg * (VS_PI / 180.0f));
    float r = cbrtf(3.0f * vol / (VS_PI * tn)), hh = r * tn; // (m)
    CTransform* t = ecs_get(w, hp->e, COMP_TRANSFORM);
    if (t) {
        t->location[0] = hp->x, t->location[1] = hp->y, t->location[2] = hp->z + hh * 50.0f;
        t->scale[0] = t->scale[1] = 2.0f * r, t->scale[2] = hh;
        ecs_touch(w, hp->e);
    }
    g_bst.heap_kg += kg;
}
uint32_t vehicle_heaps(VehHeap* out, uint32_t cap) {
    uint32_t n = 0;
    for (uint32_t i = 0; i < g_nheap && n < cap; i++) {
        float vol = g_heap[i].kg / g_cargo[g_heap[i].type].density, tn = tanf(g_cargo[g_heap[i].type].repose_deg * (VS_PI / 180.0f));
        float r = cbrtf(3.0f * vol / (VS_PI * tn));
        out[n].e = g_heap[i].e, out[n].type = g_heap[i].type, out[n].kg = g_heap[i].kg, out[n].pos[0] = g_heap[i].x, out[n].pos[1] = g_heap[i].y;
        out[n].pos[2] = g_heap[i].z, out[n].radius_cm = r * 100.0f, out[n].height_cm = r * tn * 100.0f;
        n++;
    }
    return n;
}

// a point (vehicle cm) of s in the world (cm)
static void to_world(const VState* s, const float lp[3], float out[3]) {
    Mat R = qmat(s->q);
    Vec com = vmul(vof(s->a->com), 0.01f);
    Vec q = vadd(s->x, mv(&R, vsub(vmul(vof(lp), 0.01f), com)));
    out[0] = q.x * 100.0f, out[1] = q.y * 100.0f, out[2] = q.z * 100.0f;
}
// a world point (cm) into s's bin: its cell (false: not over its floor, or above its walls by more than reach cm)
static bool bin_cell_at(const VState* s, const float wp[3], float reach, int* ci, int* cj) {
    if (s->bin < 0) return false;
    const VehPart* p = &s->a->parts[s->bin];
    Mat R = qmat(s->q);
    Vec com = vmul(vof(s->a->com), 0.01f);
    Vec d = vsub(vmul(vof(wp), 0.01f), s->x);
    Vec l = vadd(vv(vdot(d, vv(R.m[0][0], R.m[1][0], R.m[2][0])), vdot(d, vv(R.m[0][1], R.m[1][1], R.m[2][1])), vdot(d, vv(R.m[0][2], R.m[1][2], R.m[2][2]))), com);
    float lx = l.x * 100.0f - (p->pos[0] - p->p[0] * 0.5f), ly = l.y * 100.0f - (p->pos[1] - p->p[1] * 0.5f), lz = l.z * 100.0f - p->pos[2];
    if (lx < 0.0f || ly < 0.0f || lx >= p->p[0] || ly >= p->p[1] || lz < -20.0f || lz > p->p[2] + reach) return false;
    float cx, cy, wall;
    bin_dims(p, &cx, &cy, &wall);
    *ci = (int)(lx / cx), *cj = (int)(ly / cy);
    *ci = *ci < 0 ? 0 : *ci >= BIN_NX ? BIN_NX - 1 : *ci, *cj = *cj < 0 ? 0 : *cj >= BIN_NY ? BIN_NY - 1 : *cj;
    return true;
}
// kg poured into s's bin at its cell (i, j): what it took (another material in it, or full: less)
static float bin_pour(VState* s, int type, float kg, int i, int j) {
    if (s->bin < 0 || kg <= 0.0f || type < 0 || type >= CARGO_COUNT) return 0.0f;
    if (s->cargo_type >= 0 && s->cargo_type != type && s->cargo_kg > 0.5f) return 0.0f; // (one material at a time)
    const VehPart* p = &s->a->parts[s->bin];
    if (p->p[3] >= 0.0f && (int)p->p[3] != type) return 0.0f; // (a bin for one material only)
    float cx, cy, wall;
    bin_dims(p, &cx, &cy, &wall);
    float cap = cx * cy * BIN_NX * BIN_NY * wall * 1.1f * 1e-6f * g_cargo[type].density;
    float room = cap - s->cargo_kg;
    float take = fminf(kg, fmaxf(room, 0.0f));
    if (take <= 0.0f) return 0.0f;
    s->cargo_type = type;
    s->bin_h[j * BIN_NX + i] += take / g_cargo[type].density * 1e6f / (cx * cy);
    s->bin_active = 1.0f;
    s->cargo_kg += take; // (bin_sum makes it exact)
    return take;
}

float vehicle_bin_add(World* w, Entity v, int type, float kg, const float at[3]) {
    VState* s = state_of(v);
    if (!s || s->bin < 0) return 0.0f;
    int i = BIN_NX / 2, j = BIN_NY / 2;
    if (at) { // (at a world point over it (up to 10 m above); not over it: nothing. NULL: its middle)
        int ci, cj;
        if (!bin_cell_at(s, at, 1000.0f, &ci, &cj)) return 0.0f;
        i = ci, j = cj;
    }
    (void)w;
    float t = bin_pour(s, type, kg, i, j);
    bin_sum(s);
    return t;
}
bool vehicle_bin_info(World* w, Entity v, VehBinInfo* o) {
    (void)w;
    VState* s = state_of(v);
    if (!s || s->bin < 0 || !o) return false;
    const VehPart* p = &s->a->parts[s->bin];
    float cx, cy, wall;
    bin_dims(p, &cx, &cy, &wall);
    int type = s->cargo_type >= 0 ? s->cargo_type : p->p[3] >= 0.0f ? (int)p->p[3] : 0;
    memset(o, 0, sizeof *o);
    o->kg = s->cargo_kg, o->type = s->cargo_type;
    o->capacity_kg = cx * cy * BIN_NX * BIN_NY * wall * 1.1f * 1e-6f * g_cargo[type].density;
    o->fill = o->capacity_kg > 0.0f ? s->cargo_kg / o->capacity_kg : 0.0f;
    o->level_cm = s->cargo_level, o->peak_cm = s->cargo_peak;
    o->unloading = s->bin_open, o->flow_kgs = s->bin_flow, o->spilled_kg = s->cargo_spilled;
    memcpy(o->com, s->cargo_com, 12);
    return true;
}
bool vehicle_bin_unload(World* w, Entity v, bool open, float rate_kgs) {
    (void)w;
    VState* s = state_of(v);
    if (!s || s->bin < 0) return false;
    s->bin_open = open;
    s->bin_rate = rate_kgs;
    return true;
}
void vehicle_bin_empty(World* w, Entity v) {
    (void)w;
    VState* s = state_of(v);
    if (!s) return;
    memset(s->bin_h, 0, sizeof s->bin_h);
    s->cargo_type = -1, s->bin_active = 1.0f;
    bin_sum(s);
}

// its cargo seen: a box at the mean level, a cone at the peak (made the first time it has some; hidden when empty)
static Entity vis_make(World* w, int shape) {
    Entity e = ecs_create(w, COMP_BIT(COMP_NAME) | COMP_BIT(COMP_TRANSFORM) | COMP_BIT(COMP_STATIC_MESH));
    if (!e) return e;
    snprintf(((CName*)ecs_get(w, e, COMP_NAME))->text, RE_NAME_MAX, "%s", shape == SHAPE_CONE ? "Cargo_Peak" : "Cargo");
    CStaticMesh* m = ecs_get(w, e, COMP_STATIC_MESH);
    m->mesh = (uint32_t)shape, m->roughness = 0.95f, m->cast_shadow = 1, m->uv_scale = 1.0f;
    ((CTransform*)ecs_get(w, e, COMP_TRANSFORM))->flags = MOBILITY_MOVABLE | TRANSFORM_NO_COLLISION;
    return e;
}
static void bin_show(World* w, VState* s) {
    const VehPart* p = &s->a->parts[s->bin];
    bool any = s->cargo_kg > 1.0f && s->cargo_type >= 0;
    if (any && !s->cargo_vis[0]) s->cargo_vis[0] = vis_make(w, SHAPE_CUBE), s->cargo_vis[1] = vis_make(w, SHAPE_CONE);
    const CTransform* vt = ecs_get(w, s->e, COMP_TRANSFORM);
    for (int k = 0; k < 2; k++) {
        Entity e = s->cargo_vis[k];
        CTransform* t = e && ecs_alive(w, e) ? ecs_get(w, e, COMP_TRANSFORM) : NULL;
        CStaticMesh* m = t ? ecs_get(w, e, COMP_STATIC_MESH) : NULL;
        if (!t || !m || !vt) continue;
        float extra = k ? fmaxf(s->cargo_peak - s->cargo_level, 0.0f) : 0.0f;
        bool show = any && (k == 0 ? s->cargo_level > 0.5f : extra > 2.0f);
        t->flags = show ? t->flags & ~TRANSFORM_HIDDEN_GAME : t->flags | TRANSFORM_HIDDEN_GAME;
        if (show) {
            memcpy(m->base_color, g_cargo[s->cargo_type].color, 12);
            float lp[3];
            if (k == 0) {
                lp[0] = p->pos[0], lp[1] = p->pos[1], lp[2] = p->pos[2] + s->cargo_level * 0.5f;
                t->scale[0] = p->p[0] * 0.98f / 100.0f, t->scale[1] = p->p[1] * 0.98f / 100.0f, t->scale[2] = fmaxf(s->cargo_level, 0.5f) / 100.0f;
            } else { // (the peak's cone over the mean level, as wide as its slope makes it)
                int best = 0;
                for (int c = 1; c < BIN_NX * BIN_NY; c++)
                    if (s->bin_h[c] > s->bin_h[best]) best = c;
                bin_cell_pos(p, best % BIN_NX, best / BIN_NX, lp);
                lp[2] += s->cargo_level + extra * 0.5f;
                float r = extra / fmaxf(tanf(g_cargo[s->cargo_type].repose_deg * (VS_PI / 180.0f)), 0.1f);
                t->scale[0] = t->scale[1] = fminf(2.0f * r, fminf(p->p[0], p->p[1])) / 100.0f, t->scale[2] = extra / 100.0f;
            }
            float rows[3][4];
            render_transform_rows(vt, rows);
            for (int c = 0; c < 3; c++) t->location[c] = rows[c][0] * lp[0] + rows[c][1] * lp[1] + rows[c][2] * lp[2] + rows[c][3];
            memcpy(t->rotation, vt->rotation, 12);
        }
        ecs_touch(w, e);
    }
}

// each frame after the vehicles moved: the material slides, spills, flows out
static void bins_update(World* w, float dt) {
    double t0 = re_time_seconds();
    g_bst.bins = 0, g_bst.cargo_kg = 0.0f;
    for (uint32_t i = 0; i < VS.n; i++) {
        VState* s = VS.s[i];
        if (s->bin < 0 || !ecs_alive(w, s->e)) continue;
        g_bst.bins++;
        Mat R = qmat(s->q);
        const VehPart* p = &s->a->parts[s->bin];
        // unloading: from the outlet's corner (the rest slides there), into the bin under it or onto the ground
        s->bin_flow = 0.0f;
        if (s->bin_open && s->cargo_kg > 0.0f && s->cargo_type >= 0) {
            float want = fmaxf(s->bin_rate > 0.0f ? s->bin_rate : p->p[7], 1.0f) * dt;
            float cx, cy, wall;
            bin_dims(p, &cx, &cy, &wall);
            float ol[3] = { p->pos[0] + p->p[4], p->pos[1] + p->p[5], p->pos[2] + p->p[6] }, ow[3];
            to_world(s, ol, ow);
            int oi = (int)((p->p[4] + p->p[0] * 0.5f) / cx), oj = (int)((p->p[5] + p->p[1] * 0.5f) / cy);
            oi = oi < 0 ? 0 : oi >= BIN_NX ? BIN_NX - 1 : oi, oj = oj < 0 ? 0 : oj >= BIN_NY ? BIN_NY - 1 : oj;
            float took = 0.0f, kgcm = cx * cy * 1e-6f * g_cargo[s->cargo_type].density; // (kg a cm of a cell)
            for (int ring = 0; ring < BIN_NX && took < want; ring++) // (the nearest cells first)
                for (int j = 0; j < BIN_NY && took < want; j++)
                    for (int k = 0; k < BIN_NX && took < want; k++) {
                        if ((abs(k - oi) > abs(j - oj) ? abs(k - oi) : abs(j - oj)) != ring) continue;
                        float* h = &s->bin_h[j * BIN_NX + k];
                        float t = fminf(*h * kgcm, want - took);
                        *h -= t / kgcm, took += t;
                    }
            int type = s->cargo_type;
            if (took > 0.0f) {
                float put = 0.0f;
                for (uint32_t q = 0; q < VS.n && put <= 0.0f; q++) { // another vehicle's bin under the outlet
                    VState* o = VS.s[q];
                    int ci, cj;
                    if (o == s || o->bin < 0 || !bin_cell_at(o, ow, 300.0f, &ci, &cj)) continue;
                    put = bin_pour(o, type, took, ci, cj);
                    if (put > 0.0f) bin_sum(o), g_bst.moved_kg += put;
                }
                if (put < took) heap_add(w, type, took - put, ow[0], ow[1]);
                s->bin_flow = took / fmaxf(dt, 1e-4f);
            }
            s->bin_active = 1.0f;
        }
        // the material settles: while it moves or the vehicle tilts
        Vec up = vv(R.m[0][2], R.m[1][2], R.m[2][2]);
        if (s->cargo_type >= 0 && (s->bin_active > 0.0f || up.z < 0.995f)) {
            float sp[3];
            float spilled = bin_relax(s, &R, sp);
            if (spilled > 0.0f) {
                float ww[3];
                to_world(s, sp, ww);
                heap_add(w, s->cargo_type, spilled, ww[0], ww[1]);
                s->cargo_spilled += spilled;
            }
            s->bin_active = fmaxf(s->bin_active - dt, 0.0f);
        }
        bin_sum(s);
        g_bst.cargo_kg += s->cargo_kg;
        bin_show(w, s);
    }
    g_bst.ms = (re_time_seconds() - t0) * 1000.0;
}

// (lote 4 fazenda: S12's sell point, S13's deliveries) a bin's cargo taken out evenly (kg: what it took)
float vehicle_bin_take(World* w, Entity v, float kg) {
    (void)w;
    VState* s = state_of(v);
    if (!s || s->bin < 0 || kg <= 0.0f || s->cargo_kg <= 0.0f) return 0.0f;
    float took = fminf(kg, s->cargo_kg), keep = 1.0f - took / s->cargo_kg;
    for (int i = 0; i < BIN_NX * BIN_NY; i++) s->bin_h[i] *= keep;
    if (keep <= 1e-4f) memset(s->bin_h, 0, sizeof s->bin_h), s->cargo_type = -1;
    s->bin_active = 1.0f;
    bin_sum(s);
    return took;
}
// a heap's material taken (within radius cm of x, y; type -1 any): what it took; an empty heap goes
float vehicle_heap_take(World* w, float x, float y, float radius, int type, float kg) {
    float took = 0.0f;
    for (uint32_t i = 0; i < g_nheap && took < kg; i++) {
        Heap* hp = &g_heap[i];
        if ((type >= 0 && hp->type != type) || !ecs_alive(w, hp->e)) continue;
        float vol = hp->kg / g_cargo[hp->type].density, tn = tanf(g_cargo[hp->type].repose_deg * (VS_PI / 180.0f));
        float r = cbrtf(3.0f * vol / (VS_PI * tn)) * 100.0f;
        if (hypotf(hp->x - x, hp->y - y) > radius + r) continue;
        float t = fminf(kg - took, hp->kg);
        hp->kg -= t, took += t, g_bst.heap_kg -= t;
        if (hp->kg <= 1.0f) {
            ecs_destroy(w, hp->e);
            g_heap[i--] = g_heap[--g_nheap];
            continue;
        }
        vol = hp->kg / g_cargo[hp->type].density;
        float rm = cbrtf(3.0f * vol / (VS_PI * tn)), hh = rm * tn;
        CTransform* tf = ecs_get(w, hp->e, COMP_TRANSFORM);
        if (tf) tf->location[2] = hp->z + hh * 50.0f, tf->scale[0] = tf->scale[1] = 2.0f * rm, tf->scale[2] = hh, ecs_touch(w, hp->e);
    }
    return took;
}
