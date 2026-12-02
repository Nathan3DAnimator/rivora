// (2026-12-02) Included by material.c after material_func_test.inc: --bc7-test (ctest bc7_packed). The packed map the bakes
// make (normal xy, roughness, metallic as RGBA) compressed by the REAL bc7.comp, read back from the GPU's BC7 image and
// decoded by a reference decoder (modes 4, 5, 6) here: the error by channel (max, mean, 99.9th percentile of the texels) and the
// share of the 4x4 blocks with an error over 16/255 (a channel's worst texel), overall and in the blocks with a hard
// metallic edge (the block's metallic spans 128 levels or more). The synthetic maps are the gate; the Tiger's own maps
// (Perseguidora: Roughness / Metallic / Normal 4096 tiles of a .rudim project) are measured when a folder is given.
// The limit: in the hard-edge blocks no more than 0.1% of the blocks with a channel's error over 16 (the BC7 mode 6's one line
// in RGBA couldn't hold a metallic step with a roughness that varies; 16/255 is 6%, the most a roughness or a metal shows as a
// different surface at 200 fps; 99.9% leaves the codec's own corners (a block with three unrelated gradients) out).
#include "udim.h"

#define B7_LIMIT 16

static uint32_t b7_bits(const uint8_t* b, int* pos, int n) {
    uint32_t v = 0;
    for (int i = 0; i < n; i++, (*pos)++) v |= (uint32_t)((b[*pos >> 3] >> (*pos & 7)) & 1u) << i;
    return v;
}
static int b7_lerp(int a, int b, int w) { return (a * (64 - w) + b * w + 32) >> 6; }

// BC7 modes 4, 5 and 6 (one subset): false for the others
static bool b7_decode(const uint8_t in[16], uint8_t out[64]) {
    static const int W2[4] = { 0, 21, 43, 64 }, W3[8] = { 0, 9, 18, 27, 37, 46, 55, 64 };
    static const int W4[16] = { 0, 4, 9, 13, 17, 21, 26, 30, 34, 38, 43, 47, 51, 55, 60, 64 };
    int mode = 0;
    while (mode < 8 && !((in[0] >> mode) & 1)) mode++;
    int pos = mode + 1;
    int e[2][4];
    if (mode == 6) {
        for (int c = 0; c < 4; c++) e[0][c] = (int)b7_bits(in, &pos, 7), e[1][c] = (int)b7_bits(in, &pos, 7);
        int p0 = (int)b7_bits(in, &pos, 1), p1 = (int)b7_bits(in, &pos, 1);
        for (int c = 0; c < 4; c++) e[0][c] = e[0][c] << 1 | p0, e[1][c] = e[1][c] << 1 | p1;
        for (int i = 0; i < 16; i++) {
            int k = (int)b7_bits(in, &pos, i == 0 ? 3 : 4);
            for (int c = 0; c < 4; c++) out[i * 4 + c] = (uint8_t)b7_lerp(e[0][c], e[1][c], W4[k]);
        }
        return true;
    }
    if (mode == 5) {
        int rot = (int)b7_bits(in, &pos, 2);
        for (int c = 0; c < 3; c++) {
            e[0][c] = (int)b7_bits(in, &pos, 7), e[1][c] = (int)b7_bits(in, &pos, 7);
            e[0][c] = e[0][c] << 1 | e[0][c] >> 6, e[1][c] = e[1][c] << 1 | e[1][c] >> 6;
        }
        e[0][3] = (int)b7_bits(in, &pos, 8), e[1][3] = (int)b7_bits(in, &pos, 8);
        int ci[16], ai[16];
        for (int i = 0; i < 16; i++) ci[i] = (int)b7_bits(in, &pos, i == 0 ? 1 : 2);
        for (int i = 0; i < 16; i++) ai[i] = (int)b7_bits(in, &pos, i == 0 ? 1 : 2);
        for (int i = 0; i < 16; i++) {
            uint8_t px[4];
            for (int c = 0; c < 3; c++) px[c] = (uint8_t)b7_lerp(e[0][c], e[1][c], W2[ci[i]]);
            px[3] = (uint8_t)b7_lerp(e[0][3], e[1][3], W2[ai[i]]);
            if (rot) {
                uint8_t t = px[3];
                px[3] = px[rot - 1], px[rot - 1] = t;
            }
            memcpy(&out[i * 4], px, 4);
        }
        return true;
    }
    if (mode == 4) {
        int rot = (int)b7_bits(in, &pos, 2), im = (int)b7_bits(in, &pos, 1);
        for (int c = 0; c < 3; c++) {
            e[0][c] = (int)b7_bits(in, &pos, 5), e[1][c] = (int)b7_bits(in, &pos, 5);
            e[0][c] = e[0][c] << 3 | e[0][c] >> 2, e[1][c] = e[1][c] << 3 | e[1][c] >> 2;
        }
        e[0][3] = (int)b7_bits(in, &pos, 6), e[1][3] = (int)b7_bits(in, &pos, 6);
        e[0][3] = e[0][3] << 2 | e[0][3] >> 4, e[1][3] = e[1][3] << 2 | e[1][3] >> 4;
        int s2[16], s3[16];
        for (int i = 0; i < 16; i++) s2[i] = (int)b7_bits(in, &pos, i == 0 ? 1 : 2);
        for (int i = 0; i < 16; i++) s3[i] = (int)b7_bits(in, &pos, i == 0 ? 2 : 3);
        for (int i = 0; i < 16; i++) {
            uint8_t px[4];
            int cw = im ? W3[s3[i]] : W2[s2[i]], aw = im ? W2[s2[i]] : W3[s3[i]];
            for (int c = 0; c < 3; c++) px[c] = (uint8_t)b7_lerp(e[0][c], e[1][c], cw);
            px[3] = (uint8_t)b7_lerp(e[0][3], e[1][3], aw);
            if (rot) {
                uint8_t t = px[3];
                px[3] = px[rot - 1], px[rot - 1] = t;
            }
            memcpy(&out[i * 4], px, 4);
        }
        return true;
    }
    return false;
}

typedef struct B7Stat {
    double sum[4];
    uint64_t hist[4][256], blocks, edge, bad[4], bad_edge[4], bad_any, bad_edge_any, unsupported;
    uint32_t maxe[4];
    uint64_t modes[8], rots[4]; // (the blocks by mode; by rotation in modes 4 and 5)
} B7Stat;

static const char* const B7_CH[4] = { "normal x", "normal y", "roughness", "metallic" };

static void b7_measure(const uint8_t* src, const uint8_t* blocks, uint32_t w, uint32_t h, B7Stat* st) {
    uint32_t bw = w / 4, bh = h / 4;
    for (uint32_t by = 0; by < bh; by++)
        for (uint32_t bx = 0; bx < bw; bx++) {
            uint8_t d[64];
            st->blocks++;
            {
                const uint8_t* bb = &blocks[((size_t)by * bw + bx) * 16];
                int m = 0;
                while (m < 7 && !((bb[0] >> m) & 1)) m++;
                st->modes[m]++;
                if (m == 5) st->rots[(bb[0] >> 6) & 3]++;
                else if (m == 4) st->rots[((bb[0] >> 5) | (bb[1] << 3)) & 3]++;
            }
            if (!b7_decode(&blocks[((size_t)by * bw + bx) * 16], d)) {
                st->unsupported++;
                continue;
            }
            uint32_t be[4] = { 0, 0, 0, 0 };
            int mn = 255, mx = 0;
            for (int i = 0; i < 16; i++) {
                const uint8_t* s = &src[(((size_t)by * 4 + (i >> 2)) * w + bx * 4 + (i & 3)) * 4];
                mn = s[3] < mn ? s[3] : mn, mx = s[3] > mx ? s[3] : mx;
                for (int c = 0; c < 4; c++) {
                    uint32_t e = (uint32_t)abs((int)d[i * 4 + c] - (int)s[c]);
                    st->hist[c][e]++, st->sum[c] += e;
                    if (e > be[c]) be[c] = e;
                    if (e > st->maxe[c]) st->maxe[c] = e;
                }
            }
            bool edge = mx - mn >= 128, any = false;
            st->edge += edge;
            for (int c = 0; c < 4; c++)
                if (be[c] > B7_LIMIT) st->bad[c]++, st->bad_edge[c] += edge, any = true;
            st->bad_any += any, st->bad_edge_any += any && edge;
        }
}

// the percentile (0..1) of a channel's texel errors
static uint32_t b7_pct(const B7Stat* st, int c, double p) {
    uint64_t total = 0, acc = 0;
    for (int e = 0; e < 256; e++) total += st->hist[c][e];
    for (int e = 0; e < 256; e++) {
        acc += st->hist[c][e];
        if ((double)acc >= p * (double)total) return (uint32_t)e;
    }
    return 255;
}

// Compress px (w x h RGBA8, both multiples of 4) with the engine's bc7.comp; blocks_out: the mip 0 blocks read back
static bool b7_compress(const uint8_t* px, uint32_t w, uint32_t h, uint8_t* blocks_out, double* gpu_ms, uint32_t effort) {
    uint32_t src = tex_create(w, h, VK_FORMAT_R8G8B8A8_UNORM);
    if (!src) return false;
    GpuBuf st = { 0 };
    size_t bytes = (size_t)w * h * 4;
    if (!gpu_buf_create(M.vk, &st, bytes, VK_BUFFER_USAGE_TRANSFER_SRC_BIT, true)) return tex_free(src), false;
    memcpy(st.mapped, px, bytes);
    VkCommandBuffer cmd = gpu_begin_once(M.vk);
    VkBufferImageCopy r = { 0, 0, 0, { VK_IMAGE_ASPECT_COLOR_BIT, 0, 0, 1 }, { 0, 0, 0 }, { w, h, 1 } };
    vkCmdCopyBufferToImage(cmd, st.buffer, M.tex[src].image, VK_IMAGE_LAYOUT_GENERAL, 1, &r);
    gpu_end_once(M.vk, cmd);
    gpu_buf_destroy(M.vk, &st);
    double best = 1e30;
    uint32_t dst = 0;
    for (int rep = 0; rep < 3; rep++) {
        if (dst) tex_free(dst);
        GpuBuf blk = { 0 };
        double t0 = re_time_seconds();
        cmd = gpu_begin_once(M.vk);
        dst = tex_to_bc7(cmd, src, &blk, effort);
        gpu_end_once(M.vk, cmd);
        double ms = (re_time_seconds() - t0) * 1000.0;
        gpu_buf_destroy(M.vk, &blk);
        if (!dst) break;
        if (ms < best) best = ms;
    }
    bool ok = dst && lp_read(dst, blocks_out, (size_t)w * h);
    if (dst) tex_free(dst);
    tex_free(src);
    if (gpu_ms) *gpu_ms = best;
    return ok;
}

static void b7_report(const char* label, const B7Stat* st, double ms) {
    printf("[RealEngine] bc7 %s: %llu blocks (%llu hard-edge), encode %.2f ms (the GPU, with the mips)\n", label, (unsigned long long)st->blocks,
           (unsigned long long)st->edge, ms);
    uint64_t texels = st->blocks * 16;
    for (int c = 0; c < 4; c++)
        printf("[RealEngine] bc7 %s: %-9s max %3u, mean %.3f, p99.9 %u, blocks over %d: %.3f%% (hard-edge ones %.3f%%)\n", label, B7_CH[c], st->maxe[c],
               st->sum[c] / (double)(texels ? texels : 1), b7_pct(st, c, 0.999), B7_LIMIT, 100.0 * (double)st->bad[c] / (double)(st->blocks ? st->blocks : 1),
               100.0 * (double)st->bad_edge[c] / (double)(st->edge ? st->edge : 1));
    printf("[RealEngine] bc7 %s: blocks by mode 4 / 5 / 6 / other: %llu / %llu / %llu / %llu; by rotation (4 and 5): %llu %llu %llu %llu\n", label,
           (unsigned long long)st->modes[4], (unsigned long long)st->modes[5], (unsigned long long)st->modes[6],
           (unsigned long long)(st->blocks - st->modes[4] - st->modes[5] - st->modes[6]), (unsigned long long)st->rots[0], (unsigned long long)st->rots[1],
           (unsigned long long)st->rots[2], (unsigned long long)st->rots[3]);
    printf("[RealEngine] bc7 %s: any channel over %d: %.3f%% of the blocks, %.3f%% of the hard-edge ones\n", label, B7_LIMIT,
           100.0 * (double)st->bad_any / (double)(st->blocks ? st->blocks : 1), 100.0 * (double)st->bad_edge_any / (double)(st->edge ? st->edge : 1));
}

static uint32_t b7_hash(uint32_t x, uint32_t y, uint32_t s) {
    uint32_t h = x * 374761393u + y * 668265263u + s * 2246822519u;
    h = (h ^ (h >> 13)) * 1274126177u;
    return h ^ (h >> 16);
}
static float b7_vn(float x, float y, float period, uint32_t seed) { // (value noise 0..1, smooth)
    float fx = x / period, fy = y / period;
    int ix = (int)floorf(fx), iy = (int)floorf(fy);
    fx -= (float)ix, fy -= (float)iy;
    fx = fx * fx * (3.0f - 2.0f * fx), fy = fy * fy * (3.0f - 2.0f * fy);
    float v[4];
    for (int k = 0; k < 4; k++) v[k] = (float)(b7_hash((uint32_t)(ix + (k & 1)), (uint32_t)(iy + (k >> 1)), seed) & 0xffff) / 65535.0f;
    return (v[0] * (1 - fx) + v[1] * fx) * (1 - fy) + (v[2] * (1 - fx) + v[3] * fx) * fy;
}

// A packed map as the bake writes it: a smooth tangent normal with a little detail, a roughness with its own detail, a metallic
// with hard edges (stripes, discs, scratches). correlated: the roughness follows the metal (low where it is metal), else its own
static void b7_synth(uint8_t* px, uint32_t S, bool correlated, uint32_t seed) {
    for (uint32_t y = 0; y < S; y++)
        for (uint32_t x = 0; x < S; x++) {
            float fx = (float)x, fy = (float)y;
            float nx = 0.30f * sinf(fx * 0.031f) * cosf(fy * 0.047f) + 0.20f * (b7_vn(fx, fy, 23.0f, seed + 1) - 0.5f);
            float ny = 0.30f * cosf(fx * 0.043f + fy * 0.029f) + 0.20f * (b7_vn(fx, fy, 31.0f, seed + 2) - 0.5f);
            float dd = b7_vn(fx, fy, 5.0f, seed + 3) - 0.5f;
            nx += 0.02f * dd, ny -= 0.02f * dd;
            float shape = 0.0f; // (the metal: a union of hard shapes)
            if (((x + y / 2u) / 37u) % 3u == 0u && b7_vn(fx, fy, 200.0f, seed + 4) > 0.35f) shape = 1.0f; // (stripes)
            float cx = fmodf(fx, 151.0f) - 75.0f, cy = fmodf(fy, 173.0f) - 86.0f;
            if (cx * cx + cy * cy < 44.0f * 44.0f) shape = 1.0f; // (discs)
            if (b7_vn(fx * 0.9f + fy * 0.4f, fy * 0.9f - fx * 0.4f, 60.0f, seed + 5) > 0.82f) shape = 1.0f; // (rotated blobs: diagonal edges)
            if (((x * 3u + y) % 211u) < 2u) shape = 1.0f - shape;                                     // (scratch lines, 2 px)
            float r;
            if (correlated) r = shape > 0.5f ? 0.15f + 0.25f * b7_vn(fx, fy, 13.0f, seed + 6) : 0.55f + 0.40f * b7_vn(fx, fy, 17.0f, seed + 7);
            else r = 0.10f + 0.85f * b7_vn(fx, fy, 19.0f, seed + 6) + 0.06f * ((float)(b7_hash(x, y, seed + 8) & 255u) / 255.0f - 0.5f);
            uint8_t* o = &px[((size_t)y * S + x) * 4];
            float v[4] = { nx * 0.5f + 0.5f, ny * 0.5f + 0.5f, r, shape };
            for (int c = 0; c < 4; c++) o[c] = (uint8_t)(fminf(fmaxf(v[c], 0.0f), 1.0f) * 255.0f + 0.5f);
        }
}

// A .rudim tile's mip 0 into RGBA8 (BC7 / BC5 / RGBA8); NULL: couldn't
static uint8_t* b7_tile(const UdimFile* f, int tile, uint32_t* w, uint32_t* h) {
    size_t bytes = 0;
    const uint8_t* d = udim_mip(f, tile, 0, w, h, &bytes);
    if (!d || (*w & 3) || (*h & 3)) return NULL;
    uint8_t* out = malloc((size_t)*w * *h * 4);
    if (!out) return NULL;
    uint32_t bw = *w / 4, bh = *h / 4;
    for (uint32_t by = 0; by < bh; by++)
        for (uint32_t bx = 0; bx < bw; bx++) {
            uint8_t b[64];
            if (f->format == UDIM_FMT_RGBA8) {
                for (int i = 0; i < 16; i++) memcpy(&b[i * 4], &d[(((size_t)by * 4 + (i >> 2)) * *w + bx * 4 + (i & 3)) * 4], 4);
            } else if (f->format == UDIM_FMT_BC5) udim_bc5_decode_block(&d[((size_t)by * bw + bx) * 16], b);
            else if (!b7_decode(&d[((size_t)by * bw + bx) * 16], b)) memset(b, 0, sizeof b);
            for (int i = 0; i < 16; i++) memcpy(&out[(((size_t)by * 4 + (i >> 2)) * *w + bx * 4 + (i & 3)) * 4], &b[i * 4], 4);
        }
    return out;
}

bool mat_bc7_selftest(const char* tiger_dir) {
    bool ok = true;
#define BFAIL(...) do { printf("[RealEngine] FAIL: bc7: " __VA_ARGS__); printf("\n"); ok = false; } while (0)
    if (!M.bc7) {
        BFAIL("no BC7 pipeline (no BC textures)");
        return false;
    }
    // --- the reference decoder against the engine's mode 6 CPU codec ---
    {
        uint8_t blk[64], enc[16], a[64], b[64];
        for (int i = 0; i < 16; i++) blk[i * 4] = (uint8_t)(i * 15), blk[i * 4 + 1] = (uint8_t)(255 - i * 9), blk[i * 4 + 2] = (uint8_t)(i * 3), blk[i * 4 + 3] = (uint8_t)(i & 1 ? 255 : 0);
        udim_bc7_encode_block(blk, enc);
        udim_bc7_decode_block(enc, a);
        if (!b7_decode(enc, b) || memcmp(a, b, 64)) BFAIL("the reference decoder disagrees with udim_bc7_decode_block on mode 6");
    }
    const uint32_t S = 1024;
    uint8_t* px = malloc((size_t)S * S * 4);
    uint8_t* blocks = malloc((size_t)S * S);
    if (!px || !blocks) {
        free(px), free(blocks);
        BFAIL("out of memory");
        return false;
    }
    for (int cs = 0; cs < 2; cs++) {
        const char* label = cs ? "synthetic (roughness follows the metal)" : "synthetic (independent roughness)";
        b7_synth(px, S, cs != 0, 7u + (uint32_t)cs);
        double ms = 0.0;
        B7Stat st;
        memset(&st, 0, sizeof st);
        if (!b7_compress(px, S, S, blocks, &ms, 2u)) {
            BFAIL("%s: the compression", label);
            continue;
        }
        b7_measure(px, blocks, S, S, &st);
        b7_report(label, &st, ms);
        if (st.unsupported) printf("[RealEngine] bc7 %s: %llu blocks in modes the reference decoder skips\n", label, (unsigned long long)st.unsupported);
        if (st.edge < 1000) BFAIL("%s: only %llu hard-edge blocks", label, (unsigned long long)st.edge);
        for (int c = 0; c < 4; c++) {
            if (st.edge && (double)st.bad_edge[c] > 0.001 * (double)st.edge)
                BFAIL("%s: %s: %.3f%% of the hard-edge blocks have an error over %d (limit 0.1%%)", label, B7_CH[c], 100.0 * (double)st.bad_edge[c] / (double)st.edge, B7_LIMIT);
            if (st.sum[c] / ((double)st.blocks * 16.0) > 3.0) BFAIL("%s: %s: mean error %.2f over 3", label, B7_CH[c], st.sum[c] / ((double)st.blocks * 16.0));
        }
    }
    free(px), free(blocks);
    // --- the Tiger's own maps (Perseguidora: Roughness, Metallic, Normal; the tiles of the .rudim) ---
    if (tiger_dir && tiger_dir[0] && strcmp(tiger_dir, "-")) {
        UdimFile f[3];
        static const char* const NAME[3] = { "Roughness", "Metallic", "Normal" };
        int open = 0;
        for (int k = 0; k < 3; k++) {
            char p[1024], err[200];
            snprintf(p, sizeof p, "%s/Content/Imported/Textures/Tiger_low_UV_%s.rudim", tiger_dir, NAME[k]);
            memset(&f[k], 0, sizeof f[k]);
            if (!udim_open(p, &f[k], err, sizeof err)) {
                printf("[RealEngine] bc7 tiger: %s: %s (skipped)\n", p, err);
                break;
            }
            open++;
        }
        if (open == 3) {
            B7Stat all;
            memset(&all, 0, sizeof all);
            double ms_sum = 0.0;
            for (int t = 0; t < (int)f[0].count; t++) {
                uint32_t w[3], h[3];
                uint8_t* tl[3];
                int ti = udim_find(&f[1], (int)f[0].tiles[t].udim);
                int tn = udim_find(&f[2], (int)f[0].tiles[t].udim);
                if (ti < 0 || tn < 0) continue;
                tl[0] = b7_tile(&f[0], t, &w[0], &h[0]), tl[1] = b7_tile(&f[1], ti, &w[1], &h[1]), tl[2] = b7_tile(&f[2], tn, &w[2], &h[2]);
                if (tl[0] && tl[1] && tl[2] && w[0] == w[1] && w[0] == w[2] && h[0] == h[1] && h[0] == h[2]) {
                    uint32_t W = w[0], H = h[0];
                    uint8_t* pk = malloc((size_t)W * H * 4);
                    uint8_t* bl = malloc((size_t)W * H);
                    if (pk && bl) {
                        for (size_t i = 0; i < (size_t)W * H; i++)
                            pk[i * 4 + 0] = tl[2][i * 4 + 0], pk[i * 4 + 1] = tl[2][i * 4 + 1], pk[i * 4 + 2] = tl[0][i * 4 + 0], pk[i * 4 + 3] = tl[1][i * 4 + 0];
                        double ms = 0.0;
                        if (b7_compress(pk, W, H, bl, &ms, 2u)) {
                            B7Stat st;
                            memset(&st, 0, sizeof st);
                            b7_measure(pk, bl, W, H, &st);
                            char lab[64];
                            snprintf(lab, sizeof lab, "tiger tile %u", f[0].tiles[t].udim);
                            b7_report(lab, &st, ms);
                            ms_sum += ms;
                            all.blocks += st.blocks, all.edge += st.edge, all.bad_any += st.bad_any, all.bad_edge_any += st.bad_edge_any, all.unsupported += st.unsupported;
                            for (int m = 0; m < 8; m++) all.modes[m] += st.modes[m];
                            for (int m = 0; m < 4; m++) all.rots[m] += st.rots[m];
                            for (int c = 0; c < 4; c++) {
                                all.sum[c] += st.sum[c], all.bad[c] += st.bad[c], all.bad_edge[c] += st.bad_edge[c];
                                if (st.maxe[c] > all.maxe[c]) all.maxe[c] = st.maxe[c];
                                for (int e = 0; e < 256; e++) all.hist[c][e] += st.hist[c][e];
                            }
                        } else BFAIL("tiger tile %u: the compression", f[0].tiles[t].udim);
                    }
                    free(pk), free(bl);
                }
                for (int k = 0; k < 3; k++) free(tl[k]);
            }
            b7_report("tiger (all tiles)", &all, ms_sum);
        }
        for (int k = 0; k < open; k++) udim_close(&f[k]);
    }
    printf("[RealEngine] bc7: %s\n", ok ? "ok" : "FAILED");
    return ok;
}
