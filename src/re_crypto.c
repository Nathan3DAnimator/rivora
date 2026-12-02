#include "re_crypto.h"

#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#ifdef _WIN32
#define WIN32_LEAN_AND_MEAN
#include <windows.h>
#include <bcrypt.h>

#ifndef NT_SUCCESS
#define NT_SUCCESS(s) (((NTSTATUS)(s)) >= 0)
#endif

typedef struct HashCtx {
    BCRYPT_ALG_HANDLE alg;
    BCRYPT_HASH_HANDLE h;
} HashCtx;

static bool hash_begin(HashCtx* c) {
    memset(c, 0, sizeof *c);
    if (!NT_SUCCESS(BCryptOpenAlgorithmProvider(&c->alg, BCRYPT_SHA256_ALGORITHM, NULL, 0))) return false;
    if (!NT_SUCCESS(BCryptCreateHash(c->alg, &c->h, NULL, 0, NULL, 0, 0))) {
        BCryptCloseAlgorithmProvider(c->alg, 0);
        return false;
    }
    return true;
}

static void hash_end(HashCtx* c) {
    if (c->h) BCryptDestroyHash(c->h);
    if (c->alg) BCryptCloseAlgorithmProvider(c->alg, 0);
}

bool re_sha256(const void* data, size_t len, uint8_t out[RE_SHA256_LEN]) {
    HashCtx c;
    if (!hash_begin(&c)) return false;
    bool ok = true;
    const uint8_t* p = data;
    while (ok && len) { // BCryptHashData takes a ULONG
        ULONG n = len > 0x40000000u ? 0x40000000u : (ULONG)len;
        ok = NT_SUCCESS(BCryptHashData(c.h, (PUCHAR)p, n, 0));
        p += n;
        len -= n;
    }
    ok = ok && NT_SUCCESS(BCryptFinishHash(c.h, out, RE_SHA256_LEN, 0));
    hash_end(&c);
    return ok;
}

bool re_sha256_file(const char* path_utf8, uint8_t out[RE_SHA256_LEN]) {
    wchar_t wpath[1024];
    if (!MultiByteToWideChar(CP_UTF8, 0, path_utf8, -1, wpath, 1024)) return false;
    FILE* f = _wfopen(wpath, L"rb");
    if (!f) return false;
    HashCtx c;
    if (!hash_begin(&c)) {
        fclose(f);
        return false;
    }
    enum { BLOCK = 1 << 20 };
    uint8_t* buf = malloc(BLOCK);
    bool ok = buf != NULL;
    size_t n;
    while (ok && (n = fread(buf, 1, BLOCK, f)) > 0) ok = NT_SUCCESS(BCryptHashData(c.h, buf, (ULONG)n, 0));
    ok = ok && !ferror(f) && NT_SUCCESS(BCryptFinishHash(c.h, out, RE_SHA256_LEN, 0));
    free(buf);
    hash_end(&c);
    fclose(f);
    return ok;
}

// A key of the ECDSA P-256 provider from a CNG blob (header + the coordinates).
static BCRYPT_KEY_HANDLE import_key(BCRYPT_ALG_HANDLE alg, const uint8_t* bytes, int n, bool priv) {
    uint8_t blob[sizeof(BCRYPT_ECCKEY_BLOB) + RE_P256_PRIV_LEN];
    BCRYPT_ECCKEY_BLOB* hdr = (BCRYPT_ECCKEY_BLOB*)blob;
    hdr->dwMagic = priv ? BCRYPT_ECDSA_PRIVATE_P256_MAGIC : BCRYPT_ECDSA_PUBLIC_P256_MAGIC;
    hdr->cbKey = 32;
    memcpy(blob + sizeof *hdr, bytes, (size_t)n);
    BCRYPT_KEY_HANDLE key = NULL;
    if (!NT_SUCCESS(BCryptImportKeyPair(alg, NULL, priv ? BCRYPT_ECCPRIVATE_BLOB : BCRYPT_ECCPUBLIC_BLOB, &key, blob,
                                        (ULONG)(sizeof *hdr + n), 0)))
        return NULL;
    return key;
}

bool re_p256_verify(const uint8_t pub[RE_P256_PUB_LEN], const uint8_t hash[RE_SHA256_LEN], const uint8_t sig[RE_P256_SIG_LEN]) {
    BCRYPT_ALG_HANDLE alg = NULL;
    if (!NT_SUCCESS(BCryptOpenAlgorithmProvider(&alg, BCRYPT_ECDSA_P256_ALGORITHM, NULL, 0))) return false;
    BCRYPT_KEY_HANDLE key = import_key(alg, pub, RE_P256_PUB_LEN, false);
    bool ok = key && NT_SUCCESS(BCryptVerifySignature(key, NULL, (PUCHAR)hash, RE_SHA256_LEN, (PUCHAR)sig, RE_P256_SIG_LEN, 0));
    if (key) BCryptDestroyKey(key);
    BCryptCloseAlgorithmProvider(alg, 0);
    return ok;
}

bool re_p256_keygen(uint8_t pub[RE_P256_PUB_LEN], uint8_t priv[RE_P256_PRIV_LEN]) {
    BCRYPT_ALG_HANDLE alg = NULL;
    if (!NT_SUCCESS(BCryptOpenAlgorithmProvider(&alg, BCRYPT_ECDSA_P256_ALGORITHM, NULL, 0))) return false;
    BCRYPT_KEY_HANDLE key = NULL;
    bool ok = NT_SUCCESS(BCryptGenerateKeyPair(alg, &key, 256, 0)) && NT_SUCCESS(BCryptFinalizeKeyPair(key, 0));
    uint8_t blob[sizeof(BCRYPT_ECCKEY_BLOB) + RE_P256_PRIV_LEN];
    ULONG got = 0;
    ok = ok && NT_SUCCESS(BCryptExportKey(key, NULL, BCRYPT_ECCPRIVATE_BLOB, blob, sizeof blob, &got, 0)) &&
         got == sizeof blob;
    if (ok) {
        memcpy(priv, blob + sizeof(BCRYPT_ECCKEY_BLOB), RE_P256_PRIV_LEN);
        memcpy(pub, priv, RE_P256_PUB_LEN);
    }
    SecureZeroMemory(blob, sizeof blob);
    if (key) BCryptDestroyKey(key);
    BCryptCloseAlgorithmProvider(alg, 0);
    return ok;
}

bool re_p256_sign(const uint8_t priv[RE_P256_PRIV_LEN], const uint8_t hash[RE_SHA256_LEN], uint8_t sig[RE_P256_SIG_LEN]) {
    BCRYPT_ALG_HANDLE alg = NULL;
    if (!NT_SUCCESS(BCryptOpenAlgorithmProvider(&alg, BCRYPT_ECDSA_P256_ALGORITHM, NULL, 0))) return false;
    BCRYPT_KEY_HANDLE key = import_key(alg, priv, RE_P256_PRIV_LEN, true);
    ULONG got = 0;
    bool ok = key && NT_SUCCESS(BCryptSignHash(key, NULL, (PUCHAR)hash, RE_SHA256_LEN, sig, RE_P256_SIG_LEN, &got, 0)) &&
              got == RE_P256_SIG_LEN;
    if (key) BCryptDestroyKey(key);
    BCryptCloseAlgorithmProvider(alg, 0);
    return ok;
}

#else
// (C2) SHA-256 in plain C: Content.rpak's chunk hashes on the platforms without CNG (the signature check stays Windows')
static const uint32_t K256[64] = {
    0x428a2f98, 0x71374491, 0xb5c0fbcf, 0xe9b5dba5, 0x3956c25b, 0x59f111f1, 0x923f82a4, 0xab1c5ed5, 0xd807aa98, 0x12835b01, 0x243185be,
    0x550c7dc3, 0x72be5d74, 0x80deb1fe, 0x9bdc06a7, 0xc19bf174, 0xe49b69c1, 0xefbe4786, 0x0fc19dc6, 0x240ca1cc, 0x2de92c6f, 0x4a7484aa,
    0x5cb0a9dc, 0x76f988da, 0x983e5152, 0xa831c66d, 0xb00327c8, 0xbf597fc7, 0xc6e00bf3, 0xd5a79147, 0x06ca6351, 0x14292967, 0x27b70a85,
    0x2e1b2138, 0x4d2c6dfc, 0x53380d13, 0x650a7354, 0x766a0abb, 0x81c2c92e, 0x92722c85, 0xa2bfe8a1, 0xa81a664b, 0xc24b8b70, 0xc76c51a3,
    0xd192e819, 0xd6990624, 0xf40e3585, 0x106aa070, 0x19a4c116, 0x1e376c08, 0x2748774c, 0x34b0bcb5, 0x391c0cb3, 0x4ed8aa4a, 0x5b9cca4f,
    0x682e6ff3, 0x748f82ee, 0x78a5636f, 0x84c87814, 0x8cc70208, 0x90befffa, 0xa4506ceb, 0xbef9a3f7, 0xc67178f2 };
#define ROR(x, n) (((x) >> (n)) | ((x) << (32 - (n))))
static void sha_block(uint32_t h[8], const uint8_t* p) {
    uint32_t w[64];
    for (int i = 0; i < 16; i++) w[i] = (uint32_t)p[4 * i] << 24 | (uint32_t)p[4 * i + 1] << 16 | (uint32_t)p[4 * i + 2] << 8 | p[4 * i + 3];
    for (int i = 16; i < 64; i++) {
        uint32_t s0 = ROR(w[i - 15], 7) ^ ROR(w[i - 15], 18) ^ (w[i - 15] >> 3);
        uint32_t s1 = ROR(w[i - 2], 17) ^ ROR(w[i - 2], 19) ^ (w[i - 2] >> 10);
        w[i] = w[i - 16] + s0 + w[i - 7] + s1;
    }
    uint32_t a = h[0], b = h[1], c = h[2], d = h[3], e = h[4], f = h[5], g = h[6], hh = h[7];
    for (int i = 0; i < 64; i++) {
        uint32_t t1 = hh + (ROR(e, 6) ^ ROR(e, 11) ^ ROR(e, 25)) + ((e & f) ^ (~e & g)) + K256[i] + w[i];
        uint32_t t2 = (ROR(a, 2) ^ ROR(a, 13) ^ ROR(a, 22)) + ((a & b) ^ (a & c) ^ (b & c));
        hh = g, g = f, f = e, e = d + t1, d = c, c = b, b = a, a = t1 + t2;
    }
    h[0] += a, h[1] += b, h[2] += c, h[3] += d, h[4] += e, h[5] += f, h[6] += g, h[7] += hh;
}
bool re_sha256(const void* data, size_t len, uint8_t out[RE_SHA256_LEN]) {
    uint32_t h[8] = { 0x6a09e667, 0xbb67ae85, 0x3c6ef372, 0xa54ff53a, 0x510e527f, 0x9b05688c, 0x1f83d9ab, 0x5be0cd19 };
    const uint8_t* p = data;
    size_t n = len;
    for (; n >= 64; n -= 64, p += 64) sha_block(h, p);
    uint8_t tail[128] = { 0 };
    memcpy(tail, p, n);
    tail[n] = 0x80;
    size_t tl = n < 56 ? 64 : 128;
    uint64_t bits = (uint64_t)len * 8u;
    for (int i = 0; i < 8; i++) tail[tl - 1 - i] = (uint8_t)(bits >> (8 * i));
    for (size_t o = 0; o < tl; o += 64) sha_block(h, tail + o);
    for (int i = 0; i < 8; i++) out[4 * i] = (uint8_t)(h[i] >> 24), out[4 * i + 1] = (uint8_t)(h[i] >> 16), out[4 * i + 2] = (uint8_t)(h[i] >> 8), out[4 * i + 3] = (uint8_t)h[i];
    return true;
}
bool re_sha256_file(const char* p, uint8_t out[RE_SHA256_LEN]) { (void)p; (void)out; return false; }
bool re_p256_verify(const uint8_t* a, const uint8_t* b, const uint8_t* c) { (void)a; (void)b; (void)c; return false; }
bool re_p256_keygen(uint8_t* a, uint8_t* b) { (void)a; (void)b; return false; }
bool re_p256_sign(const uint8_t* a, const uint8_t* b, uint8_t* c) { (void)a; (void)b; (void)c; return false; }
#endif

void re_hex_encode(const uint8_t* in, size_t n, char* out) {
    static const char digits[] = "0123456789abcdef";
    for (size_t i = 0; i < n; i++) {
        out[2 * i] = digits[in[i] >> 4];
        out[2 * i + 1] = digits[in[i] & 15];
    }
    out[2 * n] = 0;
}

static int hexval(char c) {
    if (c >= '0' && c <= '9') return c - '0';
    if (c >= 'a' && c <= 'f') return c - 'a' + 10;
    if (c >= 'A' && c <= 'F') return c - 'A' + 10;
    return -1;
}

int re_hex_decode(const char* text, uint8_t* out, size_t n) {
    size_t got = 0;
    int hi = -1;
    for (const char* c = text; *c; c++) {
        if (got == n && hi < 0) break; // "<hex>  file.zip" (sha256sum's form): the name after it is not read
        if (*c == ' ' || *c == '\t' || *c == '\r' || *c == '\n' || *c == ':') continue;
        int v = hexval(*c);
        if (v < 0) break; // "<hex>  file.zip" (sha256sum's form): stop at the name
        if (hi < 0) {
            hi = v;
        } else {
            if (got >= n) return -1;
            out[got++] = (uint8_t)(hi << 4 | v);
            hi = -1;
        }
    }
    return got == n && hi < 0 ? (int)got : -1;
}
