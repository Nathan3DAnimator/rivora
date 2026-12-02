// (2026-12-02, no bone limit, stage E3) --skin-format-test (the suite's skin_format, no GPU): a skin's vertex with 4 uint16 bones
// in uv2 and the weights in their own stream (skin_format.h) built, written as .rmesh v7 and read back the same (bones past 255
// and 40000 included), the sections too; a v6 skin (uint8 bones and weights in uv2) opens converted into the same memory form;
// a damaged weight block isn't read; a skin without its weights isn't written.
#include "skin_format.h"

#include <stddef.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include "mesh_build.h"
#include "platform.h"
#include "platform_files.h"
#include "render.h"

#define N 18 // a grid of N x N vertices: 2 * (N - 1)^2 triangles

// vertex id's influences (deterministic): bones past 255 and 40000, an unused slot, one weight on a bone alone
static void infl_of(uint32_t id, bool wide, SkinInfl* s) {
    uint32_t r = id * 2654435761u + 12345u;
    for (int k = 0; k < 4; k++) s->bone[k] = SKIN_BONE_NONE, s->w[k] = 0;
    int n = 1 + (int)(id % 4u);
    uint32_t left = 255;
    for (int k = 0; k < n; k++) {
        r = r * 1664525u + 1013904223u;
        uint32_t b = wide ? (k == 0 ? 40000u + id : (r >> 8) % 65000u) : (r >> 8) % 250u;
        s->bone[k] = (uint16_t)b;
        uint32_t w = k + 1 == n ? left : left / (uint32_t)(n - k);
        s->w[k] = (uint8_t)w;
        left -= w;
    }
}

static bool same_infl(const SkinInfl* a, const SkinInfl* b) {
    for (int k = 0; k < 4; k++)
        if (a->w[k] != b->w[k] || (a->w[k] && a->bone[k] != b->bone[k])) return false;
    return true;
}

// The grid as corners (one per triangle corner) with uv2 = bones, weights apart
static bool make_corners(bool wide, GpuVertex** out_v, uint32_t** out_w, uint32_t* ntri) {
    uint32_t nt = 2u * (N - 1u) * (N - 1u);
    GpuVertex* v = calloc((size_t)nt * 3u, sizeof *v);
    uint32_t* w = malloc(sizeof(uint32_t) * (size_t)nt * 3u);
    if (!v || !w) return free(v), free(w), false;
    uint32_t t = 0;
    for (uint32_t y = 0; y + 1 < N; y++)
        for (uint32_t x = 0; x + 1 < N; x++) {
            uint32_t q[2][3] = { { y * N + x, y * N + x + 1, (y + 1) * N + x }, { y * N + x + 1, (y + 1) * N + x + 1, (y + 1) * N + x } };
            for (int h = 0; h < 2; h++, t++)
                for (int k = 0; k < 3; k++) {
                    uint32_t id = q[h][k];
                    GpuVertex* g = &v[t * 3u + (uint32_t)k];
                    g->pos[0] = (float)(id % N) * 10.0f, g->pos[1] = (float)(id / N) * 10.0f, g->pos[2] = 0.0f;
                    g->uv[0] = (float)(id % N) / N, g->uv[1] = (float)(id / N) / N;
                    SkinInfl s;
                    infl_of(id, wide, &s);
                    skin_pack16(&s, g->uv2, &w[t * 3u + (uint32_t)k]);
                }
        }
    *out_v = v, *out_w = w, *ntri = nt;
    return true;
}

// Each vertex of m: its influences are the id's (the id from its position)
static bool check_mesh(const MeshBuilt* m, bool wide, const char* what) {
    if (!m->skinw || !(m->flags & RMESH_SKINNED) || (m->flags & RMESH_SKIN16)) return printf("[RealEngine] FAIL: skin_format: %s: flags/weights wrong\n", what), false;
    for (uint32_t i = 0; i < m->nv; i++) {
        uint32_t id = (uint32_t)(m->v[i].pos[1] / 10.0f + 0.5f) * N + (uint32_t)(m->v[i].pos[0] / 10.0f + 0.5f);
        SkinInfl want, got;
        infl_of(id, wide, &want);
        skin_unpack16(m->v[i].uv2, m->skinw[i], &got);
        if (!same_infl(&want, &got)) return printf("[RealEngine] FAIL: skin_format: %s: vertex %u (id %u) has other influences\n", what, i, id), false;
    }
    return true;
}

bool skin_format_selftest(const char* scratch) {
    bool ok = true;
    re_make_dirs(scratch);
    // 1. the layouts
    if (sizeof(GpuVertex) != 32 || sizeof(GpuSkinJob) != 80 || RMESH_VERSION != 7u)
        return printf("[RealEngine] FAIL: skin_format: the vertex is %zu bytes (32), the job %zu (80), the file version %u (7)\n", sizeof(GpuVertex),
                      sizeof(GpuSkinJob), (unsigned)RMESH_VERSION), false;
    // pack / unpack and the v6 conversion on their own
    {
        SkinInfl a = { { 7, 300, SKIN_BONE_NONE, 65534 }, { 100, 100, 0, 55 } }, b;
        float uv2[2];
        uint32_t w;
        skin_pack16(&a, uv2, &w);
        skin_unpack16(uv2, w, &b);
        bool same = same_infl(&a, &b) && b.bone[2] == SKIN_BONE_NONE;
        uint32_t o0 = 5u | 6u << 8 | 7u << 16 | 8u << 24, o1 = 200u | 55u << 8; // (v6: 4 bones uint8, then the weights; two unused)
        float v6[2];
        memcpy(&v6[0], &o0, 4), memcpy(&v6[1], &o1, 4);
        uint32_t w6;
        skin_from_v6(v6, &w6);
        SkinInfl c;
        skin_unpack16(v6, w6, &c);
        bool conv = c.bone[0] == 5 && c.bone[1] == 6 && c.w[0] == 200 && c.w[1] == 55 && c.bone[2] == SKIN_BONE_NONE && c.bone[3] == SKIN_BONE_NONE &&
                    c.w[2] == 0 && c.w[3] == 0;
        printf("[RealEngine] skin_format: pack/unpack %d, v6 conversion %d\n", same, conv);
        if (!same || !conv) printf("[RealEngine] FAIL: skin_format: the packing or the v6 conversion is wrong\n"), ok = false;
    }
    // 2. v7 written and read back (wide bones)
    GpuVertex* cv = NULL;
    uint32_t *cw = NULL, nt = 0;
    MeshBuilt mb = { 0 };
    char path[700];
    snprintf(path, sizeof path, "%s/Skin_v7.rmesh", scratch);
    bool built = make_corners(true, &cv, &cw, &nt) && mesh_build_skinned(cv, cw, nt, NULL, NULL, &mb);
    bool built_ok = built && check_mesh(&mb, true, "built");
    bool wrote = built && rmesh_write(path, &mb);
    uint32_t hdr[4] = { 0, 0, 0, 0 };
    {
        FILE* f = re_fopen(path, "rb");
        if (f) (void)(fread(hdr, 4, 4, f) == 4), fclose(f);
    }
    uint32_t flags = 0;
    {
        FILE* f = re_fopen(path, "rb");
        if (f && fseek(f, (long)offsetof(RMeshHeader, flags), SEEK_SET) == 0) (void)(fread(&flags, 4, 1, f) == 1);
        if (f) fclose(f);
    }
    bool hdr_ok = hdr[1] == 7u && (flags & RMESH_SKINNED) && (flags & RMESH_SKIN16);
    MeshBuilt rb = { 0 };
    bool read = wrote && rmesh_read(path, &rb, 1u << 20, 1u << 22);
    bool same = read && rb.nv == mb.nv && rb.ni == mb.ni && !memcmp(rb.v, mb.v, sizeof(GpuVertex) * mb.nv) && !memcmp(rb.idx, mb.idx, 4u * mb.ni) &&
                !memcmp(rb.skinw, mb.skinw, 4u * mb.nv) && check_mesh(&rb, true, "read back");
    printf("[RealEngine] skin_format: v7 built %d (%u vertices from %u triangles), written %d, header v%u flags %s, read back the same %d\n", built_ok,
           built ? mb.nv : 0u, nt, wrote, hdr[1], hdr_ok ? "SKINNED|SKIN16" : "WRONG", same);
    if (!built_ok || !wrote || !hdr_ok || !same) printf("[RealEngine] FAIL: skin_format: a v7 skin didn't write and read back the same\n"), ok = false;
    // 3. sections: two skins in a file
    {
        char sp[700];
        snprintf(sp, sizeof sp, "%s/Skin_sections.rmesh", scratch);
        MeshBuilt secs[2] = { mb, rb }, back[RMESH_MAX_SECTIONS];
        bool w2 = built && read && rmesh_write_sections(sp, secs, 2);
        uint32_t n = w2 ? rmesh_read_all(sp, back, RMESH_MAX_SECTIONS, 1u << 20, 1u << 22) : 0;
        bool s2 = n == 2;
        for (uint32_t k = 0; s2 && k < 2; k++) s2 = check_mesh(&back[k], true, "section") && back[k].nv == mb.nv;
        for (uint32_t k = 0; k < n; k++) mesh_built_free(&back[k]);
        printf("[RealEngine] skin_format: two skin sections written %d, read back %u, each right %d\n", w2, n, s2);
        if (!w2 || !s2) printf("[RealEngine] FAIL: skin_format: the sections of skins didn't read back\n"), ok = false;
    }
    // 4. a v6 file: uint8 bones and weights in uv2 (bones under 256), no weight block
    {
        GpuVertex *c6 = NULL, *vo = NULL;
        uint32_t* w6 = NULL, nt6 = 0;
        MeshBuilt m6 = { 0 };
        bool b6 = make_corners(false, &c6, &w6, &nt6) && mesh_build_skinned(c6, w6, nt6, NULL, NULL, &m6) && check_mesh(&m6, false, "v6 source");
        char p6[700];
        snprintf(p6, sizeof p6, "%s/Skin_v6.rmesh", scratch);
        vo = b6 ? malloc(sizeof(GpuVertex) * m6.nv) : NULL;
        bool w6ok = false;
        if (vo) {
            memcpy(vo, m6.v, sizeof(GpuVertex) * m6.nv);
            for (uint32_t i = 0; i < m6.nv; i++) { // (the old form)
                SkinInfl s;
                skin_unpack16(m6.v[i].uv2, m6.skinw[i], &s);
                uint32_t a = 0, b = 0;
                for (int k = 0; k < 4; k++) a |= (uint32_t)(s.w[k] ? s.bone[k] : 0u) << (8 * k), b |= (uint32_t)s.w[k] << (8 * k);
                memcpy(&vo[i].uv2[0], &a, 4), memcpy(&vo[i].uv2[1], &b, 4);
            }
            FILE* f = re_fopen(p6, "wb");
            RMeshHeader h = { RMESH_MAGIC, 6u, m6.nv, m6.ni, { m6.mn[0], m6.mn[1], m6.mn[2] }, { m6.mx[0], m6.mx[1], m6.mx[2] }, m6.area,
                              RMESH_SKINNED | RMESH_NO_ATLAS };
            w6ok = f && fwrite(&h, sizeof h, 1, f) == 1 && fwrite(&m6.lods, sizeof m6.lods, 1, f) == 1 &&
                   fwrite(vo, sizeof(GpuVertex), m6.nv, f) == m6.nv && fwrite(m6.idx, 4, m6.ni, f) == m6.ni;
            if (f) fclose(f);
        }
        MeshBuilt r6 = { 0 };
        bool o6 = w6ok && rmesh_read(p6, &r6, 1u << 20, 1u << 22);
        bool eq = o6 && r6.nv == m6.nv && !memcmp(r6.skinw, m6.skinw, 4u * m6.nv);
        for (uint32_t i = 0; eq && i < m6.nv; i++) eq = !memcmp(r6.v[i].uv2, m6.v[i].uv2, 8);
        eq = eq && check_mesh(&r6, false, "v6 converted");
        // the same through the sections' reader and written again as v7
        char p7[700];
        snprintf(p7, sizeof p7, "%s/Skin_v6_as_v7.rmesh", scratch);
        bool again = eq && rmesh_write(p7, &r6);
        MeshBuilt r7 = { 0 };
        again = again && rmesh_read(p7, &r7, 1u << 20, 1u << 22) && !memcmp(r7.skinw, m6.skinw, 4u * m6.nv) && check_mesh(&r7, false, "v6 saved as v7");
        printf("[RealEngine] skin_format: a v6 skin written %d, opened converted the same as the v7 build %d, saved again as v7 and read %d\n", w6ok, eq, again);
        if (!w6ok || !eq || !again) printf("[RealEngine] FAIL: skin_format: a v6 skin didn't open converted\n"), ok = false;
        mesh_built_free(&r6), mesh_built_free(&r7), mesh_built_free(&m6);
        free(c6), free(w6), free(vo);
    }
    // 5. a skin without its weights isn't written; a v7 skin with its weight block cut isn't read
    {
        MeshBuilt nw = rb;
        uint32_t* keep = nw.skinw;
        nw.skinw = NULL;
        char pn[700];
        snprintf(pn, sizeof pn, "%s/Skin_noweights.rmesh", scratch);
        bool refused = read && !rmesh_write(pn, &nw);
        nw.skinw = keep;
        remove(pn);
        char pc[700];
        snprintf(pc, sizeof pc, "%s/Skin_cut.rmesh", scratch);
        bool cut_ok = false;
        FILE* in = wrote ? re_fopen(path, "rb") : NULL;
        FILE* out = in ? re_fopen(pc, "wb") : NULL;
        if (in && out) {
            fseek(in, 0, SEEK_END);
            long sz = ftell(in);
            fseek(in, 0, SEEK_SET);
            char* buf = malloc((size_t)sz);
            if (buf && fread(buf, 1, (size_t)sz, in) == (size_t)sz) cut_ok = fwrite(buf, 1, (size_t)(sz - 40), out) == (size_t)(sz - 40); // (the weights' end cut)
            free(buf);
        }
        if (in) fclose(in);
        if (out) fclose(out);
        MeshBuilt cb = { 0 };
        bool cut_read = cut_ok && rmesh_read(pc, &cb, 1u << 20, 1u << 22);
        mesh_built_free(&cb);
        printf("[RealEngine] skin_format: a skin without weights refused %d, with its weight block cut read %d (expect 0)\n", refused, cut_read);
        if (!refused) printf("[RealEngine] FAIL: skin_format: a skin without weights was written\n"), ok = false;
        if (!cut_ok || cut_read) printf("[RealEngine] FAIL: skin_format: a skin with a damaged weight block was read\n"), ok = false;
    }
    mesh_built_free(&mb), mesh_built_free(&rb);
    free(cv), free(cw);
    if (ok) printf("[RealEngine] skin_format: ok\n");
    return ok;
}

// (2026-12-02, no bone limit, stage E4) --bones-skin-test, after --import of tests/data/import/rig_many.tlend (300 bones; the 3 that
// weigh the strip, Root > Mid > Tip, are the LAST ones: 297..299, past a uint8): a REAL skin (loaded in the renderer, its weights
// in their own stream) read the way ikrig.c's fit and rig_detect.c's deforming-bone scan read it: skin_unpack16 of uv2 and
// render_mesh_skin_weights. The old reader (uint8 bones in uv2, the weights in uv2[1]) finds no deforming bone here, so every
// bone of the rig would come out RIGB_HELPER
#include "anim.h"
#include "rig_detect.h"
bool bones_skin_check(void) {
    SkelMesh* m = anim_mesh_name("SK_Rig");
    if (!m) return printf("[RealEngine] FAIL: bones_skin: no SK_Rig (the import)\n"), false;
    bool ok = true;
    if (m->nbones != 300u || !m->nskins)
        return printf("[RealEngine] FAIL: bones_skin: SK_Rig has %u bones, %u skins (300, 1+ expected: nothing pruned)\n", m->nbones, m->nskins), false;
    uint32_t seen[300] = { 0 }, verts = 0;
    for (uint32_t k = 0; k < m->nskins; k++) {
        const GpuVertex* v = NULL;
        const uint32_t* idx = NULL;
        uint32_t first = 0, count = 0;
        int32_t off = 0;
        render_mesh_cpu(m->skins[k].mesh, &v, &idx, &first, &count, &off);
        const uint32_t* sw = render_mesh_skin_weights(m->skins[k].mesh);
        if (!v || !idx || !sw) return printf("[RealEngine] FAIL: bones_skin: skin %u: no CPU copy / weights (%d %d %d)\n", k, v != NULL, idx != NULL, sw != NULL), false;
        for (uint32_t i = 0; i < count; i++) {
            SkinInfl si;
            skin_unpack16(v[(int64_t)idx[first + i] + off].uv2, sw[idx[first + i]], &si);
            for (int q = 0; q < 4; q++)
                if (si.w[q] && si.bone[q] < 300u) seen[si.bone[q]] += si.w[q];
                else if (si.w[q]) ok = false, printf("[RealEngine] FAIL: bones_skin: a weight on bone %u (of 300)\n", (unsigned)si.bone[q]);
            verts++;
        }
    }
    uint32_t low = 0;
    for (uint32_t b = 0; b < 297u; b++) low += seen[b];
    printf("[RealEngine] bones_skin: %u skin vertices, weight on bones 297/298/299: %u/%u/%u, on the other 297: %u (expect 0)\n", verts, seen[297], seen[298],
           seen[299], low);
    if (!seen[297] || !seen[298] || !seen[299] || low) printf("[RealEngine] FAIL: bones_skin: the real skin's bones read wrong (past 255)\n"), ok = false;
    rig_detect(m);
    const RigInfo* ri = rig_info(m);
    if (!ri || !ri->kind) return printf("[RealEngine] FAIL: bones_skin: no rig info\n"), false;
    printf("[RealEngine] bones_skin: had_skin %d, kinds: 297 %d, 298 %d, 299 %d (helper %d: no), deform bones %d (expect 3)\n", ri->had_skin, ri->kind[297],
           ri->kind[298], ri->kind[299], RIGB_HELPER, ri->deform_bones);
    if (!ri->had_skin || ri->kind[297] == RIGB_HELPER || ri->kind[298] == RIGB_HELPER || ri->kind[299] == RIGB_HELPER || ri->deform_bones != 3)
        printf("[RealEngine] FAIL: bones_skin: rig_detect did not see the skin's bones past 255 as deforming\n"), ok = false;
    if (ok) printf("[RealEngine] bones_skin: ok\n");
    return ok;
}
