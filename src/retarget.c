// (Q23-2) The IK Retargeter (retarget.h)
#include "retarget.h"

#include <math.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include "charmap.h"
#include "io_json.h"
#include "platform.h"
#include "platform_files.h"
#include "rig_detect.h"

#define MAX_RT 64

static struct {
    Retargeter* list[MAX_RT];
    uint32_t n;
} R;

// --- Quaternions (x y z w) ---
static void qmul(const float a[4], const float b[4], float o[4]) {
    float r[4] = { a[3] * b[0] + a[0] * b[3] + a[1] * b[2] - a[2] * b[1], a[3] * b[1] - a[0] * b[2] + a[1] * b[3] + a[2] * b[0],
                   a[3] * b[2] + a[0] * b[1] - a[1] * b[0] + a[2] * b[3], a[3] * b[3] - a[0] * b[0] - a[1] * b[1] - a[2] * b[2] };
    memcpy(o, r, sizeof r);
}
static void qconj(const float a[4], float o[4]) { o[0] = -a[0], o[1] = -a[1], o[2] = -a[2], o[3] = a[3]; }
static void qnorm(float q[4]) {
    float l = sqrtf(q[0] * q[0] + q[1] * q[1] + q[2] * q[2] + q[3] * q[3]);
    if (l < 1e-8f) q[0] = q[1] = q[2] = 0.0f, q[3] = 1.0f;
    else
        for (int k = 0; k < 4; k++) q[k] /= l;
}
static void qrot(const float q[4], const float v[3], float o[3]) {
    float t[3] = { 2.0f * (q[1] * v[2] - q[2] * v[1]), 2.0f * (q[2] * v[0] - q[0] * v[2]), 2.0f * (q[0] * v[1] - q[1] * v[0]) };
    float r[3] = { v[0] + q[3] * t[0] + (q[1] * t[2] - q[2] * t[1]), v[1] + q[3] * t[1] + (q[2] * t[0] - q[0] * t[2]),
                   v[2] + q[3] * t[2] + (q[0] * t[1] - q[1] * t[0]) };
    memcpy(o, r, sizeof r);
}
// the rotation of rows (their scale taken out of the columns)
static void q_of_rows(const float m[3][4], float q[4]) {
    float c[3][3];
    for (int j = 0; j < 3; j++) {
        float l = sqrtf(m[0][j] * m[0][j] + m[1][j] * m[1][j] + m[2][j] * m[2][j]);
        l = l > 1e-8f ? 1.0f / l : 0.0f;
        for (int i = 0; i < 3; i++) c[i][j] = m[i][j] * l;
    }
    float tr = c[0][0] + c[1][1] + c[2][2];
    if (tr > 0.0f) {
        float s = sqrtf(tr + 1.0f) * 2.0f;
        q[3] = 0.25f * s, q[0] = (c[2][1] - c[1][2]) / s, q[1] = (c[0][2] - c[2][0]) / s, q[2] = (c[1][0] - c[0][1]) / s;
    } else if (c[0][0] > c[1][1] && c[0][0] > c[2][2]) {
        float s = sqrtf(1.0f + c[0][0] - c[1][1] - c[2][2]) * 2.0f;
        q[3] = (c[2][1] - c[1][2]) / s, q[0] = 0.25f * s, q[1] = (c[0][1] + c[1][0]) / s, q[2] = (c[0][2] + c[2][0]) / s;
    } else if (c[1][1] > c[2][2]) {
        float s = sqrtf(1.0f + c[1][1] - c[0][0] - c[2][2]) * 2.0f;
        q[3] = (c[0][2] - c[2][0]) / s, q[0] = (c[0][1] + c[1][0]) / s, q[1] = 0.25f * s, q[2] = (c[1][2] + c[2][1]) / s;
    } else {
        float s = sqrtf(1.0f + c[2][2] - c[0][0] - c[1][1]) * 2.0f;
        q[3] = (c[1][0] - c[0][1]) / s, q[0] = (c[0][2] + c[2][0]) / s, q[1] = (c[1][2] + c[2][1]) / s, q[2] = 0.25f * s;
    }
    qnorm(q);
}
// the shortest rotation taking direction a to b (unit vectors)
static void q_from_to(const float a[3], const float b[3], float q[4]) {
    float d = a[0] * b[0] + a[1] * b[1] + a[2] * b[2];
    if (d < -0.99999f) { // (opposite: half a turn about any axis square to a)
        float ax[3] = { 0.0f, -a[2], a[1] };
        if (ax[1] * ax[1] + ax[2] * ax[2] < 1e-6f) ax[0] = a[2], ax[1] = 0.0f, ax[2] = -a[0];
        q[0] = ax[0], q[1] = ax[1], q[2] = ax[2], q[3] = 0.0f;
        qnorm(q);
        return;
    }
    q[0] = a[1] * b[2] - a[2] * b[1], q[1] = a[2] * b[0] - a[0] * b[2], q[2] = a[0] * b[1] - a[1] * b[0], q[3] = 1.0f + d;
    qnorm(q);
}
static float vlen(const float v[3]) { return sqrtf(v[0] * v[0] + v[1] * v[1] + v[2] * v[2]); }
static void pos_of(const float m[3][4], float p[3]) { p[0] = m[0][3], p[1] = m[1][3], p[2] = m[2][3]; }

static int bone_index(const SkelMesh* m, const char* name) {
    if (!m || !name[0]) return -1;
    for (uint32_t b = 0; b < m->nbones; b++)
        if (!strcmp(m->bones[b].name, name)) return (int)b;
    return -1;
}

// --- The map ---
void retarget_auto(Retargeter* r, const SkelMesh* src, const SkelMesh* dst) {
    AnimBoneId* keep_src = r->src_of; // (the per-bone buffers survive: retarget_prepare_with reuses them)
    float (*keep_rel)[4] = r->rel;
    uint32_t keep_cap = r->cap;
    memset(r, 0, sizeof *r);
    r->src_of = keep_src, r->rel = keep_rel, r->cap = keep_cap;
    snprintf(r->source, sizeof r->source, "%s", src ? src->name : "");
    snprintf(r->target, sizeof r->target, "%s", dst ? dst->name : "");
    r->ik_feet = true, r->auto_align = true;
    const RigInfo* rs = src ? rig_info(src) : NULL;
    const RigInfo* rd = dst ? rig_info(dst) : NULL;
    if (!rs || !rd) return;
    // the root (bone 0) first, then every role both rigs have (no twist bones: they follow their limb)
    snprintf(r->map[r->n].src, ANIM_NAME, "%s", src->bones[0].name);
    snprintf(r->map[r->n].dst, ANIM_NAME, "%s", dst->bones[0].name);
    snprintf(r->map[r->n].role, sizeof r->map[0].role, "root");
    r->n++;
    for (int role = CR_ROOT + 1; role < CR_COUNT && r->n < RETARGET_MAX_MAP; role++) {
        if (charrole_is_twist(role)) continue;
        int s = rs->role[role], d = rd->role[role];
        if (s < 0 || d < 0 || s == 0 || d == 0) continue;
        RetargetEntry* e = &r->map[r->n++];
        snprintf(e->role, sizeof e->role, "%s", charrole_code(role));
        snprintf(e->src, ANIM_NAME, "%s", src->bones[s].name);
        snprintf(e->dst, ANIM_NAME, "%s", dst->bones[d].name);
    }
}

bool retarget_prepare_with(Retargeter* r, const SkelMesh* src, const SkelMesh* dst) {
    r->ready = false;
    r->rs = src, r->rd = dst;
    if (!src || !dst || !src->nbones || !dst->nbones) return false;
    if (r->cap < dst->nbones) { // (sized by the target's real bone count: a load, the main thread)
        free(r->src_of), free(r->rel);
        r->src_of = malloc(sizeof(AnimBoneId) * dst->nbones), r->rel = calloc(dst->nbones, sizeof *r->rel);
        r->cap = r->src_of && r->rel ? dst->nbones : 0u;
        if (!r->cap) return free(r->src_of), free(r->rel), r->src_of = NULL, r->rel = NULL, false;
    }
    for (uint32_t b = 0; b < dst->nbones; b++) r->src_of[b] = -1;
    r->hips_s = r->hips_d = -1;
    for (int s = 0; s < 2; s++)
        for (int k = 0; k < 3; k++) r->leg_s[s][k] = r->leg_d[s][k] = r->arm_s[s][k] = r->arm_d[s][k] = -1;
    static const int legs[2][3] = { { CR_THIGH_L, CR_SHIN_L, CR_FOOT_L }, { CR_THIGH_R, CR_SHIN_R, CR_FOOT_R } };
    static const int arms[2][3] = { { CR_UPPER_ARM_L, CR_FOREARM_L, CR_HAND_L }, { CR_UPPER_ARM_R, CR_FOREARM_R, CR_HAND_R } };
    uint32_t mapped = 0;
    AnimBoneId ent_d[RETARGET_MAX_MAP];
    for (uint32_t i = 0; i < r->n; i++) {
        int s = bone_index(src, r->map[i].src), d = bone_index(dst, r->map[i].dst);
        ent_d[i] = (AnimBoneId)d;
        if (s < 0 || d < 0) continue;
        r->src_of[d] = (AnimBoneId)s, mapped++;
        int role = charrole_from_code(r->map[i].role);
        if (role == CR_HIPS) r->hips_s = (AnimBoneId)s, r->hips_d = (AnimBoneId)d;
        for (int side = 0; side < 2; side++)
            for (int k = 0; k < 3; k++) {
                if (role == legs[side][k]) r->leg_s[side][k] = (AnimBoneId)s, r->leg_d[side][k] = (AnimBoneId)d;
                if (role == arms[side][k]) r->arm_s[side][k] = (AnimBoneId)s, r->arm_d[side][k] = (AnimBoneId)d;
            }
    }
    if (!mapped) return false;
    // each mapped target bone: the source's bind and its own aligned (its pointing turned to the source bone's, toward
    // the nearest mapped bone below it), then the hand-set pose
    for (uint32_t i = 0; i < r->n; i++) {
        int d = ent_d[i];
        if (d < 0 || r->src_of[d] < 0) continue;
        int s = r->src_of[d];
        float qs[4], qd[4], al[4] = { 0, 0, 0, 1 };
        q_of_rows(src->bind_world[s], qs);
        q_of_rows(dst->bind_world[d], qd);
        if (r->auto_align) { // (the nearest mapped descendant of d: its source must hang below s too)
            int child = -1;
            for (uint32_t b = (uint32_t)d + 1; b < dst->nbones && child < 0; b++) {
                int p = dst->bones[b].parent, depth = 0;
                while (p >= 0 && p != d && depth < 4) p = dst->bones[p].parent, depth++;
                if (p == d && r->src_of[b] >= 0) child = (int)b;
            }
            if (child >= 0) {
                float ps[3], pc[3], pd[3], pe[3], vs[3], vd[3];
                pos_of(src->bind_world[s], ps), pos_of(src->bind_world[r->src_of[child]], pc);
                pos_of(dst->bind_world[d], pd), pos_of(dst->bind_world[child], pe);
                for (int k = 0; k < 3; k++) vs[k] = pc[k] - ps[k], vd[k] = pe[k] - pd[k];
                float ls = vlen(vs), ld = vlen(vd);
                if (ls > 1e-3f && ld > 1e-3f) {
                    for (int k = 0; k < 3; k++) vs[k] /= ls, vd[k] /= ld;
                    q_from_to(vd, vs, al);
                }
            }
        }
        float aligned[4], pose[4];
        qmul(al, qd, aligned);
        const float* pe = r->map[i].pose;
        if (pe[0] != 0.0f || pe[1] != 0.0f || pe[2] != 0.0f) {
            anim_euler_quat(pe, pose);
            qmul(pose, aligned, aligned);
        }
        float cs[4];
        qconj(qs, cs);
        qmul(cs, aligned, r->rel[d]);
        qnorm(r->rel[d]);
    }
    // the travel's scale: the hips' heights above the ground (their bind)
    r->k = 1.0f;
    if (r->pelvis_scale > 0.0f) r->k = r->pelvis_scale;
    else if (r->hips_s >= 0 && r->hips_d >= 0 && src->bind_world[r->hips_s][2][3] > 1.0f && dst->bind_world[r->hips_d][2][3] > 1.0f)
        r->k = dst->bind_world[r->hips_d][2][3] / src->bind_world[r->hips_s][2][3];
    r->version++;
    r->ready = true;
    return true;
}

bool retarget_prepare(Retargeter* r) { return retarget_prepare_with(r, anim_mesh_name(r->source), anim_mesh_name(r->target)); }

// a chain of three (a hangs b hangs c) turned so c reaches target: a's and b's world rotations changed, c's world kept
static void chain_ik(const SkelMesh* m, float (*wq)[4], float (*rows)[3][4], const AnimBoneId* ch, const float target[3]) {
    float a[3], b[3], c[3], nb[3], nc[3];
    pos_of(rows[ch[0]], a), pos_of(rows[ch[1]], b), pos_of(rows[ch[2]], c);
    anim_two_bone_ik(a, b, c, target, nb, nc);
    float v0[3], v1[3], r1[4], r2[4];
    for (int k = 0; k < 3; k++) v0[k] = b[k] - a[k], v1[k] = nb[k] - a[k];
    float l0 = vlen(v0), l1 = vlen(v1);
    if (l0 < 1e-4f || l1 < 1e-4f) return;
    for (int k = 0; k < 3; k++) v0[k] /= l0, v1[k] /= l1;
    q_from_to(v0, v1, r1);
    float bc[3], bcr[3];
    for (int k = 0; k < 3; k++) bc[k] = c[k] - b[k];
    qrot(r1, bc, bcr);
    for (int k = 0; k < 3; k++) v0[k] = bcr[k], v1[k] = nc[k] - nb[k];
    l0 = vlen(v0), l1 = vlen(v1);
    if (l0 < 1e-4f || l1 < 1e-4f) return;
    for (int k = 0; k < 3; k++) v0[k] /= l0, v1[k] /= l1;
    q_from_to(v0, v1, r2);
    qmul(r1, wq[ch[0]], wq[ch[0]]);
    float r21[4];
    qmul(r2, r1, r21);
    qmul(r21, wq[ch[1]], wq[ch[1]]);
    (void)m;
}

static void locals_of(const SkelMesh* m, float (*wq)[4], AnimXf* out, uint32_t from_bone) {
    for (uint32_t b = from_bone; b < m->nbones; b++) {
        int p = m->bones[b].parent;
        if (p < 0) memcpy(out[b].q, wq[b], 16);
        else {
            float cp[4];
            qconj(wq[p], cp);
            qmul(cp, wq[b], out[b].q);
            qnorm(out[b].q);
        }
    }
}

void retarget_pose(const Retargeter* r, const AnimXf* src_local, AnimXf* dst_local) {
    const SkelMesh *s = r->rs, *d = r->rd;
    if (!r->ready || !s || !d) {
        for (uint32_t b = 0; d && b < d->nbones; b++) dst_local[b] = d->bones[b].bind;
        return;
    }
    const float id[3][4] = { { 1, 0, 0, 0 }, { 0, 1, 0, 0 }, { 0, 0, 1, 0 } };
    // (E2: the thread's pose scratch, sized by the two skeletons; thread safe: one arena a thread. Full: the target's bind)
    size_t mk = anim_scratch_mark();
    float (*sw)[3][4] = anim_scratch_rows(s->nbones);
    float (*dw)[3][4] = anim_scratch_rows(d->nbones);
    float (*wq)[4] = anim_scratch_take((size_t)d->nbones * sizeof *wq);
    if (!sw || !dw || !wq) {
        anim_scratch_release(mk);
        for (uint32_t b = 0; b < d->nbones; b++) dst_local[b] = d->bones[b].bind;
        return;
    }
    anim_world(s, src_local, id, sw);
    // every target bone's world rotation: a mapped one's source's as turned from its bind; the rest by their bind under it
    for (uint32_t b = 0; b < d->nbones; b++) {
        int sb = r->src_of[b], p = d->bones[b].parent;
        if (sb >= 0) {
            float qs[4];
            q_of_rows(sw[sb], qs);
            qmul(qs, r->rel[b], wq[b]);
        } else if (p >= 0)
            qmul(wq[p], d->bones[b].bind.q, wq[b]);
        else
            memcpy(wq[b], d->bones[b].bind.q, 16);
        dst_local[b] = d->bones[b].bind;
    }
    locals_of(d, wq, dst_local, 0);
    // the pelvis' travel: its bind place plus the source's travel from its own, scaled
    if (r->hips_s >= 0 && r->hips_d >= 0) {
        anim_world(d, dst_local, id, dw);
        float ps[3], bs[3], bd[3], goal[3];
        pos_of(sw[r->hips_s], ps), pos_of(s->bind_world[r->hips_s], bs), pos_of(d->bind_world[r->hips_d], bd);
        for (int k = 0; k < 3; k++) goal[k] = bd[k] + (ps[k] - bs[k]) * r->k;
        int p = d->bones[r->hips_d].parent;
        if (p < 0) memcpy(dst_local[r->hips_d].t, goal, 12);
        else { // (into the parent's space: its rows inverted, the scale of its columns too)
            const float (*m)[4] = dw[p];
            float v[3] = { goal[0] - m[0][3], goal[1] - m[1][3], goal[2] - m[2][3] }, o[3];
            for (int j = 0; j < 3; j++) {
                float l2 = m[0][j] * m[0][j] + m[1][j] * m[1][j] + m[2][j] * m[2][j];
                o[j] = l2 > 1e-12f ? (m[0][j] * v[0] + m[1][j] * v[1] + m[2][j] * v[2]) / l2 : 0.0f;
            }
            memcpy(dst_local[r->hips_d].t, o, 12);
        }
    }
    if (!r->ik_feet && !r->ik_hands) {
        anim_scratch_release(mk);
        return;
    }
    anim_world(d, dst_local, id, dw);
    bool changed = false;
    for (int side = 0; side < 2 && r->ik_feet; side++) { // the feet: where the source's are from their binds, scaled
        const AnimBoneId *ls = r->leg_s[side], *ld = r->leg_d[side];
        if (ls[2] < 0 || ld[0] < 0 || ld[1] < 0 || ld[2] < 0) continue;
        float ps[3], bs[3], bd[3], goal[3];
        pos_of(sw[ls[2]], ps), pos_of(s->bind_world[ls[2]], bs), pos_of(d->bind_world[ld[2]], bd);
        for (int k = 0; k < 3; k++) goal[k] = bd[k] + (ps[k] - bs[k]) * r->k;
        chain_ik(d, wq, dw, ld, goal);
        changed = true;
    }
    for (int side = 0; side < 2 && r->ik_hands; side++) { // the hands: from the shoulder as the source's, its arm's length
        const AnimBoneId *as = r->arm_s[side], *ad = r->arm_d[side];
        if (as[0] < 0 || as[1] < 0 || as[2] < 0 || ad[0] < 0 || ad[1] < 0 || ad[2] < 0) continue;
        float s0[3], s1[3], s2[3], d0[3], d1[3], d2[3], goal[3];
        pos_of(sw[as[0]], s0), pos_of(sw[as[1]], s1), pos_of(sw[as[2]], s2);
        pos_of(dw[ad[0]], d0), pos_of(dw[ad[1]], d1), pos_of(dw[ad[2]], d2);
        float e1[3], e2[3], f1[3], f2[3];
        for (int k = 0; k < 3; k++) e1[k] = s1[k] - s0[k], e2[k] = s2[k] - s1[k], f1[k] = d1[k] - d0[k], f2[k] = d2[k] - d1[k];
        float ls = vlen(e1) + vlen(e2), ldl = vlen(f1) + vlen(f2), kk = ls > 1e-3f ? ldl / ls : 1.0f;
        for (int k = 0; k < 3; k++) goal[k] = d0[k] + (s2[k] - s0[k]) * kk;
        chain_ik(d, wq, dw, ad, goal);
        changed = true;
    }
    if (!changed) {
        anim_scratch_release(mk);
        return;
    }
    // the chains' new rotations into locals (the hips' place kept; the unmapped bones follow their parents again: a
    // thigh's twist bone turns with it)
    for (uint32_t b = 0; b < d->nbones; b++) {
        int p = d->bones[b].parent;
        if (r->src_of[b] < 0 && p >= 0) qmul(wq[p], d->bones[b].bind.q, wq[b]);
    }
    float hips_t[3];
    if (r->hips_d >= 0) memcpy(hips_t, dst_local[r->hips_d].t, 12);
    locals_of(d, wq, dst_local, 0);
    if (r->hips_d >= 0) memcpy(dst_local[r->hips_d].t, hips_t, 12);
    anim_scratch_release(mk);
}

// --- The asset ---
static char* read_all(const char* path, size_t* len) {
    FILE* f = re_fopen(path, "rb");
    if (!f) return NULL;
    fseek(f, 0, SEEK_END);
    long n = ftell(f);
    fseek(f, 0, SEEK_SET);
    char* t = n >= 0 ? malloc((size_t)n + 1) : NULL;
    if (t) {
        *len = fread(t, 1, (size_t)n, f);
        t[*len] = 0;
    }
    fclose(f);
    return t;
}

bool retarget_save(Retargeter* r) {
    JsonWriter w;
    jw_init(&w);
    jw_obj_begin(&w);
    jw_kint(&w, "version", RETARGET_VERSION);
    jw_kstr(&w, "source", r->source);
    jw_kstr(&w, "target", r->target);
    jw_kbool(&w, "ik_feet", r->ik_feet);
    jw_kbool(&w, "ik_hands", r->ik_hands);
    jw_kbool(&w, "auto_align", r->auto_align);
    jw_kfloat(&w, "pelvis_scale", r->pelvis_scale);
    jw_key(&w, "map");
    jw_arr_begin(&w);
    for (uint32_t i = 0; i < r->n; i++) {
        jw_obj_begin(&w);
        jw_kstr(&w, "role", r->map[i].role);
        jw_kstr(&w, "source", r->map[i].src);
        jw_kstr(&w, "target", r->map[i].dst);
        if (r->map[i].pose[0] != 0.0f || r->map[i].pose[1] != 0.0f || r->map[i].pose[2] != 0.0f) jw_kfloats(&w, "pose", r->map[i].pose, 3);
        jw_obj_end(&w);
    }
    jw_arr_end(&w);
    jw_obj_end(&w);
    bool ok = !w.fail;
    if (ok) {
        FILE* f = re_fopen(r->path, "wb");
        ok = f && fwrite(w.buf, 1, w.len, f) == w.len;
        if (f) fclose(f);
    }
    jw_free(&w);
    if (ok) r->dirty = false;
    return ok;
}

static void name_from(const char* path, char* out) {
    const char* s = strrchr(path, '/');
    const char* b = strrchr(path, '\\');
    if (b && (!s || b > s)) s = b;
    snprintf(out, ANIM_NAME, "%s", s ? s + 1 : path);
    char* dot = strrchr(out, '.');
    if (dot) *dot = 0;
}

static Retargeter* load_disk(const char* path) {
    for (uint32_t i = 0; i < R.n; i++)
        if (!strcmp(R.list[i]->path, path)) return R.list[i];
    if (R.n >= MAX_RT) return NULL;
    size_t len = 0;
    char* t = read_all(path, &len);
    if (!t) return NULL;
    JsonDoc doc;
    char err[160];
    Retargeter* r = NULL;
    if (json_parse(t, len, &doc, err, sizeof err)) {
        r = calloc(1, sizeof *r);
        if (r) {
            snprintf(r->path, sizeof r->path, "%s", path);
            name_from(path, r->name);
            // (version 1; a newer file: what this one knows of it)
            snprintf(r->source, sizeof r->source, "%s", json_get_str(&doc.root, "source", ""));
            snprintf(r->target, sizeof r->target, "%s", json_get_str(&doc.root, "target", ""));
            r->ik_feet = json_get_bool(&doc.root, "ik_feet", true);
            r->ik_hands = json_get_bool(&doc.root, "ik_hands", false);
            r->auto_align = json_get_bool(&doc.root, "auto_align", true);
            r->pelvis_scale = (float)json_get_num(&doc.root, "pelvis_scale", 0.0);
            const JsonValue* map = json_get(&doc.root, "map");
            for (size_t i = 0; i < json_len(map) && r->n < RETARGET_MAX_MAP; i++) {
                const JsonValue* e = json_at(map, i);
                RetargetEntry* m = &r->map[r->n++];
                snprintf(m->role, sizeof m->role, "%s", json_get_str(e, "role", ""));
                snprintf(m->src, ANIM_NAME, "%s", json_get_str(e, "source", ""));
                snprintf(m->dst, ANIM_NAME, "%s", json_get_str(e, "target", ""));
                json_get_floats(e, "pose", m->pose, 3);
            }
            R.list[R.n++] = r;
        }
        json_free(&doc);
    }
    free(t);
    return r;
}

Retargeter* retarget_load(const char* vpath) {
    char disk[800];
    anim_disk_of(vpath, disk, sizeof disk);
    Retargeter* r = load_disk(disk);
    if (r && !r->ready) retarget_prepare(r);
    return r;
}

static void scan_entry(void* user, const ReDirEntry* e) {
    char path[800];
    snprintf(path, sizeof path, "%s/%s", (const char*)user, e->name);
    if (e->is_dir) {
        char* sub = malloc(800);
        if (sub) snprintf(sub, 800, "%s", path), re_dir_walk(sub, scan_entry, sub), free(sub);
        return;
    }
    const char* dot = strrchr(e->name, '.');
    if (dot && !strcmp(dot, ".rretarget")) load_disk(path);
}

void retarget_scan(const char* root) {
    if (!root || !root[0]) return;
    re_dir_walk(root, scan_entry, (void*)root);
    for (uint32_t i = 0; i < R.n; i++)
        if (!R.list[i]->ready) retarget_prepare(R.list[i]); // (on the main thread: the game's lookups only read)
}

uint32_t retarget_count(void) { return R.n; }
Retargeter* retarget_at(uint32_t i) { return i < R.n ? R.list[i] : NULL; }

const Retargeter* retarget_find(const char* source, const char* target) {
    for (uint32_t i = 0; i < R.n; i++) {
        const Retargeter* r = R.list[i];
        if (r->ready && !strcmp(r->source, source) && !strcmp(r->target, target)) return r;
    }
    return NULL;
}

const Retargeter* retarget_live(const SkelMesh* src, const SkelMesh* dst) {
    if (!src || !dst) return NULL;
    const Retargeter* f = retarget_find(src->name, dst->name);
    if (f) return f;
    if (R.n >= MAX_RT) return NULL;
    Retargeter* r = calloc(1, sizeof *r); // (once per pair of forms: an event, not a frame)
    if (!r) return NULL;
    retarget_auto(r, src, dst);
    snprintf(r->name, sizeof r->name, "LIVE_%.20s_%.20s", src->name, dst->name);
    r->path[0] = 0;
    if (!retarget_prepare_with(r, src, dst)) return free(r), NULL;
    R.list[R.n++] = r;
    return r;
}

uint32_t retarget_export(const Retargeter* r, const char* folder, uint32_t max, double* seconds) {
    double t0 = re_time_seconds();
    uint32_t done = 0;
    if (!r->ready || !re_make_dirs(folder)) return 0;
    const SkelMesh *s = r->rs, *d = r->rd;
    AnimXf* src = malloc(sizeof(AnimXf) * (s->nbones ? s->nbones : 1u)); // (an export: the main thread, not a frame)
    if (!src) return 0;
    for (uint32_t i = 0, n = anim_seq_count(); i < n && (!max || done < max); i++) {
        const AnimSeq* q = anim_seq_at(i);
        if (!q || strcmp(q->skeleton, r->source) || !strncmp(q->name, "RTG_", 4)) continue;
        uint32_t nf = q->nframes ? q->nframes : 1;
        AnimXf* fr = malloc(sizeof(AnimXf) * nf * d->nbones);
        if (!fr) break;
        for (uint32_t f = 0; f < nf; f++) {
            anim_sample(q, s, q->fps > 0.0f ? (float)f / q->fps : 0.0f, src);
            retarget_pose(r, src, &fr[(size_t)f * d->nbones]);
        }
        char path[900];
        snprintf(path, sizeof path, "%s/RTG_%s.ranim", folder, q->name);
        if (anim_save_frames(d, fr, nf, q->fps > 0.0f ? q->fps : 30.0f, q->loop, q, path)) done++;
        free(fr);
    }
    free(src);
    if (done) anim_rescan();
    if (seconds) *seconds = re_time_seconds() - t0;
    return done;
}

bool retarget_create(const char* target_vpath, const char* source_name, const char* disk_path) {
    SkelMesh* dst = anim_mesh_load(target_vpath);
    SkelMesh* src = anim_mesh_name(source_name && source_name[0] ? source_name : "SK_Mannequin");
    if (!dst || !src || R.n >= MAX_RT) return false;
    Retargeter* r = calloc(1, sizeof *r);
    if (!r) return false;
    retarget_auto(r, src, dst);
    snprintf(r->path, sizeof r->path, "%s", disk_path);
    name_from(r->path, r->name);
    if (!retarget_save(r)) return free(r), false;
    R.list[R.n++] = r;
    retarget_prepare(r);
    return true;
}

// --- The test ---
// The target: the Mannequin's bones under Mixamo's names, legs 25 % longer, arms 15 % shorter, the spine 10 % longer,
// its arms down 40 degrees (an A pose)
static const char* const g_mixamo[] = { "mixamorig:Root", "mixamorig:Hips", "mixamorig:Spine", "mixamorig:Spine1", "mixamorig:Spine2",
                                        "mixamorig:Neck", "mixamorig:Head", "mixamorig:LeftShoulder", "mixamorig:LeftArm",
                                        "mixamorig:LeftForeArm", "mixamorig:LeftHand", "mixamorig:RightShoulder", "mixamorig:RightArm",
                                        "mixamorig:RightForeArm", "mixamorig:RightHand", "mixamorig:LeftUpLeg", "mixamorig:LeftLeg",
                                        "mixamorig:LeftFoot", "mixamorig:RightUpLeg", "mixamorig:RightLeg", "mixamorig:RightFoot" };

static float angle_deg(const float a[3], const float b[3]) {
    float la = vlen(a), lb = vlen(b);
    if (la < 1e-4f || lb < 1e-4f) return 0.0f;
    float c = (a[0] * b[0] + a[1] * b[1] + a[2] * b[2]) / (la * lb);
    return acosf(fminf(fmaxf(c, -1.0f), 1.0f)) * 57.29578f;
}

bool retarget_selftest(const char* scratch) {
    bool ok = true;
    const SkelMesh* man = anim_mesh_name("SK_Mannequin");
    if (!man || man->nbones != 21) {
        printf("[RealEngine] FAIL: retarget: no Mannequin (%u bones)\n", man ? man->nbones : 0u);
        return false;
    }
    SkelMesh* dst = calloc(1, sizeof *dst);
    Retargeter* r = calloc(1, sizeof *r);
    if (!dst || !r) return free(dst), free(r), false;
    if (anim_skel_copy(dst, man) != ANIM_BONES_OK) return free(dst), free(r), false; // (a deep copy, its own block: never *dst = *man)
    snprintf(dst->name, sizeof dst->name, "SK_RetargetTest");
    dst->rig = NULL;
    for (uint32_t b = 0; b < dst->nbones; b++) {
        snprintf(dst->bones[b].name, ANIM_NAME, "%s", g_mixamo[b]);
        float k = 1.0f;
        if (b == 1) k = 1.25f;                            // the pelvis' height
        else if (b >= 15) k = 1.25f;                      // the legs
        else if (b == 9 || b == 10 || b == 13 || b == 14) k = 0.85f; // the forearms and hands (arm lengths)
        else if (b >= 2 && b <= 6) k = 1.1f;              // the spine and neck
        for (int c = 0; c < 3; c++) dst->bones[b].bind.t[c] *= k;
    }
    for (int side = 0; side < 2; side++) { // (the A pose: the upper arms 40 degrees down about the forward axis)
        float e[3] = { side ? 40.0f : -40.0f, 0.0f, 0.0f };
        anim_euler_quat(e, dst->bones[side ? 12 : 8].bind.q);
    }
    anim_mesh_refresh_bind(dst);
    rig_detect(dst);
    retarget_auto(r, man, dst);
    snprintf(r->path, sizeof r->path, "%s/RTG_Test.rretarget", scratch);
    r->ik_hands = true;
    if (!retarget_prepare_with(r, man, dst)) {
        printf("[RealEngine] FAIL: retarget: nothing maps (%u entries)\n", r->n);
        return free(dst), free(r), false;
    }
    uint32_t main_mapped = 0;
    for (uint32_t i = 0; i < r->n; i++) main_mapped += charrole_main(charrole_from_code(r->map[i].role));
    printf("[RealEngine] retarget: %u bones mapped by role (%u main), the travel x%.3f\n", r->n, main_mapped, r->k);
    if (main_mapped < 13) printf("[RealEngine] FAIL: retarget: %u main roles mapped (13 expected)\n", main_mapped), ok = false;
    // the asset: saved and read back the same
    if (!retarget_save(r)) printf("[RealEngine] FAIL: retarget: %s not written\n", r->path), ok = false;
    else {
        Retargeter* b = load_disk(r->path);
        if (!b || b->n != r->n || strcmp(b->target, r->target) || b->ik_hands != r->ik_hands)
            printf("[RealEngine] FAIL: retarget: the asset read back differs\n"), ok = false;
    }
    // a walk: the feet where the source plants them (their slide while the source's stand), the hands, the directions
    const char* clips[] = { "MM_Walk", "MM_Run", "MM_Idle" };
    const float id[3][4] = { { 1, 0, 0, 0 }, { 0, 1, 0, 0 }, { 0, 0, 1, 0 } };
    double slide_cm = 0.0, travel_m = 0.0, hand_err = 0.0, dir_err = 0.0;
    uint32_t nclips = 0;
    uint32_t nmax = man->nbones > dst->nbones ? man->nbones : dst->nbones; // (the test's buffers: its own memory, by the real bone count)
    AnimXf* sp = calloc(nmax, sizeof *sp);
    AnimXf* dp = calloc(nmax, sizeof *dp);
    float (*sw)[3][4] = calloc(nmax, sizeof *sw);
    float (*dw)[3][4] = calloc(nmax, sizeof *dw);
    AnimXf* bind = calloc(nmax, sizeof *bind);
    if (!sp || !dp || !sw || !dw || !bind) return printf("[RealEngine] FAIL: retarget: no memory\n"), free(sp), free(dp), free(sw), free(dw), free(bind), false;
    for (int c = 0; c < 3; c++) {
        const AnimSeq* q = anim_seq_name(clips[c]);
        if (!q) continue;
        nclips++;
        float prev_s[2][3] = { { 0 } }, prev_d[2][3] = { { 0 } };
        uint32_t steps = 120;
        for (uint32_t i = 0; i <= steps; i++) {
            float t = q->length * (float)i / (float)steps;
            anim_sample(q, man, t, sp);
            retarget_pose(r, sp, dp);
            anim_world(man, sp, id, sw);
            anim_world(dst, dp, id, dw);
            for (int side = 0; side < 2; side++) {
                float ps[3], pd[3];
                pos_of(sw[r->leg_s[side][2]], ps), pos_of(dw[r->leg_d[side][2]], pd);
                if (i) {
                    float ds[3] = { ps[0] - prev_s[side][0], ps[1] - prev_s[side][1], ps[2] - prev_s[side][2] };
                    float dd[3] = { pd[0] - prev_d[side][0], pd[1] - prev_d[side][1], pd[2] - prev_d[side][2] };
                    float e[3] = { dd[0] - ds[0] * r->k, dd[1] - ds[1] * r->k, dd[2] - ds[2] * r->k };
                    slide_cm += vlen(e);
                    travel_m += vlen(ds) * r->k / 100.0;
                }
                memcpy(prev_s[side], ps, 12), memcpy(prev_d[side], pd, 12);
                // the hand: from the shoulder as the source's, the arm's length
                const AnimBoneId *as = r->arm_s[side], *ad = r->arm_d[side];
                float s0[3], s1[3], s2[3], d0[3], d1[3], d2[3];
                pos_of(sw[as[0]], s0), pos_of(sw[as[1]], s1), pos_of(sw[as[2]], s2);
                pos_of(dw[ad[0]], d0), pos_of(dw[ad[1]], d1), pos_of(dw[ad[2]], d2);
                float e1[3], e2[3], f1[3], f2[3], goal[3];
                for (int k = 0; k < 3; k++) e1[k] = s1[k] - s0[k], e2[k] = s2[k] - s1[k], f1[k] = d1[k] - d0[k], f2[k] = d2[k] - d1[k];
                float kk = (vlen(f1) + vlen(f2)) / fmaxf(vlen(e1) + vlen(e2), 1e-3f);
                for (int k = 0; k < 3; k++) goal[k] = d0[k] + (s2[k] - s0[k]) * kk;
                float he[3] = { d2[0] - goal[0], d2[1] - goal[1], d2[2] - goal[2] };
                hand_err = fmax(hand_err, vlen(he));
            }
            // each mapped spine / limb bone's direction to its first mapped child, source against target
            for (uint32_t b = 1; b < dst->nbones; b++) {
                int p = dst->bones[b].parent;
                if (p <= 0 || r->src_of[b] < 0 || r->src_of[p] < 0 || (uint32_t)p == (uint32_t)r->leg_d[0][2] || p == r->leg_d[1][2]) continue;
                if (p == r->leg_d[0][0] || p == r->leg_d[1][0] || p == r->leg_d[0][1] || p == r->leg_d[1][1]) continue; // (the legs bent by the IK)
                if (p == r->arm_d[0][0] || p == r->arm_d[1][0] || p == r->arm_d[0][1] || p == r->arm_d[1][1]) continue; // (the arms too)
                float vs[3], vd[3], a[3], bb[3];
                pos_of(sw[r->src_of[p]], a), pos_of(sw[r->src_of[b]], bb);
                for (int k = 0; k < 3; k++) vs[k] = bb[k] - a[k];
                pos_of(dw[p], a), pos_of(dw[b], bb);
                for (int k = 0; k < 3; k++) vd[k] = bb[k] - a[k];
                dir_err = fmax(dir_err, angle_deg(vs, vd));
            }
        }
    }
    double slide = travel_m > 1e-3 ? slide_cm / travel_m : 0.0;
    printf("[RealEngine] retarget: %u clips: feet slide %.3f cm/m (%.2f m of steps), hands %.2f cm off, bone directions %.2f deg off\n", nclips, slide,
           travel_m, hand_err, dir_err);
    if (nclips < 2) printf("[RealEngine] FAIL: retarget: the Mannequin's walk and run missing\n"), ok = false;
    if (slide >= 2.0) printf("[RealEngine] FAIL: retarget: the feet slide %.3f cm/m (< 2)\n", slide), ok = false;
    if (hand_err > 3.0) printf("[RealEngine] FAIL: retarget: a hand %.2f cm from where the source puts it (3)\n", hand_err), ok = false;
    if (dir_err > 3.0) printf("[RealEngine] FAIL: retarget: a bone %.2f degrees from its source's direction (3)\n", dir_err), ok = false;
    // the A pose aligned: at the source's bind pose the target's upper arm points as the source's (a T pose)
    {
        for (uint32_t b = 0; b < man->nbones; b++) bind[b] = man->bones[b].bind;
        retarget_pose(r, bind, dp);
        anim_world(dst, dp, id, dw);
        float a[3], b2[3], vd[3], vs[3];
        pos_of(dw[r->arm_d[0][0]], a), pos_of(dw[r->arm_d[0][1]], b2);
        for (int k = 0; k < 3; k++) vd[k] = b2[k] - a[k];
        pos_of(man->bind_world[r->arm_s[0][0]], a), pos_of(man->bind_world[r->arm_s[0][1]], b2);
        for (int k = 0; k < 3; k++) vs[k] = b2[k] - a[k];
        float e = angle_deg(vs, vd);
        printf("[RealEngine] retarget: the A pose onto the T pose: the upper arm %.2f degrees off\n", e);
        if (e > 1.0f) printf("[RealEngine] FAIL: retarget: the retarget pose doesn't align the A pose (%.2f deg)\n", e), ok = false;
    }
    // the game's cost: 100 characters' poses a frame (sampled and retargeted)
    {
        const AnimSeq* q = anim_seq_name("MM_Walk");
        double t0 = re_time_seconds();
        for (int i = 0; i < 100 && q; i++) {
            anim_sample(q, man, 0.013f * (float)i, sp);
            retarget_pose(r, sp, dp);
        }
        double ms = (re_time_seconds() - t0) * 1000.0;
        printf("[RealEngine] retarget: 100 characters sampled and retargeted in %.3f ms of CPU (one thread)\n", ms);
        if (ms > 2.0) printf("[RealEngine] FAIL: retarget: 100 characters %.3f ms (< 2)\n", ms), ok = false;
    }
    // Export Animations: every Mannequin sequence saved for the target (the Locomotion and Fighting packs made first: the
    // project's clips, 50 and more)
    {
        anim_make_pack(ANIM_PACK_LOCOMOTION);
        anim_make_fight_pack();
        anim_rescan();
        uint32_t have = 0;
        for (uint32_t i = 0, n = anim_seq_count(); i < n; i++) {
            const AnimSeq* q = anim_seq_at(i);
            have += q && !strcmp(q->skeleton, "SK_Mannequin") && strncmp(q->name, "RTG_", 4);
        }
        char folder[800];
        snprintf(folder, sizeof folder, "%s/Retargeted", scratch);
        double secs = 0.0;
        uint32_t want = have < 50u ? have : 50u;
        uint32_t done = retarget_export(r, folder, 50, &secs);
        printf("[RealEngine] retarget: %u of the Mannequin's %u sequences exported in %.2f s\n", done, have, secs);
        if (done < want || !done) printf("[RealEngine] FAIL: retarget: %u exported (%u expected)\n", done, want), ok = false;
    }
    if (ok) printf("[RealEngine] retarget: ok\n");
    free(sp), free(dp), free(sw), free(dw), free(bind);
    anim_skel_release(dst), rig_forget(dst);
    free(dst);
    // (r stays: the list may hold its read-back twin; a test process)
    return ok;
}
