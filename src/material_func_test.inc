// (2026-11-26, Q23-5) Included by material.c after material_texset_test.inc: --mat-function-test (ctest mat_function).
// The oracle: a material calling a Material Function bakes to the very bytes of the same nodes put there by hand.
//  - F (MF_TestTint.rmatfunc): Mix Multiply (Factor = its input Amount, A = its input Color, B = a tint) -> its output.
//  - A calls F (a Noise into Color, a Value 0.7 into Amount) -> Base Color; B is that graph made by hand: the same pixels.
//  - C calls F with Amount unlinked (0.3 on the node) against D by hand (a Value 0.3): the same pixels.
//  - The .rmatfunc reads back (its format, its inputs' names and order); a missing function is an error, not a crash.
//  - A material without a function bakes as before (its compiled graph untouched by the expansion: the same bytes twice).

static Material* mf_new(const char* name, const char* ext, int* bsdf) {
    char path[MAT_PATH * 2];
    snprintf(path, sizeof path, "%s\\%s.%s", mat_root(), name, ext);
    remove(path);
    Material* m = mat_create(path, false, NULL);
    if (!m || !m->graph) return NULL;
    m->resolution = 256;
    *bsdf = -1;
    for (int i = 0; i < m->graph->node_count; i++)
        if (m->graph->nodes[i].type == NODE_BSDF_PRINCIPLED) *bsdf = i;
    return m;
}
static int mf_mix(MatGraph* g, float x) { // Mix, Color, Multiply, B the tint
    int k = mat_graph_add(g, NODE_MIX, x, 0);
    g->nodes[k].prop[1] = 2; // (Multiplicar)
    g->nodes[k].in[6][0] = 0.9f, g->nodes[k].in[6][1] = 0.4f, g->nodes[k].in[6][2] = 0.2f;
    return k;
}
static bool mf_bake(Material* m, uint8_t* out) {
    mat_mark_dirty(m);
    mat_update(M.vk, VK_NULL_HANDLE);
    uint32_t idx = 0;
    while (idx < M.n && M.mats[idx] != m) idx++;
    if (idx >= M.n || !M.comp[idx].valid || !M.comp[idx].v.tex[0]) {
        printf("[RealEngine] mat function: %s not baked (%s)\n", m->name, m->error);
        return false;
    }
    return lp_read(M.comp[idx].v.tex[0], out, 256u * 256u * 4u);
}
static int mf_diff(const uint8_t* a, const uint8_t* b, double* mean) {
    int mx = 0;
    double s = 0;
    for (size_t i = 0; i < 256u * 256u * 4u; i++) {
        int d = abs((int)a[i] - (int)b[i]);
        mx = d > mx ? d : mx, s += d;
    }
    *mean = s / (256.0 * 256.0 * 4.0);
    return mx;
}

bool mat_function_selftest(void) {
    bool ok = true;
#define MFAIL(...) do { printf("[RealEngine] FAIL: mat function: " __VA_ARGS__); printf("\n"); ok = false; } while (0)
    int fb;
    Material* f = mf_new("MF_TestTint", "rmatfunc", &fb);
    if (!f) return printf("[RealEngine] FAIL: mat function: the function not made\n"), false;
    f->function = true;
    MatGraph* fg = f->graph;
    fg->node_count = fg->link_count = 0; // (a function: its own inputs and outputs only)
    int ic = mat_graph_add(fg, NODE_FUNC_INPUT, -400, 0), ia = mat_graph_add(fg, NODE_FUNC_INPUT, -400, 200);
    snprintf(fg->nodes[ic].label, sizeof fg->nodes[ic].label, "Color");
    fg->nodes[ic].prop[0] = 2, fg->nodes[ic].prop[1] = 0;
    snprintf(fg->nodes[ia].label, sizeof fg->nodes[ia].label, "Amount");
    fg->nodes[ia].prop[0] = 0, fg->nodes[ia].prop[1] = 1, fg->nodes[ia].in[0][0] = 0.5f;
    int fm = mf_mix(fg, -100);
    int fo = mat_graph_add(fg, NODE_FUNC_OUTPUT, 200, 0);
    snprintf(fg->nodes[fo].label, sizeof fg->nodes[fo].label, "Result");
    fg->nodes[fo].prop[0] = 0;
    mat_graph_link(fg, ic, 0, fm, 5), mat_graph_link(fg, ia, 0, fm, 0), mat_graph_link(fg, fm, 2, fo, 0);
    if (!mat_save(f)) MFAIL("the .rmatfunc not saved");
    char fvp[MAT_PATH + 16];
    mat_vpath(f, fvp, sizeof fvp);
    { // the file: its format, its inputs read back by name and order
        FILE* fp = re_fopen(f->path, "rb");
        char buf[512] = { 0 };
        if (fp) fread(buf, 1, sizeof buf - 1, fp), fclose(fp);
        if (!strstr(buf, "RealEngine Material Function")) MFAIL("the file's format: %.60s", buf);
        char names[MAT_FUNC_MAX_IO][MAT_NAME] = { { 0 } };
        int types[MAT_FUNC_MAX_IO] = { 0 };
        int ni = mat_function_io(fvp, false, names, types, NULL, MAT_FUNC_MAX_IO), no = mat_function_io(fvp, true, NULL, NULL, NULL, MAT_FUNC_MAX_IO);
        printf("[RealEngine] mat function: %s: %d inputs (%s %d, %s %d), %d output\n", fvp, ni, names[0], types[0], names[1], types[1], no);
        if (ni != 2 || no != 1 || strcmp(names[0], "Color") || strcmp(names[1], "Amount") || types[0] != 2 || types[1] != 0) MFAIL("its inputs and outputs");
    }
    static uint8_t pa[256 * 256 * 4], pb[256 * 256 * 4];
    for (int c = 0; c < 2; c++) { // 0: Amount linked (a Value 0.7); 1: unlinked (0.3 on the call)
        int ab, bb;
        Material* a = mf_new(c ? "M_FuncTestC" : "M_FuncTestA", "rmat", &ab);
        Material* b = mf_new(c ? "M_FuncTestD" : "M_FuncTestB", "rmat", &bb);
        if (!a || !b || ab < 0 || bb < 0) {
            MFAIL("the materials");
            break;
        }
        float amount = c ? 0.3f : 0.7f;
        MatGraph* g = a->graph;
        int n = mat_graph_add(g, NODE_TEX_NOISE, -700, 0), call = mat_graph_add(g, NODE_MAT_FUNCTION, -350, 0);
        snprintf(g->nodes[call].image, sizeof g->nodes[call].image, "%s", fvp);
        mat_graph_link(g, n, 1, call, 0);
        if (!c) {
            int v = mat_graph_add(g, NODE_VALUE, -700, 300);
            g->nodes[v].value[0] = amount;
            mat_graph_link(g, v, 0, call, 1);
        } else g->nodes[call].in[1][0] = amount;
        mat_graph_link(g, call, 0, ab, 0);
        g = b->graph; // by hand
        int n2 = mat_graph_add(g, NODE_TEX_NOISE, -700, 0), v2 = mat_graph_add(g, NODE_VALUE, -700, 300), m2 = mf_mix(g, -350);
        g->nodes[v2].value[0] = amount;
        mat_graph_link(g, n2, 1, m2, 5), mat_graph_link(g, v2, 0, m2, 0), mat_graph_link(g, m2, 2, bb, 0);
        double t0 = re_time_seconds();
        bool ba = mf_bake(a, pa);
        double ms = (re_time_seconds() - t0) * 1000.0;
        bool bbk = mf_bake(b, pb);
        double mean = 0;
        int mx = ba && bbk ? mf_diff(pa, pb, &mean) : 255;
        int lit = 0;
        for (size_t i = 0; i < 256u * 256u; i++) lit += pa[i * 4] != pa[0];
        printf("[RealEngine] mat function: %s (Amount %s %.1f) vs the same nodes by hand: max diff %d, mean %.4f; %u instructions vs %u; "
               "baked in %.1f ms; %d pixels unlike the first (a pattern)\n",
               a->name, c ? "unlinked" : "linked", amount, mx, mean, a->ninstr, b->ninstr, ms, lit);
        if (!ba || !bbk || mx != 0 || lit < 1000) MFAIL("%s differs from the graph by hand (max %d)", a->name, mx);
        if (mat_graph_has_functions(&(MatGraph){ 0 }) || !mat_graph_has_functions(a->graph)) MFAIL("the call is no longer in the material's own graph");
        remove(a->path), remove(b->path);
    }
    { // a missing function: an error, the material not baked, no crash
        int eb;
        Material* e = mf_new("M_FuncTestMissing", "rmat", &eb);
        if (e) {
            int call = mat_graph_add(e->graph, NODE_MAT_FUNCTION, -350, 0);
            snprintf(e->graph->nodes[call].image, sizeof e->graph->nodes[call].image, "/Content/NoSuchFunction.rmatfunc");
            mat_graph_link(e->graph, call, 0, eb, 0);
            static MatGraph x;
            char err[160] = { 0 };
            bool exp = mat_graph_expand(e->graph, &x, err, sizeof err);
            printf("[RealEngine] mat function: a missing function: %s (%s)\n", exp ? "EXPANDED" : "an error", err);
            if (exp || !strstr(err, "not found")) MFAIL("a missing function");
            remove(e->path);
        }
    }
    { // a material without functions: the same bytes baked twice (nothing new on its path)
        int pb0;
        Material* p = mf_new("M_FuncTestPlain", "rmat", &pb0);
        if (p) {
            int n = mat_graph_add(p->graph, NODE_TEX_NOISE, -500, 0);
            mat_graph_link(p->graph, n, 1, pb0, 0);
            bool b1 = mf_bake(p, pa), b2 = mf_bake(p, pb);
            double mean;
            int mx = b1 && b2 ? mf_diff(pa, pb, &mean) : 255;
            printf("[RealEngine] mat function: a material without functions baked twice: max diff %d\n", mx);
            if (mx) MFAIL("a plain material");
            remove(p->path);
        }
    }
    remove(f->path);
    printf("[RealEngine] mat function: %s\n", ok ? "ok" : "FAILED");
#undef MFAIL
    return ok;
}
