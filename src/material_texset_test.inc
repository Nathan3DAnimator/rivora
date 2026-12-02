// (2026-11-26, Q23-6) Included by material.c after material_live_test.inc: --texture-settings-test (ctest
// texture_settings). The oracles:
//  - OpenEXR: Blender's files (tests/data/exr, tools/make_exr_refs.py) read back to the formula they were written from
//    (half: 1e-3 relative, float: 1e-6), every codec Blender has that the reader reads; PIZ says why; the engine's own
//    writer round-trips the same codecs; a 2048 x 1024 ZIP half decoded in ms.
//  - The .rtex file: a version 1 file opens as before (no group, mips on), version 2 keeps every field.
//  - The GPU: a normal map baked from BC5 (its B rebuilt) against the same baked uncompressed: the same pixels within the
//    codec's error; a grayscale one from BC4 the same; no mips: one level; the memory each one takes; the encode in ms.
#include "mat_exr.h"

static float ts_ref(int x, int y, int c) { // (tools/make_exr_refs.py exr_ref: 37 x 23)
    const int W = 37, H = 23;
    switch (c) {
    case 0: return (float)x / (W - 1) * 4.0f;
    case 1: return (float)y / (H - 1);
    case 2: return (float)((x * 7 + y * 3) % 11) / 10.0f - 0.25f;
    default: return (float)(x + y) / (W + H - 2);
    }
}

static bool ts_write_tga(const char* path, const uint8_t* rgba, uint32_t w, uint32_t h) {
    FILE* f = re_fopen(path, "wb");
    if (!f) return false;
    uint8_t hd[18] = { 0 };
    hd[2] = 2, hd[12] = (uint8_t)w, hd[13] = (uint8_t)(w >> 8), hd[14] = (uint8_t)h, hd[15] = (uint8_t)(h >> 8), hd[16] = 32, hd[17] = 0x28;
    fwrite(hd, 1, 18, f);
    for (size_t i = 0; i < (size_t)w * h; i++) {
        uint8_t p[4] = { rgba[i * 4 + 2], rgba[i * 4 + 1], rgba[i * 4 + 0], rgba[i * 4 + 3] };
        fwrite(p, 1, 4, f);
    }
    return fclose(f) == 0;
}

// a material reading the image (Non-Color) into its Base Color, baked at 256 in RGBA8; its base texture's pixels
static bool ts_bake(const char* name, const char* image, uint8_t* out) {
    char path[MAT_PATH * 2];
    snprintf(path, sizeof path, "%s\\%s.rmat", mat_root(), name);
    Material* m = mat_create(path, false, NULL);
    if (!m || !m->graph) return false;
    m->resolution = 256;
    MatGraph* g = m->graph;
    int bsdf = -1;
    for (int i = 0; i < g->node_count; i++)
        if (g->nodes[i].type == NODE_BSDF_PRINCIPLED) bsdf = i;
    int t = mat_graph_add(g, NODE_TEX_IMAGE, -500, 0);
    if (bsdf < 0 || t < 0) return false;
    snprintf(g->nodes[t].image, sizeof g->nodes[t].image, "%s", image);
    g->nodes[t].prop[2] = 1; // (Non-Color: the bytes as they are)
    mat_graph_link(g, t, 0, bsdf, 0);
    mat_mark_dirty(m);
    mat_update(M.vk, VK_NULL_HANDLE);
    uint32_t idx = 0;
    while (idx < M.n && M.mats[idx] != m) idx++;
    if (idx >= M.n || !M.comp[idx].valid || !M.comp[idx].v.tex[0]) return false;
    const MatTex* bt = &M.tex[M.comp[idx].v.tex[0]];
    if (bt->format != VK_FORMAT_R8G8B8A8_UNORM || bt->w != 256 || bt->h != 256) {
        printf("[RealEngine] texture settings: %s baked %u x %u format %d\n", name, bt->w, bt->h, (int)bt->format);
        return false;
    }
    return lp_read(M.comp[idx].v.tex[0], out, 256u * 256u * 4u);
}

bool mat_texset_selftest(const char* exr_dir) {
    bool ok = true;
#define TFAIL(...) do { printf("[RealEngine] FAIL: texture settings: " __VA_ARGS__); printf("\n"); ok = false; } while (0)
    // --- OpenEXR: Blender's files ---
    const char* dir = exr_dir ? exr_dir : "tests/data/exr";
    static const char* const FILES[8] = { "none_half", "none_float", "rle_half", "rle_float", "zips_half", "zips_float", "zip_half", "zip_float" };
    for (int f = 0; f < 9; f++) {
        char p[1200];
        snprintf(p, sizeof p, "%s/ref_%s.exr", dir, f < 8 ? FILES[f] : "piz_half");
        FILE* fp = re_fopen(p, "rb");
        if (!fp) {
            TFAIL("%s missing", p);
            continue;
        }
        uint8_t buf[32768];
        size_t n = fread(buf, 1, sizeof buf, fp);
        fclose(fp);
        uint32_t w = 0, h = 0;
        const char* why = NULL;
        float* px = mat_exr_decode(buf, n, &w, &h, 4, &why);
        if (f == 8) { // PIZ: refused with its name
            if (px || !why || !strstr(why, "%s") || strcmp(mat_exr_last_codec(), "PIZ")) TFAIL("PIZ wasn't refused by name (%s)", why ? why : "-");
            else printf("[RealEngine] texture settings: exr piz_half refused: %s\n", why);
            free(px);
            continue;
        }
        if (!px || w != 37 || h != 23) {
            TFAIL("%s: %u x %u (%s)", FILES[f], w, h, why ? why : "");
            free(px);
            continue;
        }
        bool half = strstr(FILES[f], "half") != NULL;
        double worst = 0.0;
        for (int y = 0; y < 23; y++)
            for (int x = 0; x < 37; x++)
                for (int c = 0; c < 4; c++) {
                    double r = ts_ref(x, y, c), e = fabs(px[((size_t)y * 37 + x) * 4 + c] - r) / (fabs(r) > 1.0 ? fabs(r) : 1.0);
                    if (e > worst) worst = e;
                }
        free(px);
        printf("[RealEngine] texture settings: exr %s: 37 x 23, worst error %.2e\n", FILES[f], worst);
        if (worst > (half ? 1e-3 : 1e-6)) TFAIL("%s: error %.2e", FILES[f], worst);
    }
    // the engine's own writer, each codec, and the time of a big one
    {
        const uint32_t W = 2048, H = 1024;
        float* img = malloc((size_t)W * H * 16);
        for (size_t i = 0; img && i < (size_t)W * H; i++) {
            float x = (float)(i % W) / W, y = (float)(i / W) / H;
            img[i * 4 + 0] = x * 8.0f, img[i * 4 + 1] = y, img[i * 4 + 2] = sinf(x * 40.0f) * cosf(y * 30.0f), img[i * 4 + 3] = 1.0f;
        }
        for (int codec = 0; img && codec < 4; codec++)
            for (int half = 0; half < 2; half++) {
                size_t n = 0;
                uint8_t* f = mat_exr_encode(img, W, H, half != 0, codec, &n);
                uint32_t w = 0, h = 0;
                double t0 = re_time_seconds();
                float* back = f ? mat_exr_decode(f, n, &w, &h, 4, NULL) : NULL;
                double ms = (re_time_seconds() - t0) * 1000.0;
                double worst = 0.0;
                for (size_t i = 0; back && i < (size_t)W * H * 4; i++) {
                    double e = fabs(back[i] - img[i]) / (fabs(img[i]) > 1.0 ? fabs(img[i]) : 1.0);
                    if (e > worst) worst = e;
                }
                printf("[RealEngine] texture settings: exr round trip %s %s: %.1f MB, decoded in %.1f ms, worst error %.2e\n",
                       (const char*[]){ "NONE", "RLE", "ZIPS", "ZIP" }[codec], half ? "half" : "float", (double)n / 1048576.0, ms, worst);
                if (!back || w != W || h != H || worst > (half ? 1e-3 : 0.0)) TFAIL("round trip codec %d half %d", codec, half);
                free(f), free(back);
            }
        free(img);
    }
    // --- the .rtex file ---
    {
        const char* v1 = "{ \"version\": 1, \"color\": \"normal\", \"compression\": \"none\", \"filter\": 1, \"wrap\": 2, \"max_size\": 512 }";
        TexSettings a;
        memset(&a, 0, sizeof a);
        bool p1 = tex_settings_parse(v1, strlen(v1), &a);
        if (!p1 || a.color != TEXC_NORMAL || a.compression != TEXZ_NONE || a.filter != 1 || a.wrap != 2 || a.max_size != 512 || a.no_mips ||
            a.group != TEXG_WORLD_NORMAL)
            TFAIL("a version 1 file: color %d compression %d mips off %d group %d", a.color, a.compression, a.no_mips, a.group);
        TexSettings b = { TEXC_LINEAR, TEXZ_BC4, 0, 3, 1024, true, 1, TEXG_EFFECTS }, c;
        char text[512];
        tex_settings_format(&b, text, sizeof text);
        memset(&c, 0, sizeof c);
        if (!tex_settings_parse(text, strlen(text), &c) || c.color != b.color || c.compression != b.compression || c.wrap != b.wrap ||
            c.max_size != b.max_size || c.no_mips != 1 || c.group != TEXG_EFFECTS)
            TFAIL("version 2 didn't keep its fields: %s", text);
        else printf("[RealEngine] texture settings: .rtex version 1 read as before, version 2 kept: %s", text);
    }
    // --- the GPU: BC5 / BC4 / no mips ---
    VkPipeline bc7 = M.bc7;
    M.bc7 = VK_NULL_HANDLE; // (the bakes' results in RGBA8: read back as they were baked)
    const uint32_t S = 256;
    uint8_t* nrm = malloc(S * S * 4);
    uint8_t* gray = malloc(S * S * 4);
    uint8_t *ref = malloc(S * S * 4), *got = malloc(S * S * 4);
    for (uint32_t y = 0; nrm && gray && y < S; y++)
        for (uint32_t x = 0; x < S; x++) { // (a bumpy tangent-space normal map, normalized; a gray ramp with noise)
            float nx = 0.6f * sinf(x * 0.11f) * cosf(y * 0.07f), ny = 0.6f * cosf(x * 0.05f + y * 0.09f);
            float nz = sqrtf(fmaxf(1.0f - nx * nx - ny * ny, 0.0f));
            uint8_t* o = &nrm[((size_t)y * S + x) * 4];
            o[0] = (uint8_t)(nx * 127.5f + 127.5f), o[1] = (uint8_t)(ny * 127.5f + 127.5f), o[2] = (uint8_t)(nz * 127.5f + 127.5f), o[3] = 255;
            uint8_t gv = (uint8_t)((x + y) * 255 / (2 * S - 2) ^ ((x * 13 + y * 7) & 7));
            uint8_t* q = &gray[((size_t)y * S + x) * 4];
            q[0] = q[1] = q[2] = gv, q[3] = 255;
        }
    char np[MAT_PATH * 2], gp[MAT_PATH * 2];
    snprintf(np, sizeof np, "%s\\T_TS_Normal.tga", mat_root());
    snprintf(gp, sizeof gp, "%s\\T_TS_Rough.tga", mat_root());
    if (!nrm || !gray || !ref || !got || !ts_write_tga(np, nrm, S, S) || !ts_write_tga(gp, gray, S, S)) TFAIL("couldn't write the test images");
    else {
        struct { const char* img; int z; uint8_t color; const char* mat; VkFormat fmt; int tol_mean10, tol_max; } C[2] = {
            { np, TEXZ_BC5, TEXC_NORMAL, "M_TS_Normal", VK_FORMAT_BC5_UNORM_BLOCK, 15, 24 },
            { gp, TEXZ_BC4, TEXC_LINEAR, "M_TS_Rough", VK_FORMAT_BC4_UNORM_BLOCK, 15, 20 }, // (the worst near black: the baked Base Color is sRGB, 1 linear level there is ~13)
        };
        for (int k = 0; k < 2; k++) {
            TexSettings s;
            tex_settings_get(C[k].img, &s);
            s.color = C[k].color, s.compression = TEXZ_NONE, s.no_mips = 0;
            tex_settings_save(C[k].img, &s);
            mat_source_reload(C[k].img);
            char nm[64];
            snprintf(nm, sizeof nm, "%s_Ref", C[k].mat);
            if (!ts_bake(nm, C[k].img, ref)) {
                TFAIL("%s: the uncompressed bake", C[k].mat);
                continue;
            }
            double mb0 = tex_settings_bytes(&s, S, S) / 1048576.0;
            s.compression = (uint8_t)C[k].z;
            tex_settings_save(C[k].img, &s);
            int nmats = mat_source_reload(C[k].img);
            if (!ts_bake(C[k].mat, C[k].img, got)) {
                TFAIL("%s: the compressed bake", C[k].mat);
                continue;
            }
            uint32_t mips = 0;
            bool rb = false;
            uint32_t fmt = mat_source_info(C[k].img, &mips, &rb);
            double sum = 0.0;
            int worst = 0;
            for (size_t i = 0; i < (size_t)S * S; i++)
                for (int c = 0; c < 3; c++) {
                    int d = abs((int)got[i * 4 + c] - (int)ref[i * 4 + c]);
                    sum += d;
                    if (d > worst) worst = d;
                }
            double mean = sum / ((double)S * S * 3);
            printf("[RealEngine] texture settings: %s %s: format %u, %u mips, B rebuilt %d, %d material(s) rebaked, %.3f -> %.3f MB, "
                   "against uncompressed: mean %.2f, worst %d levels, encode %.2f ms\n",
                   C[k].mat, C[k].z == TEXZ_BC5 ? "BC5" : "BC4", fmt, mips, rb, nmats, mb0, tex_settings_bytes(&s, S, S) / 1048576.0, mean, worst,
                   mat_source_cpu_ms());
            if (fmt != (uint32_t)C[k].fmt || mips != 9 || rb != (C[k].z == TEXZ_BC5)) TFAIL("%s: format %u mips %u rebuilt %d", C[k].mat, fmt, mips, rb);
            if (mean * 10.0 > C[k].tol_mean10 || worst > C[k].tol_max) TFAIL("%s: mean %.2f worst %d", C[k].mat, mean, worst);
        }
        // no mips: one level
        TexSettings s;
        tex_settings_get(gp, &s);
        s.compression = TEXZ_NONE, s.no_mips = 1;
        tex_settings_save(gp, &s);
        mat_source_reload(gp);
        if (!ts_bake("M_TS_NoMips", gp, got)) TFAIL("the no-mips bake");
        uint32_t mips = 0;
        uint32_t fmt = mat_source_info(gp, &mips, NULL);
        printf("[RealEngine] texture settings: no mips: format %u, %u level(s), %.3f MB\n", fmt, mips, tex_settings_bytes(&s, S, S) / 1048576.0);
        if (fmt != VK_FORMAT_R8G8B8A8_UNORM || mips != 1) TFAIL("no mips: format %u, %u levels", fmt, mips);
        // the encode's cost at 2048 (BC5)
        uint8_t* big = malloc(2048u * 2048u * 4u);
        if (big) {
            for (size_t i = 0; i < 2048u * 2048u; i++) memcpy(&big[i * 4], &nrm[((i / 2048 % S) * S + i % S) * 4], 4);
            char bp[MAT_PATH * 2];
            snprintf(bp, sizeof bp, "%s\\T_TS_Big.tga", mat_root());
            TexSettings bs = { TEXC_NORMAL, TEXZ_BC5, 0, 0, 0, true, 0, TEXG_WORLD_NORMAL };
            if (ts_write_tga(bp, big, 2048, 2048) && tex_settings_save(bp, &bs) && mat_source_texture(bp))
                printf("[RealEngine] texture settings: a 2048 x 2048 normal map into BC5 with its 12 mips on the CPU: %.1f ms (%.1f MB -> %.1f MB)\n",
                       mat_source_cpu_ms(), 2048.0 * 2048 * 4 * 4 / 3 / 1048576.0, tex_settings_bytes(&bs, 2048, 2048) / 1048576.0);
            else TFAIL("the 2048 BC5");
            free(big);
        }
    }
    free(nrm), free(gray), free(ref), free(got);
    M.bc7 = bc7;
    printf("[RealEngine] texture settings: %s\n", ok ? "ok" : "FAILED");
#undef TFAIL
    return ok;
}
