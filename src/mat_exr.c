// (2026-11-26, Q23-6) OpenEXR read here, no library: the single-part scanline files (what Blender, Substance, Houdini,
// Nuke and Photoshop write by default), their channels HALF, FLOAT or UINT, compressed NONE, RLE, ZIPS or ZIP (zlib by
// re_zlib.c, then the predictor and the two halves interleaved, as the spec), the data window anywhere. RGB(A) from the
// channels named R, G, B (A) or the last part of a layer's name ("diffuse.R"); a lone Y (luminance) is gray. Tiled,
// deep and multi-part files, and the PIZ / PXR24 / B44 / DWA codecs, say why (*why) instead.
#include "mat_exr.h"

#include "re_zlib.h"

#include <math.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

static float half_to_float(uint16_t h) {
    uint32_t s = (uint32_t)(h >> 15) << 31, e = (h >> 10) & 31u, m = h & 1023u, f;
    if (e == 0) {
        if (!m) f = s;
        else { // subnormal: normalized
            e = 127 - 15 + 1;
            while (!(m & 1024u)) m <<= 1, e--;
            f = s | (e << 23) | ((m & 1023u) << 13);
        }
    } else if (e == 31) f = s | 0x7F800000u | (m << 13);
    else f = s | ((e + 127 - 15) << 23) | (m << 13);
    float r;
    memcpy(&r, &f, 4);
    return r;
}
static uint16_t float_to_half(float v) {
    uint32_t x;
    memcpy(&x, &v, 4);
    uint32_t s = (x >> 16) & 0x8000u;
    int e = (int)((x >> 23) & 255) - 127 + 15;
    uint32_t m = x & 0x7FFFFFu;
    if (((x >> 23) & 255) == 255) return (uint16_t)(s | 0x7C00u | (m ? 0x200u : 0));
    if (e >= 31) return (uint16_t)(s | 0x7C00u);
    if (e <= 0) {
        if (e < -10) return (uint16_t)s;
        m |= 0x800000u;
        uint32_t t = 14 - (uint32_t)e;
        uint32_t hm = m >> t;
        if ((m >> (t - 1)) & 1u) hm++; // (rounded)
        return (uint16_t)(s | hm);
    }
    uint32_t hm = m >> 13;
    uint32_t r = s | ((uint32_t)e << 10) | hm;
    if (m & 0x1000u) r++; // (round half up; a carry into the exponent is right)
    return (uint16_t)r;
}

static uint32_t rd32(const uint8_t* p) { return (uint32_t)p[0] | (uint32_t)p[1] << 8 | (uint32_t)p[2] << 16 | (uint32_t)p[3] << 24; }
static uint64_t rd64(const uint8_t* p) { return (uint64_t)rd32(p) | (uint64_t)rd32(p + 4) << 32; }

typedef struct ExrChan {
    char name[64];
    int type;     // 0 UINT, 1 HALF, 2 FLOAT
    int xs, ys;   // sampling (only 1, 1 read)
    int dst;      // 0 R, 1 G, 2 B, 3 A, 4 Y, -1 skipped
} ExrChan;

// the bytes after the zlib / RLE: the predictor undone, then the halves interleaved
static void exr_unpredict(uint8_t* t, size_t n, uint8_t* out) {
    for (size_t i = 1; i < n; i++) t[i] = (uint8_t)(t[i - 1] + t[i] - 128);
    size_t half = (n + 1) / 2;
    for (size_t i = 0; i < n; i++) out[i] = (i & 1) ? t[half + i / 2] : t[i / 2];
}
static bool exr_rle(const uint8_t* in, size_t n, uint8_t* out, size_t cap) {
    size_t o = 0, i = 0;
    while (i < n) {
        int c = (int8_t)in[i++];
        if (c < 0) {
            size_t k = (size_t)-c;
            if (i + k > n || o + k > cap) return false;
            memcpy(out + o, in + i, k), i += k, o += k;
        } else {
            size_t k = (size_t)c + 1;
            if (i >= n || o + k > cap) return false;
            memset(out + o, in[i++], k), o += k;
        }
    }
    return o == cap;
}

static const char* const CODEC[10] = { "NONE", "RLE", "ZIPS", "ZIP", "PIZ", "PXR24", "B44", "B44A", "DWAA", "DWAB" };
static const char* g_last_codec = "";
const char* mat_exr_last_codec(void) { return g_last_codec; }

float* mat_exr_decode(const uint8_t* d, size_t n, uint32_t* ow, uint32_t* oh, int channels, const char** why) {
    static const char* none = "";
    if (why) *why = none;
#define BAD(msg) do { if (why) *why = msg; goto fail; } while (0)
    float* out = NULL;
    uint8_t *raw = NULL, *tmp = NULL;
    if (n < 8 || rd32(d) != 20000630u) {
        if (why) *why = "not an OpenEXR file";
        return NULL;
    }
    uint32_t ver = rd32(d + 4);
    if ((ver & 0xFF) != 2) BAD("an OpenEXR version this reader doesn't know");
    if (ver & 0x200) BAD("a tiled OpenEXR (save it as scanlines)");
    if (ver & 0x800) BAD("a deep OpenEXR");
    if (ver & 0x1000) BAD("a multi-part OpenEXR (save one layer)");
    ExrChan ch[16];
    int nch = 0, comp = -1, lorder = 0;
    int32_t win[4] = { 0, 0, -1, -1 };
    size_t p = 8;
    while (p < n && d[p]) { // the header: name, type, size, value
        const char* name = (const char*)d + p;
        size_t nl = strnlen(name, n - p);
        if (p + nl + 1 >= n) BAD("a cut OpenEXR header");
        const char* type = name + nl + 1;
        size_t tl = strnlen(type, n - (p + nl + 1));
        size_t q = p + nl + 1 + tl + 1;
        if (q + 4 > n) BAD("a cut OpenEXR header");
        uint32_t sz = rd32(d + q);
        q += 4;
        if (sz > n - q) BAD("a cut OpenEXR header");
        const uint8_t* v = d + q;
        if (!strcmp(name, "channels") && !strcmp(type, "chlist")) {
            size_t c = 0;
            while (c < sz && v[c]) {
                size_t cl = strnlen((const char*)v + c, sz - c);
                if (c + cl + 1 + 16 > sz) BAD("a cut channel list");
                if (nch < 16) {
                    ExrChan* e = &ch[nch++];
                    snprintf(e->name, sizeof e->name, "%s", (const char*)v + c);
                    const uint8_t* f = v + c + cl + 1;
                    e->type = (int)rd32(f), e->xs = (int)rd32(f + 8), e->ys = (int)rd32(f + 12);
                }
                c += cl + 1 + 16;
            }
        } else if (!strcmp(name, "compression") && sz >= 1) comp = v[0];
        else if (!strcmp(name, "dataWindow") && sz >= 16) {
            for (int k = 0; k < 4; k++) win[k] = (int32_t)rd32(v + 4 * k);
        } else if (!strcmp(name, "lineOrder") && sz >= 1) lorder = v[0];
        p = q + sz;
    }
    (void)lorder; // (each chunk says its own y)
    p++;
    if (comp < 0 || comp > 9) BAD("an OpenEXR without a known compression");
    if (comp > 3) {
        g_last_codec = CODEC[comp];
        BAD("OpenEXR compressed with %s isn't read: save it with ZIP, ZIPS, RLE or none"); // (%s: mat_exr_last_codec)
    }
    int64_t W = (int64_t)win[2] - win[0] + 1, H = (int64_t)win[3] - win[1] + 1;
    if (W <= 0 || H <= 0 || W > 32768 || H > 32768 || nch == 0) BAD("an OpenEXR without pixels");
    // the channels this reads (sorted by name in the file, as the spec says: their order in each line)
    int have[5] = { -1, -1, -1, -1, -1 };
    size_t line_bytes = 0;
    for (int k = 0; k < nch; k++) {
        ExrChan* e = &ch[k];
        if (e->xs != 1 || e->ys != 1) BAD("an OpenEXR with subsampled channels");
        if (e->type < 0 || e->type > 2) BAD("an OpenEXR channel of an unknown type");
        const char* s = strrchr(e->name, '.');
        s = s ? s + 1 : e->name;
        e->dst = !strcmp(s, "R") || !strcmp(s, "r") ? 0 : !strcmp(s, "G") || !strcmp(s, "g") ? 1 : !strcmp(s, "B") || !strcmp(s, "b") ? 2
               : !strcmp(s, "A") || !strcmp(s, "a") ? 3 : !strcmp(s, "Y") ? 4 : -1;
        if (e->dst >= 0) {
            if (have[e->dst] >= 0) e->dst = -1; // (a second layer's R: the first one's kept)
            else have[e->dst] = k;
        }
        line_bytes += (size_t)W * (e->type == 1 ? 2 : 4);
    }
    if (have[0] < 0 && have[1] < 0 && have[2] < 0 && have[4] < 0) BAD("an OpenEXR without R, G, B or Y channels");
    int lpb = comp == 3 ? 16 : 1; // (lines a chunk: ZIP 16, the others 1)
    int64_t chunks = (H + lpb - 1) / lpb;
    if (p + (size_t)chunks * 8 > n) BAD("a cut OpenEXR offset table");
    if (channels != 3 && channels != 4) channels = 4;
    out = malloc((size_t)W * H * channels * sizeof(float));
    raw = malloc(line_bytes * lpb);
    tmp = malloc(line_bytes * lpb);
    if (!out || !raw || !tmp) BAD("out of memory");
    for (size_t i = 0; i < (size_t)W * H; i++) { // (no channel: 0, alpha 1)
        for (int c = 0; c < 3; c++) out[i * channels + c] = 0.0f;
        if (channels == 4) out[i * channels + 3] = 1.0f;
    }
    for (int64_t c = 0; c < chunks; c++) {
        uint64_t off = rd64(d + p + (size_t)c * 8);
        if (off + 8 > n) BAD("an OpenEXR chunk past the end");
        int32_t y = (int32_t)rd32(d + off);
        uint32_t csz = rd32(d + off + 4);
        if (csz > n - off - 8) BAD("a cut OpenEXR chunk");
        int64_t y0 = (int64_t)y - win[1];
        if (y0 < 0 || y0 >= H) BAD("an OpenEXR chunk outside the data window");
        int lines = (int)(H - y0 < lpb ? H - y0 : lpb);
        size_t want = line_bytes * (size_t)lines;
        const uint8_t* src = d + off + 8;
        if (csz == want) memcpy(raw, src, want); // (stored: the codec didn't make it smaller)
        else if (comp == 0) BAD("an OpenEXR chunk of the wrong size");
        else if (comp == 1) {
            if (!exr_rle(src, csz, tmp, want)) BAD("a damaged RLE chunk");
            exr_unpredict(tmp, want, raw);
        } else {
            if (!re_inflate(src, csz, tmp, want)) BAD("a damaged ZIP chunk");
            exr_unpredict(tmp, want, raw);
        }
        // each line: each channel's samples in a row
        const uint8_t* s = raw;
        for (int l = 0; l < lines; l++) {
            size_t row = (size_t)(y0 + l) * (size_t)W;
            for (int k = 0; k < nch; k++) {
                const ExrChan* e = &ch[k];
                int bs = e->type == 1 ? 2 : 4;
                if (e->dst >= 0)
                    for (int64_t x = 0; x < W; x++) {
                        const uint8_t* b = s + x * bs;
                        float v = e->type == 1 ? half_to_float((uint16_t)(b[0] | b[1] << 8)) : e->type == 2 ? 0.0f : (float)rd32(b);
                        if (e->type == 2) {
                            uint32_t u = rd32(b);
                            memcpy(&v, &u, 4);
                        }
                        if (!(v == v)) v = 0.0f; // (NaN: black)
                        float* o = &out[(row + (size_t)x) * channels];
                        if (e->dst == 4) {
                            if (have[0] < 0) o[0] = v;
                            if (have[1] < 0) o[1] = v;
                            if (have[2] < 0) o[2] = v;
                        } else if (e->dst < 3) o[e->dst] = v;
                        else if (channels == 4) o[3] = v;
                    }
                s += (size_t)W * bs;
            }
        }
    }
    free(raw), free(tmp);
    *ow = (uint32_t)W, *oh = (uint32_t)H;
    return out;
fail:
    free(out), free(raw), free(tmp);
    return NULL;
#undef BAD
}

// ---------------------------------------------------------------------------------------------------------------------
// The writer (the tests' files, and anything that saves an HDR picture): RGBA, HALF or FLOAT, NONE / RLE / ZIPS / ZIP
// ---------------------------------------------------------------------------------------------------------------------
typedef struct Buf { uint8_t* p; size_t n, cap; } Buf;
static bool put(Buf* b, const void* s, size_t k) {
    if (b->n + k > b->cap) {
        size_t c = b->cap ? b->cap * 2 : 4096;
        while (c < b->n + k) c *= 2;
        uint8_t* q = realloc(b->p, c);
        if (!q) return false;
        b->p = q, b->cap = c;
    }
    memcpy(b->p + b->n, s, k), b->n += k;
    return true;
}
static bool put32(Buf* b, uint32_t v) {
    uint8_t x[4] = { (uint8_t)v, (uint8_t)(v >> 8), (uint8_t)(v >> 16), (uint8_t)(v >> 24) };
    return put(b, x, 4);
}
static bool attr(Buf* b, const char* name, const char* type, const void* v, uint32_t n) {
    return put(b, name, strlen(name) + 1) && put(b, type, strlen(type) + 1) && put32(b, n) && put(b, v, n);
}
static size_t exr_rle_pack(const uint8_t* in, size_t n, uint8_t* out) {
    size_t o = 0, i = 0;
    while (i < n) {
        size_t run = 1;
        while (i + run < n && in[i + run] == in[i] && run < 128) run++;
        if (run >= 3) out[o++] = (uint8_t)(run - 1), out[o++] = in[i], i += run;
        else {
            size_t s = i, k = 0;
            while (i < n && k < 127 && !(i + 2 < n && in[i] == in[i + 1] && in[i] == in[i + 2])) i++, k++;
            out[o++] = (uint8_t)(-(int)k);
            memcpy(out + o, in + s, k), o += k;
        }
    }
    return o;
}

uint8_t* mat_exr_encode(const float* rgba, uint32_t w, uint32_t h, bool half, int compression, size_t* out_len) {
    if (!rgba || !w || !h || compression < 0 || compression > 3) return NULL;
    Buf b = { 0 };
    uint8_t magic[8] = { 0x76, 0x2F, 0x31, 0x01, 2, 0, 0, 0 };
    put(&b, magic, 8);
    uint8_t cl[4 * 18 + 1];
    size_t cn = 0;
    static const char* const NAMES[4] = { "A", "B", "G", "R" }; // (sorted)
    for (int k = 0; k < 4; k++) {
        cl[cn++] = (uint8_t)NAMES[k][0], cl[cn++] = 0;
        uint32_t f[4] = { half ? 1u : 2u, 0, 1, 1 };
        memcpy(cl + cn, f, 16), cn += 16;
    }
    cl[cn++] = 0;
    attr(&b, "channels", "chlist", cl, (uint32_t)cn);
    uint8_t c8 = (uint8_t)compression;
    attr(&b, "compression", "compression", &c8, 1);
    int32_t box[4] = { 0, 0, (int32_t)w - 1, (int32_t)h - 1 };
    attr(&b, "dataWindow", "box2i", box, 16);
    attr(&b, "displayWindow", "box2i", box, 16);
    uint8_t lo = 0;
    attr(&b, "lineOrder", "lineOrder", &lo, 1);
    float par = 1.0f, swc[2] = { 0, 0 }, sww = 1.0f;
    attr(&b, "pixelAspectRatio", "float", &par, 4);
    attr(&b, "screenWindowCenter", "v2f", swc, 8);
    attr(&b, "screenWindowWidth", "float", &sww, 4);
    uint8_t z = 0;
    put(&b, &z, 1);
    int lpb = compression == 3 ? 16 : 1;
    uint32_t chunks = (h + lpb - 1) / lpb;
    size_t table = b.n;
    for (uint32_t c = 0; c < chunks; c++) put32(&b, 0), put32(&b, 0);
    size_t bs = half ? 2 : 4, line = (size_t)w * 4 * bs;
    uint8_t* raw = malloc(line * lpb);
    uint8_t* pre = malloc(line * lpb);
    uint8_t* rl = malloc(line * lpb * 2 + 16);
    bool ok = raw && pre && rl && b.p;
    for (uint32_t c = 0; c < chunks && ok; c++) {
        uint32_t y0 = c * lpb, lines = h - y0 < (uint32_t)lpb ? h - y0 : (uint32_t)lpb;
        size_t n = 0;
        for (uint32_t l = 0; l < lines; l++)
            for (int k = 0; k < 4; k++) { // A, B, G, R
                int src = 3 - k;
                for (uint32_t x = 0; x < w; x++) {
                    float v = rgba[((size_t)(y0 + l) * w + x) * 4 + src];
                    if (half) {
                        uint16_t hv = float_to_half(v);
                        raw[n++] = (uint8_t)hv, raw[n++] = (uint8_t)(hv >> 8);
                    } else {
                        memcpy(raw + n, &v, 4), n += 4;
                    }
                }
            }
        const uint8_t* data = raw;
        size_t dn = n;
        uint8_t* zd = NULL;
        if (compression) { // interleave the halves, then the predictor
            size_t half_n = (n + 1) / 2;
            for (size_t i = 0; i < n; i++) pre[(i & 1) ? half_n + i / 2 : i / 2] = raw[i];
            for (size_t i = n - 1; i > 0; i--) pre[i] = (uint8_t)(pre[i] - pre[i - 1] + 128);
            if (compression == 1) {
                size_t r = exr_rle_pack(pre, n, rl);
                if (r < n) data = rl, dn = r;
            } else {
                size_t zn = 0;
                zd = re_deflate(pre, n, &zn);
                if (zd && zn < n) data = zd, dn = zn;
            }
        }
        size_t at = b.n;
        uint8_t* tp = b.p + table + (size_t)c * 8;
        for (int k = 0; k < 8; k++) tp[k] = (uint8_t)((uint64_t)at >> (8 * k));
        ok = put32(&b, y0) && put32(&b, (uint32_t)dn) && put(&b, data, dn);
        free(zd);
    }
    free(raw), free(pre), free(rl);
    if (!ok) {
        free(b.p);
        return NULL;
    }
    *out_len = b.n;
    return b.p;
}
