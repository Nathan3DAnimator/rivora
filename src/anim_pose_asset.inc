// (Q23-11) Pose Assets (anim.h): a skeleton's named poses (.rpose), made from a sequence's frames, put on a pose by the
// Anim Graph's Pose Asset node; and the test of the curves, the additive's base pose, the Pose Assets and the montage
// sections (--anim-curves-test). Included by anim.c (its quaternions, files, sampling).

#define POSE_MAX_POSES 64
typedef struct PoseAsset {
    char name[ANIM_NAME], path[512], skeleton[ANIM_NAME];
    uint32_t nposes, nbones;
    char pose_name[POSE_MAX_POSES][ANIM_NAME];
    char (*bone)[ANIM_NAME];  // nbones names (allocated with the asset's frames, pa_load)
    AnimXf* xf;               // nposes x nbones local transforms
    const void* map_for;      // (the run's: the mesh idx is for)
    AnimBoneId* idx;          // nbones (made with it: a worker only reads / rewrites the same values)
} PoseAsset;
static void pa_free(PoseAsset* p) {
    if (p) free(p->xf), free(p->bone), free(p->idx), free(p);
}
static PoseAsset* g_poses[64];
static uint32_t g_nposes_assets;

static void pa_scan_entry(void* user, const ReDirEntry* e);
static PoseAsset* pa_load(const char* path) {
    for (uint32_t i = 0; i < g_nposes_assets; i++)
        if (!strcmp(g_poses[i]->path, path)) return g_poses[i];
    if (g_nposes_assets >= 64) return NULL;
    size_t len;
    char* t = read_text(path, &len);
    if (!t) return NULL;
    JsonDoc doc;
    char err[160];
    PoseAsset* p = NULL;
    if (json_parse(t, len, &doc, err, sizeof err)) {
        const JsonValue* bones = json_get(&doc.root, "bones");
        const JsonValue* poses = json_get(&doc.root, "poses");
        uint32_t nb = (uint32_t)json_len(bones), np = (uint32_t)json_len(poses);
        if (nb > ANIM_BONE_LIMIT) nb = 0; // (over the limit: refused, a pose asset of no bones; never a silent cut)
        if (np > POSE_MAX_POSES) np = POSE_MAX_POSES;
        p = calloc(1, sizeof *p);
        if (p) {
            p->xf = calloc((size_t)(np ? np : 1) * (nb ? nb : 1), sizeof(AnimXf));
            p->bone = calloc(nb ? nb : 1u, ANIM_NAME);
            p->idx = calloc(nb ? nb : 1u, sizeof(AnimBoneId));
        }
        if (p && p->xf && p->bone && p->idx) {
            snprintf(p->path, sizeof p->path, "%s", path);
            name_of(path, p->name);
            snprintf(p->skeleton, sizeof p->skeleton, "%s", json_get_str(&doc.root, "skeleton", ""));
            p->nbones = nb, p->nposes = np;
            for (uint32_t b = 0; b < nb; b++) snprintf(p->bone[b], ANIM_NAME, "%s", json_str(json_at(bones, b), ""));
            for (uint32_t k = 0; k < np; k++) {
                const JsonValue* o = json_at(poses, k);
                snprintf(p->pose_name[k], ANIM_NAME, "%s", json_get_str(o, "name", "Pose"));
                const JsonValue* q = json_get(o, "q");
                const JsonValue* tt = json_get(o, "t");
                for (uint32_t b = 0; b < nb; b++) {
                    AnimXf* x = &p->xf[(size_t)k * nb + b];
                    for (int c = 0; c < 4; c++) x->q[c] = (float)json_num(json_at(q, (size_t)b * 4 + c), c == 3 ? 1.0 : 0.0);
                    for (int c = 0; c < 3; c++) x->t[c] = (float)json_num(json_at(tt, (size_t)b * 3 + c), 0.0), x->s[c] = 1.0f;
                    q_norm(x->q);
                }
            }
            g_poses[g_nposes_assets++] = p;
        } else if (p)
            pa_free(p), p = NULL;
        json_free(&doc);
    }
    free(t);
    return p;
}
static void pa_scan_dir(const char* dir) { re_dir_walk(dir, pa_scan_entry, (void*)dir); }
static void pa_scan_entry(void* user, const ReDirEntry* e) {
    char path[800];
    snprintf(path, sizeof path, "%s/%s", (const char*)user, e->name);
    if (e->is_dir) {
        char* sub = malloc(800);
        if (sub) snprintf(sub, 800, "%s", path), pa_scan_dir(sub), free(sub);
        return;
    }
    const char* dot = strrchr(e->name, '.');
    if (dot && !strcmp(dot, ".rpose")) pa_load(path);
}
static PoseAsset* pa_find(const char* name) {
    static bool scanned;
    for (int pass = 0; pass < 2; pass++) {
        for (uint32_t i = 0; i < g_nposes_assets; i++)
            if (!_stricmp(g_poses[i]->name, name)) return g_poses[i];
        if (scanned || pass) break;
        scanned = true, pa_scan_dir(A.root); // (once: the Content's; a new one is loaded as it's made)
    }
    return NULL;
}

bool anim_pose_asset_create(const AnimSeq* s, const SkelMesh* m, const char* disk_path, uint32_t max_poses) {
    if (!s || !m || !s->nframes) return false;
    uint32_t np = s->nframes < max_poses ? s->nframes : max_poses;
    if (np > POSE_MAX_POSES) np = POSE_MAX_POSES;
    if (!np) np = 1;
    size_t pose_mark = anim_scratch_mark(); // (the sampled pose: scratch, released before the file is written)
    AnimXf* pose = anim_scratch_pose(m->nbones);
    if (!pose) return false;
    JsonWriter w;
    jw_init(&w);
    jw_obj_begin(&w);
    jw_kint(&w, "version", 1);
    jw_kstr(&w, "skeleton", m->name);
    jw_key(&w, "bones");
    jw_arr_begin(&w);
    for (uint32_t b = 0; b < m->nbones; b++) jw_str(&w, m->bones[b].name);
    jw_arr_end(&w);
    jw_key(&w, "poses");
    jw_arr_begin(&w);
    for (uint32_t k = 0; k < np; k++) {
        uint32_t f = np > 1 ? (uint32_t)((uint64_t)(s->nframes - 1) * k / (np - 1)) : 0;
        anim_sample(s, m, s->fps > 0.0f ? (float)f / s->fps : 0.0f, pose);
        char nm[32];
        snprintf(nm, sizeof nm, "Pose_%u", k);
        jw_obj_begin(&w);
        jw_kstr(&w, "name", nm);
        jw_key(&w, "q");
        jw_arr_begin(&w);
        for (uint32_t b = 0; b < m->nbones; b++)
            for (int c = 0; c < 4; c++) jw_float(&w, roundf(pose[b].q[c] * 1e5f) / 1e5f);
        jw_arr_end(&w);
        jw_key(&w, "t");
        jw_arr_begin(&w);
        for (uint32_t b = 0; b < m->nbones; b++)
            for (int c = 0; c < 3; c++) jw_float(&w, roundf(pose[b].t[c] * 100.0f) / 100.0f);
        jw_arr_end(&w);
        jw_obj_end(&w);
    }
    jw_arr_end(&w);
    jw_obj_end(&w);
    anim_scratch_release(pose_mark);
    bool ok = write_text(disk_path, &w);
    jw_free(&w);
    if (ok) {
        for (uint32_t i = 0; i < g_nposes_assets; i++) // (made again: the loaded one replaced)
            if (!strcmp(g_poses[i]->path, disk_path)) {
                pa_free(g_poses[i]);
                g_poses[i] = g_poses[--g_nposes_assets];
                break;
            }
        ok = pa_load(disk_path) != NULL;
    }
    return ok;
}

bool anim_pose_asset_apply(const char* asset, const char* pose, int pose_index, const SkelMesh* m, float weight, AnimXf* out) {
    PoseAsset* p = asset && asset[0] ? pa_find(asset) : NULL;
    if (!p || !m || !p->nposes) return false;
    int k = pose_index;
    if (pose && pose[0]) {
        k = -1;
        for (uint32_t i = 0; i < p->nposes && k < 0; i++)
            if (!_stricmp(p->pose_name[i], pose)) k = (int)i;
    }
    if (k < 0 || (uint32_t)k >= p->nposes) return false;
    if (p->map_for != m) { // (its bones in this mesh: a worker writes the same values as any other)
        for (uint32_t b = 0; b < p->nbones; b++) {
            p->idx[b] = -1;
            for (uint32_t j = 0; j < m->nbones && p->idx[b] < 0; j++)
                if (!strcmp(m->bones[j].name, p->bone[b])) p->idx[b] = (AnimBoneId)j;
        }
        p->map_for = m;
    }
    float id[4] = { 0, 0, 0, 1 };
    for (uint32_t b = 0; b < p->nbones; b++) {
        int j = p->idx[b];
        if (j < 0) continue;
        const AnimXf* x = &p->xf[(size_t)k * p->nbones + b];
        const AnimXf* bind = &m->bones[j].bind;
        // its turn from the bind, in the bone's own frame (conj(bind) x pose), weighted, after the input's
        float cb[4] = { -bind->q[0], -bind->q[1], -bind->q[2], bind->q[3] }, d[4], dw[4], r[4];
        q_mul(cb, x->q, d);
        q_nlerp(id, d, weight, dw);
        q_mul(out[j].q, dw, r);
        q_norm(r);
        memcpy(out[j].q, r, 16);
        for (int c = 0; c < 3; c++) out[j].t[c] += (x->t[c] - bind->t[c]) * weight;
    }
    return true;
}

uint32_t anim_pose_asset_poses(const char* asset, char (*names)[ANIM_NAME], uint32_t cap) {
    PoseAsset* p = asset && asset[0] ? pa_find(asset) : NULL;
    uint32_t n = 0;
    for (uint32_t i = 0; p && i < p->nposes && n < cap; i++) snprintf(names[n++], ANIM_NAME, "%s", p->pose_name[i]);
    return n;
}

// --- The test ---
static float pa_angle(const float a[4], const float b[4]) {
    float d = fabsf(a[0] * b[0] + a[1] * b[1] + a[2] * b[2] + a[3] * b[3]);
    return 2.0f * acosf(fminf(d, 1.0f)) * 57.29578f;
}

bool anim_curves_selftest(void) {
    bool ok = true;
    const SkelMesh* m = anim_mesh_name("SK_Mannequin");
    AnimSeq* walk = anim_seq_name("MM_Walk");
    AnimSeq* run = anim_seq_name("MM_Run");
    if (!m || !walk || !run) return printf("[RealEngine] FAIL: anim_curves: no Mannequin walk and run\n"), false;
    // 1. curves of no morph target carried with the poses: walk's "Stride" 0 -> 1, run's 1 -> 2; their 30 % blend
    float kt[2] = { 0.0f, walk->length }, kv[2] = { 0.0f, 1.0f }, rt[2] = { 0.0f, run->length }, rv[2] = { 1.0f, 2.0f };
    anim_curve_set(walk, "Stride", kt, kv, 2), anim_curve_set(run, "Stride", rt, rv, 2);
    walk->curve_map_for = run->curve_map_for = NULL; // (their curves' slots read again)
    int g = gcurve_index("Stride", false), slot = GCURVE_FIRST + g;
    AnimXf* P = malloc(sizeof(AnimXf) * m->nbones * 10u); // (the test's poses: heap; 10 of them, carved per part)
    if (!P) return false;
    AnimXf *a = P, *b = P + m->nbones, *o = P + 2u * m->nbones;
    t_npc = 0;
    anim_sample(walk, m, 0.5f * walk->length, a);
    anim_sample(run, m, 0.5f * run->length, b);
    anim_blend(a, b, 0.3f, m->nbones, o);
    const PoseCurves* pc = pc_find(o, false);
    float got = pc && g >= 0 && (pc->set >> slot & 1u) ? pc->w[slot] : -1.0f, want = 0.5f * 0.7f + 1.5f * 0.3f;
    printf("[RealEngine] anim_curves: a curve blended with its poses %.4f (%.4f expected)\n", got, want);
    if (fabsf(got - want) > 1e-3f) printf("[RealEngine] FAIL: anim_curves: the curve wasn't carried with the blend\n"), ok = false;
    t_npc = 0;
    // 2. an additive on a chosen base pose: run's change from walk's frame at 0.3 s, put on the bind pose, alpha 1 and 0.5
    {
        AnimXf *base = P + 3u * m->nbones, *ref = P + 4u * m->nbones, *add = P + 5u * m->nbones, *half = P + 6u * m->nbones;
        for (uint32_t i = 0; i < m->nbones; i++) base[i] = half[i] = m->bones[i].bind;
        anim_sample(walk, m, 0.3f, ref);
        anim_sample(run, m, 0.4f, add);
        anim_apply_additive(ref, add, 1.0f, m->nbones, base);
        anim_apply_additive(ref, add, 0.5f, m->nbones, half);
        float e_full = 0.0f, e_half = 0.0f;
        for (uint32_t i = 0; i < m->nbones; i++) { // full: bind x (add x conj(ref)); half: half the angle of it
            float inv[4] = { -ref[i].q[0], -ref[i].q[1], -ref[i].q[2], ref[i].q[3] }, d[4], w[4];
            q_mul(add[i].q, inv, d);
            q_mul(d, m->bones[i].bind.q, w);
            e_full = fmaxf(e_full, pa_angle(w, base[i].q));
            float id[4] = { 0, 0, 0, 1 };
            e_half = fmaxf(e_half, fabsf(pa_angle(id, d) * 0.5f - pa_angle(m->bones[i].bind.q, half[i].q)));
        }
        printf("[RealEngine] anim_curves: the additive on a chosen base pose %.4f deg off whole, %.4f at half\n", e_full, e_half);
        if (e_full > 0.05f || e_half > 0.5f) printf("[RealEngine] FAIL: anim_curves: the additive's base pose misread\n"), ok = false;
    }
    // 3. a Pose Asset from the run (8 poses): its pose 3 at weight 1 is that frame's turn from the bind; at 0.5 half
    {
        char path[800];
        snprintf(path, sizeof path, "%s/PA_RunTest.rpose", A.root);
        bool made = anim_pose_asset_create(run, m, path, 8);
        static char names[POSE_MAX_POSES][ANIM_NAME];
        uint32_t np = anim_pose_asset_poses("PA_RunTest", names, POSE_MAX_POSES);
        AnimXf *full = P + 7u * m->nbones, *half = P + 8u * m->nbones, *frame = P + 9u * m->nbones;
        for (uint32_t i = 0; i < m->nbones; i++) full[i] = half[i] = m->bones[i].bind;
        bool ap = anim_pose_asset_apply("PA_RunTest", "Pose_3", -1, m, 1.0f, full) && anim_pose_asset_apply("PA_RunTest", NULL, 3, m, 0.5f, half);
        uint32_t f = (uint32_t)((uint64_t)(run->nframes - 1) * 3 / 7);
        anim_sample(run, m, (float)f / run->fps, frame);
        float e1 = 0.0f, e2 = 0.0f;
        for (uint32_t i = 0; i < m->nbones; i++) {
            e1 = fmaxf(e1, pa_angle(frame[i].q, full[i].q));
            e2 = fmaxf(e2, fabsf(pa_angle(m->bones[i].bind.q, frame[i].q) * 0.5f - pa_angle(m->bones[i].bind.q, half[i].q)));
        }
        printf("[RealEngine] anim_curves: Pose Asset made %d, %u poses; a pose whole %.4f deg off its frame, at half weight %.4f\n", made, np, e1, e2);
        if (!made || np != 8 || !ap) printf("[RealEngine] FAIL: anim_curves: the Pose Asset wasn't made or found\n"), ok = false;
        if (e1 > 0.05f || e2 > 0.5f) printf("[RealEngine] FAIL: anim_curves: the Pose Asset's pose is off\n"), ok = false;
    }
    // 4. the montage sections stepped: A 0-0.3, B 0.3-0.6, C 0.6-0.9 (clip 0.9 s); B loops on itself; Set Next B -> C
    //    leaves the loop; C ends the montage (End)
    {
        static AnimMontage mo;
        memset(&mo, 0, sizeof mo);
        mo.nsections = 3;
        const char* nm[3] = { "A", "B", "C" };
        for (int i = 0; i < 3; i++) snprintf(mo.sections[i].name, ANIM_NAME, "%s", nm[i]), mo.sections[i].start = 0.3f * (float)i;
        snprintf(mo.sections[1].next, ANIM_NAME, "B"), snprintf(mo.sections[2].next, ANIM_NAME, "End");
        int8_t nx[8];
        memset(nx, -2, sizeof nx);
        float t = 0.0f, cut, res, len = 0.9f;
        int jumps = 0, loops_ok = 1;
        for (int i = 0; i < 40; i++) { // 2 s at 20 Hz: A then B looping
            t = anim_montage_advance(&mo, nx, len, t, 0.05f, &cut, &res);
            if (cut >= 0.0f) jumps++, loops_ok &= fabsf(cut - 0.6f) < 1e-4f && fabsf(res - 0.3f) < 1e-4f;
        }
        bool in_b = t >= 0.3f && t < 0.6f;
        nx[1] = 2; // Set Next Section (B, C)
        float t_c = -1.0f;
        for (int i = 0; i < 20 && t_c < 0.0f; i++) {
            float before = t;
            t = anim_montage_advance(&mo, nx, len, t, 0.05f, &cut, &res);
            if (before < 0.6f && t >= 0.6f) t_c = t;
        }
        float held = t;
        for (int i = 0; i < 10; i++) held = anim_montage_advance(&mo, nx, len, held, 0.05f, &cut, &res);
        printf("[RealEngine] anim_curves: sections: B looped %d times (the jump 0.6 -> 0.3: %d), in B after 2 s %d; Set Next B -> C: into C at %.2f s; "
               "C's End holds at %.2f\n", jumps, loops_ok, in_b, t_c, held);
        if (jumps < 4 || !loops_ok || !in_b) printf("[RealEngine] FAIL: anim_curves: the section's loop link didn't hold\n"), ok = false;
        if (t_c < 0.6f || t_c > 0.66f) printf("[RealEngine] FAIL: anim_curves: Set Next Section didn't lead into C\n"), ok = false;
        if (fabsf(held - 0.9f) > 1e-4f) printf("[RealEngine] FAIL: anim_curves: the End link didn't hold the montage at its end\n"), ok = false;
    }
    free(P);
    if (ok) printf("[RealEngine] anim_curves: ok\n");
    return ok;
}
