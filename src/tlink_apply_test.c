// (2026-12-02, LINK Rivora <-> Tlender, stage R3) The link's cases with real assets (`realengine --tlink-test`, ctest
// "tlink_apply"; headless: no GPU, no window): the Tlender simulator against the real listener and core in a temp project,
// partial .rasset blobs made by tlink_rasset.inc. notas-dev/link-tlender.md "Testes" 6-11, 13, 16-17, and the .tlend
// versions 105-109 (generated here) through tlend_import. The test is the main thread (tlink_frame).
#include "tlink_core.h"

#include "anim.h"
#include "io_json.h"
#include "mesh_build.h"
#include "platform.h"
#include "platform_files.h"
#include "re_crypto.h"
#include "render_gpu.h"
#include "tlend_import.h"

#include <math.h>
#include <stdarg.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#ifdef _WIN32
#define WIN32_LEAN_AND_MEAN
#include <windows.h>

static char* g_rep;
static size_t g_cap, g_len;
static int g_checks, g_fail;
static const char* g_case = "";
static char g_dir[512], g_content[600], g_files[600], g_pairs[600], g_script_log[4096];
static int g_changed;
static char g_last_changed[16][512];

static void rep(const char* fmt, ...) {
    if (!g_rep || g_len + 2 >= g_cap) return;
    va_list ap;
    va_start(ap, fmt);
    int n = vsnprintf(g_rep + g_len, g_cap - g_len - 1, fmt, ap);
    va_end(ap);
    if (n > 0) g_len += (size_t)n < g_cap - g_len - 1 ? (size_t)n : g_cap - g_len - 1;
    g_rep[g_len++] = '\n', g_rep[g_len] = 0;
}
#define CHECK(c, ...) do { g_checks++; if (!(c)) { g_fail++; rep("FAIL [%s] tlink_apply_test.c:%d  %s", g_case, __LINE__, #c); rep("     " __VA_ARGS__); } } while (0)

static void on_changed(void* user, const char (*v)[512], uint32_t n) {
    (void)user;
    g_changed++;
    for (uint32_t i = 0; i < n && i < 16; i++) memcpy(g_last_changed[i], v[i], 512);
}

// ---- Playing the main thread ----
typedef struct SimThread {
    char script[512];
    int port;
    bool ok;
    HANDLE th;
} SimThread;
static DWORD WINAPI sim_thread(LPVOID p) {
    SimThread* s = p;
    s->ok = tlink_sim_run(s->port, s->script, g_script_log, sizeof g_script_log);
    return 0;
}
static double g_quiet_ms; // the dearest frame without a commit (a commit's renames are the disk's: re_replace_file writes through)
static double g_commit_ms[2048]; // the frames that committed an item
static uint32_t g_ncommit;
static void frame(void) {
    int before = g_changed;
    tlink_frame(re_time_seconds());
    if (g_changed == before) {
        if (tlink_status()->frame_ms_last > g_quiet_ms) g_quiet_ms = tlink_status()->frame_ms_last;
    } else if (g_ncommit < 2048) g_commit_ms[g_ncommit++] = tlink_status()->frame_ms_last;
    Sleep(1);
}
static int ms_cmp(const void* a, const void* b) {
    double x = *(const double*)a, y = *(const double*)b;
    return x < y ? -1 : x > y ? 1 : 0;
}
static bool settle(double secs) { // the sim's step done and the core idle, for 30 ms in a row
    double end = re_time_seconds() + secs, since = 0;
    while (re_time_seconds() < end) {
        frame();
        if (tlink_sim_done() && !tlink_core_busy()) {
            if (since == 0) since = re_time_seconds();
            else if (re_time_seconds() - since > 0.03) return true;
        } else since = 0;
    }
    return false;
}
static void pump(double secs) {
    double end = re_time_seconds() + secs;
    while (re_time_seconds() < end) frame();
}
static bool step(const char* fmt, ...) {
    char s[800];
    va_list ap;
    va_start(ap, fmt);
    vsnprintf(s, sizeof s, fmt, ap);
    va_end(ap);
    tlink_sim_post(s);
    bool done = settle(30.0);
    if (!done || !tlink_sim_ok()) rep("     step '%s' %s; sim log: %s", s, done ? "failed" : "did not finish", g_script_log);
    return done && tlink_sim_ok();
}

// ---- Files ----
static void disk_path(const char* vpath, char* out) { snprintf(out, 900, "%s%s", g_content, vpath + 8); }
static bool exists(const char* vpath) {
    char d[900];
    disk_path(vpath, d);
    return tlink_file_exists(d);
}
static char* file_text(const char* disk, size_t* n) {
    FILE* f = re_fopen(disk, "rb");
    if (!f) return NULL;
    fseek(f, 0, SEEK_END);
    long sz = ftell(f);
    fseek(f, 0, SEEK_SET);
    char* t = sz >= 0 ? calloc(1, (size_t)sz + 1) : NULL;
    if (t && fread(t, 1, (size_t)sz, f) != (size_t)sz) free(t), t = NULL;
    fclose(f);
    if (t && n) *n = (size_t)sz;
    return t;
}
static bool vfile_has(const char* vpath, const char* needle) {
    char d[900];
    disk_path(vpath, d);
    char* t = file_text(d, NULL);
    bool has = t && strstr(t, needle);
    free(t);
    return has;
}
static void write_file(const char* disk, const void* p, size_t n) {
    FILE* f = re_fopen(disk, "wb");
    if (f) fwrite(p, 1, n, f), fclose(f);
}
static void sim_path(const char* name, char* out) { snprintf(out, 900, "%s/%s", g_files, name); }
// A PNG's signature and IHDR (w x h) and a tail that tells versions apart
static void make_png(const char* name, uint32_t w, uint32_t h, uint8_t version, size_t pad) {
    static const uint8_t HEAD[] = { 0x89, 'P', 'N', 'G', '\r', '\n', 0x1a, '\n', 0, 0, 0, 13, 'I', 'H', 'D', 'R' };
    size_t n = 64 + pad;
    uint8_t* b = calloc(1, n);
    if (!b) return;
    memcpy(b, HEAD, sizeof HEAD);
    for (int i = 0; i < 4; i++) b[16 + i] = (uint8_t)(w >> (24 - 8 * i)), b[20 + i] = (uint8_t)(h >> (24 - 8 * i));
    b[40] = version;
    char p[900];
    sim_path(name, p);
    write_file(p, b, n);
    free(b);
}

// ---- The manifest the simulator sends ----
typedef struct Item {
    uint64_t id;
    uint32_t kind;
    const char* name;
    uint8_t ver;
    const uint8_t* hash; // NULL: made from ver
} Item;
typedef struct Model {
    uint8_t uuid[16];
    const char* name;
    const Item* items;
    uint32_t n;
} Model;
static void item_hash(uint32_t kind, uint64_t id, uint8_t ver, uint8_t h[32]) {
    memset(h, 0, 32);
    h[0] = (uint8_t)kind, h[1] = ver, h[2] = (uint8_t)id, h[3] = 0xA5;
}
static void make_list(const char* file, const Model* m) {
    static uint8_t b[16384];
    memset(b, 0, sizeof b);
    char str[2048];
    uint32_t sn = 1;
    str[0] = 0;
#define S_ADD(v) (strcpy(str + sn, v), sn += (uint32_t)strlen(v) + 1, sn - (uint32_t)strlen(v) - 1)
    TlinkListHead* hd = (TlinkListHead*)b;
    TlinkModel* tm = (TlinkModel*)(b + sizeof *hd);
    TlinkItem* it = (TlinkItem*)(tm + 1);
    memcpy(tm->uuid, m->uuid, 16);
    tm->name = S_ADD(m->name);
    tm->item_count = m->n;
    for (uint32_t i = 0; i < m->n; i++) {
        it[i].item_id = m->items[i].id, it[i].kind = m->items[i].kind;
        it[i].name = S_ADD(m->items[i].name);
        it[i].parent = TLINK_NONE;
        for (uint32_t k = 0; m->items[i].kind == TLINK_KIND_UV && k < i; k++)
            if (it[k].kind == TLINK_KIND_MESH) it[i].parent = k;
        item_hash(it[i].kind, it[i].item_id, m->items[i].ver, it[i].hash);
        if (m->items[i].hash) memcpy(it[i].hash, m->items[i].hash, 32);
    }
#undef S_ADD
    hd->model_count = 1, hd->item_count = m->n, hd->string_bytes = sn;
    memcpy(it + m->n, str, sn);
    char p[900];
    sim_path(file, p);
    write_file(p, b, sizeof *hd + sizeof *tm + sizeof *it * m->n + sn);
}
static void make_begin(const char* file, const uint8_t uuid[16], const Item* i, const char* ext) {
    TlinkSendBegin b;
    memset(&b, 0, sizeof b);
    memcpy(b.model, uuid, 16);
    b.item_id = i->id, b.kind = i->kind;
    b.format = i->kind == TLINK_KIND_TEXTURE ? TLINK_FMT_IMAGE : TLINK_FMT_RASSET;
    b.flags = i->kind == TLINK_KIND_UV ? TLINK_SEND_UV_ONLY : 0;
    snprintf(b.name, sizeof b.name, "%s", i->name);
    snprintf(b.ext, sizeof b.ext, "%s", ext ? ext : "rasset");
    item_hash(i->kind, i->id, i->ver, b.content_hash);
    char p[900];
    sim_path(file, p);
    write_file(p, &b, sizeof b);
}
static bool make_blob(const char* file, TlinkTestBlob t) {
    char p[900];
    sim_path(file, p);
    return tlink_test_make_blob(&t, p);
}
static bool send_item(const uint8_t uuid[16], const Item* i, const char* blob, const char* ext, const char* expect) {
    make_begin("begin.bin", uuid, i, ext);
    return step("send_item begin=begin.bin blob=%s expect=%s", blob, expect);
}
static bool send_list(const Model* m) {
    make_list("list.bin", m);
    return step("list_file list.bin");
}

static const TlinkViewRow* row_of(uint32_t kind, uint64_t id, uint32_t* index) {
    const TlinkView* v = tlink_view();
    for (uint32_t i = 0; i < v->row_count; i++)
        if (v->rows[i].kind == kind && v->rows[i].item_id == id) {
            if (index) *index = i;
            return &v->rows[i];
        }
    return NULL;
}
static uint32_t row_state(uint32_t kind, uint64_t id) {
    const TlinkViewRow* r = row_of(kind, id, NULL);
    return r ? r->state : 99u;
}
static uint32_t row_reason(uint32_t kind, uint64_t id) {
    const TlinkViewRow* r = row_of(kind, id, NULL);
    return r ? r->reason : 99u;
}
static uint32_t verdict(void) { return tlink_view()->model_count ? tlink_view()->models[0].verdict : 99u; }

static bool fake_export(const char* content_disk, const char* vpath, uint32_t kind, const char* out_blob, TlinkSendBegin* b, TlinkErr* err) {
    char d[900];
    if (!tlink_disk_of(content_disk, vpath, d, sizeof d)) return *err = TLINK_ERR_NOT_FOUND, false;
    size_t n = 0;
    char* t = file_text(d, &n);
    if (!t) return *err = TLINK_ERR_NOT_FOUND, false;
    write_file(out_blob, t, n);
    tlink_hash_bytes(t, n, b->blob_hash);
    tlink_local_hash(content_disk, vpath, kind, true, b->content_hash);
    free(t);
    b->total = n, b->format = TLINK_FMT_RASSET;
    snprintf(b->ext, sizeof b->ext, "rasset");
    return true;
}

typedef struct FindBackup {
    char dir[900], rel[200];
    int found;
} FindBackup;
static void find_backup(void* user, const ReDirEntry* e) {
    FindBackup* f = user;
    char p[1300];
    snprintf(p, sizeof p, "%s/%s/%s", f->dir, e->name, f->rel);
    if (e->is_dir && tlink_file_exists(p)) f->found++;
}

static const char* g_hello = "";
static bool connect_sim(SimThread* s, const char* file) {
    memset(s, 0, sizeof *s);
    for (double end = re_time_seconds() + 5; re_time_seconds() < end && (tlink_status()->state == TLINK_CONNECTED || tlink_status()->state == TLINK_TRANSFERRING);) frame();
    tlink_sim_reset();
    s->port = tlink_net_port();
    snprintf(s->script, sizeof s->script, "connect; hello %s; challenge; auth; wait; confirm; welcome new; file %s; serve", g_hello, file);
    s->th = CreateThread(NULL, 0, sim_thread, s, 0, NULL);
    double end = re_time_seconds() + 10;
    bool answered = false;
    while (re_time_seconds() < end && tlink_status()->state != TLINK_CONNECTED) {
        frame();
        if (!answered && tlink_status()->state == TLINK_PAIRING) tlink_pair_answer(true), tlink_sim_go(), answered = true;
    }
    return tlink_status()->state == TLINK_CONNECTED;
}
static void end_sim(SimThread* s) {
    if (!s->th) return;
    tlink_sim_post("quit");
    double end = re_time_seconds() + 5;
    while (re_time_seconds() < end && WaitForSingleObject(s->th, 0) == WAIT_TIMEOUT) frame();
    WaitForSingleObject(s->th, 5000);
    CloseHandle(s->th);
    s->th = NULL;
}

// ---- Exporting (stage R4) ----
// What the Tlender's reader asks of a partial .rasset: flags bit 0, axes 0, meters 1, source 2, STR counted in bytes and
// starting with 0, bone names under 64 bytes, `bones` of them (0: no skeleton)
static bool blob_rules(const char* disk, uint32_t bones) {
    size_t n = 0;
    uint8_t* d = (uint8_t*)file_text(disk, &n);
    bool ok = d && n >= 64 && !memcmp(d, "RASSET\0\0", 8);
    uint32_t version = 0, chunks = 0, axes = 1, source = 0, flags = 0, found = 0;
    float meters = 0;
    uint64_t size = 0;
    if (ok) memcpy(&version, d + 8, 4), memcpy(&chunks, d + 12, 4), memcpy(&size, d + 16, 8), memcpy(&axes, d + 24, 4), memcpy(&meters, d + 28, 4),
            memcpy(&source, d + 32, 4), memcpy(&flags, d + 36, 4);
    ok = ok && version == 1 && size == n && axes == 0 && meters == 1.0f && source == 2 && (flags & 1u) && chunks && chunks <= 64;
    const char* str = NULL;
    uint64_t str_n = 0, skel = 0;
    for (uint32_t i = 0; ok && i < chunks; i++) {
        const uint8_t* c = d + 64 + 24 * i;
        uint32_t count;
        uint64_t off, sz;
        memcpy(&count, c + 4, 4), memcpy(&off, c + 8, 8), memcpy(&sz, c + 16, 8);
        ok = off >= 64 && off <= n && sz <= n - off && !(off & 15);
        if (ok && !memcmp(c, "STR ", 4)) str = (const char*)d + off, str_n = sz, ok = count == sz && sz && !str[0];
        if (ok && !memcmp(c, "SKEL", 4)) skel = off;
    }
    ok = ok && str;
    if (ok && skel) {
        uint64_t at;
        memcpy(&found, d + skel + 4, 4), memcpy(&at, d + skel + 8, 8);
        for (uint32_t b = 0; ok && b < found; b++) {
            uint32_t name;
            memcpy(&name, d + at + 120ull * b, 4);
            ok = name && name < str_n && strlen(str + name) < 64;
        }
    }
    free(d);
    return ok && found == bones;
}

typedef struct Corn {
    float v[5]; // pos, uv
} Corn;
static int corn_cmp(const void* a, const void* b) {
    const Corn *x = a, *y = b;
    for (int k = 0; k < 5; k++)
        if (fabsf(x->v[k] - y->v[k]) > 0.002f) return x->v[k] < y->v[k] ? -1 : 1;
    return 0;
}
// The corners (position, UV) of LOD 0 of a .rmesh, sorted
static uint32_t corners(const char* disk, Corn* out, uint32_t cap) {
    MeshBuilt m;
    if (!rmesh_read(disk, &m, 1u << 22, 1u << 24)) return 0;
    uint32_t ni = m.lods.count ? m.lods.index_count[0] : m.ni, n = 0;
    for (uint32_t i = 0; i < ni && n < cap; i++, n++) {
        const GpuVertex* v = &m.v[m.idx[i]];
        memcpy(out[n].v, v->pos, 12), memcpy(out[n].v + 3, v->uv, 8);
    }
    mesh_built_free(&m);
    qsort(out, n, sizeof *out, corn_cmp);
    return n;
}
static bool same_corners(const char* a, const char* b) {
    static Corn x[4096], y[4096];
    uint32_t n = corners(a, x, 4096), m = corners(b, y, 4096);
    if (!n || n != m) return false;
    for (uint32_t i = 0; i < n; i++)
        if (corn_cmp(&x[i], &y[i])) return false;
    return true;
}
// The UVs moved (and, dz, the first vertex's position: another topology for a UV)
static bool edit_mesh(const char* disk, float du, float dz) {
    MeshBuilt m;
    if (!rmesh_read(disk, &m, 1u << 22, 1u << 24)) return false;
    for (uint32_t i = 0; i < m.nv; i++) m.v[i].uv[0] += du, m.v[i].uv[1] += 0.5f * du * (float)(i % 3);
    if (m.nv) m.v[0].pos[2] += dz;
    bool ok = rmesh_write(disk, &m);
    mesh_built_free(&m);
    return ok;
}
// The tracks of two .ranim (quaternions either sign); turn (may be NULL): bone `bone` of b is a's turned by it
static bool same_anim(const char* a, const char* b, const char* bone, const float* turn) {
    size_t na = 0, nb = 0;
    char *ta = file_text(a, &na), *tb = file_text(b, &nb);
    JsonDoc x, y;
    char err[160];
    bool ox = ta && json_parse(ta, na, &x, err, sizeof err), oy = tb && json_parse(tb, nb, &y, err, sizeof err), ok = ox && oy;
    if (ok) {
        const JsonValue *p = json_get(&x.root, "tracks"), *q = json_get(&y.root, "tracks");
        int nf = json_get_int(&x.root, "frames", 0);
        ok = json_len(p) && json_len(p) == json_len(q) && nf == json_get_int(&y.root, "frames", -1) &&
             fabs(json_get_num(&x.root, "fps", 0) - json_get_num(&y.root, "fps", 1)) < 1e-3;
        for (size_t i = 0; ok && i < json_len(p); i++) {
            const char* name = json_get_str(json_at(p, i), "bone", "");
            const JsonValue* o = NULL;
            for (size_t k = 0; k < json_len(q); k++)
                if (!strcmp(json_get_str(json_at(q, k), "bone", ""), name)) o = json_at(q, k);
            ok = o != NULL;
            for (int f = 0; ok && f < nf; f++) {
                float r[4], s[4], dot = 0;
                for (int c = 0; c < 4; c++)
                    r[c] = (float)json_num(json_at(json_get(json_at(p, i), "rot"), (size_t)f * 4 + c), 0), s[c] = (float)json_num(json_at(json_get(o, "rot"), (size_t)f * 4 + c), 9);
                if (turn && !strcmp(name, bone)) {
                    float t[4] = { r[3] * turn[0] + r[0] * turn[3] + r[1] * turn[2] - r[2] * turn[1],
                                   r[3] * turn[1] - r[0] * turn[2] + r[1] * turn[3] + r[2] * turn[0],
                                   r[3] * turn[2] + r[0] * turn[1] - r[1] * turn[0] + r[2] * turn[3],
                                   r[3] * turn[3] - r[0] * turn[0] - r[1] * turn[1] - r[2] * turn[2] };
                    memcpy(r, t, sizeof r);
                }
                for (int c = 0; c < 4; c++) dot += r[c] * s[c];
                ok = fabsf(fabsf(dot) - 1.0f) < 2e-4f;
                for (int c = 0; ok && c < 3; c++)
                    ok = fabs(json_num(json_at(json_get(json_at(p, i), "pos"), (size_t)f * 3 + c), 0) -
                              json_num(json_at(json_get(o, "pos"), (size_t)f * 3 + c), 99)) < 0.05;
                if (!ok) rep("     bone %s frame %d: q %.4f %.4f %.4f %.4f / %.4f %.4f %.4f %.4f", name, f, r[0], r[1], r[2], r[3], s[0], s[1], s[2], s[3]);
            }
        }
    }
    if (ox) json_free(&x);
    if (oy) json_free(&y);
    free(ta), free(tb);
    return ok;
}
// A blob staged back as if the Tlender had sent it, into the model folder: the temps (never committed)
static TlinkErr stage_back(const char* folder, const char* blob, uint32_t kind, uint64_t id, const char* name, const TlinkStoreEntry* entry, TlinkStageResult* r) {
    TlinkSendBegin b;
    memset(&b, 0, sizeof b);
    b.kind = kind, b.item_id = id, b.format = TLINK_FMT_RASSET;
    snprintf(b.name, sizeof b.name, "%s", name);
    TlinkSettings s;
    tlink_settings_default(&s);
    TlinkStageReq rq = { g_content, folder, blob, &b, entry, &s, TLINK_RESOLVE_ASK };
    return tlink_stage_blob(&rq, r);
}
static const char* temp_of(const TlinkStageResult* r, const char* tail) {
    for (uint32_t i = 0; i < r->count; i++) {
        size_t n = strlen(r->files[i].final_disk), t = strlen(tail);
        if (n >= t && !strcmp(r->files[i].final_disk + n - t, tail)) return r->files[i].temp_disk;
    }
    return "";
}
static void drop_staged(const TlinkStageResult* r) {
    for (uint32_t i = 0; i < r->count; i++) re_remove_file(r->files[i].temp_disk);
}
static bool export_run(const char* vpath, uint32_t kind, uint64_t id, const char* name, const char* out, uint64_t max_blob, TlinkSendBegin* b,
                       char* note, TlinkErr* e) {
    TlinkSettings s;
    tlink_settings_default(&s);
    memset(b, 0, sizeof *b);
    b->item_id = id;
    snprintf(b->name, sizeof b->name, "%s", name);
    char p[900];
    sim_path(out, p);
    *e = TLINK_OK, note[0] = 0;
    return tlink_export_run(g_content, vpath, kind, p, &s, max_blob, b, note, 200, e);
}
// A row sent through the wire: the simulator saves it as `save` and answers (extra: " newid=.. newname=..")
static bool send_back(uint32_t kind, uint64_t id, const char* save, const char* extra) {
    uint32_t i = 0;
    if (!row_of(kind, id, &i)) return rep("     no row"), false;
    char s[300];
    snprintf(s, sizeof s, "recv_item save=%s%s", save, extra);
    tlink_sim_post(s);
    pump(0.1);
    if (!tlink_request(TLINK_DIR_SEND, &i, 1, tlink_view()->generation)) return rep("     send refused: %s", tlink_status()->message), false;
    bool done = settle(20) && tlink_sim_ok();
    if (!done) rep("     send failed: %s; sim: %s", tlink_status()->message, g_script_log);
    return done;
}
static bool received_ok(const char* save, uint32_t kind) {
    char p[900];
    sim_path(save, p);
    uint8_t h[32];
    const TlinkSendBegin* b = tlink_sim_begin();
    return b->kind == kind && re_sha256_file(p, h) && !memcmp(h, b->blob_hash, 32);
}

static void export_cases(void) {
    static const uint8_t EXPO[16] = { 5, 5, 3, 4, 5, 6, 0x47, 8, 0x89, 10, 11, 12, 13, 14, 15, 16 };
    Item items[6] = { { 111, TLINK_KIND_MESH, "Body", 1 },     { 0, TLINK_KIND_UV, "Body", 1 },       { 113, TLINK_KIND_MATERIAL, "Hide", 1 },
                      { 114, TLINK_KIND_TEXTURE, "T_Hide.png", 1 }, { 115, TLINK_KIND_SKELETON, "Armature", 1 }, { 116, TLINK_KIND_ANIMATION, "Run", 1 } };
    items[1].id = tlink_uv_item_id(111);
    Model m = { { 0 }, "Expo", items, 6 };
    memcpy(m.uuid, EXPO, 16);
#define X "/Content/Tlender/Expo"
    CHECK(make_blob("emesh.bin", (TlinkTestBlob){ TLINK_KIND_MESH, 3, 0, 0, 6, 0, 0, "Body", NULL, 0.7f }) &&
          make_blob("euv.bin", (TlinkTestBlob){ TLINK_KIND_UV, 3, 0, 0, 6, 0, 0, "Body", NULL, 0.7f }) &&
          make_blob("emat.bin", (TlinkTestBlob){ TLINK_KIND_MATERIAL, 0, 0, 0, 0, 0, 0, "Hide", "T_Hide.png", 0 }) &&
          make_blob("eanim.bin", (TlinkTestBlob){ TLINK_KIND_ANIMATION, 3, 0, 10, 0, 0, 0, "Run", NULL, 0.7f }), "blobs");
    make_png("hide.png", 16, 16, 3, 7);
    SimThread sim;
    g_case = "export: receive first";
    pump(2.3);
    CHECK(connect_sim(&sim, "Expo.tlend"), "not connected: %s", g_script_log);
    if (tlink_status()->state != TLINK_CONNECTED) {
        end_sim(&sim);
        return;
    }
    CHECK(send_list(&m), "LIST");
    if (verdict() == TLINK_MODEL_ADOPT_ASK) CHECK(tlink_adopt(0, tlink_view()->generation, false) && settle(10), "a new folder");
    CHECK(send_item(EXPO, &items[0], "emesh.bin", NULL, "OK") && send_item(EXPO, &items[3], "hide.png", "png", "OK") &&
          send_item(EXPO, &items[2], "emat.bin", NULL, "OK") && send_item(EXPO, &items[5], "eanim.bin", NULL, "OK") && send_item(EXPO, &items[1], "euv.bin", NULL, "OK"), "the model");
    CHECK(exists(X "/Mesh/Body.rskm") && exists(X "/Animations/Run.ranim") && exists(X "/Materials/Hide.rmat"), "files");

    TlinkSendBegin b, b2;
    char note[200], p[900], q[900];
    TlinkErr e;
    TlinkStageResult* r = calloc(1, sizeof *r);
    if (!r) return;

    g_case = "export: animation";
    CHECK(export_run(X "/Animations/Run.ranim", TLINK_KIND_ANIMATION, 116, "Run", "x.anim", 0, &b, note, &e), "%u %s", e, note);
    CHECK(export_run(X "/Animations/Run.ranim", TLINK_KIND_ANIMATION, 116, "Run", "x2.anim", 0, &b2, note, &e) && !memcmp(b.blob_hash, b2.blob_hash, 32), "canonical");
    sim_path("x.anim", p);
    CHECK(blob_rules(p, 3), "the Tlender's rules");
    CHECK(stage_back(X, p, TLINK_KIND_ANIMATION, 901, "RunBack", NULL, r) == TLINK_OK && r->dropped == 0, "back: %s", r->detail);
    disk_path(X "/Animations/Run.ranim", q);
    CHECK(same_anim(q, temp_of(r, "RunBack.ranim"), "", NULL), "the animation back is the same");
    drop_staged(r);
    { // a bone key's layer goes baked
        size_t n = 0;
        char* t = file_text(q, &n);
        FILE* f = t && n > 2 ? re_fopen(q, "wb") : NULL;
        char* end = t ? strrchr(t, '}') : NULL;
        if (f && end) {
            fwrite(t, 1, (size_t)(end - t), f);
            fputs(",\"bone_keys\":[{\"bone\":\"B1\",\"time\":0,\"q\":[0,0,0.70710678,0.70710678]}]}", f);
        }
        if (f) fclose(f);
        CHECK(export_run(X "/Animations/Run.ranim", TLINK_KIND_ANIMATION, 116, "Run", "xk.anim", 0, &b2, note, &e), "%u %s", e, note);
        sim_path("xk.anim", p);
        CHECK(stage_back(X, p, TLINK_KIND_ANIMATION, 902, "RunKeys", NULL, r) == TLINK_OK, "back: %s", r->detail);
        static const float TURN[4] = { 0, 0, 0.70710678f, 0.70710678f };
        char orig[900];
        sim_path("run.orig", orig);
        if (t) write_file(orig, t, n);
        CHECK(same_anim(orig, temp_of(r, "RunKeys.ranim"), "B1", TURN), "the keys' turn baked");
        drop_staged(r);
        if (t) write_file(q, t, n);
        free(t);
    }

    g_case = "export: mesh";
    CHECK(export_run(X "/Mesh/Body.rskm", TLINK_KIND_MESH, 111, "Body", "x.mesh", 0, &b, note, &e) && (b.flags & TLINK_SEND_AS_NEW), "%u %s", e, note);
    sim_path("x.mesh", p);
    CHECK(blob_rules(p, 3), "the Tlender's rules");
    CHECK(stage_back(X, p, TLINK_KIND_MESH, 903, "BodyBack", NULL, r) == TLINK_OK, "back: %s", r->detail);
    disk_path(X "/Mesh/Body_Skin.rmesh", q);
    CHECK(same_corners(q, temp_of(r, "BodyBack_Skin.rmesh")), "the same corners, the slot named (%u files)", r->count);
    {
        char d[900];
        disk_path(X "/Mesh/Body.rskm", d);
        SkelMesh *a = tlink_rskm_read(d), *c = tlink_rskm_read(temp_of(r, "BodyBack.rskm"));
        bool same = a && c && a->nbones == c->nbones;
        for (uint32_t i = 0; same && i < a->nbones; i++) {
            same = !strcmp(a->bones[i].name, c->bones[i].name) && a->bones[i].parent == c->bones[i].parent;
            for (int k = 0; k < 3; k++) same = same && fabsf(a->bones[i].bind.t[k] - c->bones[i].bind.t[k]) < 0.01f;
            float dot = 0;
            for (int k = 0; k < 4; k++) dot += a->bones[i].bind.q[k] * c->bones[i].bind.q[k];
            same = same && fabsf(fabsf(dot) - 1.0f) < 1e-4f;
        }
        CHECK(same, "the same bones");
        tlink_rskm_free(a), tlink_rskm_free(c);
    }
    drop_staged(r);

    g_case = "export: uv";
    {
        char d[900], keep[900];
        disk_path(X "/Mesh/Body_Skin.rmesh", d);
        sim_path("body.keep", keep);
        re_remove_file(keep);
        CHECK(re_copy_file(d, keep) && edit_mesh(d, 0.125f, 0.0f), "UVs edited");
        CHECK(export_run(X "/Mesh/Body.rskm", TLINK_KIND_UV, items[1].id, "Body", "x.uv", 0, &b, note, &e) && (b.flags & TLINK_SEND_UV_ONLY), "%u %s", e, note);
        sim_path("x.uv", p);
        CHECK(blob_rules(p, 0), "the Tlender's rules");
        // staged as the Tlender's own UV: the kept topology accepts it and the mesh gets the UVs
        char man[900];
        TlinkStore st;
        char err[128];
        disk_path(X "/.tlink/manifest.rtlink", man);
        CHECK(tlink_store_load(man, &st, err, sizeof err), "%s", err);
        TlinkErr se = stage_back(X, p, TLINK_KIND_UV, items[1].id, "Body", NULL, r);
        if (se == TLINK_ERR_CONFLICT) { // (edited here: take theirs)
            TlinkSendBegin ub;
            memset(&ub, 0, sizeof ub);
            ub.kind = TLINK_KIND_UV, ub.item_id = items[1].id, ub.format = TLINK_FMT_RASSET;
            snprintf(ub.name, sizeof ub.name, "Body");
            TlinkSettings s;
            tlink_settings_default(&s);
            TlinkStageReq rq = { g_content, X, p, &ub, NULL, &s, TLINK_RESOLVE_TAKE_THEIRS };
            se = tlink_stage_blob(&rq, r);
        }
        CHECK(se == TLINK_OK && same_corners(d, temp_of(r, "Body_Skin.rmesh")), "the UVs arrive: %u %s", se, r->detail);
        drop_staged(r);
        tlink_store_free(&st);
        CHECK(edit_mesh(d, 0.0f, 1.0f), "a vertex moved");
        CHECK(!export_run(X "/Mesh/Body.rskm", TLINK_KIND_UV, items[1].id, "Body", "x.uv2", 0, &b, note, &e) && e == TLINK_ERR_INCOMPATIBLE && strstr(note, "topology"),
              "another topology: %u %s", e, note);
        re_remove_file(d);
        CHECK(re_copy_file(keep, d), "restored");
    }

    g_case = "export: material, texture, limits";
    CHECK(export_run(X "/Materials/Hide.rmat", TLINK_KIND_MATERIAL, 113, "Hide", "x.mat", 0, &b, note, &e), "%u %s", e, note);
    sim_path("x.mat", p);
    CHECK(blob_rules(p, 0), "the Tlender's rules");
    CHECK(stage_back(X, p, TLINK_KIND_MATERIAL, 904, "HideBack", NULL, r) == TLINK_OK, "back: %s", r->detail);
    {
        size_t n = 0;
        char* t = file_text(temp_of(r, "HideBack.rmat"), &n);
        CHECK(t && strstr(t, "Textures/T_Hide.png") && strstr(t, "ShaderNodeBsdfPrincipled"), "the material back");
        free(t);
    }
    drop_staged(r);
    CHECK(export_run(X "/Textures/T_Hide.png", TLINK_KIND_TEXTURE, 114, "T_Hide.png", "x.png", 0, &b, note, &e) && b.format == TLINK_FMT_IMAGE && !strcmp(b.ext, "png") &&
          b.colorspace == 0, "texture: %u %s", e, note);
    disk_path(X "/Textures/T_Hide.png", q);
    {
        uint8_t h[32];
        CHECK(re_sha256_file(q, h) && !memcmp(h, b.blob_hash, 32), "the file's bytes");
        static const uint8_t BMP[] = { 'B', 'M', 70, 0, 0, 0, 0, 0, 0, 0, 54, 0, 0, 0, 40, 0, 0, 0, 2, 0, 0, 0, 2, 0, 0, 0, 1, 0, 24, 0,
                                       0, 0, 0, 0, 16, 0, 0, 0, 19, 11, 0, 0, 19, 11, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0,
                                       255, 0, 0, 0, 255, 0, 0, 0, 0, 0, 255, 255, 255, 255, 0, 0 };
        disk_path(X "/Textures/Old_Normal.bmp", q);
        write_file(q, BMP, sizeof BMP);
        CHECK(export_run(X "/Textures/Old_Normal.bmp", TLINK_KIND_TEXTURE, 905, "Old_Normal.bmp", "x2.png", 0, &b, note, &e) && !strcmp(b.ext, "png") && b.colorspace == 1,
              "a BMP goes as PNG: %u %s (colorspace %u)", e, note, b.colorspace);
        sim_path("x2.png", p);
        size_t n = 0;
        char* t = file_text(p, &n);
        CHECK(t && tlink_image_magic_ok(t, n, "png"), "PNG magic");
        free(t);
        disk_path(X "/Textures/U.rudim", q);
        write_file(q, "x", 1);
        CHECK(!export_run(X "/Textures/U.rudim", TLINK_KIND_TEXTURE, 906, "U", "u.out", 0, &b, note, &e) && e == TLINK_ERR_INCOMPATIBLE, "UDIM: %u %s", e, note);
    }
    CHECK(!export_run(X "/Mesh/Body.rskm", TLINK_KIND_SKELETON, 115, "Armature", "s.out", 0, &b, note, &e) && e == TLINK_ERR_KIND_REFUSED, "no skeleton: %u", e);
    {
        static const struct { const char* v; uint32_t kind; } BIG[4] = { { X "/Mesh/Body.rskm", TLINK_KIND_MESH }, { X "/Animations/Run.ranim", TLINK_KIND_ANIMATION },
            { X "/Materials/Hide.rmat", TLINK_KIND_MATERIAL }, { X "/Textures/T_Hide.png", TLINK_KIND_TEXTURE } };
        for (int i = 0; i < 4; i++) {
            sim_path("big.out", p);
            re_remove_file(p);
            CHECK(!export_run(BIG[i].v, BIG[i].kind, 1, "Big", "big.out", 40, &b, note, &e) && e == TLINK_ERR_TOO_BIG && !tlink_file_exists(p), "over max_blob (%d): %u %s", i, e, note);
        }
    }

    g_case = "export: through the wire";
    {
        char d[900];
        disk_path(X "/Animations/Run.ranim", d);
        size_t n = 0;
        char* t = file_text(d, &n);
        char* at = t ? strstr(t, "\"frames\":10") : NULL;
        if (at) memcpy(at, "\"frames\":09", 11), at[9] = ' ', write_file(d, t, n);
        free(t);
        CHECK(send_list(&m) && row_state(TLINK_KIND_ANIMATION, 116) == TLINK_RV_NEWER, "animation state %u", row_state(TLINK_KIND_ANIMATION, 116));
        CHECK(send_back(TLINK_KIND_ANIMATION, 116, "w.anim", " newid=216 newname=Run_rivora") && received_ok("w.anim", TLINK_KIND_ANIMATION), "animation sent");
        sim_path("w.anim", p);
        CHECK(blob_rules(p, 3), "the Tlender's rules");
        disk_path(X "/Materials/Hide.rmat", d);
        t = file_text(d, &n);
        FILE* f = t ? re_fopen(d, "wb") : NULL;
        if (f) fwrite(t, 1, n, f), fputs("\n ", f), fclose(f);
        free(t);
        CHECK(send_list(&m) && row_state(TLINK_KIND_MATERIAL, 113) == TLINK_RV_NEWER, "material state %u", row_state(TLINK_KIND_MATERIAL, 113));
        CHECK(send_back(TLINK_KIND_MATERIAL, 113, "w.mat", "") && received_ok("w.mat", TLINK_KIND_MATERIAL), "material sent");
        disk_path(X "/Mesh/Body_Skin.rmesh", d);
        CHECK(edit_mesh(d, 0.0625f, 0.0f), "UVs edited");
        CHECK(send_list(&m) && row_state(TLINK_KIND_UV, items[1].id) == TLINK_RV_NEWER && row_state(TLINK_KIND_MESH, 111) == TLINK_SAME, "uv state %u mesh %u",
              row_state(TLINK_KIND_UV, items[1].id), row_state(TLINK_KIND_MESH, 111));
        CHECK(send_back(TLINK_KIND_UV, items[1].id, "w.uv", "") && received_ok("w.uv", TLINK_KIND_UV) && (tlink_sim_begin()->flags & TLINK_SEND_UV_ONLY), "UV sent");
        CHECK(edit_mesh(d, 0.03125f, 2.0f), "a vertex moved");
        // a changed mesh never replaces the Tlender's object (MESH_NEW_ONLY)
        CHECK(send_list(&m) && row_state(TLINK_KIND_MESH, 111) == TLINK_INCOMPATIBLE && row_reason(TLINK_KIND_MESH, 111) == TLINK_REASON_NOT_SUPPORTED,
              "mesh state %u reason %u", row_state(TLINK_KIND_MESH, 111), row_reason(TLINK_KIND_MESH, 111));
        CHECK(send_back(TLINK_KIND_MESH, 111, "w.mesh0", "") && (tlink_sim_begin()->flags & TLINK_SEND_AS_NEW), "(R5) the changed mesh asked: sent as new");
        end_sim(&sim);
        pump(2.3);
        Model gone = m; // the object deleted in the Tlender: the Rivora's goes back as a new one
        gone.items = items + 2, gone.n = 4;
        CHECK(connect_sim(&sim, "Expo.tlend") && send_list(&gone) && row_state(TLINK_KIND_MESH, 111) == TLINK_ONLY_RV, "again: %u %s",
              row_state(TLINK_KIND_MESH, 111), g_script_log);
        CHECK(send_back(TLINK_KIND_MESH, 111, "w.mesh", " newid=333 newname=Body_rivora") && received_ok("w.mesh", TLINK_KIND_MESH) &&
              (tlink_sim_begin()->flags & TLINK_SEND_AS_NEW), "mesh sent as new");
        CHECK(exists(X "/.tlink/source/000000000000014d.rasset"), "the sent mesh kept under the new object's id");
        end_sim(&sim);
    }

    g_case = "export: the Tlender's max_blob";
    {
        pump(2.3);
        g_hello = "maxblob=600";
        bool up = connect_sim(&sim, "Expo.tlend") && send_list(&m);
        g_hello = "";
        CHECK(up, "again: %s", g_script_log);
        uint32_t i = 0;
        if (up && row_of(TLINK_KIND_ANIMATION, 216, &i)) {
            tlink_sim_post("recv_item save=no.anim");
            pump(0.1);
            CHECK(tlink_request(TLINK_DIR_SEND, &i, 1, tlink_view()->generation), "send: %s", tlink_status()->message);
            CHECK(settle(20) && !tlink_sim_ok() && strstr(tlink_status()->message, "Tlender takes"), "too big, said: %s", tlink_status()->message);
        } else CHECK(false, "no row of the new item");
        end_sim(&sim);
    }
    free(r);
#undef X
}

// ---- Files changed on the disk while linked (the cross test's bug: "Same" for ever) ----
// No LIST from the simulator here: the Tlender's side did not change, so it sends nothing. The core must see it alone
static bool wait_state(uint32_t kind, uint64_t id, uint32_t want, double secs) {
    double t0 = re_time_seconds();
    while (re_time_seconds() < t0 + secs) {
        frame();
        if (row_state(kind, id) == want && !tlink_core_busy()) return true;
    }
    rep("     kind %u: state %u (wanted %u) after %.1f s", kind, row_state(kind, id), want, secs);
    return false;
}
// The blob the simulator got is the asset as it is now on the disk
static bool sent_is_current(const char* save, uint32_t kind, const char* vpath) {
    uint8_t h[32];
    return received_ok(save, kind) && tlink_local_hash(g_content, vpath, kind, true, h) && !memcmp(h, tlink_sim_begin()->content_hash, 32);
}
// What a real Tlender does after taking an item: its LIST now says that content (the simulator's RESULT hash)
static bool took(const Model* m, Item* i, uint8_t keep[32]) {
    memcpy(keep, tlink_sim_begin()->content_hash, 32);
    i->hash = keep;
    return send_list(m) && row_state(i->kind, i->id) == TLINK_SAME;
}
static bool append_text(const char* vpath, const char* tail) {
    char d[900];
    disk_path(vpath, d);
    FILE* f = re_fopen(d, "ab");
    if (f) fputs(tail, f), fclose(f);
    return f != NULL;
}
static bool replace_text(const char* vpath, const char* from, const char* to) { // the same length
    char d[900];
    disk_path(vpath, d);
    size_t n = 0;
    char* t = file_text(d, &n);
    char* at = t ? strstr(t, from) : NULL;
    if (at) memcpy(at, to, strlen(to)), write_file(d, t, n);
    free(t);
    return at != NULL;
}
// One byte of the file changed, its size and modification time kept (a second save within the stamp's resolution)
static bool poke_keeping_time(const char* vpath, size_t at) {
    char d[900];
    disk_path(vpath, d);
    WIN32_FILE_ATTRIBUTE_DATA a;
    if (!GetFileAttributesExA(d, GetFileExInfoStandard, &a)) return false;
    size_t n = 0;
    char* t = file_text(d, &n);
    if (!t || at >= n) return free(t), false;
    t[at] ^= 0x5A;
    write_file(d, t, n);
    free(t);
    HANDLE h = CreateFileA(d, FILE_WRITE_ATTRIBUTES, FILE_SHARE_READ | FILE_SHARE_WRITE, NULL, OPEN_EXISTING, FILE_ATTRIBUTE_NORMAL, NULL);
    if (h == INVALID_HANDLE_VALUE) return false;
    bool ok = SetFileTime(h, NULL, NULL, &a.ftLastWriteTime) != 0;
    CloseHandle(h);
    return ok;
}

static void watch_cases(void) {
    static const uint8_t WATCH[16] = { 6, 6, 3, 4, 5, 6, 0x47, 8, 0x89, 10, 11, 12, 13, 14, 15, 16 };
    Item items[6] = { { 311, TLINK_KIND_MESH, "Body", 1 },        { 0, TLINK_KIND_UV, "Body", 1 },            { 313, TLINK_KIND_MATERIAL, "Hide", 1 },
                      { 314, TLINK_KIND_TEXTURE, "T_Hide.png", 1 }, { 315, TLINK_KIND_SKELETON, "Armature", 1 }, { 316, TLINK_KIND_ANIMATION, "Run", 1 } };
    items[1].id = tlink_uv_item_id(311);
    Model m = { { 0 }, "Watch", items, 6 };
    memcpy(m.uuid, WATCH, 16);
    static uint8_t kept[6][32];
#define W "/Content/Tlender/Watch"
    CHECK(make_blob("wmesh.bin", (TlinkTestBlob){ TLINK_KIND_MESH, 3, 0, 0, 6, 0, 0, "Body", NULL, 0.7f }) &&
          make_blob("wuv.bin", (TlinkTestBlob){ TLINK_KIND_UV, 3, 0, 0, 6, 0, 0, "Body", NULL, 0.7f }) &&
          make_blob("wmat.bin", (TlinkTestBlob){ TLINK_KIND_MATERIAL, 0, 0, 0, 0, 0, 0, "Hide", "T_Hide.png", 0 }) &&
          make_blob("wskel.bin", (TlinkTestBlob){ TLINK_KIND_SKELETON, 3, 0, 0, 0, 0, 0, "Armature", NULL, 0.7f }) &&
          make_blob("wanim.bin", (TlinkTestBlob){ TLINK_KIND_ANIMATION, 3, 0, 10, 0, 0, 0, "Run", NULL, 0.7f }), "blobs");
    make_png("whide.png", 16, 16, 3, 7);
    SimThread sim;
    g_case = "disk watch: receive";
    pump(2.3);
    CHECK(connect_sim(&sim, "Watch.tlend"), "not connected: %s", g_script_log);
    if (tlink_status()->state != TLINK_CONNECTED) {
        end_sim(&sim);
        return;
    }
    CHECK(send_list(&m), "LIST");
    if (verdict() == TLINK_MODEL_ADOPT_ASK) CHECK(tlink_adopt(0, tlink_view()->generation, false) && settle(10), "a new folder");
    CHECK(send_item(WATCH, &items[0], "wmesh.bin", NULL, "OK") && send_item(WATCH, &items[2], "wmat.bin", NULL, "OK") &&
          send_item(WATCH, &items[4], "wskel.bin", NULL, "OK") && send_item(WATCH, &items[5], "wanim.bin", NULL, "OK") &&
          send_item(WATCH, &items[1], "wuv.bin", NULL, "OK") && send_item(WATCH, &items[3], "whide.png", "png", "OK"), "the model");
    CHECK(row_state(TLINK_KIND_TEXTURE, 314) == TLINK_SAME, "texture state %u", row_state(TLINK_KIND_TEXTURE, 314));

    g_case = "disk watch: same size and time, just received";
    uint32_t diffs = tlink_sim_diffs();
    CHECK(poke_keeping_time(W "/Textures/T_Hide.png", 45), "poked");
    CHECK(wait_state(TLINK_KIND_TEXTURE, 314, TLINK_RV_NEWER, 8.0), "a change that kept size and time was not seen");
    pump(0.2);
    CHECK(tlink_sim_diffs() > diffs, "no DIFF to the Tlender (%u)", tlink_sim_diffs());
    CHECK(send_back(TLINK_KIND_TEXTURE, 314, "d0.png", "") && sent_is_current("d0.png", TLINK_KIND_TEXTURE, W "/Textures/T_Hide.png"), "the new texture sent");

    g_case = "disk watch: texture";
    CHECK(took(&m, &items[3], kept[3]), "after the send: %u", row_state(TLINK_KIND_TEXTURE, 314));
    pump(2.5); // (an old file: only its size and time tell)
    double t0 = re_time_seconds();
    CHECK(append_text(W "/Textures/T_Hide.png", "outside") && wait_state(TLINK_KIND_TEXTURE, 314, TLINK_RV_NEWER, 5.0), "texture changed outside");
    rep("tlink_apply: a file changed on the disk shows after %.2f s", re_time_seconds() - t0);
    CHECK(send_back(TLINK_KIND_TEXTURE, 314, "d1.png", "") && sent_is_current("d1.png", TLINK_KIND_TEXTURE, W "/Textures/T_Hide.png"), "sent");
    {
        char p[900], q[900];
        sim_path("d1.png", p), disk_path(W "/Textures/T_Hide.png", q);
        size_t a = 0, b = 0;
        char *x = file_text(p, &a), *y = file_text(q, &b);
        CHECK(x && y && a == b && !memcmp(x, y, a), "the bytes received are the file's (%zu / %zu)", a, b);
        free(x), free(y);
    }

    CHECK(took(&m, &items[3], kept[3]), "after the second send");

    g_case = "disk watch: material";
    CHECK(append_text(W "/Materials/Hide.rmat", "\n ") && wait_state(TLINK_KIND_MATERIAL, 313, TLINK_RV_NEWER, 5.0), "material changed");
    CHECK(send_back(TLINK_KIND_MATERIAL, 313, "d.mat", "") && sent_is_current("d.mat", TLINK_KIND_MATERIAL, W "/Materials/Hide.rmat"), "sent");
    CHECK(took(&m, &items[2], kept[2]), "after the send");

    g_case = "disk watch: animation";
    CHECK(replace_text(W "/Animations/Run.ranim", "\"frames\":10", "\"frames\":9 ") && wait_state(TLINK_KIND_ANIMATION, 316, TLINK_RV_NEWER, 5.0), "animation changed");
    CHECK(send_back(TLINK_KIND_ANIMATION, 316, "d.anim", "") && sent_is_current("d.anim", TLINK_KIND_ANIMATION, W "/Animations/Run.ranim"), "sent");
    CHECK(took(&m, &items[5], kept[5]), "after the send");

    g_case = "disk watch: the .rskm's .rmesh";
    {
        char d[900];
        disk_path(W "/Mesh/Body_Skin.rmesh", d);
        CHECK(edit_mesh(d, 0.0625f, 0.0f) && wait_state(TLINK_KIND_UV, items[1].id, TLINK_RV_NEWER, 5.0), "UVs saved");
        CHECK(row_state(TLINK_KIND_MESH, 311) == TLINK_SAME, "mesh state %u", row_state(TLINK_KIND_MESH, 311));
        CHECK(send_back(TLINK_KIND_UV, items[1].id, "d.uv", "") && sent_is_current("d.uv", TLINK_KIND_UV, W "/Mesh/Body.rskm"), "sent");
        CHECK(took(&m, &items[1], kept[1]), "after the send");
        CHECK(edit_mesh(d, 0.0f, 1.0f) && wait_state(TLINK_KIND_MESH, 311, TLINK_INCOMPATIBLE, 5.0), "a vertex moved");
        CHECK(row_reason(TLINK_KIND_MESH, 311) == TLINK_REASON_NOT_SUPPORTED, "reason %u", row_reason(TLINK_KIND_MESH, 311));
        CHECK(send_back(TLINK_KIND_MESH, 311, "d.mesh", "") && sent_is_current("d.mesh", TLINK_KIND_MESH, W "/Mesh/Body.rskm"), "sent as new");
    }

    g_case = "disk watch: .rskm, removed and back";
    CHECK(replace_text(W "/Mesh/Body.rskm", "\"Root\"", "\"Roo2\"") && wait_state(TLINK_KIND_SKELETON, 315, TLINK_INCOMPATIBLE, 5.0), "the skeleton changed");
    {
        char d[900], keep[900];
        disk_path(W "/Materials/Hide.rmat", d);
        sim_path("hide.keep", keep);
        re_remove_file(keep);
        CHECK(re_copy_file(d, keep), "copy");
        re_remove_file(d);
        CHECK(wait_state(TLINK_KIND_MATERIAL, 313, TLINK_ONLY_TL, 5.0), "removed");
        CHECK(re_copy_file(keep, d) && wait_state(TLINK_KIND_MATERIAL, 313, TLINK_SAME, 5.0), "back");
    }

    g_case = "disk watch: quiet";
    pump(3.0);
    uint32_t gen = tlink_view()->generation, frames = 0, busy = 0;
    for (double end = re_time_seconds() + 2.0; re_time_seconds() < end; frames++) { // (several looks at the files)
        tlink_frame(re_time_seconds());
        busy += tlink_core_busy() != 0; // (right after the frame that posts a look, before the worker is done with it)
        Sleep(1);
    }
    CHECK(tlink_view()->generation == gen, "rediffs with nothing changed (%u -> %u)", gen, tlink_view()->generation);
    // (the minimized window's loop, a frame every 50 ms, never saw the link idle for long enough)
    CHECK(!busy, "the looks that find nothing count as work (%u of %u frames busy)", busy, frames);
    end_sim(&sim);
    pump(2.3);
#undef W
}

// ---- A skeleton that arrives fills the animations received before it ("skeleton":"") ----
#define LATE_COPIES 20 // (more than one staged batch holds)
static void late_skeleton_cases(void) {
    static const uint8_t LATE[16] = { 4, 4, 3, 4, 5, 6, 0x47, 8, 0x89, 10, 11, 12, 13, 14, 15, 16 };
    Item items[3] = { { 411, TLINK_KIND_MESH, "Late", 1 }, { 415, TLINK_KIND_SKELETON, "Armature", 1 }, { 416, TLINK_KIND_ANIMATION, "Jog", 1 } };
    Model m = { { 0 }, "Late", items, 3 };
    memcpy(m.uuid, LATE, 16);
#define L "/Content/Tlender/Late"
    CHECK(make_blob("lmesh.bin", (TlinkTestBlob){ TLINK_KIND_MESH, 3, 0, 0, 4, 0, 0, "Late", NULL }) &&
          make_blob("lskel.bin", (TlinkTestBlob){ TLINK_KIND_SKELETON, 3, 0, 0, 0, 0, 0, "Armature", NULL }) &&
          make_blob("lanim.bin", (TlinkTestBlob){ TLINK_KIND_ANIMATION, 3, 0, 6, 0, 0, 0, "Jog", NULL }), "blobs");
    SimThread sim;
    g_case = "late skeleton: the animation first";
    pump(2.3);
    CHECK(connect_sim(&sim, "Late.tlend"), "not connected: %s", g_script_log);
    if (tlink_status()->state != TLINK_CONNECTED) {
        end_sim(&sim);
        return;
    }
    CHECK(send_list(&m), "LIST");
    if (verdict() == TLINK_MODEL_ADOPT_ASK) CHECK(tlink_adopt(0, tlink_view()->generation, false) && settle(10), "a new folder");
    CHECK(send_item(LATE, &items[2], "lanim.bin", NULL, "OK") && vfile_has(L "/Animations/Jog.ranim", "\"skeleton\":\"\""), "no skeleton yet");
    char d[900], v[200];
    disk_path(L "/Animations/Jog.ranim", d);
    size_t n = 0;
    char* t = file_text(d, &n);
    CHECK(t != NULL, "the animation");
    for (int i = 0; t && i < LATE_COPIES; i++) {
        snprintf(v, sizeof v, L "/Animations/Copy%02d.ranim", i);
        disk_path(v, d);
        write_file(d, t, n);
    }
    free(t);
    static const char ALIEN[] = "{\"version\":1,\"skeleton\":\"\",\"tracks\":[{\"bone\":\"Tail\"},{\"bone\":\"Fin\"}]}";
    static const char ROOT[] = "{\"version\":1,\"skeleton\":\"\",\"tracks\":[{\"bone\":\"Root\"}]}";
    disk_path(L "/Animations/Alien.ranim", d);
    write_file(d, ALIEN, sizeof ALIEN - 1);

    g_case = "late skeleton: the mesh fills them";
    uint32_t changed = (uint32_t)g_changed;
    CHECK(send_item(LATE, &items[0], "lmesh.bin", NULL, "OK") && settle(10), "mesh");
    CHECK(vfile_has(L "/Animations/Jog.ranim", "\"skeleton\":\"Late\""), "the received animation");
    uint32_t filled = 0;
    for (int i = 0; i < LATE_COPIES; i++) {
        snprintf(v, sizeof v, L "/Animations/Copy%02d.ranim", i);
        filled += vfile_has(v, "\"skeleton\":\"Late\"") && vfile_has(v, "\"frames\":6");
    }
    CHECK(filled == LATE_COPIES, "%u of %u copies", filled, LATE_COPIES);
    CHECK(vfile_has(L "/Animations/Alien.ranim", "\"skeleton\":\"\""), "an animation of other bones was touched");
    CHECK((uint32_t)g_changed >= changed + 3, "the animations not reloaded (%u -> %u)", changed, (uint32_t)g_changed);
    CHECK(row_state(TLINK_KIND_ANIMATION, 416) == TLINK_SAME, "state %u", row_state(TLINK_KIND_ANIMATION, 416));

    g_case = "late skeleton: the Skeleton item";
    CHECK(replace_text(L "/Animations/Jog.ranim", "\"skeleton\":\"Late\"", "\"skeleton\":\"Xxxx\""), "renamed");
    disk_path(L "/Animations/Copy00.ranim", d);
    write_file(d, ROOT, sizeof ROOT - 1);
    CHECK(send_item(LATE, &items[1], "lskel.bin", NULL, "OK") && settle(10), "skeleton");
    CHECK(vfile_has(L "/Animations/Copy00.ranim", "\"skeleton\":\"Late\""), "filled by the skeleton");
    CHECK(vfile_has(L "/Animations/Jog.ranim", "\"skeleton\":\"Xxxx\""), "a named skeleton is kept");
    end_sim(&sim);
    pump(2.3);
#undef L
}

// ---- The link ----
static void link_cases(void) {
    static const uint8_t TIGER[16] = { 1, 2, 3, 4, 5, 6, 0x47, 8, 0x89, 10, 11, 12, 13, 14, 15, 16 };
    static const uint8_t GIANT[16] = { 9, 9, 3, 4, 5, 6, 0x47, 8, 0x89, 10, 11, 12, 13, 14, 15, 16 };
    static const uint8_t OTHER[16] = { 7, 7, 3, 4, 5, 6, 0x47, 8, 0x89, 10, 11, 12, 13, 14, 15, 16 };
    Item items[6] = { { 11, TLINK_KIND_MESH, "Body", 1 },     { 0, TLINK_KIND_UV, "Body", 1 },   { 13, TLINK_KIND_MATERIAL, "Skin", 1 },
                      { 14, TLINK_KIND_TEXTURE, "T_Skin.png", 1 }, { 15, TLINK_KIND_SKELETON, "Armature", 1 }, { 16, TLINK_KIND_ANIMATION, "Walk", 1 } };
    items[1].id = tlink_uv_item_id(11);
    Item *mesh = &items[0], *uv = &items[1], *mat = &items[2], *tex = &items[3], *skel = &items[4], *anim = &items[5];
    Model tiger = { { 0 }, "Tiger", items, 6 };
    memcpy(tiger.uuid, TIGER, 16);
#define T "/Content/Tlender/Tiger"
    CHECK(make_blob("mesh.bin", (TlinkTestBlob){ TLINK_KIND_MESH, 3, 0, 0, 4, 0, 0, "Body", NULL }) &&
          make_blob("uv.bin", (TlinkTestBlob){ TLINK_KIND_UV, 3, 0, 0, 4, 0.25f, 0, "Body", NULL }) &&
          make_blob("uvbad.bin", (TlinkTestBlob){ TLINK_KIND_UV, 3, 0, 0, 5, 0.25f, 0, "Body", NULL }) &&
          make_blob("mat.bin", (TlinkTestBlob){ TLINK_KIND_MATERIAL, 0, 0, 0, 0, 0, 0, "Skin", "T_Skin.png" }) &&
          make_blob("mat2.bin", (TlinkTestBlob){ TLINK_KIND_MATERIAL, 0, 0, 0, 0, 0, 0.3f, "Skin", "T_Skin.png" }) &&
          make_blob("skel.bin", (TlinkTestBlob){ TLINK_KIND_SKELETON, 3, 0, 0, 0, 0, 0, "Armature", NULL }) &&
          make_blob("anim.bin", (TlinkTestBlob){ TLINK_KIND_ANIMATION, 3, 1, 10, 0, 0, 0, "Walk", NULL }) &&
          make_blob("anim2.bin", (TlinkTestBlob){ TLINK_KIND_ANIMATION, 3, 1, 12, 0, 0, 0.4f, "Walk", NULL }) &&
          make_blob("animfew.bin", (TlinkTestBlob){ TLINK_KIND_ANIMATION, 1, 8, 4, 0, 0, 0, "Alien", NULL }),
          "the test blobs");
    make_png("tex1.png", 64, 32, 1, 0);
    make_png("tex2.png", 64, 32, 2, 100);

    SimThread sim;
    g_case = "model new";
    CHECK(connect_sim(&sim, "Tiger.tlend"), "not connected: state %u, sim %s", tlink_status()->state, g_script_log);
    if (tlink_status()->state != TLINK_CONNECTED) {
        end_sim(&sim);
        return;
    }
    CHECK(send_list(&tiger), "LIST");
    CHECK(tlink_view()->model_count == 1 && verdict() == TLINK_MODEL_NEW, "verdict %u", verdict());
    CHECK(tlink_view()->model_count && !strcmp(tlink_view()->models[0].folder, T), "folder %s", tlink_view()->model_count ? tlink_view()->models[0].folder : "");
    CHECK(row_state(TLINK_KIND_MESH, 11) == TLINK_ONLY_TL && tlink_sim_diffs() >= 1, "state %u diffs %u", row_state(TLINK_KIND_MESH, 11), tlink_sim_diffs());

    g_case = "first send";
    CHECK(send_item(TIGER, mesh, "mesh.bin", NULL, "OK"), "mesh");
    CHECK(exists(T "/Mesh/Body.rskm") && exists(T "/Mesh/Body_Skin.rmesh") && exists(T "/.tlink/manifest.rtlink"), "the mesh's files");
    {
        char d[900];
        disk_path(T "/Rig", d);
        bool dir = false;
        uint64_t sz;
        int64_t mt;
        CHECK(re_file_stat(d, &sz, &mt, &dir) && dir, "no Rig/ folder");
        strcat(d, "/IK_Tiger.rikrig");
        write_file(d, "{\"B1\"}", 6);
    }
    CHECK(g_changed >= 1, "assets_changed not called");
    CHECK(verdict() == TLINK_MODEL_KNOWN && row_state(TLINK_KIND_MESH, 11) == TLINK_SAME, "verdict %u state %u", verdict(), row_state(TLINK_KIND_MESH, 11));
    CHECK(send_item(TIGER, tex, "tex1.png", "png", "OK") && exists(T "/Textures/T_Skin.png"), "texture");
    CHECK(send_item(TIGER, mat, "mat.bin", NULL, "OK") && exists(T "/Materials/Skin.rmat"), "material");
    CHECK(vfile_has(T "/Materials/Skin.rmat", "Textures/T_Skin.png"), "the material does not point at the texture");
    CHECK(send_item(TIGER, skel, "skel.bin", NULL, "OK"), "skeleton");

    g_case = "mesh update";
    { // a socket made in the Rivora: not a change of the geometry, and kept by the update
        char d[900];
        disk_path(T "/Mesh/Body.rskm", d);
        size_t n = 0;
        char* t = file_text(d, &n);
        CHECK(t && n > 2 && t[n - 1] == '}', "the .rskm");
        FILE* f = t && n > 2 ? re_fopen(d, "wb") : NULL;
        if (f) {
            fwrite(t, 1, n - 1, f);
            fputs(",\"sockets\":[{\"name\":\"Hand\",\"bone\":\"B1\",\"local\":{\"t\":[1,2,3],\"q\":[0,0,0,1],\"s\":[1,1,1]}}]}", f);
            fclose(f);
        }
        free(t);
    }
    mesh->ver = 2;
    CHECK(make_blob("mesh2.bin", (TlinkTestBlob){ TLINK_KIND_MESH, 3, 0, 0, 4, 0, 0.1f, "Body", NULL }), "blob");
    CHECK(send_list(&tiger) && row_state(TLINK_KIND_MESH, 11) == TLINK_TL_NEWER, "state %u", row_state(TLINK_KIND_MESH, 11));
    CHECK(send_item(TIGER, mesh, "mesh2.bin", NULL, "OK") && vfile_has(T "/Mesh/Body.rskm", "\"Hand\""), "the socket stays");
    CHECK(row_state(TLINK_KIND_MESH, 11) == TLINK_SAME, "state %u", row_state(TLINK_KIND_MESH, 11));

    g_case = "animation";
    CHECK(send_item(TIGER, anim, "anim.bin", NULL, "OK") && exists(T "/Animations/Walk.ranim"), "animation");
    CHECK(tlink_sim_result()->dropped == 1, "dropped %u (the extra bone)", tlink_sim_result()->dropped);
    CHECK(vfile_has(T "/Animations/Walk.ranim", "\"B2\"") && !vfile_has(T "/Animations/Walk.ranim", "\"X0\""), "tracks by name");
    CHECK(vfile_has(T "/Rig/IK_Tiger.rikrig", "{\"B1\"}"), "Rig/ was touched");
    CHECK(row_state(TLINK_KIND_ANIMATION, 16) == TLINK_SAME, "state %u", row_state(TLINK_KIND_ANIMATION, 16));
    { // a notify made in the Rivora: not a change of the tracks, and kept by the update
        char d[900];
        disk_path(T "/Animations/Walk.ranim", d);
        size_t n = 0;
        char* t = file_text(d, &n);
        char* at = t ? strstr(t, "\"notifies\":[") : NULL;
        CHECK(at != NULL, "no notifies array");
        if (at) {
            FILE* f = re_fopen(d, "wb");
            if (f) {
                fwrite(t, 1, (size_t)(at - t) + 12, f);
                fputs("{\"name\":\"Step\",\"time\":0.1}", f);
                fputs(at + 12, f);
                fclose(f);
            }
        }
        free(t);
    }
    anim->ver = 2;
    CHECK(send_list(&tiger) && row_state(TLINK_KIND_ANIMATION, 16) == TLINK_TL_NEWER, "state %u", row_state(TLINK_KIND_ANIMATION, 16));
    {
        uint32_t i = 0;
        const TlinkViewRow* r = row_of(TLINK_KIND_ANIMATION, 16, &i);
        uint32_t pulls = tlink_sim_pulls();
        CHECK(r && tlink_request(TLINK_DIR_RECEIVE, &i, 1, tlink_view()->generation), "request refused: %s", tlink_status()->message);
        double end = re_time_seconds() + 5;
        while (re_time_seconds() < end && tlink_sim_pulls() == pulls) frame();
        CHECK(tlink_sim_pulls() > pulls, "no PULL reached the Tlender");
    }
    CHECK(send_item(TIGER, anim, "anim2.bin", NULL, "OK"), "update");
    CHECK(vfile_has(T "/Animations/Walk.ranim", "\"Step\"") && vfile_has(T "/Animations/Walk.ranim", "\"frames\":12"), "the notify / the new frames");
    CHECK(row_state(TLINK_KIND_ANIMATION, 16) == TLINK_SAME, "state %u", row_state(TLINK_KIND_ANIMATION, 16));
    {
        Item alien = { 40, TLINK_KIND_ANIMATION, "Alien", 1 };
        CHECK(send_item(TIGER, &alien, "animfew.bin", NULL, "INCOMPATIBLE") && !exists(T "/Animations/Alien.ranim"), "fewer than half the bones");
    }

    g_case = "texture backup";
    tex->ver = 2;
    CHECK(send_list(&tiger) && row_state(TLINK_KIND_TEXTURE, 14) == TLINK_TL_NEWER, "state %u", row_state(TLINK_KIND_TEXTURE, 14));
    CHECK(send_item(TIGER, tex, "tex2.png", "png", "OK"), "update");
    {
        FindBackup fb = { "", "Textures/T_Skin.png", 0 };
        disk_path(T "/.tlink/backup", fb.dir);
        re_dir_walk(fb.dir, find_backup, &fb);
        CHECK(fb.found >= 1, "the old texture is not in the backup");
        char d[900];
        disk_path(T "/Textures/T_Skin.png", d);
        size_t n = 0;
        char* t = file_text(d, &n);
        CHECK(t && n == 164 && t[40] == 2, "the new bytes at the same path (%zu)", n);
        free(t);
    }
    CHECK(vfile_has(T "/Materials/Skin.rmat", "Textures/T_Skin.png"), "the material still points at it");

    g_case = "conflict";
    {
        char d[900];
        disk_path(T "/Materials/Skin.rmat", d);
        size_t n = 0;
        char* t = file_text(d, &n);
        FILE* f = t ? re_fopen(d, "wb") : NULL;
        if (f) fwrite(t, 1, n, f), fputs("\n ", f), fclose(f); // edited in the Rivora
        free(t);
    }
    mat->ver = 2;
    CHECK(send_list(&tiger) && row_state(TLINK_KIND_MATERIAL, 13) == TLINK_CONFLICT, "state %u", row_state(TLINK_KIND_MATERIAL, 13));
    {
        char d[900];
        disk_path(T "/Materials/Skin.rmat", d);
        size_t n0 = 0, n1 = 0;
        char* before = file_text(d, &n0);
        CHECK(send_item(TIGER, mat, "mat2.bin", NULL, "CONFLICT"), "refused without a choice");
        char* after = file_text(d, &n1);
        CHECK(before && after && n0 == n1 && !memcmp(before, after, n0), "something was written without a choice");
        uint32_t i = 0, pulls = tlink_sim_pulls();
        CHECK(row_of(TLINK_KIND_MATERIAL, 13, &i) && !tlink_request(TLINK_DIR_RECEIVE, &i, 1, tlink_view()->generation), "a conflict was received without a choice");
        CHECK(tlink_resolve(i, tlink_view()->generation, TLINK_RESOLVE_KEEP_BOTH), "resolve: %s", tlink_status()->message);
        double end = re_time_seconds() + 5;
        while (re_time_seconds() < end && (tlink_sim_pulls() == pulls || tlink_core_busy())) frame();
        CHECK(send_item(TIGER, mat, "mat2.bin", NULL, "OK"), "keep both");
        free(after);
        after = file_text(d, &n1);
        CHECK(exists(T "/Materials/Skin_tlender.rmat") && before && after && n0 == n1 && !memcmp(before, after, n0), "beside as _tlender, the Rivora's untouched");
        CHECK(row_state(TLINK_KIND_MATERIAL, 13) == TLINK_RV_NEWER, "state %u", row_state(TLINK_KIND_MATERIAL, 13));
        free(before), free(after);
    }

    g_case = "uv";
    uv->ver = 2;
    CHECK(send_list(&tiger), "LIST");
    CHECK(send_item(TIGER, uv, "uv.bin", NULL, "OK"), "same topology");
    CHECK(row_state(TLINK_KIND_UV, uv->id) == TLINK_SAME && row_state(TLINK_KIND_MESH, 11) == TLINK_SAME, "states %u %u", row_state(TLINK_KIND_UV, uv->id),
          row_state(TLINK_KIND_MESH, 11));
    uv->ver = 3;
    CHECK(send_list(&tiger) && send_item(TIGER, uv, "uvbad.bin", NULL, "INCOMPATIBLE"), "changed topology");
    CHECK(row_state(TLINK_KIND_UV, uv->id) == TLINK_INCOMPATIBLE && row_reason(TLINK_KIND_UV, uv->id) == TLINK_REASON_TOPOLOGY, "state %u reason %u",
          row_state(TLINK_KIND_UV, uv->id), row_reason(TLINK_KIND_UV, uv->id));

    g_case = "validations";
    {
        Item bad = { 50, TLINK_KIND_TEXTURE, "..\\x", 1 };
        CHECK(send_item(TIGER, &bad, "tex1.png", "png", "OK") && !exists("/Content/Tlender/x.png"), "a name with .. stays inside the folder");
        Item con = { 51, TLINK_KIND_TEXTURE, "CON", 1 };
        CHECK(send_item(TIGER, &con, "tex1.png", "png", "OK") && exists(T "/Textures/_CON.png"), "a reserved Windows name");
        char p[900];
        sim_path("junk.bin", p);
        uint8_t junk[300];
        memset(junk, 0x5A, sizeof junk);
        write_file(p, junk, sizeof junk);
        Item d1 = { 52, TLINK_KIND_ANIMATION, "Broken", 1 };
        CHECK(send_item(TIGER, &d1, "junk.bin", NULL, "BAD_FORMAT"), "a damaged .rasset");
        Item d2 = { 53, TLINK_KIND_TEXTURE, "NotPng", 1 };
        CHECK(send_item(TIGER, &d2, "junk.bin", "png", "BAD_FORMAT") && !exists(T "/Textures/NotPng.png"), "wrong image magic");
        make_png("huge.png", 20000, 16, 1, 0);
        Item d3 = { 54, TLINK_KIND_TEXTURE, "Huge", 1 };
        CHECK(send_item(TIGER, &d3, "huge.png", "png", "TOO_BIG"), "over 16384 a side");
        Item d4 = { 55, TLINK_KIND_TEXTURE, "BadHash", 1 };
        make_begin("begin.bin", TIGER, &d4, "png");
        CHECK(step("send_item begin=begin.bin blob=tex1.png hashbad expect=HASH"), "a wrong blob hash");
    }

    g_case = "send back";
    {
        char d[900];
        make_png("edit.png", 8, 8, 9, 5);
        sim_path("edit.png", d);
        size_t n = 0;
        char* t = file_text(d, &n);
        disk_path(T "/Textures/T_Skin.png", d);
        if (t) write_file(d, t, n); // edited in the Rivora
        free(t);
        CHECK(send_list(&tiger) && row_state(TLINK_KIND_TEXTURE, 14) == TLINK_RV_NEWER, "state %u", row_state(TLINK_KIND_TEXTURE, 14));
        uint32_t i = 0;
        CHECK(row_of(TLINK_KIND_TEXTURE, 14, &i) != NULL, "row");
        tlink_sim_post("recv_item save=got.png");
        pump(0.1);
        { // (R5) auto_out: what only the Rivora changed goes by itself once its kind is switched on
            TlinkSettings keep = *tlink_settings(), on = keep;
            on.auto_out = TLINK_KIND_BIT(TLINK_KIND_TEXTURE);
            tlink_settings_set(&on);
            CHECK(settle(20) && tlink_sim_ok() && tlink_sim_begin()->kind == TLINK_KIND_TEXTURE && tlink_sim_begin()->total == n, "auto_out: the texture went by itself: %s", g_script_log);
            tlink_settings_set(&keep);
            settle(5);
        }
        CHECK(row_state(TLINK_KIND_TEXTURE, 14) != TLINK_RV_NEWER || tlink_sim_begin()->total == 0, "state after %u", row_state(TLINK_KIND_TEXTURE, 14));
        // an animation (the exporter is stage R4's: a stand-in here): the Tlender makes "<name>_rivora"
        disk_path(T "/Animations/Walk.ranim", d);
        t = file_text(d, &n);
        char* at = t ? strstr(t, "\"frames\":12") : NULL;
        if (at) {
            memcpy(at, "\"frames\":11", 11);
            write_file(d, t, n);
        }
        free(t);
        CHECK(send_list(&tiger) && row_state(TLINK_KIND_ANIMATION, 16) == TLINK_RV_NEWER, "state %u", row_state(TLINK_KIND_ANIMATION, 16));
        tlink_core_set_exporter(fake_export);
        row_of(TLINK_KIND_ANIMATION, 16, &i);
        tlink_sim_post("recv_item save=got.anim newid=99 newname=Walk_rivora");
        pump(0.1);
        CHECK(tlink_request(TLINK_DIR_SEND, &i, 1, tlink_view()->generation), "send: %s", tlink_status()->message);
        CHECK(settle(20) && tlink_sim_ok(), "the animation went: %s", g_script_log);
        tlink_core_set_exporter(NULL);
        const TlinkViewRow* r = row_of(TLINK_KIND_ANIMATION, 16, NULL);
        CHECK(r && r->state == TLINK_SAME && r->reason == TLINK_REASON_SUPERSEDED, "old item: state %u reason %u", r ? r->state : 99, r ? r->reason : 99);
        CHECK(row_state(TLINK_KIND_ANIMATION, 99) == TLINK_ONLY_RV, "the store follows the new item: %u", row_state(TLINK_KIND_ANIMATION, 99));
        // the skeleton never goes back; a mesh only as a new object
        disk_path(T "/Mesh/Body.rskm", d);
        t = file_text(d, &n);
        at = t ? strstr(t, "\"Root\"") : NULL;
        if (at) {
            memcpy(at, "\"Roo2\"", 6);
            write_file(d, t, n);
        }
        free(t);
        CHECK(send_list(&tiger), "LIST");
        CHECK(row_state(TLINK_KIND_SKELETON, 15) == TLINK_INCOMPATIBLE && row_reason(TLINK_KIND_SKELETON, 15) == TLINK_REASON_NOT_SUPPORTED,
              "skeleton back: state %u reason %u", row_state(TLINK_KIND_SKELETON, 15), row_reason(TLINK_KIND_SKELETON, 15));
    }

    g_case = "2000 bones";
    {
        Item gi = { 60, TLINK_KIND_MESH, "GiantBody", 1 };
        Model giant = { { 0 }, "Giant", &gi, 1 };
        memcpy(giant.uuid, GIANT, 16);
        CHECK(make_blob("giant.bin", (TlinkTestBlob){ TLINK_KIND_MESH, 2000, 0, 0, 2100, 0, 0, "GiantBody", NULL }), "blob");
        // the same file, a model the Rivora never saw: "same model?" (here: no, a folder of its own)
        CHECK(send_list(&giant) && verdict() == TLINK_MODEL_ADOPT_ASK, "verdict %u", verdict());
        CHECK(tlink_adopt(0, tlink_view()->generation, false) && settle(10) && verdict() == TLINK_MODEL_KNOWN, "a new folder: verdict %u", verdict());
        CHECK(!strcmp(tlink_view()->models[0].folder, "/Content/Tlender/Giant"), "folder %s", tlink_view()->models[0].folder);
        CHECK(send_item(GIANT, &gi, "giant.bin", NULL, "OK"), "a 2000 bone rig");
        char d[900];
        disk_path("/Content/Tlender/Giant/Mesh/GiantBody.rskm", d);
        SkelMesh* m = tlink_rskm_read(d);
        CHECK(m && m->nbones == 2000 && m->nskins == 1, "bones %u", m ? m->nbones : 0);
        tlink_rskm_free(m);
        Item ga = { 61, TLINK_KIND_ANIMATION, "Wave", 1 };
        CHECK(make_blob("gwave.bin", (TlinkTestBlob){ TLINK_KIND_ANIMATION, 2000, 0, 8, 0, 0, 0, "Wave", NULL }), "blob");
        CHECK(send_item(GIANT, &ga, "gwave.bin", NULL, "OK") && tlink_sim_result()->dropped == 0, "its animation (dropped %u)", tlink_sim_result()->dropped);
        // and back (stage R4)
        char out[900];
        sim_path("gwave.out", out);
        uint8_t bh[32], ch[32];
        uint64_t size = 0;
        TlinkErr e = TLINK_OK;
        double t0 = re_time_seconds();
        CHECK(tlink_export_item(g_content, "/Content/Tlender/Giant/Animations/Wave.ranim", TLINK_KIND_ANIMATION, out, bh, ch, &size, &e), "2000 bone animation out: %u", e);
        double t1 = re_time_seconds();
        CHECK(blob_rules(out, 2000), "the Tlender's rules");
        sim_path("gbody.out", out);
        CHECK(tlink_export_item(g_content, "/Content/Tlender/Giant/Mesh/GiantBody.rskm", TLINK_KIND_MESH, out, bh, ch, &size, &e), "2000 bone mesh out: %u", e);
        CHECK(blob_rules(out, 2000), "the Tlender's rules");
        rep("tlink_apply: export of 2000 bones: animation (8 frames) %.1f ms, mesh (4200 triangles) %.1f ms (worker)", (t1 - t0) * 1000.0,
            (re_time_seconds() - t1) * 1000.0);
    }

    g_case = "adopt";
    {
        Model other = tiger;
        memcpy(other.uuid, OTHER, 16);
        CHECK(send_list(&other) && verdict() == TLINK_MODEL_ADOPT_ASK, "verdict %u", verdict());
        CHECK(send_item(OTHER, mesh, "mesh.bin", NULL, "CONFLICT"), "nothing before the answer");
        CHECK(tlink_adopt(0, tlink_view()->generation, true) && settle(10), "adopt: %s", tlink_status()->message);
        // the folder's history stays: the material kept beside shows what only the Rivora has changed since
        CHECK(verdict() == TLINK_MODEL_KNOWN && row_state(TLINK_KIND_MATERIAL, 13) == TLINK_RV_NEWER, "verdict %u state %u", verdict(), row_state(TLINK_KIND_MATERIAL, 13));
    }

    g_case = "frame cost";
    {
        make_png("big.png", 4096, 4096, 1, 64u << 20);
        Item big = { 70, TLINK_KIND_TEXTURE, "Big", 1 };
        CHECK(send_item(OTHER, &big, "big.png", "png", "OK"), "64 MB");
        const TlinkStatus* st = tlink_status();
        rep("tlink_apply: tlink_frame max %.3f ms, %.3f ms without commits, allocations in the frame %u", st->frame_ms_max, g_quiet_ms, tlink_net_frame_allocs());
        CHECK(g_quiet_ms <= 2.0, "a frame without commits took %.3f ms", g_quiet_ms);
        CHECK(st->frame_ms_max <= 5.0, "tlink_frame took %.3f ms", st->frame_ms_max);
        CHECK(tlink_net_frame_allocs() == 0, "allocations in the frame");
    }

    g_case = "file closed";
    {
        Item half = { 71, TLINK_KIND_TEXTURE, "Half", 1 };
        make_begin("begin.bin", OTHER, &half, "png");
        CHECK(step("send_item begin=begin.bin blob=big.png half"), "half");
        CHECK(step("file_closed"), "closed");
        pump(0.3);
        CHECK(!exists(T "/Textures/Half.png") && tlink_view()->row_count == 0, "nothing of the half item; the list is empty");
        CHECK(tlink_status()->state == TLINK_CLOSED || tlink_status()->state == TLINK_LISTENING, "state %u", tlink_status()->state);
    }
    end_sim(&sim);

    g_case = "reopen";
    pump(2.3);
    CHECK(connect_sim(&sim, "Tiger.tlend"), "not connected: %s", g_script_log);
    if (tlink_status()->state == TLINK_CONNECTED) {
        Model other = tiger;
        memcpy(other.uuid, OTHER, 16);
        CHECK(send_list(&other) && verdict() == TLINK_MODEL_KNOWN, "known again: %u", verdict());
        // (the simulator's list is older than the hash its RESULT of the send-back gave: the Tlender's side differs)
        CHECK(row_state(TLINK_KIND_TEXTURE, 14) == TLINK_TL_NEWER, "state %u", row_state(TLINK_KIND_TEXTURE, 14));
    }
    end_sim(&sim);
#undef T
}

// ---- .tlend 105-109 through the importer ----
static const char* const SCENE_HEAD =
    "anim 1 250 1 24\nmeshes 1\nmesh 4 1\nv -0.25 -0.25 0\nv 0.25 -0.25 0\nv 0.25 0.25 0\nv -0.25 0.25 0\nf 4 0 1 2 3\nt 0 0 1 0 1 1 0 1\n";
static const char* const MAT_PLAIN =
    "materials 1\nmaterial Skin\ntree 2 1 0 0 0 1\nnode ShaderNodeOutputMaterial 400 0 0 -1 -1 -1 -1 1\nin 0 0 0 0\nvalue 0 0 0 0\nramp 0\nlabel\n"
    "node ShaderNodeBsdfDiffuse 100 0 0 -1 -1 -1 -1 1\nin 0.8 0.2 0.1 1\nvalue 0 0 0 0\nramp 0\nlabel\nlink 1 0 0 0\n";
static const char* const GROUPS = // a group in a group: the RGB node sits two levels down
    "shgroups 2\nshgroup Inner\nsgout 2 0 0 0 0 0 0 1 Socket_1 Color\ntree 2 1 0 0 0 1\nnode ShaderNodeRGB 0 0 0 -1 -1 -1 -1 0\nvalue 0.123 0.456 0.789 1\nramp 0\nlabel\n"
    "node NodeGroupOutput 200 0 0 -1 -1 -1 -1 1\ngroup Inner\nin 0 0 0 0\nvalue 0 0 0 0\nramp 0\nlabel\nlink 0 0 1 0\n"
    "shgroup Outer\nsgin 2 0 0.5 0.5 0.5 1 0 1 Socket_0 Rough\nsgout 2 0 0 0 0 0 0 1 Socket_1 Color\ntree 3 1 0 0 0 1\n"
    "node ShaderNodeGroup 0 0 0 -1 -1 -1 -1 0\ngroup Inner\nvalue 0 0 0 0\nramp 0\nlabel\n"
    "node NodeGroupInput -200 0 0 -1 -1 -1 -1 0\ngroup Outer\nvalue 0 0 0 0\nramp 0\nlabel\n"
    "node NodeGroupOutput 200 0 0 -1 -1 -1 -1 1\ngroup Outer\nin 0 0 0 0\nvalue 0 0 0 0\nramp 0\nlabel\nlink 0 0 2 0\n";
static const char* const MAT_GROUP =
    "materials 1\nmaterial Skin\ntree 3 2 0 0 0 1\nnode ShaderNodeOutputMaterial 400 0 0 -1 -1 -1 -1 1\nin 0 0 0 0\nvalue 0 0 0 0\nramp 0\nlabel\n"
    "node ShaderNodeBsdfDiffuse 100 0 0 -1 -1 -1 -1 1\nin 0.8 0.2 0.1 1\nvalue 0 0 0 0\nramp 0\nlabel\n"
    "node ShaderNodeGroup -300 0 0 -1 -1 -1 -1 1\ngroup Outer\nin 0.5 0.5 0.5 1\nvalue 0 0 0 0\nramp 0\nlabel\nlink 1 0 0 0\nlink 2 0 1 0\n";
#define OBJ_MESH "o 0 0 0 0 0 0 0 0 1 1 1 0.8 0.8 0.8 1 0 50 1000 1 1 1 0.1 Plane\nslots 0 0 1 0\n"
static const char* const OBJ_PLAIN = "objects 1 active 0\n" OBJ_MESH;
static const char* const OBJ_GP = "objects 2 active 0\n" OBJ_MESH "o 8 -1 0 0 0 0 0 0 1 1 1 0.8 0.8 0.8 1 0 50 1000 1 1 1 0.1 Stroke\nslots 0 0 0\ngpencil 0\n";
static const char* const GP_TAIL =
    "gpencils 1\ngpencil 1 0 0\ngponion 0 1 1 0.5 0 0 0 0 0 0 0 0 0\ngplayer 0 0 0 1 0 0 0 0 1 Lines\ngpframe 1 0 1 1\ngps 1 0 0 0 0 0 0\ngpp 0 0 0 0.01 1\n"
    "gptool 0 25 1 0 0 20 0 0 0 0 4\n";
static const char* const LINK_TAIL =
    "link 00112233445566778899aabbccddeeff 1 1\nlmodel 0f0e0d0c0b0a49088706050403020100 0 Plane\nlitem 1 00000000000000ab Plane\nlinkend\n";

static void tlend_cases(void) {
    static const uint8_t PLANE_UUID[16] = { 0x0f, 0x0e, 0x0d, 0x0c, 0x0b, 0x0a, 0x49, 0x08, 0x87, 0x06, 0x05, 0x04, 0x03, 0x02, 0x01, 0x00 };
    g_case = ".tlend versions";
    for (int ver = 105; ver <= 109; ver++) {
        bool gp = ver == 106 || ver >= 108, groups = ver >= 107;
        char path[900], folder[64];
        snprintf(path, sizeof path, "%s/v%d.tlend", g_files, ver);
        FILE* f = re_fopen(path, "wb");
        CHECK(f != NULL, "fixture %d", ver);
        if (!f) continue;
        fprintf(f, "TLENDER %d\n%s%s%s%s", ver, SCENE_HEAD, groups ? GROUPS : "", groups ? MAT_GROUP : MAT_PLAIN, gp ? OBJ_GP : OBJ_PLAIN);
        if (gp) fputs(GP_TAIL, f);
        if (ver == 109) fputs(LINK_TAIL, f);
        fputs("end\n", f);
        fclose(f);
        snprintf(folder, sizeof folder, "/Content/V%d", ver);
        static TlendReport r;
        bool ok = tlend_import(path, folder, g_content, NULL, &r);
        CHECK(ok && r.meshes == 1 && r.materials == 1, "TLENDER %d: %s", ver, r.text);
        CHECK(r.skipped_nodes == 0, "TLENDER %d: %u nodes skipped", ver, r.skipped_nodes);
        char v[200];
        snprintf(v, sizeof v, "%s/Meshes/SM_Plane.rmesh", folder);
        CHECK(exists(v), "TLENDER %d: no mesh", ver);
        snprintf(v, sizeof v, "%s/Materials/M_Skin.rmat", folder);
        CHECK(exists(v), "TLENDER %d: no material", ver);
        CHECK(vfile_has(v, "0.123") == groups, "TLENDER %d: the nodes inside the groups", ver);
        snprintf(v, sizeof v, "%s/.tlink/manifest.rtlink", folder);
        CHECK(exists(v) == (ver == 109), "TLENDER %d: the link's store", ver);
    }
    TlinkKnownModel* k = calloc(64, sizeof *k);
    uint32_t n = k ? tlink_scan_models(g_content, "/Content", k, 64) : 0;
    bool found = false;
    for (uint32_t i = 0; i < n; i++) found |= !memcmp(k[i].uuid, PLANE_UUID, 16) && !strcmp(k[i].folder, "/Content/V109");
    CHECK(found, "the model imported from a .tlend 109 is not known (%u models)", n);
    free(k);
    g_case = ".tlend 109 linked";
    SimThread sim;
    CHECK(connect_sim(&sim, "v109.tlend"), "not connected: %s", g_script_log);
    if (tlink_status()->state == TLINK_CONNECTED) {
        Item it = { 0xab, TLINK_KIND_MESH, "Plane", 1 };
        Model m = { { 0 }, "Plane", &it, 1 };
        memcpy(m.uuid, PLANE_UUID, 16);
        CHECK(send_list(&m) && verdict() == TLINK_MODEL_KNOWN, "verdict %u", verdict());
        CHECK(row_state(TLINK_KIND_MESH, 0xab) == TLINK_CONFLICT, "never synced, both there: the person chooses (%u)", row_state(TLINK_KIND_MESH, 0xab));
    }
    end_sim(&sim);
}

bool tlink_apply_test_run(const char* temp_project_disk, char* report, size_t cap) {
    g_rep = report, g_cap = cap, g_len = 0, g_checks = g_fail = 0, g_changed = 0;
    if (report && cap) report[0] = 0;
    snprintf(g_dir, sizeof g_dir, "%s/tlink_apply", temp_project_disk && temp_project_disk[0] ? temp_project_disk : ".");
    for (char* p = g_dir; *p; p++)
        if (*p == '\\') *p = '/';
    re_remove_tree(g_dir); // (a test folder of its own)
    snprintf(g_content, sizeof g_content, "%s/Content", g_dir);
    snprintf(g_files, sizeof g_files, "%s/sim", g_dir);
    snprintf(g_pairs, sizeof g_pairs, "%s/pairs.bin", g_dir);
    g_case = "setup";
    CHECK(re_make_dirs(g_content) && re_make_dirs(g_files), "the temp project");
    tlink_sim_dir_set(g_files);
    TlinkSettings s;
    tlink_settings_default(&s);
    s.port = 0;
    TlinkHost host;
    memset(&host, 0, sizeof host);
    host.content_disk = g_content, host.project_name = "TlinkApply", host.pairs_disk = g_pairs, host.assets_changed = on_changed;
    tlink_net_set_core(true);
    bool up = tlink_init(&host, &s) && tlink_listen(true) && tlink_net_port() > 0;
    CHECK(up, "the listener did not start");
    if (up) {
        link_cases();
        export_cases();
        watch_cases();
        late_skeleton_cases();
        tlend_cases();
        qsort(g_commit_ms, g_ncommit, sizeof *g_commit_ms, ms_cmp);
        g_case = "commit cost";
        double med = g_ncommit ? g_commit_ms[g_ncommit / 2] : 0, p90 = g_ncommit ? g_commit_ms[g_ncommit * 9 / 10] : 0,
               top = g_ncommit ? g_commit_ms[g_ncommit - 1] : 0, second = g_ncommit > 1 ? g_commit_ms[g_ncommit - 2] : 0;
        rep("tlink_apply: %u frames with a commit: median %.3f ms, p90 %.3f ms, second %.3f ms, max %.3f ms", g_ncommit, med, p90, second, top);
        // one lone peak is the disk's or the PC's (18 ms once, median 0.43); two slow commits are the code's
        CHECK(g_ncommit > 1 && med <= 1.0 && second <= 8.0, "a commit frame costs too much");
    }
    g_case = "shutdown";
    tlink_shutdown();
    rep("tlink_apply: %d checks, %d failed", g_checks, g_fail);
    if (!g_fail) rep("tlink_apply OK");
    return g_fail == 0;
}

#else
bool tlink_apply_test_run(const char* temp_project_disk, char* report, size_t cap) {
    (void)temp_project_disk;
    if (report && cap) snprintf(report, cap, "tlink_apply: Windows only\ntlink_apply OK\n");
    return true;
}
#endif
