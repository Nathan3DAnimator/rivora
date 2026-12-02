// (2026-12-02, no bone limit, stage E5) The tests of "ossos sem limite" (anim_bones.h, skin_format.h):
//   --bones-test <dir>      (CPU only, the suite's bones_unlimited; bones_cpu_check, called by anim_bones_selftest)
//       a made rig of 2000 bones and one of 40000 (chains and a tree: parents past 32767): its clip sampled, blended, its world
//       pose and bind inverse against a double-precision reference of its own, the skeleton copied, saved (.rskm / .ranim) and
//       opened again equal; the same references with the parent index cut to 8 / 16 bits do NOT match (the test measures: a
//       truncated index is caught); the threads' scratch never full or grown over 300 frames; 65536 bones refused by the
//       loaders and anim_bones_check with the message (the .rskm, the .ranim, the importer), 65535 tracks read; skin_format_selftest
//       (the .rmesh v7 and a v6 skin opened converted) must pass as well
//   --bones-gpu-test        (the suite's bones_unlimited_gpu, with --new-project, --bench) a .tlend of 2000 bones imported (4 deforming
//       bones: 3, 300, 1100, 1999, weights across all of them), its skin bent by the GPU from a posed clip (sampled + blended)
//       read back and compared with the CPU's own skinning of the same palette; the same with every bone index cut to 8 bits is
//       measurably different; the .rmesh v7 and the .rskm read again equal; a 65536-bone .tlend refused with the message and
//       no crash; then 100 characters of a 600-bone rig: anim_update's ms, the palette's MB, the ms a character costs
//   --bones-tiger-test      (with --import of the Tiger's .tlend, 554 bones) the same GPU against CPU comparison on the real rig
#include <math.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include "anim.h"
#include "anim_bones.h"
#include "components.h"
#include "ecs.h"
#include "i18n.h"
#include "mesh_build.h"
#include "platform.h"
#include "platform_files.h"
#include "rig_detect.h"
#include "render.h"
#include "skin_format.h"

extern bool skin_format_selftest(const char* scratch);

_Static_assert(sizeof(AnimBoneId) >= 4, "a bone index on the CPU is 32 bits");
_Static_assert(sizeof(((AnimBone*)0)->parent) >= 4, "AnimBone.parent is 32 bits");
_Static_assert(sizeof(((SkPart*)0)->bone) >= 4, "SkPart.bone is 32 bits");
_Static_assert(sizeof(((AnimSocket*)0)->bone) >= 4, "AnimSocket.bone is 32 bits");

#define PI_F 3.14159265f

// ---------------------------------------------------------------------------------------------------------------------
// The CPU part
// ---------------------------------------------------------------------------------------------------------------------

// The made rig: bone i's parent (parents first: chains of 4 with a fork every 5th to a bone halfway back), its bind translation
static int32_t parent_of(uint32_t i, int cut) {
    int32_t p = i == 0 ? -1 : (i % 5u == 0 ? (int32_t)(i / 2u) : (int32_t)i - 1);
    if (cut == 8) p = (int32_t)(uint8_t)p;       // (the old index: 0..255; -1 becomes 255)
    else if (cut == 16) p = (int32_t)(int16_t)p; // (a signed 16 bit index: past 32767 negative: a root)
    return p;
}
static void bind_t(uint32_t i, float t[3]) {
    t[0] = 1.0f + (float)(i % 7u) * 0.25f, t[1] = ((float)(i % 5u) - 2.0f) * 0.5f, t[2] = (float)(i % 3u) * 0.75f;
}
static float ang0(uint32_t i) { return 0.3f * sinf((float)i * 0.37f); }
static float ang1(uint32_t i) { return 0.5f * cosf((float)i * 0.11f); }

// The reference: world angle (about Z) and position per bone, in double (an independent chain: no engine call)
static bool ref_world(uint32_t n, int cut, const double* a, double (*pw)[3]) {
    double* aw = malloc(sizeof(double) * n);
    if (!aw) return false;
    for (uint32_t i = 0; i < n; i++) {
        int32_t p = parent_of(i, cut);
        float t[3];
        bind_t(i, t);
        if (p >= 0 && (uint32_t)p < i) {
            double c = cos(aw[p]), s = sin(aw[p]);
            pw[i][0] = pw[p][0] + c * t[0] - s * t[1], pw[i][1] = pw[p][1] + s * t[0] + c * t[1], pw[i][2] = pw[p][2] + t[2];
            aw[i] = aw[p] + a[i];
        } else {
            pw[i][0] = t[0], pw[i][1] = t[1], pw[i][2] = t[2];
            aw[i] = a[i];
        }
    }
    free(aw);
    return true;
}

// The engine's world rows against the reference: the number of bones off by more than the tolerance, the worst error
static uint32_t cmp_world(uint32_t n, const float (*rows)[3][4], const double (*pw)[3], double* worst) {
    uint32_t bad = 0;
    *worst = 0.0;
    for (uint32_t i = 0; i < n; i++) {
        double d = 0.0, mag = 1.0;
        for (int k = 0; k < 3; k++) d = fmax(d, fabs((double)rows[i][k][3] - pw[i][k])), mag = fmax(mag, fabs(pw[i][k]));
        double tol = 2e-3 * mag;
        if (d > tol) bad++;
        if (d / mag > *worst) *worst = d / mag;
    }
    return bad;
}

typedef struct Rig {
    uint32_t n;
    SkelMesh* m;
    AnimSeq s;
} Rig;

static void rig_free(Rig* r) {
    if (!r) return;
    if (r->m) anim_skel_release(r->m), free(r->m);
    free(r->s.rot), free(r->s.pos), free(r->s.track_bone), free(r->s.map);
    memset(r, 0, sizeof *r);
}

static bool rig_make(Rig* r, uint32_t n, const char* name) {
    memset(r, 0, sizeof *r);
    r->n = n;
    r->m = calloc(1, sizeof *r->m);
    if (!r->m || anim_skel_reserve(r->m, n) != ANIM_BONES_OK) return rig_free(r), false;
    snprintf(r->m->name, sizeof r->m->name, "%s", name);
    for (uint32_t i = 0; i < n; i++) {
        AnimBone* b = &r->m->bones[i];
        snprintf(b->name, ANIM_NAME, "b%u", i);
        b->parent = parent_of(i, 0);
        memset(&b->bind, 0, sizeof b->bind);
        bind_t(i, b->bind.t);
        b->bind.q[3] = 1.0f, b->bind.s[0] = b->bind.s[1] = b->bind.s[2] = 1.0f;
    }
    r->m->nbones = n;
    anim_mesh_refresh_bind(r->m);
    AnimSeq* s = &r->s;
    snprintf(s->name, sizeof s->name, "A_%s", name);
    snprintf(s->skeleton, sizeof s->skeleton, "%s", name);
    s->fps = 30.0f, s->nframes = 2, s->ntracks = n, s->loop = false, s->length = 1.0f / 30.0f;
    s->rot = calloc((size_t)2 * n * 4, sizeof(float));
    s->pos = calloc((size_t)2 * n * 3, sizeof(float));
    s->track_bone = calloc(n, sizeof *s->track_bone);
    if (!s->rot || !s->pos || !s->track_bone) return rig_free(r), false;
    for (uint32_t i = 0; i < n; i++) {
        snprintf(s->track_bone[i], ANIM_NAME, "b%u", i);
        for (uint32_t f = 0; f < 2; f++) {
            float a = f ? ang1(i) : ang0(i);
            float* q = &s->rot[((size_t)f * n + i) * 4];
            q[2] = sinf(a * 0.5f), q[3] = cosf(a * 0.5f);
            bind_t(i, &s->pos[((size_t)f * n + i) * 3]);
        }
    }
    return true;
}

// One pose against the reference; label for the print
static bool check_pose(const Rig* r, const AnimXf* pose, const double* ang, const char* label, bool* caught_cut8, bool* caught_cut16) {
    uint32_t n = r->n;
    float(*rows)[3][4] = malloc(sizeof(float[3][4]) * n);
    double(*pw)[3] = malloc(sizeof(double[3]) * n);
    bool ok = rows && pw;
    if (ok) {
        const float id[3][4] = { { 1, 0, 0, 0 }, { 0, 1, 0, 0 }, { 0, 0, 1, 0 } };
        anim_world(r->m, pose, id, rows);
        double worst;
        ok = ref_world(n, 0, ang, pw);
        uint32_t bad = ok ? cmp_world(n, (const float(*)[3][4])rows, (const double(*)[3])pw, &worst) : 1u;
        printf("[RealEngine] bones: %u bones, %s: %u bones off the reference (worst %.2e of the size)\n", n, label, bad, ok ? worst : 0.0);
        if (bad) printf("[RealEngine] FAIL: bones: %u bones, %s: the world pose differs from the reference\n", n, label), ok = false;
        // the measure of the test itself: the reference built with the parent index cut must NOT match
        for (int c = 0; c < 2 && caught_cut8; c++) {
            int cut = c ? 16 : 8;
            double w2;
            if (!ref_world(n, cut, ang, pw)) continue;
            uint32_t bad2 = cmp_world(n, (const float(*)[3][4])rows, (const double(*)[3])pw, &w2);
            if (bad2) *(c ? caught_cut16 : caught_cut8) = true;
        }
    }
    free(rows), free(pw);
    return ok;
}

static bool rig_cpu(uint32_t n, const char* content_dir) {
    bool ok = true;
    Rig r;
    double t0 = re_time_seconds();
    if (!rig_make(&r, n, n == 2000 ? "BonesRig2000" : "BonesRig40000")) return printf("[RealEngine] FAIL: bones: a rig of %u bones was not made\n", n), false;
    printf("[RealEngine] bones: rig of %u bones made in %.1f ms (a skeleton's block %.2f MB, scratch of every thread %.1f MB)\n", n,
           (re_time_seconds() - t0) * 1e3, (double)anim_bones_memory(n, 0, 0) / 1048576.0,
           (double)anim_bone_stats()->scratch_bytes / 1048576.0);
    AnimXf *p0 = malloc(sizeof(AnimXf) * n), *p1 = malloc(sizeof(AnimXf) * n), *pb = malloc(sizeof(AnimXf) * n);
    double *a0 = malloc(sizeof(double) * n), *a1 = malloc(sizeof(double) * n), *ab = malloc(sizeof(double) * n);
    if (!p0 || !p1 || !pb || !a0 || !a1 || !ab) return printf("[RealEngine] FAIL: bones: no memory for the poses\n"), false;
    for (uint32_t i = 0; i < n; i++) {
        a0[i] = (double)ang0(i), a1[i] = (double)ang1(i);
        // (nlerp of the two half-angle quaternions, as anim_blend does)
        double s0 = sin(a0[i] * 0.5), c0 = cos(a0[i] * 0.5), s1 = sin(a1[i] * 0.5), c1 = cos(a1[i] * 0.5);
        ab[i] = 2.0 * atan2(s0 + s1, c0 + c1);
    }
    uint32_t grows0 = anim_bone_stats()->scratch_grows, full0 = anim_bone_stats()->scratch_full;
    double ts = re_time_seconds();
    anim_sample(&r.s, r.m, 0.0f, p0);
    double sample_ms = (re_time_seconds() - ts) * 1e3;
    anim_sample(&r.s, r.m, 10.0f, p1); // (past the end: the last frame)
    anim_blend(p0, p1, 0.5f, n, pb);
    bool c8 = false, c16 = false;
    ok &= check_pose(&r, p0, a0, "clip frame 0", &c8, &c16);
    ok &= check_pose(&r, p1, a1, "clip frame 1", NULL, NULL);
    ok &= check_pose(&r, pb, ab, "blend 50%", NULL, NULL);
    printf("[RealEngine] bones: %u bones: the 8-bit parent index is caught %d, the 16-bit one %d (a test that misses it is no test)\n", n, c8, c16);
    if (!c8 || (n > 32768u && !c16)) printf("[RealEngine] FAIL: bones: %u bones: a truncated parent index was not caught by the reference\n", n), ok = false;
    // the bind inverse: bind_world x bind_inv is the identity on every bone, bones past 255 and 32767 included
    {
        double worst = 0.0;
        for (uint32_t i = 0; i < n; i++) {
            const float(*w)[4] = r.m->bind_world[i];
            const float(*v)[4] = r.m->bind_inv[i];
            for (int a = 0; a < 3; a++)
                for (int b = 0; b < 4; b++) {
                    double s = (b == 3 ? (double)w[a][3] : 0.0);
                    for (int k = 0; k < 3; k++) s += (double)w[a][k] * (double)v[k][b];
                    // (w x v with the affine rows: [R t] x [R' t'] = [R R', R t' + t])
                    double e = fabs(s - (a == b ? 1.0 : 0.0)) / (1.0 + fabs((double)w[a][3]));
                    worst = fmax(worst, e);
                }
        }
        printf("[RealEngine] bones: %u bones: bind x bind inverse, worst error %.2e\n", n, worst);
        if (!(worst < 5e-3)) printf("[RealEngine] FAIL: bones: %u bones: the bind inverse is wrong\n", n), ok = false;
    }
    // the skeleton copied: equal and independent
    {
        SkelMesh* c = calloc(1, sizeof *c);
        bool cp = c && anim_skel_copy(c, r.m) == ANIM_BONES_OK;
        bool same = cp && c->nbones == n && c->bones != r.m->bones && !memcmp(c->bones, r.m->bones, sizeof(AnimBone) * n) &&
                    !memcmp(c->bind_world, r.m->bind_world, sizeof(float[3][4]) * n) && !memcmp(c->bind_inv, r.m->bind_inv, sizeof(float[3][4]) * n);
        bool indep = false;
        if (cp) {
            c->bones[n - 1].parent = 7;
            indep = r.m->bones[n - 1].parent == parent_of(n - 1, 0);
        }
        printf("[RealEngine] bones: %u bones: skeleton copy equal %d, independent block %d\n", n, same, indep);
        if (!same || !indep) printf("[RealEngine] FAIL: bones: %u bones: the skeleton copy is not a deep copy\n", n), ok = false;
        if (c) anim_skel_release(c), free(c);
    }
    // saved and opened again (.rskm and .ranim: JSON by bone name): the same pose out of what is read
    {
        char dir[700], vm[256], vs[256];
        snprintf(dir, sizeof dir, "%s/BonesTest", content_dir);
        re_make_dirs(dir);
        snprintf(vm, sizeof vm, "/Content/BonesTest/SK_Rig%u.rskm", n);
        snprintf(vs, sizeof vs, "/Content/BonesTest/A_Rig%u.ranim", n);
        char pm[800], ps[800];
        anim_disk_of(vm, pm, sizeof pm), anim_disk_of(vs, ps, sizeof ps);
        snprintf(r.m->path, sizeof r.m->path, "%s", pm);
        snprintf(r.s.path, sizeof r.s.path, "%s", ps);
        double tf0 = re_time_seconds();
        bool sv = anim_mesh_save(r.m) && anim_seq_save(&r.s);
        double tf1 = re_time_seconds();
        SkelMesh* m2 = sv ? anim_mesh_load(vm) : NULL;
        double tf2 = re_time_seconds();
        AnimSeq* s2 = sv ? anim_seq_load(vs) : NULL;
        double tf3 = re_time_seconds();
        const RigInfo* rgi = m2 ? rig_info(m2) : NULL;
        if (rgi) printf("[RealEngine] bones: %u bones: rig_detect took %.0f ms of the .rskm read\n", n, rgi->ms);
        // (the loaders were quadratic in the bones: 40000 took 62 s before the fix: the limits are the proof it stays linear-ish)
        double read_ms = (tf2 - tf1) * 1e3, limit_ms = n <= 4000u ? 1500.0 : 20000.0;
        if (read_ms > limit_ms) printf("[RealEngine] FAIL: bones: %u bones: the .rskm read took %.0f ms (limit %.0f): a search of every bone for each bone\n", n, read_ms, limit_ms), ok = false;
        if (((tf3 - tf2) * 1e3) > limit_ms) printf("[RealEngine] FAIL: bones: %u bones: the .ranim read took too long\n", n), ok = false;
        printf("[RealEngine] bones: %u bones: save %.0f ms, .rskm read %.0f ms, .ranim read %.0f ms\n", n, (tf1 - tf0) * 1e3, (tf2 - tf1) * 1e3, (tf3 - tf2) * 1e3);
        bool same = m2 && s2 && m2->nbones == n && s2->ntracks == n && s2->nframes == 2;
        for (uint32_t i = 0; same && i < n; i++)
            same = m2->bones[i].parent == r.m->bones[i].parent && !strcmp(m2->bones[i].name, r.m->bones[i].name) &&
                   fabsf(m2->bones[i].bind.t[0] - r.m->bones[i].bind.t[0]) < 1e-3f && !strcmp(s2->track_bone[i], r.s.track_bone[i]);
        bool pose = false;
        if (same) {
            snprintf(s2->skeleton, sizeof s2->skeleton, "%s", m2->name);
            AnimXf* q = malloc(sizeof(AnimXf) * n);
            if (q) {
                anim_sample(s2, m2, 10.0f, q);
                Rig view = r;
                view.m = m2;
                // (the reference's angles for frame 1 through the quantized file: the rot rounded to 1e-5)
                pose = check_pose(&view, q, a1, "clip frame 1 read from the files", NULL, NULL);
                view.m = NULL;
                free(q);
            }
        }
        printf("[RealEngine] bones: %u bones: .rskm + .ranim saved %d, read equal %d, the pose from the files right %d\n", n, sv, same, pose);
        if (!sv || !same || !pose) printf("[RealEngine] FAIL: bones: %u bones: saved files do not open equal\n", n), ok = false;
    }
    // frames: the scratch never full and never grown, 300 samples + worlds of the 2000-bone rig (a few of the 40000)
    {
        float(*rows)[3][4] = malloc(sizeof(float[3][4]) * n);
        int frames = n <= 4000u ? 300 : 6;
        const float id[3][4] = { { 1, 0, 0, 0 }, { 0, 1, 0, 0 }, { 0, 0, 1, 0 } };
        double t1 = re_time_seconds();
        for (int f = 0; rows && f < frames; f++) {
            anim_sample(&r.s, r.m, 0.0f, p0);
            anim_blend(p0, p1, (float)(f % 10) * 0.1f, n, pb);
            anim_world(r.m, pb, id, rows);
        }
        double per = (re_time_seconds() - t1) * 1e3 / frames;
        free(rows);
        const AnimBoneStats* st = anim_bone_stats();
        printf("[RealEngine] bones: %u bones: sample (first, with its track map) %.2f ms, then sample + blend + world %.3f ms a pose; scratch grown %u -> %u, full %u -> %u\n",
               n, sample_ms, per, grows0, st->scratch_grows, full0, st->scratch_full);
        if (st->scratch_grows != grows0 || st->scratch_full != full0) printf("[RealEngine] FAIL: bones: %u bones: the scratch grew or filled during the frames\n", n), ok = false;
    }
    free(p0), free(p1), free(pb), free(a0), free(a1), free(ab);
    rig_free(&r);
    printf("[RealEngine] bones: %u bones: all the checks took %.2f s\n", n, re_time_seconds() - t0);
    return ok;
}

// A text .rskm / .ranim with `count` bones (names only: the loaders refuse over the limit before reading the rest)
static bool write_big(const char* path, bool rskm, uint32_t count) {
    FILE* f = re_fopen(path, "wb");
    if (!f) return false;
    if (rskm) fprintf(f, "{\"version\":1,\"bones\":[");
    else fprintf(f, "{\"version\":1,\"skeleton\":\"Big\",\"fps\":30,\"frames\":1,\"loop\":false,\"tracks\":[");
    for (uint32_t i = 0; i < count; i++) {
        if (i) fputc(',', f);
        if (rskm) fprintf(f, "{\"name\":\"b%u\",\"parent\":%d}", i, i ? (int)i - 1 : -1);
        else fprintf(f, "{\"bone\":\"b%u\",\"rot\":[0,0,0,1],\"pos\":[0,0,0]}", i);
    }
    fprintf(f, rskm ? "],\"parts\":[]}" : "],\"notifies\":[]}");
    return fclose(f) == 0;
}

static bool over_limit_cpu(const char* content_dir) {
    bool ok = true;
    char msg[400];
    uint32_t refused0 = anim_bone_stats()->refused;
    bool chk = anim_bones_check(ANIM_BONE_LIMIT) == ANIM_BONES_OK && anim_bones_check(65536u) == ANIM_BONES_OVER_LIMIT && anim_bones_check(100000u) == ANIM_BONES_OVER_LIMIT;
    anim_bones_err_text(ANIM_BONES_OVER_LIMIT, "Giant", 65536u, msg, sizeof msg);
    bool text = strstr(msg, "65536") && strstr(msg, "65535") && strstr(msg, "Giant");
    SkelMesh* m = calloc(1, sizeof *m);
    bool res = m && anim_skel_reserve(m, 65536u) == ANIM_BONES_OVER_LIMIT && !m->bones;
    free(m);
    char dir[700];
    snprintf(dir, sizeof dir, "%s/BonesTest", content_dir);
    re_make_dirs(dir);
    char pm[800], ps[800], ps2[800];
    snprintf(pm, sizeof pm, "%s/SK_Over.rskm", dir), snprintf(ps, sizeof ps, "%s/A_Over.ranim", dir), snprintf(ps2, sizeof ps2, "%s/A_Edge.ranim", dir);
    bool w1 = write_big(pm, true, 65536u), w2 = write_big(ps, false, 65536u), w3 = write_big(ps2, false, 65535u);
    printf("[RealEngine] bones: 65536 bones: the files written %d %d %d; the loaders say:\n", w1, w2, w3);
    SkelMesh* lm = w1 ? anim_mesh_load("/Content/BonesTest/SK_Over.rskm") : (SkelMesh*)1;
    AnimSeq* ls = w2 ? anim_seq_load("/Content/BonesTest/A_Over.ranim") : (AnimSeq*)1;
    AnimSeq* le = w3 ? anim_seq_load("/Content/BonesTest/A_Edge.ranim") : NULL; // (65535: the limit itself reads)
    bool refused = !lm && !ls;
    bool edge = le && le->ntracks == 65535u;
    printf("[RealEngine] bones: 65536: check %d, message \"%s\" (text right %d), reserve refused %d, .rskm refused %d, .ranim refused %d; 65535 tracks read %d; refused count %u -> %u\n",
           chk, msg, text, res, !lm, !ls, edge, refused0, anim_bone_stats()->refused);
    if (!chk || !text || !res || !refused || !edge || anim_bone_stats()->refused <= refused0)
        printf("[RealEngine] FAIL: bones: 65536 bones were not refused cleanly (or 65535 not accepted)\n"), ok = false;
    return ok;
}

bool bones_cpu_check(const char* scratch_dir) {
    bool ok = true;
    char content[700];
    snprintf(content, sizeof content, "%s/Content", scratch_dir);
    re_make_dirs(content);
    anim_init(content, false);
    ok &= rig_cpu(2000u, content);
    ok &= rig_cpu(40000u, content);
    ok &= over_limit_cpu(content);
    char sk[700];
    snprintf(sk, sizeof sk, "%s/skin", scratch_dir);
    bool sf = skin_format_selftest(sk); // (the .rmesh v7 (bones past 255 and 40000), the v6 skin opened converted, damaged weights refused)
    printf("[RealEngine] bones: the skin format (v7 written / read, v6 opened converted): %s\n", sf ? "ok" : "FAIL");
    ok &= sf;
    if (ok) printf("[RealEngine] bones_unlimited: ok\n");
    return ok;
}

