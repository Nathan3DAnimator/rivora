// (Q23-7) A basic Control Rig (control_rig.h)
#include "control_rig.h"

#include <math.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include "io_json.h"
#include "platform.h"
#include "platform_files.h"

// --- Quaternions (x y z w) ---
static void qmul(const float a[4], const float b[4], float o[4]) {
    float r[4] = { a[3] * b[0] + a[0] * b[3] + a[1] * b[2] - a[2] * b[1], a[3] * b[1] - a[0] * b[2] + a[1] * b[3] + a[2] * b[0],
                   a[3] * b[2] + a[0] * b[1] - a[1] * b[0] + a[2] * b[3], a[3] * b[3] - a[0] * b[0] - a[1] * b[1] - a[2] * b[2] };
    memcpy(o, r, sizeof r);
}
static void qnorm(float q[4]) {
    float l = sqrtf(q[0] * q[0] + q[1] * q[1] + q[2] * q[2] + q[3] * q[3]);
    if (l < 1e-8f) q[0] = q[1] = q[2] = 0.0f, q[3] = 1.0f;
    else
        for (int k = 0; k < 4; k++) q[k] /= l;
}
static void qconj(const float a[4], float o[4]) { o[0] = -a[0], o[1] = -a[1], o[2] = -a[2], o[3] = a[3]; }
static void qrot(const float q[4], const float v[3], float o[3]) {
    float t[3] = { 2.0f * (q[1] * v[2] - q[2] * v[1]), 2.0f * (q[2] * v[0] - q[0] * v[2]), 2.0f * (q[0] * v[1] - q[1] * v[0]) };
    float r[3] = { v[0] + q[3] * t[0] + (q[1] * t[2] - q[2] * t[1]), v[1] + q[3] * t[1] + (q[2] * t[0] - q[0] * t[2]),
                   v[2] + q[3] * t[2] + (q[0] * t[1] - q[1] * t[0]) };
    memcpy(o, r, sizeof r);
}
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
static void q_from_to(const float a[3], const float b[3], float q[4]) {
    float d = a[0] * b[0] + a[1] * b[1] + a[2] * b[2];
    if (d < -0.99999f) {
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
static void unit(float v[3]) {
    float l = vlen(v);
    if (l > 1e-8f) v[0] /= l, v[1] /= l, v[2] /= l;
}

static int bone_of(const SkelMesh* m, const char* name) {
    for (uint32_t b = 0; m && name[0] && b < m->nbones; b++)
        if (!strcmp(m->bones[b].name, name)) return (int)b;
    return -1;
}

// --- Controls and keys ---
int crig_add_fk(ControlRig* r, const SkelMesh* m, const char* bone) {
    if (r->ncontrols >= CRIG_MAX_CONTROLS || bone_of(m, bone) < 0) return -1;
    CrigControl* c = &r->controls[r->ncontrols];
    memset(c, 0, sizeof *c);
    snprintf(c->name, ANIM_NAME, "%s_fk", bone);
    c->kind = CRIG_FK, c->enabled = true;
    snprintf(c->bone[0], ANIM_NAME, "%s", bone);
    return (int)r->ncontrols++;
}

int crig_add_ik(ControlRig* r, const SkelMesh* m, const char* root, const char* mid, const char* end) {
    int e = bone_of(m, end);
    if (r->ncontrols >= CRIG_MAX_CONTROLS || bone_of(m, root) < 0 || bone_of(m, mid) < 0 || e < 0) return -1;
    CrigControl* c = &r->controls[r->ncontrols];
    memset(c, 0, sizeof *c);
    snprintf(c->name, ANIM_NAME, "%s_ik", end);
    c->kind = CRIG_IK, c->enabled = true;
    snprintf(c->bone[0], ANIM_NAME, "%s", root), snprintf(c->bone[1], ANIM_NAME, "%s", mid), snprintf(c->bone[2], ANIM_NAME, "%s", end);
    for (int k = 0; k < 3; k++) c->value[k] = m->bind_world[e][k][3]; // (its target where the end rests)
    return (int)r->ncontrols++;
}

static int key_cmp(const void* a, const void* b) {
    float d = ((const CrigKey*)a)->time - ((const CrigKey*)b)->time;
    return d < 0.0f ? -1 : d > 0.0f ? 1 : 0;
}

bool crig_key(ControlRig* r, int control, float t, const float value[3]) {
    if (control < 0 || (uint32_t)control >= r->ncontrols) return false;
    for (uint32_t i = 0; i < r->nkeys; i++)
        if (r->keys[i].control == control && fabsf(r->keys[i].time - t) < 1e-3f) {
            memcpy(r->keys[i].value, value, 12);
            return true;
        }
    if (r->nkeys >= CRIG_MAX_KEYS) return false;
    CrigKey* k = &r->keys[r->nkeys++];
    k->control = (uint8_t)control, k->time = t;
    memcpy(k->value, value, 12);
    qsort(r->keys, r->nkeys, sizeof(CrigKey), key_cmp);
    return true;
}

void crig_value(const ControlRig* r, int control, float t, float out[3]) {
    const CrigKey *a = NULL, *b = NULL;
    for (uint32_t i = 0; i < r->nkeys; i++) {
        const CrigKey* k = &r->keys[i];
        if (k->control != control) continue;
        if (k->time <= t) a = k;
        else if (!b) b = k;
    }
    if (!a && !b) {
        memcpy(out, r->controls[control].value, 12);
        return;
    }
    if (!a) a = b;
    if (!b) b = a;
    float u = b->time > a->time ? fminf(fmaxf((t - a->time) / (b->time - a->time), 0.0f), 1.0f) : 0.0f;
    u = u * u * (3.0f - 2.0f * u); // (eased)
    for (int k = 0; k < 3; k++) out[k] = a->value[k] + (b->value[k] - a->value[k]) * u;
}

// --- The rig on a pose ---
void crig_apply(const ControlRig* r, const SkelMesh* m, float t, AnimXf* pose) {
    if (!r || !m) return;
    // FK: a turn after the animation's, on the bone's own axes
    for (uint32_t i = 0; i < r->ncontrols; i++) {
        const CrigControl* c = &r->controls[i];
        if (!c->enabled || c->kind != CRIG_FK) continue;
        int b = bone_of(m, c->bone[0]);
        if (b < 0) continue;
        float v[3], q[4];
        crig_value(r, (int)i, t, v);
        anim_euler_quat(v, q);
        qmul(pose[b].q, q, pose[b].q);
        qnorm(pose[b].q);
    }
    // IK: each chain's end on its target (in order: a chain may hang from another's)
    const float id[3][4] = { { 1, 0, 0, 0 }, { 0, 1, 0, 0 }, { 0, 0, 1, 0 } };
    size_t mk = anim_scratch_mark(); // (E2: the thread's pose scratch, sized by the skeleton)
    float (*rows)[3][4] = NULL;
    bool have_rows = false;
    for (uint32_t i = 0; i < r->ncontrols; i++) {
        const CrigControl* c = &r->controls[i];
        if (!c->enabled || c->kind != CRIG_IK) continue;
        if (!rows && !(rows = anim_scratch_rows(m->nbones))) break; // (full: the IK keeps the animation's pose)
        int ia = bone_of(m, c->bone[0]), ib = bone_of(m, c->bone[1]), ic = bone_of(m, c->bone[2]);
        if (ia < 0 || ib < 0 || ic < 0 || m->bones[ib].parent != ia || m->bones[ic].parent != ib) continue;
        if (!have_rows) anim_world(m, pose, id, rows), have_rows = true;
        float target[3], a[3], b[3], cc[3], nb[3], nc[3];
        crig_value(r, (int)i, t, target);
        for (int k = 0; k < 3; k++) a[k] = rows[ia][k][3], b[k] = rows[ib][k][3], cc[k] = rows[ic][k][3];
        anim_two_bone_ik(a, b, cc, target, nb, nc);
        if (c->pole[0] != 0.0f || c->pole[1] != 0.0f || c->pole[2] != 0.0f) { // the bend turned toward the pole (about root -> end)
            float ax[3] = { nc[0] - a[0], nc[1] - a[1], nc[2] - a[2] }, v[3] = { nb[0] - a[0], nb[1] - a[1], nb[2] - a[2] };
            float p[3] = { c->pole[0] - a[0], c->pole[1] - a[1], c->pole[2] - a[2] };
            unit(ax);
            float dv = v[0] * ax[0] + v[1] * ax[1] + v[2] * ax[2], dp = p[0] * ax[0] + p[1] * ax[1] + p[2] * ax[2];
            float vp[3] = { v[0] - ax[0] * dv, v[1] - ax[1] * dv, v[2] - ax[2] * dv }, pp[3] = { p[0] - ax[0] * dp, p[1] - ax[1] * dp, p[2] - ax[2] * dp };
            if (vlen(vp) > 1e-3f && vlen(pp) > 1e-3f) {
                float qq[4], vr[3];
                unit(vp), unit(pp);
                q_from_to(vp, pp, qq);
                qrot(qq, v, vr);
                for (int k = 0; k < 3; k++) nb[k] = a[k] + vr[k];
            }
        }
        // the world turns: a toward the new middle, b toward the new end, c's kept
        float wa[4], wb[4], wc[4], wp[4] = { 0, 0, 0, 1 }, d0[3], d1[3], r1[4], r2[4];
        q_of_rows(rows[ia], wa), q_of_rows(rows[ib], wb), q_of_rows(rows[ic], wc);
        int pa = m->bones[ia].parent;
        if (pa >= 0) q_of_rows(rows[pa], wp);
        for (int k = 0; k < 3; k++) d0[k] = b[k] - a[k], d1[k] = nb[k] - a[k];
        unit(d0), unit(d1);
        q_from_to(d0, d1, r1);
        float bc[3] = { cc[0] - b[0], cc[1] - b[1], cc[2] - b[2] }, bcr[3];
        qrot(r1, bc, bcr);
        for (int k = 0; k < 3; k++) d0[k] = bcr[k], d1[k] = nc[k] - nb[k];
        unit(d0), unit(d1);
        q_from_to(d0, d1, r2);
        float na[4], nbq[4], r21[4], inv[4];
        qmul(r1, wa, na);
        qmul(r2, r1, r21);
        qmul(r21, wb, nbq);
        qconj(wp, inv), qmul(inv, na, pose[ia].q), qnorm(pose[ia].q);
        qconj(na, inv), qmul(inv, nbq, pose[ib].q), qnorm(pose[ib].q);
        qconj(nbq, inv), qmul(inv, wc, pose[ic].q), qnorm(pose[ic].q);
        have_rows = false; // (the next chain sees this one's result)
    }
    anim_scratch_release(mk);
}

bool crig_record(const ControlRig* r, const SkelMesh* m, const AnimSeq* base, const char* path) {
    if (!r || !m || !base) return false;
    uint32_t nf = base->nframes ? base->nframes : 1;
    AnimXf* fr = malloc(sizeof(AnimXf) * nf * m->nbones);
    if (!fr) return false;
    for (uint32_t f = 0; f < nf; f++) {
        float t = base->fps > 0.0f ? (float)f / base->fps : 0.0f;
        AnimXf* p = &fr[(size_t)f * m->nbones];
        anim_sample(base, m, t, p);
        crig_apply(r, m, t, p);
    }
    bool ok = anim_save_frames(m, fr, nf, base->fps, base->loop, base, path);
    free(fr);
    if (ok) anim_rescan();
    return ok;
}

// --- The asset ---
bool crig_save(const ControlRig* r) {
    JsonWriter w;
    jw_init(&w);
    jw_obj_begin(&w);
    jw_kint(&w, "version", CRIG_VERSION);
    jw_kstr(&w, "skeleton", r->skeleton);
    jw_key(&w, "controls");
    jw_arr_begin(&w);
    for (uint32_t i = 0; i < r->ncontrols; i++) {
        const CrigControl* c = &r->controls[i];
        jw_obj_begin(&w);
        jw_kstr(&w, "name", c->name);
        jw_kstr(&w, "kind", c->kind == CRIG_IK ? "ik" : "fk");
        jw_kbool(&w, "enabled", c->enabled);
        jw_kstr(&w, "bone", c->bone[0]);
        if (c->kind == CRIG_IK) jw_kstr(&w, "mid", c->bone[1]), jw_kstr(&w, "end", c->bone[2]), jw_kfloats(&w, "pole", c->pole, 3);
        jw_kfloats(&w, "value", c->value, 3);
        jw_obj_end(&w);
    }
    jw_arr_end(&w);
    jw_key(&w, "keys");
    jw_arr_begin(&w);
    for (uint32_t i = 0; i < r->nkeys; i++) {
        jw_obj_begin(&w);
        jw_kint(&w, "control", r->keys[i].control);
        jw_kfloat(&w, "time", r->keys[i].time);
        jw_kfloats(&w, "value", r->keys[i].value, 3);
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
    return ok;
}

bool crig_load(const char* path, ControlRig* r) {
    memset(r, 0, sizeof *r);
    FILE* f = re_fopen(path, "rb");
    if (!f) return false;
    fseek(f, 0, SEEK_END);
    long n = ftell(f);
    fseek(f, 0, SEEK_SET);
    char* t = n > 0 ? malloc((size_t)n + 1) : NULL;
    size_t len = t ? fread(t, 1, (size_t)n, f) : 0;
    fclose(f);
    if (!t) return false;
    t[len] = 0;
    JsonDoc doc;
    char err[160];
    bool ok = json_parse(t, len, &doc, err, sizeof err);
    if (ok) {
        snprintf(r->path, sizeof r->path, "%s", path);
        const char* s = strrchr(path, '/');
        snprintf(r->name, sizeof r->name, "%s", s ? s + 1 : path);
        char* dot = strrchr(r->name, '.');
        if (dot) *dot = 0;
        snprintf(r->skeleton, sizeof r->skeleton, "%s", json_get_str(&doc.root, "skeleton", ""));
        const JsonValue* cs = json_get(&doc.root, "controls");
        for (size_t i = 0; i < json_len(cs) && r->ncontrols < CRIG_MAX_CONTROLS; i++) {
            const JsonValue* o = json_at(cs, i);
            CrigControl* c = &r->controls[r->ncontrols++];
            snprintf(c->name, ANIM_NAME, "%s", json_get_str(o, "name", "Control"));
            c->kind = !strcmp(json_get_str(o, "kind", "fk"), "ik") ? CRIG_IK : CRIG_FK;
            c->enabled = json_get_bool(o, "enabled", true);
            snprintf(c->bone[0], ANIM_NAME, "%s", json_get_str(o, "bone", ""));
            snprintf(c->bone[1], ANIM_NAME, "%s", json_get_str(o, "mid", ""));
            snprintf(c->bone[2], ANIM_NAME, "%s", json_get_str(o, "end", ""));
            json_get_floats(o, "value", c->value, 3), json_get_floats(o, "pole", c->pole, 3);
        }
        const JsonValue* ks = json_get(&doc.root, "keys");
        for (size_t i = 0; i < json_len(ks) && r->nkeys < CRIG_MAX_KEYS; i++) {
            const JsonValue* o = json_at(ks, i);
            CrigKey* k = &r->keys[r->nkeys++];
            k->control = (uint8_t)json_get_int(o, "control", 0), k->time = (float)json_get_num(o, "time", 0.0);
            json_get_floats(o, "value", k->value, 3);
        }
        json_free(&doc);
    }
    free(t);
    return ok;
}

// --- The test ---
static float q_angle(const float a[4], const float b[4]) {
    float d = fabsf(a[0] * b[0] + a[1] * b[1] + a[2] * b[2] + a[3] * b[3]);
    return 2.0f * acosf(fminf(d, 1.0f)) * 57.29578f;
}

bool crig_selftest(const char* scratch) {
    bool ok = true;
    const SkelMesh* m = anim_mesh_name("SK_Mannequin");
    const AnimSeq* idle = anim_seq_name("MM_Idle");
    if (!m || !idle) return printf("[RealEngine] FAIL: control_rig: no Mannequin idle\n"), false;
    static ControlRig rig;
    memset(&rig, 0, sizeof rig);
    snprintf(rig.skeleton, sizeof rig.skeleton, "%s", m->name);
    snprintf(rig.path, sizeof rig.path, "%s/CR_Test.rcrig", scratch);
    int ik = crig_add_ik(&rig, m, "upperarm_l", "lowerarm_l", "hand_l");
    int fk = crig_add_fk(&rig, m, "head");
    if (ik < 0 || fk < 0) return printf("[RealEngine] FAIL: control_rig: the controls weren't made\n"), false;
    // the hand's target keyed: in front of the chest, then up and out (both within the arm's reach)
    int sh = -1, hd = -1, hand = -1;
    for (uint32_t b = 0; b < m->nbones; b++) {
        if (!strcmp(m->bones[b].name, "upperarm_l")) sh = (int)b;
        if (!strcmp(m->bones[b].name, "head")) hd = (int)b;
        if (!strcmp(m->bones[b].name, "hand_l")) hand = (int)b;
    }
    float s0[3] = { m->bind_world[sh][0][3], m->bind_world[sh][1][3], m->bind_world[sh][2][3] };
    float g1[3] = { s0[0] + 35.0f, s0[1] - 10.0f, s0[2] - 10.0f }, g2[3] = { s0[0] + 15.0f, s0[1] - 30.0f, s0[2] + 25.0f };
    float t1 = 0.25f * idle->length, t2 = 0.75f * idle->length;
    crig_key(&rig, ik, t1, g1), crig_key(&rig, ik, t2, g2);
    float h1[3] = { 0.0f, 35.0f, 0.0f };
    crig_key(&rig, fk, t1, h1);
    // the hand on the keyed target at each step (between the keys too), the head turned 35 degrees at its key
    const float id[3][4] = { { 1, 0, 0, 0 }, { 0, 1, 0, 0 }, { 0, 0, 1, 0 } };
    AnimXf* base = calloc(m->nbones, sizeof *base); // (the test's buffers: by the real bone count)
    AnimXf* pose = calloc(m->nbones, sizeof *pose);
    float (*rows)[3][4] = calloc(m->nbones, sizeof *rows);
    if (!base || !pose || !rows) return printf("[RealEngine] FAIL: control_rig: no memory"), printf("%c", 10), free(base), free(pose), free(rows), false;
    float hand_err = 0.0f, head_err = 0.0f;
    for (int i = 0; i <= 40; i++) {
        float t = idle->length * (float)i / 40.0f, goal[3];
        anim_sample(idle, m, t, base);
        memcpy(pose, base, sizeof(AnimXf) * m->nbones);
        crig_apply(&rig, m, t, pose);
        anim_world(m, pose, id, rows);
        crig_value(&rig, ik, t, goal);
        float d[3] = { rows[hand][0][3] - goal[0], rows[hand][1][3] - goal[1], rows[hand][2][3] - goal[2] };
        hand_err = fmaxf(hand_err, vlen(d));
        if (fabsf(t - t1) < 1e-4f || i == 10) {
            float q[4], want[4];
            crig_value(&rig, fk, t, h1);
            anim_euler_quat(h1, q);
            qmul(base[hd].q, q, want);
            head_err = fmaxf(head_err, q_angle(want, pose[hd].q));
        }
    }
    // saved and read back
    static ControlRig back;
    bool saved = crig_save(&rig) && crig_load(rig.path, &back) && back.ncontrols == 2 && back.nkeys == 3;
    // recorded to a sequence: its frames as the live rig
    char path[800];
    snprintf(path, sizeof path, "%s/A_ControlRigTest.ranim", scratch);
    bool rec = crig_record(&rig, m, idle, path);
    float rec_err = 0.0f;
    if (rec) {
        char vpath[800];
        snprintf(vpath, sizeof vpath, "%s", path); // (outside Content: loaded by its disk path)
        AnimSeq* s = anim_seq_load(vpath);
        if (!s) rec = false;
        // (every frame but a loop's last: its time is the loop's end, read as its first frame again)
        for (uint32_t f = 0; s && f + (s->loop ? 1u : 0u) < s->nframes; f += 3) {
            float t = (float)f / s->fps;
            anim_sample(idle, m, t, base);
            crig_apply(&rig, m, t, base);
            anim_sample(s, m, t, pose);
            for (uint32_t b = 0; b < m->nbones; b++) rec_err = fmaxf(rec_err, q_angle(base[b].q, pose[b].q));
        }
    }
    // the cost: 50 characters a frame
    double c0 = re_time_seconds();
    for (int i = 0; i < 50; i++) {
        anim_sample(idle, m, 0.017f * (float)i, pose);
        crig_apply(&rig, m, 0.017f * (float)i, pose);
    }
    double ms = (re_time_seconds() - c0) * 1000.0;
    printf("[RealEngine] control_rig: the hand %.3f cm from its keyed target at worst, the head %.3f deg off its FK key; saved and read back %d; "
           "recorded to a sequence %d, %.4f deg from the live rig; 50 characters %.3f ms of CPU\n",
           hand_err, head_err, saved, rec, rec_err, ms);
    if (hand_err > 0.1f) printf("[RealEngine] FAIL: control_rig: the IK hand %.3f cm off its control (0.1)\n", hand_err), ok = false;
    if (head_err > 0.05f) printf("[RealEngine] FAIL: control_rig: the FK control's turn is off (%.3f deg)\n", head_err), ok = false;
    if (!saved) printf("[RealEngine] FAIL: control_rig: the .rcrig didn't read back the same\n"), ok = false;
    if (!rec || rec_err > 0.1f) printf("[RealEngine] FAIL: control_rig: the recorded sequence differs (%.4f deg > 0.1)\n", rec_err), ok = false;
    if (ms > 0.5) printf("[RealEngine] FAIL: control_rig: 50 characters %.3f ms (< 0.5)\n", ms), ok = false;
    free(base), free(pose), free(rows);
    if (ok) printf("[RealEngine] control_rig: ok\n");
    return ok;
}
