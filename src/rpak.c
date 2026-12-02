#include "rpak.h"

#include <stdlib.h>
#include <string.h>

#include "platform.h"
#include "platform_files.h"
#include "re_crypto.h"
#include "re_zlib.h"

#ifdef RE_HAVE_ZSTD
#include <zstd.h>
#endif

// (C2) Format: see rpak.h. v1 (0.52, still opened):
//   header  "RPAK" u32 version (1), u32 count, u32 pad, u64 index offset, u64 index bytes, u64 FNV-1a of the index,
//           u64 FNV-1a of the data (every file's stored bytes in order)
//   data    the files' stored bytes, one after another
//   index   per file (sorted by path, case-insensitive): u16 path bytes, path (UTF-8, '/'), u64 offset, u64 stored, u64 size,
//           u32 flags (1: deflated)
_Static_assert(RPAK_PUB_LEN == RE_P256_PUB_LEN && RPAK_SIG_LEN == RE_P256_SIG_LEN, "rpak keys / signatures are re_crypto.h's");

#ifdef _WIN32
#define RE_FSEEK64 _fseeki64
#else
#define RE_FSEEK64 fseeko
#endif

typedef struct V1Ext { uint64_t off, stored; uint32_t flags; } V1Ext;

struct RpakMount {
    ReFileMap* map;
    const uint8_t* data;
    uint64_t bytes;
    uint32_t version, n, chunk_log2, chunk_count;
    bool signed_, trusted;
    const RpakEntry* ent;  // v2: in the mapping; v1: v1_ent
    const RpakChunk* chk;  // v2 only
    const char* names;
    RpakEntry* v1_ent;     // v1 (owned)
    char* v1_names;
    V1Ext* v1_ext;
    uint64_t* verified;    // v2: one bit per chunk (set atomically after its SHA-256 matched)
    char root[1100];       // normalized: '/', no trailing '/' (compared without case)
    size_t root_len;
    char pack[260];
};

static RpakMount* g_mounts[RPAK_MAX_MOUNTS];
static int g_n;

struct RpakReader {
    void* dctx;       // ZSTD_DCtx*
    uint8_t* scratch; // a partial chunk's raw bytes
    size_t cap;
    bool lazy;        // the temporary one of rpak_read (creates its context when a zstd chunk comes)
};

// --- Helpers ---
static void zero_mem(void* p, size_t n) {
    volatile uint8_t* v = p;
    while (n--) *v++ = 0;
}
static uint64_t fnv(uint64_t h, const uint8_t* p, size_t n) {
    for (size_t i = 0; i < n; i++) h = (h ^ p[i]) * 1099511628211ull;
    return h;
}
static void norm(const char* in, char* out, size_t cap) {
    size_t k = 0;
    for (size_t i = 0; in[i] && k + 1 < cap; i++) {
        char c = in[i] == '\\' ? '/' : in[i];
        if (c == '/' && k > 0 && out[k - 1] == '/') continue; // (a doubled separator)
        out[k++] = c;
    }
    while (k > 0 && out[k - 1] == '/') k--;
    out[k] = 0;
}
static inline int lc(int c) { return c >= 'A' && c <= 'Z' ? c + 32 : c; }
// paths compared without case, by length (the names are not 0-terminated); shorter first on a common prefix
static int cmp_n(const char* a, size_t al, const char* b, size_t bl) {
    size_t n = al < bl ? al : bl;
    for (size_t i = 0; i < n; i++) {
        int x = lc((unsigned char)a[i]), y = lc((unsigned char)b[i]);
        if (x != y) return x - y;
    }
    return al == bl ? 0 : (al < bl ? -1 : 1);
}
static bool has_ext(const char* path, const char* list) { // list: ".png;.ogg"
    const char* dot = strrchr(path, '.');
    const char* sl = strrchr(path, '/');
    if (!dot || (sl && sl > dot) || !list) return false;
    size_t dl = strlen(dot);
    for (const char* p = list; *p;) {
        const char* e = strchr(p, ';');
        size_t l = e ? (size_t)(e - p) : strlen(p);
        if (l == dl && !cmp_n(dot, dl, p, l)) return true;
        p += l + (e ? 1 : 0);
    }
    return false;
}
static void warn_once(const char* what, const char* pack) {
    static volatile int32_t said;
    if (re_atomic_cas(&said, 0, 1)) printf("[RealEngine] aviso: pacote alterado (%s: %s)\n", what, pack);
}

// --- Embedded trust (the game's executable; Package Game patches the copy in the package) ---
static volatile RpakTrust s_trust = { RPAK_TRUST_MAGIC, 1, RPAK_SIG_DEV, RPAK_SIG_DEV, 0, { { 0 } } };

static void trust_needle(char out[16]) { // (assembled, so the executable holds the magic once: in the block)
    static const char a[] = "RIVORA-", b[] = "PAKTRUST";
    memcpy(out, a, 7), memcpy(out + 7, b, 9);
}

const RpakTrust* rpak_embedded_trust(void) {
    static RpakTrust snap;
    static volatile int32_t done;
    if (!done) {
        const volatile uint8_t* src = (const volatile uint8_t*)&s_trust;
        for (size_t i = 0; i < sizeof snap; i++) ((uint8_t*)&snap)[i] = src[i];
        char needle[16];
        trust_needle(needle);
        if (memcmp(snap.magic, needle, 16) || snap.version != 1 || snap.key_count > RPAK_MAX_TRUST_KEYS) {
            memset(&snap, 0, sizeof snap); // (a mangled block trusts nothing and requires nothing)
            memcpy(snap.magic, needle, 16);
            snap.version = 1;
        }
        re_atomic_store(&done, 1);
    }
    return &snap;
}

bool rpak_trust_patch(const char* exe_path, const RpakTrust* trust) {
    char needle[16];
    trust_needle(needle);
    FILE* f = re_fopen(exe_path, "rb+");
    if (!f) return false;
    enum { BLOCK = 1 << 20 };
    uint8_t* buf = malloc(BLOCK + 16);
    bool ok = buf != NULL;
    int64_t at = -1;
    int found = 0;
    uint64_t base = 0; // file offset of buf[0]
    size_t keep = 0;   // bytes carried over from the previous block (a magic cut by the border)
    while (ok) {
        size_t got = fread(buf + keep, 1, BLOCK, f);
        size_t total = keep + got;
        for (size_t i = 0; i + 16 <= total; i++) {
            if (buf[i] == (uint8_t)needle[0] && !memcmp(buf + i, needle, 16)) {
                found++;
                at = (int64_t)(base + i);
            }
        }
        if (got == 0) break;
        size_t carry = total >= 15 ? 15 : total;
        memmove(buf, buf + total - carry, carry);
        base += total - carry;
        keep = carry;
    }
    free(buf);
    if (!ok || found != 1) {
        fclose(f);
        return false;
    }
    RpakTrust t;
    memcpy(&t, trust, sizeof t);
    memcpy(t.magic, needle, 16);
    t.version = 1;
    if (t.key_count > RPAK_MAX_TRUST_KEYS) t.key_count = RPAK_MAX_TRUST_KEYS;
    ok = RE_FSEEK64(f, at, SEEK_SET) == 0 && fwrite(&t, 1, sizeof t, f) == sizeof t;
    ok = fclose(f) == 0 && ok;
    return ok;
}

// --- The signing key (the private key never leaves these functions' stack) ---
// 1: loaded, 0: none given, -1: given but unreadable / invalid
static int load_priv(const char* key_path, uint8_t priv[RE_P256_PRIV_LEN]) {
    const char* kp = key_path && key_path[0] ? key_path : getenv("REALENGINE_PAK_KEY");
    if (!kp || !kp[0]) return 0;
    FILE* f = re_fopen(kp, "rb");
    if (!f) return -1;
    char text[512];
    size_t n = fread(text, 1, sizeof text - 1, f);
    fclose(f);
    text[n] = 0;
    int r = re_hex_decode(text, priv, RE_P256_PRIV_LEN) == RE_P256_PRIV_LEN ? 1 : -1;
    zero_mem(text, sizeof text);
    return r;
}
bool rpak_key_public(const char* key_path, uint8_t pub[RPAK_PUB_LEN]) {
    uint8_t priv[RE_P256_PRIV_LEN];
    bool ok = load_priv(key_path, priv) == 1;
    if (ok) memcpy(pub, priv, RPAK_PUB_LEN);
    zero_mem(priv, sizeof priv);
    return ok;
}

// --- Writing ---
typedef struct WEnt { char* path; uint64_t size; } WEnt;
typedef struct Walk { char base[1100]; char rel[1100]; WEnt* e; uint32_t n, cap; const char* include; } Walk;
static void walk_dir(Walk* w);
static void on_entry(void* user, const ReDirEntry* d) {
    Walk* w = user;
    size_t rl = strlen(w->rel);
    char save[1100];
    memcpy(save, w->rel, rl + 1);
    if (rl) snprintf(w->rel + rl, sizeof w->rel - rl, "/%s", d->name);
    else snprintf(w->rel, sizeof w->rel, "%s", d->name);
    if (d->is_dir) walk_dir(w);
    else if (w->n < 1000000 && (!w->include || has_ext(w->rel, w->include))) {
        if (w->n == w->cap) {
            uint32_t nc = w->cap ? w->cap * 2 : 256;
            WEnt* ne = realloc(w->e, sizeof *ne * nc);
            if (!ne) { memcpy(w->rel, save, rl + 1); return; }
            w->e = ne, w->cap = nc;
        }
        WEnt* e = &w->e[w->n++];
        e->path = _strdup(w->rel);
        e->size = d->size;
    }
    memcpy(w->rel, save, rl + 1);
}
static void walk_dir(Walk* w) {
    char full[2300];
    snprintf(full, sizeof full, w->rel[0] ? "%s/%s" : "%s", w->base, w->rel);
    re_dir_walk(full, on_entry, w);
}
static int cmp_went(const void* a, const void* b) {
    const char* x = ((const WEnt*)a)->path;
    const char* y = ((const WEnt*)b)->path;
    return cmp_n(x, strlen(x), y, strlen(y));
}

bool rpak_build(const char* dir, const char* out, const RpakBuildOptions* opt, RpakStats* st) {
    double t0 = re_time_seconds();
    RpakBuildOptions o = { RPAK_CODEC_ZSTD, 0, 0, 0, NULL, NULL, NULL, NULL, NULL };
    if (opt) o = *opt;
    uint32_t codec = o.codec;
#ifndef RE_HAVE_ZSTD
    if (codec == RPAK_CODEC_ZSTD) codec = RPAK_CODEC_DEFLATE; // (built without zstd)
#endif
    if (codec > RPAK_CODEC_ZSTD) codec = RPAK_CODEC_DEFLATE;
    uint32_t lg = o.chunk_log2 ? o.chunk_log2 : RPAK_CHUNK_LOG2_DEFAULT;
    if (lg < 12 || lg > 22) lg = RPAK_CHUNK_LOG2_DEFAULT;
    uint32_t pct = o.min_saving_pct ? o.min_saving_pct : 10;
    const char* store_exts = o.store_exts ? o.store_exts : ".png;.jpg;.jpeg;.webp;.ogg;.mp3;.ktx2;.mp4;.zip";
    const uint64_t chunk = 1ull << lg;
    if (st) memset(st, 0, sizeof *st);

    Walk w;
    memset(&w, 0, sizeof w);
    snprintf(w.base, sizeof w.base, "%s", dir);
    w.include = o.include_exts;
    walk_dir(&w);
    uint64_t names_bytes = 0;
    uint64_t total_chunks = 0;
    bool ok = true;
    for (uint32_t i = 0; i < w.n; i++) { // (sorted by the normalized path: the reader's binary search)
        char nm[1100];
        norm(w.e[i].path, nm, sizeof nm);
        free(w.e[i].path);
        w.e[i].path = _strdup(nm);
        size_t l = strlen(nm);
        if (l == 0 || l > 65535u) ok = false;
        names_bytes += l;
        total_chunks += (w.e[i].size + chunk - 1) >> lg;
    }
    qsort(w.e, w.n, sizeof *w.e, cmp_went);
    for (uint32_t i = 1; ok && i < w.n; i++) ok = cmp_went(&w.e[i - 1], &w.e[i]) < 0; // (two paths differing by case only)
    if (names_bytes > 0xFFFFFFFFull || total_chunks > 0xFFFFFFFFull) ok = false;

    const uint64_t entries_off = sizeof(RpakHeader);
    const uint64_t chunks_off = entries_off + 24ull * w.n;
    const uint64_t names_off = chunks_off + 56ull * total_chunks;
    const uint64_t data_off = (names_off + names_bytes + 7u) & ~7ull;
    const uint64_t meta_bytes = names_off + names_bytes - entries_off;
    uint8_t* meta = ok ? calloc(1, (size_t)meta_bytes + 1u) : NULL; // entries + chunks + names, one region
    RpakEntry* ent = (RpakEntry*)meta;
    RpakChunk* chk = (RpakChunk*)(meta ? meta + 24ull * w.n : NULL);
    char* names = (char*)(meta ? meta + (names_off - entries_off) : NULL);
    ok = ok && meta;

    uint8_t priv[RE_P256_PRIV_LEN];
    int key = ok ? load_priv(o.key_path, priv) : 0;
    if (key < 0) {
        printf("[RealEngine] Pacote: a chave de assinatura nao pode ser lida\n");
        ok = false;
    }

    char tmp[1400];
    snprintf(tmp, sizeof tmp, "%s.tmp", out);
    FILE* f = ok ? re_fopen(tmp, "wb") : NULL;
    ok = ok && f;
    if (f) setvbuf(f, NULL, _IOFBF, 1 << 20);
    uint64_t at = data_off, raw_total = 0;
    uint32_t ci = 0;
    uint8_t* cbuf = NULL;
    size_t cbuf_cap = 0;
#ifdef RE_HAVE_ZSTD
    ZSTD_CCtx* cctx = ok && codec == RPAK_CODEC_ZSTD ? ZSTD_createCCtx() : NULL;
    if (ok && codec == RPAK_CODEC_ZSTD) {
        cbuf_cap = ZSTD_compressBound((size_t)chunk);
        cbuf = malloc(cbuf_cap);
        ok = cctx && cbuf;
    }
#endif
    ok = ok && RE_FSEEK64(f, (int64_t)data_off, SEEK_SET) == 0;
    uint64_t name_at = 0;
    for (uint32_t i = 0; ok && i < w.n; i++) {
        const char* path = w.e[i].path;
        size_t pl = strlen(path);
        RpakEntry* e = &ent[i];
        e->name_off = (uint32_t)name_at, e->name_len = (uint16_t)pl;
        memcpy(names + name_at, path, pl);
        name_at += pl;
        e->size = w.e[i].size;
        e->first_chunk = ci;
        e->chunk_count = (uint32_t)((e->size + chunk - 1) >> lg);
        if (!e->size) continue;
        char full[2300];
        snprintf(full, sizeof full, "%s/%s", dir, path);
        const uint8_t* d = NULL;
        uint64_t sz = 0;
        ReFileMap* m = re_map_file(full, &d, &sz);
        if (!m || sz != e->size) { // (a file that changed since the walk, or unreadable)
            ok = false;
            re_unmap_file(m);
            break;
        }
        bool store_all = codec == RPAK_CODEC_STORE || has_ext(path, store_exts);
        for (uint32_t k = 0; ok && k < e->chunk_count; k++, ci++) {
            if (o.cancel && o.cancel(o.user)) { ok = false; break; }
            uint64_t from = (uint64_t)k << lg;
            uint32_t rawn = (uint32_t)(sz - from < chunk ? sz - from : chunk);
            const uint8_t* put = d + from;
            uint32_t stored = rawn, cod = RPAK_CODEC_STORE;
            uint8_t* z = NULL;
            if (!store_all) {
                size_t zn = 0;
                if (codec == RPAK_CODEC_ZSTD) {
#ifdef RE_HAVE_ZSTD
                    zn = ZSTD_compressCCtx(cctx, cbuf, cbuf_cap, put, rawn, o.level > 0 ? o.level : 9);
                    if (ZSTD_isError(zn)) zn = 0;
                    if (zn && zn < rawn - (uint64_t)rawn * pct / 100u) put = cbuf, stored = (uint32_t)zn, cod = RPAK_CODEC_ZSTD;
#endif
                } else {
                    z = re_deflate(put, rawn, &zn);
                    if (z && zn < rawn - (uint64_t)rawn * pct / 100u) put = z, stored = (uint32_t)zn, cod = RPAK_CODEC_DEFLATE;
                }
            }
            RpakChunk* c = &chk[ci];
            c->off = at, c->stored = stored, c->raw = rawn, c->codec = cod;
            ok = re_sha256(put, stored, c->sha256) && fwrite(put, 1, stored, f) == stored;
            at += stored;
            free(z);
        }
        raw_total += sz;
        re_unmap_file(m);
    }
    free(cbuf);
#ifdef RE_HAVE_ZSTD
    if (cctx) ZSTD_freeCCtx(cctx);
#endif
    bool is_signed = false;
    if (ok) { // the header, signed over its first RPAK_SIGNED_BYTES, then the meta region
        RpakHeader h;
        memset(&h, 0, sizeof h);
        h.magic = RPAK_MAGIC, h.version = RPAK_VERSION, h.entry_count = w.n, h.chunk_log2 = lg, h.chunk_count = ci;
        h.entries_off = entries_off, h.chunks_off = chunks_off, h.names_off = names_off, h.names_bytes = names_bytes;
        h.data_off = data_off, h.data_bytes = at - data_off;
        ok = re_sha256(meta, (size_t)meta_bytes, h.meta_sha256);
        if (ok && key == 1) {
            uint8_t hh[RE_SHA256_LEN], kid[RE_SHA256_LEN];
            h.flags |= RPAK_HF_SIGNED;
            ok = re_sha256(priv, RPAK_PUB_LEN, kid) && re_sha256(&h, RPAK_SIGNED_BYTES, hh) && re_p256_sign(priv, hh, h.sig);
            memcpy(h.key_id, kid, 8);
            is_signed = ok;
        }
        ok = ok && RE_FSEEK64(f, 0, SEEK_SET) == 0 && fwrite(&h, 1, sizeof h, f) == sizeof h;
        ok = ok && fwrite(meta, 1, (size_t)meta_bytes, f) == (size_t)meta_bytes;
    }
    zero_mem(priv, sizeof priv);
    if (f) ok = fclose(f) == 0 && ok;
    if (ok) {
        re_remove_file(out);
        ok = re_move_path(tmp, out);
    }
    if (!ok && f) re_remove_file(tmp);
    if (st && ok) {
        st->files = w.n, st->chunks = ci, st->raw = raw_total, st->packed = at, st->signed_ = is_signed;
        st->ms = (re_time_seconds() - t0) * 1000.0;
    }
    for (uint32_t i = 0; i < w.n; i++) free(w.e[i].path);
    free(w.e);
    free(meta);
    return ok;
}

bool rpak_write_dir(const char* dir, const char* out, RpakStats* st) { return rpak_build(dir, out, NULL, st); }

// --- Reading ---
bool rpak_mounted(void) { return g_n > 0; }

static const char* name_of(const RpakMount* m, const RpakEntry* e) { return m->names + e->name_off; }

// the path relative to the mount's root (path normalized) or NULL when it isn't under it
static const char* rel_of(const RpakMount* m, const char* buf) {
    if (strlen(buf) < m->root_len || cmp_n(buf, m->root_len, m->root, m->root_len)) return NULL;
    if (buf[m->root_len] == 0) return buf + m->root_len; // (the root itself: "")
    if (buf[m->root_len] != '/') return NULL;
    return buf + m->root_len + 1;
}
static const RpakEntry* find(const RpakMount* m, const char* rel) {
    size_t rl = strlen(rel);
    uint32_t lo = 0, hi = m->n;
    while (lo < hi) {
        uint32_t mid = lo + (hi - lo) / 2;
        const RpakEntry* e = &m->ent[mid];
        int c = cmp_n(name_of(m, e), e->name_len, rel, rl);
        if (!c) return e;
        if (c < 0) lo = mid + 1;
        else hi = mid;
    }
    return NULL;
}
// the first entry whose path is >= rel + "/" (a folder in the pack)
static uint32_t first_under(const RpakMount* m, const char* rel) {
    size_t rl = strlen(rel);
    uint32_t lo = 0, hi = m->n;
    char key[1104];
    snprintf(key, sizeof key, rl ? "%s/" : "%s", rel);
    size_t kl = strlen(key);
    while (lo < hi) {
        uint32_t mid = lo + (hi - lo) / 2;
        const RpakEntry* e = &m->ent[mid];
        if (cmp_n(name_of(m, e), e->name_len, key, kl) < 0) lo = mid + 1;
        else hi = mid;
    }
    return lo;
}
static bool is_under(const RpakMount* m, uint32_t i, const char* rel, size_t rl) {
    if (i >= m->n) return false;
    const RpakEntry* e = &m->ent[i];
    if (!rl) return true;
    const char* p = name_of(m, e);
    return e->name_len > rl && !cmp_n(p, rl, rel, rl) && p[rl] == '/';
}

static bool mount_has(const RpakMount* m, const char* buf, uint64_t* size, bool* is_dir) {
    const char* rel = rel_of(m, buf);
    if (!rel) return false;
    const RpakEntry* e = rel[0] ? find(m, rel) : NULL;
    if (e) {
        if (size) *size = e->size;
        if (is_dir) *is_dir = false;
        return true;
    }
    if (is_under(m, first_under(m, rel), rel, strlen(rel))) {
        if (size) *size = 0;
        if (is_dir) *is_dir = true;
        return true;
    }
    return false;
}

bool rpak_has(const char* path, uint64_t* size, bool* is_dir) {
    char buf[1100];
    norm(path, buf, sizeof buf);
    for (int i = g_n - 1; i >= 0; i--)
        if (mount_has(g_mounts[i], buf, size, is_dir)) return true;
    return false;
}

static bool lookup(const char* path, const RpakMount** mo, const RpakEntry** eo) {
    char buf[1100];
    norm(path, buf, sizeof buf);
    for (int i = g_n - 1; i >= 0; i--) {
        const RpakMount* m = g_mounts[i];
        const char* rel = rel_of(m, buf);
        const RpakEntry* e = rel && rel[0] ? find(m, rel) : NULL;
        if (e) { *mo = m, *eo = e; return true; }
    }
    return false;
}

// --- A chunk: its hash (once), then its bytes ---
static bool chunk_ok(RpakMount* m, uint32_t ci) {
    uint64_t bit = 1ull << (ci & 63);
    volatile uint64_t* w = (volatile uint64_t*)&m->verified[ci >> 6];
    if (*w & bit) return true;
    const RpakChunk* c = &m->chk[ci];
    uint8_t h[RE_SHA256_LEN];
    if (!re_sha256(m->data + c->off, c->stored, h) || memcmp(h, c->sha256, RE_SHA256_LEN)) {
        warn_once("chunk", m->pack);
        return false;
    }
    re_atomic_or64(w, bit);
    return true;
}
static bool chunk_decode(const RpakMount* m, RpakReader* r, const RpakChunk* c, uint8_t* dst) {
    const uint8_t* p = m->data + c->off;
    switch (c->codec) {
    case RPAK_CODEC_STORE: memcpy(dst, p, c->raw); return true;
    case RPAK_CODEC_DEFLATE: return re_inflate(p, c->stored, dst, c->raw);
    case RPAK_CODEC_ZSTD:
#ifdef RE_HAVE_ZSTD
        if (!r->dctx) r->dctx = ZSTD_createDCtx();
        if (!r->dctx) return false;
        size_t got = ZSTD_decompressDCtx((ZSTD_DCtx*)r->dctx, dst, c->raw, p, c->stored);
        return !ZSTD_isError(got) && got == c->raw;
#else
        (void)r;
        return false;
#endif
    }
    return false;
}

static int64_t entry_read(RpakMount* m, RpakReader* r, const RpakEntry* e, uint64_t off, uint8_t* dst, uint64_t n) {
    if (off >= e->size) return 0;
    if (n > e->size - off) n = e->size - off;
    if (!n) return 0;
    if (m->version == 1) { // (v1: the file inflated whole)
        const V1Ext* x = &m->v1_ext[e->first_chunk];
        if (!(x->flags & 1u)) {
            memcpy(dst, m->data + x->off + off, (size_t)n);
            return (int64_t)n;
        }
        uint8_t* tmp = malloc((size_t)e->size);
        if (!tmp) return -1;
        bool ok = re_inflate(m->data + x->off, (size_t)x->stored, tmp, (size_t)e->size);
        if (ok) memcpy(dst, tmp + off, (size_t)n);
        free(tmp);
        return ok ? (int64_t)n : -1;
    }
    const uint32_t lg = m->chunk_log2;
    uint64_t done = 0;
    while (done < n) {
        uint64_t pos = off + done;
        uint32_t ci = e->first_chunk + (uint32_t)(pos >> lg);
        uint64_t in = pos & ((1ull << lg) - 1);
        const RpakChunk* c = &m->chk[ci];
        uint64_t take = n - done < c->raw - in ? n - done : c->raw - in;
        if (!chunk_ok(m, ci)) return -1;
        if (in == 0 && take == c->raw) {
            if (!chunk_decode(m, r, c, dst + done)) return -1;
        } else {
            if (r->cap < c->raw) {
                uint8_t* s = realloc(r->scratch, c->raw);
                if (!s) return -1;
                r->scratch = s, r->cap = c->raw;
            }
            if (!chunk_decode(m, r, c, r->scratch)) return -1;
            memcpy(dst + done, r->scratch + in, (size_t)take);
        }
        done += take;
    }
    return (int64_t)n;
}

RpakReader* rpak_reader_create(void) {
    RpakReader* r = calloc(1, sizeof *r);
    if (!r) return NULL;
    r->cap = (size_t)1 << RPAK_CHUNK_LOG2_DEFAULT;
    r->scratch = malloc(r->cap);
#ifdef RE_HAVE_ZSTD
    r->dctx = ZSTD_createDCtx();
    if (!r->dctx) r->cap = 0;
#endif
    if (!r->scratch) r->cap = 0;
    return r;
}
void rpak_reader_destroy(RpakReader* r) {
    if (!r) return;
#ifdef RE_HAVE_ZSTD
    if (r->dctx) ZSTD_freeDCtx((ZSTD_DCtx*)r->dctx);
#endif
    free(r->scratch);
    free(r);
}

int64_t rpak_read_into(RpakReader* r, const char* path, uint64_t offset, void* dst, uint64_t n) {
    const RpakMount* cm;
    const RpakEntry* e;
    if (!r || !lookup(path, &cm, &e)) return -1;
    return entry_read((RpakMount*)cm, r, e, offset, dst, n);
}

uint8_t* rpak_read(const char* path, uint64_t* size) {
    const RpakMount* cm;
    const RpakEntry* e;
    if (!lookup(path, &cm, &e)) return NULL;
    uint8_t* out = malloc(e->size ? (size_t)e->size : 1u);
    if (!out) return NULL;
    RpakReader tmp = { 0 };
    int64_t got = e->size ? entry_read((RpakMount*)cm, &tmp, e, 0, out, e->size) : 0;
#ifdef RE_HAVE_ZSTD
    if (tmp.dctx) ZSTD_freeDCtx((ZSTD_DCtx*)tmp.dctx);
#endif
    free(tmp.scratch);
    if (got != (int64_t)e->size) {
        free(out);
        return NULL;
    }
    *size = e->size;
    return out;
}

bool rpak_view(const char* path, const uint8_t** data, uint64_t* size) {
    const RpakMount* cm;
    const RpakEntry* e;
    if (!lookup(path, &cm, &e) || cm->version < 2) return false;
    RpakMount* m = (RpakMount*)cm;
    if (!e->chunk_count) {
        *data = m->data, *size = 0;
        return true;
    }
    for (uint32_t k = 0; k < e->chunk_count; k++) {
        const RpakChunk* c = &m->chk[e->first_chunk + k];
        if (c->codec != RPAK_CODEC_STORE) return false;
        if (k && c->off != m->chk[e->first_chunk + k - 1].off + m->chk[e->first_chunk + k - 1].stored) return false;
    }
    for (uint32_t k = 0; k < e->chunk_count; k++)
        if (!chunk_ok(m, e->first_chunk + k)) return false;
    *data = m->data + m->chk[e->first_chunk].off, *size = e->size;
    return true;
}

// --- Walking folders ---
static void mount_walk(const RpakMount* m, const char* rel, void (*fn)(void*, const ReDirEntry*), void* user) {
    size_t rl = strlen(rel);
    char last_dir[1100] = "";
    size_t last_len = 0;
    for (uint32_t i = first_under(m, rel); is_under(m, i, rel, rl); i++) {
        const RpakEntry* e = &m->ent[i];
        const char* rest = name_of(m, e) + (rl ? rl + 1 : 0);
        size_t restlen = e->name_len - (rl ? rl + 1 : 0);
        const char* slash = memchr(rest, '/', restlen);
        char name[1100];
        if (slash) { // a folder: once
            size_t nl = (size_t)(slash - rest);
            if (nl >= sizeof name) continue;
            memcpy(name, rest, nl), name[nl] = 0;
            if (last_len == nl && !cmp_n(name, nl, last_dir, nl)) continue;
            memcpy(last_dir, name, nl + 1), last_len = nl;
            ReDirEntry de = { name, true, 0, 0 };
            fn(user, &de);
        } else {
            if (restlen >= sizeof name) continue;
            memcpy(name, rest, restlen), name[restlen] = 0;
            ReDirEntry de = { name, false, e->size, 0 };
            fn(user, &de);
        }
    }
}

typedef struct WalkCtx { void (*fn)(void*, const ReDirEntry*); void* user; int mi; char dir[1100]; } WalkCtx;
static void walk_filter(void* u, const ReDirEntry* e) { // (an older mount's entry hidden by a newer one's)
    WalkCtx* w = u;
    char child[2300];
    snprintf(child, sizeof child, "%s/%s", w->dir, e->name);
    char nc[1100];
    norm(child, nc, sizeof nc);
    for (int j = g_n - 1; j > w->mi; j--)
        if (mount_has(g_mounts[j], nc, NULL, NULL)) return;
    w->fn(w->user, e);
}

bool rpak_walk(const char* dir, void (*fn)(void* user, const ReDirEntry* e), void* user) {
    WalkCtx w = { fn, user, 0, "" };
    norm(dir, w.dir, sizeof w.dir);
    bool any = false;
    for (int i = g_n - 1; i >= 0; i--) {
        const RpakMount* m = g_mounts[i];
        const char* rel = rel_of(m, w.dir);
        if (!rel) continue;
        if (rel[0] && !is_under(m, first_under(m, rel), rel, strlen(rel))) continue;
        if (!rel[0] && !m->n) continue;
        w.mi = i;
        mount_walk(m, rel, walk_filter, &w);
        any = true;
    }
    return any;
}

// --- Mounting ---
static bool refuse(const char* pack, const char* why) {
    printf("[RealEngine] aviso: %s: pacote recusado (%s)\n", pack, why);
    return false;
}

static bool v1_open(RpakMount* m, const char* pack) {
    const uint8_t* d = m->data;
    uint64_t sz = m->bytes;
    uint32_t cnt;
    uint64_t io, ib, ih, dh;
    if (sz < 48) return false;
    memcpy(&cnt, d + 8, 4);
    memcpy(&io, d + 16, 8), memcpy(&ib, d + 24, 8), memcpy(&ih, d + 32, 8), memcpy(&dh, d + 40, 8);
    if (io < 48 || io > sz || ib > sz - io || fnv(1469598103934665603ull, d + io, (size_t)ib) != ih ||
        fnv(1469598103934665603ull, d + 48, (size_t)(io - 48)) != dh) { // (the index's and the data's check)
        return refuse(pack, "v1: hash");
    }
    RpakEntry* e = calloc(cnt ? cnt : 1, sizeof *e);
    V1Ext* x = calloc(cnt ? cnt : 1, sizeof *x);
    char* names = malloc((size_t)ib + 1u);
    if (!e || !x || !names) { free(e), free(x), free(names); return false; }
    uint64_t at = io, nat = 0;
    for (uint32_t i = 0; i < cnt; i++) {
        uint16_t pl;
        if (at + 30 > io + ib) { free(e), free(x), free(names); return refuse(pack, "v1: index"); }
        memcpy(&pl, d + at, 2);
        if (at + 30u + pl > io + ib) { free(e), free(x), free(names); return refuse(pack, "v1: index"); }
        uint64_t size;
        memcpy(names + nat, d + at + 2, pl);
        memcpy(&x[i].off, d + at + 2 + pl, 8), memcpy(&x[i].stored, d + at + 10 + pl, 8), memcpy(&size, d + at + 18 + pl, 8);
        memcpy(&x[i].flags, d + at + 26 + pl, 4);
        if (x[i].off < 48 || x[i].off > io || x[i].stored > io - x[i].off || ((x[i].flags & 1u) ? 0 : x[i].stored != size)) {
            free(e), free(x), free(names);
            return refuse(pack, "v1: entry");
        }
        e[i].name_off = (uint32_t)nat, e[i].name_len = pl, e[i].first_chunk = i, e[i].chunk_count = 1, e[i].size = size;
        nat += pl;
        at += 30u + pl;
    }
    m->version = 1, m->n = cnt, m->v1_ent = e, m->v1_ext = x, m->v1_names = names;
    m->ent = e, m->names = names;
    return true;
}

static bool v2_open(RpakMount* m, const char* pack, RpakSigPolicy policy, const RpakTrust* trust) {
    const uint8_t* d = m->data;
    uint64_t sz = m->bytes;
    if (sz < sizeof(RpakHeader)) return refuse(pack, "small");
    const RpakHeader* h = (const RpakHeader*)d;
    uint64_t ne = h->entry_count, nc = h->chunk_count;
    if (h->chunk_log2 < 12 || h->chunk_log2 > 22 || h->entries_off != sizeof(RpakHeader) ||
        h->chunks_off != h->entries_off + 24ull * ne || h->names_off != h->chunks_off + 56ull * nc ||
        h->names_off > sz || h->names_bytes > sz - h->names_off || h->data_off < h->names_off + h->names_bytes ||
        h->data_off > sz || h->data_bytes > sz - h->data_off || (h->data_off & 7u))
        return refuse(pack, "header");
    // the meta region (entries + chunks + names) against its hash
    uint8_t mh[RE_SHA256_LEN];
    if (!re_sha256(d + h->entries_off, (size_t)(h->names_off + h->names_bytes - h->entries_off), mh) ||
        memcmp(mh, h->meta_sha256, RE_SHA256_LEN))
        return refuse(pack, "indice alterado");
    // the signature, by the keys of trust
    bool sig_flag = (h->flags & RPAK_HF_SIGNED) != 0, trusted = false;
    if (sig_flag) {
        uint8_t hh[RE_SHA256_LEN];
        if (re_sha256(d, RPAK_SIGNED_BYTES, hh)) {
            for (uint32_t k = 0; k < trust->key_count && k < RPAK_MAX_TRUST_KEYS && !trusted; k++) {
                uint8_t kid[RE_SHA256_LEN];
                if (re_sha256(trust->keys[k], RPAK_PUB_LEN, kid) && !memcmp(kid, h->key_id, 8))
                    trusted = re_p256_verify(trust->keys[k], hh, h->sig);
            }
        }
    }
    if (policy == RPAK_SIG_REQUIRED && !trusted) return refuse(pack, sig_flag ? "assinatura invalida ou chave desconhecida" : "sem assinatura");
    if (policy == RPAK_SIG_OPTIONAL && sig_flag && !trusted) return refuse(pack, "assinatura invalida ou chave desconhecida");
    if (policy == RPAK_SIG_DEV && !trusted) printf("[RealEngine] aviso: %s: %s (aceito em Development)\n", pack, sig_flag ? "assinatura nao confere" : "sem assinatura");
    // the tables' structure (the reads trust it afterwards)
    const RpakEntry* ent = (const RpakEntry*)(d + h->entries_off);
    const RpakChunk* chk = (const RpakChunk*)(d + h->chunks_off);
    const char* names = (const char*)(d + h->names_off);
    const uint64_t chunk = 1ull << h->chunk_log2;
    uint64_t next_chunk = 0;
    for (uint32_t i = 0; i < ne; i++) {
        const RpakEntry* e = &ent[i];
        if ((uint64_t)e->name_off + e->name_len > h->names_bytes || !e->name_len || e->first_chunk != next_chunk ||
            (uint64_t)e->first_chunk + e->chunk_count > nc || e->chunk_count != (uint32_t)((e->size + chunk - 1) >> h->chunk_log2))
            return refuse(pack, "entrada");
        if (i && cmp_n(names + ent[i - 1].name_off, ent[i - 1].name_len, names + e->name_off, e->name_len) >= 0) return refuse(pack, "ordem");
        next_chunk += e->chunk_count;
    }
    if (next_chunk != nc) return refuse(pack, "chunks");
    for (uint32_t i = 0; i < ne; i++) {
        const RpakEntry* e = &ent[i];
        for (uint32_t k = 0; k < e->chunk_count; k++) {
            const RpakChunk* c = &chk[e->first_chunk + k];
            uint64_t want = k + 1 < e->chunk_count ? chunk : e->size - ((uint64_t)k << h->chunk_log2);
            if (c->raw != want || !c->stored || c->codec > RPAK_CODEC_ZSTD || c->off < h->data_off || c->stored > h->data_bytes ||
                c->off - h->data_off > h->data_bytes - c->stored || (c->codec == RPAK_CODEC_STORE && c->stored != c->raw))
                return refuse(pack, "chunk");
#ifndef RE_HAVE_ZSTD
            if (c->codec == RPAK_CODEC_ZSTD) return refuse(pack, "usa zstd e este executavel foi compilado sem zstd");
#endif
        }
    }
    m->verified = calloc((nc + 63) / 64 + 1, 8);
    if (!m->verified) return false;
    m->version = h->version, m->n = h->entry_count, m->chunk_log2 = h->chunk_log2, m->chunk_count = h->chunk_count;
    m->signed_ = sig_flag, m->trusted = trusted;
    m->ent = ent, m->chk = chk, m->names = names;
    return true;
}

RpakMount* rpak_mount_ex(const char* pack, const char* root, RpakSigPolicy policy, const RpakTrust* trust, bool verify_all,
                         RpakOpenInfo* info) {
    double t0 = re_time_seconds();
    if (info) memset(info, 0, sizeof *info);
    if (g_n >= RPAK_MAX_MOUNTS) { refuse(pack, "limite de montagens"); return NULL; }
    if (!trust) trust = rpak_embedded_trust();
    const uint8_t* d = NULL;
    uint64_t sz = 0;
    ReFileMap* map = re_map_file(pack, &d, &sz);
    if (!map) return NULL;
    uint32_t magic = 0, ver = 0;
    if (sz >= 8) memcpy(&magic, d, 4), memcpy(&ver, d + 4, 4);
    RpakMount* m = calloc(1, sizeof *m);
    if (!m || magic != RPAK_MAGIC || ver < 1 || ver > RPAK_VERSION) {
        if (m) refuse(pack, "nao e um pacote");
        free(m);
        re_unmap_file(map);
        return NULL;
    }
    m->map = map, m->data = d, m->bytes = sz;
    snprintf(m->pack, sizeof m->pack, "%s", pack);
    bool ok;
    if (ver == 1) {
        ok = policy != RPAK_SIG_REQUIRED || refuse(pack, "v1 sem assinatura");
        ok = ok && v1_open(m, pack);
    } else {
        ok = v2_open(m, pack, policy, trust);
    }
    if (ok && verify_all && m->version >= 2)
        for (uint32_t i = 0; ok && i < m->chunk_count; i++) ok = chunk_ok(m, i);
    if (!ok) {
        free(m->verified), free(m->v1_ent), free(m->v1_ext), free(m->v1_names);
        re_unmap_file(map);
        free(m);
        return NULL;
    }
    norm(root, m->root, sizeof m->root);
    m->root_len = strlen(m->root);
    g_mounts[g_n++] = m;
    double ms = (re_time_seconds() - t0) * 1000.0;
    if (info) {
        info->version = m->version, info->files = m->n, info->signed_ = m->signed_, info->trusted = m->trusted;
        info->verified_all = verify_all, info->ms = ms;
    }
    printf("[RealEngine] Pacote: %s (%u arquivos, v%u%s%s)\n", pack, m->n, m->version, m->signed_ ? ", assinado" : "", m->trusted ? " e confiavel" : "");
    return m;
}

bool rpak_mount(const char* pack, const char* root) {
    return rpak_mount_ex(pack, root, (RpakSigPolicy)rpak_embedded_trust()->content_policy, NULL, false, NULL) != NULL;
}

void rpak_unmount(RpakMount* m) {
    if (!m) return;
    for (int i = 0; i < g_n; i++) {
        if (g_mounts[i] != m) continue;
        for (int j = i; j + 1 < g_n; j++) g_mounts[j] = g_mounts[j + 1];
        g_mounts[--g_n] = NULL;
        break;
    }
    free(m->verified), free(m->v1_ent), free(m->v1_ext), free(m->v1_names);
    re_unmap_file(m->map);
    free(m);
}

void rpak_unmount_all(void) {
    while (g_n > 0) rpak_unmount(g_mounts[g_n - 1]);
}
