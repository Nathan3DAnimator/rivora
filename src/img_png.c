// (lote 3, Linux) A PNG decoder of our own (img_png.h): the platforms without a system image decoder (Linux; Windows
// has WIC, Android its AImageDecoder). Non-interlaced PNGs of every color type (gray, gray + alpha, RGB, RGBA, palette
// with tRNS) at 1, 2, 4, 8 or 16 bits, the five row filters, inflated by re_zlib.c. Into RGBA8, or a 16-bit gray
// (a landscape's heightmap: its full precision). An interlaced (Adam7) one: none here (the caller's other decoder).
#include "img_png.h"

#include <stdlib.h>
#include <string.h>

bool re_inflate(const uint8_t* in, size_t in_len, uint8_t* out, size_t out_len); // (re_zlib.c)

static uint32_t be32(const uint8_t* p) { return (uint32_t)p[0] << 24 | (uint32_t)p[1] << 16 | (uint32_t)p[2] << 8 | p[3]; }

typedef struct Png {
    uint32_t w, h, depth, type, ch;
    uint8_t pal[256][4];
    uint32_t npal;
    bool trns_key;
    uint16_t key[3];
    uint8_t* raw;      // the unfiltered rows (no filter bytes)
    size_t row;        // bytes a row
} Png;

static uint8_t paeth(int a, int b, int c) {
    int p = a + b - c, pa = abs(p - a), pb = abs(p - b), pc = abs(p - c);
    return (uint8_t)(pa <= pb && pa <= pc ? a : pb <= pc ? b : c);
}

static bool png_read(const uint8_t* d, size_t n, Png* p) {
    static const uint8_t sig[8] = { 137, 80, 78, 71, 13, 10, 26, 10 };
    memset(p, 0, sizeof *p);
    if (n < 33 || memcmp(d, sig, 8)) return false;
    size_t at = 8, idat_n = 0, idat_cap = 0;
    uint8_t* idat = NULL;
    bool ihdr = false, interlaced = false;
    while (at + 12 <= n) {
        uint32_t len = be32(d + at);
        const uint8_t* t = d + at + 4;
        const uint8_t* c = d + at + 8;
        if (len > n - at - 12) break;
        if (!memcmp(t, "IHDR", 4) && len >= 13) {
            p->w = be32(c), p->h = be32(c + 4), p->depth = c[8], p->type = c[9], interlaced = c[12] != 0;
            ihdr = true;
        } else if (!memcmp(t, "PLTE", 4)) {
            p->npal = len / 3 > 256 ? 256 : len / 3;
            for (uint32_t i = 0; i < p->npal; i++) p->pal[i][0] = c[3 * i], p->pal[i][1] = c[3 * i + 1], p->pal[i][2] = c[3 * i + 2], p->pal[i][3] = 255;
        } else if (!memcmp(t, "tRNS", 4)) {
            if (p->type == 3)
                for (uint32_t i = 0; i < len && i < 256; i++) p->pal[i][3] = c[i];
            else if (p->type == 0 && len >= 2) p->trns_key = true, p->key[0] = (uint16_t)(c[0] << 8 | c[1]);
            else if (p->type == 2 && len >= 6) {
                p->trns_key = true;
                for (int k = 0; k < 3; k++) p->key[k] = (uint16_t)(c[2 * k] << 8 | c[2 * k + 1]);
            }
        } else if (!memcmp(t, "IDAT", 4)) {
            if (idat_n + len > idat_cap) {
                size_t cap = idat_cap ? idat_cap * 2 : 65536;
                while (cap < idat_n + len) cap *= 2;
                uint8_t* nb = realloc(idat, cap); // (an import: not in a frame)
                if (!nb) {
                    free(idat);
                    return false;
                }
                idat = nb, idat_cap = cap;
            }
            memcpy(idat + idat_n, c, len), idat_n += len;
        } else if (!memcmp(t, "IEND", 4)) break;
        at += 12 + len;
    }
    p->ch = p->type == 0 ? 1 : p->type == 2 ? 3 : p->type == 3 ? 1 : p->type == 4 ? 2 : p->type == 6 ? 4 : 0;
    bool depth_ok = p->depth == 8 || p->depth == 16 || ((p->type == 0 || p->type == 3) && (p->depth == 1 || p->depth == 2 || p->depth == 4));
    if (!ihdr || interlaced || !p->ch || !depth_ok || !idat || !p->w || !p->h || p->w > 32768 || p->h > 32768) {
        free(idat);
        return false;
    }
    p->row = ((size_t)p->w * p->ch * p->depth + 7) / 8;
    size_t raw_n = (p->row + 1) * p->h;
    uint8_t* raw = malloc(raw_n);
    if (!raw || !re_inflate(idat, idat_n, raw, raw_n)) {
        free(idat), free(raw);
        return false;
    }
    free(idat);
    // the filters undone in place (each row's filter byte dropped: the rows packed)
    size_t bpp = (size_t)p->ch * p->depth / 8;
    if (!bpp) bpp = 1;
    uint8_t* out = raw; // (row y's pixels at y * row, read from y * (row + 1) + 1: never ahead of the write)
    for (uint32_t y = 0; y < p->h; y++) {
        uint8_t f = raw[y * (p->row + 1)];
        const uint8_t* src = raw + y * (p->row + 1) + 1;
        uint8_t* cur = out + y * p->row;
        const uint8_t* up = y ? out + (y - 1) * p->row : NULL;
        memmove(cur, src, p->row);
        for (size_t x = 0; x < p->row; x++) {
            int a = x >= bpp ? cur[x - bpp] : 0, b = up ? up[x] : 0, c = up && x >= bpp ? up[x - bpp] : 0;
            switch (f) {
            case 1: cur[x] = (uint8_t)(cur[x] + a); break;
            case 2: cur[x] = (uint8_t)(cur[x] + b); break;
            case 3: cur[x] = (uint8_t)(cur[x] + ((a + b) >> 1)); break;
            case 4: cur[x] = (uint8_t)(cur[x] + paeth(a, b, c)); break;
            default: break;
            }
        }
    }
    p->raw = raw;
    return true;
}
// sample c of pixel x in row r, scaled to 16 bits
static uint16_t sample16(const Png* p, const uint8_t* r, uint32_t x, uint32_t c) {
    if (p->depth == 16) return (uint16_t)(r[(x * p->ch + c) * 2] << 8 | r[(x * p->ch + c) * 2 + 1]);
    if (p->depth == 8) return (uint16_t)(r[x * p->ch + c] * 257u);
    uint32_t bits = p->depth, per = 8 / bits, v = (r[x / per] >> ((per - 1 - x % per) * bits)) & ((1u << bits) - 1u);
    return (uint16_t)(v * 65535u / ((1u << bits) - 1u));
}
static uint32_t index_of(const Png* p, const uint8_t* r, uint32_t x) {
    if (p->depth == 8) return r[x];
    uint32_t bits = p->depth, per = 8 / bits;
    return (r[x / per] >> ((per - 1 - x % per) * bits)) & ((1u << bits) - 1u);
}

uint8_t* img_png_rgba(const void* data, size_t n, uint32_t* w, uint32_t* h) {
    Png p;
    *w = *h = 0;
    if (!png_read(data, n, &p)) return NULL;
    uint8_t* px = malloc((size_t)p.w * p.h * 4); // (a decoded image: the caller frees it)
    if (px)
        for (uint32_t y = 0; y < p.h; y++) {
            const uint8_t* r = p.raw + (size_t)y * p.row;
            uint8_t* o = px + (size_t)y * p.w * 4;
            for (uint32_t x = 0; x < p.w; x++, o += 4) {
                if (p.type == 3) {
                    uint32_t i = index_of(&p, r, x);
                    memcpy(o, i < p.npal ? p.pal[i] : (const uint8_t[4]){ 0, 0, 0, 255 }, 4);
                    continue;
                }
                uint16_t s[4] = { 0, 0, 0, 65535 };
                for (uint32_t c = 0; c < p.ch; c++) s[c] = sample16(&p, r, x, c);
                if (p.ch <= 2) { // (gray: into the three; its alpha last)
                    uint16_t a = p.ch == 2 ? s[1] : 65535;
                    if (p.trns_key && p.ch == 1 && s[0] == (uint16_t)(p.depth == 16 ? p.key[0] : p.key[0] * (65535u / ((1u << p.depth) - 1u)))) a = 0;
                    s[1] = s[2] = s[0], s[3] = a;
                } else if (p.ch == 3 && p.trns_key) {
                    bool hit = true;
                    for (int c = 0; c < 3; c++) hit &= s[c] == (uint16_t)(p.depth == 16 ? p.key[c] : p.key[c] * 257u);
                    if (hit) s[3] = 0;
                }
                for (int c = 0; c < 4; c++) o[c] = (uint8_t)(s[c] >> 8);
            }
        }
    free(p.raw);
    if (px) *w = p.w, *h = p.h;
    return px;
}

uint16_t* img_png_gray16(const void* data, size_t n, uint32_t* w, uint32_t* h) {
    Png p;
    *w = *h = 0;
    if (!png_read(data, n, &p) || p.type == 3) {
        if (p.raw) free(p.raw);
        return NULL;
    }
    uint16_t* px = malloc((size_t)p.w * p.h * 2);
    if (px)
        for (uint32_t y = 0; y < p.h; y++) {
            const uint8_t* r = p.raw + (size_t)y * p.row;
            for (uint32_t x = 0; x < p.w; x++) {
                uint16_t v = sample16(&p, r, x, 0);
                if (p.ch >= 3) v = (uint16_t)(((uint32_t)v + sample16(&p, r, x, 1) + sample16(&p, r, x, 2)) / 3u); // (RGB: its mean)
                px[(size_t)y * p.w + x] = v;
            }
        }
    free(p.raw);
    if (px) *w = p.w, *h = p.h;
    return px;
}
