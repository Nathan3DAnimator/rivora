// (2026-12-02, LINK Rivora <-> Tlender, stage R2) The link's network test (--tlink-test, ctest "tlink"): headless, no GPU,
// no window; the real listener on a free loopback port against the Tlender simulator (tlink_sim.c) in a thread of this
// process, the test itself playing the main thread (it calls tlink_frame and answers the hook like the editor will).
// Cases of notas-dev/link-tlender.md "Testes" 2-5, 13-16 and the frame's cost (17), network side only: the store, the
// staging and the export are R3-R4. Nothing secret is printed.
#include "tlink.h"
#include "tlink_net.h"
#include "tlink_proto.h"
#include "re_crypto.h"

#include <stdarg.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#ifdef _WIN32
#define WIN32_LEAN_AND_MEAN
#include <winsock2.h>
#include <windows.h>

static char* g_rep;
static size_t g_cap, g_len;
static int g_checks, g_fail;
static const char* g_case = "";

static void rep(const char* fmt, ...) {
    if (!g_rep || g_len + 2 >= g_cap) return;
    va_list ap;
    va_start(ap, fmt);
    int n = vsnprintf(g_rep + g_len, g_cap - g_len - 1, fmt, ap);
    va_end(ap);
    if (n > 0) g_len += (size_t)n < g_cap - g_len - 1 ? (size_t)n : g_cap - g_len - 1;
    g_rep[g_len++] = '\n', g_rep[g_len] = 0;
}
#define CHECK(c, ...) do { g_checks++; if (!(c)) { g_fail++; rep("FAIL [%s] %s:%d  %s", g_case, "tlink_test.c", __LINE__, #c); \
    rep("     " __VA_ARGS__); } } while (0)

// ---- What the hook (the editor's tlink_frame side) saw ----
typedef struct Obs {
    int pairing, peer_confirmed, local_confirmed, welcomes, new_welcomes, file_opens, file_closed, closed;
    char sas[8], file_name[128];
    uint32_t closed_code, closed_bye;
    int recv_done, recv_fail, sent, send_fail, msg_list, msg_pull, msg_result, msg_cancel, progress;
    uint32_t recv_fail_code, send_fail_code, recv_fail_req;
    uint32_t list_len, pull_req, pull_n;
    int sas_mismatch, part_ok, part_bad;
    uint64_t last_recv_bytes;
    uint32_t last_recv_req;
    // what to do
    int answer;            // PAIRING: 0 nothing, 1 "They match" (and the simulator's side clicks), 2 "They differ"
    bool auto_result;      // RECV_DONE: check the part file, answer RESULT OK
    bool auto_pull;        // PULL: answer with a batch of its items
    int send_on_open;      // FILE_OPEN: send that many items on our own
    uint32_t send_size;    // ... of that many bytes each
    uint32_t sent_ids[8];
} Obs;
static Obs T;
static char g_tmp[512];
static char g_files[64][600];
static int g_nfiles;

static void make_blob(const char* name, uint32_t bytes, uint32_t seed, TlinkSendBegin* b, char* path_out) {
    char path[600];
    snprintf(path, sizeof path, "%s/%s", g_tmp, name);
    uint8_t* d = malloc(bytes ? bytes : 1);
    uint32_t x = seed * 2654435761u + 99u;
    for (uint32_t i = 0; i < bytes; i++) x = x * 1664525u + 1013904223u, d[i] = (uint8_t)(x >> 24);
    FILE* f = fopen(path, "wb");
    if (f) fwrite(d, 1, bytes, f), fclose(f);
    memset(b, 0, sizeof *b);
    tlink_random_uuid(b->model);
    tlink_random_id64(&b->item_id);
    b->total = bytes;
    re_sha256(d, bytes, b->blob_hash);
    re_sha256("content", 7, b->content_hash);
    b->kind = TLINK_KIND_ANIMATION, b->format = TLINK_FMT_RASSET;
    snprintf(b->name, sizeof b->name, "%s", name);
    snprintf(b->ext, sizeof b->ext, "rasset");
    free(d);
    strcpy(path_out, path);
    if (g_nfiles < 64) strcpy(g_files[g_nfiles++], path);
}

static void send_items(uint32_t n, uint32_t bytes, uint32_t* batch) {
    TlinkSendBegin b[8];
    char paths[8][600];
    const char* pp[8];
    if (n > 8) n = 8;
    for (uint32_t i = 0; i < n; i++) {
        char nm[48];
        snprintf(nm, sizeof nm, "item_%u_%u.bin", (unsigned)GetTickCount(), i);
        make_blob(nm, bytes + i * 1000, i + 1, &b[i], paths[i]);
        pp[i] = paths[i];
    }
    uint32_t ids[8] = { 0 };
    if (!tlink_net_send_batch(b, pp, n, batch, ids)) {
        g_checks++, g_fail++;
        rep("FAIL [%s] tlink_net_send_batch refused", g_case);
    }
}

static void hook(void* user, const TlinkNetEvent* e) {
    (void)user;
    switch (e->type) {
    case TLNE_PAIRING:
        T.pairing++;
        memcpy(T.sas, e->small, 8);
        if (strcmp(tlink_status()->sas, T.sas) || strlen(T.sas) != 7 || T.sas[3] != ' ') T.sas_mismatch++;
        if (T.answer == 1) {
            if (strcmp(T.sas, tlink_sim_sas())) T.sas_mismatch++; // the two windows must show the same digits
            tlink_pair_answer(true);
            tlink_sim_go();
        } else if (T.answer == 2) tlink_pair_answer(false);
        break;
    case TLNE_PEER_CONFIRMED: T.peer_confirmed++; break;
    case TLNE_LOCAL_CONFIRMED: T.local_confirmed++; break;
    case TLNE_WELCOME:
        T.welcomes++;
        if (e->code) T.new_welcomes++;
        break;
    case TLNE_FILE_OPEN: {
        TlinkFileOpen fo;
        memcpy(&fo, e->small, sizeof fo);
        T.file_opens++;
        snprintf(T.file_name, sizeof T.file_name, "%s", fo.file_name);
        if (T.send_on_open) {
            uint32_t batch = 0;
            send_items((uint32_t)T.send_on_open, T.send_size, &batch);
        }
        break;
    }
    case TLNE_FILE_CLOSED: T.file_closed++; break;
    case TLNE_MSG:
        if (e->msg_type == TLINK_MSG_LIST) T.msg_list++, T.list_len = e->len;
        else if (e->msg_type == TLINK_MSG_PULL) {
            T.msg_pull++, T.pull_req = e->request;
            TlinkPullView v;
            char why[64];
            if (tlink_pull_view(e->buf, e->len, &v, why, sizeof why)) {
                T.pull_n = v.head->count;
                if (T.auto_pull) {
                    uint32_t batch = e->request; // the batch of a PULL is its request id
                    send_items(v.head->count, 100000, &batch);
                }
            }
        } else if (e->msg_type == TLINK_MSG_RESULT) T.msg_result++;
        else if (e->msg_type == TLINK_MSG_CANCEL) T.msg_cancel++;
        break;
    case TLNE_XFER_PROGRESS: T.progress++; break;
    case TLNE_RECV_DONE: {
        T.recv_done++;
        const TlinkSendBegin* b = e->buf;
        char part[600];
        tlink_net_part_path(e->request, part, sizeof part);
        T.last_recv_bytes = e->a, T.last_recv_req = e->request;
        if (e->a < (8u << 20)) { // (the network thread already checked blob_hash; this checks the bytes on disk, small ones only)
            uint8_t h[32];
            bool ok = re_sha256_file(part, h) && !memcmp(h, b->blob_hash, 32);
            T.part_ok += ok, T.part_bad += !ok;
            wchar_t w[600];
            if (MultiByteToWideChar(CP_UTF8, 0, part, -1, w, 600)) DeleteFileW(w); // (R3's worker stages it; here it is dropped)
        } else T.part_ok++; // a big one stays until the case is over: the frame's cost is measured without file work
        if (T.auto_result) {
            TlinkResult r;
            tlink_result_make(&r, TLINK_OK, TLINK_SAME, b->content_hash, "");
            tlink_net_post_msg(TLINK_MSG_RESULT, e->request, &r, sizeof r);
        }
        break;
    }
    case TLNE_RECV_FAIL: T.recv_fail++, T.recv_fail_code = e->code, T.recv_fail_req = e->request; break;
    case TLNE_SENT: T.sent++; break;
    case TLNE_SEND_FAIL: T.send_fail++, T.send_fail_code = e->code; break;
    case TLNE_CLOSED: T.closed++, T.closed_code = e->code, T.closed_bye = e->msg_type; break;
    default: break;
    }
}

// ---- Running a simulator script while playing the main thread ----
typedef struct SimJob {
    int port;
    const char* script;
    char* log;
    size_t cap;
    bool ok;
    volatile LONG done;
} SimJob;
static DWORD WINAPI sim_thread(LPVOID p) {
    SimJob* j = p;
    j->ok = tlink_sim_run(j->port, j->script, j->log, j->cap);
    InterlockedExchange(&j->done, 1);
    return 0;
}
static double now_s(void) {
    LARGE_INTEGER q, f;
    QueryPerformanceCounter(&q), QueryPerformanceFrequency(&f);
    return (double)q.QuadPart / (double)f.QuadPart;
}
static void pump(double secs) {
    double end = now_s() + secs;
    while (now_s() < end) {
        tlink_frame(now_s());
        Sleep(1);
    }
}
static bool pump_until(volatile int* what, int val, double secs) {
    double end = now_s() + secs;
    while (now_s() < end && *what < val) {
        tlink_frame(now_s());
        Sleep(1);
    }
    return *what >= val;
}
static char g_log[8192];
static bool run_sim(const char* script, double timeout) {
    SimJob j = { tlink_net_port(), script, g_log, sizeof g_log, false, 0 };
    g_log[0] = 0;
    HANDLE th = CreateThread(NULL, 0, sim_thread, &j, 0, NULL);
    double end = now_s() + timeout;
    while (!j.done && now_s() < end) {
        tlink_frame(now_s());
        Sleep(1);
    }
    bool finished = j.done != 0;
    if (!finished) { // a hung script: let it fail by itself (its reads time out)
        rep("FAIL [%s] the simulator did not finish in %.0f s", g_case, timeout);
        WaitForSingleObject(th, 20000);
    }
    CloseHandle(th);
    pump(0.15); // the last events
    return finished && j.ok;
}
#define RUN(script, secs) run_sim((script), (secs))
#define SIM_OK(script, secs) do { bool ok_ = RUN(script, secs); CHECK(ok_, "simulator log:\n%s", g_log); } while (0)
#define SIM_FAILS(script, secs, needle) do { bool ok_ = RUN(script, secs); CHECK(!ok_ && strstr(g_log, needle), "wanted a failure with '%s'; log:\n%s", needle, g_log); } while (0)

static void expect_closed_wait(int old_closed) {
    CHECK(pump_until(&T.closed, old_closed + 1, 5.0), "the connection's end never reached the main thread");
}

static void reset_obs(void) {
    Obs keep = T;
    memset(&T, 0, sizeof T);
    (void)keep;
}

static bool file_contains(const char* path, const void* needle, size_t n) {
    FILE* f = fopen(path, "rb");
    if (!f) return false;
    static uint8_t buf[16384];
    size_t len = fread(buf, 1, sizeof buf, f);
    fclose(f);
    for (size_t i = 0; i + n <= len; i++)
        if (!memcmp(buf + i, needle, n)) return true;
    return false;
}

static int free_port(void) {
    WSADATA wd;
    WSAStartup(MAKEWORD(2, 2), &wd);
    SOCKET s = socket(AF_INET, SOCK_STREAM, IPPROTO_TCP);
    struct sockaddr_in a;
    memset(&a, 0, sizeof a);
    a.sin_family = AF_INET, a.sin_addr.s_addr = htonl(INADDR_LOOPBACK);
    bind(s, (struct sockaddr*)&a, sizeof a);
    int al = sizeof a;
    getsockname(s, (struct sockaddr*)&a, &al);
    closesocket(s);
    return ntohs(a.sin_port);
}

typedef struct FakeJob {
    int port, mode;
    char log[512];
    bool ok;
} FakeJob;
static DWORD WINAPI fake_thread(LPVOID p) {
    FakeJob* j = p;
    j->ok = tlink_sim_fake_server(j->port, j->mode, j->log, sizeof j->log);
    return 0;
}

static volatile LONG g_frame_allocs_base;
static char g_pairs[600];
static TlinkHost g_host;
static bool setup(void) {
    TlinkSettings s;
    tlink_settings_default(&s);
    s.port = 0; // any free port
    memset(&g_host, 0, sizeof g_host);
    static char content[600];
    snprintf(content, sizeof content, "%s/Content", g_tmp);
    g_host.content_disk = content;
    g_host.project_name = "TlinkTest";
    g_host.pairs_disk = g_pairs;
    if (!tlink_init(&g_host, &s)) return false;
    tlink_net_set_hook(hook, NULL);
    return tlink_listen(true) && tlink_net_port() > 0;
}

bool tlink_test_run(const char* temp_project_disk, char* report, size_t cap) {
    g_rep = report, g_cap = cap, g_len = 0, g_checks = g_fail = 0;
    if (report && cap) report[0] = 0;
    snprintf(g_tmp, sizeof g_tmp, "%s/tlink_net_test", temp_project_disk && temp_project_disk[0] ? temp_project_disk : ".");
    for (char* p = g_tmp; *p; p++)
        if (*p == '\\') *p = '/';
    {
        wchar_t w[600];
        char t[600];
        snprintf(t, sizeof t, "%s", g_tmp);
        for (char* p = t + 1; *p; p++)
            if (*p == '/') {
                *p = 0;
                if (MultiByteToWideChar(CP_UTF8, 0, t, -1, w, 600) && wcslen(w) > 2) CreateDirectoryW(w, NULL);
                *p = '/';
            }
        if (MultiByteToWideChar(CP_UTF8, 0, t, -1, w, 600)) CreateDirectoryW(w, NULL);
    }
    snprintf(g_pairs, sizeof g_pairs, "%s/pairs.bin", g_tmp);
    {
        wchar_t w[600];
        if (MultiByteToWideChar(CP_UTF8, 0, g_pairs, -1, w, 600)) DeleteFileW(w); // a clean start: no kept pairing
    }
    tlink_sim_reset();
    memset(&T, 0, sizeof T);
    tlink_net_set_core(false); // (this test's hook answers the transfers itself: the core's cases are tlink_apply_test.c)

    g_case = "setup";
    CHECK(setup(), "the listener did not start");
    CHECK(tlink_status()->state == TLINK_LISTENING, "state %u", tlink_status()->state);
    CHECK(tlink_net_listens_on_loopback_only(), "the listener must be bound to 127.0.0.1 only");
    { // the contract's default limits
        TlinkNetTimes t;
        tlink_net_default_times(&t);
        CHECK(t.handshake == 10.0 && t.pair == 60.0 && t.lock == 60.0 && t.ping == 5.0 && t.dead == 20.0 && t.pair_fails == 5 && t.key_fails == 10, "limits");
    }
    TlinkNetTimes tm;
    tlink_net_default_times(&tm);
    tm.pair_fails = tm.key_fails = 100; // the lockout has its own case
    tlink_net_set_times(&tm);

    // 1. A new pairing: both windows show the same 6 digits; both confirm; the key is kept (DPAPI file); no numbers later.
    g_case = "pair_new";
    T.answer = 1;
    SIM_OK("connect; hello new slot=A; challenge expect=new; auth; wait; confirm; welcome new; file Tiger.tlend models=2; ping; bye; expect_close", 20);
    CHECK(T.pairing == 1 && T.sas_mismatch == 0, "digits '%s' mismatches %d", T.sas, T.sas_mismatch);
    CHECK(T.peer_confirmed == 1 && T.local_confirmed == 1, "confirms %d %d", T.peer_confirmed, T.local_confirmed);
    CHECK(T.new_welcomes == 1 && T.welcomes == 1, "welcomes %d new %d", T.welcomes, T.new_welcomes);
    CHECK(T.file_opens == 1 && !strcmp(T.file_name, "Tiger.tlend"), "file '%s'", T.file_name);
    CHECK(tlink_net_pair_count() == 1 && tlink_sim_pair_count() == 1, "pairs %u / %u", tlink_net_pair_count(), tlink_sim_pair_count());
    CHECK(tlink_net_peer()->app == TLINK_APP_SIM && !strcmp(tlink_net_peer()->app_name, "Tlender (simulator)"), "peer '%s'", tlink_net_peer()->app_name);
    {
        FILE* f = fopen(g_pairs, "rb");
        CHECK(f != NULL, "the pairs file was not written");
        if (f) fclose(f);
        CHECK(!file_contains(g_pairs, "TLPAIRS", 7) && !file_contains(g_pairs, tlink_net_peer()->pair_id, 16), "the pairs file is readable (not DPAPI-encrypted)");
    }
    expect_closed_wait(0);
    CHECK(T.closed_code == TLINK_OK, "closed with %u", T.closed_code);
    CHECK(tlink_status()->state == TLINK_CLOSED, "state %u", tlink_status()->state);

    // 2. Known pairing: the 256-bit key, no numbers; the server proved itself first (the simulator checks it).
    g_case = "reconnect_key";
    reset_obs();
    SIM_OK("connect; hello key slot=A; challenge expect=key; auth; welcome; file Tiger.tlend; ping; file_closed; expect_close", 20);
    CHECK(T.pairing == 0 && T.welcomes == 1 && T.new_welcomes == 0, "pairing %d welcomes %d new %d", T.pairing, T.welcomes, T.new_welcomes);
    CHECK(T.file_opens == 1 && T.file_closed == 1, "opens %d closed %d", T.file_opens, T.file_closed);
    pump(0.2);
    CHECK(tlink_status()->state == TLINK_CLOSED, "state %u", tlink_status()->state);
    pump(2.1);
    CHECK(tlink_status()->state == TLINK_LISTENING, "back to LISTENING after 2 s: state %u", tlink_status()->state);

    // 2b. Persistence: the module restarts and still knows the pairing (the file was read back through DPAPI).
    g_case = "pair_persists";
    tlink_shutdown();
    CHECK(setup(), "restart");
    tlink_net_set_times(&tm);
    reset_obs();
    CHECK(tlink_net_pair_count() == 1, "pairs after restart: %u", tlink_net_pair_count());
    SIM_OK("connect; hello key slot=A; challenge expect=key; auth; welcome; file Again.tlend; bye; expect_close", 20);
    CHECK(T.pairing == 0 && T.welcomes == 1 && T.new_welcomes == 0 && !strcmp(T.file_name, "Again.tlend"), "pairing %d welcomes %d", T.pairing, T.welcomes);

    // 3. The wrong pair key (a wrong token): ERROR AUTH, closed.
    g_case = "wrong_key";
    reset_obs();
    SIM_OK("connect; hello key slot=A badkey; challenge expect=key; auth; expect_error AUTH; expect_close", 20);
    CHECK(T.welcomes == 0, "welcomed with a wrong key");

    // 4. The person says "They differ" here: ERROR AUTH, nothing kept.
    g_case = "pair_differ_here";
    reset_obs();
    T.answer = 2;
    SIM_OK("connect; hello new slot=B; challenge expect=new; auth; expect_error AUTH; expect_close", 20);
    CHECK(T.pairing == 1 && T.welcomes == 0 && tlink_net_pair_count() == 1 && tlink_sim_pair_count() == 1, "pairs %u / %u", tlink_net_pair_count(), tlink_sim_pair_count());

    // 5. ... or on the Tlender's side.
    g_case = "pair_differ_there";
    reset_obs();
    T.answer = 0;
    SIM_OK("connect; hello new slot=B; challenge expect=new; auth; differ", 20);
    CHECK(pump_until(&T.closed, 1, 5.0) && T.closed_code == TLINK_ERR_AUTH, "closed %d code %u", T.closed, T.closed_code);
    CHECK(tlink_net_pair_count() == 1, "pairs %u", tlink_net_pair_count());

    // 6. A commitment that does not match the public key AUTH reveals; 7. a low-order point and an all-zero key.
    g_case = "pair_bad_commit";
    reset_obs();
    SIM_OK("connect; hello new slot=B badcommit; challenge expect=new; auth; expect_error AUTH; expect_close", 20);
    CHECK(T.pairing == 0 && T.welcomes == 0, "pairing %d", T.pairing);
    g_case = "pair_low_order";
    reset_obs();
    SIM_OK("connect; hello new slot=B lowpoint; challenge expect=new; auth; expect_error AUTH; expect_close", 20);
    CHECK(T.pairing == 0 && T.welcomes == 0, "pairing %d", T.pairing);
    g_case = "pair_zero_key";
    reset_obs();
    SIM_OK("connect; hello new slot=B zeropub; challenge expect=new; auth; expect_error AUTH; expect_close", 20);
    CHECK(T.pairing == 0 && T.welcomes == 0, "pairing %d", T.pairing);

    // 8. 60 s without both confirms (shortened): ERROR AUTH.
    g_case = "pair_timeout";
    reset_obs();
    T.answer = 0;
    TlinkNetTimes t2 = tm;
    t2.pair = 0.8;
    tlink_net_set_times(&t2);
    SIM_OK("connect; hello new slot=B; challenge expect=new; auth; expect_error AUTH; expect_close", 20);
    CHECK(T.pairing == 1 && T.welcomes == 0, "pairing %d welcomes %d", T.pairing, T.welcomes);
    tlink_net_set_times(&tm);

    // 9. AUTH before the CHALLENGE, and a second AUTH: PROTO.
    g_case = "auth_early";
    reset_obs();
    SIM_OK("connect; auth_early; expect_error PROTO; expect_close", 20);
    g_case = "auth_twice";
    reset_obs();
    SIM_OK("connect; hello new slot=B; challenge expect=new; auth; auth; expect_error PROTO; expect_close", 20);

    // 10. A browser's request (not a HELLO): closed at once, with no answer at all.
    g_case = "http_refused";
    reset_obs();
    SIM_OK("connect; raw GET / HTTP/1.1\\r\\nHost: 127.0.0.1\\r\\n\\r\\n; expect_silent_close", 20);
    g_case = "garbage_refused";
    reset_obs();
    SIM_OK("connect; raw 0123456789abcdef0123456789abcdef; expect_silent_close", 20);

    // 11. The fake server (the port squatter): the client must not send AUTH to a server that did not prove itself first.
    g_case = "fake_server_key";
    {
        FakeJob fj = { free_port(), 0, "", false };
        HANDLE th = CreateThread(NULL, 0, fake_thread, &fj, 0, NULL);
        char log[2048];
        bool ok = tlink_sim_run(fj.port, "connect; hello key slot=A; challenge", log, sizeof log);
        WaitForSingleObject(th, 20000);
        CloseHandle(th);
        CHECK(!ok && strstr(log, "server_mac wrong"), "client log:\n%s", log);
        CHECK(fj.ok, "fake server log: %s", fj.log);
    }
    g_case = "fake_server_new";
    {
        FakeJob fj = { free_port(), 1, "", false };
        HANDLE th = CreateThread(NULL, 0, fake_thread, &fj, 0, NULL);
        char log[2048];
        bool ok = tlink_sim_run(fj.port, "connect; hello new slot=C; challenge expect=new; auth", log, sizeof log);
        WaitForSingleObject(th, 20000);
        CloseHandle(th);
        CHECK(ok && fj.ok, "client log:\n%s\nfake: %s", log, fj.log);
        char fake_sas[8] = "";
        const char* p = strstr(fj.log, "fake sas ");
        if (p) memcpy(fake_sas, p + 9, 7);
        // The same person pairing with the REAL Rivora gets other digits than the squatter's: the comparison catches it.
        reset_obs();
        T.answer = 1;
        SIM_OK("connect; hello new slot=C; challenge expect=new; auth; wait; confirm; welcome new; bye; expect_close", 20);
        CHECK(T.pairing == 1 && T.sas_mismatch == 0, "digits");
        CHECK(fake_sas[0] && strcmp(fake_sas, T.sas) != 0, "squatter '%s' and the Rivora '%s' show the same digits", fake_sas, T.sas);
    }
    expect_closed_wait(0); // (the real pairing's connection, counted since reset_obs)

    // 12. The lockout: 3 failed keyed auths (shortened from 10) refuse everything for a while, then it works again.
    g_case = "lockout";
    reset_obs();
    TlinkNetTimes t3 = tm;
    t3.key_fails = 3, t3.lock = 1.5;
    tlink_net_set_times(&t3);
    for (int i = 0; i < 3; i++) SIM_OK("connect; hello key slot=A badkey; challenge expect=key; auth; expect_error AUTH; expect_close", 20);
    SIM_OK("connect; hello key slot=A; expect_error AUTH_LOCKED; expect_close", 20);
    pump(1.7);
    SIM_OK("connect; hello key slot=A; challenge expect=key; auth; welcome; file Back.tlend; bye; expect_close", 20);
    CHECK(T.welcomes == 1 && !strcmp(T.file_name, "Back.tlend"), "welcomes %d", T.welcomes);
    {   // five failed pairings (the default) lock too: 3 here, then refused
        TlinkNetTimes t4 = tm;
        t4.pair_fails = 3, t4.lock = 1.0;
        tlink_net_set_times(&t4);
        for (int i = 0; i < 3; i++) SIM_OK("connect; hello new slot=B badcommit; challenge expect=new; auth; expect_error AUTH; expect_close", 20);
        SIM_OK("connect; hello new slot=B; expect_error AUTH_LOCKED; expect_close", 20);
        pump(1.2);
    }
    tlink_net_set_times(&tm);

    // 13. max_blob: a blob above the Rivora's limit is refused (RESULT TOO_BIG, nothing on disk); one inside the limit
    // arrives whole and checked; and the Rivora never starts an item above the Tlender's limit.
    g_case = "max_blob_in";
    reset_obs();
    {
        TlinkSettings s = *tlink_settings();
        s.max_blob = 2u << 20;
        tlink_settings_set(&s);
    }
    T.auto_result = true;
    SIM_OK("connect; hello key slot=A; challenge; auth; welcome; file T.tlend; send_blob bytes=3145728 seed=3; expect_result TOO_BIG; "
           "send_blob bytes=1048576 seed=4; expect_result OK; send_blob bytes=100 hashbad; expect_result HASH; ping; bye; expect_close", 30);
    CHECK(T.recv_fail >= 2 && T.recv_done == 1 && T.part_ok == 1 && T.part_bad == 0, "fails %d done %d part_ok %d bad %d", T.recv_fail, T.recv_done, T.part_ok, T.part_bad);
    {
        char part[600];
        tlink_net_part_path(1, part, sizeof part);
        FILE* f = fopen(part, "rb");
        CHECK(f == NULL, "the refused blob left a .part");
        if (f) fclose(f);
    }
    g_case = "max_blob_out";
    reset_obs();
    T.send_on_open = 1, T.send_size = 2u << 20;
    SIM_OK("connect; hello key slot=A maxblob=1048576; challenge; auth; welcome; file T.tlend; sleep 700; bye; expect_close", 30);
    CHECK(T.send_fail == 1 && T.send_fail_code == TLINK_ERR_TOO_BIG && T.sent == 0, "send_fail %d code %u sent %d", T.send_fail, T.send_fail_code, T.sent);
    {
        TlinkSettings s = *tlink_settings();
        s.max_blob = TLINK_MAX_BLOB_DEFAULT;
        tlink_settings_set(&s);
    }

    // 14. Batches: an unasked send of 3 items, and a PULL of 3: one batch id, SEND_LAST only on the last.
    g_case = "batch_unasked";
    reset_obs();
    T.send_on_open = 3, T.send_size = 200000;
    SIM_OK("connect; hello key slot=A; challenge; auth; welcome; file T.tlend; recv_blobs n=3; sleep 100; bye; expect_close", 30);
    CHECK(T.sent == 3 && T.send_fail == 0 && T.msg_result == 3, "sent %d fail %d results %d", T.sent, T.send_fail, T.msg_result);
    g_case = "batch_pull";
    reset_obs();
    T.auto_pull = true;
    SIM_OK("connect; hello key slot=A; challenge; auth; welcome; file T.tlend; pull n=3; recv_blobs n=3; sleep 100; bye; expect_close", 30);
    CHECK(T.msg_pull == 1 && T.pull_n == 3 && T.sent == 3 && T.msg_result == 3, "pull %d n %u sent %d results %d", T.msg_pull, T.pull_n, T.sent, T.msg_result);

    // 15. A long LIST (several frames with MORE) arrives whole and validated; pings and pongs.
    g_case = "list_reassembly";
    reset_obs();
    SIM_OK("connect; hello key slot=A; challenge; auth; welcome; file T.tlend; list items=20000; ping; bye; expect_close", 30);
    CHECK(T.msg_list == 1 && T.list_len > (uint32_t)(1 << 20), "lists %d len %u", T.msg_list, T.list_len);

    // 16. Closing the file in the middle of a transfer: cancelled, the .part removed, back to waiting; another file and
    // Connect again = a new handshake without numbers.
    g_case = "close_midway";
    reset_obs();
    T.auto_result = true;
    SIM_OK("connect; hello key slot=A; challenge; auth; welcome; file T.tlend; send_blob bytes=3145728 half; sleep 300; file_closed; expect_close", 30);
    CHECK(T.file_closed == 1 && T.recv_fail == 1 && T.recv_fail_code == TLINK_ERR_CANCELLED, "closed %d fail %d code %u", T.file_closed, T.recv_fail, T.recv_fail_code);
    {
        char part[600];
        tlink_net_part_path(T.recv_fail_req, part, sizeof part);
        FILE* f = fopen(part, "rb");
        CHECK(f == NULL, "the cancelled transfer left its .part");
        if (f) fclose(f);
    }
    pump(0.3);
    CHECK(tlink_status()->state == TLINK_CLOSED, "state %u", tlink_status()->state);
    g_case = "reopen";
    reset_obs();
    SIM_OK("connect; hello key slot=A; challenge expect=key; auth; welcome; file Other.tlend; ping; bye; expect_close", 30);
    CHECK(T.pairing == 0 && T.file_opens == 1 && !strcmp(T.file_name, "Other.tlend"), "pairing %d file '%s'", T.pairing, T.file_name);

    // 17. PING when idle; 20 s without a frame (shortened) = dead link: BYE(TIMEOUT).
    g_case = "ping_dead";
    reset_obs();
    TlinkNetTimes t5 = tm;
    t5.ping = 0.3, t5.dead = 1.2;
    tlink_net_set_times(&t5);
    SIM_OK("connect; hello key slot=A; challenge; auth; welcome; file T.tlend; expect_ping ms=2000; nopong; expect_bye reason=4; expect_close", 30);
    CHECK(pump_until(&T.closed, 1, 3.0) && T.closed_code == TLINK_ERR_TIMEOUT, "closed %d code %u", T.closed, T.closed_code);
    tlink_net_set_times(&tm);

    // 18. A pairing the Rivora forgot: the Tlender's key-mode HELLO gets a PAIR_NEW challenge (numbers again).
    g_case = "forgotten_pairing";
    reset_obs();
    tlink_forget_pairings();
    CHECK(tlink_net_pair_count() == 0, "pairs %u", tlink_net_pair_count());
    T.answer = 1;
    SIM_OK("connect; hello key slot=A; challenge expect=new; auth; wait; confirm; welcome new; bye; expect_close", 30);
    CHECK(T.pairing == 1 && T.new_welcomes == 1 && tlink_net_pair_count() == 1, "pairing %d new %d", T.pairing, T.new_welcomes);

    // 19. The frame's cost on a big transfer (64 MB streamed to disk): no allocation in tlink_frame, the time measured.
    g_case = "frame_cost";
    reset_obs();
    T.auto_result = true;
    {
        ((TlinkStatus*)tlink_status())->frame_ms_max = 0.0; // (the test's own hook work before this case is not the frame's)
        InterlockedExchange(&g_frame_allocs_base, (LONG)tlink_net_frame_allocs());
        SIM_OK("connect; hello key slot=A; challenge; auth; welcome; file Big.tlend; send_blob bytes=67108864 seed=9; expect_result OK; bye; expect_close", 120);
        CHECK(T.recv_done == 1 && T.part_ok == 1 && T.last_recv_bytes == 67108864ull, "done %d part_ok %d bytes %llu", T.recv_done, T.part_ok, (unsigned long long)T.last_recv_bytes);
        const TlinkStatus* st = tlink_status();
        rep("  frame cost: last %.4f ms, max %.4f ms (%u progress events, %u allocations in frames)", st->frame_ms_last, st->frame_ms_max,
            (unsigned)T.progress, (unsigned)tlink_net_frame_allocs());
        CHECK(tlink_net_frame_allocs() == 0, "tlink_frame allocated %u times", (unsigned)tlink_net_frame_allocs());
        {
            char part[600];
            wchar_t w[600];
            tlink_net_part_path(T.last_recv_req, part, sizeof part);
            if (MultiByteToWideChar(CP_UTF8, 0, part, -1, w, 600)) DeleteFileW(w);
        }
        CHECK(st->frame_ms_max <= 2.0, "tlink_frame took %.3f ms (budget 0.2 ms; 2 ms is the test's ceiling against a loaded PC)", st->frame_ms_max);
    }

    g_case = "shutdown";
    tlink_shutdown();
    tlink_net_set_core(true);
    for (int i = 0; i < g_nfiles; i++) {
        wchar_t w[700];
        if (MultiByteToWideChar(CP_UTF8, 0, g_files[i], -1, w, 700)) DeleteFileW(w);
    }
    rep("tlink: %d checks, %d failed", g_checks, g_fail);
    return g_fail == 0;
}

#else
bool tlink_test_run(const char* temp_project_disk, char* report, size_t cap) {
    (void)temp_project_disk;
    if (report && cap) snprintf(report, cap, "tlink: Windows only\n");
    return true;
}
#endif
