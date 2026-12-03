// (Q23-7) Bone keys (anim.h AnimBoneKey): a layer of turns keyed on a sequence's bones, the animation editor's pose
// editing. Included by anim.c (its quaternions, its sampling, its save and load).

static int bk_cmp_time(const void* a, const void* b) {
    float d = ((const AnimBoneKey*)a)->time - ((const AnimBoneKey*)b)->time;
    return d < 0.0f ? -1 : d > 0.0f ? 1 : 0;
}

bool anim_bone_key_set(AnimSeq* s, const char* bone, float t, const float q[4]) {
    if (!s || !bone || !bone[0]) return false;
    float half = s->fps > 0.0f ? 0.5f / s->fps : 0.01f;
    for (uint32_t i = 0; i < s->nbkeys; i++)
        if (!strcmp(s->bkeys[i].bone, bone) && fabsf(s->bkeys[i].time - t) <= half) {
            memcpy(s->bkeys[i].q, q, 16), q_norm(s->bkeys[i].q);
            s->dirty = true;
            return true;
        }
    if (s->nbkeys >= ANIM_MAX_BONE_KEYS) return false;
    if (!s->bkeys && !(s->bkeys = calloc(ANIM_MAX_BONE_KEYS, sizeof(AnimBoneKey)))) return false; // (an asset's, once)
    AnimBoneKey* k = &s->bkeys[s->nbkeys++];
    memset(k, 0, sizeof *k);
    snprintf(k->bone, ANIM_NAME, "%s", bone);
    k->time = fminf(fmaxf(t, 0.0f), s->length), k->idx = -1;
    memcpy(k->q, q, 16), q_norm(k->q);
    qsort(s->bkeys, s->nbkeys, sizeof(AnimBoneKey), bk_cmp_time);
    s->bk_map_for = NULL, s->dirty = true;
    return true;
}

bool anim_bone_key_remove(AnimSeq* s, uint32_t i) {
    if (!s || i >= s->nbkeys) return false;
    memmove(&s->bkeys[i], &s->bkeys[i + 1], sizeof(AnimBoneKey) * (s->nbkeys - i - 1));
    s->nbkeys--, s->bk_map_for = NULL, s->dirty = true;
    return true;
}

// the turn of the keys of one bone (by name, or by index with name NULL) at t: between its two keys around t
// (eased: smoothstep), held before the first and after the last
static bool bk_offset(const AnimSeq* s, const char* name, int idx, float t, float q[4]) {
    const AnimBoneKey *a = NULL, *b = NULL;
    for (uint32_t i = 0; i < s->nbkeys; i++) {
        const AnimBoneKey* k = &s->bkeys[i];
        if (name ? strcmp(k->bone, name) : k->idx != idx) continue;
        if (k->time <= t) a = k;
        else if (!b) b = k;
    }
    if (!a && !b) return false;
    if (!a) a = b;
    if (!b) b = a;
    float u = b->time > a->time ? (t - a->time) / (b->time - a->time) : 0.0f;
    u = fminf(fmaxf(u, 0.0f), 1.0f);
    u = u * u * (3.0f - 2.0f * u);
    q_nlerp(a->q, b->q, u, q);
    return true;
}

bool anim_bone_key_offset(const AnimSeq* s, const char* bone, float t, float q[4]) {
    q[0] = q[1] = q[2] = 0.0f, q[3] = 1.0f;
    return s && s->nbkeys && bk_offset(s, bone, -1, t, q);
}

// the layer on a sampled pose (sample_raw's end): each keyed bone turned after its clip rotation
static void bk_apply(const AnimSeq* s, const SkelMesh* m, float t, AnimXf* out) {
    if (s->bk_map_for != m) { // (the keys' bones in this mesh: a worker writes the same values as any other)
        for (uint32_t i = 0; i < s->nbkeys; i++) {
            AnimBoneId idx = -1;
            for (uint32_t b = 0; b < m->nbones && idx < 0; b++)
                if (!strcmp(m->bones[b].name, s->bkeys[i].bone)) idx = (AnimBoneId)b;
            s->bkeys[i].idx = idx;
        }
        ((AnimSeq*)s)->bk_map_for = m;
    }
    size_t mk = anim_scratch_mark();
    uint64_t* done = anim_scratch_mask(m->nbones); // (the bones already layered: a bit each, this thread's scratch)
    if (!done) return; // (scratch full: the keys' layer skipped)
    for (uint32_t i = 0; i < s->nbkeys; i++) {
        int idx = s->bkeys[i].idx;
        if (idx < 0 || idx >= (int)m->nbones || (done[idx >> 6] >> (idx & 63)) & 1u) continue;
        done[idx >> 6] |= 1ull << (idx & 63);
        float q[4], r[4];
        if (!bk_offset(s, NULL, idx, t, q)) continue;
        q_mul(out[idx].q, q, r);
        q_norm(r);
        memcpy(out[idx].q, r, 16);
    }
    anim_scratch_release(mk);
}

uint32_t anim_bake_bone_keys(AnimSeq* s, const SkelMesh* m) {
    if (!s || !m || !s->nbkeys) return 0;
    // a track for every keyed bone (a bone without one: its bind's, on every frame)
    for (uint32_t i = 0; i < s->nbkeys; i++) {
        bool have = false;
        for (uint32_t t = 0; t < s->ntracks && !have; t++) have = !strcmp(s->track_bone[t], s->bkeys[i].bone);
        int b = -1;
        for (uint32_t k = 0; k < m->nbones && b < 0; k++)
            if (!strcmp(m->bones[k].name, s->bkeys[i].bone)) b = (int)k;
        if (have || b < 0 || s->ntracks >= ANIM_BONE_LIMIT) continue;
        uint32_t nt = s->ntracks + 1;
        float* rot = malloc(sizeof(float) * 4 * s->nframes * nt);
        float* pos = malloc(sizeof(float) * 3 * s->nframes * nt);
        char(*names)[ANIM_NAME] = realloc(s->track_bone, (size_t)nt * ANIM_NAME); // (the track's name: its room grown with it)
        if (!rot || !pos || !names) return free(rot), free(pos), (names ? (void)(s->track_bone = names) : (void)0), 0u;
        s->track_bone = names;
        for (uint32_t f = 0; f < s->nframes; f++) {
            memcpy(&rot[(size_t)f * nt * 4], &s->rot[(size_t)f * s->ntracks * 4], sizeof(float) * 4 * s->ntracks);
            memcpy(&pos[(size_t)f * nt * 3], &s->pos[(size_t)f * s->ntracks * 3], sizeof(float) * 3 * s->ntracks);
            memcpy(&rot[((size_t)f * nt + s->ntracks) * 4], m->bones[b].bind.q, 16);
            memcpy(&pos[((size_t)f * nt + s->ntracks) * 3], m->bones[b].bind.t, 12);
        }
        free(s->rot), free(s->pos);
        s->rot = rot, s->pos = pos;
        snprintf(s->track_bone[s->ntracks], ANIM_NAME, "%s", s->bkeys[i].bone);
        s->ntracks = nt;
        s->map_for = NULL; // (its tracks changed: the maps made again)
    }
    for (uint32_t f = 0; f < s->nframes; f++) {
        float t = s->fps > 0.0f ? (float)f / s->fps : 0.0f;
        for (uint32_t tr = 0; tr < s->ntracks; tr++) {
            float q[4], r[4];
            if (!bk_offset(s, s->track_bone[tr], -1, t, q)) continue;
            float* fq = &s->rot[((size_t)f * s->ntracks + tr) * 4];
            q_mul(fq, q, r);
            q_norm(r);
            memcpy(fq, r, 16);
        }
    }
    uint32_t n = s->nbkeys;
    s->nbkeys = 0, s->bk_map_for = NULL, s->dirty = true;
    return n;
}

static float bk_angle(const float a[4], const float b[4]) { // degrees between two rotations
    float d = fabsf(a[0] * b[0] + a[1] * b[1] + a[2] * b[2] + a[3] * b[3]);
    return 2.0f * acosf(fminf(d, 1.0f)) * 57.29578f;
}

bool anim_pose_key_selftest(void) {
    bool ok = true;
    const SkelMesh* m = anim_mesh_name("SK_Mannequin");
    const AnimSeq* walk = anim_seq_name("MM_Walk");
    if (!m || !walk) return printf("[RealEngine] FAIL: pose_key: no Mannequin walk\n"), false;
    { // an older .ranim (no "bone_keys": MM_Walk on disk): read without keys, sampled as its own frames, saved again
        // without the key
        size_t len = 0;
        char* txt = read_text(walk->path, &len);
        bool had = !txt || strstr(txt, "bone_keys") != NULL;
        free(txt);
        AnimBoneId* map = malloc(sizeof(AnimBoneId) * m->nbones); // (a test's: heap, the scratch is for poses)
        AnimXf* raw = malloc(sizeof(AnimXf) * m->nbones * 2);
        if (!map || !raw) return free(map), free(raw), false;
        AnimXf* got = raw + m->nbones;
        track_map(walk, m, map);
        float err_old = 0.0f;
        for (uint32_t f = 0; f < walk->nframes; f += 2) {
            float t = (float)f / walk->fps;
            for (uint32_t b = 0; b < m->nbones; b++) { // (the file's own numbers at that frame, or the bind)
                raw[b] = m->bones[b].bind;
                if (map[b] >= 0) memcpy(raw[b].q, &walk->rot[((size_t)f * walk->ntracks + (uint32_t)map[b]) * 4], 16);
            }
            anim_sample(walk, m, t, got);
            for (uint32_t b = 0; b < m->nbones; b++) err_old = fmaxf(err_old, bk_angle(raw[b].q, got[b].q));
        }
        free(map), free(raw);
        char keep[512], again[800];
        snprintf(keep, sizeof keep, "%s", walk->path);
        AnimSeq* moved = (AnimSeq*)walk; // (saved under another name for a moment, its path put back)
        snprintf(again, sizeof again, "%s/OldAnimResaved.ranim", A.root);
        snprintf(moved->path, sizeof moved->path, "%s", again);
        bool saved = anim_seq_save(moved);
        snprintf(moved->path, sizeof moved->path, "%s", keep);
        txt = saved ? read_text(again, &len) : NULL;
        bool resaved_keys = !txt || strstr(txt, "bone_keys") != NULL;
        free(txt);
        printf("[RealEngine] pose_key: an older .ranim without bone keys: %u keys read, its frames sampled %.4f deg off, saved again with bone_keys %d\n",
               walk->nbkeys, err_old, resaved_keys);
        if (had) printf("[RealEngine] FAIL: pose_key: MM_Walk's file already has bone_keys (not an older file)\n"), ok = false;
        if (walk->nbkeys || err_old > 0.01f) printf("[RealEngine] FAIL: pose_key: an older .ranim reads differently\n"), ok = false;
        if (resaved_keys) printf("[RealEngine] FAIL: pose_key: saving an animation without keys wrote bone_keys\n"), ok = false;
    }
    // a copy of the walk (its frames its own)
    AnimSeq* s = seq_alloc(walk->nframes, walk->ntracks);
    if (!s) return false;
    {
        float* rot = s->rot;
        float* pos = s->pos;
        char(*names)[ANIM_NAME] = s->track_bone;
        *s = *walk;
        s->rot = rot, s->pos = pos, s->track_bone = names, s->map = NULL, s->map_cap = 0; // (its own arrays: not the walk's)
        memcpy(names, walk->track_bone, (size_t)walk->ntracks * ANIM_NAME);
        s->bkeys = NULL, s->nbkeys = 0, s->map_for = NULL, s->bk_map_for = NULL, s->curve_keys = NULL, s->ncurves = 0;
        memcpy(s->rot, walk->rot, sizeof(float) * 4 * walk->nframes * walk->ntracks);
        memcpy(s->pos, walk->pos, sizeof(float) * 3 * walk->nframes * walk->ntracks);
        snprintf(s->name, sizeof s->name, "PoseKeyTest");
    }
    int arm = -1;
    for (uint32_t b = 0; b < m->nbones; b++)
        if (!strcmp(m->bones[b].name, "lowerarm_l")) arm = (int)b;
    float k1[4], k2[4];
    anim_euler_quat((float[3]){ 30.0f, 0.0f, 0.0f }, k1);
    anim_euler_quat((float[3]){ -10.0f, 20.0f, 0.0f }, k2);
    float t1 = 0.2f * s->length, t2 = 0.6f * s->length;
    ok &= anim_bone_key_set(s, "lowerarm_l", t1, k1) && anim_bone_key_set(s, "lowerarm_l", t2, k2);
    AnimXf* base = malloc(sizeof(AnimXf) * m->nbones * 2); // (a test's temporaries: heap)
    AnimBoneId* map = malloc(sizeof(AnimBoneId) * m->nbones);
    if (!base || !map) return free(base), free(map), false;
    AnimXf* keyed = base + m->nbones;
    // at a key: the clip's turn times the key's; between: the eased blend; before the first: the first
    float err_key = 0.0f, err_mid = 0.0f, err_hold = 0.0f;
    {
        track_map(walk, m, map);
        float tm = 0.5f * (t1 + t2), u = 0.5f, e[4], r[4];
        const float ts[3] = { t1, tm, 0.0f };
        for (int i = 0; i < 3; i++) {
            sample_raw(walk, m, map, ts[i], base);
            anim_sample(s, m, ts[i], keyed);
            if (i == 1) q_nlerp(k1, k2, u * u * (3.0f - 2.0f * u), e);
            else memcpy(e, k1, 16);
            q_mul(base[arm].q, e, r);
            float d = bk_angle(r, keyed[arm].q);
            if (i == 0) err_key = d;
            else if (i == 1) err_mid = d;
            else err_hold = d;
        }
    }
    // saved and read back: the same keys
    char path[800];
    snprintf(path, sizeof path, "%s/PoseKeyTest.ranim", A.root);
    snprintf(s->path, sizeof s->path, "%s", path);
    bool saved = anim_seq_save(s);
    uint32_t back = 0;
    if (saved) {
        char vpath[800];
        vpath_of(path, vpath, sizeof vpath);
        AnimSeq* r = anim_seq_load(vpath);
        back = r ? r->nbkeys : 0;
    }
    // baked: the frames' poses as the layered ones (at the frames: between them the frames' blend differs a little)
    enum { N = 24 };
    AnimXf* before = malloc(sizeof(AnimXf) * m->nbones * (N + 1));
    if (!before) return free(base), free(map), false;
    AnimXf* after = before + (size_t)N * m->nbones;
    float tf[N];
    for (int i = 0; i < N; i++) {
        uint32_t f = (uint32_t)((s->nframes - 1) * (uint32_t)i / (N - 1));
        tf[i] = s->fps > 0.0f ? (float)f / s->fps : 0.0f;
        anim_sample(s, m, tf[i], before + (size_t)i * m->nbones);
    }
    uint32_t baked = anim_bake_bone_keys(s, m);
    float err_bake = 0.0f;
    for (int i = 0; i < N; i++) {
        anim_sample(s, m, tf[i], after);
        for (uint32_t b = 0; b < m->nbones; b++) err_bake = fmaxf(err_bake, bk_angle(before[(size_t)i * m->nbones + b].q, after[b].q));
    }
    free(before);
    // the cost: the layer on a sample (100 samples)
    anim_bone_key_set(s, "lowerarm_l", t1, k1), anim_bone_key_set(s, "hand_l", t2, k2);
    double c0 = re_time_seconds();
    for (int i = 0; i < 100; i++) anim_sample(s, m, s->length * (float)i / 100.0f, keyed);
    double ms = (re_time_seconds() - c0) * 1000.0;
    printf("[RealEngine] pose_key: at a key %.3f deg off, between keys %.3f, before the first %.3f; saved %d, %u keys read back; %u baked, the "
           "baked frames %.4f deg from the layered pose; 100 layered samples %.3f ms\n",
           err_key, err_mid, err_hold, saved, back, baked, err_bake, ms);
    free(base), free(map);
    if (!ok) printf("[RealEngine] FAIL: pose_key: the keys weren't set\n");
    if (err_key > 0.05f || err_mid > 0.05f || err_hold > 0.05f) printf("[RealEngine] FAIL: pose_key: the keyed pose is off\n"), ok = false;
    if (!saved || back != 2) printf("[RealEngine] FAIL: pose_key: the keys didn't survive the save (%u)\n", back), ok = false;
    if (baked != 2 || err_bake > 0.1f) printf("[RealEngine] FAIL: pose_key: the baked frames differ (%.4f deg > 0.1)\n", err_bake), ok = false;
    if (ok) printf("[RealEngine] pose_key: ok\n");
    return ok;
}
