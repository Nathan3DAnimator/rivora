// (2026-12-02, LINK Rivora <-> Tlender, stage R2) The link's network module: the loopback listener, the handshake (the
// server proves itself first), the pairing by comparing 6 digits, the kept pair keys (DPAPI file), the frames after
// WELCOME (control messages, blobs streamed to disk, batches, PING / BYE) and tlink.h's life API (tlink_init, tlink_listen,
// tlink_frame, tlink_status ...). Contract: tlink.h, tlink_net.h, notas-dev/link-tlender.md (sections 2, 3, 8, 9, 11).
// Threads: ONE network thread (started by tlink_listen(true), joined by tlink_listen(false) / tlink_shutdown) owns the
// sockets and the .part files; the main thread only calls tlink_frame (events in, at most 32 a frame, no malloc / free) and
// the commands (two fixed rings allocated by tlink_init). Nothing secret is logged or written outside the DPAPI file.
#include "tlink_net.h"
#include "tlink_proto.h"
#include "tlink_core.h" // (R3) the core behind tlink_init / tlink_frame
#include "re_crypto.h"

#include <stdarg.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <time.h>

#ifdef _WIN32
#define WIN32_LEAN_AND_MEAN
#include <winsock2.h>
#include <ws2tcpip.h>
#include <windows.h>
#include <wincrypt.h>
#include <dpapi.h>
#pragma comment(lib, "ws2_32.lib")
#pragma comment(lib, "crypt32.lib")

#define RING_N 256u
#define MAX_PEND 64u
#define OQ_MAX ((size_t)80 << 20)
#define OUT_FRAME (512u * 1024u)
#define PAIRS_MAGIC "TLPAIRS1"
#define SUPPORTED_CAPS (TLINK_CAP_THUMBS | TLINK_CAP_MAT_NODES | TLINK_CAP_CHANGED | TLINK_CAP_MORPHS | TLINK_CAP_UDIM)

typedef enum CmdType { CMD_NONE = 0, CMD_MSG, CMD_MSG_OWNED, CMD_SEND, CMD_CANCEL, CMD_BYE, CMD_ANSWER } CmdType;
typedef struct Cmd {
    uint32_t type, request, a, n;
    uint16_t msg;
    void* buf;
    uint8_t small[384];  // CMD_MSG payload, or the TlinkSendBegin of CMD_SEND
    char path[512];      // CMD_SEND: the blob on disk
} Cmd;

typedef struct PairEntry {
    uint8_t id[16], key[32];
    uint64_t created;
} PairEntry;

typedef struct Net {
    bool inited, ws_up;
    TlinkHost host;
    TlinkSettings set;
    TlinkStatus st;
    TlinkNetPeer peer;
    TlinkNetTimes times;
    TlinkNetHook hook;
    void* hook_user;
    char incoming_dir[TLINK_PATH_MAX];
    char pairs_path[TLINK_PATH_MAX];
    CRITICAL_SECTION lock, file_lock;
    bool locks_up;
    TlinkNetEvent* in;     // events ring (net -> main)
    uint32_t in_head, in_tail;
    Cmd* out;              // commands ring (-> net)
    uint32_t out_head, out_tail;
    void** freeq;          // buffers the main thread is done with
    uint32_t free_head, free_tail;
    PairEntry pairs[TLINK_MAX_PAIRS];
    uint32_t pair_n;
    double lock_until, fail_t0;
    uint32_t pair_fails, key_fails;
    SOCKET lsock;
    HANDLE thread;
    volatile LONG stop;
    volatile LONG next_req;
    volatile LONG in_frame;
    volatile LONG frame_allocs;
    DWORD main_tid;
    int port;
    bool listening;
    double closed_at;
    double wait_state_t; // main: when a state started (CLOSED -> LISTENING after 2 s)
    LARGE_INTEGER qpf;
} Net;
static Net G;
static bool s_core_off; // (the network test: tlink_net_set_core(false), kept across tlink_init)
void tlink_net_set_core(bool on) { s_core_off = !on; }
TlinkStatus* tlink_net_status_mut(void) { return &G.st; }

// ---------------------------------------------------------------------------------------------------------------------
// Small utilities
// ---------------------------------------------------------------------------------------------------------------------
static double now_s(void) {
    LARGE_INTEGER q;
    QueryPerformanceCounter(&q);
    return (double)q.QuadPart / (double)G.qpf.QuadPart;
}
static void* xalloc(size_t n) {
    if (G.in_frame && GetCurrentThreadId() == G.main_tid) InterlockedIncrement(&G.frame_allocs);
    return calloc(1, n ? n : 1);
}
static bool to_wide(const char* s, wchar_t* w, int cap) { return MultiByteToWideChar(CP_UTF8, MB_ERR_INVALID_CHARS, s, -1, w, cap) > 0; }
static FILE* fopen_u(const char* p, const wchar_t* mode) {
    wchar_t w[TLINK_PATH_MAX];
    if (!to_wide(p, w, TLINK_PATH_MAX)) return NULL;
    return _wfopen(w, mode);
}
static bool mkdirs_for(const char* file_utf8) {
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
}
static void remove_file_u(const char* p) {
    wchar_t w[TLINK_PATH_MAX];
    if (to_wide(p, w, TLINK_PATH_MAX)) DeleteFileW(w);
}
static bool file_size_u(const char* p, uint64_t* size) {
    wchar_t w[TLINK_PATH_MAX];
    WIN32_FILE_ATTRIBUTE_DATA d;
    if (!to_wide(p, w, TLINK_PATH_MAX) || !GetFileAttributesExW(w, GetFileExInfoStandard, &d)) return false;
    *size = ((uint64_t)d.nFileSizeHigh << 32) | d.nFileSizeLow;
    return true;
}
static void set_text(char* dst, size_t cap, const char* src) {
    size_t n = strlen(src);
    if (n >= cap) n = cap - 1;
    memcpy(dst, src, n);
    dst[n] = 0;
}

void tlink_net_default_times(TlinkNetTimes* t) {
    t->handshake = 10.0, t->pair = TLINK_PAIR_TIMEOUT_S, t->lock = 60.0, t->ping = 5.0, t->dead = 20.0;
    t->pair_fails = 5, t->key_fails = 10;
}
void tlink_net_set_times(const TlinkNetTimes* t) {
    if (!G.locks_up) return;
    EnterCriticalSection(&G.lock);
    G.times = *t;
    G.pair_fails = G.key_fails = 0, G.lock_until = 0; // (a fresh start for the counters: the test shortens the limits)
    LeaveCriticalSection(&G.lock);
}
bool tlink_net_listens_on_loopback_only(void) {
    if (!G.listening || G.lsock == INVALID_SOCKET) return false;
    struct sockaddr_in a;
    int al = sizeof a;
    return getsockname(G.lsock, (struct sockaddr*)&a, &al) == 0 && a.sin_family == AF_INET && a.sin_addr.s_addr == htonl(INADDR_LOOPBACK);
}
void tlink_net_set_hook(TlinkNetHook fn, void* user) { G.hook = fn, G.hook_user = user; }
void tlink_net_set_incoming_dir(const char* d) { set_text(G.incoming_dir, sizeof G.incoming_dir, d); }
void tlink_net_part_path(uint32_t request, char* out, size_t cap) { snprintf(out, cap, "%s/%u.part", G.incoming_dir, request); }
int tlink_net_port(void) { return G.listening ? G.port : 0; }
uint32_t tlink_net_next_request(void) { return (uint32_t)InterlockedAdd(&G.next_req, 2); }
const TlinkNetPeer* tlink_net_peer(void) { return &G.peer; }
uint32_t tlink_net_frame_allocs(void) { return (uint32_t)G.frame_allocs; }

void tlink_settings_default(TlinkSettings* s) {
    memset(s, 0, sizeof *s);
    s->accept_in = TLINK_KINDS_ALL;
    s->offer_out = TLINK_KIND_BIT(TLINK_KIND_ANIMATION) | TLINK_KIND_BIT(TLINK_KIND_TEXTURE) | TLINK_KIND_BIT(TLINK_KIND_MATERIAL) |
                   TLINK_KIND_BIT(TLINK_KIND_UV) | TLINK_KIND_BIT(TLINK_KIND_MESH);
    s->conflict = TLINK_RESOLVE_ASK;
    s->backups = 5;
    s->port = TLINK_DEFAULT_PORT;
    s->max_blob = TLINK_MAX_BLOB_DEFAULT;
    s->keep_notifies = true, s->keep_sockets = true;
    set_text(s->root, sizeof s->root, "/Content/Tlender");
}
const TlinkSettings* tlink_settings(void) { return &G.set; }

// ---------------------------------------------------------------------------------------------------------------------
// Pair keys: one file per Windows user, the whole of it DPAPI-protected (CryptProtectData)
// ---------------------------------------------------------------------------------------------------------------------
static const char PAIRS_ENTROPY[] = "Rivora-Tlink-pairs-v1";

static void pairs_path_resolve(void) {
    if (G.host.pairs_disk && G.host.pairs_disk[0]) {
        set_text(G.pairs_path, sizeof G.pairs_path, G.host.pairs_disk);
        return;
    }
    wchar_t w[MAX_PATH];
    DWORD n = GetEnvironmentVariableW(L"APPDATA", w, MAX_PATH);
    G.pairs_path[0] = 0;
    if (!n || n >= MAX_PATH) return;
    char u[TLINK_PATH_MAX];
    if (!WideCharToMultiByte(CP_UTF8, 0, w, -1, u, (int)sizeof u, NULL, NULL)) return;
    snprintf(G.pairs_path, sizeof G.pairs_path, "%s\\RealEngine\\tlink_pairs.bin", u);
}

static void pairs_load(void) {
    G.pair_n = 0;
    if (!G.pairs_path[0]) return;
    FILE* f = fopen_u(G.pairs_path, L"rb");
    if (!f) return;
    static uint8_t cipher[16384];
    size_t n = fread(cipher, 1, sizeof cipher, f);
    fclose(f);
    if (!n || n >= sizeof cipher) return;
    DATA_BLOB in = { (DWORD)n, cipher }, ent = { (DWORD)(sizeof PAIRS_ENTROPY - 1), (BYTE*)PAIRS_ENTROPY }, out = { 0, NULL };
    if (!CryptUnprotectData(&in, NULL, &ent, NULL, NULL, CRYPTPROTECT_UI_FORBIDDEN, &out)) return; // another user / damaged: none
    if (out.cbData >= 12 && !memcmp(out.pbData, PAIRS_MAGIC, 8)) {
        uint32_t cnt;
        memcpy(&cnt, out.pbData + 8, 4);
        if (cnt <= TLINK_MAX_PAIRS && out.cbData == 12 + (size_t)cnt * sizeof(PairEntry))
            for (uint32_t i = 0; i < cnt; i++) {
                memcpy(&G.pairs[i], out.pbData + 12 + (size_t)i * sizeof(PairEntry), sizeof(PairEntry));
                G.pair_n = i + 1;
            }
    }
    SecureZeroMemory(out.pbData, out.cbData);
    LocalFree(out.pbData);
}

// Writes the kept pairs (a copy taken under the lock): temp file, then replaced in place. Any thread but not under G.lock.
static bool pairs_save(void) {
    if (!G.pairs_path[0]) return false;
    PairEntry copy[TLINK_MAX_PAIRS];
    uint32_t cnt;
    EnterCriticalSection(&G.lock);
    cnt = G.pair_n;
    memcpy(copy, G.pairs, sizeof copy);
    LeaveCriticalSection(&G.lock);
    size_t plen = 12 + (size_t)cnt * sizeof(PairEntry);
    uint8_t* plain = xalloc(plen);
    if (!plain) return false;
    memcpy(plain, PAIRS_MAGIC, 8), memcpy(plain + 8, &cnt, 4);
    memcpy(plain + 12, copy, (size_t)cnt * sizeof(PairEntry));
    DATA_BLOB in = { (DWORD)plen, plain }, ent = { (DWORD)(sizeof PAIRS_ENTROPY - 1), (BYTE*)PAIRS_ENTROPY }, out = { 0, NULL };
    bool ok = CryptProtectData(&in, L"Rivora Tlink pairs", &ent, NULL, NULL, CRYPTPROTECT_UI_FORBIDDEN, &out) != 0;
    SecureZeroMemory(plain, plen);
    free(plain);
    SecureZeroMemory(copy, sizeof copy);
    if (!ok) return false;
    EnterCriticalSection(&G.file_lock);
    char tmp[TLINK_PATH_MAX + 8];
    snprintf(tmp, sizeof tmp, "%s.tmp", G.pairs_path);
    mkdirs_for(G.pairs_path);
    FILE* f = fopen_u(tmp, L"wb");
    ok = f && fwrite(out.pbData, 1, out.cbData, f) == out.cbData;
    if (f) fclose(f);
    LocalFree(out.pbData);
    if (ok) {
        wchar_t a[TLINK_PATH_MAX], b[TLINK_PATH_MAX];
        ok = to_wide(tmp, a, TLINK_PATH_MAX) && to_wide(G.pairs_path, b, TLINK_PATH_MAX) &&
             MoveFileExW(a, b, MOVEFILE_REPLACE_EXISTING | MOVEFILE_WRITE_THROUGH);
    }
    LeaveCriticalSection(&G.file_lock);
    return ok;
}

static int pair_find_locked(const uint8_t id[16]) {
    for (uint32_t i = 0; i < G.pair_n; i++)
        if (!memcmp(G.pairs[i].id, id, 16)) return (int)i;
    return -1;
}
uint32_t tlink_net_pair_count(void) { return G.pair_n; }
bool tlink_net_pair_has(const uint8_t id[16]) {
    EnterCriticalSection(&G.lock);
    bool has = pair_find_locked(id) >= 0;
    LeaveCriticalSection(&G.lock);
    return has;
}
static void pair_add(const uint8_t id[16], const uint8_t key[32]) {
    EnterCriticalSection(&G.lock);
    int at = pair_find_locked(id);
    uint32_t i;
    if (at >= 0) i = (uint32_t)at;
    else if (G.pair_n < TLINK_MAX_PAIRS) i = G.pair_n++;
    else { // full: the oldest goes
        memmove(&G.pairs[0], &G.pairs[1], (TLINK_MAX_PAIRS - 1) * sizeof(PairEntry));
        i = TLINK_MAX_PAIRS - 1;
    }
    memcpy(G.pairs[i].id, id, 16), memcpy(G.pairs[i].key, key, 32);
    G.pairs[i].created = (uint64_t)time(NULL);
    LeaveCriticalSection(&G.lock);
    pairs_save();
}
void tlink_forget_pairings(void) {
    if (!G.inited) return;
    EnterCriticalSection(&G.lock);
    SecureZeroMemory(G.pairs, sizeof G.pairs);
    G.pair_n = 0;
    LeaveCriticalSection(&G.lock);
    pairs_save();
}

// Lockout: 5 failed pairings or 10 failed keyed auths inside `lock` seconds refuse everything for `lock` seconds.
static void note_fail(bool pairing) {
    double t = now_s();
    EnterCriticalSection(&G.lock);
    if (t - G.fail_t0 > G.times.lock) G.fail_t0 = t, G.pair_fails = G.key_fails = 0;
    if (pairing) G.pair_fails++;
    else G.key_fails++;
    if (G.pair_fails >= G.times.pair_fails || G.key_fails >= G.times.key_fails) {
        G.lock_until = t + G.times.lock;
        G.pair_fails = G.key_fails = 0;
    }
    LeaveCriticalSection(&G.lock);
}
static bool is_locked(void) {
    EnterCriticalSection(&G.lock);
    bool l = now_s() < G.lock_until;
    LeaveCriticalSection(&G.lock);
    return l;
}

// ---------------------------------------------------------------------------------------------------------------------
// Rings
// ---------------------------------------------------------------------------------------------------------------------
// Net thread: an event for the main thread. critical ones wait (a moment) for room; the others are dropped when full.
static void ev_push(const TlinkNetEvent* e, bool critical) {
    for (int tries = 0; tries < 200; tries++) {
        EnterCriticalSection(&G.lock);
        if (G.in_head - G.in_tail < RING_N) {
            G.in[G.in_head % RING_N] = *e;
            G.in_head++;
            LeaveCriticalSection(&G.lock);
            return;
        }
        LeaveCriticalSection(&G.lock);
        if (!critical || G.stop) break;
        Sleep(1);
    }
    free(e->buf);
}
static void ev_simple(uint32_t type, uint32_t request, uint32_t code, bool critical) {
    TlinkNetEvent e;
    memset(&e, 0, sizeof e);
    e.type = type, e.request = request, e.code = code;
    ev_push(&e, critical);
}
static void free_queue_drain(void) { // the buffers the main thread handed back
    for (;;) {
        void* p = NULL;
        EnterCriticalSection(&G.lock);
        if (G.free_head != G.free_tail) p = G.freeq[G.free_tail++ % RING_N];
        LeaveCriticalSection(&G.lock);
        if (!p) return;
        free(p);
    }
}
static bool cmd_push(const Cmd* c) {
    bool ok = false;
    EnterCriticalSection(&G.lock);
    if (G.inited && G.thread && G.out_head - G.out_tail < RING_N) {
        G.out[G.out_head % RING_N] = *c;
        G.out_head++;
        ok = true;
    }
    LeaveCriticalSection(&G.lock);
    return ok;
}

bool tlink_net_post_msg(uint16_t type, uint32_t request, const void* payload, size_t n) {
    if (n > 256 || type == TLINK_MSG_HELLO || type >= TLINK_MSG_COUNT) return false;
    Cmd c;
    memset(&c, 0, sizeof c);
    c.type = CMD_MSG, c.msg = type, c.request = request, c.n = (uint32_t)n;
    if (n) memcpy(c.small, payload, n);
    return cmd_push(&c);
}
bool tlink_net_post_msg_owned(uint16_t type, uint32_t request, void* buf, size_t n) {
    if (n > TLINK_MAX_MESSAGE || type >= TLINK_MSG_COUNT) return false;
    Cmd c;
    memset(&c, 0, sizeof c);
    c.type = CMD_MSG_OWNED, c.msg = type, c.request = request, c.n = (uint32_t)n, c.buf = buf;
    if (cmd_push(&c)) return true;
    return false; // the caller keeps the buffer
}
bool tlink_net_send_batch(const TlinkSendBegin* begin, const char* const* paths, uint32_t n, uint32_t* batch_out, uint32_t* ids_out) {
    if (!n || n > MAX_PEND) return false;
    uint32_t batch = batch_out && *batch_out ? *batch_out : tlink_net_next_request();
    bool ok = false;
    EnterCriticalSection(&G.lock);
    if (G.inited && G.thread && G.out_head - G.out_tail + n <= RING_N) {
        ok = true;
        for (uint32_t i = 0; i < n; i++) {
            Cmd* c = &G.out[G.out_head % RING_N];
            memset(c, 0, sizeof *c);
            c->type = CMD_SEND;
            c->request = (uint32_t)InterlockedAdd(&G.next_req, 2);
            TlinkSendBegin b = begin[i];
            b.batch = batch;
            b.flags = (b.flags & ~(uint32_t)TLINK_SEND_LAST) | (i + 1 == n ? TLINK_SEND_LAST : 0u);
            memcpy(c->small, &b, sizeof b);
            set_text(c->path, sizeof c->path, paths[i]);
            if (ids_out) ids_out[i] = c->request;
            G.out_head++;
        }
    }
    LeaveCriticalSection(&G.lock);
    if (ok && batch_out) *batch_out = batch;
    return ok;
}
void tlink_cancel(uint32_t transfer) {
    Cmd c;
    memset(&c, 0, sizeof c);
    c.type = CMD_CANCEL, c.request = transfer;
    cmd_push(&c);
}
void tlink_pair_answer(bool match) {
    Cmd c;
    memset(&c, 0, sizeof c);
    c.type = CMD_ANSWER, c.a = match ? 1u : 0u;
    cmd_push(&c);
}
void tlink_disconnect(void) {
    Cmd c;
    memset(&c, 0, sizeof c);
    c.type = CMD_BYE, c.a = TLINK_BYE_USER;
    cmd_push(&c);
}

// ---------------------------------------------------------------------------------------------------------------------
// The connection (network thread only)
// ---------------------------------------------------------------------------------------------------------------------
enum { ST_HELLO = 0, ST_AUTH, ST_PAIR, ST_OPEN };
typedef struct PendSend {
    TlinkSendBegin b;
    char path[512];
    uint32_t req;
} PendSend;

typedef struct Conn {
    SOCKET s;
    int stage;
    double t_start, t_rx, t_tx, pair_deadline, close_at, bye_wait;
    bool closing, peer_said_bye, silent;
    uint32_t end_code, bye_reason;
    // reading
    uint8_t hdr[16];
    uint32_t hdr_got, pay_got;
    bool have_hdr;
    TlinkFrame fr;
    uint8_t* pay;
    uint8_t* msg;
    size_t msg_len, msg_cap;
    uint16_t msg_type;
    uint32_t msg_req;
    bool msg_active;
    // writing
    uint8_t* oq;
    size_t oq_cap, oq_head, oq_tail;
    // handshake
    TlinkHello hello;
    uint32_t proto;
    uint64_t caps;
    bool mode_new;
    uint8_t sn[32], spriv[32], spub[32], cpub[32], K[32], h[32], pair_id[16], pk[32];
    bool peer_confirmed, local_answered, local_match, welcomed;
    uint32_t offer_out, accept_in;
    uint64_t rv_max_blob;
    // incoming transfer
    struct {
        bool active, discard;
        uint32_t req;
        TlinkSendBegin b;
        FILE* f;
        uint64_t got;
        double last_prog;
        char path[TLINK_PATH_MAX];
    } in;
    // outgoing transfer + the queue behind it
    struct {
        bool active;
        uint32_t req;
        TlinkSendBegin b;
        FILE* f;
        uint64_t sent;
        double last_prog;
    } outx;
    PendSend* pend;
    uint32_t pend_n;
    uint8_t* chunk;
} Conn;

static void conn_free(Conn* c) {
    if (!c) return;
    if (c->s != INVALID_SOCKET) {
        // No TIME_WAIT on the listening port (SO_EXCLUSIVEADDRUSE would refuse the next bind): the peer closed first, or
        // there is nothing left to say. An abortive close.
        struct linger lg = { 1, 0 };
        setsockopt(c->s, SOL_SOCKET, SO_LINGER, (const char*)&lg, sizeof lg);
        closesocket(c->s);
    }
    if (c->in.f) fclose(c->in.f);
    if (c->outx.f) fclose(c->outx.f);
    free(c->pay), free(c->msg), free(c->oq), free(c->pend), free(c->chunk);
    SecureZeroMemory(c, sizeof *c);
    free(c);
}

static bool oq_reserve(Conn* c, size_t extra) {
    size_t used = c->oq_tail - c->oq_head;
    if (c->oq_head == c->oq_tail) c->oq_head = c->oq_tail = 0;
    if (c->oq_head > 0 && (c->oq_head > (c->oq_cap >> 1) || c->oq_tail + extra > c->oq_cap)) {
        memmove(c->oq, c->oq + c->oq_head, used);
        c->oq_head = 0, c->oq_tail = used;
    }
    if (c->oq_tail + extra <= c->oq_cap) return true;
    size_t cap = c->oq_cap ? c->oq_cap : (size_t)1 << 16;
    while (cap < c->oq_tail + extra) cap *= 2;
    if (cap > OQ_MAX) return false;
    uint8_t* p = realloc(c->oq, cap);
    if (!p) return false;
    c->oq = p, c->oq_cap = cap;
    return true;
}
static bool enqueue(Conn* c, uint16_t type, uint16_t flags, uint32_t req, const void* payload, size_t n) {
    if (!oq_reserve(c, sizeof(TlinkFrame) + n)) return false;
    TlinkFrame f = tlink_frame_make(type, flags, req, (uint32_t)n);
    memcpy(c->oq + c->oq_tail, &f, sizeof f);
    c->oq_tail += sizeof f;
    if (n) memcpy(c->oq + c->oq_tail, payload, n), c->oq_tail += n;
    c->t_tx = now_s();
    return true;
}
// A control message, split into frames with MORE when it exceeds one frame.
static bool send_msg(Conn* c, uint16_t type, uint32_t req, const void* payload, size_t n) {
    const uint8_t* p = payload;
    if (n <= TLINK_MAX_FRAME) return enqueue(c, type, 0, req, p, n);
    if (!tlink_msg_may_continue(type) || n > TLINK_MAX_MESSAGE) return false;
    while (n) {
        size_t k = n > TLINK_MAX_FRAME ? TLINK_MAX_FRAME : n;
        if (!enqueue(c, type, k < n ? TLINK_FRAME_MORE : 0, req, p, k)) return false;
        p += k, n -= k;
    }
    return true;
}
static void send_error(Conn* c, TlinkErr code, bool fatal, const char* detail) {
    TlinkError e;
    tlink_error_make(&e, code, fatal, detail);
    enqueue(c, TLINK_MSG_ERROR, 0, 0, &e, sizeof e);
}
static void send_bye(Conn* c, uint32_t reason) {
    TlinkBye b = { reason, 0 };
    enqueue(c, TLINK_MSG_BYE, 0, 0, &b, sizeof b);
}
static void send_result(Conn* c, uint32_t req, TlinkErr code, const char* detail) {
    TlinkResult r;
    tlink_result_make(&r, code, code == TLINK_OK ? TLINK_SAME : TLINK_INCOMPATIBLE, NULL, detail);
    enqueue(c, TLINK_MSG_RESULT, 0, req, &r, sizeof r);
}
// A fatal error: ERROR (fatal) goes out, then the socket closes once it is flushed.
static void fail(Conn* c, TlinkErr code, const char* detail) {
    if (c->closing) return;
    if (!c->silent) send_error(c, code, true, detail);
    c->closing = true;
    c->close_at = now_s() + 1.0;
    c->end_code = (uint32_t)code;
}
static void fail_silent(Conn* c, TlinkErr code) {
    c->silent = true;
    fail(c, code, "");
    c->close_at = 0;
}

#define FAIL(c, code, msg) do { fail((c), (code), (msg)); return; } while (0)

static void abort_incoming(Conn* c, bool delete_part) {
    if (c->in.f) fclose(c->in.f), c->in.f = NULL;
    if (delete_part && c->in.path[0]) remove_file_u(c->in.path);
    c->in.path[0] = 0;
}
static void emit_req(uint32_t type, uint32_t request, uint32_t code) { ev_simple(type, request, code, true); }

// Every transfer waiting or running is over (the link ended, or CANCEL): the owners of the files hear of it.
static void cancel_outgoing(Conn* c, uint32_t id, bool notify_peer) {
    if (c->outx.active && (id == 0 || id == c->outx.req || id == c->outx.b.batch)) {
        if (c->outx.f) fclose(c->outx.f), c->outx.f = NULL;
        if (notify_peer) enqueue(c, TLINK_MSG_CANCEL, 0, c->outx.req, NULL, 0);
        c->outx.active = false;
        emit_req(TLNE_SEND_FAIL, c->outx.req, TLINK_ERR_CANCELLED);
    }
    uint32_t w = 0;
    for (uint32_t i = 0; i < c->pend_n; i++) {
        if (id == 0 || id == c->pend[i].req || id == c->pend[i].b.batch) emit_req(TLNE_SEND_FAIL, c->pend[i].req, TLINK_ERR_CANCELLED);
        else c->pend[w++] = c->pend[i];
    }
    c->pend_n = w;
}
static void cancel_incoming(Conn* c, uint32_t id, bool notify_peer) {
    if (c->in.active && (id == 0 || id == c->in.req)) {
        if (!c->in.discard) emit_req(TLNE_RECV_FAIL, c->in.req, TLINK_ERR_CANCELLED);
        if (notify_peer) enqueue(c, TLINK_MSG_CANCEL, 0, c->in.req, NULL, 0);
        abort_incoming(c, true);
        c->in.active = false;
    }
}

// ---- Handshake ----
static void emit_pairing(Conn* c) {
    TlinkNetEvent e;
    memset(&e, 0, sizeof e);
    e.type = TLNE_PAIRING;
    tlink_sas(c->K, (char*)e.small);
    e.small_len = 8;
    ev_push(&e, true);
}

static void go_open(Conn* c, bool new_pair) {
    TlinkWelcome w;
    memset(&w, 0, sizeof w);
    memcpy(w.pair_id, c->pair_id, 16);
    w.max_frame = TLINK_MAX_FRAME;
    w.accept_in = c->accept_in, w.offer_out = c->offer_out;
    w.flags = new_pair ? TLINK_WELCOME_NEW_PAIR : 0;
    tlink_random(&w.session, sizeof w.session);
    enqueue(c, TLINK_MSG_WELCOME, 0, 0, &w, sizeof w);
    c->stage = ST_OPEN, c->welcomed = true, c->t_rx = now_s();
    TlinkNetEvent e;
    memset(&e, 0, sizeof e);
    e.type = TLNE_WELCOME, e.code = new_pair ? 1u : 0u;
    TlinkNetPeer p;
    memset(&p, 0, sizeof p);
    p.app = c->hello.app, p.accept = c->hello.accept, p.flags = c->hello.flags, p.proto = c->proto;
    p.caps = c->caps, p.max_blob = c->hello.max_blob, p.offer_out = w.offer_out, p.accept_in = w.accept_in;
    memcpy(p.app_name, c->hello.app_name, sizeof p.app_name), memcpy(p.app_version, c->hello.app_version, sizeof p.app_version);
    memcpy(p.pair_id, c->pair_id, 16);
    memcpy(e.small, &p, sizeof p < sizeof e.small ? sizeof p : sizeof e.small);
    e.small_len = (uint32_t)(sizeof p < sizeof e.small ? sizeof p : sizeof e.small);
    ev_push(&e, true);
}

static void pair_try_finish(Conn* c) {
    if (c->stage != ST_PAIR || !c->peer_confirmed || !c->local_answered || !c->local_match) return;
    tlink_random_uuid(c->pair_id);
    uint8_t pk[32];
    tlink_pair_key(c->K, c->pair_id, pk);
    pair_add(c->pair_id, pk);
    SecureZeroMemory(pk, sizeof pk);
    SecureZeroMemory(c->K, sizeof c->K), SecureZeroMemory(c->spriv, sizeof c->spriv);
    go_open(c, true);
}

static void handle_hello(Conn* c, const uint8_t* pay, size_t n) {
    TlinkErr err;
    if (!tlink_hello_check(pay, n, &c->hello, &err)) FAIL(c, TLINK_ERR_PROTO, "bad HELLO");
    if (!tlink_negotiate(c->hello.proto_max, c->hello.proto_min, &c->proto, &err)) FAIL(c, TLINK_ERR_VERSION, "no common protocol version");
    if (is_locked()) {
        c->end_code = TLINK_ERR_AUTH_LOCKED;
        FAIL(c, TLINK_ERR_AUTH_LOCKED, "too many failed tries: wait a minute");
    }
    EnterCriticalSection(&G.lock);
    c->accept_in = G.set.accept_in;
    c->offer_out = G.set.offer_out & c->hello.accept;
    c->rv_max_blob = G.set.max_blob > TLINK_MAX_BLOB_HARD ? TLINK_MAX_BLOB_HARD : G.set.max_blob;
    int pi = -1;
    uint8_t zero[16] = { 0 };
    if (memcmp(c->hello.pair_id, zero, 16)) pi = pair_find_locked(c->hello.pair_id);
    if (pi >= 0) memcpy(c->pk, G.pairs[pi].key, 32), memcpy(c->pair_id, c->hello.pair_id, 16);
    LeaveCriticalSection(&G.lock);
    c->caps = c->hello.caps & SUPPORTED_CAPS;
    c->mode_new = pi < 0;
    TlinkChallenge ch;
    memset(&ch, 0, sizeof ch);
    ch.proto = c->proto, ch.auth_mode = c->mode_new ? TLINK_AUTH_PAIR_NEW : TLINK_AUTH_PAIR_KEY, ch.caps = c->caps;
    if (!tlink_random(c->sn, 32)) FAIL(c, TLINK_ERR_INTERNAL, "no randomness");
    memcpy(ch.server_nonce, c->sn, 32);
    ch.max_blob = c->rv_max_blob;
    if (G.host.project_name) set_text(ch.project, sizeof ch.project, G.host.project_name);
    set_text(ch.app_version, sizeof ch.app_version, "Rivora");
    if (c->mode_new) {
        tlink_x25519_keypair(c->spriv, c->spub);
        if (!tlink_pub_plausible(c->spub)) FAIL(c, TLINK_ERR_INTERNAL, "no randomness");
        memcpy(ch.server_pub, c->spub, 32);
    } else {
        tlink_server_mac(c->pk, c->hello.client_nonce, c->sn, c->pair_id, ch.server_mac); // the server proves itself FIRST
    }
    enqueue(c, TLINK_MSG_CHALLENGE, 0, 0, &ch, sizeof ch);
    c->stage = ST_AUTH;
    c->t_start = now_s();
}

static void handle_auth(Conn* c, const uint8_t* pay, size_t n) {
    TlinkAuth a;
    TlinkErr err;
    if (!tlink_auth_check(pay, n, &a, &err)) FAIL(c, TLINK_ERR_PROTO, "bad AUTH");
    if (!c->mode_new) {
        uint8_t want[32];
        tlink_client_mac(c->pk, c->hello.client_nonce, c->sn, c->pair_id, want);
        bool ok = tlink_mac_equal(want, a.mac);
        SecureZeroMemory(want, sizeof want);
        if (!ok) {
            note_fail(false);
            FAIL(c, TLINK_ERR_AUTH, "authentication failed");
        }
        SecureZeroMemory(c->pk, sizeof c->pk);
        go_open(c, false);
        return;
    }
    // A new pairing: the commitment first, then the shared secret and the 6 digits.
    uint8_t shared[32];
    if (!tlink_pub_plausible(a.client_pub) || !tlink_commitment_ok(c->hello.commit, a.client_pub, c->hello.client_nonce) ||
        !tlink_x25519_shared(c->spriv, a.client_pub, shared)) {
        note_fail(true);
        FAIL(c, TLINK_ERR_AUTH, "pairing refused");
    }
    memcpy(c->cpub, a.client_pub, 32);
    tlink_pair_derive(c->hello.client_nonce, c->sn, c->cpub, c->spub, shared, c->h, c->K);
    SecureZeroMemory(shared, sizeof shared);
    c->stage = ST_PAIR;
    c->pair_deadline = now_s() + G.times.pair;
    emit_pairing(c);
}

static void handle_confirm(Conn* c, const uint8_t* pay, size_t n) {
    if (n != sizeof(TlinkConfirm)) FAIL(c, TLINK_ERR_PROTO, "bad CONFIRM");
    uint8_t want[32];
    tlink_confirm_mac(c->K, c->h, false, want);
    bool ok = tlink_mac_equal(want, pay);
    if (!ok) {
        note_fail(true);
        FAIL(c, TLINK_ERR_AUTH, "wrong CONFIRM");
    }
    c->peer_confirmed = true;
    ev_simple(TLNE_PEER_CONFIRMED, 0, 0, true);
    pair_try_finish(c);
}

static void pair_answer(Conn* c, bool match) {
    if (c->stage != ST_PAIR || c->local_answered) return;
    c->local_answered = true, c->local_match = match;
    if (!match) {
        note_fail(true);
        FAIL(c, TLINK_ERR_AUTH, "the numbers differ");
    }
    uint8_t mac[32];
    tlink_confirm_mac(c->K, c->h, true, mac);
    enqueue(c, TLINK_MSG_CONFIRM, 0, 0, mac, 32);
    ev_simple(TLNE_LOCAL_CONFIRMED, 0, 0, true);
    pair_try_finish(c);
}

// ---- After WELCOME ----
static void emit_msg(Conn* c, uint16_t type, uint32_t request, const uint8_t* small, uint32_t small_len, void* buf, uint32_t len) {
    (void)c;
    TlinkNetEvent e;
    memset(&e, 0, sizeof e);
    e.type = TLNE_MSG, e.msg_type = type, e.request = request, e.buf = buf, e.len = len;
    if (small && small_len <= sizeof e.small) memcpy(e.small, small, small_len), e.small_len = small_len;
    ev_push(&e, true);
}

static void handle_send_begin(Conn* c, const uint8_t* pay, size_t n) {
    if (n != sizeof(TlinkSendBegin)) FAIL(c, TLINK_ERR_PROTO, "bad SEND_BEGIN");
    if (c->in.active && !c->in.discard) FAIL(c, TLINK_ERR_PROTO, "a transfer is already running");
    if (!c->fr.request || !(c->fr.request & 1u)) FAIL(c, TLINK_ERR_PROTO, "transfer ids of the Tlender are odd");
    abort_incoming(c, true);
    memcpy(&c->in.b, pay, sizeof c->in.b);
    c->in.b.name[TLINK_NAME_MAX - 1] = 0, c->in.b.ext[7] = 0;
    c->in.active = true, c->in.discard = true, c->in.req = c->fr.request, c->in.got = 0, c->in.last_prog = 0;
    TlinkErr e = TLINK_OK;
    if (!tlink_send_begin_check(&c->in.b, c->rv_max_blob, &e) || !(c->accept_in & TLINK_KIND_BIT(c->in.b.kind)))
        goto refused;
    char path[TLINK_PATH_MAX];
    tlink_net_part_path(c->in.req, path, sizeof path);
    mkdirs_for(path);
    c->in.f = fopen_u(path, L"wb");
    if (!c->in.f) {
        e = TLINK_ERR_IO;
        goto refused;
    }
    set_text(c->in.path, sizeof c->in.path, path);
    c->in.discard = false;
    return;
refused:
    if (e == TLINK_OK) e = TLINK_ERR_KIND_REFUSED; // the kind bit
    send_result(c, c->in.req, e, tlink_err_name(e));
    emit_req(TLNE_RECV_FAIL, c->in.req, e);
}

static void handle_send_data(Conn* c, const uint8_t* pay, size_t n) {
    if (!c->in.active || c->fr.request != c->in.req) FAIL(c, TLINK_ERR_PROTO, "SEND_DATA without SEND_BEGIN");
    if (c->in.discard) return;
    if (c->in.got + n > c->in.b.total) FAIL(c, TLINK_ERR_PROTO, "more bytes than SEND_BEGIN said");
    if (fwrite(pay, 1, n, c->in.f) != n) {
        send_result(c, c->in.req, TLINK_ERR_IO, "disk write failed");
        emit_req(TLNE_RECV_FAIL, c->in.req, TLINK_ERR_IO);
        abort_incoming(c, true);
        c->in.discard = true;
        return;
    }
    c->in.got += n;
    double t = now_s();
    if (t - c->in.last_prog >= 0.1) {
        c->in.last_prog = t;
        TlinkProgress p = { c->in.got, c->in.b.total, TLINK_STAGE_RECEIVING, 0 };
        enqueue(c, TLINK_MSG_PROGRESS, 0, c->in.req, &p, sizeof p);
        TlinkNetEvent e;
        memset(&e, 0, sizeof e);
        e.type = TLNE_XFER_PROGRESS, e.request = c->in.req, e.a = c->in.got, e.b = c->in.b.total, e.code = TLINK_DIR_RECEIVE;
        ev_push(&e, false);
    }
}

static void handle_send_end(Conn* c) {
    if (!c->in.active || c->fr.request != c->in.req) FAIL(c, TLINK_ERR_PROTO, "SEND_END without SEND_BEGIN");
    if (c->in.discard) {
        c->in.active = false;
        return;
    }
    if (c->in.f) fclose(c->in.f), c->in.f = NULL;
    c->in.active = false;
    TlinkErr e = TLINK_OK;
    uint8_t hash[32];
    if (c->in.got != c->in.b.total) e = TLINK_ERR_BAD_FORMAT;
    else if (!re_sha256_file(c->in.path, hash)) e = TLINK_ERR_IO;
    else if (!tlink_mac_equal(hash, c->in.b.blob_hash)) e = TLINK_ERR_HASH; // (the same constant-time compare of 32 bytes)
    if (e != TLINK_OK) {
        send_result(c, c->in.req, e, e == TLINK_ERR_HASH ? "blob_hash differs" : "size differs");
        remove_file_u(c->in.path);
        c->in.path[0] = 0;
        emit_req(TLNE_RECV_FAIL, c->in.req, e);
        return;
    }
    TlinkSendBegin* copy = xalloc(sizeof *copy);
    if (!copy) {
        send_result(c, c->in.req, TLINK_ERR_NO_MEMORY, "no memory");
        remove_file_u(c->in.path);
        c->in.path[0] = 0;
        return;
    }
    *copy = c->in.b;
    TlinkNetEvent ev;
    memset(&ev, 0, sizeof ev);
    ev.type = TLNE_RECV_DONE, ev.request = c->in.req, ev.buf = copy, ev.len = sizeof *copy;
    ev.a = c->in.got, ev.b = c->in.b.total;
    ev_push(&ev, true);
    c->in.path[0] = 0; // the file now belongs to whoever handles TLNE_RECV_DONE
}

static void file_closed(Conn* c) {
    cancel_incoming(c, 0, false);
    cancel_outgoing(c, 0, false);
    ev_simple(TLNE_FILE_CLOSED, 0, 0, true);
    c->bye_wait = now_s() + 2.0; // the BYE follows; if it does not, the link ends in 2 s
}

static void dispatch_open(Conn* c, const uint8_t* pay, size_t n) {
    const TlinkFrame* f = &c->fr;
    switch (f->type) {
    case TLINK_MSG_FILE_OPEN: {
        if (n != sizeof(TlinkFileOpen)) FAIL(c, TLINK_ERR_PROTO, "bad FILE_OPEN");
        TlinkFileOpen fo;
        memcpy(&fo, pay, sizeof fo);
        if (!tlink_name_valid(fo.file_name, sizeof fo.file_name) || fo.model_count > TLINK_MAX_MODELS) FAIL(c, TLINK_ERR_PROTO, "bad FILE_OPEN name");
        TlinkNetEvent e;
        memset(&e, 0, sizeof e);
        e.type = TLNE_FILE_OPEN, e.small_len = sizeof fo;
        memcpy(e.small, &fo, sizeof fo);
        ev_push(&e, true);
        break;
    }
    case TLINK_MSG_FILE_CLOSED: file_closed(c); break;
    case TLINK_MSG_LIST_REQ: emit_msg(c, f->type, f->request, NULL, 0, NULL, 0); break;
    case TLINK_MSG_CANCEL:
        cancel_incoming(c, f->request, false);
        cancel_outgoing(c, f->request, false);
        emit_msg(c, f->type, f->request, NULL, 0, NULL, 0);
        break;
    case TLINK_MSG_SEND_BEGIN: handle_send_begin(c, pay, n); break;
    case TLINK_MSG_SEND_DATA: handle_send_data(c, pay, n); break;
    case TLINK_MSG_SEND_END: handle_send_end(c); break;
    case TLINK_MSG_PROGRESS:
    case TLINK_MSG_RESULT:
        emit_msg(c, f->type, f->request, pay, (uint32_t)n, NULL, 0);
        break;
    case TLINK_MSG_ERROR: {
        TlinkError er;
        if (n != sizeof er) FAIL(c, TLINK_ERR_PROTO, "bad ERROR");
        memcpy(&er, pay, sizeof er);
        emit_msg(c, f->type, f->request, pay, (uint32_t)n, NULL, 0);
        if (er.fatal) {
            c->closing = true, c->close_at = now_s() + 0.2, c->end_code = er.code, c->silent = true;
        }
        break;
    }
    case TLINK_MSG_PING: enqueue(c, TLINK_MSG_PONG, 0, f->request, pay, n); break;
    case TLINK_MSG_PONG: break;
    case TLINK_MSG_BYE: {
        TlinkBye b = { 0, 0 };
        if (n == sizeof b) memcpy(&b, pay, sizeof b);
        c->peer_said_bye = true, c->bye_reason = b.reason + 1;
        c->closing = true, c->silent = true, c->close_at = now_s() + 0.2;
        break;
    }
    case TLINK_MSG_THUMB:
        if (!(c->caps & TLINK_CAP_THUMBS) || n < sizeof(TlinkThumbHead)) FAIL(c, TLINK_ERR_PROTO, "THUMB not negotiated");
        emit_msg(c, f->type, f->request, NULL, 0, memcpy(xalloc(n), pay, n), (uint32_t)n);
        break;
    default: fail(c, TLINK_ERR_PROTO, "unexpected message"); break;
    }
}

// A message that may span frames (LIST, CHANGED, PULL), reassembled up to TLINK_MAX_MESSAGE, then validated whole.
static void dispatch_variable(Conn* c, const uint8_t* pay, size_t n) {
    const TlinkFrame* f = &c->fr;
    if (c->msg_active && (f->type != c->msg_type || f->request != c->msg_req)) FAIL(c, TLINK_ERR_PROTO, "message interleaved");
    if (!c->msg_active) c->msg_active = true, c->msg_type = f->type, c->msg_req = f->request, c->msg_len = 0;
    if (c->msg_len + n > TLINK_MAX_MESSAGE) FAIL(c, TLINK_ERR_TOO_BIG, "message too big");
    if (c->msg_len + n > c->msg_cap) {
        size_t cap = c->msg_cap ? c->msg_cap : (size_t)1 << 16;
        while (cap < c->msg_len + n) cap *= 2;
        uint8_t* p = realloc(c->msg, cap);
        if (!p) FAIL(c, TLINK_ERR_NO_MEMORY, "no memory");
        c->msg = p, c->msg_cap = cap;
    }
    if (n) memcpy(c->msg + c->msg_len, pay, n);
    c->msg_len += n;
    if (f->flags & TLINK_FRAME_MORE) return;
    char why[128];
    bool ok = false;
    if (c->msg_type == TLINK_MSG_LIST || c->msg_type == TLINK_MSG_CHANGED) {
        TlinkListView v;
        ok = tlink_list_view(c->msg, c->msg_len, &v, why, sizeof why);
    } else {
        TlinkPullView v;
        ok = tlink_pull_view(c->msg, c->msg_len, &v, why, sizeof why);
    }
    c->msg_active = false;
    if (!ok) FAIL(c, TLINK_ERR_PROTO, why);
    uint8_t* buf = c->msg;
    uint32_t len = (uint32_t)c->msg_len;
    c->msg = NULL, c->msg_cap = c->msg_len = 0; // handed over (the net thread frees it when the main thread returns it)
    emit_msg(c, f->type, f->request, NULL, 0, buf, len);
}

static void on_frame(Conn* c, const uint8_t* pay) {
    const TlinkFrame* f = &c->fr;
    size_t n = f->size;
    if (f->flags & ~(uint16_t)TLINK_FRAME_MORE) FAIL(c, TLINK_ERR_PROTO, "unknown frame flags");
    if ((f->flags & TLINK_FRAME_MORE) && !tlink_msg_may_continue(f->type)) FAIL(c, TLINK_ERR_PROTO, "MORE on a single-frame message");
    switch (c->stage) {
    case ST_HELLO:
        if (f->type == TLINK_MSG_HELLO) handle_hello(c, pay, n);
        else fail(c, TLINK_ERR_PROTO, f->type == TLINK_MSG_AUTH ? "AUTH before CHALLENGE" : "HELLO expected");
        return;
    case ST_AUTH:
        if (f->type == TLINK_MSG_AUTH) handle_auth(c, pay, n);
        else if (f->type == TLINK_MSG_BYE || f->type == TLINK_MSG_ERROR) c->closing = true, c->silent = true, c->close_at = 0;
        else fail(c, TLINK_ERR_PROTO, "AUTH expected");
        return;
    case ST_PAIR:
        if (f->type == TLINK_MSG_CONFIRM) handle_confirm(c, pay, n);
        else if (f->type == TLINK_MSG_ERROR || f->type == TLINK_MSG_BYE) { // "They differ" on the Tlender's side
            note_fail(true);
            c->closing = true, c->silent = true, c->close_at = 0, c->end_code = TLINK_ERR_AUTH;
        } else fail(c, TLINK_ERR_PROTO, "CONFIRM expected");
        return;
    default: break;
    }
    if (f->type == TLINK_MSG_LIST || f->type == TLINK_MSG_CHANGED || f->type == TLINK_MSG_PULL) dispatch_variable(c, pay, n);
    else dispatch_open(c, pay, n);
}

// Reads what the socket has; false: the connection is over (closed by the peer or broken).
static bool conn_read(Conn* c) {
    for (int guard = 0; guard < 64; guard++) {
        if (c->closing) { // refusing: whatever comes is dropped
            char junk[512];
            int r = recv(c->s, junk, sizeof junk, 0);
            if (r == 0) return false;
            if (r < 0) return WSAGetLastError() == WSAEWOULDBLOCK;
            continue;
        }
        if (!c->have_hdr) {
            int r = recv(c->s, (char*)c->hdr + c->hdr_got, (int)(16 - c->hdr_got), 0);
            if (r == 0) return false;
            if (r < 0) return WSAGetLastError() == WSAEWOULDBLOCK;
            c->t_rx = now_s();
            c->hdr_got += (uint32_t)r;
            if (c->hdr_got < 16) continue;
            memcpy(&c->fr, c->hdr, 16);
            c->hdr_got = 0;
            TlinkErr e;
            bool first = c->stage == ST_HELLO;
            if (!tlink_frame_check(&c->fr, c->stage == ST_OPEN || c->stage == ST_PAIR ? TLINK_MAX_FRAME : 1024u, &e)) {
                if (first || c->fr.magic != TLINK_MAGIC) fail_silent(c, TLINK_ERR_PROTO); // a browser, a scanner: closed at once
                else fail(c, e, "bad frame header");
                continue;
            }
            if (!tlink_payload_size_ok(c->fr.type, c->fr.size)) {
                fail(c, TLINK_ERR_PROTO, "bad payload size");
                continue;
            }
            c->have_hdr = true, c->pay_got = 0;
            if (c->fr.size == 0) {
                c->have_hdr = false;
                on_frame(c, c->pay);
            }
            continue;
        }
        int r = recv(c->s, (char*)c->pay + c->pay_got, (int)(c->fr.size - c->pay_got), 0);
        if (r == 0) return false;
        if (r < 0) return WSAGetLastError() == WSAEWOULDBLOCK;
        c->t_rx = now_s();
        c->pay_got += (uint32_t)r;
        if (c->pay_got == c->fr.size) {
            c->have_hdr = false;
            on_frame(c, c->pay);
        }
    }
    return true;
}

static bool conn_write(Conn* c) {
    while (c->oq_head < c->oq_tail) {
        int want = (int)(c->oq_tail - c->oq_head > (1u << 20) ? (1u << 20) : c->oq_tail - c->oq_head);
        int r = send(c->s, (const char*)c->oq + c->oq_head, want, 0);
        if (r < 0) return WSAGetLastError() == WSAEWOULDBLOCK;
        if (r == 0) return true;
        c->oq_head += (size_t)r;
    }
    return true;
}

// ---- Outgoing blobs ----
static void start_next_send(Conn* c) {
    while (!c->outx.active && c->pend_n) {
        PendSend ps = c->pend[0];
        memmove(c->pend, c->pend + 1, (size_t)(c->pend_n - 1) * sizeof(PendSend));
        c->pend_n--;
        TlinkErr e = TLINK_OK;
        uint64_t sz = 0;
        if (!file_size_u(ps.path, &sz)) e = TLINK_ERR_NOT_FOUND;
        else if (sz != ps.b.total) e = TLINK_ERR_IO;
        else if (ps.b.total > c->hello.max_blob) e = TLINK_ERR_TOO_BIG;
        else if (!(c->offer_out & TLINK_KIND_BIT(ps.b.kind))) e = TLINK_ERR_KIND_REFUSED;
        else tlink_send_begin_check(&ps.b, c->hello.max_blob, &e);
        FILE* f = NULL;
        if (e == TLINK_OK && !(f = fopen_u(ps.path, L"rb"))) e = TLINK_ERR_IO;
        if (e != TLINK_OK) {
            emit_req(TLNE_SEND_FAIL, ps.req, e);
            continue;
        }
        c->outx.active = true, c->outx.req = ps.req, c->outx.b = ps.b, c->outx.f = f, c->outx.sent = 0, c->outx.last_prog = 0;
        enqueue(c, TLINK_MSG_SEND_BEGIN, 0, ps.req, &ps.b, sizeof ps.b);
    }
}

static void produce_out(Conn* c) {
    if (c->stage != ST_OPEN || c->closing) return;
    start_next_send(c);
    while (c->outx.active && c->oq_tail - c->oq_head < ((size_t)2 << 20)) {
        uint64_t left = c->outx.b.total - c->outx.sent;
        size_t k = left > OUT_FRAME ? OUT_FRAME : (size_t)left;
        if (k) {
            if (fread(c->chunk, 1, k, c->outx.f) != k) {
                fclose(c->outx.f), c->outx.f = NULL;
                enqueue(c, TLINK_MSG_CANCEL, 0, c->outx.req, NULL, 0);
                c->outx.active = false;
                emit_req(TLNE_SEND_FAIL, c->outx.req, TLINK_ERR_IO);
                start_next_send(c);
                continue;
            }
            enqueue(c, TLINK_MSG_SEND_DATA, 0, c->outx.req, c->chunk, k);
            c->outx.sent += k;
            double t = now_s();
            if (t - c->outx.last_prog >= 0.1) {
                c->outx.last_prog = t;
                TlinkNetEvent e;
                memset(&e, 0, sizeof e);
                e.type = TLNE_XFER_PROGRESS, e.request = c->outx.req, e.a = c->outx.sent, e.b = c->outx.b.total, e.code = TLINK_DIR_SEND;
                ev_push(&e, false);
            }
        }
        if (c->outx.sent >= c->outx.b.total) {
            enqueue(c, TLINK_MSG_SEND_END, 0, c->outx.req, NULL, 0);
            fclose(c->outx.f), c->outx.f = NULL;
            c->outx.active = false;
            emit_req(TLNE_SENT, c->outx.req, 0);
            start_next_send(c);
        }
    }
}

// ---- Commands from the main thread ----
static void apply_cmd(Conn* c, Cmd* m) {
    bool open = c && c->stage == ST_OPEN && !c->closing;
    switch (m->type) {
    case CMD_MSG:
        if (open) send_msg(c, m->msg, m->request, m->small, m->n);
        break;
    case CMD_MSG_OWNED:
        if (open) send_msg(c, m->msg, m->request, m->buf, m->n);
        free(m->buf);
        break;
    case CMD_SEND:
        if (!open) {
            emit_req(TLNE_SEND_FAIL, m->request, TLINK_ERR_FILE_CLOSED);
            break;
        }
        {
            PendSend* ps = &c->pend[c->pend_n++];
            memcpy(&ps->b, m->small, sizeof ps->b);
            memcpy(ps->path, m->path, sizeof ps->path);
            ps->req = m->request;
        }
        break;
    case CMD_CANCEL:
        if (open) {
            cancel_outgoing(c, m->request, true);
            cancel_incoming(c, m->request, true);
        }
        break;
    case CMD_BYE:
        if (open) {
            cancel_outgoing(c, 0, false);
            cancel_incoming(c, 0, false);
            send_bye(c, m->a);
            c->closing = true, c->silent = true, c->close_at = now_s() + 1.0, c->end_code = TLINK_OK;
        }
        break;
    case CMD_ANSWER:
        if (c) pair_answer(c, m->a != 0);
        break;
    default: break;
    }
}

static void drain_cmds(Conn* c) {
    for (;;) {
        Cmd m;
        bool got = false;
        EnterCriticalSection(&G.lock);
        if (G.out_head != G.out_tail) {
            const Cmd* h = &G.out[G.out_tail % RING_N];
            if (!(h->type == CMD_SEND && c && c->pend_n >= MAX_PEND)) { // a full queue: the rest waits in the ring (BUSY)
                m = *h;
                G.out_tail++;
                got = true;
            }
        }
        LeaveCriticalSection(&G.lock);
        if (!got) return;
        apply_cmd(c, &m);
    }
}

// ---------------------------------------------------------------------------------------------------------------------
// The network thread
// ---------------------------------------------------------------------------------------------------------------------
static Conn* conn_new(SOCKET s) {
    Conn* c = calloc(1, sizeof *c);
    if (!c) return NULL;
    c->s = s;
    c->pay = malloc(TLINK_MAX_FRAME);
    c->pend = calloc(MAX_PEND, sizeof(PendSend));
    c->chunk = malloc(OUT_FRAME);
    c->t_start = c->t_rx = c->t_tx = now_s();
    if (!c->pay || !c->pend || !c->chunk) {
        conn_free(c);
        return NULL;
    }
    return c;
}

static void conn_end(Conn* c) {
    cancel_incoming(c, 0, false);
    cancel_outgoing(c, 0, false);
    abort_incoming(c, true);
    TlinkNetEvent e;
    memset(&e, 0, sizeof e);
    e.type = TLNE_CLOSED, e.code = c->end_code, e.msg_type = c->bye_reason;
    ev_push(&e, true);
    conn_free(c);
}

static void timers(Conn* c) {
    double t = now_s();
    if (c->closing) return;
    if (c->stage == ST_HELLO || c->stage == ST_AUTH) {
        if (t - c->t_start > G.times.handshake) {
            c->silent = c->stage == ST_HELLO; // nothing valid ever came: no answer
            fail(c, TLINK_ERR_TIMEOUT, "handshake timeout");
            if (c->silent) c->close_at = 0;
        }
    } else if (c->stage == ST_PAIR) {
        if (t > c->pair_deadline) {
            note_fail(true);
            fail(c, TLINK_ERR_AUTH, "pairing not confirmed in time");
        }
    } else {
        if (c->bye_wait > 0 && t > c->bye_wait) {
            c->closing = true, c->silent = true, c->close_at = 0, c->end_code = TLINK_ERR_FILE_CLOSED;
            return;
        }
        if (t - c->t_rx > G.times.dead) {
            send_bye(c, TLINK_BYE_TIMEOUT);
            c->closing = true, c->silent = true, c->close_at = t + 0.5, c->end_code = TLINK_ERR_TIMEOUT;
        } else if (t - c->t_tx > G.times.ping) {
            TlinkPing p = { (uint64_t)(t * 1e6) };
            enqueue(c, TLINK_MSG_PING, 0, 0, &p, sizeof p);
        }
    }
}

static DWORD WINAPI net_thread(LPVOID arg) {
    (void)arg;
    Conn* c = NULL;
    for (;;) {
        free_queue_drain();
        drain_cmds(c);
        if (G.stop) break;
        fd_set rd, wr;
        FD_ZERO(&rd);
        FD_ZERO(&wr);
        FD_SET(G.lsock, &rd);
        if (c) {
            FD_SET(c->s, &rd);
            if (c->oq_head < c->oq_tail) FD_SET(c->s, &wr);
        }
        struct timeval tv = { 0, c && c->oq_head < c->oq_tail ? 1000 : 5000 };
        int sel = select(0, &rd, &wr, NULL, &tv);
        if (sel > 0 && FD_ISSET(G.lsock, &rd)) {
            struct sockaddr_in pa;
            int pl = sizeof pa;
            SOCKET ns = accept(G.lsock, (struct sockaddr*)&pa, &pl);
            if (ns != INVALID_SOCKET) {
                bool loop = pa.sin_addr.s_addr == htonl(INADDR_LOOPBACK);
                if (c || !loop) closesocket(ns); // one link at a time; only the loopback
                else {
                    u_long nb = 1;
                    BOOL nd = TRUE;
                    ioctlsocket(ns, FIONBIO, &nb);
                    setsockopt(ns, IPPROTO_TCP, TCP_NODELAY, (const char*)&nd, sizeof nd);
                    c = conn_new(ns);
                    if (!c) closesocket(ns);
                }
            }
        }
        if (c) {
            bool alive = true;
            if (sel > 0 && FD_ISSET(c->s, &rd)) alive = conn_read(c);
            timers(c);
            produce_out(c);
            if (alive && !conn_write(c)) alive = false;
            if (alive && c->closing && now_s() > c->close_at) alive = false; // (the peer's FIN ends it sooner)
            if (!alive) {
                conn_end(c);
                c = NULL;
            }
        }
    }
    if (c) { // the listener is going down: BYE(USER), flushed for a moment
        send_bye(c, TLINK_BYE_USER);
        double until = now_s() + 0.3;
        while (c->oq_head < c->oq_tail && now_s() < until && conn_write(c)) Sleep(1);
        while (now_s() < until) { // the peer reads the BYE and closes first
            char junk[256];
            int r = recv(c->s, junk, sizeof junk, 0);
            if (r == 0 || (r < 0 && WSAGetLastError() != WSAEWOULDBLOCK)) break;
            Sleep(1);
        }
        c->end_code = TLINK_OK;
        conn_end(c);
    }
    closesocket(G.lsock);
    G.lsock = INVALID_SOCKET;
    drain_cmds(NULL);
    free_queue_drain();
    return 0;
}

// ---------------------------------------------------------------------------------------------------------------------
// tlink.h's life API (main thread)
// ---------------------------------------------------------------------------------------------------------------------
static void status_message(const char* m) { set_text(G.st.message, sizeof G.st.message, m); }

bool tlink_init(const TlinkHost* host, const TlinkSettings* s) {
    if (G.inited) return true;
    memset(&G, 0, sizeof G);
    QueryPerformanceFrequency(&G.qpf);
    G.lsock = INVALID_SOCKET;
    InitializeCriticalSection(&G.lock);
    InitializeCriticalSection(&G.file_lock);
    G.locks_up = true;
    G.main_tid = GetCurrentThreadId();
    G.next_req = 0;
    if (host) G.host = *host;
    if (s) G.set = *s;
    else tlink_settings_default(&G.set);
    if (G.set.max_blob == 0) G.set.max_blob = TLINK_MAX_BLOB_DEFAULT;
    if (G.set.max_blob > TLINK_MAX_BLOB_HARD) G.set.max_blob = TLINK_MAX_BLOB_HARD;
    tlink_net_default_times(&G.times);
    G.in = calloc(RING_N, sizeof *G.in);
    G.out = calloc(RING_N, sizeof *G.out);
    G.freeq = calloc(RING_N, sizeof *G.freeq);
    uint32_t tmp;
    if (!G.in || !G.out || !G.freeq || !tlink_random(&tmp, 4)) {
        free(G.in), free(G.out), free(G.freeq);
        DeleteCriticalSection(&G.lock), DeleteCriticalSection(&G.file_lock);
        memset(&G, 0, sizeof G);
        return false;
    }
    snprintf(G.incoming_dir, sizeof G.incoming_dir, "%s/.tlink_incoming", host && host->content_disk ? host->content_disk : ".");
    pairs_path_resolve();
    pairs_load();
    G.inited = true;
    G.st.state = TLINK_OFF;
    if (!s_core_off) tlink_core_start(&G.host, &G.set);
    if (G.set.wait_at_start) tlink_listen(true);
    return true;
}

static void inbox_free_all(void) {
    EnterCriticalSection(&G.lock);
    while (G.in_tail != G.in_head) free(G.in[G.in_tail++ % RING_N].buf);
    while (G.free_tail != G.free_head) free(G.freeq[G.free_tail++ % RING_N]);
    LeaveCriticalSection(&G.lock);
}

bool tlink_listen(bool on) {
    if (!G.inited) return false;
    if (!on) {
        if (G.thread) {
            InterlockedExchange(&G.stop, 1);
            WaitForSingleObject(G.thread, 10000);
            CloseHandle(G.thread);
            G.thread = NULL;
        }
        EnterCriticalSection(&G.lock);
        G.out_head = G.out_tail = 0;
        LeaveCriticalSection(&G.lock);
        inbox_free_all();
        TlinkNetEvent gone; // (the core forgets the session)
        memset(&gone, 0, sizeof gone);
        gone.type = TLNE_CLOSED;
        tlink_core_event(&gone);
        G.listening = false, G.port = 0;
        memset(&G.st, 0, sizeof G.st);
        G.st.state = TLINK_OFF;
        return true;
    }
    if (G.thread) return true;
    if (!G.ws_up) {
        WSADATA wd;
        if (WSAStartup(MAKEWORD(2, 2), &wd)) {
            G.st.state = TLINK_FAILED, G.st.last_error = TLINK_ERR_IO;
            status_message("The network could not start");
            return false;
        }
        G.ws_up = true;
    }
    SOCKET s = socket(AF_INET, SOCK_STREAM, IPPROTO_TCP);
    bool ok = s != INVALID_SOCKET;
    struct sockaddr_in a;
    memset(&a, 0, sizeof a);
    a.sin_family = AF_INET;
    a.sin_addr.s_addr = htonl(INADDR_LOOPBACK); // the loopback ONLY, never 0.0.0.0
    a.sin_port = htons((u_short)G.set.port);
    if (ok) {
        BOOL ex = TRUE;
        setsockopt(s, SOL_SOCKET, SO_EXCLUSIVEADDRUSE, (const char*)&ex, sizeof ex); // nobody else shares the port with us
        ok = bind(s, (struct sockaddr*)&a, sizeof a) == 0 && listen(s, 2) == 0;
    }
    if (!ok) {
        if (s != INVALID_SOCKET) closesocket(s);
        memset(&G.st, 0, sizeof G.st);
        G.st.state = TLINK_FAILED, G.st.last_error = TLINK_ERR_IO;
        snprintf(G.st.message, sizeof G.st.message, "The port %u is in use by another program", G.set.port);
        return false;
    }
    int al = sizeof a;
    getsockname(s, (struct sockaddr*)&a, &al);
    G.port = ntohs(a.sin_port);
    u_long nb = 1;
    ioctlsocket(s, FIONBIO, &nb);
    G.lsock = s;
    G.stop = 0;
    G.out_head = G.out_tail = G.in_head = G.in_tail = 0;
    G.thread = CreateThread(NULL, 0, net_thread, NULL, 0, NULL);
    if (!G.thread) {
        closesocket(s), G.lsock = INVALID_SOCKET;
        G.st.state = TLINK_FAILED, G.st.last_error = TLINK_ERR_INTERNAL;
        status_message("The link thread could not start");
        return false;
    }
    G.listening = true;
    memset(&G.st, 0, sizeof G.st);
    G.st.state = TLINK_LISTENING;
    return true;
}

void tlink_shutdown(void) {
    if (!G.inited) return;
    tlink_core_stop();
    tlink_listen(false);
    SecureZeroMemory(G.pairs, sizeof G.pairs);
    free(G.in), free(G.out), free(G.freeq);
    if (G.ws_up) WSACleanup();
    DeleteCriticalSection(&G.lock), DeleteCriticalSection(&G.file_lock);
    memset(&G, 0, sizeof G);
}

void tlink_settings_set(const TlinkSettings* s) {
    if (!G.inited || !s) return;
    bool restart = G.listening && s->port != G.set.port;
    EnterCriticalSection(&G.lock);
    G.set = *s;
    if (G.set.max_blob == 0) G.set.max_blob = TLINK_MAX_BLOB_DEFAULT;
    if (G.set.max_blob > TLINK_MAX_BLOB_HARD) G.set.max_blob = TLINK_MAX_BLOB_HARD;
    LeaveCriticalSection(&G.lock);
    tlink_core_settings(&G.set);
    if (restart) tlink_listen(false), tlink_listen(true);
}

const TlinkStatus* tlink_status(void) { return &G.st; }

static void status_event(const TlinkNetEvent* e, double now) {
    TlinkStatus* st = &G.st;
    switch (e->type) {
    case TLNE_PAIRING:
        st->state = TLINK_PAIRING;
        memcpy(st->sas, e->small, 8), st->sas[7] = 0;
        st->pair_expires = now + G.times.pair;
        st->pair_confirmed_here = st->pair_confirmed_peer = false;
        status_message("Check that the Tlender shows the same number");
        if (G.host.show_window) G.host.show_window(G.host.user);
        break;
    case TLNE_PEER_CONFIRMED: st->pair_confirmed_peer = true; break;
    case TLNE_LOCAL_CONFIRMED: st->pair_confirmed_here = true; break;
    case TLNE_WELCOME: {
        memset(&G.peer, 0, sizeof G.peer);
        memcpy(&G.peer, e->small, e->small_len < sizeof G.peer ? e->small_len : sizeof G.peer);
        st->state = TLINK_LISTENING; // linked; CONNECTED comes with the FILE_OPEN
        st->sas[0] = 0, st->pair_confirmed_here = st->pair_confirmed_peer = false;
        set_text(st->peer_name, sizeof st->peer_name, G.peer.app_name);
        set_text(st->peer_version, sizeof st->peer_version, G.peer.app_version);
        st->file_name[0] = 0;
        status_message("Waiting for the file");
        break;
    }
    case TLNE_FILE_OPEN: {
        TlinkFileOpen fo;
        memcpy(&fo, e->small, sizeof fo);
        st->state = TLINK_CONNECTED, st->models = fo.model_count;
        set_text(st->file_name, sizeof st->file_name, fo.file_name);
        status_message("Connected");
        if (G.host.show_window) G.host.show_window(G.host.user);
        break;
    }
    case TLNE_FILE_CLOSED:
        st->state = TLINK_CLOSED, st->file_name[0] = 0, st->transfer = 0, G.closed_at = now;
        status_message("The file was closed in the Tlender");
        break;
    case TLNE_XFER_PROGRESS:
        if (st->state == TLINK_CONNECTED || st->state == TLINK_TRANSFERRING) st->state = TLINK_TRANSFERRING;
        st->transfer = e->request, st->transfer_done = e->a, st->transfer_total = e->b;
        st->transfer_stage = TLINK_STAGE_RECEIVING;
        break;
    case TLNE_RECV_DONE:
    case TLNE_RECV_FAIL:
    case TLNE_SENT:
    case TLNE_SEND_FAIL:
        if (st->state == TLINK_TRANSFERRING) st->state = TLINK_CONNECTED;
        st->transfer = 0;
        if (e->type == TLNE_RECV_FAIL || e->type == TLNE_SEND_FAIL) st->last_error = e->code;
        break;
    case TLNE_CLOSED:
        if (st->state != TLINK_CLOSED) status_message(e->code == TLINK_OK || e->msg_type ? "Connection closed" : "Connection lost");
        st->state = TLINK_CLOSED, st->last_error = e->code, st->transfer = 0, G.closed_at = now;
        st->sas[0] = 0, st->pair_confirmed_here = st->pair_confirmed_peer = false;
        if (e->code == TLINK_ERR_AUTH) status_message("Pairing refused");
        else if (e->code == TLINK_ERR_AUTH_LOCKED) status_message("Too many tries: wait a minute");
        break;
    case TLNE_LISTEN_FAIL: st->state = TLINK_FAILED, st->last_error = e->code; break;
    default: break;
    }
}

void tlink_frame(double now) {
    if (!G.inited) return;
    LARGE_INTEGER t0, t1;
    QueryPerformanceCounter(&t0);
    InterlockedExchange(&G.in_frame, 1);
    G.main_tid = GetCurrentThreadId();
    for (int i = 0; i < 32; i++) {
        TlinkNetEvent e;
        bool got = false;
        EnterCriticalSection(&G.lock);
        if (G.in_head != G.in_tail) {
            e = G.in[G.in_tail % RING_N];
            G.in_tail++;
            got = true;
        }
        LeaveCriticalSection(&G.lock);
        if (!got) break;
        if (e.type == TLNE_NONE) continue;
        status_event(&e, now);
        if (G.hook) G.hook(G.hook_user, &e);
        tlink_core_event(&e); // (may keep e.buf)
        if (e.buf) { // handed back: the network thread frees it (no free() in the frame)
            EnterCriticalSection(&G.lock);
            if (G.free_head - G.free_tail < RING_N) G.freeq[G.free_head++ % RING_N] = e.buf;
            LeaveCriticalSection(&G.lock);
        }
    }
    tlink_core_frame(now);
    if (G.st.state == TLINK_CLOSED && G.listening && now - G.closed_at >= 2.0) G.st.state = TLINK_LISTENING;
    InterlockedExchange(&G.in_frame, 0);
    QueryPerformanceCounter(&t1);
    double ms = (double)(t1.QuadPart - t0.QuadPart) * 1000.0 / (double)G.qpf.QuadPart;
    G.st.frame_ms_last = ms;
    if (ms > G.st.frame_ms_max) G.st.frame_ms_max = ms;
}

#else // not Windows: the link is PC (Windows) only for now; the API answers "off"

static TlinkStatus g_st;
bool tlink_init(const TlinkHost* h, const TlinkSettings* s) { (void)h, (void)s; return false; }
void tlink_shutdown(void) {}
void tlink_settings_set(const TlinkSettings* s) { (void)s; }
bool tlink_listen(bool on) { (void)on; return false; }
void tlink_pair_answer(bool m) { (void)m; }
void tlink_disconnect(void) {}
void tlink_forget_pairings(void) {}
void tlink_frame(double n) { (void)n; }
void tlink_cancel(uint32_t t) { (void)t; }
const TlinkStatus* tlink_status(void) { return &g_st; }
void tlink_settings_default(TlinkSettings* s) { memset(s, 0, sizeof *s); }
// (R3) what the core calls
void tlink_net_set_core(bool on) { (void)on; }
TlinkStatus* tlink_net_status_mut(void) { return &g_st; }
void tlink_net_part_path(uint32_t r, char* out, size_t cap) { (void)r; if (cap) out[0] = 0; }
uint32_t tlink_net_next_request(void) { return 0; }
const TlinkNetPeer* tlink_net_peer(void) { static const TlinkNetPeer p; return &p; }
bool tlink_net_post_msg(uint16_t t, uint32_t r, const void* p, size_t n) { (void)t, (void)r, (void)p, (void)n; return false; }
bool tlink_net_post_msg_owned(uint16_t t, uint32_t r, void* p, size_t n) { (void)t, (void)r, (void)p, (void)n; return false; }
bool tlink_net_send_batch(const TlinkSendBegin* b, const char* const* p, uint32_t n, uint32_t* batch, uint32_t* ids) { (void)b, (void)p, (void)n, (void)batch, (void)ids; return false; }
#endif
