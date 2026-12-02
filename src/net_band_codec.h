// (C1 / N11, net_coop.h) The Ground Field band's wire codec, header only (ground_field.c writes / applies bands with it,
// net_coop.c's selftest round-trips it). A band is GF_NET_BAND_BYTES (1024) bytes of cells. Mode 1: the band's bytes XOR the
// level's baseline band, zero-run coded as tokens [zeros][literal count][literal bytes] ... (counts: 1 byte below 128, else
// two: 0x80 | low 7 bits, then bits 7+); the last token may be a zero run alone. Mode 0: the 1024 raw cells.
// Pure functions: no allocation, no state.
#pragma once
#include <stdbool.h>
#include <stdint.h>
#include <string.h>

#define BC_HEAD 7u      // field u8, tx i16, ty i16, band u8, mode u8 (= NCOOP_BAND_HEAD)
#define BC_BYTES 1024u  // = GF_NET_BAND_BYTES

static inline uint32_t bc_put_count(uint8_t* o, uint32_t v) {
    if (v < 128u) return o[0] = (uint8_t)v, 1u;
    return o[0] = (uint8_t)(0x80u | (v & 0x7Fu)), o[1] = (uint8_t)(v >> 7), 2u;
}
static inline bool bc_get_count(const uint8_t* in, uint32_t n, uint32_t* at, uint32_t* v) {
    if (*at >= n) return false;
    uint32_t b = in[(*at)++];
    if (!(b & 0x80u)) return *v = b, true;
    if (*at >= n) return false;
    *v = (b & 0x7Fu) | ((uint32_t)in[(*at)++] << 7);
    return true;
}

// cur XOR base zero-run coded into out (cap bytes). The length; 0 when it does not fit in cap or is not shorter than raw
static inline uint32_t bc_encode_xor(const uint8_t* cur, const uint8_t* base, uint8_t* out, uint32_t cap) {
    uint32_t n = 0, i = 0;
    if (cap > BC_BYTES - 1u) cap = BC_BYTES - 1u; // (shorter than raw or nothing)
    while (i < BC_BYTES) {
        uint32_t z = 0;
        while (i + z < BC_BYTES && cur[i + z] == base[i + z]) z++;
        if (n + 2u > cap) return 0;
        n += bc_put_count(out + n, z), i += z;
        if (i >= BC_BYTES) break;
        uint32_t l = 0;
        while (i + l < BC_BYTES) {
            if (cur[i + l] == base[i + l]) {
                uint32_t zz = 0;
                while (i + l + zz < BC_BYTES && cur[i + l + zz] == base[i + l + zz]) zz++;
                if (zz >= 4u || i + l + zz >= BC_BYTES) break;
                l += zz;
            } else l++;
        }
        if (n + 2u + l > cap) return 0;
        n += bc_put_count(out + n, l);
        for (uint32_t k = 0; k < l; k++) out[n + k] = (uint8_t)(cur[i + k] ^ base[i + k]);
        n += l, i += l;
    }
    return n;
}
// band holds the baseline on entry, the coded cells on exit. False: malformed (a run past the band, no progress, bytes left
// over or missing); band is then undefined
static inline bool bc_apply_xor(const uint8_t* in, uint32_t n, uint8_t* band) {
    uint32_t at = 0, pos = 0;
    while (pos < BC_BYTES) {
        uint32_t z, l;
        if (!bc_get_count(in, n, &at, &z) || z > BC_BYTES - pos) return false;
        pos += z;
        if (pos >= BC_BYTES) break;
        if (!bc_get_count(in, n, &at, &l) || l == 0u || l > BC_BYTES - pos || l > n - at) return false;
        for (uint32_t k = 0; k < l; k++) band[pos + k] ^= in[at + k];
        at += l, pos += l;
    }
    return at == n;
}
