// (2026-12-02, no bone limit, stage E5) The GPU part of the no-limit bones tests (the CPU part: bones_test.c, in the render library):
// --bones-gpu-test (the suite's bones_unlimited_gpu) and --bones-tiger-test (bones_tiger), in the editor's executable (they import).
//   bones_gpu_test: a .tlend of 2000 bones imported (4 deforming bones: 3, 300, 1100, 1999, weights across all of them), its skin bent by
//   the GPU from a posed clip (sampled + blended) read back and compared with the CPU's own skinning of the same palette; the same with
//   every bone index cut to 8 bits is measurably different; the .rmesh v7 and the .rskm read again equal; a 65536-bone .tlend refused with
//   the message and no crash; then 100 characters of a 600-bone rig: anim_update's ms, the palette's MB, the ms a character costs.
//   bones_tiger: the same GPU against CPU comparison on the real rig (the Tiger's 554 bones, imported with --import).
#include <math.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include "anim.h"
#include "anim_bones.h"
#include "components.h"
#include "ecs.h"
#include "editor.h"
#include "i18n.h"
#include "mesh_build.h"
#include "platform.h"
#include "platform_files.h"
#include "render.h"
#include "skin_format.h"
#include "vkctx.h"


#define PI_F 3.14159265f


#define GR_DEFORM 4
static uint32_t deform_of(uint32_t n, int k) {
    const uint32_t d[GR_DEFORM] = { 3u, n * 3u / 20u, n * 11u / 20u, n - 1u };
    return d[k];
}

// The rig as a Tlender scene (the format of tests/data/import/make_rig_many.py): a tree of n bones (parent (i-1)/2), the last 4
// (3, 15%, 55%, n-1) weigh a strip of 4 quads (the weights run across all four) and an action turns them
static bool write_rig_tlend(const char* path, uint32_t n, const char* obj) {
    FILE* f = re_fopen(path, "wb");
    if (!f) return false;
    fprintf(f, "TLENDER 90\nanim 1 12 1 24\nmeshes 1\nmesh 10 4\n");
    for (int x = 0; x < 5; x++) fprintf(f, "v %d 0 0\nv %d 0 1\n", x, x);
    for (int c = 0; c < 4; c++)
        fprintf(f, "f 4 %d %d %d %d\nt 0 %g 0 %g 1 %g 1 %g 0\n", 2 * c, 2 * c + 1, 2 * c + 3, 2 * c + 2, c * 0.25, c * 0.25, (c + 1) * 0.25, (c + 1) * 0.25);
    // per deforming bone its vertices and weights: col 0 {d0}, col 1 {d0 d1}, col 2 {d1 d2}, col 3 {d2 d3}, col 4 all four
    static const float wt[GR_DEFORM][5] = { { 1, 0.5f, 0, 0, 0.25f }, { 0, 0.5f, 0.5f, 0, 0.25f }, { 0, 0, 0.5f, 0.5f, 0.25f }, { 0, 0, 0, 0.5f, 0.25f } };
    fprintf(f, "vgroups %d 0\n", GR_DEFORM);
    for (int k = 0; k < GR_DEFORM; k++) {
        fprintf(f, "vg %d b%u\nw", k, deform_of(n, k));
        for (int x = 0; x < 5; x++)
            if (wt[k][x] > 0) fprintf(f, " %d %g %d %g", 2 * x, wt[k][x], 2 * x + 1, wt[k][x]);
        fprintf(f, "\n");
    }
    fprintf(f, "materials 0\nactions 1\naction %d 0 0 0 0 0 Spin\n", GR_DEFORM);
    for (int k = 0; k < GR_DEFORM; k++)
        fprintf(f, "fc 3 2\nfb b%u\nk 1 0 0 0 0 0 1\nk 11 %g 0 0 0 0 1\n", deform_of(n, k), 0.35 + 0.1 * k);
    fprintf(f, "armatures 1\narmature %u 0 0 0 0 0 0\n", n);
    for (uint32_t i = 0; i < n; i++) {
        int k;
        for (k = 0; k < GR_DEFORM && deform_of(n, k) != i; k++) {}
        float hx = k < GR_DEFORM ? (k == 0 ? 0.0f : k == 1 ? 1.5f : k == 2 ? 2.5f : 4.0f) : (float)(i % 40) * 0.05f;
        float hz = k < GR_DEFORM ? 0.0f : 0.1f + (float)(i / 40u % 40u) * 0.05f;
        fprintf(f, "bone %d %g 0 %g %g 0 %g 0 0 0 0 0 0 0 0 0 0 0 b%u\npose 0 0 0 1 0 0 0 1 1 1\n", i ? (int)((i - 1u) / 2u) : -1, hx, hz, hx, hz + 0.5f, i);
    }
    fprintf(f, "objects 2 active 0\no 3 -1 0 0 0 0 0 0 1 1 1 0.8 0.8 0.8 1 0 50 1000 1 1 1 0.100000001 %s\nslots 0 0 0\narm 0\nanim -1 1 1 0\n", obj);
    fprintf(f, "o 0 0 0 0 0 0 0 0 1 1 1 0.8 0.8 0.8 1 0 50 1000 1 1 1 0.100000001 Strip%s\nslots 0 0 0\nmodifier 1 0 Armature\n", obj);
    fprintf(f, "collections 2 0 1\ncol -1 -1 0 0 0 0 0 1 0 0 0\ncoln Scene Collection\ncol 0 0 0 0 1 1 0 1 0 0 0\ncoln Strip\ncl 1 2\nend\n");
    return fclose(f) == 0;
}

typedef struct GpuTest {
    int mode;           // 1: the made rigs, 2: the Tiger
    bool ok, done;
    int state, frames, wait;
    char dir[600];
    SkelMesh *sk, *sk600;
    uint32_t nb;
    Entity actor;
    AnimXf* pose;
    float (*gpu)[3];
    uint32_t cap;
    double ms_sum, ms_max, cpu_sum;
    int ms_n;
    Entity crowd[100];
    uint32_t ncrowd;
    double eight_ms;
    int single_n;
    double single_sum;
} GpuTest;
static GpuTest G;

typedef struct Found { char path[800]; bool any; } Found;
static void walk_skin(void* user, const ReDirEntry* e);
typedef struct WalkCtx { char dir[800]; Found* out; } WalkCtx;
static void find_rmesh(const char* dir, Found* out) {
    WalkCtx c;
    snprintf(c.dir, sizeof c.dir, "%s", dir);
    c.out = out;
    re_dir_walk(dir, walk_skin, &c);
}
static void walk_skin(void* user, const ReDirEntry* e) {
    WalkCtx* c = user;
    if (c->out->any) return;
    char p[800];
    snprintf(p, sizeof p, "%s/%s", c->dir, e->name);
    if (e->is_dir) {
        find_rmesh(p, c->out);
        return;
    }
    size_t l = strlen(e->name);
    if (l < 7 || strcmp(e->name + l - 6, ".rmesh")) return;
    FILE* f = re_fopen(p, "rb");
    RMeshHeader h;
    bool skin = f && fread(&h, sizeof h, 1, f) == 1 && h.magic == RMESH_MAGIC && (h.flags & RMESH_SKINNED);
    if (f) fclose(f);
    if (skin) snprintf(c->out->path, sizeof c->out->path, "%s", p), c->out->any = true;
}

static const AnimSeq* seq_in(const char* folder) {
    for (uint32_t i = 0; i < anim_seq_count(); i++) {
        const AnimSeq* s = anim_seq_at(i);
        if (s && strstr(s->path, folder)) return s;
    }
    return NULL;
}

static Entity actor_of(World* w, const SkelMesh* sk) {
    for (uint32_t s = 1; s < w->slot_count; s++) {
        Entity e = ecs_entity_at(w, s);
        const CSkeletalMesh* c = e ? ecs_get(w, e, COMP_SKELETAL_MESH) : NULL;
        if (c && c->mesh == sk->hash) return e;
    }
    return ENTITY_NONE;
}

// The weights each bone has in the skins (CPU copy in the renderer), the bones past 255 / 1000 among them
typedef struct SkinStat { uint64_t w255, w1000, total; uint32_t nverts, maxbone; } SkinStat;
static bool skin_stat(const SkelMesh* sk, SkinStat* st) {
    memset(st, 0, sizeof *st);
    for (uint32_t k = 0; k < sk->nskins; k++) {
        const GpuVertex* v = NULL;
        const uint32_t* idx = NULL;
        uint32_t first = 0, count = 0;
        int32_t off = 0;
        render_mesh_cpu(sk->skins[k].mesh, &v, &idx, &first, &count, &off);
        const uint32_t* sw = render_mesh_skin_weights(sk->skins[k].mesh);
        if (!v || !idx || !sw) return false;
        uint32_t top = 0;
        for (uint32_t i = 0; i < count; i++)
            if (idx[first + i] >= top) top = idx[first + i] + 1u;
        uint8_t* seen = calloc(top ? top : 1u, 1); // (each vertex once, as the file's list has it)
        if (!seen) return false;
        for (uint32_t i = 0; i < count; i++) {
            if (seen[idx[first + i]]) continue;
            seen[idx[first + i]] = 1;
            SkinInfl si;
            skin_unpack16(v[(int64_t)idx[first + i] + off].uv2, sw[idx[first + i]], &si);
            for (int q = 0; q < 4; q++)
                if (si.w[q]) {
                    st->total += si.w[q];
                    if (si.bone[q] > 255u) st->w255 += si.w[q];
                    if (si.bone[q] > 1000u) st->w1000 += si.w[q];
                    if (si.bone[q] > st->maxbone) st->maxbone = si.bone[q];
                }
            st->nverts++;
        }
        free(seen);
    }
    return true;
}

// The GPU's skin of `actor` against the CPU's skinning with its palette (bones as read: 16 bits; cut: the old 8 bits). Returns the
// worst error (cm) in *worst and in *cut_worst (the cut index: must be wrong), the most a vertex moved from its bind in *moved
static bool skin_compare(VkCtx* vk, World* w, Entity actor, const SkelMesh* sk, double* worst, double* cut_worst, double* moved, uint32_t* nv_out) {
    uint32_t nb = 0, ver = 0;
    const float(*pal)[3][4] = anim_skin_palette(actor, &nb, &ver);
    if (!pal || nb != sk->nbones) return false;
    uint32_t n = render_skin_readback(vk, w, actor, G.gpu, G.cap);
    if (!n) return false;
    const GpuVertex* v = NULL;
    const uint32_t* idx = NULL;
    uint32_t first = 0, count = 0;
    int32_t off = 0;
    render_mesh_cpu(sk->skins[0].mesh, &v, &idx, &first, &count, &off);
    const uint32_t* sw = render_mesh_skin_weights(sk->skins[0].mesh);
    if (!v || !sw) return false;
    *worst = *cut_worst = *moved = 0.0;
    for (uint32_t j = 0; j < n; j++) {
        SkinInfl si;
        skin_unpack16(v[(int64_t)j + off].uv2, sw[j], &si);
        double e[2][3] = { { 0, 0, 0 }, { 0, 0, 0 } }; // (0: 16 bit, 1: cut to 8 bits)
        const float* p = v[(int64_t)j + off].pos;
        for (int q = 0; q < 4; q++) {
            if (!si.w[q] || si.bone[q] >= nb) continue;
            for (int c = 0; c < 2; c++) {
                uint32_t b = c ? (si.bone[q] & 0xFFu) : si.bone[q];
                if (b >= nb) continue;
                for (int r = 0; r < 3; r++)
                    e[c][r] += (double)si.w[q] / 255.0 * ((double)pal[b][r][0] * p[0] + (double)pal[b][r][1] * p[1] + (double)pal[b][r][2] * p[2] + (double)pal[b][r][3]);
            }
        }
        for (int r = 0; r < 3; r++) {
            double mag = fabs(e[0][r]);
            double d = fabs((double)G.gpu[j][r] - e[0][r]) - 2e-5 * mag;
            if (d > *worst) *worst = d;
            double dc = fabs((double)G.gpu[j][r] - e[1][r]) - 2e-5 * mag;
            if (dc > *cut_worst) *cut_worst = dc;
        }
        double mv = sqrt(pow((double)G.gpu[j][0] - p[0], 2) + pow((double)G.gpu[j][1] - p[1], 2) + pow((double)G.gpu[j][2] - p[2], 2));
        if (mv > *moved) *moved = mv;
    }
    *nv_out = n;
    return true;
}

static bool import_rig(Editor* ed, uint32_t n, const char* obj) {
    char path[800];
    snprintf(path, sizeof path, "%s/%s.tlend", G.dir, obj);
    if (!write_rig_tlend(path, n, obj)) return printf("[RealEngine] FAIL: bones: %s.tlend not written\n", obj), false;
    char folder[128];
    snprintf(folder, sizeof folder, "/Content/%s", obj);
    double t0 = re_time_seconds();
    bool ok = editor_import_tlend(ed, path, folder, true);
    printf("[RealEngine] bones: %s imported (%u bones) %d in %.0f ms\n", obj, n, ok, (re_time_seconds() - t0) * 1e3);
    return ok;
}

// A glTF of n joints (the tree (i - 1) / 2) listed in the skin in REVERSE order (a child before its parent), every 100th node named
// "dup": the importer must put the parents first and make the names unique. One triangle weighted across joints 5, 700, 1500, n - 1
// (their indices in the skin's list). Written as <dir>/<name>.gltf + .bin
static bool write_big_gltf(const char* dir, const char* name, uint32_t n) {
    char pj[800], pb[800];
    snprintf(pj, sizeof pj, "%s/%s.gltf", dir, name), snprintf(pb, sizeof pb, "%s/%s.bin", dir, name);
    size_t off_ibm = 116, total = off_ibm + (size_t)n * 64u;
    uint8_t* bin = calloc(1, total);
    if (!bin) return false;
    float pos[9] = { 0, 0, 0, 0.5f, 0, 0, 0, 0.5f, 0 };
    memcpy(bin, pos, sizeof pos);
    uint16_t jn[12] = { 5, 700, 0, 0, 1500, (uint16_t)(n - 1u), 0, 0, 700, 1500, (uint16_t)(n - 1u), 5 };
    memcpy(bin + 36, jn, sizeof jn);
    float wt[12] = { 0.5f, 0.5f, 0, 0, 0.5f, 0.5f, 0, 0, 0.25f, 0.25f, 0.25f, 0.25f };
    memcpy(bin + 60, wt, sizeof wt);
    uint16_t ix[3] = { 0, 1, 2 };
    memcpy(bin + 108, ix, sizeof ix);
    for (uint32_t j = 0; j < n; j++) { // (joint j is node n - 1 - j; its world x is depth * 0.01: the node's translation is 0.01 in x)
        uint32_t node = n - 1u - j, depth = 0;
        for (uint32_t k = node; k > 0; k = (k - 1u) / 2u) depth++;
        float m[16] = { 1, 0, 0, 0, 0, 1, 0, 0, 0, 0, 1, 0, -0.01f * (float)depth, 0, 0, 1 };
        memcpy(bin + off_ibm + (size_t)j * 64u, m, sizeof m);
    }
    FILE* fb = re_fopen(pb, "wb");
    bool ok = fb && fwrite(bin, 1, total, fb) == total;
    if (fb) fclose(fb);
    free(bin);
    FILE* f = ok ? re_fopen(pj, "wb") : NULL;
    if (!f) return false;
    fprintf(f, "{\"asset\":{\"version\":\"2.0\"},\"scene\":0,\"scenes\":[{\"nodes\":[0,%u]}],\"nodes\":[", n);
    for (uint32_t i = 0; i < n; i++) {
        fprintf(f, "%s{\"name\":\"%s%u\",\"translation\":[0.01,0,0]", i ? "," : "", i % 100u == 0 ? "dup_" : "j", i % 100u == 0 ? 0u : i);
        if (2u * i + 1u < n) fprintf(f, ",\"children\":[%u%s", 2u * i + 1u, 2u * i + 2u < n ? "," : "");
        if (2u * i + 2u < n) fprintf(f, "%u", 2u * i + 2u);
        if (2u * i + 1u < n) fprintf(f, "]");
        fprintf(f, "}");
    }
    fprintf(f, ",{\"name\":\"BigMesh\",\"mesh\":0,\"skin\":0}],\"meshes\":[{\"primitives\":[{\"attributes\":{\"POSITION\":0,\"JOINTS_0\":1,\"WEIGHTS_0\":2},\"indices\":3}]}],");
    fprintf(f, "\"skins\":[{\"name\":\"BigGltf\",\"inverseBindMatrices\":4,\"skeleton\":0,\"joints\":[");
    for (uint32_t j = 0; j < n; j++) fprintf(f, "%s%u", j ? "," : "", n - 1u - j);
    fprintf(f, "]}],\"accessors\":[{\"bufferView\":0,\"componentType\":5126,\"count\":3,\"type\":\"VEC3\",\"min\":[0,0,0],\"max\":[0.5,0.5,0]},");
    fprintf(f, "{\"bufferView\":1,\"componentType\":5123,\"count\":3,\"type\":\"VEC4\"},{\"bufferView\":2,\"componentType\":5126,\"count\":3,\"type\":\"VEC4\"},");
    fprintf(f, "{\"bufferView\":3,\"componentType\":5123,\"count\":3,\"type\":\"SCALAR\"},{\"bufferView\":4,\"componentType\":5126,\"count\":%u,\"type\":\"MAT4\"}],", n);
    fprintf(f, "\"bufferViews\":[{\"buffer\":0,\"byteOffset\":0,\"byteLength\":36},{\"buffer\":0,\"byteOffset\":36,\"byteLength\":24},{\"buffer\":0,\"byteOffset\":60,\"byteLength\":48},");
    fprintf(f, "{\"buffer\":0,\"byteOffset\":108,\"byteLength\":6},{\"buffer\":0,\"byteOffset\":116,\"byteLength\":%u}],\"buffers\":[{\"uri\":\"%s.bin\",\"byteLength\":%zu}]}\n", n * 64u, name, total);
    return fclose(f) == 0;
}

// The glTF imported: n bones, parents before children, every name unique, the skin there
static bool gltf_check(Editor* ed, uint32_t n) {
    char dir[800];
    snprintf(dir, sizeof dir, "%s", G.dir);
    if (!write_big_gltf(dir, "BigGltf", n)) return printf("[RealEngine] FAIL: bones: the glTF was not written\n"), false;
    char path[900];
    snprintf(path, sizeof path, "%s/BigGltf.gltf", dir);
    double t0 = re_time_seconds();
    bool imp = editor_import_tlend(ed, path, "/Content/BigGltf", true);
    double ms = (re_time_seconds() - t0) * 1e3;
    SkelMesh* m = NULL;
    for (uint32_t i = 0; i < anim_mesh_count(); i++) {
        SkelMesh* c = anim_mesh_at(i);
        if (c && strstr(c->path, "BigGltf")) m = c;
    }
    bool ok = imp && m && m->nbones == n && m->nskins >= 1;
    uint32_t order_bad = 0, dup = 0;
    for (uint32_t i = 0; ok && i < m->nbones; i++) {
        if (m->bones[i].parent >= (AnimBoneId)i) order_bad++;
        for (uint32_t k = 0; k < i && !dup; k++) // (n is small here: 2000 x 2000 name tests, once)
            if (!strcmp(m->bones[k].name, m->bones[i].name)) dup++;
    }
    SkinStat st;
    bool have = m && skin_stat(m, &st);
    printf("[RealEngine] bones: glTF of %u joints (the skin lists them child first, 20 named alike) imported %d in %.0f ms: %u bones, parents before children: %d bad, repeated names: %u, weight on bones > 1000 %llu\n",
           n, imp, ms, m ? m->nbones : 0u, order_bad, dup, have ? (unsigned long long)st.w1000 : 0ull);
    if (!ok || order_bad || dup || !have || !st.w1000 || ms > 20000.0) printf("[RealEngine] FAIL: bones: the glTF of %u joints did not import whole\n", n), G.ok = false;
    return true;
}

bool bones_gpu_setup(Editor* ed, int mode) {
    memset(&G, 0, sizeof G);
    G.mode = mode, G.ok = true;
    char dir[600];
    if (!re_cache_dir(dir, sizeof dir)) return false;
    snprintf(G.dir, sizeof G.dir, "%s/bones_test", dir);
    re_make_dirs(G.dir);
    G.cap = 1u << 22;
    G.gpu = malloc(sizeof(float[3]) * G.cap);
    if (!G.gpu) return false;
    if (mode == 2) {
        // the Tiger imported by --import into /Content/Imported: the Skeletal Mesh with the most bones
        for (uint32_t i = 0; i < anim_mesh_count(); i++) {
            SkelMesh* m = anim_mesh_at(i);
            if (m && m->nskins && (!G.sk || m->nbones > G.sk->nbones)) G.sk = m;
        }
        if (!G.sk || G.sk->nbones != 554u) {
            printf("[RealEngine] FAIL: bones tiger: the Tiger has %u bones (554 expected: nothing pruned)\n", G.sk ? G.sk->nbones : 0u);
            G.ok = false, G.done = true;
        } else printf("[RealEngine] bones tiger: %s: %u bones, %u skins\n", G.sk->name, G.sk->nbones, G.sk->nskins);
        G.nb = G.sk ? G.sk->nbones : 0;
        return true;
    }
    // the rigs: 2000 (everything), 600 (the crowd), 65536 (refused)
    uint32_t refused0 = anim_bone_stats()->refused;
    if (!import_rig(ed, 2000u, "Big2000") || !import_rig(ed, 600u, "Big600")) G.ok = false;
    G.sk = anim_mesh_name("SK_Big2000");
    G.sk600 = anim_mesh_name("SK_Big600");
    if (!G.sk || G.sk->nbones != 2000u || !G.sk->nskins) {
        printf("[RealEngine] FAIL: bones: SK_Big2000 has %u bones, %u skins (2000 bones, a skin: nothing pruned)\n", G.sk ? G.sk->nbones : 0u, G.sk ? G.sk->nskins : 0u);
        G.ok = false, G.done = true;
        return true;
    }
    if (!G.sk600 || G.sk600->nbones != 600u || !G.sk600->nskins) printf("[RealEngine] FAIL: bones: SK_Big600 not imported with 600 bones\n"), G.ok = false;
    G.nb = G.sk->nbones;
    // 65536: refused with the message, nothing of it a Skeletal Mesh, no crash
    {
        import_rig(ed, 65536u, "Big65536");
        char msg[400];
        anim_bones_err_text(ANIM_BONES_OVER_LIMIT, "Big65536", 65536u, msg, sizeof msg);
        bool no_sk = !anim_mesh_name("SK_Big65536");
        printf("[RealEngine] bones: 65536 bones imported: Skeletal Mesh made %d (expect 0), refused count %u -> %u; the message: %s\n", !no_sk, refused0,
               anim_bone_stats()->refused, msg);
        if (!no_sk || anim_bone_stats()->refused <= refused0) printf("[RealEngine] FAIL: bones: the 65536-bone rig was not refused\n"), G.ok = false;
    }
    // the bones are the file's, in order, with the names
    for (int k = 0; k < GR_DEFORM; k++) {
        uint32_t d = deform_of(2000u, k);
        char nm[32];
        snprintf(nm, sizeof nm, "b%u", d);
        if (strcmp(G.sk->bones[d].name, nm)) printf("[RealEngine] FAIL: bones: bone %u is \"%s\" (\"%s\" expected)\n", d, G.sk->bones[d].name, nm), G.ok = false;
    }
    if (G.sk->bones[1999].parent != 999) printf("[RealEngine] FAIL: bones: bone 1999's parent is %d (999)\n", G.sk->bones[1999].parent), G.ok = false;
    gltf_check(ed, 2000u);
    // saved and opened again: .rskm (reload) and .rmesh v7 (the file's skin against the renderer's copy)
    {
        SkelMesh* keep = calloc(1, sizeof *keep);
        bool cp = keep && anim_skel_copy(keep, G.sk) == ANIM_BONES_OK;
        char vp[600];
        bool saved = cp && anim_mesh_vpath(G.sk, vp, sizeof vp) && anim_mesh_save(G.sk) && anim_mesh_reload(vp);
        SkelMesh* again = saved ? anim_mesh_name("SK_Big2000") : NULL;
        bool same = again && again->nbones == 2000u && again->nskins == G.sk->nskins;
        for (uint32_t i = 0; same && i < 2000u; i++)
            same = again->bones[i].parent == keep->bones[i].parent && !strcmp(again->bones[i].name, keep->bones[i].name) &&
                   fabsf(again->bones[i].bind.t[0] - keep->bones[i].bind.t[0]) < 1e-2f;
        printf("[RealEngine] bones: SK_Big2000 saved and read again equal %d (the 2000 bones, names, parents)\n", same);
        if (!same) printf("[RealEngine] FAIL: bones: the .rskm did not open equal\n"), G.ok = false;
        if (again) G.sk = again;
        if (keep) anim_skel_release(keep), free(keep);
        char disk[800];
        anim_disk_of("/Content/Big2000", disk, sizeof disk);
        Found fd = { 0 };
        find_rmesh(disk, &fd);
        MeshBuilt mb = { 0 };
        bool rd = fd.any && rmesh_read(fd.path, &mb, 1u << 20, 1u << 22);
        uint32_t ver = 0, flags = 0;
        if (fd.any) {
            FILE* f = re_fopen(fd.path, "rb");
            RMeshHeader h;
            if (f && fread(&h, sizeof h, 1, f) == 1) ver = h.version, flags = h.flags;
            if (f) fclose(f);
        }
        uint64_t fw255 = 0, fw1000 = 0;
        for (uint32_t i = 0; rd && i < mb.nv; i++) {
            SkinInfl si;
            skin_unpack16(mb.v[i].uv2, mb.skinw[i], &si);
            for (int q = 0; q < 4; q++)
                if (si.w[q]) {
                    if (si.bone[q] > 255u) fw255 += si.w[q];
                    if (si.bone[q] > 1000u) fw1000 += si.w[q];
                }
        }
        SkinStat st;
        bool have = skin_stat(G.sk, &st);
        printf("[RealEngine] bones: the skin's .rmesh v%u flags 0x%x: %u vertices; weight on bones > 255: file %llu, renderer %llu; > 1000: file %llu, renderer %llu; highest bone %u\n",
               ver, flags, rd ? mb.nv : 0u, (unsigned long long)fw255, (unsigned long long)st.w255, (unsigned long long)fw1000, (unsigned long long)st.w1000,
               have ? st.maxbone : 0u);
        // (a file's vertices are the renderer's: the same totals; the weights really are on bones past 255 and past 1000)
        if (!rd || ver != 7u || !(flags & RMESH_SKIN16) || !have || fw255 != st.w255 || fw1000 != st.w1000 || !st.w255 || !st.w1000 || st.maxbone != 1999u)
            printf("[RealEngine] FAIL: bones: the .rmesh v7 skin does not read back as the renderer has it (or has no weight past 1000)\n"), G.ok = false;
        mesh_built_free(&mb);
    }
    return true;
}

// r = p * q (x y z w)
static void qmul(const float p[4], const float q[4], float r[4]) {
    float t[4] = { p[3] * q[0] + p[0] * q[3] + p[1] * q[2] - p[2] * q[1], p[3] * q[1] - p[0] * q[2] + p[1] * q[3] + p[2] * q[0],
                   p[3] * q[2] + p[0] * q[1] - p[1] * q[0] + p[2] * q[3], p[3] * q[3] - p[0] * q[0] - p[1] * q[1] - p[2] * q[2] };
    float l = sqrtf(t[0] * t[0] + t[1] * t[1] + t[2] * t[2] + t[3] * t[3]);
    for (int k = 0; k < 4; k++) r[k] = t[k] / (l > 1e-9f ? l : 1.0f);
}
static void perturb(AnimXf* pose, uint32_t n, float amount) { // every bone turned a little more (about a per-bone axis)
    for (uint32_t b = 0; b < n; b++) {
        float a = amount * sinf((float)b * 1.7f + 0.3f), ax[3] = { sinf((float)b * 0.9f), cosf((float)b * 1.3f), sinf((float)b * 0.5f + 1.0f) };
        float l = sqrtf(ax[0] * ax[0] + ax[1] * ax[1] + ax[2] * ax[2]);
        if (l < 1e-6f) continue;
        float s = sinf(a * 0.5f) / l, q[4] = { ax[0] * s, ax[1] * s, ax[2] * s, cosf(a * 0.5f) };
        qmul(pose[b].q, q, pose[b].q);
    }
}

void bones_gpu_frame(Editor* ed, VkCtx* vk) {
    if (G.done) return;
    World* w = &ed->world;
    G.frames++;
    if (G.frames > 3000) {
        printf("[RealEngine] FAIL: bones: stuck in step %d\n", G.state);
        G.ok = false, G.done = true;
        return;
    }
    if (G.wait > 0) {
        G.wait--;
        return;
    }
    switch (G.state) {
    case 0: { // a posed clip on the actor (a clip sampled + blended, every bone turned a little): the pose the GPU skins with
        G.actor = actor_of(w, G.sk);
        if (G.actor == ENTITY_NONE) {
            printf("[RealEngine] FAIL: bones: no actor with the Skeletal Mesh\n");
            G.ok = false, G.done = true;
            return;
        }
        CTransform* t = ecs_get(w, G.actor, COMP_TRANSFORM);
        if (t) t->location[0] = 0.0f, t->location[1] = 0.0f, t->location[2] = 0.0f;
        ed->cam.pos[0] = 200.0f, ed->cam.pos[1] = -700.0f, ed->cam.pos[2] = 60.0f, ed->cam.yaw = 90.0f, ed->cam.pitch = 0.0f;
        G.pose = malloc(sizeof(AnimXf) * G.nb);
        AnimXf* b2 = malloc(sizeof(AnimXf) * G.nb);
        const AnimSeq* sq = seq_in(G.mode == 2 ? "Imported" : "Big2000");
        if (!G.pose || !b2) return;
        if (sq) {
            anim_sample(sq, G.sk, 0.12f, G.pose);
            anim_sample(sq, G.sk, 0.4f, b2);
            anim_blend(G.pose, b2, 0.5f, G.nb, G.pose);
        } else
            for (uint32_t b = 0; b < G.nb; b++) G.pose[b] = G.sk->bones[b].bind;
        free(b2);
        perturb(G.pose, G.nb, G.mode == 2 ? 0.30f : 0.05f);
        if (G.mode == 1) { // (the chains' deform bones turn a lot: the skin has something to show)
            for (int k = 0; k < GR_DEFORM; k++) {
                float a = 0.55f + 0.15f * (float)k, q[4] = { sinf(a * 0.5f), 0, 0, cosf(a * 0.5f) };
                qmul(G.pose[deform_of(G.nb, k)].q, q, G.pose[deform_of(G.nb, k)].q);
            }
        }
        if (!anim_pose_override(G.actor, G.pose, G.nb)) {
            printf("[RealEngine] FAIL: bones: the pose override was refused\n");
            G.ok = false, G.done = true;
            return;
        }
        G.state = 1, G.wait = 8;
        break;
    }
    case 1: { // the GPU's skin against the CPU's
        double worst = 0, cut = 0, moved = 0;
        uint32_t nv = 0;
        if (!skin_compare(vk, w, G.actor, G.sk, &worst, &cut, &moved, &nv)) {
            G.wait = 2;
            return; // (not bent yet)
        }
        SkinStat st;
        skin_stat(G.sk, &st);
        printf("[RealEngine] bones: %u bones: skin of %u vertices bent by the GPU vs the CPU: worst error %.4f cm; the same with the bone index cut to 8 bits: %.2f cm off (it must be wrong); most a vertex moved %.1f cm; weight past bone 255: %llu of %llu, past 1000: %llu\n",
               G.nb, nv, worst, cut, moved, (unsigned long long)st.w255, (unsigned long long)st.total, (unsigned long long)st.w1000);
        if (worst > 0.02) printf("[RealEngine] FAIL: bones: %u bones: the GPU's skin differs from the CPU's (%.4f cm)\n", G.nb, worst), G.ok = false;
        if (moved < 5.0) printf("[RealEngine] FAIL: bones: %u bones: the skin barely moved (%.2f cm): the pose is not applied\n", G.nb, moved), G.ok = false;
        if (G.mode == 1 && !(cut > 0.5)) printf("[RealEngine] FAIL: bones: the 8-bit index went unnoticed (%.2f cm): the test does not measure the bones past 255\n", cut), G.ok = false;
        // the palette: the pose's world x the bind inverse, by the engine's own chain
        {
            uint32_t nb = 0, ver = 0;
            const float(*pal)[3][4] = anim_skin_palette(G.actor, &nb, &ver);
            float(*wr)[3][4] = malloc(sizeof(float[3][4]) * G.nb);
            double pw = 0.0;
            if (pal && wr) {
                const float id[3][4] = { { 1, 0, 0, 0 }, { 0, 1, 0, 0 }, { 0, 0, 1, 0 } };
                anim_world(G.sk, G.pose, id, wr);
                for (uint32_t b = 0; b < G.nb; b++)
                    for (int r = 0; r < 3; r++)
                        for (int c = 0; c < 4; c++) {
                            double s = (c == 3 ? (double)wr[b][r][3] : 0.0);
                            for (int k = 0; k < 3; k++) s += (double)wr[b][r][k] * (double)G.sk->bind_inv[b][k][c];
                            double e = fabs(s - (double)pal[b][r][c]) / (1.0 + fabs(s));
                            if (e > pw) pw = e;
                        }
            }
            printf("[RealEngine] bones: palette of %u bones (%u asked) against world x bind inverse: worst %.2e\n", pal ? nb : 0u, G.nb, pw);
            if (!pal || nb != G.nb || pw > 1e-3) printf("[RealEngine] FAIL: bones: the palette is wrong\n"), G.ok = false;
            free(wr);
        }
        anim_pose_override(G.actor, NULL, 0);
        if (G.mode == 2) {
            G.done = true;
            return;
        }
        G.state = 2, G.wait = 2;
        break;
    }
    case 2: { // the crowd: 100 characters of 600 bones playing the clip
        if (!G.sk600) {
            G.done = true;
            return;
        }
        const AnimSeq* sq = seq_in("Big600");
        { // (the imported actors of the 2000 and 600 rigs leave: the measure is the 100 characters alone)
            for (uint32_t sl = 1; sl < w->slot_count; sl++) { // (every Skeletal Mesh actor the imports made)
                Entity e = ecs_entity_at(w, sl);
                if (e && ecs_get(w, e, COMP_SKELETAL_MESH)) ecs_destroy(w, e);
            }
        }
        for (uint32_t i = 0; i < 100u; i++) {
            Entity e = ecs_create(w, COMP_BIT(COMP_NAME) | COMP_BIT(COMP_TRANSFORM) | COMP_BIT(COMP_SKELETAL_MESH));
            if (e == ENTITY_NONE) break;
            snprintf(((CName*)ecs_get(w, e, COMP_NAME))->text, RE_NAME_MAX, "BoneCrowd%u", i);
            CTransform* t = ecs_get(w, e, COMP_TRANSFORM);
            t->location[0] = ((float)(i % 10u) - 5.0f) * 140.0f, t->location[1] = 500.0f + (float)(i / 10u) * 160.0f;
            t->flags = MOBILITY_MOVABLE;
            CSkeletalMesh* c = ecs_get(w, e, COMP_SKELETAL_MESH);
            c->mesh = G.sk600->hash, c->anim = sq ? sq->hash : 0, c->play_rate = 1.0f, c->loop = 1;
            G.crowd[G.ncrowd++] = e;
        }
        ed->cam.pos[0] = 0.0f, ed->cam.pos[1] = -900.0f, ed->cam.pos[2] = 500.0f, ed->cam.yaw = 90.0f, ed->cam.pitch = -18.0f;
        G.state = 3, G.wait = 90, G.frames = 0;
        break;
    }
    case 3: { // measure 150 frames
        const AnimStats* as = anim_stats();
        double cpu = 0;
        uint32_t sk = 0, bent = 0, verts = 0;
        render_skin_stats(&sk, &bent, &verts, &cpu);
        if (as->meshes) G.ms_sum += as->ms, G.ms_n++, G.cpu_sum += cpu;
        if (as->ms > G.ms_max) G.ms_max = as->ms;
        if (G.ms_n >= 150) {
            uint32_t nb = 0, ver = 0, with = 0;
            uint64_t bytes = 0;
            for (uint32_t i = 0; i < G.ncrowd; i++)
                if (anim_skin_palette(G.crowd[i], &nb, &ver)) with++, bytes += (uint64_t)nb * 48u;
            double mean = G.ms_sum / G.ms_n;
            printf("[RealEngine] bones: 100 characters of 600 bones: anim_update %.3f ms mean (max %.3f), %u meshes sampled last frame, %.3f ms a character; palette %.2f MB a frame (%u with one); the skins' CPU %.3f ms\n",
                   mean, G.ms_max, as->meshes, mean / (double)(as->meshes ? as->meshes : 1), (double)bytes / 1048576.0, with, G.cpu_sum / G.ms_n);
            if (with < 100u) printf("[RealEngine] FAIL: bones: only %u of the 100 characters have a palette\n", with), G.ok = false;
            if (mean > 1.0) printf("[RealEngine] FAIL: bones: 100 characters of 600 bones cost %.3f ms in anim_update (limit 1.0 ms)\n", mean), G.ok = false;
            // 8 characters (one task: the pose job serial, no worker's wake-up), then one: the difference is a character's own cost
            for (uint32_t i = 8; i < G.ncrowd; i++) ecs_destroy(w, G.crowd[i]);
            G.ncrowd = 8;
            G.state = 4, G.wait = 60, G.ms_n = 0, G.ms_sum = 0;
        }
        break;
    }
    case 4: { // 8 characters of 600 bones
        const AnimStats* as = anim_stats();
        if (as->meshes == 8u) G.single_sum += as->ms, G.single_n++;
        if (G.single_n >= 150) {
            G.eight_ms = G.single_sum / G.single_n;
            for (uint32_t i = 1; i < G.ncrowd; i++) ecs_destroy(w, G.crowd[i]);
            G.ncrowd = 1;
            G.state = 5, G.wait = 60, G.single_n = 0, G.single_sum = 0;
        }
        break;
    }
    case 5: { // one
        const AnimStats* as = anim_stats();
        if (as->meshes == 1u) G.single_sum += as->ms, G.single_n++;
        if (G.single_n >= 150) {
            double one = G.single_sum / G.single_n, own = (G.eight_ms - one) / 7.0;
            printf("[RealEngine] bones: 600-bone characters in anim_update, serial: 8 %.4f ms, 1 %.4f ms: each costs %.4f ms of CPU (limit 0.05 ms)\n", G.eight_ms, one, own);
            if (own > 0.05) printf("[RealEngine] FAIL: bones: a 600-bone character costs %.4f ms of CPU (limit 0.05 ms)\n", own), G.ok = false;
            G.done = true;
        }
        break;
    }
    }
}

bool bones_gpu_done(void) { return G.done; }

bool bones_gpu_check(Editor* ed) {
    (void)ed;
    if (!G.done) printf("[RealEngine] FAIL: bones: the test did not finish (step %d)\n", G.state), G.ok = false;
    free(G.pose), free(G.gpu);
    G.pose = NULL, G.gpu = NULL;
    if (G.ok) printf("[RealEngine] %s: ok\n", G.mode == 2 ? "bones_tiger" : "bones_unlimited_gpu");
    return G.ok;
}
