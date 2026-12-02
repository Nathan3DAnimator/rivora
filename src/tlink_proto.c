// (2026-12-02, LINK Rivora <-> Tlender, stage R1) Everything pure of the link: frames, handshake messages, validations,
// HMAC / X25519 / pairing derivations, views of LIST / DIFF / PULL, the three-way state, names and paths, the manifest
// (".tlink/manifest.rtlink") and the model verdict. No sockets, no threads, no GPU, no UI, no globals: any thread.
// Contract: tlink.h (PART 1 = the wire, copied by the Tlender) and tlink_proto.h (the Rivora's extras).
// SHA-256 is re_crypto.c's (CNG); X25519 is the public-domain TweetNaCl field arithmetic (D. J. Bernstein et al.).
#include "tlink_proto.h"

#include "re_crypto.h"

#include <stdlib.h>
#include <string.h>
#include <time.h>
#include <wchar.h>

#ifdef _WIN32
#define WIN32_LEAN_AND_MEAN
#include <windows.h>
#include <bcrypt.h>
#else
#include <limits.h>
#include <sys/stat.h>
#include <unistd.h>
#endif

// ---------------------------------------------------------------------------------------------------------------------
// Small utilities
// ---------------------------------------------------------------------------------------------------------------------
static void put_err(char* err, size_t cap, const char* msg) {
    if (!err || !cap) return;
    size_t n = strlen(msg);
    if (n >= cap) n = cap - 1;
    memcpy(err, msg, n);
    err[n] = 0;
}

static void copy_text(char* dst, size_t cap, const char* src) { // cut and terminated, the rest of dst zero
    memset(dst, 0, cap);
    if (!src) return;
    size_t n = strlen(src);
    if (n >= cap) n = cap - 1;
    memcpy(dst, src, n);
}

static bool ci_eq(const char* a, const char* b) { // ASCII case-insensitive
    for (; *a && *b; a++, b++) {
        char x = *a, y = *b;
        if (x >= 'A' && x <= 'Z') x = (char)(x + 32);
        if (y >= 'A' && y <= 'Z') y = (char)(y + 32);
        if (x != y) return false;
    }
    return *a == *b;
}

static bool is_zero(const uint8_t* p, size_t n) {
    uint8_t acc = 0;
    for (size_t i = 0; i < n; i++) acc |= p[i];
    return acc == 0;
}

static void put_u64le(uint8_t out[8], uint64_t v) {
    for (int i = 0; i < 8; i++) out[i] = (uint8_t)(v >> (8 * i));
}

// Strict UTF-8 (no overlongs, no surrogates, <= U+10FFFF). ctl_ok false: refuses U+0000..001F, 007F, 0080..009F.
static bool utf8_valid(const uint8_t* s, size_t n, bool ctl_ok) {
    size_t i = 0;
    while (i < n) {
        uint8_t c = s[i];
        if (c < 0x80) {
            if (!ctl_ok && (c < 0x20 || c == 0x7F)) return false;
            i++;
            continue;
        }
        size_t len;
        uint8_t lo = 0x80, hi = 0xBF;
        if (c >= 0xC2 && c <= 0xDF) len = 2;
        else if (c >= 0xE0 && c <= 0xEF) {
            len = 3;
            if (c == 0xE0) lo = 0xA0;
            if (c == 0xED) hi = 0x9F;
        } else if (c >= 0xF0 && c <= 0xF4) {
            len = 4;
            if (c == 0xF0) lo = 0x90;
            if (c == 0xF4) hi = 0x8F;
        } else return false;
        if (i + len > n) return false;
        if (s[i + 1] < lo || s[i + 1] > hi) return false;
        for (size_t k = 2; k < len; k++)
            if ((s[i + k] & 0xC0) != 0x80) return false;
        if (!ctl_ok && c == 0xC2 && s[i + 1] <= 0x9F) return false; // C1 controls
        i += len;
    }
    return true;
}

// ---------------------------------------------------------------------------------------------------------------------
// Frames and handshake messages
// ---------------------------------------------------------------------------------------------------------------------
TlinkFrame tlink_frame_make(uint16_t type, uint16_t flags, uint32_t request, uint32_t size) {
    TlinkFrame f;
    f.magic = TLINK_MAGIC, f.type = type, f.flags = flags, f.request = request, f.size = size;
    return f;
}

bool tlink_frame_check(const TlinkFrame* f, uint32_t max_payload, TlinkErr* err) {
    TlinkErr e = TLINK_OK;
    if (!f || f->magic != TLINK_MAGIC) e = TLINK_ERR_PROTO;
    else if (f->type < 1 || f->type >= TLINK_MSG_COUNT) e = TLINK_ERR_PROTO;
    else if (f->flags & ~(uint16_t)TLINK_FRAME_MORE) e = TLINK_ERR_PROTO;
    else if (f->size > max_payload || f->size > TLINK_MAX_FRAME) e = TLINK_ERR_TOO_BIG;
    if (err) *err = e;
    return e == TLINK_OK;
}

bool tlink_payload_size_ok(uint16_t type, uint32_t size) {
    switch (type) {
    case TLINK_MSG_HELLO: return size == sizeof(TlinkHello);
    case TLINK_MSG_CHALLENGE: return size == sizeof(TlinkChallenge);
    case TLINK_MSG_AUTH: return size == sizeof(TlinkAuth);
    case TLINK_MSG_CONFIRM: return size == sizeof(TlinkConfirm);
    case TLINK_MSG_WELCOME: return size == sizeof(TlinkWelcome);
    case TLINK_MSG_FILE_OPEN: return size == sizeof(TlinkFileOpen);
    case TLINK_MSG_FILE_CLOSED:
    case TLINK_MSG_LIST_REQ:
    case TLINK_MSG_SEND_END:
    case TLINK_MSG_CANCEL: return size == 0;
    case TLINK_MSG_LIST:
    case TLINK_MSG_CHANGED:
    case TLINK_MSG_DIFF: return size >= sizeof(TlinkListHead);
    case TLINK_MSG_PULL: return size >= sizeof(TlinkPullHead);
    case TLINK_MSG_SEND_BEGIN: return size == sizeof(TlinkSendBegin);
    case TLINK_MSG_SEND_DATA: return size >= 1;
    case TLINK_MSG_PROGRESS: return size == sizeof(TlinkProgress);
    case TLINK_MSG_RESULT: return size == sizeof(TlinkResult);
    case TLINK_MSG_ERROR: return size == sizeof(TlinkError);
    case TLINK_MSG_PING:
    case TLINK_MSG_PONG: return size == sizeof(TlinkPing);
    case TLINK_MSG_BYE: return size == sizeof(TlinkBye);
    case TLINK_MSG_THUMB: return size >= sizeof(TlinkThumbHead);
    default: return false;
    }
}

bool tlink_msg_may_continue(uint16_t type) {
    return type == TLINK_MSG_LIST || type == TLINK_MSG_CHANGED || type == TLINK_MSG_DIFF || type == TLINK_MSG_PULL;
}

// A fixed char field: NUL inside, valid UTF-8 without control chars (may be empty).
static bool text_field_ok(const char* s, size_t cap) {
    size_t n = 0;
    while (n < cap && s[n]) n++;
    if (n == cap) return false;
    return utf8_valid((const uint8_t*)s, n, false);
}

bool tlink_name_valid(const char* s, size_t cap) {
    if (!s) return false;
    size_t n = 0;
    while (n < cap && s[n]) n++;
    if (n == cap || n == 0) return false;
    return utf8_valid((const uint8_t*)s, n, false);
}

bool tlink_hello_check(const void* payload, size_t n, TlinkHello* out, TlinkErr* err) {
    TlinkErr e = TLINK_ERR_PROTO;
    TlinkHello h;
    if (payload && n == sizeof h) {
        memcpy(&h, payload, sizeof h);
        if (h.proto_min >= 1 && h.proto_min <= h.proto_max && text_field_ok(h.app_version, sizeof h.app_version) &&
            text_field_ok(h.app_name, sizeof h.app_name) && !(h.accept & ~(uint32_t)TLINK_KINDS_ALL) &&
            h.max_blob > 0 && (h.app == TLINK_APP_TLENDER || h.app == TLINK_APP_RIVORA || h.app == TLINK_APP_SIM)) {
            if (h.max_blob > TLINK_MAX_BLOB_HARD) h.max_blob = TLINK_MAX_BLOB_HARD;
            if (out) *out = h;
            e = TLINK_OK;
        }
    }
    if (err) *err = e;
    return e == TLINK_OK;
}

bool tlink_negotiate(uint32_t peer_max, uint32_t peer_min, uint32_t* proto, TlinkErr* err) {
    uint32_t p = peer_max < TLINK_PROTO_VERSION ? peer_max : TLINK_PROTO_VERSION;
    bool ok = p >= TLINK_PROTO_MIN && p >= peer_min && peer_min <= peer_max;
    if (ok && proto) *proto = p;
    if (err) *err = ok ? TLINK_OK : TLINK_ERR_VERSION;
    return ok;
}

bool tlink_challenge_check(const void* payload, size_t n, TlinkChallenge* out, TlinkErr* err) {
    TlinkErr e = TLINK_ERR_PROTO;
    TlinkChallenge c;
    if (payload && n == sizeof c) {
        memcpy(&c, payload, sizeof c);
        if (c.proto >= TLINK_PROTO_MIN && c.proto <= TLINK_PROTO_VERSION &&
            (c.auth_mode == TLINK_AUTH_PAIR_NEW || c.auth_mode == TLINK_AUTH_PAIR_KEY) && c.max_blob > 0 &&
            text_field_ok(c.project, sizeof c.project) && text_field_ok(c.app_version, sizeof c.app_version) &&
            (c.auth_mode == TLINK_AUTH_PAIR_NEW ? !is_zero(c.server_pub, 32) : !is_zero(c.server_mac, 32))) {
            if (c.max_blob > TLINK_MAX_BLOB_HARD) c.max_blob = TLINK_MAX_BLOB_HARD;
            if (out) *out = c;
            e = TLINK_OK;
        }
    }
    if (err) *err = e;
    return e == TLINK_OK;
}

bool tlink_auth_check(const void* payload, size_t n, TlinkAuth* out, TlinkErr* err) {
    TlinkErr e = TLINK_ERR_PROTO;
    if (payload && n == sizeof(TlinkAuth)) {
        if (out) memcpy(out, payload, sizeof *out);
        e = TLINK_OK;
    }
    if (err) *err = e;
    return e == TLINK_OK;
}

bool tlink_pub_plausible(const uint8_t pub[32]) { return !is_zero(pub, 32); }

bool tlink_commitment_ok(const uint8_t commit[32], const uint8_t client_pub[32], const uint8_t cn[32]) {
    uint8_t c[32];
    tlink_commitment(client_pub, cn, c);
    return tlink_mac_equal(commit, c);
}

void tlink_error_make(TlinkError* e, TlinkErr code, bool fatal, const char* detail) {
    memset(e, 0, sizeof *e);
    e->code = (uint32_t)code, e->fatal = fatal ? 1u : 0u;
    copy_text(e->detail, sizeof e->detail, detail);
}

void tlink_result_make(TlinkResult* r, TlinkErr code, TlinkState state, const uint8_t content_hash[32], const char* detail) {
    memset(r, 0, sizeof *r);
    r->code = (uint32_t)code, r->state = (uint32_t)state;
    if (content_hash) memcpy(r->content_hash, content_hash, 32);
    copy_text(r->detail, sizeof r->detail, detail);
}

const char* tlink_err_name(TlinkErr code) {
    static const char* const N[TLINK_ERR_COUNT] = { "OK", "PROTO", "VERSION", "AUTH", "AUTH_LOCKED", "TOO_BIG", "BAD_NAME",
        "BAD_PATH", "BAD_FORMAT", "HASH", "KIND_REFUSED", "INCOMPATIBLE", "CONFLICT", "BUSY", "CANCELLED", "IO",
        "NO_MEMORY", "NOT_FOUND", "FILE_CLOSED", "TIMEOUT", "INTERNAL" };
    return (unsigned)code < TLINK_ERR_COUNT ? N[code] : "?";
}

static bool ext_in(const char* ext, const char* const* list, int n) {
    for (int i = 0; i < n; i++)
        if (ci_eq(ext, list[i])) return true;
    return false;
}

bool tlink_send_begin_check(const TlinkSendBegin* b, uint64_t receiver_max_blob, TlinkErr* err) {
    TlinkErr e = TLINK_OK;
    static const char* const IMG[] = { "png", "jpg", "tga", "exr", "hdr" };
    size_t extn = 0;
    while (extn < sizeof b->ext && b->ext[extn]) extn++;
    if (b->kind < TLINK_KIND_MESH || b->kind >= TLINK_KIND_COUNT || b->flags & ~0x1Fu || b->batch == 0 || b->colorspace > 1 ||
        (b->udim && (b->udim < 1001 || b->udim > 1999)) || extn == sizeof b->ext || is_zero(b->blob_hash, 32))
        e = TLINK_ERR_PROTO;
    else if (b->total > receiver_max_blob || b->total > TLINK_MAX_BLOB_HARD) e = TLINK_ERR_TOO_BIG;
    else if (!tlink_name_valid(b->name, sizeof b->name)) e = TLINK_ERR_BAD_NAME;
    else if (b->format == TLINK_FMT_RASSET) {
        if (!ci_eq(b->ext, "rasset") || b->kind == TLINK_KIND_TEXTURE) e = TLINK_ERR_BAD_FORMAT;
    } else if (b->format == TLINK_FMT_IMAGE) {
        if (!ext_in(b->ext, IMG, 5) || b->kind != TLINK_KIND_TEXTURE) e = TLINK_ERR_BAD_FORMAT;
    } else e = TLINK_ERR_BAD_FORMAT;
    if (e == TLINK_OK && b->total == 0) e = TLINK_ERR_BAD_FORMAT;
    if (err) *err = e;
    return e == TLINK_OK;
}

static bool reserved_name(const char* s, size_t n) { // the stem (before the first '.') is a Windows device name
    char stem[8];
    size_t k = 0;
    while (k < n && s[k] != '.') k++;
    while (k > 0 && s[k - 1] == ' ') k--;
    if (k < 3 || k > 4) return false;
    for (size_t i = 0; i < k; i++) stem[i] = (char)((s[i] >= 'a' && s[i] <= 'z') ? s[i] - 32 : s[i]);
    stem[k] = 0;
    if (k == 3) return !strcmp(stem, "CON") || !strcmp(stem, "PRN") || !strcmp(stem, "AUX") || !strcmp(stem, "NUL");
    return (!memcmp(stem, "COM", 3) || !memcmp(stem, "LPT", 3)) && stem[3] >= '1' && stem[3] <= '9';
}

bool tlink_rel_path_ok(const char* rel) {
    if (!rel || !*rel || strlen(rel) >= TLINK_PATH_MAX) return false;
    if (rel[0] == '/' || rel[0] == '\\') return false;
    const char* p = rel;
    while (*p) {
        const char* q = p;
        while (*q && *q != '/') q++;
        size_t n = (size_t)(q - p);
        if (n == 0 || n > 255) return false;
        for (size_t i = 0; i < n; i++)
            if (p[i] == '\\' || p[i] == ':' || p[i] == '<' || p[i] == '>' || p[i] == '"' || p[i] == '|' || p[i] == '?' || p[i] == '*') return false;
        if ((n == 1 && p[0] == '.') || (n == 2 && p[0] == '.' && p[1] == '.')) return false;
        if (p[n - 1] == '.' || p[n - 1] == ' ') return false;
        if (reserved_name(p, n)) return false;
        if (!utf8_valid((const uint8_t*)p, n, false)) return false;
        if (!*q) break;
        p = q + 1;
        if (!*p) return false; // a trailing '/'
    }
    return true;
}

bool tlink_rasset_partial_header_ok(const void* head, size_t n, char* err, size_t cap) {
    typedef struct H {
        char magic[8];
        uint32_t version, chunk_count;
        uint64_t file_size;
        uint32_t axes;
        float meters_per_unit;
        uint32_t source, flags;
        uint8_t reserved[24];
    } H;
    _Static_assert(sizeof(H) == 64, "rasset header");
    H h;
    if (!head || n < sizeof h) return put_err(err, cap, "short .rasset"), false;
    memcpy(&h, head, sizeof h);
    if (memcmp(h.magic, "RASSET\0\0", 8)) return put_err(err, cap, "not a .rasset"), false;
    if (h.version != 1) return put_err(err, cap, "unsupported .rasset version"), false;
    if (!(h.flags & TLINK_RASSET_PARTIAL)) return put_err(err, cap, "not a partial .rasset"), false;
    if (h.axes != 0 || h.meters_per_unit != 1.0f) return put_err(err, cap, "axes / meters must be 0 / 1 on the wire"), false;
    if (h.source < 1 || h.source > 2) return put_err(err, cap, "source"), false;
    if (h.file_size > n && h.file_size > TLINK_MAX_BLOB_HARD) return put_err(err, cap, "file_size"), false;
    return true;
}

// ---------------------------------------------------------------------------------------------------------------------
// Randomness, ids, hashes
// ---------------------------------------------------------------------------------------------------------------------
bool tlink_random(void* out, size_t n) {
    uint8_t* p = out;
#ifdef _WIN32
    while (n) {
        ULONG k = n > 0x10000000u ? 0x10000000u : (ULONG)n;
        if (BCryptGenRandom(NULL, p, k, BCRYPT_USE_SYSTEM_PREFERRED_RNG) < 0) return false;
        p += k, n -= k;
    }
    return true;
#else
    FILE* f = fopen("/dev/urandom", "rb");
    if (!f) return false;
    bool ok = fread(p, 1, n, f) == n;
    fclose(f);
    return ok;
#endif
}

bool tlink_random_id64(uint64_t* out) {
    uint64_t v = 0;
    for (int i = 0; i < 4 && v == 0; i++)
        if (!tlink_random(&v, sizeof v)) return false;
    if (v == 0) return false;
    *out = v;
    return true;
}

bool tlink_random_uuid(uint8_t out[16]) {
    if (!tlink_random(out, 16)) return false;
    out[6] = (uint8_t)((out[6] & 0x0F) | 0x40);
    out[8] = (uint8_t)((out[8] & 0x3F) | 0x80);
    return true;
}

bool tlink_hash_file(const char* path_utf8, uint8_t out[32]) { return re_sha256_file(path_utf8, out); }
bool tlink_hash_bytes(const void* data, size_t n, uint8_t out[32]) { return re_sha256(data, n, out); }
bool tlink_hash_is_zero(const uint8_t h[32]) { return is_zero(h, 32); }

// ---------------------------------------------------------------------------------------------------------------------
// HMAC-SHA256 (RFC 2104) and the handshake derivations
// ---------------------------------------------------------------------------------------------------------------------
void tlink_hmac(const uint8_t* key, size_t key_len, const void* const* parts, const size_t* lens, int n, uint8_t out[32]) {
    uint8_t k[64] = { 0 };
    if (key_len > 64) {
        if (!re_sha256(key, key_len, k)) memset(k, 0, sizeof k);
    } else if (key_len) memcpy(k, key, key_len);
    size_t total = 0;
    for (int i = 0; i < n; i++) total += lens[i];
    uint8_t stack[1024];
    uint8_t* buf = total + 64 <= sizeof stack ? stack : (uint8_t*)malloc(total + 64);
    if (!buf) {
        memset(out, 0, 32);
        return;
    }
    for (int i = 0; i < 64; i++) buf[i] = (uint8_t)(k[i] ^ 0x36);
    size_t at = 64;
    for (int i = 0; i < n; i++) {
        if (lens[i]) memcpy(buf + at, parts[i], lens[i]);
        at += lens[i];
    }
    uint8_t inner[32];
    bool ok = re_sha256(buf, at, inner);
    if (buf != stack) free(buf);
    uint8_t outer[96];
    for (int i = 0; i < 64; i++) outer[i] = (uint8_t)(k[i] ^ 0x5C);
    memcpy(outer + 64, inner, 32);
    if (!ok || !re_sha256(outer, sizeof outer, out)) memset(out, 0, 32);
}

bool tlink_mac_equal(const uint8_t a[32], const uint8_t b[32]) {
    volatile uint8_t d = 0;
    for (int i = 0; i < 32; i++) d |= (uint8_t)(a[i] ^ b[i]);
    return d == 0;
}

// SHA-256 over a label and parts, through one stack buffer (every message here is < 300 bytes).
static void sha_parts(const char* label, const void* const* parts, const size_t* lens, int n, uint8_t out[32]) {
    uint8_t buf[512];
    size_t at = strlen(label);
    memcpy(buf, label, at);
    for (int i = 0; i < n; i++) {
        memcpy(buf + at, parts[i], lens[i]);
        at += lens[i];
    }
    if (!re_sha256(buf, at, out)) memset(out, 0, 32);
}

static void hmac_label(const uint8_t* key, size_t key_len, const char* label, const void* const* parts, const size_t* lens,
                       int n, uint8_t out[32]) {
    const void* p[8];
    size_t l[8];
    p[0] = label, l[0] = strlen(label);
    for (int i = 0; i < n && i < 7; i++) p[i + 1] = parts[i], l[i + 1] = lens[i];
    tlink_hmac(key, key_len, p, l, n + 1, out);
}

void tlink_commitment(const uint8_t client_pub[32], const uint8_t cn[32], uint8_t out[32]) {
    const void* p[2] = { client_pub, cn };
    const size_t l[2] = { 32, 32 };
    sha_parts("TLNK1-commit", p, l, 2, out);
}

void tlink_pair_derive(const uint8_t cn[32], const uint8_t sn[32], const uint8_t client_pub[32], const uint8_t server_pub[32],
                       const uint8_t shared[32], uint8_t h[32], uint8_t K[32]) {
    const void* p[5] = { cn, sn, client_pub, server_pub, shared };
    const size_t l[5] = { 32, 32, 32, 32, 32 };
    uint8_t hh[32];
    sha_parts("TLNK1-h", p, l, 5, hh);
    const void* q[1] = { hh };
    const size_t ql[1] = { 32 };
    hmac_label(shared, 32, "TLNK1-k", q, ql, 1, K);
    memcpy(h, hh, 32);
}

void tlink_sas(const uint8_t K[32], char out[8]) {
    const char* label = "TLNK1-sas";
    const void* p[1] = { label };
    const size_t l[1] = { strlen(label) };
    uint8_t m[32];
    tlink_hmac(K, 32, p, l, 1, m);
    uint32_t v = (uint32_t)m[0] | (uint32_t)m[1] << 8 | (uint32_t)m[2] << 16 | (uint32_t)m[3] << 24;
    v %= 1000000u;
    out[0] = (char)('0' + v / 100000 % 10), out[1] = (char)('0' + v / 10000 % 10), out[2] = (char)('0' + v / 1000 % 10);
    out[3] = ' ';
    out[4] = (char)('0' + v / 100 % 10), out[5] = (char)('0' + v / 10 % 10), out[6] = (char)('0' + v % 10);
    out[7] = 0;
}

void tlink_confirm_mac(const uint8_t K[32], const uint8_t h[32], bool server, uint8_t out[32]) {
    const void* p[1] = { h };
    const size_t l[1] = { 32 };
    hmac_label(K, 32, server ? "TLNK1-ok-s" : "TLNK1-ok-c", p, l, 1, out);
}

void tlink_pair_key(const uint8_t K[32], const uint8_t pair_id[16], uint8_t out[32]) {
    const void* p[1] = { pair_id };
    const size_t l[1] = { 16 };
    hmac_label(K, 32, "TLNK1-pair", p, l, 1, out);
}

void tlink_server_mac(const uint8_t pk[32], const uint8_t cn[32], const uint8_t sn[32], const uint8_t pair_id[16], uint8_t out[32]) {
    const void* p[3] = { cn, sn, pair_id };
    const size_t l[3] = { 32, 32, 16 };
    hmac_label(pk, 32, "TLNK1-s", p, l, 3, out);
}

void tlink_client_mac(const uint8_t pk[32], const uint8_t cn[32], const uint8_t sn[32], const uint8_t pair_id[16], uint8_t out[32]) {
    const void* p[3] = { sn, cn, pair_id };
    const size_t l[3] = { 32, 32, 16 };
    hmac_label(pk, 32, "TLNK1-c", p, l, 3, out);
}

uint64_t tlink_uv_item_id(uint64_t mesh_id) {
    if (mesh_id == 0) return 0;
    uint8_t id[8], h[32];
    put_u64le(id, mesh_id);
    const void* p[1] = { id };
    const size_t l[1] = { 8 };
    sha_parts("TLNK1-uv", p, l, 1, h);
    uint64_t v = 0;
    for (int i = 0; i < 8; i++) v |= (uint64_t)h[i] << (8 * i);
    return v;
}

// ---------------------------------------------------------------------------------------------------------------------
// X25519 (RFC 7748): TweetNaCl's 16 x 16-bit limb field arithmetic, public domain. Constant time (no secret branches).
// ---------------------------------------------------------------------------------------------------------------------
typedef int64_t gf[16];

static void fe_car(int64_t* o) {
    for (int i = 0; i < 16; i++) {
        o[i] += (int64_t)1 << 16;
        int64_t c = o[i] >> 16;
        o[(i + 1) * (i < 15)] += c - 1 + 37 * (c - 1) * (i == 15);
        o[i] -= c * 65536;
    }
}
static void fe_sel(int64_t* p, int64_t* q, int64_t b) {
    int64_t c = ~(b - 1);
    for (int i = 0; i < 16; i++) {
        int64_t t = c & (p[i] ^ q[i]);
        p[i] ^= t;
        q[i] ^= t;
    }
}
static void fe_pack(uint8_t* o, const int64_t* n) {
    gf m, t;
    for (int i = 0; i < 16; i++) t[i] = n[i];
    fe_car(t), fe_car(t), fe_car(t);
    for (int j = 0; j < 2; j++) {
        m[0] = t[0] - 0xffed;
        for (int i = 1; i < 15; i++) {
            m[i] = t[i] - 0xffff - ((m[i - 1] >> 16) & 1);
            m[i - 1] &= 0xffff;
        }
        m[15] = t[15] - 0x7fff - ((m[14] >> 16) & 1);
        int64_t b = (m[15] >> 16) & 1;
        m[14] &= 0xffff;
        fe_sel(t, m, 1 - b);
    }
    for (int i = 0; i < 16; i++) o[2 * i] = (uint8_t)(t[i] & 0xff), o[2 * i + 1] = (uint8_t)(t[i] >> 8);
}
static void fe_unpack(int64_t* o, const uint8_t* n) {
    for (int i = 0; i < 16; i++) o[i] = n[2 * i] + ((int64_t)n[2 * i + 1] << 8);
    o[15] &= 0x7fff;
}
static void fe_add(int64_t* o, const int64_t* a, const int64_t* b) { for (int i = 0; i < 16; i++) o[i] = a[i] + b[i]; }
static void fe_sub(int64_t* o, const int64_t* a, const int64_t* b) { for (int i = 0; i < 16; i++) o[i] = a[i] - b[i]; }
static void fe_mul(int64_t* o, const int64_t* a, const int64_t* b) {
    int64_t t[31];
    for (int i = 0; i < 31; i++) t[i] = 0;
    for (int i = 0; i < 16; i++)
        for (int j = 0; j < 16; j++) t[i + j] += a[i] * b[j];
    for (int i = 0; i < 15; i++) t[i] += 38 * t[i + 16];
    for (int i = 0; i < 16; i++) o[i] = t[i];
    fe_car(o), fe_car(o);
}
static void fe_sq(int64_t* o, const int64_t* a) { fe_mul(o, a, a); }
static void fe_inv(int64_t* o, const int64_t* in) {
    gf c;
    for (int i = 0; i < 16; i++) c[i] = in[i];
    for (int a = 253; a >= 0; a--) {
        fe_sq(c, c);
        if (a != 2 && a != 4) fe_mul(c, c, in);
    }
    for (int i = 0; i < 16; i++) o[i] = c[i];
}

static void x25519_raw(uint8_t q[32], const uint8_t n[32], const uint8_t p[32]) {
    static const gf C121665 = { 0xDB41, 1 };
    uint8_t z[32];
    int64_t x[80];
    gf a, b, c, d, e, f;
    for (int i = 0; i < 31; i++) z[i] = n[i];
    z[31] = (uint8_t)((n[31] & 127) | 64);
    z[0] &= 248;
    fe_unpack(x, p);
    for (int i = 0; i < 16; i++) b[i] = x[i], d[i] = a[i] = c[i] = 0;
    a[0] = d[0] = 1;
    for (int i = 254; i >= 0; --i) {
        int64_t r = (z[i >> 3] >> (i & 7)) & 1;
        fe_sel(a, b, r);
        fe_sel(c, d, r);
        fe_add(e, a, c), fe_sub(a, a, c), fe_add(c, b, d), fe_sub(b, b, d);
        fe_sq(d, e), fe_sq(f, a), fe_mul(a, c, a), fe_mul(c, b, e);
        fe_add(e, a, c), fe_sub(a, a, c), fe_sq(b, a), fe_sub(c, d, f);
        fe_mul(a, c, C121665), fe_add(a, a, d), fe_mul(c, c, a), fe_mul(a, d, f);
        fe_mul(d, b, x), fe_sq(b, e);
        fe_sel(a, b, r);
        fe_sel(c, d, r);
    }
    for (int i = 0; i < 16; i++) x[i + 16] = a[i], x[i + 32] = c[i], x[i + 48] = b[i], x[i + 64] = d[i];
    fe_inv(x + 32, x + 32);
    fe_mul(x + 16, x + 16, x + 32);
    fe_pack(q, x + 16);
}

void tlink_x25519_keypair(uint8_t priv[32], uint8_t pub[32]) {
    static const uint8_t BASE[32] = { 9 };
    if (!tlink_random(priv, 32)) {
        memset(priv, 0, 32), memset(pub, 0, 32); // no randomness: an all-zero public key, refused by the peer
        return;
    }
    priv[0] &= 248, priv[31] &= 127, priv[31] |= 64;
    x25519_raw(pub, priv, BASE);
}

bool tlink_x25519_shared(const uint8_t priv[32], const uint8_t peer_pub[32], uint8_t shared[32]) {
    x25519_raw(shared, priv, peer_pub);
    uint8_t acc = 0;
    for (int i = 0; i < 32; i++) acc |= shared[i];
    return acc != 0;
}

// ---------------------------------------------------------------------------------------------------------------------
// Views of LIST / CHANGED / DIFF / PULL
// ---------------------------------------------------------------------------------------------------------------------
const char* tlink_str(const char* strings, uint32_t string_bytes, uint32_t off) {
    if (!strings || off == 0 || off >= string_bytes) return "";
    return strings + off;
}

// The strings block: first byte 0, last byte 0, every string valid UTF-8 without control chars.
static bool strings_ok(const char* s, uint32_t n, char* err, size_t cap) {
    if (n < 1 || s[0] != 0 || s[n - 1] != 0) return put_err(err, cap, "strings: terminators"), false;
    uint32_t start = 0;
    for (uint32_t i = 0; i < n; i++) {
        if (s[i]) continue;
        if (!utf8_valid((const uint8_t*)s + start, i - start, false)) return put_err(err, cap, "strings: invalid text"), false;
        start = i + 1;
    }
    return true;
}
// An offset that points at the start of a string.
static bool off_ok(const char* s, uint32_t n, uint32_t off) { return off < n && (off == 0 || s[off - 1] == 0); }

bool tlink_list_view(const void* buf, size_t n, TlinkListView* v, char* err, size_t cap) {
    if (v) memset(v, 0, sizeof *v);
    if (!buf || n < sizeof(TlinkListHead)) return put_err(err, cap, "list: short"), false;
    if (((uintptr_t)buf & 7) != 0) return put_err(err, cap, "list: unaligned buffer"), false;
    const TlinkListHead* h = (const TlinkListHead*)buf;
    if (h->model_count > TLINK_MAX_MODELS) return put_err(err, cap, "list: too many models"), false;
    if (h->item_count > TLINK_MAX_ITEMS) return put_err(err, cap, "list: too many items"), false;
    uint64_t need = sizeof *h + (uint64_t)h->model_count * sizeof(TlinkModel) + (uint64_t)h->item_count * sizeof(TlinkItem) +
                    (uint64_t)h->string_bytes;
    if (need != n) return put_err(err, cap, "list: size"), false;
    const uint8_t* b = (const uint8_t*)buf;
    const TlinkModel* models = (const TlinkModel*)(b + sizeof *h);
    const TlinkItem* items = (const TlinkItem*)(b + sizeof *h + (size_t)h->model_count * sizeof(TlinkModel));
    const char* strings = (const char*)(items + h->item_count);
    if (!strings_ok(strings, h->string_bytes, err, cap)) return false;
    bool delta = (h->flags & TLINK_LIST_DELTA) != 0;
    for (uint32_t i = 0; i < h->model_count; i++) {
        const TlinkModel* m = &models[i];
        if (!off_ok(strings, h->string_bytes, m->name)) return put_err(err, cap, "list: model name"), false;
        if ((uint64_t)m->first_item + m->item_count > h->item_count) return put_err(err, cap, "list: model items"), false;
    }
    for (uint32_t i = 0; i < h->item_count; i++) {
        const TlinkItem* it = &items[i];
        if (it->kind < TLINK_KIND_MESH || it->kind >= TLINK_KIND_COUNT) return put_err(err, cap, "list: item kind"), false;
        if (!off_ok(strings, h->string_bytes, it->name)) return put_err(err, cap, "list: item name"), false;
        if (it->parent != TLINK_NONE && it->parent >= h->item_count) return put_err(err, cap, "list: item parent"), false;
        if (!delta && (it->flags & TLINK_ITEM_REMOVED)) return put_err(err, cap, "list: removed item in a full list"), false;
    }
    if (v) v->head = h, v->models = models, v->items = items, v->strings = strings, v->string_bytes = h->string_bytes;
    return true;
}

bool tlink_diff_view(const void* buf, size_t n, TlinkDiffView* v, char* err, size_t cap) {
    if (v) memset(v, 0, sizeof *v);
    if (!buf || n < sizeof(TlinkDiffHead)) return put_err(err, cap, "diff: short"), false;
    if (((uintptr_t)buf & 7) != 0) return put_err(err, cap, "diff: unaligned buffer"), false;
    const TlinkDiffHead* h = (const TlinkDiffHead*)buf;
    if (h->model_count > TLINK_MAX_MODELS || h->row_count > TLINK_MAX_ITEMS) return put_err(err, cap, "diff: counts"), false;
    uint64_t need = sizeof *h + (uint64_t)h->model_count * sizeof(TlinkDiffModel) + (uint64_t)h->row_count * sizeof(TlinkDiffRow) +
                    (uint64_t)h->string_bytes;
    if (need != n) return put_err(err, cap, "diff: size"), false;
    const uint8_t* b = (const uint8_t*)buf;
    const TlinkDiffModel* models = (const TlinkDiffModel*)(b + sizeof *h);
    const TlinkDiffRow* rows = (const TlinkDiffRow*)(b + sizeof *h + (size_t)h->model_count * sizeof(TlinkDiffModel));
    const char* strings = (const char*)(rows + h->row_count);
    if (!strings_ok(strings, h->string_bytes, err, cap)) return false;
    for (uint32_t i = 0; i < h->model_count; i++) {
        const TlinkDiffModel* m = &models[i];
        if (m->verdict > TLINK_MODEL_IGNORED || !off_ok(strings, h->string_bytes, m->folder) ||
            (uint64_t)m->first_row + m->row_count > h->row_count)
            return put_err(err, cap, "diff: model"), false;
    }
    for (uint32_t i = 0; i < h->row_count; i++) {
        const TlinkDiffRow* r = &rows[i];
        if (r->kind < TLINK_KIND_MESH || r->kind >= TLINK_KIND_COUNT || r->state >= TLINK_STATE_COUNT ||
            r->reason > TLINK_REASON_SUPERSEDED || !off_ok(strings, h->string_bytes, r->name) ||
            !off_ok(strings, h->string_bytes, r->rv_asset))
            return put_err(err, cap, "diff: row"), false;
    }
    if (v) v->head = h, v->models = models, v->rows = rows, v->strings = strings, v->string_bytes = h->string_bytes;
    return true;
}

bool tlink_pull_view(const void* buf, size_t n, TlinkPullView* v, char* err, size_t cap) {
    if (v) memset(v, 0, sizeof *v);
    if (!buf || n < sizeof(TlinkPullHead)) return put_err(err, cap, "pull: short"), false;
    if (((uintptr_t)buf & 7) != 0) return put_err(err, cap, "pull: unaligned buffer"), false;
    const TlinkPullHead* h = (const TlinkPullHead*)buf;
    if (h->count > TLINK_MAX_ITEMS) return put_err(err, cap, "pull: count"), false;
    uint64_t need = sizeof *h + (uint64_t)h->count * sizeof(TlinkRef) + (uint64_t)h->string_bytes;
    if (need != n) return put_err(err, cap, "pull: size"), false;
    const uint8_t* b = (const uint8_t*)buf;
    const TlinkRef* refs = (const TlinkRef*)(b + sizeof *h);
    const char* strings = (const char*)(refs + h->count);
    if (!strings_ok(strings, h->string_bytes, err, cap)) return false;
    for (uint32_t i = 0; i < h->count; i++)
        if (refs[i].kind < TLINK_KIND_MESH || refs[i].kind >= TLINK_KIND_COUNT || !off_ok(strings, h->string_bytes, refs[i].name))
            return put_err(err, cap, "pull: ref"), false;
    if (v) v->head = h, v->refs = refs, v->strings = strings, v->string_bytes = h->string_bytes;
    return true;
}

// ---------------------------------------------------------------------------------------------------------------------
// The three-way state and the item classification
// ---------------------------------------------------------------------------------------------------------------------
TlinkState tlink_state_of(bool tl, bool rv, const uint8_t* tl_hash, const uint8_t* base_src, const uint8_t* rv_hash,
                          const uint8_t* base_local) {
    if (!tl && !rv) return TLINK_SAME;
    if (tl && !rv) return TLINK_ONLY_TL;
    if (!tl && rv) return TLINK_ONLY_RV;
    if (!tl_hash || !rv_hash) return TLINK_PENDING;
    if (!base_src || !base_local) return TLINK_CONFLICT; // never synced and both exist: the person chooses
    bool tl_changed = memcmp(tl_hash, base_src, 32) != 0;
    bool rv_changed = memcmp(rv_hash, base_local, 32) != 0;
    if (!tl_changed && !rv_changed) return TLINK_SAME;
    if (tl_changed && !rv_changed) return TLINK_TL_NEWER;
    if (!tl_changed && rv_changed) return TLINK_RV_NEWER;
    return TLINK_CONFLICT;
}

bool tlink_rv_changed(const TlinkStoreEntry* e, const uint8_t rv_hash[32], bool rv_dirty) {
    if (rv_dirty) return true;
    if (!e || is_zero(e->base_local, 32) || !rv_hash) return true;
    return memcmp(rv_hash, e->base_local, 32) != 0;
}

TlinkState tlink_classify_item(const TlinkItem* it, const TlinkStoreEntry* e, bool rv_exists, const uint8_t* rv_hash,
                               bool rv_dirty, const char* name_utf8, const TlinkClassifyCtx* cx, TlinkReason* reason) {
    TlinkReason why = TLINK_REASON_NONE;
    TlinkState st;
    uint32_t kind = it ? it->kind : (e ? e->kind : 0);
    if (reason) *reason = why;
    if (e && (e->flags & TLINK_ENTRY_SUPERSEDED)) {
        if (reason) *reason = TLINK_REASON_SUPERSEDED;
        return TLINK_SAME;
    }
    if (it && (it->flags & TLINK_ITEM_HASH_PENDING)) return TLINK_PENDING;
    if (!it) st = rv_exists ? TLINK_ONLY_RV : TLINK_SAME;
    else {
        const uint8_t* bs = (e && !is_zero(e->base_src, 32)) ? e->base_src : NULL;
        const uint8_t* bl = (e && !is_zero(e->base_local, 32)) ? e->base_local : NULL;
        st = tlink_state_of(true, rv_exists, it->hash, bs, rv_hash, bl);
        if (rv_dirty && rv_exists) {
            if (st == TLINK_SAME) st = TLINK_RV_NEWER;
            else if (st == TLINK_TL_NEWER) st = TLINK_CONFLICT;
        }
    }
    if (st == TLINK_SAME || st == TLINK_PENDING) return st;
    bool incoming = st == TLINK_TL_NEWER || st == TLINK_ONLY_TL || st == TLINK_CONFLICT;
    bool outgoing = st == TLINK_RV_NEWER || st == TLINK_ONLY_RV;
    if (it && name_utf8 && !tlink_name_valid(name_utf8, TLINK_NAME_MAX)) why = TLINK_REASON_NAME;
    else if (incoming && e && (e->flags & TLINK_ENTRY_LOCKED) && st != TLINK_ONLY_TL) why = TLINK_REASON_LOCKED;
    else if (incoming && it && !(cx->accept_in & TLINK_KIND_BIT(kind))) why = TLINK_REASON_KIND_OFF;
    else if (incoming && it && it->size_hint > cx->rv_max_blob) why = TLINK_REASON_TOO_BIG;
    else if (outgoing && kind == TLINK_KIND_SKELETON) why = TLINK_REASON_NOT_SUPPORTED;
    else if (outgoing && !(cx->offer_out & TLINK_KIND_BIT(kind))) why = TLINK_REASON_KIND_OFF;
    else if (outgoing && it && (it->flags & TLINK_ITEM_READONLY)) why = TLINK_REASON_READONLY;
    else if (st == TLINK_RV_NEWER && kind == TLINK_KIND_MESH && (cx->hello_flags & TLINK_HELLO_MESH_NEW_ONLY))
        why = TLINK_REASON_NOT_SUPPORTED; // it would replace an object the Tlender has
    if (why != TLINK_REASON_NONE) {
        if (reason) *reason = why;
        return TLINK_INCOMPATIBLE;
    }
    return st;
}

// ---------------------------------------------------------------------------------------------------------------------
// Images
// ---------------------------------------------------------------------------------------------------------------------
bool tlink_image_magic_ok(const void* head, size_t n, const char* ext) {
    const uint8_t* b = head;
    if (!b || !ext) return false;
    if (ci_eq(ext, "png")) return n >= 8 && !memcmp(b, "\x89PNG\r\n\x1a\n", 8);
    if (ci_eq(ext, "jpg") || ci_eq(ext, "jpeg")) return n >= 3 && b[0] == 0xFF && b[1] == 0xD8 && b[2] == 0xFF;
    if (ci_eq(ext, "exr")) return n >= 4 && b[0] == 0x76 && b[1] == 0x2F && b[2] == 0x31 && b[3] == 0x01;
    if (ci_eq(ext, "hdr")) return n >= 2 && b[0] == '#' && b[1] == '?';
    if (ci_eq(ext, "tga")) { // header sanity: color map type, image type, bits per pixel, a size
        if (n < 18) return false;
        uint8_t cmap = b[1], type = b[2], bpp = b[16];
        uint32_t w = (uint32_t)b[12] | (uint32_t)b[13] << 8, h = (uint32_t)b[14] | (uint32_t)b[15] << 8;
        bool type_ok = type == 1 || type == 2 || type == 3 || type == 9 || type == 10 || type == 11;
        bool bpp_ok = bpp == 8 || bpp == 15 || bpp == 16 || bpp == 24 || bpp == 32;
        return cmap <= 1 && type_ok && bpp_ok && w > 0 && h > 0;
    }
    return false;
}

// ---------------------------------------------------------------------------------------------------------------------
// Names and paths
// ---------------------------------------------------------------------------------------------------------------------
static size_t utf8_len_at(const uint8_t* s, size_t n) { // the length of a valid sequence at s, 0 when invalid
    uint8_t c = s[0];
    size_t len = c < 0x80 ? 1 : (c >= 0xC2 && c <= 0xDF) ? 2 : (c >= 0xE0 && c <= 0xEF) ? 3 : (c >= 0xF0 && c <= 0xF4) ? 4 : 0;
    if (len == 0 || len > n || !utf8_valid(s, len, true)) return 0;
    return len;
}

bool tlink_file_name(const char* name, const TlinkSettings* s, char* out, size_t cap) {
    char a[1024], b[1024];
    size_t len = 0;
    if (!out || cap == 0) return false;
    copy_text(a, sizeof a, name ? name : "");
    if (s) { // the rules: every occurrence of `from` replaced by `to`, in order
        for (uint32_t r = 0; r < s->rule_count && r < TLINK_MAX_RULES; r++) {
            const char* from = s->rules[r].from;
            size_t fl = strnlen(from, sizeof s->rules[r].from);
            if (fl == 0 || fl >= sizeof s->rules[r].from) continue;
            const char* to = s->rules[r].to;
            size_t tl = strnlen(to, sizeof s->rules[r].to);
            if (tl >= sizeof s->rules[r].to) continue;
            size_t o = 0;
            for (const char* p = a; *p;) {
                if (!strncmp(p, from, fl)) {
                    if (o + tl >= sizeof b) break;
                    memcpy(b + o, to, tl), o += tl, p += fl;
                } else {
                    if (o + 1 >= sizeof b) break;
                    b[o++] = *p++;
                }
            }
            b[o] = 0;
            memcpy(a, b, o + 1);
        }
    }
    // characters: invalid bytes, controls and the Windows-forbidden ones become '_'
    size_t n = strlen(a);
    for (size_t i = 0; i < n;) {
        uint8_t c = (uint8_t)a[i];
        if (c < 0x80) {
            bool bad = c < 0x20 || c == 0x7F || c == '<' || c == '>' || c == ':' || c == '"' || c == '/' || c == '\\' || c == '|' ||
                       c == '?' || c == '*';
            if (len + 1 >= sizeof b) break;
            b[len++] = bad ? '_' : (char)c;
            i++;
        } else {
            size_t l = utf8_len_at((const uint8_t*)a + i, n - i);
            if (l == 0 || (c == 0xC2 && (uint8_t)a[i + 1] <= 0x9F)) { // invalid byte or a C1 control
                if (len + 1 >= sizeof b) break;
                b[len++] = '_';
                i += l ? l : 1;
            } else {
                if (len + l >= sizeof b) break;
                memcpy(b + len, a + i, l), len += l, i += l;
            }
        }
    }
    // at most 64 bytes, cut on a UTF-8 boundary; trailing dots and spaces cut (before and after the cut)
    while (len > 0 && (b[len - 1] == '.' || b[len - 1] == ' ')) len--;
    if (len > 64) {
        len = 64;
        while (len > 0 && ((uint8_t)b[len] & 0xC0) == 0x80) len--;
        while (len > 0 && (b[len - 1] == '.' || b[len - 1] == ' ')) len--;
    }
    if (len == 0) {
        memcpy(b, "Model", 5);
        len = 5;
    }
    bool reserved = reserved_name(b, len);
    size_t need = len + (reserved ? 1 : 0) + 1;
    if (need > cap) return false;
    if (reserved) out[0] = '_', memcpy(out + 1, b, len), len++;
    else memcpy(out, b, len);
    out[len] = 0;
    return true;
}

#ifdef _WIN32
static bool to_wide(const char* s, wchar_t* w, int cap) { return MultiByteToWideChar(CP_UTF8, MB_ERR_INVALID_CHARS, s, -1, w, cap) > 0; }

// The final path of the longest existing ancestor (links and junctions resolved) plus the rest, in `out`.
static bool resolve_final(const char* path_utf8, wchar_t* out, int cap) {
    wchar_t in[TLINK_PATH_MAX], full[TLINK_PATH_MAX], cur[TLINK_PATH_MAX];
    if (!to_wide(path_utf8, in, TLINK_PATH_MAX)) return false;
    DWORD fl = GetFullPathNameW(in, TLINK_PATH_MAX, full, NULL);
    if (fl == 0 || fl >= TLINK_PATH_MAX) return false;
    if (wcsncmp(full, L"\\\\?\\", 4) == 0 || wcsncmp(full, L"\\\\.\\", 4) == 0) return false; // device paths: refused
    for (const wchar_t* p = full + 2; *p; p++)
        if (*p == L':') return false; // an alternate data stream
    wcscpy(cur, full);
    size_t end = wcslen(cur);
    while (end > 3 && cur[end - 1] == L'\\') cur[--end] = 0;
    size_t rest_at = end; // cur[0..rest_at) is the part tried; full + rest_at the remainder
    for (;;) {
        HANDLE h = CreateFileW(cur, 0, FILE_SHARE_READ | FILE_SHARE_WRITE | FILE_SHARE_DELETE, NULL, OPEN_EXISTING, FILE_FLAG_BACKUP_SEMANTICS, NULL);
        if (h != INVALID_HANDLE_VALUE) {
            wchar_t fin[TLINK_PATH_MAX];
            DWORD r = GetFinalPathNameByHandleW(h, fin, TLINK_PATH_MAX, FILE_NAME_NORMALIZED | VOLUME_NAME_DOS);
            CloseHandle(h);
            if (r == 0 || r >= TLINK_PATH_MAX) return false;
            const wchar_t* f = fin;
            wchar_t unc[TLINK_PATH_MAX];
            if (!wcsncmp(f, L"\\\\?\\UNC\\", 8)) swprintf(unc, TLINK_PATH_MAX, L"\\\\%ls", f + 8), f = unc;
            else if (!wcsncmp(f, L"\\\\?\\", 4)) f += 4;
            size_t fl2 = wcslen(f);
            while (fl2 > 3 && f[fl2 - 1] == L'\\') fl2--;
            const wchar_t* rest = full + rest_at;
            if (*rest && *rest != L'\\') return false;
            size_t rl = wcslen(rest);
            while (rl > 0 && rest[rl - 1] == L'\\') rl--;
            if (fl2 + rl + 1 > (size_t)cap) return false;
            wmemcpy(out, f, fl2);
            wmemcpy(out + fl2, rest, rl);
            out[fl2 + rl] = 0;
            return true;
        }
        size_t k = end;
        while (k > 0 && cur[k - 1] != L'\\') k--;
        if (k <= 3) return false; // reached the drive's root without an existing ancestor
        end = k - 1;
        cur[end] = 0;
        rest_at = end;
    }
}

bool tlink_path_inside(const char* root_disk, const char* path_disk) {
    if (!root_disk || !path_disk || !*root_disk || !*path_disk) return false;
    wchar_t r[TLINK_PATH_MAX], p[TLINK_PATH_MAX];
    if (!resolve_final(root_disk, r, TLINK_PATH_MAX) || !resolve_final(path_disk, p, TLINK_PATH_MAX)) return false;
    size_t rl = wcslen(r), pl = wcslen(p);
    while (rl > 3 && r[rl - 1] == L'\\') rl--;
    if (pl < rl) return false;
    if (CompareStringOrdinal(p, (int)rl, r, (int)rl, TRUE) != CSTR_EQUAL) return false;
    if (pl == rl) return true;
    return r[rl - 1] == L'\\' || p[rl] == L'\\';
}
#else
static bool resolve_final_posix(const char* path, char* out, size_t cap) {
    char tmp[TLINK_PATH_MAX], rest[TLINK_PATH_MAX];
    if (path[0] != '/' || strlen(path) >= sizeof tmp) return false;
    strcpy(tmp, path);
    rest[0] = 0;
    for (;;) {
        char real[PATH_MAX];
        if (realpath(tmp, real)) {
            if (strlen(real) + strlen(rest) + 1 > cap) return false;
            strcpy(out, real);
            strcat(out, rest);
            return true;
        }
        char* slash = strrchr(tmp, '/');
        if (!slash || slash == tmp) return false;
        char keep[TLINK_PATH_MAX];
        snprintf(keep, sizeof keep, "%s%s", slash, rest);
        strcpy(rest, keep);
        *slash = 0;
    }
}
bool tlink_path_inside(const char* root_disk, const char* path_disk) {
    char r[TLINK_PATH_MAX], p[TLINK_PATH_MAX];
    if (!root_disk || !path_disk || !resolve_final_posix(root_disk, r, sizeof r) || !resolve_final_posix(path_disk, p, sizeof p)) return false;
    if (strstr(p, "/../") || strstr(p, "/./")) return false;
    size_t rl = strlen(r);
    while (rl > 1 && r[rl - 1] == '/') rl--;
    return !strncmp(p, r, rl) && (p[rl] == 0 || p[rl] == '/' || rl == 1);
}
#endif

bool tlink_asset_vpath(const char* folder_vpath, uint32_t kind, const char* file_name, bool skinned, const char* ext, char* out, size_t cap) {
    if (!folder_vpath || !file_name || !out || cap == 0) return false;
    if (folder_vpath[0] != '/' || kind < TLINK_KIND_MESH || kind >= TLINK_KIND_COUNT) return false;
    size_t fl = strlen(folder_vpath);
    while (fl > 1 && folder_vpath[fl - 1] == '/') fl--;
    for (size_t i = 0; i < fl; i++) // the folder: no "..", no "\", no ':'
        if (folder_vpath[i] == '\\' || folder_vpath[i] == ':' || (folder_vpath[i] == '.' && (i == 0 || folder_vpath[i - 1] == '/') &&
            (i + 1 >= fl || folder_vpath[i + 1] == '/' || (folder_vpath[i + 1] == '.' && (i + 2 >= fl || folder_vpath[i + 2] == '/')))))
            return false;
    size_t nl = strlen(file_name);
    if (!tlink_name_valid(file_name, nl + 1) || nl > 255) return false;
    for (size_t i = 0; i < nl; i++)
        if (file_name[i] == '/' || file_name[i] == '\\' || file_name[i] == ':') return false;
    if ((nl == 1 && file_name[0] == '.') || (nl == 2 && file_name[0] == '.' && file_name[1] == '.')) return false;
    const char* sub;
    const char* defext;
    switch (kind) {
    case TLINK_KIND_ANIMATION: sub = "Animations", defext = "ranim"; break;
    case TLINK_KIND_MATERIAL: sub = "Materials", defext = "rmat"; break;
    case TLINK_KIND_TEXTURE: sub = "Textures", defext = "png"; break;
    case TLINK_KIND_SKELETON: skinned = true; // fallthrough: the skeleton lives in the skinned mesh's asset
    default: sub = "Mesh", defext = skinned ? "rskm" : "rmesh"; break;
    }
    const char* e = (ext && *ext) ? ext : defext;
    if (*e == '.') e++;
    size_t el = strlen(e);
    if (el == 0 || el > 8) return false;
    for (size_t i = 0; i < el; i++)
        if (!((e[i] >= 'a' && e[i] <= 'z') || (e[i] >= 'A' && e[i] <= 'Z') || (e[i] >= '0' && e[i] <= '9'))) return false;
    int w = snprintf(out, cap, "%.*s/%s/%s.%s", (int)fl, folder_vpath, sub, file_name, e);
    return w > 0 && (size_t)w < cap;
}

// ---------------------------------------------------------------------------------------------------------------------
// The manifest (".tlink/manifest.rtlink")
// ---------------------------------------------------------------------------------------------------------------------
#define STORE_MAX_STRINGS (64u << 20)

static bool store_alloc(TlinkStore* st, uint32_t ecap, uint32_t scap) {
    size_t eb = (size_t)ecap * sizeof(TlinkStoreEntry);
    uint8_t* blk = (uint8_t*)calloc(1, eb + scap);
    if (!blk) return false;
    st->entries = (TlinkStoreEntry*)blk;
    st->strings = (char*)(blk + eb);
    st->entry_cap = ecap, st->string_cap = scap;
    return true;
}

// Grows the block (copies entries and strings into a bigger one).
static bool store_grow(TlinkStore* st, uint32_t ecap, uint32_t scap) {
    TlinkStore n = *st;
    if (ecap < st->entry_cap) ecap = st->entry_cap;
    if (scap < st->string_cap) scap = st->string_cap;
    if (!store_alloc(&n, ecap, scap)) return false;
    memcpy(n.entries, st->entries, (size_t)st->head.entry_count * sizeof(TlinkStoreEntry));
    memcpy(n.strings, st->strings, st->head.string_bytes);
    free(st->entries);
    *st = n;
    return true;
}

bool tlink_store_init(TlinkStore* st, const uint8_t uuid[16]) {
    memset(st, 0, sizeof *st);
    if (!store_alloc(st, 16, 4096)) return false;
    memcpy(st->head.magic, TLINK_STORE_MAGIC, 8);
    st->head.version = TLINK_STORE_VERSION;
    if (uuid) memcpy(st->head.uuid, uuid, 16);
    st->head.string_bytes = 1; // the "" at 0
    return true;
}

void tlink_store_free(TlinkStore* st) {
    if (!st) return;
    free(st->entries); // the one block: entries then strings
    memset(st, 0, sizeof *st);
}

const char* tlink_store_string(const TlinkStore* st, uint32_t off) {
    if (!st || !st->strings || off == 0 || off >= st->head.string_bytes) return "";
    return st->strings + off;
}

uint32_t tlink_store_str(TlinkStore* st, const char* s, bool* ok) {
    if (ok) *ok = true;
    if (!s || !*s) return 0;
    size_t l = strlen(s);
    if (l > 1023 || st->head.string_bytes + l + 1 > STORE_MAX_STRINGS) return (ok ? (*ok = false) : 0), 0;
    if (st->head.string_bytes + l + 1 > st->string_cap) {
        uint32_t ns = st->string_cap * 2;
        while (ns < st->head.string_bytes + l + 1) ns *= 2;
        if (!store_grow(st, st->entry_cap, ns)) return (ok ? (*ok = false) : 0), 0;
    }
    uint32_t off = st->head.string_bytes;
    memcpy(st->strings + off, s, l + 1);
    st->head.string_bytes += (uint32_t)l + 1;
    return off;
}

int tlink_store_add(TlinkStore* st, uint64_t item_id, uint32_t kind, const char* tl_name, const char* asset, uint32_t flags,
                    const uint8_t base_src[32], const uint8_t base_local[32], uint64_t synced_unix) {
    if (st->head.entry_count >= TLINK_MAX_ITEMS || kind < TLINK_KIND_MESH || kind >= TLINK_KIND_COUNT) return -1;
    bool ok1, ok2;
    uint32_t nm = tlink_store_str(st, tl_name, &ok1);
    uint32_t as = tlink_store_str(st, asset, &ok2);
    if (!ok1 || !ok2) return -1;
    if (st->head.entry_count == st->entry_cap && !store_grow(st, st->entry_cap * 2, st->string_cap)) return -1;
    int idx = (int)st->head.entry_count++;
    TlinkStoreEntry* e = &st->entries[idx];
    memset(e, 0, sizeof *e);
    e->item_id = item_id, e->kind = kind, e->tl_name = nm, e->asset = as, e->flags = flags, e->synced_unix = synced_unix;
    if (base_src) memcpy(e->base_src, base_src, 32);
    if (base_local) memcpy(e->base_local, base_local, 32);
    return idx;
}

int tlink_store_find(const TlinkStore* st, uint32_t kind, uint64_t item_id, const char* tl_name) {
    if (item_id) {
        for (uint32_t i = 0; i < st->head.entry_count; i++)
            if (st->entries[i].item_id == item_id && st->entries[i].kind == kind) return (int)i;
    }
    if (tl_name && *tl_name) {
        for (uint32_t i = 0; i < st->head.entry_count; i++) {
            const TlinkStoreEntry* e = &st->entries[i];
            if (e->kind == kind && (e->flags & (TLINK_ENTRY_BESIDE | TLINK_ENTRY_SUPERSEDED)) == 0 &&
                !strcmp(tlink_store_string(st, e->tl_name), tl_name))
                return (int)i;
        }
    }
    return -1;
}

#ifdef _WIN32
static FILE* fopen_utf8(const char* p, const char* mode) {
    wchar_t w[TLINK_PATH_MAX], m[8];
    if (!to_wide(p, w, TLINK_PATH_MAX)) return NULL;
    for (int i = 0; i < 7 && mode[i]; i++) m[i] = (wchar_t)mode[i], m[i + 1] = 0;
    return _wfopen(w, m);
}
#else
static FILE* fopen_utf8(const char* p, const char* mode) { return fopen(p, mode); }
#endif

static bool mkdirs_for(const char* file_utf8) { // creates the file's folder chain
#ifdef _WIN32
    wchar_t w[TLINK_PATH_MAX];
    if (!to_wide(file_utf8, w, TLINK_PATH_MAX)) return false;
    for (wchar_t* p = w + 1; *p; p++) {
        if (*p != L'\\' && *p != L'/') continue;
        wchar_t c = *p;
        *p = 0;
        if (wcslen(w) > 2) CreateDirectoryW(w, NULL);
        *p = c;
    }
    return true;
#else
    char t[TLINK_PATH_MAX];
    if (strlen(file_utf8) >= sizeof t) return false;
    strcpy(t, file_utf8);
    for (char* p = t + 1; *p; p++)
        if (*p == '/') *p = 0, mkdir(t, 0755), *p = '/';
    return true;
#endif
}

bool tlink_store_load(const char* manifest_disk, TlinkStore* st, char* err, size_t cap) {
    memset(st, 0, sizeof *st);
    FILE* f = fopen_utf8(manifest_disk, "rb");
    if (!f) return put_err(err, cap, "manifest: cannot open"), false;
    fseek(f, 0, SEEK_END);
    long sz = ftell(f);
    fseek(f, 0, SEEK_SET);
    uint64_t max_size = sizeof(TlinkStoreHead) + (uint64_t)TLINK_MAX_ITEMS * sizeof(TlinkStoreEntry) + STORE_MAX_STRINGS;
    if (sz < (long)sizeof(TlinkStoreHead) || (uint64_t)sz > max_size) {
        fclose(f);
        return put_err(err, cap, "manifest: size"), false;
    }
    uint8_t* buf = (uint8_t*)malloc((size_t)sz);
    if (!buf) {
        fclose(f);
        return put_err(err, cap, "manifest: no memory"), false;
    }
    bool rd = fread(buf, 1, (size_t)sz, f) == (size_t)sz;
    fclose(f);
    bool ok = false;
    do {
        if (!rd) { put_err(err, cap, "manifest: read"); break; }
        TlinkStoreHead h;
        memcpy(&h, buf, sizeof h);
        if (memcmp(h.magic, TLINK_STORE_MAGIC, 8)) { put_err(err, cap, "manifest: not a manifest"); break; }
        if (h.version < 1 || h.version > TLINK_STORE_VERSION) { put_err(err, cap, "manifest: newer version"); break; }
        if (h.entry_count > TLINK_MAX_ITEMS || h.string_bytes < 1 || h.string_bytes > STORE_MAX_STRINGS) { put_err(err, cap, "manifest: counts"); break; }
        uint64_t need = sizeof h + (uint64_t)h.entry_count * sizeof(TlinkStoreEntry) + h.string_bytes;
        if (need != (uint64_t)sz) { put_err(err, cap, "manifest: size"); break; }
        const char* strs = (const char*)buf + sizeof h + (size_t)h.entry_count * sizeof(TlinkStoreEntry);
        if (!strings_ok(strs, h.string_bytes, err, cap)) break;
        if (!off_ok(strs, h.string_bytes, h.model_name) || !off_ok(strs, h.string_bytes, h.file_name) || !off_ok(strs, h.string_bytes, h.folder)) {
            put_err(err, cap, "manifest: head strings");
            break;
        }
        const uint8_t* ep = buf + sizeof h;
        bool bad = false;
        for (uint32_t i = 0; i < h.entry_count && !bad; i++) {
            TlinkStoreEntry e;
            memcpy(&e, ep + (size_t)i * sizeof e, sizeof e);
            bad = e.kind < TLINK_KIND_MESH || e.kind >= TLINK_KIND_COUNT || !off_ok(strs, h.string_bytes, e.tl_name) ||
                  !off_ok(strs, h.string_bytes, e.asset);
        }
        if (bad) { put_err(err, cap, "manifest: entry"); break; }
        if (!store_alloc(st, h.entry_count + 16, h.string_bytes + 4096)) { put_err(err, cap, "manifest: no memory"); break; }
        st->head = h;
        st->head.version = TLINK_STORE_VERSION; // older versions are read as this one (none exist yet)
        memcpy(st->entries, ep, (size_t)h.entry_count * sizeof(TlinkStoreEntry));
        memcpy(st->strings, strs, h.string_bytes);
        ok = true;
    } while (0);
    free(buf);
    return ok;
}

bool tlink_store_save(const char* manifest_disk, const TlinkStore* st, char* err, size_t cap) {
    char tmp[TLINK_PATH_MAX + 8];
    if (strlen(manifest_disk) + 5 >= sizeof tmp) return put_err(err, cap, "manifest: path"), false;
    snprintf(tmp, sizeof tmp, "%s.tmp", manifest_disk);
    mkdirs_for(tmp);
    FILE* f = fopen_utf8(tmp, "wb");
    if (!f) return put_err(err, cap, "manifest: cannot write"), false;
    TlinkStoreHead h = st->head;
    memcpy(h.magic, TLINK_STORE_MAGIC, 8);
    h.version = TLINK_STORE_VERSION;
    h.updated_unix = (uint64_t)time(NULL);
    bool ok = fwrite(&h, sizeof h, 1, f) == 1;
    if (ok && h.entry_count) ok = fwrite(st->entries, sizeof(TlinkStoreEntry), h.entry_count, f) == h.entry_count;
    if (ok) ok = fwrite(st->strings, 1, h.string_bytes, f) == h.string_bytes;
    ok = (fflush(f) == 0) && ok;
    ok = (fclose(f) == 0) && ok;
    if (ok) {
#ifdef _WIN32
        wchar_t a[TLINK_PATH_MAX], b[TLINK_PATH_MAX];
        ok = to_wide(tmp, a, TLINK_PATH_MAX) && to_wide(manifest_disk, b, TLINK_PATH_MAX) &&
             MoveFileExW(a, b, MOVEFILE_REPLACE_EXISTING | MOVEFILE_WRITE_THROUGH);
#else
        ok = rename(tmp, manifest_disk) == 0;
#endif
    }
    if (!ok) {
#ifdef _WIN32
        wchar_t a[TLINK_PATH_MAX];
        if (to_wide(tmp, a, TLINK_PATH_MAX)) DeleteFileW(a);
#else
        remove(tmp);
#endif
        return put_err(err, cap, "manifest: write failed"), false;
    }
    return true;
}

// ---------------------------------------------------------------------------------------------------------------------
// The model's verdict
// ---------------------------------------------------------------------------------------------------------------------
TlinkVerdict tlink_model_verdict(const uint8_t uuid[16], const char* model_name, const char* file_name, const uint8_t file_uid[16],
                                 const TlinkKnownModel* known, uint32_t n, bool ignored, int* index) {
    if (index) *index = -1;
    if (ignored) return TLINK_MODEL_IGNORED;
    if (uuid && !is_zero(uuid, 16)) {
        for (uint32_t i = 0; i < n; i++)
            if (!is_zero(known[i].uuid, 16) && !memcmp(known[i].uuid, uuid, 16)) {
                if (index) *index = (int)i;
                return TLINK_MODEL_KNOWN;
            }
    }
    for (uint32_t i = 0; i < n; i++) {
        const TlinkKnownModel* k = &known[i];
        bool same = false;
        if (file_uid && !is_zero(file_uid, 16) && !is_zero(k->file_uid, 16) && !memcmp(k->file_uid, file_uid, 16)) same = true;
        else if (model_name && *model_name && k->model_name[0] && ci_eq(model_name, k->model_name)) same = true;
        else if (file_name && *file_name && k->file_name[0] && ci_eq(file_name, k->file_name)) same = true;
        if (same) {
            if (index) *index = (int)i;
            return TLINK_MODEL_ADOPT_ASK;
        }
    }
    return TLINK_MODEL_NEW;
}

bool tlink_folder_unique(const char* base, bool (*exists)(void* user, const char* name), void* user, char* out, size_t cap) {
    if (!base || !out || !exists) return false;
    if (strlen(base) + 1 > cap) return false;
    strcpy(out, base);
    for (unsigned k = 2; exists(user, out); k++) {
        if (k > 9999 || snprintf(out, cap, "%s_%u", base, k) >= (int)cap) return false;
    }
    return true;
}
