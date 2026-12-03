// (2026-12-02, LINK Rivora <-> Tlender, stage R2) The Tlender's simulator for the test: a client of the wire (TLINK_APP_SIM)
// that runs a SCRIPT of steps against the Rivora's real listener, speaking the same bytes the real Tlender's client does
// (the handshake checks the server's MAC first and sends nothing keyed otherwise), and a fake server (the port squatter of
// the threat model) for the client-side cases. Steps are separated by ';' (see sim_step). One simulator at a time.
// No GPU, no Vulkan, no UI: sockets and the tlink_proto helpers only.
#include "tlink_net.h"
#include "tlink_proto.h"

#include <stdarg.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#ifdef _WIN32
#define WIN32_LEAN_AND_MEAN
#include <winsock2.h>
#include <ws2tcpip.h>
#include <windows.h>
#pragma comment(lib, "ws2_32.lib")

typedef struct Slot {
    char name[16];
    bool used;
    uint8_t id[16], pk[32];
} Slot;
static Slot g_slots[8];
static char g_sas[8];
static volatile LONG g_go;
// (R3) the "serve" mode: the test posts steps one at a time; what the Rivora said last is kept for it
static char g_dir[600], g_cmd[900];
static volatile LONG g_posted, g_done, g_last_ok, g_ndiff, g_npull;
static TlinkResult g_result;
static TlinkSendBegin g_begin;
const char* tlink_sim_dir_set(const char* dir) {
    snprintf(g_dir, sizeof g_dir, "%s", dir);
    return g_dir;
}
void tlink_sim_post(const char* step) {
    snprintf(g_cmd, sizeof g_cmd, "%s", step);
    InterlockedIncrement(&g_posted);
}
bool tlink_sim_done(void) { return g_done == g_posted; }
bool tlink_sim_ok(void) { return g_last_ok != 0; }
uint32_t tlink_sim_diffs(void) { return (uint32_t)g_ndiff; }
uint32_t tlink_sim_pulls(void) { return (uint32_t)g_npull; }
const TlinkResult* tlink_sim_result(void) { return &g_result; }
const TlinkSendBegin* tlink_sim_begin(void) { return &g_begin; }

const char* tlink_sim_sas(void) { return g_sas; }
void tlink_sim_go(void) { InterlockedExchange(&g_go, 1); }
void tlink_sim_reset(void) {
    memset(g_slots, 0, sizeof g_slots);
    g_sas[0] = 0;
    InterlockedExchange(&g_go, 0);
    g_posted = g_done = g_ndiff = g_npull = 0;
}
uint32_t tlink_sim_pair_count(void) {
    uint32_t n = 0;
    for (int i = 0; i < 8; i++) n += g_slots[i].used;
    return n;
}

typedef struct Sim {
    SOCKET s;
    int port;
    char* log;
    size_t cap, len;
    uint8_t* buf; // one frame's payload
    TlinkHello hello;
    TlinkChallenge ch;
    uint8_t cn[32], cpriv[32], cpub[32], K[32], h[32], pair_id[16], pk[32];
    bool mode_key, badkey, got_challenge, no_pong;
    char slot[16];
    uint32_t next_req, pull_req;
    uint32_t last_proto;
    bool welcomed;
    uint8_t* blobs; // received blob (recv_blobs)
} Sim;

static void slog(Sim* S, const char* fmt, ...) {
    if (!S->log || S->len + 2 >= S->cap) return;
    va_list ap;
    va_start(ap, fmt);
    int n = vsnprintf(S->log + S->len, S->cap - S->len - 1, fmt, ap);
    va_end(ap);
    if (n > 0) S->len += (size_t)n < S->cap - S->len - 1 ? (size_t)n : S->cap - S->len - 1;
    S->log[S->len++] = '\n', S->log[S->len] = 0;
}

static bool ws_start(void) {
    static bool up;
    if (!up) {
        WSADATA wd;
        if (WSAStartup(MAKEWORD(2, 2), &wd)) return false;
        up = true;
    }
    return true;
}

// ---- Frames (blocking, with a read timeout) ----
static bool send_all(Sim* S, const void* p, size_t n) {
    const char* c = p;
    while (n) {
        int r = send(S->s, c, (int)(n > (1u << 20) ? (1u << 20) : n), 0);
        if (r <= 0) return false;
        c += r, n -= (size_t)r;
    }
    return true;
}
static bool sim_send(Sim* S, uint16_t type, uint16_t flags, uint32_t req, const void* payload, size_t n) {
    TlinkFrame f = tlink_frame_make(type, flags, req, (uint32_t)n);
    return send_all(S, &f, sizeof f) && (!n || send_all(S, payload, n));
}
static int recv_exact(Sim* S, void* p, size_t n) { // 1 ok, 0 closed, -1 timeout / error
    char* c = p;
    while (n) {
        int r = recv(S->s, c, (int)n, 0);
        if (r == 0) return 0;
        if (r < 0) return WSAGetLastError() == WSAETIMEDOUT ? -1 : 0; // a reset is a close too
        c += r, n -= (size_t)r;
    }
    return 1;
}
static void set_timeout(Sim* S, int ms) { setsockopt(S->s, SOL_SOCKET, SO_RCVTIMEO, (const char*)&ms, sizeof ms); }
// The next frame (a PING is answered with PONG and skipped unless no_pong). 1 ok, 0 closed, -1 timeout.
static int sim_next(Sim* S, TlinkFrame* f, int ms) {
    for (;;) {
        set_timeout(S, ms);
        int r = recv_exact(S, f, sizeof *f);
        if (r <= 0) return r;
        if (f->magic != TLINK_MAGIC || f->size > TLINK_MAX_FRAME) return -1;
        if (f->size) {
            r = recv_exact(S, S->buf, f->size);
            if (r <= 0) return r == 0 ? 0 : -1;
        }
        if (f->type == TLINK_MSG_PING && !S->no_pong) {
            sim_send(S, TLINK_MSG_PONG, 0, f->request, S->buf, f->size);
            continue;
        }
        if (f->type == TLINK_MSG_DIFF && !(f->flags & TLINK_FRAME_MORE)) InterlockedIncrement(&g_ndiff);
        if (f->type == TLINK_MSG_PULL) InterlockedIncrement(&g_npull);
        return 1;
    }
}
static void sim_close(Sim* S) {
    if (S->s != INVALID_SOCKET) closesocket(S->s);
    S->s = INVALID_SOCKET;
}
// A polite close like the real client's: FIN, what the Rivora still says is read (so no RST eats our last frames), then close.
static void sim_close_graceful(Sim* S) {
    if (S->s == INVALID_SOCKET) return;
    shutdown(S->s, SD_SEND);
    set_timeout(S, 300);
    char junk[512];
    for (int i = 0; i < 64; i++)
        if (recv(S->s, junk, sizeof junk, 0) <= 0) break;
    sim_close(S);
}

// ---- Arguments ----
static const char* arg_get(const char* args, const char* key, char* out, size_t cap) { // "key=value" among the words
    size_t kl = strlen(key);
    for (const char* p = args; *p;) {
        while (*p == ' ') p++;
        const char* e = p;
        while (*e && *e != ' ') e++;
        if ((size_t)(e - p) > kl && !strncmp(p, key, kl) && p[kl] == '=') {
            size_t n = (size_t)(e - p) - kl - 1;
            if (n >= cap) n = cap - 1;
            memcpy(out, p + kl + 1, n), out[n] = 0;
            return out;
        }
        p = e;
    }
    return NULL;
}
static long long arg_num(const char* args, const char* key, long long def) {
    char t[32];
    return arg_get(args, key, t, sizeof t) ? _strtoi64(t, NULL, 0) : def;
}
static bool arg_has(const char* args, const char* word) {
    size_t n = strlen(word);
    for (const char* p = args; *p;) {
        while (*p == ' ') p++;
        const char* e = p;
        while (*e && *e != ' ') e++;
        if ((size_t)(e - p) == n && !strncmp(p, word, n)) return true;
        p = e;
    }
    return false;
}
static Slot* slot_get(const char* name, bool create) {
    for (int i = 0; i < 8; i++)
        if (g_slots[i].used && !strcmp(g_slots[i].name, name)) return &g_slots[i];
    if (!create) return NULL;
    for (int i = 0; i < 8; i++)
        if (!g_slots[i].used) {
            memset(&g_slots[i], 0, sizeof g_slots[i]);
            g_slots[i].used = true;
            snprintf(g_slots[i].name, sizeof g_slots[i].name, "%s", name);
            return &g_slots[i];
        }
    return NULL;
}

// ---- Steps ----
static bool step_connect(Sim* S) {
    for (int tries = 0; tries < 100; tries++) { // the fake server may still be binding
        S->s = socket(AF_INET, SOCK_STREAM, IPPROTO_TCP);
        struct sockaddr_in a;
        memset(&a, 0, sizeof a);
        a.sin_family = AF_INET, a.sin_port = htons((u_short)S->port), a.sin_addr.s_addr = htonl(INADDR_LOOPBACK);
        if (connect(S->s, (struct sockaddr*)&a, sizeof a) == 0) {
            BOOL nd = TRUE;
            setsockopt(S->s, IPPROTO_TCP, TCP_NODELAY, (const char*)&nd, sizeof nd);
            return true;
        }
        closesocket(S->s), S->s = INVALID_SOCKET;
        Sleep(20);
    }
    slog(S, "FAIL connect to 127.0.0.1:%d", S->port);
    return false;
}

static bool step_hello(Sim* S, const char* args) {
    char t[64];
    memset(&S->hello, 0, sizeof S->hello);
    TlinkHello* h = &S->hello;
    h->proto_max = (uint32_t)arg_num(args, "protomax", TLINK_PROTO_VERSION);
    h->proto_min = (uint32_t)arg_num(args, "protomin", TLINK_PROTO_MIN);
    h->caps = TLINK_CAP_THUMBS | TLINK_CAP_CHANGED | TLINK_CAP_UDIM;
    h->max_blob = (uint64_t)arg_num(args, "maxblob", 1ll << 30);
    h->app = TLINK_APP_SIM;
    h->accept = (uint32_t)arg_num(args, "accept", TLINK_KIND_BIT(TLINK_KIND_ANIMATION) | TLINK_KIND_BIT(TLINK_KIND_TEXTURE) |
                                                      TLINK_KIND_BIT(TLINK_KIND_MATERIAL) | TLINK_KIND_BIT(TLINK_KIND_UV) | TLINK_KIND_BIT(TLINK_KIND_MESH));
    h->flags = TLINK_HELLO_MESH_NEW_ONLY;
    snprintf(h->app_version, sizeof h->app_version, "sim 1");
    snprintf(h->app_name, sizeof h->app_name, "Tlender (simulator)");
    tlink_random(S->cn, 32);
    memcpy(h->client_nonce, S->cn, 32);
    S->mode_key = arg_has(args, "key");
    S->badkey = arg_has(args, "badkey");
    S->slot[0] = 0;
    if (arg_get(args, "slot", t, sizeof t)) snprintf(S->slot, sizeof S->slot, "%s", t);
    else snprintf(S->slot, sizeof S->slot, "A");
    if (S->mode_key) {
        Slot* sl = slot_get(S->slot, false);
        if (sl) memcpy(S->pair_id, sl->id, 16), memcpy(S->pk, sl->pk, 32);
        else tlink_random(S->pair_id, 16), tlink_random(S->pk, 32); // a pairing the Rivora does not know
        memcpy(h->pair_id, S->pair_id, 16);
    }
    if (arg_has(args, "zeropub")) memset(S->cpub, 0, 32), memset(S->cpriv, 1, 32);
    else if (arg_has(args, "lowpoint")) memset(S->cpub, 0, 32), S->cpub[0] = 1, memset(S->cpriv, 1, 32); // u = 1: order 4, shared = 0
    else tlink_x25519_keypair(S->cpriv, S->cpub);
    tlink_commitment(S->cpub, S->cn, h->commit);
    if (arg_has(args, "badcommit")) h->commit[3] ^= 0x40;
    if (!sim_send(S, TLINK_MSG_HELLO, 0, 0, h, sizeof *h)) {
        slog(S, "FAIL hello: send");
        return false;
    }
    slog(S, "hello %s", S->mode_key ? "key" : "new");
    return true;
}

// The CHALLENGE, checked as the Tlender's client does: in key mode the server's MAC FIRST, and a wrong one closes the
// socket without sending anything keyed.
static bool step_challenge(Sim* S, const char* args) {
    TlinkFrame f;
    int r = sim_next(S, &f, 5000);
    if (r <= 0) {
        slog(S, "FAIL challenge: %s", r == 0 ? "closed" : "timeout");
        return false;
    }
    if (f.type == TLINK_MSG_ERROR && f.size == sizeof(TlinkError)) {
        TlinkError e;
        memcpy(&e, S->buf, sizeof e);
        slog(S, "ERROR %s", tlink_err_name((TlinkErr)e.code));
        return false;
    }
    TlinkErr err;
    if (f.type != TLINK_MSG_CHALLENGE || !tlink_challenge_check(S->buf, f.size, &S->ch, &err)) {
        slog(S, "FAIL challenge: not a CHALLENGE (type %u)", f.type);
        return false;
    }
    if (S->ch.auth_mode == TLINK_AUTH_PAIR_KEY) {
        uint8_t want[32];
        tlink_server_mac(S->pk, S->cn, S->ch.server_nonce, S->pair_id, want);
        if (!S->mode_key || !tlink_mac_equal(want, S->ch.server_mac)) {
            slog(S, "FAIL server_mac wrong: closed without AUTH");
            sim_close(S);
            return false;
        }
    }
    char t[8];
    if (arg_get(args, "expect", t, sizeof t)) {
        bool nw = S->ch.auth_mode == TLINK_AUTH_PAIR_NEW;
        if ((!strcmp(t, "new")) != nw) {
            slog(S, "FAIL challenge: expected %s, got %s", t, nw ? "new" : "key");
            return false;
        }
    }
    S->got_challenge = true;
    slog(S, "challenge %s proto %u max_blob %llu", S->ch.auth_mode == TLINK_AUTH_PAIR_NEW ? "new" : "key", S->ch.proto,
         (unsigned long long)S->ch.max_blob);
    return true;
}

static bool step_auth(Sim* S) {
    TlinkAuth a;
    memset(&a, 0, sizeof a);
    if (S->ch.auth_mode == TLINK_AUTH_PAIR_KEY) {
        uint8_t pk[32];
        memcpy(pk, S->pk, 32);
        if (S->badkey) pk[0] ^= 1;
        tlink_client_mac(pk, S->cn, S->ch.server_nonce, S->pair_id, a.mac);
    } else {
        memcpy(a.client_pub, S->cpub, 32);
        uint8_t shared[32];
        if (tlink_x25519_shared(S->cpriv, S->ch.server_pub, shared)) {
            tlink_pair_derive(S->cn, S->ch.server_nonce, S->cpub, S->ch.server_pub, shared, S->h, S->K);
            tlink_sas(S->K, g_sas);
        } else g_sas[0] = 0;
    }
    if (!sim_send(S, TLINK_MSG_AUTH, 0, 0, &a, sizeof a)) {
        slog(S, "FAIL auth: send");
        return false;
    }
    slog(S, "auth sent");
    return true;
}

static bool step_wait(Sim* S) {
    for (int i = 0; i < 12000 && !g_go; i++) Sleep(1);
    if (!g_go) {
        slog(S, "FAIL wait: nobody clicked");
        return false;
    }
    InterlockedExchange(&g_go, 0);
    return true;
}

static bool step_welcome(Sim* S, const char* args) {
    TlinkFrame f;
    bool want_new = arg_has(args, "new");
    bool got_confirm = !want_new;
    for (;;) {
        int r = sim_next(S, &f, 8000);
        if (r <= 0) {
            slog(S, "FAIL welcome: %s", r == 0 ? "closed" : "timeout");
            return false;
        }
        if (f.type == TLINK_MSG_ERROR && f.size == sizeof(TlinkError)) {
            TlinkError e;
            memcpy(&e, S->buf, sizeof e);
            slog(S, "ERROR %s", tlink_err_name((TlinkErr)e.code));
            return false;
        }
        if (f.type == TLINK_MSG_CONFIRM && f.size == 32 && want_new) {
            uint8_t want[32];
            tlink_confirm_mac(S->K, S->h, true, want);
            if (!tlink_mac_equal(want, S->buf)) {
                slog(S, "FAIL welcome: the server's CONFIRM is wrong");
                return false;
            }
            got_confirm = true;
            continue;
        }
        if (f.type == TLINK_MSG_WELCOME && f.size == sizeof(TlinkWelcome)) {
            TlinkWelcome w;
            memcpy(&w, S->buf, sizeof w);
            bool nw = (w.flags & TLINK_WELCOME_NEW_PAIR) != 0;
            if (!got_confirm || nw != want_new) {
                slog(S, "FAIL welcome: new_pair=%d (wanted %d), confirm %d", nw, want_new, got_confirm);
                return false;
            }
            if (nw) {
                Slot* sl = slot_get(S->slot, true);
                if (sl) memcpy(sl->id, w.pair_id, 16), tlink_pair_key(S->K, w.pair_id, sl->pk), sl->used = true;
                memcpy(S->pair_id, w.pair_id, 16);
            }
            S->welcomed = true;
            slog(S, "welcome new=%d accept_in=%u offer_out=%u", nw, w.accept_in, w.offer_out);
            return true;
        }
        slog(S, "FAIL welcome: unexpected frame type %u", f.type);
        return false;
    }
}

static bool step_expect_error(Sim* S, const char* args) {
    char want[24] = "";
    sscanf(args, "%23s", want);
    TlinkFrame f;
    for (int i = 0; i < 16; i++) {
        int r = sim_next(S, &f, 5000);
        if (r <= 0) {
            slog(S, "FAIL expect_error %s: %s", want, r == 0 ? "closed with no ERROR" : "timeout");
            return false;
        }
        if (f.type == TLINK_MSG_ERROR && f.size == sizeof(TlinkError)) {
            TlinkError e;
            memcpy(&e, S->buf, sizeof e);
            const char* got = tlink_err_name((TlinkErr)e.code);
            if (strcmp(got, want)) {
                slog(S, "FAIL expect_error %s: got %s", want, got);
                return false;
            }
            slog(S, "error %s fatal=%u", got, e.fatal);
            if (e.fatal) sim_close_graceful(S); // the real client closes after a fatal ERROR
            return true;
        }
    }
    slog(S, "FAIL expect_error %s: none", want);
    return false;
}

static bool step_expect_close(Sim* S, const char* args, bool silent) {
    int ms = (int)arg_num(args, "ms", 3000);
    TlinkFrame f;
    int frames = 0;
    for (int i = 0; i < 64; i++) {
        int r = sim_next(S, &f, ms);
        if (r == 0) {
            if (silent && frames) {
                slog(S, "FAIL expect_silent_close: %d frame(s) came first", frames);
                return false;
            }
            slog(S, "closed");
            return true;
        }
        if (r < 0) {
            slog(S, "FAIL expect_close: still open");
            return false;
        }
        frames++;
    }
    slog(S, "FAIL expect_close: too many frames");
    return false;
}

static bool step_raw(Sim* S, const char* text) {
    char b[512];
    size_t n = 0;
    for (const char* p = text; *p && n < sizeof b - 1; p++) {
        if (p[0] == '\\' && p[1] == 'r') b[n++] = '\r', p++;
        else if (p[0] == '\\' && p[1] == 'n') b[n++] = '\n', p++;
        else b[n++] = *p;
    }
    return send_all(S, b, n);
}

static bool step_file(Sim* S, const char* args) {
    TlinkFileOpen fo;
    memset(&fo, 0, sizeof fo);
    tlink_random(fo.file_uid, 16);
    fo.model_count = (uint32_t)arg_num(args, "models", 1);
    char name[64] = "Tiger.tlend";
    char first[64];
    if (sscanf(args, "%63s", first) == 1 && !strchr(first, '=')) snprintf(name, sizeof name, "%s", first);
    snprintf(fo.file_name, sizeof fo.file_name, "%s", name);
    bool ok = sim_send(S, TLINK_MSG_FILE_OPEN, 0, 0, &fo, sizeof fo);
    slog(S, "file %s", name);
    return ok;
}

static bool step_file_closed(Sim* S) {
    TlinkBye b = { TLINK_BYE_FILE_CLOSED, 0 };
    bool ok = sim_send(S, TLINK_MSG_FILE_CLOSED, 0, 0, NULL, 0) && sim_send(S, TLINK_MSG_BYE, 0, 0, &b, sizeof b);
    slog(S, "file_closed");
    sim_close_graceful(S); // BYE, then the sender closes the socket
    return ok;
}

static void fill_blob(uint8_t* p, size_t n, uint32_t seed) {
    uint32_t x = seed * 2654435761u + 12345u;
    for (size_t i = 0; i < n; i++) x = x * 1664525u + 1013904223u, p[i] = (uint8_t)(x >> 24);
}

static bool step_send_blob(Sim* S, const char* args) {
    uint64_t bytes = (uint64_t)arg_num(args, "bytes", 1000);
    uint64_t total = (uint64_t)arg_num(args, "total", (long long)bytes);
    uint8_t* data = malloc(bytes ? (size_t)bytes : 1);
    if (!data) return false;
    fill_blob(data, (size_t)bytes, (uint32_t)arg_num(args, "seed", 7));
    TlinkSendBegin b;
    memset(&b, 0, sizeof b);
    tlink_random_uuid(b.model);
    tlink_random_id64(&b.item_id);
    b.total = total;
    tlink_hash_bytes(data, (size_t)bytes, b.blob_hash);
    if (arg_has(args, "hashbad")) b.blob_hash[5] ^= 0x10;
    tlink_hash_bytes("content", 7, b.content_hash);
    b.kind = (uint32_t)arg_num(args, "kind", TLINK_KIND_TEXTURE);
    b.format = b.kind == TLINK_KIND_TEXTURE ? TLINK_FMT_IMAGE : TLINK_FMT_RASSET;
    b.batch = S->next_req;
    snprintf(b.name, sizeof b.name, "blob_%u.png", S->next_req);
    snprintf(b.ext, sizeof b.ext, b.format == TLINK_FMT_IMAGE ? "png" : "rasset");
    uint32_t req = S->next_req;
    S->next_req += 2;
    bool ok = sim_send(S, TLINK_MSG_SEND_BEGIN, 0, req, &b, sizeof b);
    uint64_t send_n = arg_has(args, "half") ? bytes / 2 : bytes;
    for (uint64_t off = 0; ok && off < send_n;) {
        size_t k = send_n - off > TLINK_MAX_FRAME ? TLINK_MAX_FRAME : (size_t)(send_n - off);
        ok = sim_send(S, TLINK_MSG_SEND_DATA, 0, req, data + off, k);
        off += k;
    }
    if (ok && !arg_has(args, "half") && !arg_has(args, "noend")) ok = sim_send(S, TLINK_MSG_SEND_END, 0, req, NULL, 0);
    free(data);
    slog(S, "send_blob req %u bytes %llu%s", req, (unsigned long long)bytes, ok ? "" : " (send failed)");
    return ok;
}

static bool step_expect_result(Sim* S, const char* args) {
    char want[24] = "OK";
    sscanf(args, "%23s", want);
    TlinkFrame f;
    for (int i = 0; i < 400; i++) {
        int r = sim_next(S, &f, 8000);
        if (r <= 0) {
            slog(S, "FAIL expect_result %s: %s", want, r == 0 ? "closed" : "timeout");
            return false;
        }
        if (f.type == TLINK_MSG_RESULT && f.size == sizeof(TlinkResult)) {
            TlinkResult res;
            memcpy(&res, S->buf, sizeof res);
            g_result = res;
            const char* got = tlink_err_name((TlinkErr)res.code);
            if (strcmp(got, want)) {
                slog(S, "FAIL expect_result %s: got %s", want, got);
                return false;
            }
            slog(S, "result %s", got);
            return true;
        }
    }
    slog(S, "FAIL expect_result %s: none", want);
    return false;
}

static bool step_list(Sim* S, const char* args) {
    uint32_t items = (uint32_t)arg_num(args, "items", 100);
    uint32_t models = 1;
    size_t strb = 1 + 8 + 16;
    size_t total = sizeof(TlinkListHead) + sizeof(TlinkModel) * models + sizeof(TlinkItem) * (size_t)items + strb;
    uint8_t* b = calloc(1, total);
    if (!b) return false;
    TlinkListHead* hd = (TlinkListHead*)b;
    hd->model_count = models, hd->item_count = items, hd->string_bytes = (uint32_t)strb;
    TlinkModel* m = (TlinkModel*)(b + sizeof *hd);
    tlink_random_uuid(m->uuid);
    m->name = 1, m->first_item = 0, m->item_count = items;
    TlinkItem* it = (TlinkItem*)(m + models);
    for (uint32_t i = 0; i < items; i++) {
        it[i].item_id = 1000u + i, it[i].kind = TLINK_KIND_ANIMATION, it[i].name = 10, it[i].parent = TLINK_NONE;
        it[i].hash[0] = (uint8_t)i, it[i].hash[1] = (uint8_t)(i >> 8);
    }
    char* strs = (char*)(it + items);
    memcpy(strs + 1, "Tiger", 6);
    memcpy(strs + 10, "Walk", 5);
    bool ok = true;
    const uint8_t* p = b;
    size_t left = total;
    while (ok && left) {
        size_t k = left > TLINK_MAX_FRAME ? TLINK_MAX_FRAME : left;
        ok = sim_send(S, TLINK_MSG_LIST, k < left ? TLINK_FRAME_MORE : 0, 1, p, k);
        p += k, left -= k;
    }
    free(b);
    slog(S, "list %u items (%zu bytes)", items, total);
    return ok;
}

static bool step_pull(Sim* S, const char* args) {
    uint32_t n = (uint32_t)arg_num(args, "n", 3);
    size_t sb = 1 + 8;
    size_t total = sizeof(TlinkPullHead) + sizeof(TlinkRef) * n + sb;
    uint8_t* b = calloc(1, total);
    if (!b) return false;
    TlinkPullHead* hd = (TlinkPullHead*)b;
    hd->count = n, hd->string_bytes = (uint32_t)sb;
    TlinkRef* refs = (TlinkRef*)(b + sizeof *hd);
    for (uint32_t i = 0; i < n; i++) refs[i].item_id = 500u + i, refs[i].kind = TLINK_KIND_ANIMATION, refs[i].name = 1;
    memcpy((char*)(refs + n) + 1, "Walk", 5);
    S->pull_req = S->next_req;
    S->next_req += 2;
    bool ok = sim_send(S, TLINK_MSG_PULL, 0, S->pull_req, b, total);
    free(b);
    slog(S, "pull %u (request %u)", n, S->pull_req);
    return ok;
}

// n blobs from the Rivora: one batch (the PULL's request), SEND_LAST only on the last, hashes right; each answered OK.
static bool step_recv_blobs(Sim* S, const char* args) {
    uint32_t n = (uint32_t)arg_num(args, "n", 3);
    uint32_t batch = 0;
    for (uint32_t i = 0; i < n; i++) {
        TlinkFrame f;
        int r;
        do r = sim_next(S, &f, 8000);
        while (r > 0 && f.type != TLINK_MSG_SEND_BEGIN && f.type != TLINK_MSG_ERROR);
        if (r <= 0 || f.type != TLINK_MSG_SEND_BEGIN || f.size != sizeof(TlinkSendBegin)) {
            slog(S, "FAIL recv_blobs: blob %u did not start (%s)", i, r == 0 ? "closed" : r < 0 ? "timeout" : "ERROR");
            return false;
        }
        TlinkSendBegin b;
        memcpy(&b, S->buf, sizeof b);
        uint32_t req = f.request;
        TlinkErr e;
        if (!tlink_send_begin_check(&b, 1ull << 30, &e) || (req & 1u) || !req) {
            slog(S, "FAIL recv_blobs: SEND_BEGIN %u invalid (%s, request %u)", i, tlink_err_name(e), req);
            return false;
        }
        if (i == 0) batch = b.batch;
        if (b.batch != batch || (S->pull_req && b.batch != S->pull_req)) {
            slog(S, "FAIL recv_blobs: batch %u differs (first %u, pull %u)", b.batch, batch, S->pull_req);
            return false;
        }
        bool last = (b.flags & TLINK_SEND_LAST) != 0;
        if (last != (i + 1 == n)) {
            slog(S, "FAIL recv_blobs: SEND_LAST %d on item %u of %u", last, i + 1, n);
            return false;
        }
        uint8_t* data = malloc(b.total ? (size_t)b.total : 1);
        uint64_t got = 0;
        bool ended = false;
        while (data && !ended) {
            r = sim_next(S, &f, 8000);
            if (r <= 0 || f.request != req) {
                slog(S, "FAIL recv_blobs: blob %u broke", i);
                free(data);
                return false;
            }
            if (f.type == TLINK_MSG_SEND_DATA) {
                if (got + f.size > b.total) {
                    slog(S, "FAIL recv_blobs: too many bytes");
                    free(data);
                    return false;
                }
                memcpy(data + got, S->buf, f.size), got += f.size;
            } else if (f.type == TLINK_MSG_SEND_END) ended = true;
        }
        uint8_t hash[32];
        bool ok = data && got == b.total && tlink_hash_bytes(data, (size_t)got, hash) && tlink_mac_equal(hash, b.blob_hash);
        free(data);
        TlinkResult res;
        tlink_result_make(&res, ok ? TLINK_OK : TLINK_ERR_HASH, TLINK_SAME, b.content_hash, "");
        sim_send(S, TLINK_MSG_RESULT, 0, req, &res, sizeof res);
        if (!ok) {
            slog(S, "FAIL recv_blobs: blob %u hash / size wrong", i);
            return false;
        }
        slog(S, "blob %u '%s' %llu bytes batch %u last %d", i, b.name, (unsigned long long)b.total, b.batch, last);
    }
    return true;
}

static bool step_expect_ping(Sim* S, const char* args) {
    TlinkFrame f;
    S->no_pong = true;
    int r = sim_next(S, &f, (int)arg_num(args, "ms", 3000));
    S->no_pong = false;
    if (r == 1 && f.type == TLINK_MSG_PING) {
        slog(S, "ping from the Rivora");
        return true;
    }
    slog(S, "FAIL expect_ping: %s", r == 1 ? "another frame" : r == 0 ? "closed" : "timeout");
    return false;
}
static bool step_expect_bye(Sim* S, const char* args) {
    int want = (int)arg_num(args, "reason", TLINK_BYE_TIMEOUT);
    TlinkFrame f;
    for (int i = 0; i < 64; i++) {
        int r = sim_next(S, &f, 5000);
        if (r <= 0) {
            slog(S, "FAIL expect_bye: %s", r == 0 ? "closed with no BYE" : "timeout");
            return false;
        }
        if (f.type == TLINK_MSG_BYE && f.size == sizeof(TlinkBye)) {
            TlinkBye b;
            memcpy(&b, S->buf, sizeof b);
            if ((int)b.reason != want) {
                slog(S, "FAIL expect_bye: reason %u", b.reason);
                return false;
            }
            slog(S, "bye %u", b.reason);
            return true;
        }
    }
    slog(S, "FAIL expect_bye: none");
    return false;
}
static bool step_ping(Sim* S) {
    TlinkPing p = { 12345 };
    S->no_pong = true;
    bool ok = sim_send(S, TLINK_MSG_PING, 0, 0, &p, sizeof p);
    TlinkFrame f;
    for (int i = 0; ok && i < 32; i++) {
        int r = sim_next(S, &f, 3000);
        if (r <= 0) ok = false;
        else if (f.type == TLINK_MSG_PONG) break;
        else if (f.type == TLINK_MSG_PING) sim_send(S, TLINK_MSG_PONG, 0, f.request, S->buf, f.size);
        else if (i == 31) ok = false;
    }
    S->no_pong = false;
    slog(S, ok ? "pong" : "FAIL ping: no PONG");
    return ok;
}

// ---- (R3) real items: the test writes the files in the sim's folder ----
static uint8_t* sim_file(const char* name, size_t* n) {
    char p[900];
    snprintf(p, sizeof p, "%s/%s", g_dir, name);
    FILE* f = fopen(p, "rb");
    if (!f) return NULL;
    fseek(f, 0, SEEK_END);
    long sz = ftell(f);
    fseek(f, 0, SEEK_SET);
    uint8_t* d = sz >= 0 ? malloc((size_t)sz + 1) : NULL;
    if (d && fread(d, 1, (size_t)sz, f) != (size_t)sz) free(d), d = NULL;
    fclose(f);
    if (d) *n = (size_t)sz;
    return d;
}
static bool step_send_msg_file(Sim* S, uint16_t type, const char* args) { // "list_file <name>" / "changed_file <name>"
    size_t n = 0;
    uint8_t* d = sim_file(args, &n);
    bool ok = d != NULL;
    for (size_t off = 0; ok && off < n;) {
        size_t k = n - off > TLINK_MAX_FRAME ? TLINK_MAX_FRAME : n - off;
        ok = sim_send(S, type, off + k < n ? TLINK_FRAME_MORE : 0, 1, d + off, k);
        off += k;
    }
    free(d);
    slog(S, "%s %s", ok ? "sent" : "FAIL send", args);
    return ok;
}
// "send_item begin=<file with a TlinkSendBegin> blob=<file> [hashbad] [half]"
static bool step_send_item(Sim* S, const char* args) {
    char bn[200], dn[200];
    if (!arg_get(args, "begin", bn, sizeof bn) || !arg_get(args, "blob", dn, sizeof dn)) return false;
    size_t bs = 0, n = 0;
    uint8_t* bd = sim_file(bn, &bs);
    uint8_t* d = sim_file(dn, &n);
    bool ok = bd && d && bs == sizeof(TlinkSendBegin);
    if (ok) {
        TlinkSendBegin b;
        memcpy(&b, bd, sizeof b);
        b.total = n;
        tlink_hash_bytes(d, n, b.blob_hash);
        if (arg_has(args, "hashbad")) b.blob_hash[3] ^= 1;
        uint32_t req = S->next_req;
        S->next_req += 2;
        if (!b.batch) b.batch = req;
        ok = sim_send(S, TLINK_MSG_SEND_BEGIN, 0, req, &b, sizeof b);
        size_t total = arg_has(args, "half") ? n / 2 : n;
        for (size_t off = 0; ok && off < total;) {
            size_t k = total - off > TLINK_MAX_FRAME ? TLINK_MAX_FRAME : total - off;
            ok = sim_send(S, TLINK_MSG_SEND_DATA, 0, req, d + off, k);
            off += k;
        }
        if (ok && !arg_has(args, "half")) ok = sim_send(S, TLINK_MSG_SEND_END, 0, req, NULL, 0);
    }
    free(bd), free(d);
    slog(S, "%s send_item", ok ? "sent" : "FAIL");
    char want[24];
    if (ok && arg_get(args, "expect", want, sizeof want)) return step_expect_result(S, want); // (its answer, read before anything else)
    return ok;
}
// "recv_item save=<file> [newid=N] [newname=X]": the next item the Rivora sends, saved, answered OK
static bool step_recv_item(Sim* S, const char* args) {
    TlinkFrame f;
    int r;
    do r = sim_next(S, &f, 8000);
    while (r > 0 && f.type != TLINK_MSG_SEND_BEGIN && f.type != TLINK_MSG_ERROR);
    if (r <= 0 || f.type != TLINK_MSG_SEND_BEGIN || f.size != sizeof(TlinkSendBegin)) {
        slog(S, "FAIL recv_item: nothing came (%s)", r > 0 ? "ERROR" : "closed / timeout");
        return false;
    }
    memcpy(&g_begin, S->buf, sizeof g_begin);
    uint32_t req = f.request;
    char name[200] = "got.blob", p[900];
    arg_get(args, "save", name, sizeof name);
    snprintf(p, sizeof p, "%s/%s", g_dir, name);
    FILE* out = fopen(p, "wb");
    uint64_t got = 0;
    for (;;) {
        r = sim_next(S, &f, 8000);
        if (r <= 0) break;
        if (f.type == TLINK_MSG_SEND_END && f.request == req) break;
        if (f.type == TLINK_MSG_SEND_DATA && f.request == req) {
            if (out) fwrite(S->buf, 1, f.size, out);
            got += f.size;
        }
    }
    if (out) fclose(out);
    TlinkResult res;
    tlink_result_make(&res, got == g_begin.total ? TLINK_OK : TLINK_ERR_HASH, TLINK_SAME, g_begin.content_hash, "");
    char t[64];
    if (arg_get(args, "newid", t, sizeof t)) res.new_item_id = (uint64_t)_strtoi64(t, NULL, 0);
    if (arg_get(args, "newname", t, sizeof t)) snprintf(res.new_name, sizeof res.new_name, "%s", t);
    slog(S, "recv_item %s %llu", g_begin.name, (unsigned long long)got);
    return sim_send(S, TLINK_MSG_RESULT, 0, req, &res, sizeof res) && got == g_begin.total;
}
static bool sim_step(Sim* S, char* step);
static bool step_serve(Sim* S) {
    LONG seen = 0;
    ULONGLONG idle = GetTickCount64();
    for (;;) {
        if (g_posted != seen) {
            seen = g_posted;
            char cmd[900];
            snprintf(cmd, sizeof cmd, "%s", g_cmd);
            if (!strcmp(cmd, "quit")) {
                InterlockedExchange(&g_last_ok, 1);
                InterlockedExchange(&g_done, seen);
                return true;
            }
            InterlockedExchange(&g_last_ok, sim_step(S, cmd));
            InterlockedExchange(&g_done, seen);
            idle = GetTickCount64();
            continue;
        }
        if (GetTickCount64() - idle > 60000) return false; // (nobody drives it)
        if (S->s == INVALID_SOCKET) {
            Sleep(2);
            continue;
        }
        fd_set rd;
        FD_ZERO(&rd);
        FD_SET(S->s, &rd);
        struct timeval tv = { 0, 2000 };
        if (select(0, &rd, NULL, NULL, &tv) > 0) {
            TlinkFrame f; // (a PING is answered inside; whatever else is read and dropped)
            u_long avail = 0;
            if (ioctlsocket(S->s, FIONREAD, &avail) || !avail) {
                sim_close(S);
                continue;
            }
            set_timeout(S, 2000);
            if (recv_exact(S, &f, sizeof f) != 1 || f.magic != TLINK_MAGIC || f.size > TLINK_MAX_FRAME || (f.size && recv_exact(S, S->buf, f.size) != 1)) {
                sim_close(S);
                continue;
            }
            if (f.type == TLINK_MSG_PING) sim_send(S, TLINK_MSG_PONG, 0, f.request, S->buf, f.size);
            if (f.type == TLINK_MSG_DIFF && !(f.flags & TLINK_FRAME_MORE)) InterlockedIncrement(&g_ndiff);
            if (f.type == TLINK_MSG_PULL) InterlockedIncrement(&g_npull);
        }
    }
}

static bool sim_step(Sim* S, char* step) {
    while (*step == ' ') step++;
    char* e = step + strlen(step);
    while (e > step && (e[-1] == ' ' || e[-1] == '\n' || e[-1] == '\r')) *--e = 0;
    if (!*step) return true;
    char cmd[24];
    int used = 0;
    if (sscanf(step, "%23s%n", cmd, &used) < 1) return true;
    const char* args = step + used;
    while (*args == ' ') args++;
    if (S->s == INVALID_SOCKET && (!strcmp(cmd, "expect_close") || !strcmp(cmd, "expect_silent_close"))) {
        slog(S, "closed");
        return true;
    }
    if (S->s == INVALID_SOCKET && strcmp(cmd, "connect") && strcmp(cmd, "sleep") && strcmp(cmd, "wait") && strcmp(cmd, "nopong")) {
        slog(S, "FAIL %s: not connected", cmd);
        return false;
    }
    if (!strcmp(cmd, "connect")) return step_connect(S);
    if (!strcmp(cmd, "raw")) return step_raw(S, args);
    if (!strcmp(cmd, "hello")) return step_hello(S, args);
    if (!strcmp(cmd, "auth_early")) {
        TlinkAuth a;
        memset(&a, 0, sizeof a);
        return sim_send(S, TLINK_MSG_AUTH, 0, 0, &a, sizeof a);
    }
    if (!strcmp(cmd, "challenge")) return step_challenge(S, args);
    if (!strcmp(cmd, "auth")) return step_auth(S);
    if (!strcmp(cmd, "wait")) return step_wait(S);
    if (!strcmp(cmd, "confirm")) {
        uint8_t mac[32];
        tlink_confirm_mac(S->K, S->h, false, mac);
        if (arg_has(args, "bad")) mac[0] ^= 1;
        return sim_send(S, TLINK_MSG_CONFIRM, 0, 0, mac, 32);
    }
    if (!strcmp(cmd, "differ")) { // "They differ" on the Tlender's side: ERROR AUTH, then closes
        TlinkError er;
        tlink_error_make(&er, TLINK_ERR_AUTH, true, "the numbers differ");
        bool ok = sim_send(S, TLINK_MSG_ERROR, 0, 0, &er, sizeof er);
        sim_close_graceful(S);
        return ok;
    }
    if (!strcmp(cmd, "welcome")) return step_welcome(S, args);
    if (!strcmp(cmd, "expect_error")) return step_expect_error(S, args);
    if (!strcmp(cmd, "expect_close")) return step_expect_close(S, args, false);
    if (!strcmp(cmd, "expect_silent_close")) return step_expect_close(S, args, true);
    if (!strcmp(cmd, "file")) return step_file(S, args);
    if (!strcmp(cmd, "file_closed")) return step_file_closed(S);
    if (!strcmp(cmd, "bye")) {
        TlinkBye b = { TLINK_BYE_USER, 0 };
        bool ok = sim_send(S, TLINK_MSG_BYE, 0, 0, &b, sizeof b);
        sim_close_graceful(S);
        return ok;
    }
    if (!strcmp(cmd, "ping")) return step_ping(S);
    if (!strcmp(cmd, "serve")) return step_serve(S);
    if (!strcmp(cmd, "list_file")) return step_send_msg_file(S, TLINK_MSG_LIST, args);
    if (!strcmp(cmd, "changed_file")) return step_send_msg_file(S, TLINK_MSG_CHANGED, args);
    if (!strcmp(cmd, "send_item")) return step_send_item(S, args);
    if (!strcmp(cmd, "recv_item")) return step_recv_item(S, args);
    if (!strcmp(cmd, "send_blob")) return step_send_blob(S, args);
    if (!strcmp(cmd, "expect_result")) return step_expect_result(S, args);
    if (!strcmp(cmd, "list")) return step_list(S, args);
    if (!strcmp(cmd, "pull")) return step_pull(S, args);
    if (!strcmp(cmd, "recv_blobs")) return step_recv_blobs(S, args);
    if (!strcmp(cmd, "expect_ping")) return step_expect_ping(S, args);
    if (!strcmp(cmd, "expect_bye")) return step_expect_bye(S, args);
    if (!strcmp(cmd, "nopong")) {
        S->no_pong = true;
        return true;
    }
    if (!strcmp(cmd, "sleep")) {
        Sleep((DWORD)arg_num(args, "ms", atoi(args)));
        return true;
    }
    if (!strcmp(cmd, "cancel")) { // CANCEL of a transfer (0 = all)
        return sim_send(S, TLINK_MSG_CANCEL, 0, (uint32_t)atoi(args), NULL, 0);
    }
    if (!strcmp(cmd, "close")) {
        sim_close(S);
        return true;
    }
    slog(S, "FAIL unknown step '%s'", cmd);
    return false;
}

bool tlink_sim_run(int port, const char* script, char* log, size_t cap) {
    if (!ws_start()) return false;
    Sim* S = calloc(1, sizeof *S);
    if (!S) return false;
    S->s = INVALID_SOCKET, S->port = port, S->log = log, S->cap = cap, S->next_req = 1;
    if (log && cap) log[0] = 0;
    S->buf = malloc(TLINK_MAX_FRAME + 16);
    char* copy = _strdup(script ? script : "");
    bool ok = S->buf && copy;
    for (char *p = copy, *next; ok && p && *p; p = next) {
        next = strchr(p, ';');
        if (next) *next++ = 0;
        ok = sim_step(S, p);
    }
    sim_close(S);
    free(copy), free(S->buf), free(S);
    return ok;
}

// ---- The fake server: a squatter on the port, for the client-side cases ----
// mode 0: PAIR_KEY CHALLENGE with a WRONG server_mac -> the client must close WITHOUT sending AUTH (true when it did).
// mode 1: PAIR_NEW with its own key -> the client's AUTH arrives, the fake derives its digits (logged as "fake sas ...").
bool tlink_sim_fake_server(int port, int mode, char* log, size_t cap) {
    if (!ws_start()) return false;
    Sim S;
    memset(&S, 0, sizeof S);
    S.s = INVALID_SOCKET, S.log = log, S.cap = cap, S.port = port;
    if (log && cap) log[0] = 0;
    S.buf = malloc(TLINK_MAX_FRAME + 16);
    SOCKET ls = socket(AF_INET, SOCK_STREAM, IPPROTO_TCP);
    struct sockaddr_in a;
    memset(&a, 0, sizeof a);
    a.sin_family = AF_INET, a.sin_port = htons((u_short)port), a.sin_addr.s_addr = htonl(INADDR_LOOPBACK);
    if (!S.buf || ls == INVALID_SOCKET || bind(ls, (struct sockaddr*)&a, sizeof a) || listen(ls, 1)) {
        slog(&S, "FAIL fake server: bind");
        if (ls != INVALID_SOCKET) closesocket(ls);
        free(S.buf);
        return false;
    }
    fd_set rd;
    FD_ZERO(&rd);
    FD_SET(ls, &rd);
    struct timeval tv = { 10, 0 };
    bool ok = false;
    if (select(0, &rd, NULL, NULL, &tv) > 0) {
        S.s = accept(ls, NULL, NULL);
        TlinkFrame f;
        TlinkHello h;
        if (S.s != INVALID_SOCKET && sim_next(&S, &f, 5000) == 1 && f.type == TLINK_MSG_HELLO && tlink_hello_check(S.buf, f.size, &h, NULL)) {
            TlinkChallenge ch;
            memset(&ch, 0, sizeof ch);
            ch.proto = 1, ch.caps = 0, ch.max_blob = 1ull << 30;
            snprintf(ch.project, sizeof ch.project, "Squatter");
            tlink_random(ch.server_nonce, 32);
            uint8_t spriv[32];
            if (mode == 0) {
                ch.auth_mode = TLINK_AUTH_PAIR_KEY;
                tlink_random(ch.server_mac, 32); // it knows no pair key: a MAC that cannot be right
            } else {
                ch.auth_mode = TLINK_AUTH_PAIR_NEW;
                tlink_x25519_keypair(spriv, ch.server_pub);
            }
            sim_send(&S, TLINK_MSG_CHALLENGE, 0, 0, &ch, sizeof ch);
            int r = sim_next(&S, &f, mode == 0 ? 1500 : 5000);
            if (mode == 0) {
                ok = r <= 0; // closed, or nothing: no AUTH came
                slog(&S, ok ? "client closed without AUTH" : "FAIL client sent a frame (type %u) to a server that did not prove itself", f.type);
            } else if (r == 1 && f.type == TLINK_MSG_AUTH && f.size == sizeof(TlinkAuth)) {
                TlinkAuth au;
                memcpy(&au, S.buf, sizeof au);
                uint8_t shared[32], hh[32], K[32];
                char sas[8];
                bool commit_ok = tlink_commitment_ok(h.commit, au.client_pub, h.client_nonce);
                if (tlink_x25519_shared(spriv, au.client_pub, shared)) {
                    tlink_pair_derive(h.client_nonce, ch.server_nonce, au.client_pub, ch.server_pub, shared, hh, K);
                    tlink_sas(K, sas);
                    ok = commit_ok;
                    slog(&S, "fake sas %s commit %s", sas, commit_ok ? "ok" : "bad");
                }
            } else slog(&S, "FAIL fake server: no AUTH from the client");
        } else slog(&S, "FAIL fake server: no HELLO");
    } else slog(&S, "FAIL fake server: nobody connected");
    sim_close(&S);
    closesocket(ls);
    free(S.buf);
    return ok;
}

#else // not Windows: the simulator needs the link's sockets (PC only)
const char* tlink_sim_sas(void) { return ""; }
void tlink_sim_go(void) {}
void tlink_sim_reset(void) {}
uint32_t tlink_sim_pair_count(void) { return 0; }
const char* tlink_sim_dir_set(const char* dir) { return dir; }
void tlink_sim_post(const char* step) { (void)step; }
bool tlink_sim_done(void) { return true; }
bool tlink_sim_ok(void) { return false; }
uint32_t tlink_sim_diffs(void) { return 0; }
uint32_t tlink_sim_pulls(void) { return 0; }
const TlinkResult* tlink_sim_result(void) { return 0; }
const TlinkSendBegin* tlink_sim_begin(void) { return 0; }
bool tlink_sim_run(int port, const char* script, char* log, size_t cap) { (void)port, (void)script, (void)log, (void)cap; return false; }
bool tlink_sim_fake_server(int port, int mode, char* log, size_t cap) { (void)port, (void)mode, (void)log, (void)cap; return false; }
#endif
