// rpak_roundtrip (--rpak-test, no GPU): Content.rpak v2 (rpak.h) signed and read back byte for byte (a 64 MB file read in the
// middle with rpak_read_into), a changed data byte failing its read, a changed index failing at mount, another key refused
// by REQUIRED and OPTIONAL and accepted by DEV, the v1 fixture (opens in OPTIONAL, refused by REQUIRED), the deflate v2
// pack, and the budgets (mount 10k entries <= 5 ms, read <= 1.5 ms/MB, pack <= 2x the v1 writer's time).
// The key pair is made here, on the fly, and its files are deleted at the end: no real key is ever used.
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include "platform.h"
#include "platform_files.h"
#include "re_crypto.h"
#include "re_zlib.h"
#include "rpak.h"

static int g_fail;
#define CHECK(c, ...) do { if (!(c)) { g_fail++; printf("FAIL: "); printf(__VA_ARGS__); printf("\n"); } } while (0)

static char W[600]; // the work folder

static uint64_t rng_s = 0x9E3779B97F4A7C15ull;
static uint32_t rnd(void) { rng_s ^= rng_s << 13, rng_s ^= rng_s >> 7, rng_s ^= rng_s << 17; return (uint32_t)(rng_s >> 16); }

static bool write_file(const char* path, const void* d, size_t n) {
    char folder[1200];
    snprintf(folder, sizeof folder, "%s", path);
    char* cut = strrchr(folder, '/');
    if (cut) *cut = 0, re_make_dirs(folder);
    FILE* f = re_fopen(path, "wb");
    if (!f) return false;
    bool ok = !n || fwrite(d, 1, n, f) == n;
    return fclose(f) == 0 && ok;
}
static uint8_t* read_all(const char* path, uint64_t* n) {
    FILE* f = re_fopen(path, "rb");
    if (!f) return NULL;
    fseek(f, 0, SEEK_END);
    long long sz = _ftelli64(f);
    fseek(f, 0, SEEK_SET);
    uint8_t* b = malloc((size_t)sz + 1u);
    if (b && fread(b, 1, (size_t)sz, f) != (size_t)sz) free(b), b = NULL;
    fclose(f);
    *n = (uint64_t)sz;
    return b;
}

// --- the v1 writer of 0.52 (the fixture, and the speed the new writer is measured against) ---
static uint64_t fnv(uint64_t h, const uint8_t* p, size_t n) { for (size_t i = 0; i < n; i++) h = (h ^ p[i]) * 1099511628211ull; return h; }
typedef struct V1E { char path[300]; uint64_t off, stored, size; uint32_t flags; } V1E;
static int v1cmp(const void* a, const void* b) { return _stricmp(((const V1E*)a)->path, ((const V1E*)b)->path); }
typedef struct V1W { V1E* e; int n, cap; char base[600]; char rel[300]; } V1W;
static void v1walk(V1W* w);
static void v1item(void* u, const ReDirEntry* d) {
    V1W* w = u;
    char save[300];
    memcpy(save, w->rel, sizeof save);
    size_t rl = strlen(w->rel);
    if (rl) snprintf(w->rel + rl, sizeof w->rel - rl, "/%s", d->name);
    else snprintf(w->rel, sizeof w->rel, "%s", d->name);
    if (d->is_dir) v1walk(w);
    else {
        if (w->n == w->cap) w->e = realloc(w->e, sizeof(V1E) * (size_t)(w->cap = w->cap ? w->cap * 2 : 64));
        V1E* e = &w->e[w->n++];
        memset(e, 0, sizeof *e);
        snprintf(e->path, sizeof e->path, "%s", w->rel);
        e->size = d->size;
    }
    memcpy(w->rel, save, sizeof save);
}
static void v1walk(V1W* w) {
    char full[1000];
    snprintf(full, sizeof full, w->rel[0] ? "%s/%s" : "%s", w->base, w->rel);
    re_dir_walk(full, v1item, w);
}
static bool write_v1(const char* dir, const char* out, double* ms) {
    double t0 = re_time_seconds();
    V1W w;
    memset(&w, 0, sizeof w);
    snprintf(w.base, sizeof w.base, "%s", dir);
    v1walk(&w);
    qsort(w.e, (size_t)w.n, sizeof(V1E), v1cmp);
    FILE* f = re_fopen(out, "wb");
    if (!f) return false;
    uint8_t hdr[48] = { 0 };
    bool ok = fwrite(hdr, 1, sizeof hdr, f) == sizeof hdr;
    uint64_t at = sizeof hdr, dh = 1469598103934665603ull;
    for (int i = 0; ok && i < w.n; i++) {
        char full[1000];
        snprintf(full, sizeof full, "%s/%s", dir, w.e[i].path);
        const uint8_t* d = NULL;
        uint64_t sz = 0;
        ReFileMap* m = re_map_file(full, &d, &sz);
        uint8_t* z = NULL;
        size_t zn = 0;
        if (m && sz) z = re_deflate(d, (size_t)sz, &zn);
        bool defl = z && zn < sz - sz / 10;
        const uint8_t* put = defl ? z : d;
        uint64_t pn = defl ? zn : (m ? sz : 0);
        if (pn) ok = fwrite(put, 1, (size_t)pn, f) == pn, dh = fnv(dh, put, (size_t)pn);
        w.e[i].off = at, w.e[i].stored = pn, w.e[i].size = m ? sz : 0, w.e[i].flags = defl ? 1u : 0u;
        at += pn;
        free(z);
        re_unmap_file(m);
    }
    uint64_t io = at, ih = 1469598103934665603ull, ib = 0;
    for (int i = 0; ok && i < w.n; i++) {
        uint16_t pl = (uint16_t)strlen(w.e[i].path);
        uint8_t rec[2 + 300 + 28];
        memcpy(rec, &pl, 2), memcpy(rec + 2, w.e[i].path, pl);
        memcpy(rec + 2 + pl, &w.e[i].off, 8), memcpy(rec + 10 + pl, &w.e[i].stored, 8), memcpy(rec + 18 + pl, &w.e[i].size, 8);
        memcpy(rec + 26 + pl, &w.e[i].flags, 4);
        size_t rn = 30u + pl;
        ok = fwrite(rec, 1, rn, f) == rn;
        ih = fnv(ih, rec, rn), ib += rn;
    }
    uint32_t magic = RPAK_MAGIC, ver = 1, cnt = (uint32_t)w.n;
    memcpy(hdr, &magic, 4), memcpy(hdr + 4, &ver, 4), memcpy(hdr + 8, &cnt, 4);
    memcpy(hdr + 16, &io, 8), memcpy(hdr + 24, &ib, 8), memcpy(hdr + 32, &ih, 8), memcpy(hdr + 40, &dh, 8);
    ok = ok && fseek(f, 0, SEEK_SET) == 0 && fwrite(hdr, 1, sizeof hdr, f) == sizeof hdr;
    ok = fclose(f) == 0 && ok;
    free(w.e);
    if (ms) *ms = (re_time_seconds() - t0) * 1000.0;
    return ok;
}

// --- the trees ---
static void text_file(const char* path, int seed, int lines) {
    size_t cap = (size_t)lines * 60 + 16;
    char* b = malloc(cap);
    size_t n = 0;
    for (int i = 0; i < lines; i++) n += (size_t)snprintf(b + n, cap - n, "line %d of file %d: the quick brown fox %d\n", i, seed, (i * 7) % 13);
    write_file(path, b, n);
    free(b);
}

typedef struct Cmp { const char* src_dir; const char* mount_root; int files, bad; } Cmp;
static void cmp_dir(Cmp* c, const char* rel);
typedef struct CmpUser { Cmp* c; char rel[600]; } CmpUser;
static void cmp_item(void* u, const ReDirEntry* e) {
    CmpUser* cu = u;
    char sub[600];
    snprintf(sub, sizeof sub, cu->rel[0] ? "%s/%s" : "%s%s", cu->rel, e->name);
    if (e->is_dir) { cmp_dir(cu->c, sub); return; }
    char sp[1000], mp[1000];
    snprintf(sp, sizeof sp, "%s/%s", cu->c->src_dir, sub);
    snprintf(mp, sizeof mp, "%s/%s", cu->c->mount_root, sub);
    const uint8_t* d = NULL;
    uint64_t sz = 0;
    ReFileMap* m = re_map_file(sp, &d, &sz);
    uint64_t n = 0;
    uint8_t* b = rpak_read(mp, &n);
    cu->c->files++;
    if (e->size == 0) { if (!b || n != 0) cu->c->bad++; } // (an empty file: not mappable on the disk)
    else if (!m || !b || n != sz || memcmp(b, d, (size_t)sz)) cu->c->bad++;
    free(b);
    re_unmap_file(m);
}
static void cmp_dir(Cmp* c, const char* rel) {
    CmpUser cu;
    cu.c = c;
    snprintf(cu.rel, sizeof cu.rel, "%s", rel);
    char full[1000];
    snprintf(full, sizeof full, rel[0] ? "%s/%s" : "%s", c->src_dir, rel);
    re_dir_walk(full, cmp_item, &cu);
}
// every file of src_dir through rpak_read equals the disk's; returns the files compared
static int same_tree(const char* src, const char* root) {
    Cmp c = { src, root, 0, 0 };
    cmp_dir(&c, "");
    CHECK(c.bad == 0, "%d files differ from the disk (under %s)", c.bad, root);
    return c.files;
}

static void flip_copy(const char* from, const char* to, uint64_t at) {
    uint64_t n;
    uint8_t* b = read_all(from, &n);
    if (b && at < n) b[at] ^= 0x5A;
    if (b) write_file(to, b, (size_t)n);
    free(b);
}

static void make_trust(RpakTrust* t, const uint8_t* pub) {
    memset(t, 0, sizeof *t);
    memcpy(t->magic, "RIVORA-PAKTRUST", 16);
    t->version = 1;
    if (pub) memcpy(t->keys[0], pub, RPAK_PUB_LEN), t->key_count = 1;
}

static void write_key(const char* path, const uint8_t priv[RE_P256_PRIV_LEN]) {
    char hex[2 * RE_P256_PRIV_LEN + 2];
    re_hex_encode(priv, RE_P256_PRIV_LEN, hex);
    write_file(path, hex, strlen(hex));
    volatile char* v = hex;
    for (size_t i = 0; i < sizeof hex; i++) v[i] = 0;
}

int main(int argc, char** argv) {
    (void)argc;
    snprintf(W, sizeof W, "%s", argc > 1 && argv[1][0] != '-' ? argv[1] : "rpak_test_work");
    re_remove_tree(W);
    char p[1000], q[1000];

    // the trees: the main one (small texts, "png"s, a 64 MB file), and the 10k-entry one
    snprintf(p, sizeof p, "%s/src", W);
    for (int i = 0; i < 120; i++) {
        snprintf(q, sizeof q, "%s/Maps/L%d/file%d.rmesh", p, i % 7, i);
        text_file(q, i, 20 + i * 3);
    }
    {
        uint8_t* b = malloc(300000);
        for (size_t i = 0; i < 300000; i++) b[i] = (uint8_t)rnd();
        snprintf(q, sizeof q, "%s/Textures/noise.png", p);
        write_file(q, b, 300000);
        free(b);
        write_file("rpak_test_empty.tmp", "", 0);
        snprintf(q, sizeof q, "%s/Empty/zero.bin", p);
        write_file(q, "", 0);
        snprintf(q, sizeof q, "%s/Caf\xc3\xa9/A B.txt", p);
        write_file(q, "unicode and spaces", 18);
        remove("rpak_test_empty.tmp");
    }
    const size_t BIG = 64u << 20;
    {
        uint8_t* b = malloc(BIG);
        for (size_t i = 0; i < BIG; i += 65536) { // (a mix: runs, text-like bytes and noise, as a game's content)
            int kind = (int)((i >> 16) % 3);
            for (size_t k = 0; k < 65536 && i + k < BIG; k++)
                b[i + k] = kind == 0 ? (uint8_t)rnd() : kind == 1 ? (uint8_t)('a' + (k * 7 + (k >> 5)) % 26) : (uint8_t)((k >> 8) & 0xFF);
        }
        snprintf(q, sizeof q, "%s/Big/huge.bin", p);
        write_file(q, b, BIG);
        free(b);
    }
    snprintf(p, sizeof p, "%s/many", W);
    for (int i = 0; i < 10000; i++) {
        char body[64];
        int n = snprintf(body, sizeof body, "entry %d", i);
        snprintf(q, sizeof q, "%s/d%d/e%d.dat", p, i % 100, i);
        write_file(q, body, (size_t)n);
    }

    // a key pair on the fly (A signs, B is the other one) and the key files
    uint8_t pubA[RE_P256_PUB_LEN], privA[RE_P256_PRIV_LEN], pubB[RE_P256_PUB_LEN], privB[RE_P256_PRIV_LEN];
    CHECK(re_p256_keygen(pubA, privA) && re_p256_keygen(pubB, privB), "keygen");
    char keyA[700], keyB[700];
    snprintf(keyA, sizeof keyA, "%s/keyA.txt", W), snprintf(keyB, sizeof keyB, "%s/keyB.txt", W);
    write_key(keyA, privA), write_key(keyB, privB);
    memset(privA, 0, sizeof privA), memset(privB, 0, sizeof privB);
    uint8_t pubA2[RPAK_PUB_LEN];
    CHECK(rpak_key_public(keyA, pubA2) && !memcmp(pubA, pubA2, RPAK_PUB_LEN), "rpak_key_public gives the key file's public key");
    RpakTrust trA, trB, trNone;
    make_trust(&trA, pubA), make_trust(&trB, pubB), make_trust(&trNone, NULL);

    char src[700], many[700], signedp[700], unsignedp[700], defl[700], v1p[700], v1src[700];
    snprintf(src, sizeof src, "%s/src", W), snprintf(many, sizeof many, "%s/many", W);
    snprintf(signedp, sizeof signedp, "%s/signed.rpak", W), snprintf(unsignedp, sizeof unsignedp, "%s/unsigned.rpak", W);
    snprintf(defl, sizeof defl, "%s/deflate.rpak", W), snprintf(v1p, sizeof v1p, "%s/v1.rpak", W);
    snprintf(v1src, sizeof v1src, "%s/v1src", W);

    // --- pack signed (zstd by default), the timing against the v1 writer ---
    RpakBuildOptions o = { RPAK_CODEC_ZSTD, 0, 0, 0, NULL, NULL, keyA, NULL, NULL };
    RpakStats st;
    CHECK(rpak_build(src, signedp, &o, &st), "rpak_build signed");
    printf("rpak: %u files, %u chunks, %.1f -> %.1f MB, %.0f ms, signed=%d\n", st.files, st.chunks, (double)st.raw / 1048576.0,
           (double)st.packed / 1048576.0, st.ms, st.signed_);
    CHECK(st.signed_, "the pack is signed");
    double v1ms = 0;
    snprintf(q, sizeof q, "%s/v1_all.rpak", W);
    CHECK(write_v1(src, q, &v1ms), "v1 writer (baseline)");
    printf("rpak: pack time %.0f ms vs the v1 writer's %.0f ms\n", st.ms, v1ms);
    CHECK(st.ms <= 2.0 * v1ms, "pack time %.0f ms > 2x the v1 writer's (%.0f ms)", st.ms, v1ms);
    uint64_t pn;
    uint8_t* pb = read_all(signedp, &pn);
    int zstd_chunks = 0;
    if (pb) {
        const RpakHeader* h = (const RpakHeader*)pb;
        const RpakChunk* c = (const RpakChunk*)(pb + h->chunks_off);
        for (uint32_t i = 0; i < h->chunk_count; i++) zstd_chunks += c[i].codec == RPAK_CODEC_ZSTD;
        CHECK(h->magic == RPAK_MAGIC && h->version == 2 && (h->flags & RPAK_HF_SIGNED), "header: v2 signed");
#ifdef RE_HAVE_ZSTD
        CHECK(zstd_chunks > 0, "no zstd frame in the pack built with zstd");
#endif
        printf("rpak: %d of %u chunks are zstd frames\n", zstd_chunks, h->chunk_count);
    }
    free(pb);

    // --- mounted REQUIRED with the right key: every byte equal; the 64 MB file read in pieces ---
    RpakOpenInfo oi;
    RpakMount* m = rpak_mount_ex(signedp, "/__vfs/a", RPAK_SIG_REQUIRED, &trA, false, &oi);
    CHECK(m != NULL, "signed pack mounts under REQUIRED with its key");
    if (m) {
        CHECK(oi.version == 2 && oi.signed_ && oi.trusted, "info: v2 signed trusted");
        int files = same_tree(src, "/__vfs/a");
        CHECK(files == (int)st.files, "compared %d of %u files", files, st.files);
        uint64_t sz = 0;
        bool dir = false;
        CHECK(rpak_has("/__vfs/a/Big/huge.bin", &sz, &dir) && sz == BIG && !dir, "rpak_has of the big file");
        CHECK(rpak_has("/__vfs/a/Maps", NULL, &dir) && dir, "rpak_has of a folder");
        CHECK(rpak_has("/__vfs/a/caf\xc3\xa9/a b.txt", NULL, NULL), "lookup without case");
        CHECK(!rpak_has("/__vfs/a/Big/nope.bin", NULL, NULL), "a missing file");
        // the big file in the middle and in pieces (unaligned), against the disk
        snprintf(q, sizeof q, "%s/Big/huge.bin", src);
        const uint8_t* d = NULL;
        uint64_t dn = 0;
        ReFileMap* fm = re_map_file(q, &d, &dn);
        RpakReader* r = rpak_reader_create();
        CHECK(fm && r && dn == BIG, "big file mapped");
        uint8_t* buf = malloc(1u << 20);
        int64_t g = rpak_read_into(r, "/__vfs/a/Big/huge.bin", 30000123, buf, 1000000);
        CHECK(g == 1000000 && !memcmp(buf, d + 30000123, 1000000), "rpak_read_into in the middle");
        g = rpak_read_into(r, "/__vfs/a/Big/huge.bin", BIG - 100, buf, 1000);
        CHECK(g == 100 && !memcmp(buf, d + BIG - 100, 100), "rpak_read_into at the end: 100 bytes");
        CHECK(rpak_read_into(r, "/__vfs/a/Big/huge.bin", BIG, buf, 10) == 0, "rpak_read_into past the end: 0");
        CHECK(rpak_read_into(r, "/__vfs/a/none", 0, buf, 10) == -1, "rpak_read_into of a missing file: -1");
        // the whole file (hashes of the chunks not read yet were checked by now only in the middle: the rest is new)
        double t0 = re_time_seconds();
        bool same = true;
        for (uint64_t off = 0; off < BIG; off += 999983) {
            int64_t n = rpak_read_into(r, "/__vfs/a/Big/huge.bin", off, buf, 999983);
            uint64_t want = BIG - off < 999983 ? BIG - off : 999983;
            same = same && n == (int64_t)want && !memcmp(buf, d + off, (size_t)want);
        }
        double ms = (re_time_seconds() - t0) * 1000.0;
        { // (where the time goes: SHA-256 of the same bytes already in memory, one call per 256 KiB chunk)
            uint8_t hh[32];
            double h0 = re_time_seconds();
            for (uint64_t off = 0; off + 262144 <= BIG; off += 262144) re_sha256(d + off, 262144, hh);
            printf("rpak: sha256 of 64 MB in 256 KiB calls: %.1f ms\n", (re_time_seconds() - h0) * 1000.0);
        }
        CHECK(same, "the big file in pieces equals the disk's");
        printf("rpak: big file in unaligned pieces (with the comparison) %.1f ms\n", ms);
        { // the budget: the first read of every chunk (hash + decode), 1 MiB aligned reads, a fresh mount each time, the best of up to 20
            double best = 1e9;
            for (int rep = 0; rep < 20 && best > 1.5 * 64.0 * 0.9; rep++) { // (until under the budget: a busy machine only slows it)
                RpakMount* fm2 = rpak_mount_ex(signedp, "/__vfs/t", RPAK_SIG_REQUIRED, &trA, false, NULL);
                RpakReader* r2 = rpak_reader_create();
                double b0 = re_time_seconds();
                bool good = fm2 && r2;
                for (uint64_t off = 0; good && off < BIG; off += 1u << 20) good = rpak_read_into(r2, "/__vfs/t/Big/huge.bin", off, buf, 1u << 20) == (1 << 20);
                double bms = (re_time_seconds() - b0) * 1000.0;
                CHECK(good, "timed read");
                if (bms < best) best = bms;
                if (best > 1.5 * 64.0 * 0.9) re_sleep_seconds(0.25); // (let a busy moment of the machine pass)
                rpak_reader_destroy(r2);
                rpak_unmount(fm2);
            }
            printf("rpak: big file read (hash + decode, first read) %.1f ms = %.2f ms/MB\n", best, best / 64.0);
            CHECK(best / 64.0 <= 1.5, "read cost %.2f ms/MB > 1.5", best / 64.0);
        }
        // the stored entry viewed in place
        const uint8_t* vd = NULL;
        uint64_t vn = 0;
        if (rpak_view("/__vfs/a/Textures/noise.png", &vd, &vn)) {
            const uint8_t* nd = NULL;
            uint64_t nn = 0;
            snprintf(q, sizeof q, "%s/Textures/noise.png", src);
            ReFileMap* nm = re_map_file(q, &nd, &nn);
            CHECK(nm && vn == nn && !memcmp(vd, nd, (size_t)nn), "rpak_view of a stored file equals the disk's");
            re_unmap_file(nm);
        } else CHECK(false, "rpak_view of a stored (png) file");
        CHECK(!rpak_view("/__vfs/a/Maps/L0/file0.rmesh", &vd, &vn), "rpak_view refuses a compressed file");
        free(buf);
        rpak_reader_destroy(r);
        re_unmap_file(fm);
        // verify_all on the good pack
        RpakMount* m2 = rpak_mount_ex(signedp, "/__vfs/b", RPAK_SIG_REQUIRED, &trA, true, &oi);
        CHECK(m2 && oi.verified_all, "verify_all of the good pack");
        // a later mount wins for the same path
        rpak_unmount(m2);
        rpak_unmount(m);
        CHECK(!rpak_mounted(), "unmounted");
    }

    // --- a changed data byte: mount passes (O(index)), the read of that chunk fails; verify_all refuses ---
    {
        pb = read_all(signedp, &pn);
        const RpakHeader* h = (const RpakHeader*)pb;
        uint64_t at = h->data_off + h->data_bytes / 2, names = h->names_off + 5;
        free(pb);
        char bad[700];
        snprintf(bad, sizeof bad, "%s/bad_data.rpak", W);
        flip_copy(signedp, bad, at);
        RpakMount* bm = rpak_mount_ex(bad, "/__vfs/c", RPAK_SIG_REQUIRED, &trA, false, NULL);
        CHECK(bm != NULL, "a changed data byte still mounts (the hash is per chunk, at its first read)");
        if (bm) {
            RpakReader* r = rpak_reader_create();
            uint8_t* buf = malloc(1u << 20);
            bool failed = false;
            for (uint64_t off = 0; off < BIG && !failed; off += 1u << 20) failed = rpak_read_into(r, "/__vfs/c/Big/huge.bin", off, buf, 1u << 20) < 0;
            // (the flipped byte may fall in another file: then some other file's read fails)
            uint64_t n = 0;
            int failed_files = 0;
            for (int i = 0; i < 120; i++) {
                snprintf(q, sizeof q, "/__vfs/c/Maps/L%d/file%d.rmesh", i % 7, i);
                uint8_t* x = rpak_read(q, &n);
                failed_files += x == NULL;
                free(x);
            }
            CHECK(failed || failed_files > 0, "the changed data byte was read without a failure");
            free(buf);
            rpak_reader_destroy(r);
            rpak_unmount(bm);
        }
        CHECK(rpak_mount_ex(bad, "/__vfs/c", RPAK_SIG_REQUIRED, &trA, true, NULL) == NULL, "verify_all refuses the changed data");
        snprintf(bad, sizeof bad, "%s/bad_index.rpak", W);
        flip_copy(signedp, bad, names);
        CHECK(rpak_mount_ex(bad, "/__vfs/d", RPAK_SIG_REQUIRED, &trA, false, NULL) == NULL, "a changed index fails at mount (REQUIRED)");
        CHECK(rpak_mount_ex(bad, "/__vfs/d", RPAK_SIG_DEV, &trA, false, NULL) == NULL, "a changed index fails at mount (DEV too)");
        snprintf(bad, sizeof bad, "%s/bad_header.rpak", W);
        flip_copy(signedp, bad, 20); // (a signed header field: chunk_log2 / counts)
        CHECK(rpak_mount_ex(bad, "/__vfs/d", RPAK_SIG_REQUIRED, &trA, false, NULL) == NULL, "a changed header fails at mount");
        CHECK(!rpak_mounted(), "nothing left mounted");
    }

    // --- the keys: the other one refused by REQUIRED and OPTIONAL, opened by DEV; unsigned: REQUIRED refuses ---
    {
        CHECK(rpak_mount_ex(signedp, "/__vfs/e", RPAK_SIG_REQUIRED, &trB, false, NULL) == NULL, "another key: refused by REQUIRED");
        CHECK(rpak_mount_ex(signedp, "/__vfs/e", RPAK_SIG_OPTIONAL, &trB, false, NULL) == NULL, "another key: refused by OPTIONAL");
        CHECK(rpak_mount_ex(signedp, "/__vfs/e", RPAK_SIG_OPTIONAL, &trNone, false, NULL) == NULL, "no key of trust: a signed pack refused by OPTIONAL");
        RpakMount* dm = rpak_mount_ex(signedp, "/__vfs/e", RPAK_SIG_DEV, &trB, false, &oi);
        CHECK(dm && oi.signed_ && !oi.trusted, "another key: opened by DEV (not trusted)");
        rpak_unmount(dm);
        RpakBuildOptions ou = { RPAK_CODEC_ZSTD, 0, 0, 0, NULL, NULL, NULL, NULL, NULL };
        CHECK(rpak_build(src, unsignedp, &ou, &st) && !st.signed_, "unsigned pack (no key given)");
        CHECK(rpak_mount_ex(unsignedp, "/__vfs/f", RPAK_SIG_REQUIRED, &trA, false, NULL) == NULL, "unsigned: refused by REQUIRED");
        RpakMount* om = rpak_mount_ex(unsignedp, "/__vfs/f", RPAK_SIG_OPTIONAL, &trA, false, NULL);
        CHECK(om != NULL, "unsigned: opens in OPTIONAL");
        rpak_unmount(om);
        om = rpak_mount_ex(unsignedp, "/__vfs/f", RPAK_SIG_DEV, &trA, false, NULL);
        CHECK(om != NULL, "unsigned: opens in DEV");
        rpak_unmount(om);
    }

    // --- the deflate v2 pack and the v1 fixture (small tree: the maps) ---
    {
        RpakBuildOptions od = { RPAK_CODEC_DEFLATE, 0, 0, 0, NULL, ".rmesh;.png", keyA, NULL, NULL };
        CHECK(rpak_build(src, defl, &od, &st) && st.files == 121, "deflate pack (include_exts: %u files)", st.files);
        RpakMount* dm = rpak_mount_ex(defl, "/__vfs/g", RPAK_SIG_REQUIRED, &trA, true, NULL);
        CHECK(dm != NULL, "deflate v2 pack opens (REQUIRED, verify_all)");
        uint64_t n = 0;
        uint8_t* x = rpak_read("/__vfs/g/Maps/L1/file1.rmesh", &n);
        snprintf(q, sizeof q, "%s/Maps/L1/file1.rmesh", src);
        uint64_t dn = 0;
        uint8_t* y = read_all(q, &dn);
        CHECK(x && y && n == dn && !memcmp(x, y, (size_t)n), "deflate chunk equals the disk's");
        free(x), free(y);
        rpak_unmount(dm);

        snprintf(p, sizeof p, "%s/Maps", src);
        char vsrc[700];
        snprintf(vsrc, sizeof vsrc, "%s/Textures", src);
        // v1 fixture of the textures + maps folders: copy a few files into v1src
        for (int i = 0; i < 12; i++) {
            snprintf(q, sizeof q, "%s/Maps/L%d/file%d.rmesh", src, i % 7, i);
            char to[900];
            snprintf(to, sizeof to, "%s/Maps/L%d/file%d.rmesh", v1src, i % 7, i);
            uint64_t k;
            uint8_t* b = read_all(q, &k);
            if (b) write_file(to, b, (size_t)k);
            free(b);
        }
        text_file((snprintf(q, sizeof q, "%s/x/plain.txt", v1src), q), 3, 5);
        CHECK(write_v1(v1src, v1p, NULL), "v1 fixture written");
        CHECK(rpak_mount_ex(v1p, "/__vfs/h", RPAK_SIG_REQUIRED, &trA, false, NULL) == NULL, "v1: refused by REQUIRED");
        RpakMount* vm = rpak_mount_ex(v1p, "/__vfs/h", RPAK_SIG_OPTIONAL, &trA, false, &oi);
        CHECK(vm && oi.version == 1 && !oi.signed_, "v1: opens in OPTIONAL");
        if (vm) {
            CHECK(same_tree(v1src, "/__vfs/h") == 13, "v1: every file equals the disk's");
            RpakReader* r = rpak_reader_create();
            uint8_t b[64];
            snprintf(q, sizeof q, "%s/Maps/L2/file2.rmesh", v1src);
            const uint8_t* d = NULL;
            uint64_t dn2 = 0;
            ReFileMap* fm = re_map_file(q, &d, &dn2);
            CHECK(fm && rpak_read_into(r, "/__vfs/h/Maps/L2/file2.rmesh", 10, b, 64) == 64 && !memcmp(b, d + 10, 64), "v1: rpak_read_into");
            re_unmap_file(fm);
            rpak_reader_destroy(r);
            // a newer mount wins over an older one for the same path (mods over Content)
            RpakMount* m3 = rpak_mount_ex(signedp, "/__vfs/h", RPAK_SIG_REQUIRED, &trA, false, NULL);
            CHECK(m3 && rpak_mounted(), "two mounts at once");
            uint64_t ssz = 0;
            CHECK(rpak_has("/__vfs/h/Maps/L2/file2.rmesh", &ssz, NULL) && ssz > 0, "the newer mount answers");
            rpak_unmount(m3);
        }
        rpak_unmount_all();
        CHECK(!rpak_mounted(), "unmount_all");
    }

    // --- the 16 mounts' limit ---
    {
        int ok = 0;
        for (int i = 0; i < RPAK_MAX_MOUNTS + 2; i++) {
            snprintf(q, sizeof q, "/__vfs/m%d", i);
            ok += rpak_mount_ex(unsignedp, q, RPAK_SIG_OPTIONAL, &trA, false, NULL) != NULL;
        }
        CHECK(ok == RPAK_MAX_MOUNTS, "mounted %d packs (max %d)", ok, RPAK_MAX_MOUNTS);
        rpak_unmount_all();
    }

    // --- the budgets: mounting 10k entries (signed), best of 5 ---
    {
        char manyp[700];
        snprintf(manyp, sizeof manyp, "%s/many.rpak", W);
        CHECK(rpak_build(many, manyp, &o, &st) && st.files == 10000 && st.signed_, "10k-entry pack");
        double best = 1e9;
        for (int i = 0; i < 5; i++) {
            RpakOpenInfo mi;
            RpakMount* mm = rpak_mount_ex(manyp, "/__vfs/many", RPAK_SIG_REQUIRED, &trA, false, &mi);
            CHECK(mm != NULL, "10k mount");
            if (mm && mi.ms < best) best = mi.ms;
            rpak_unmount(mm);
        }
        printf("rpak: mount of 10k signed entries %.2f ms\n", best);
        CHECK(best <= 5.0, "mount of 10k entries %.2f ms > 5 ms", best);
        RpakMount* mm = rpak_mount_ex(manyp, "/__vfs/many", RPAK_SIG_REQUIRED, &trA, false, NULL);
        CHECK(mm && same_tree(many, "/__vfs/many") == 10000, "10k entries equal the disk's");
        rpak_unmount(mm);
    }

    // --- rpak_trust_patch: the block found by its magic (even cut by the read's border), written; two or none: refused ---
    {
        enum { SZ = 2621440 };
        uint8_t* b = calloc(1, SZ);
        RpakTrust blk;
        make_trust(&blk, NULL);
        memcpy(b + 1048576 - 8, &blk, sizeof blk);
        char exe[700];
        snprintf(exe, sizeof exe, "%s/fake.exe", W);
        write_file(exe, b, SZ);
        RpakTrust want;
        make_trust(&want, pubA);
        want.content_policy = RPAK_SIG_REQUIRED, want.mods_policy = RPAK_SIG_OPTIONAL;
        CHECK(rpak_trust_patch(exe, &want), "trust patch (the block cut by the read's border)");
        uint64_t n;
        uint8_t* r = read_all(exe, &n);
        CHECK(r && n == SZ && !memcmp(r + 1048576 - 8, &want, sizeof want), "the block holds the keys and policies");
        CHECK(r && r[SZ - 1] == 0 && r[0] == 0, "nothing else touched");
        free(r);
        memcpy(b + 2000000, &blk, sizeof blk);
        memcpy(b + 1048576 - 8, &blk, sizeof blk);
        write_file(exe, b, SZ);
        CHECK(!rpak_trust_patch(exe, &want), "two magics: refused");
        memset(b, 0, SZ);
        write_file(exe, b, SZ);
        CHECK(!rpak_trust_patch(exe, &want), "no magic: refused");
        free(b);
        const RpakTrust* emb = rpak_embedded_trust();
        CHECK(emb && emb->key_count == 0 && emb->content_policy == RPAK_SIG_DEV, "the editor's embedded block: no keys, Development");
    }

    // the key files and the work folder gone
    re_remove_tree(W);
    if (g_fail) {
        printf("rpak_roundtrip: %d FAIL\n", g_fail);
        return 1;
    }
    printf("rpak_roundtrip OK\n");
    return 0;
}
