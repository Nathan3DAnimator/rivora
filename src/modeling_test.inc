// (2026-11-26) --model-test extrude|bool: the suite's model_extrude and model_bool (modeling.c includes it). Numeric
// oracles: volumes worked out by hand, closed meshes (no edge used once), the counts of triangles and PolyGroups.
#include "platform.h"

// A box (corners lo..hi) as the importers hand a mesh: one corner per triangle, outward winding
static bool test_box(ModelMesh* m, const float lo[3], const float hi[3]) {
    static const int f[6][4][3] = { { { 0, 0, 1 }, { 1, 0, 1 }, { 1, 1, 1 }, { 0, 1, 1 } }, { { 0, 0, 0 }, { 0, 1, 0 }, { 1, 1, 0 }, { 1, 0, 0 } },
                                    { { 0, 0, 0 }, { 1, 0, 0 }, { 1, 0, 1 }, { 0, 0, 1 } }, { { 1, 1, 0 }, { 0, 1, 0 }, { 0, 1, 1 }, { 1, 1, 1 } },
                                    { { 1, 0, 0 }, { 1, 1, 0 }, { 1, 1, 1 }, { 1, 0, 1 } }, { { 0, 1, 0 }, { 0, 0, 0 }, { 0, 0, 1 }, { 0, 1, 1 } } };
    GpuVertex v[36];
    uint32_t idx[36];
    memset(v, 0, sizeof v);
    for (int s = 0, n = 0; s < 6; s++) {
        static const int q[6] = { 0, 1, 2, 0, 2, 3 };
        for (int k = 0; k < 6; k++, n++) {
            const int* c = f[s][q[k]];
            for (int a = 0; a < 3; a++) v[n].pos[a] = c[a] ? hi[a] : lo[a];
            v[n].uv[0] = (float)(q[k] == 1 || q[k] == 2), v[n].uv[1] = (float)(q[k] >= 2);
            idx[n] = (uint32_t)n;
        }
    }
    return model_from_vertices(m, v, 36, idx, 36);
}

static bool near_rel(double a, double b, double rel) { return fabs(a - b) <= fabs(b) * rel + 1e-3; }

static int g_mt_fail;
static void mt_check(bool ok, const char* what, double got, double want) {
    printf("[RealEngine] model: %-44s %12.2f (expected %.2f) %s\n", what, got, want, ok ? "ok" : "FAIL");
    if (!ok) g_mt_fail++;
}

// The group the ray from above (down at x, y) meets first
static int top_group(const ModelMesh* m, float x, float y) {
    float ro[3] = { x, y, 10000.0f }, rd[3] = { 0, 0, -1 }, t;
    return model_pick(m, ro, rd, &t);
}
static uint8_t* only(const ModelMesh* m, int g) {
    static uint8_t sel[4096];
    memset(sel, 0, sizeof sel);
    if (g >= 0 && (uint32_t)g < sizeof sel && (uint32_t)g < m->ngroups) sel[g] = 1;
    return sel;
}

static void model_test_extrude(const char* scratch) {
    const float lo[3] = { -50, -50, -50 }, hi[3] = { 50, 50, 50 };
    ModelMesh m;
    mt_check(test_box(&m, lo, hi), "the box made", 1, 1);
    mt_check(m.ngroups == 6, "PolyGroups of a box", m.ngroups, 6);
    mt_check(near_rel(model_volume(&m), 1e6, 1e-6), "box volume (cm3)", model_volume(&m), 1e6);
    // extrude the top 50 cm: 100 x 100 x 50 more, 4 sides (8 triangles), still closed
    double t0 = re_time_seconds();
    bool ok = model_extrude(&m, only(&m, top_group(&m, 0, 0)), 50.0f);
    double ms = (re_time_seconds() - t0) * 1000.0;
    float mn[3], mx[3];
    model_bounds(&m, mn, mx);
    mt_check(ok && near_rel(model_volume(&m), 1.5e6, 1e-6), "extruded volume", model_volume(&m), 1.5e6);
    mt_check(m.nt == 20, "extruded triangles", m.nt, 20);
    mt_check(m.ngroups == 10, "extruded PolyGroups", m.ngroups, 10);
    mt_check(model_open_edges(&m) == 0, "extruded open edges", model_open_edges(&m), 0);
    mt_check(fabsf(mx[2] - 100.0f) < 1e-3f, "extruded top (cm)", mx[2], 100);
    // inset the new top by 10 cm: the volume the same, a ring of 4 quads
    ok = model_inset(&m, only(&m, top_group(&m, 0, 0)), 10.0f, 0.0f);
    mt_check(ok && near_rel(model_volume(&m), 1.5e6, 1e-6), "inset volume", model_volume(&m), 1.5e6);
    mt_check(m.nt == 28 && model_open_edges(&m) == 0, "inset triangles (closed)", m.nt, 28);
    mt_check(model_group_tris(&m, (uint32_t)top_group(&m, 0, 0)) == 2 && top_group(&m, 45, 0) != top_group(&m, 0, 0), "inset: the ring apart", 1, 1);
    model_free(&m);
    // bevel a box's top 10 cm: a frustum 10 high (100 -> 80) over a box 90 high
    test_box(&m, lo, hi);
    ok = model_bevel(&m, only(&m, top_group(&m, 0, 0)), 10.0f);
    double want = 100.0 * 100.0 * 90.0 + 10.0 / 3.0 * (10000.0 + 6400.0 + 8000.0);
    mt_check(ok && near_rel(model_volume(&m), want, 1e-5), "bevel volume", model_volume(&m), want);
    mt_check(model_open_edges(&m) == 0, "bevel open edges", model_open_edges(&m), 0);
    model_free(&m);
    // an edge loop at z = 0: each side's 2 triangles cut in 3, 8 new vertices on the plane
    test_box(&m, lo, hi);
    ok = model_loop_cut(&m, 2, 0.0f);
    uint32_t on = 0;
    for (uint32_t v = 0; v < m.np; v++) on += fabsf(m.p[v][2]) < 1e-4f;
    mt_check(ok && m.nt == 28, "loop cut triangles", m.nt, 28);
    mt_check(on == 8, "loop cut vertices on the plane", on, 8);
    mt_check(near_rel(model_volume(&m), 1e6, 1e-6) && model_open_edges(&m) == 0, "loop cut volume (closed)", model_volume(&m), 1e6);
    mt_check(m.ngroups == 6, "loop cut PolyGroups kept", m.ngroups, 6);
    // merge two faces, delete the top
    uint8_t two[16] = { 0 };
    two[top_group(&m, 0, 0)] = 1;
    float ro[3] = { 0, -1000, 0 }, rd[3] = { 0, 1, 0 }, tt;
    int front = model_pick(&m, ro, rd, &tt);
    if (front >= 0) two[front] = 1;
    ok = model_merge_faces(&m, two);
    mt_check(ok && m.ngroups == 5, "merged PolyGroups", m.ngroups, 5);
    ok = model_delete_faces(&m, only(&m, top_group(&m, 0, 0)));
    mt_check(ok && model_open_edges(&m) == 8 && m.ngroups == 4, "deleted top + front: open edges", model_open_edges(&m), 8);
    model_free(&m);
    // mirror a box at x 0..100 across x = 0: the inner faces gone, 200 x 100 x 100, closed
    const float lo2[3] = { 0, -50, -50 }, hi2[3] = { 100, 50, 50 };
    test_box(&m, lo2, hi2);
    ok = model_mirror(&m, 0);
    model_bounds(&m, mn, mx);
    mt_check(ok && near_rel(model_volume(&m), 2e6, 1e-6), "mirror volume", model_volume(&m), 2e6);
    mt_check(model_open_edges(&m) == 0 && m.nt == 20 && fabsf(mn[0] + 100.0f) < 1e-3f, "mirror closed, 20 triangles", m.nt, 20);
    // saved as the current .rmesh and read back; a v1 file (one corner per triangle) opens too
    char path[1024], p1[1024];
    snprintf(path, sizeof path, "%s/model_test.rmesh", scratch);
    snprintf(p1, sizeof p1, "%s/model_test_v1.rmesh", scratch);
    t0 = re_time_seconds();
    ok = model_save(&m, path);
    double save_ms = (re_time_seconds() - t0) * 1000.0;
    ModelMesh r;
    ok = ok && model_from_file(&r, path);
    mt_check(ok && near_rel(model_volume(&r), 2e6, 1e-5) && r.nt == m.nt, "saved v5 read back (volume)", ok ? model_volume(&r) : 0, 2e6);
    if (ok) model_free(&r);
    FILE* f = re_fopen(p1, "wb");
    bool v1 = f != NULL;
    if (f) {
        GpuVertex v[36];
        uint32_t idx[36];
        memset(v, 0, sizeof v);
        ModelMesh b;
        test_box(&b, lo, hi);
        for (uint32_t t = 0; t < 12 && t < b.nt; t++)
            for (int k = 0; k < 3; k++) memcpy(v[t * 3 + k].pos, b.p[b.t[t][k]], 12), idx[t * 3 + k] = t * 3 + k;
        model_free(&b);
        RMeshHeader h = { RMESH_MAGIC, 1u, 36, 36, { -50, -50, -50 }, { 50, 50, 50 }, 60000.0f, 0 };
        v1 = fwrite(&h, sizeof h, 1, f) == 1 && fwrite(v, sizeof v, 1, f) == 1 && fwrite(idx, sizeof idx, 1, f) == 1;
        fclose(f);
    }
    v1 = v1 && model_from_file(&r, p1);
    mt_check(v1 && near_rel(model_volume(&r), 1e6, 1e-5) && r.ngroups == 6, "a v1 .rmesh opened (volume)", v1 ? model_volume(&r) : 0, 1e6);
    if (v1) model_free(&r);
    model_free(&m);
    // the measure: an extrude over a 51 200 triangle grid (its whole surface lifted)
    memset(&m, 0, sizeof m);
    {
        const uint32_t N = 160;
        GpuVertex* gv = calloc((N + 1) * (N + 1), sizeof(GpuVertex));
        uint32_t* gi = malloc(4u * N * N * 6u);
        if (gv && gi) {
            for (uint32_t y = 0; y <= N; y++)
                for (uint32_t x = 0; x <= N; x++) gv[y * (N + 1) + x].pos[0] = (float)x * 10.0f, gv[y * (N + 1) + x].pos[1] = (float)y * 10.0f;
            uint32_t n = 0;
            for (uint32_t y = 0; y < N; y++)
                for (uint32_t x = 0; x < N; x++) {
                    uint32_t a = y * (N + 1) + x, b = a + 1, c = a + N + 1, d = c + 1;
                    gi[n++] = a, gi[n++] = b, gi[n++] = d, gi[n++] = a, gi[n++] = d, gi[n++] = c;
                }
            model_from_vertices(&m, gv, (N + 1) * (N + 1), gi, n);
            uint8_t all[1] = { 1 };
            t0 = re_time_seconds();
            ok = m.ngroups == 1 && model_extrude(&m, all, 20.0f);
            double big_ms = (re_time_seconds() - t0) * 1000.0;
            mt_check(ok && model_open_edges(&m) == 640 && m.nt == 51200 + 1280, "51 200 tri grid extruded (its border open)", m.nt, 51200 + 1280);
            printf("[RealEngine] model: measure: extrude of a box %.3f ms, of the 51 200 triangle grid %.1f ms (< 16), save %.2f ms\n", ms, big_ms, save_ms);
            if (big_ms > 16.0) printf("[RealEngine] FAIL: model: the big extrude took %.1f ms (16)\n", big_ms), g_mt_fail++;
        }
        free(gv), free(gi);
        model_free(&m);
    }
}

static void rows_of(float r[3][4], float s, float yaw_deg, float tx, float ty, float tz) {
    float c = cosf(yaw_deg * 0.017453292f) * s, sn = sinf(yaw_deg * 0.017453292f) * s;
    float m[3][4] = { { c, -sn, 0, tx }, { sn, c, 0, ty }, { 0, 0, s, tz } };
    memcpy(r, m, sizeof m);
}

static void model_test_bool(void) {
    const float lo[3] = { -50, -50, -50 }, hi[3] = { 50, 50, 50 };
    ModelMesh a, b, o;
    test_box(&a, lo, hi), test_box(&b, lo, hi);
    float ra[3][4], rb[3][4];
    rows_of(ra, 1, 0, 0, 0, 0), rows_of(rb, 1, 0, 50, 50, 50); // (overlap: a 50 cm cube)
    static const char* const nm[3] = { "union", "subtract", "intersect" };
    const double want[3] = { 2e6 - 125000.0, 1e6 - 125000.0, 125000.0 };
    double worst = 0.0;
    for (int op = 0; op < 3; op++) {
        double t0 = re_time_seconds();
        bool ok = model_boolean(&o, &a, ra, &b, rb, op);
        double ms = (re_time_seconds() - t0) * 1000.0;
        worst = fmax(worst, ms);
        char what[64];
        snprintf(what, sizeof what, "%s of two boxes (cm3, %.2f ms)", nm[op], ms);
        mt_check(ok && near_rel(model_volume(&o), want[op], 1e-4), what, ok ? model_volume(&o) : 0, want[op]);
        if (ok) model_free(&o);
    }
    // a box rotated 30 degrees and moved, half as big, cut from A's corner; A moved itself (its own rows)
    rows_of(ra, 1, 0, 1000, 0, 0), rows_of(rb, 0.5f, 30.0f, 1000, 0, 0);
    bool ok = model_boolean(&o, &a, ra, &b, rb, MODEL_BOOL_SUBTRACT);
    mt_check(ok && near_rel(model_volume(&o), 1e6 - 125000.0, 1e-4), "subtract: a hollow (rotated, inside)", ok ? model_volume(&o) : 0, 1e6 - 125000.0);
    if (ok) model_free(&o);
    // a scaled cylinder-like prism: a box scaled 2x through rows cut from A (B larger than A, A gone)
    rows_of(ra, 1, 0, 0, 0, 0), rows_of(rb, 2, 0, 0, 0, 0);
    ok = model_boolean(&o, &a, ra, &b, rb, MODEL_BOOL_SUBTRACT);
    mt_check(!ok || o.nt == 0, "subtract by a larger box: nothing left", ok ? o.nt : 0, 0);
    if (ok) model_free(&o);
    ok = model_boolean(&o, &a, ra, &b, rb, MODEL_BOOL_INTERSECT);
    mt_check(ok && near_rel(model_volume(&o), 1e6, 1e-4), "intersect with a larger box: A", ok ? model_volume(&o) : 0, 1e6);
    if (ok) model_free(&o);
    // (2026-11-26, regression) Cube picked, then Shift+click on Cube2, Subtract: Cube minus Cube2, Cube kept, Cube2 used up
    // (it was the other way: the last picked, the primary, was modeled and the first one cut it and was deleted)
    {
        const uint32_t cube = 11u, cube2 = 22u, picked[2] = { cube, cube2 };
        uint32_t ka, kb;
        model_bool_roles(picked, 2, &ka, &kb);
        mt_check(ka == cube && kb == cube2, "roles: the first picked is kept (A), the second cuts (B)", ka, cube);
        const ModelMesh* mesh_of[2] = { &a, &a };
        float r_cube[3][4], r_cube2[3][4];
        rows_of(r_cube, 1, 0, 0, 0, 0), rows_of(r_cube2, 0.5f, 0, 50, 0, 0); // (Cube2: half as big, on Cube's +X face)
        const float(*rows_of_id[2])[4] = { r_cube, r_cube2 };
        int ia = ka == cube ? 0 : 1, ib = kb == cube ? 0 : 1;
        ok = ka && kb && model_boolean(&o, mesh_of[ia], rows_of_id[ia], mesh_of[ib], rows_of_id[ib], MODEL_BOOL_SUBTRACT);
        // Cube (1e6) minus the half of Cube2 inside it (50 x 50 x 25 cm): 937500; Cube2 minus Cube would be 62500
        mt_check(ok && near_rel(model_volume(&o), 1e6 - 62500.0, 1e-4), "Cube, Shift+Cube2, Subtract: Cube minus Cube2", ok ? model_volume(&o) : 0, 1e6 - 62500.0);
        if (ok) model_free(&o);
    }
    printf("[RealEngine] model: measure: a boolean of two boxes, the slowest %.3f ms\n", worst);
    model_free(&a), model_free(&b);
}

bool model_selftest(const char* which, const char* scratch) {
    g_mt_fail = 0;
    re_make_dirs(scratch);
    if (!strcmp(which, "extrude")) model_test_extrude(scratch);
    else if (!strcmp(which, "bool")) model_test_bool();
    else {
        printf("[RealEngine] FAIL: model: unknown test %s (extrude, bool)\n", which);
        return false;
    }
    printf("[RealEngine] model %s: %s (%d failures)\n", which, g_mt_fail ? "FAILED" : "PASSED", g_mt_fail);
    return g_mt_fail == 0;
}
