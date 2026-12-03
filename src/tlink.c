// (2026-12-02, LINK Rivora <-> Tlender, stage R3) The link's core (tlink.h PART 2): the worker (low priority) that knows
// the models, computes the verdict and the three-way diff (sent to the Tlender as DIFF, shown as TlinkView), stages what
// arrives (tlink_apply.c) and updates the manifests; the main thread only swaps the view, commits staged files (renames)
// and answers. Rings between them are single producer / single consumer: jobs main -> worker, results worker -> main.
// No malloc / free in tlink_frame: the worker builds, the replaced blocks go back to it. One item is applied at a time (the
// next one is staged after the last one's manifest is written). The files behind the rows are watched (size and time,
// every WATCH_S): one changed on the disk, by the editor or outside it, is compared again by itself. No GPU.
#include "tlink_core.h"

#include "anim.h"
#include "io_json.h"
#include "platform.h"
#include "platform_files.h"
#include "re_crypto.h"

#include <ctype.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <time.h>

#define RING 512u
#define SLOTS 4
#define MAX_KNOWN 4096u
#define MAX_SEND 64u
#define MAX_SIB 32
#define FILL_NAME 256
#define WATCH_S 0.5     // how often the rows' files are looked at (worker)
#define WATCH_RACY_S 2  // a time this recent may not tell a second write apart (whole seconds): the bytes are compared

typedef enum JobType {
    J_NONE = 0, J_SETTINGS, J_SESSION, J_FILE, J_RESET, J_LIST, J_DIFF_REQ, J_RECV, J_COMMITTED, J_PULL_IN, J_ASK, J_SENT_IDS, J_XFER_END,
    J_RESULT, J_RESOLVE, J_UNLOCK, J_ADOPT, J_IGNORE, J_FREE, J_WATCH
} JobType;
typedef enum ResType { R_NONE = 0, R_VIEW, R_STAGED, R_SEND, R_MESSAGE } ResType;

typedef struct Msg {
    uint32_t type, request, a, b;
    void* ptr;
    uint32_t len;
    uint8_t d[400];
} Msg;
_Static_assert(sizeof(TlinkSendBegin) <= 400 && sizeof(TlinkResult) <= 400, "msg payload");

typedef struct Ring {
    Msg* m;
    volatile int32_t head, tail;
} Ring;

// An item the person / the rules pointed at
typedef struct ItemKey {
    uint8_t model[16];
    uint64_t item_id;
    uint32_t kind, a; // a: the resolve choice / the model index
    char name[TLINK_NAME_MAX];
} ItemKey;
_Static_assert(sizeof(ItemKey) <= 400, "item key");

typedef struct AskRow {
    ItemKey key;
    char asset[512];
} AskRow;
typedef struct Ask { // tlink_request: the rows asked
    int dir;
    uint32_t n;
    AskRow rows[];
} Ask;

typedef struct SendList { // blobs exported, for the main thread to hand to the network
    uint32_t n, batch;
    TlinkSendBegin begin[MAX_SEND];
    char path[MAX_SEND][512];
    char asset[MAX_SEND][512];
    uint32_t ids[MAX_SEND];
} SendList;

typedef struct Sent {
    uint32_t request;
    TlinkSendBegin begin;
    char asset[512], folder[512], blob[512];
} Sent;

typedef struct ViewBlock {
    TlinkView v;
    uint32_t items, differing, conflicts;
    TlinkViewModel* models;
    TlinkViewRow* rows;
} ViewBlock;

typedef struct Slot {
    volatile int32_t used;
    int32_t session;
    uint32_t request, resolve, done; // done: files committed so far
    TlinkSendBegin begin;
    char folder[512];
    char backup[TLINK_PATH_MAX]; // "" : backups off
    bool first_send, beside;
    uint32_t nsib;
    uint32_t sib[MAX_SIB]; // entries sharing the asset that the Rivora had not changed: their base_local follows
    uint32_t commit_err, busy;
    bool dirty_ok, hit_unsaved; // the person chose the Tlender's over the editor's unsaved edits; edits found at the commit
    // the files the commit replaces, as the worker copied them to the backup: saved meanwhile -> not replaced
    uint64_t seen_size[TLINK_STAGE_MAX_FILES];
    int64_t seen_time[TLINK_STAGE_MAX_FILES];
    // after a skeleton arrived (fill != NULL): the .ranim names of the model's Animations/, looked at in batches, res
    // holding the ones being given the skeleton's name; no RESULT of their own
    char (*fill)[FILL_NAME];
    uint32_t fill_n, fill_cap, fill_at;
    char fill_asset[512]; // the .rskm that arrived
    TlinkStageResult res;
} Slot;

typedef struct Override { // an item the apply refused as incompatible: shown so while its hash stays
    uint8_t model[16], hash[32];
    uint64_t item_id;
    uint32_t kind, reason;
} Override;

// A file (or, while a skin is missing, a folder) the view's hashes came from, as it was just before they were read
typedef struct Watched {
    char path[TLINK_PATH_MAX];
    uint32_t key; // of the path
    uint64_t size;
    int64_t time;
    bool there, dir, racy, skins; // skins: a .rskm whose .rmesh files were added
    uint8_t raw[32];              // racy: the file's bytes then
} Watched;

static struct {
    bool running;
    TlinkHost host;
    char content[TLINK_PATH_MAX], pending_message[256];
    Ring jobs, results;
    ReThread* thread;
    ReGate* gate;
    volatile int32_t stop, inflight, session, staged, queued;
    volatile int32_t moved; // watch_moved, for tlink_core_busy
    Slot* slot;
    // main
    ViewBlock* view;
    TlinkView empty;
    uint32_t dirty_at; // rows still to ask asset_dirty about
    double watch_at;
    volatile int32_t watching; // a J_WATCH not done yet
    uint32_t generation_main;
    char (*changed)[512];
    bool place_pending;
    char place_vpath[512];
    // worker
    TlinkSettings set;
    TlinkNetPeer peer;
    bool linked, filed;
    TlinkFileOpen file;
    uint8_t* list; // the Tlender's manifest (a LIST payload, validated)
    uint32_t list_len;
    uint8_t ignored[64][16];
    uint32_t nignored;
    ItemKey* resolves;
    uint32_t nresolve, cresolve;
    Override over[64];
    uint32_t nover;
    Sent* sent;
    uint32_t nsent;
    Msg* wait; // J_RECV waiting for the staged one to be committed
    uint32_t nwait, cwait;
    uint32_t generation, blob_serial;
    uint8_t new_models[64][16]; // made this session (first send)
    uint32_t nnew;
    uint8_t autoed[256][32]; // hashes the rules already asked for (auto_in: once each)
    uint32_t nauto;
    Watched* watched;
    uint32_t nwatched, cwatched;
    bool watch_moved; // a file changed: compared once it holds still for a look
} C;

static TlinkExporter g_export; // (a test's stand-in; NULL: tlink_export_run)
void tlink_core_set_exporter(TlinkExporter fn) { g_export = fn; }

// ---------------------------------------------------------------------------------------------------------------------
// Rings
// ---------------------------------------------------------------------------------------------------------------------
static bool ring_push(Ring* r, const Msg* m) {
    int32_t h = re_atomic_load(&r->head), t = re_atomic_load(&r->tail);
    if ((uint32_t)(h - t) >= RING) return false;
    r->m[(uint32_t)h % RING] = *m;
    re_atomic_store(&r->head, h + 1);
    return true;
}
static bool ring_pop(Ring* r, Msg* m) {
    int32_t h = re_atomic_load(&r->head), t = re_atomic_load(&r->tail);
    if (h == t) return false;
    *m = r->m[(uint32_t)t % RING];
    re_atomic_store(&r->tail, t + 1);
    return true;
}
static uint32_t ring_count(Ring* r) { return (uint32_t)(re_atomic_load(&r->head) - re_atomic_load(&r->tail)); }

// The periodic look at the files (J_WATCH) is no pending work while it finds nothing: it never counts in inflight (a change
// it found does: C.moved). Counted, the link would be "busy" twice a second for ever
static int32_t job_counts(uint32_t type) { return type != J_WATCH; }
static bool job(const Msg* m) { // main
    if (!C.running) return false;
    re_atomic_add(&C.inflight, job_counts(m->type));
    if (!ring_push(&C.jobs, m)) {
        re_atomic_add(&C.inflight, -job_counts(m->type));
        return false;
    }
    re_gate_bump(C.gate);
    return true;
}
static bool job_simple(uint32_t type, uint32_t request, uint32_t a, void* ptr, const void* d, size_t n) {
    Msg m;
    memset(&m, 0, sizeof m);
    m.type = type, m.request = request, m.a = a, m.ptr = ptr;
    if (n && n <= sizeof m.d) memcpy(m.d, d, n), m.len = (uint32_t)n;
    return job(&m);
}
static void result(const Msg* m) { // worker
    for (int i = 0; i < 2000 && !re_atomic_load(&C.stop); i++) {
        if (ring_push(&C.results, m)) return;
        re_sleep_seconds(0.001);
    }
}
static void result_ptr(uint32_t type, uint32_t a, void* ptr) {
    Msg m;
    memset(&m, 0, sizeof m);
    m.type = type, m.a = a, m.ptr = ptr;
    result(&m);
}
static void say(const char* fmt, const char* a) { // worker -> the status line
    Msg m;
    memset(&m, 0, sizeof m);
    m.type = R_MESSAGE;
    snprintf((char*)m.d, 256, fmt, a ? a : "");
    printf("[RealEngine] Tlender link: %s\n", (char*)m.d);
    result(&m);
}

// ---------------------------------------------------------------------------------------------------------------------
// Worker: the manifest of the Tlender
// ---------------------------------------------------------------------------------------------------------------------
static bool list_view(TlinkListView* v) {
    char why[128];
    return C.list && tlink_list_view(C.list, C.list_len, v, why, sizeof why);
}
static int list_model(const TlinkListView* v, const uint8_t uuid[16]) {
    for (uint32_t i = 0; i < v->head->model_count; i++)
        if (!memcmp(v->models[i].uuid, uuid, 16)) return (int)i;
    return -1;
}
static const char* lstr(const TlinkListView* v, uint32_t off) { return tlink_str(v->strings, v->string_bytes, off); }
static bool same_item(uint64_t id_a, const char* name_a, uint32_t kind_a, uint64_t id_b, const char* name_b, uint32_t kind_b) {
    if (kind_a != kind_b) return false;
    if (id_a && id_b) return id_a == id_b;
    return !strcmp(name_a, name_b);
}

// CHANGED merged into the kept manifest: a new payload (NULL: no memory; the old one stays)
static uint8_t* list_merge(const TlinkListView* o, const TlinkListView* d, uint32_t* len) {
    uint32_t mm = o->head->model_count + d->head->model_count, mi = o->head->item_count + d->head->item_count;
    TlinkModel* models = calloc(mm ? mm : 1, sizeof *models);
    TlinkItem* items = calloc(mi ? mi : 1, sizeof *items);
    size_t scap = (size_t)o->string_bytes + d->string_bytes + 2, sn = 1;
    char* str = calloc(1, scap + (size_t)mm * TLINK_NAME_MAX);
    uint8_t* out = NULL;
    uint32_t nm = 0, ni = 0;
    if (!models || !items || !str) goto done;
#define KEEP_STR(dst, v, off) do { const char* s_ = lstr(v, off); if (!*s_) (dst) = 0; else { (dst) = (uint32_t)sn; size_t l_ = strlen(s_) + 1; memcpy(str + sn, s_, l_); sn += l_; } } while (0)
    for (uint32_t pass = 0; pass < 2; pass++) {
        const TlinkListView* v = pass ? d : o;
        for (uint32_t m = 0; m < v->head->model_count; m++) {
            const TlinkModel* src = &v->models[m];
            if (pass && list_model(o, src->uuid) >= 0) continue; // (done with the old one)
            const TlinkListView* dv = d;
            int dm = pass ? (int)m : list_model(d, src->uuid);
            TlinkModel* om = &models[nm++];
            *om = *src;
            KEEP_STR(om->name, v, src->name);
            if (!pass && dm >= 0 && *lstr(d, d->models[dm].name)) KEEP_STR(om->name, d, d->models[dm].name);
            om->first_item = ni;
            for (uint32_t i = 0; !pass && i < src->item_count; i++) { // the old items, replaced or removed by the delta
                const TlinkItem* it = &o->items[src->first_item + i];
                const TlinkItem* rep = NULL;
                for (uint32_t k = 0; dm >= 0 && k < dv->models[dm].item_count && !rep; k++) {
                    const TlinkItem* q = &dv->items[dv->models[dm].first_item + k];
                    if (same_item(q->item_id, lstr(dv, q->name), q->kind, it->item_id, lstr(o, it->name), it->kind)) rep = q;
                }
                if (rep && (rep->flags & TLINK_ITEM_REMOVED)) continue;
                TlinkItem* n = &items[ni++];
                *n = rep ? *rep : *it;
                KEEP_STR(n->name, rep ? dv : o, rep ? rep->name : it->name);
            }
            for (uint32_t k = 0; dm >= 0 && k < dv->models[dm].item_count; k++) { // the new ones
                const TlinkItem* q = &dv->items[dv->models[dm].first_item + k];
                if (q->flags & TLINK_ITEM_REMOVED) continue;
                bool had = false;
                for (uint32_t i = 0; !pass && i < src->item_count && !had; i++) {
                    const TlinkItem* it = &o->items[src->first_item + i];
                    had = same_item(q->item_id, lstr(dv, q->name), q->kind, it->item_id, lstr(o, it->name), it->kind);
                }
                if (had) continue;
                TlinkItem* n = &items[ni++];
                *n = *q;
                KEEP_STR(n->name, dv, q->name);
            }
            om->item_count = ni - om->first_item;
        }
    }
#undef KEEP_STR
    for (uint32_t i = 0; i < ni; i++) { // a UV's parent: its mesh item
        items[i].parent = TLINK_NONE;
        if (items[i].kind != TLINK_KIND_UV) continue;
        for (uint32_t m = 0; m < nm; m++) {
            if (i < models[m].first_item || i >= models[m].first_item + models[m].item_count) continue;
            for (uint32_t k = models[m].first_item; k < models[m].first_item + models[m].item_count; k++)
                if (items[k].kind == TLINK_KIND_MESH && (tlink_uv_item_id(items[k].item_id) == items[i].item_id || !strcmp(str + items[k].name, str + items[i].name)))
                    items[i].parent = k;
        }
    }
    size_t total = sizeof(TlinkListHead) + sizeof(TlinkModel) * nm + sizeof(TlinkItem) * ni + sn;
    out = total <= TLINK_MAX_MESSAGE ? malloc(total) : NULL;
    if (out) {
        TlinkListHead h = { nm, ni, (uint32_t)sn, 0 };
        memcpy(out, &h, sizeof h);
        memcpy(out + sizeof h, models, sizeof(TlinkModel) * nm);
        memcpy(out + sizeof h + sizeof(TlinkModel) * nm, items, sizeof(TlinkItem) * ni);
        memcpy(out + sizeof h + sizeof(TlinkModel) * nm + sizeof(TlinkItem) * ni, str, sn);
        *len = (uint32_t)total;
    }
done:
    free(models), free(items), free(str);
    return out;
}

// ---------------------------------------------------------------------------------------------------------------------
// Worker: the known models and a model's verdict
// ---------------------------------------------------------------------------------------------------------------------
static uint32_t known_scan(TlinkKnownModel* k, uint32_t cap) {
    uint32_t n = tlink_scan_models_ex(C.content, C.set.root, k, cap, true);
    if (strcmp(C.set.root, "/Content") && n < cap) { // (models a .tlend 109 import left elsewhere)
        TlinkKnownModel* more = malloc(sizeof *more * 256);
        uint32_t m = more ? tlink_scan_models_ex(C.content, "/Content", more, 256, false) : 0;
        for (uint32_t i = 0; i < m && n < cap; i++) {
            bool had = false;
            for (uint32_t q = 0; q < n && !had; q++) had = !strcmp(k[q].folder, more[i].folder);
            if (!had) k[n++] = more[i];
        }
        free(more);
    }
    return n;
}

static bool is_ignored(const uint8_t uuid[16]) {
    for (uint32_t i = 0; i < C.nignored; i++)
        if (!memcmp(C.ignored[i], uuid, 16)) return true;
    return false;
}

static bool folder_taken(void* user, const char* name) {
    (void)user;
    char v[700], d[TLINK_PATH_MAX];
    uint64_t sz;
    int64_t mt;
    bool dir;
    snprintf(v, sizeof v, "%s/%s", C.set.root, name);
    return tlink_disk_of(C.content, v, d, sizeof d) && re_file_stat(d, &sz, &mt, &dir);
}
static bool new_folder(const char* model_name, char* out, size_t cap) {
    char base[80], name[96];
    if (!tlink_file_name(model_name, &C.set, base, sizeof base) || !tlink_folder_unique(base, folder_taken, NULL, name, sizeof name)) return false;
    return (size_t)snprintf(out, cap, "%s/%s", C.set.root, name) < cap;
}

// The verdict of a model of the list; folder: where it is (or will be); *k_out: the known entry matched (-1)
static TlinkVerdict model_verdict(const TlinkListView* v, uint32_t mi, const TlinkKnownModel* known, uint32_t nk, char* folder, size_t cap) {
    const TlinkModel* m = &v->models[mi];
    TlinkKnownModel* cand = malloc(sizeof *cand * (nk ? nk : 1));
    uint32_t nc = 0;
    for (uint32_t i = 0; cand && i < nk; i++) { // (a store of another model of this file is not a candidate of this one)
        int other = list_model(v, known[i].uuid);
        if (other < 0 || other == (int)mi) cand[nc++] = known[i];
    }
    // a folder of the model's own name is the candidate to adopt; the file (its id, its name) only when none is, and only
    // for a file of one model (another model's folder of the same file would look like it)
    bool named = false;
    for (uint32_t i = 0; i < nc && !named; i++) {
        const char *a = cand[i].model_name, *b = lstr(v, m->name);
        while (*a && *b && tolower((unsigned char)*a) == tolower((unsigned char)*b)) a++, b++;
        named = !*a && !*b && cand[i].model_name[0];
    }
    bool by_file = !named && v->head->model_count == 1 && C.filed;
    int at = -1;
    TlinkVerdict r = tlink_model_verdict(m->uuid, lstr(v, m->name), by_file ? C.file.file_name : "",
                                         by_file ? C.file.file_uid : NULL, cand, nc, is_ignored(m->uuid), &at);
    folder[0] = 0;
    if (at >= 0) snprintf(folder, cap, "%s", cand[at].folder);
    else if (r == TLINK_MODEL_NEW) new_folder(lstr(v, m->name), folder, cap);
    free(cand);
    return r;
}

static bool store_open(const char* folder, TlinkStore* st) {
    char man[TLINK_PATH_MAX], err[128];
    if (!tlink_manifest_disk(C.content, folder, man, sizeof man) || !tlink_file_exists(man)) return false;
    if (tlink_store_load(man, st, err, sizeof err)) return true;
    say("%s", err);
    return false;
}
static bool store_write(const char* folder, TlinkStore* st) {
    char man[TLINK_PATH_MAX], err[128];
    if (!tlink_manifest_disk(C.content, folder, man, sizeof man)) return false;
    if (tlink_store_save(man, st, err, sizeof err)) return true;
    say("%s", err);
    return false;
}
// A new store for a model of the list in folder (the folders made)
static bool model_store_make(const char* folder, const uint8_t uuid[16], const char* model_name, TlinkStore* st) {
    if (!tlink_folder_make(C.content, folder) || !tlink_store_init(st, uuid)) return false;
    if (C.filed) memcpy(st->head.file_uid, C.file.file_uid, 16);
    bool ok = true;
    uint32_t a = tlink_store_str(st, model_name, &ok), b = tlink_store_str(st, C.filed ? C.file.file_name : "", &ok),
             c = tlink_store_str(st, folder, &ok);
    st->head.model_name = a, st->head.file_name = b, st->head.folder = c;
    if (ok && store_write(folder, st)) return true;
    tlink_store_free(st);
    return false;
}

static bool known_folder(const uint8_t uuid[16], char* folder, size_t cap) {
    TlinkKnownModel* k = malloc(sizeof *k * MAX_KNOWN);
    uint32_t n = k ? known_scan(k, MAX_KNOWN) : 0;
    bool found = false;
    for (uint32_t i = 0; i < n && !found; i++)
        if (!memcmp(k[i].uuid, uuid, 16)) snprintf(folder, cap, "%s", k[i].folder), found = true;
    free(k);
    return found;
}

// ---------------------------------------------------------------------------------------------------------------------
// Worker: the files the view came from
// ---------------------------------------------------------------------------------------------------------------------
static void watch_stamp(Watched* w) {
    w->there = re_file_stat(w->path, &w->size, &w->time, &w->dir);
    if (!w->there) w->size = 0, w->time = 0, w->dir = false;
    int64_t now = re_unix_time();
    w->racy = w->there && w->time + WATCH_RACY_S > now && w->time <= now + 5;
    memset(w->raw, 0, sizeof w->raw);
    if (w->racy && !w->dir && !re_sha256_file(w->path, w->raw)) memset(w->raw, 0, sizeof w->raw);
}
static int watch_add(const char* disk) {
    uint32_t key = 2166136261u;
    for (const char* p = disk; *p; p++) key = (key ^ (uint8_t)*p) * 16777619u;
    for (uint32_t i = 0; i < C.nwatched; i++)
        if (C.watched[i].key == key && !strcmp(C.watched[i].path, disk)) return (int)i;
    if (C.nwatched == C.cwatched) {
        uint32_t cap = C.cwatched ? C.cwatched * 2 : 64;
        Watched* a = realloc(C.watched, sizeof *a * cap);
        if (!a) return -1;
        C.watched = a, C.cwatched = cap;
    }
    Watched* w = &C.watched[C.nwatched];
    memset(w, 0, sizeof *w);
    snprintf(w->path, sizeof w->path, "%s", disk);
    w->key = key;
    watch_stamp(w);
    return (int)C.nwatched++;
}
// What the hash of an asset is read from. Called BEFORE hashing: a write in between is seen at the next look
static void watch_asset(const char* vpath, uint32_t kind) {
    char disk[TLINK_PATH_MAX];
    if (!*vpath || !tlink_disk_of(C.content, vpath, disk, sizeof disk)) return;
    int at = watch_add(disk);
    size_t n = strlen(disk);
    if (at < 0 || (kind != TLINK_KIND_MESH && kind != TLINK_KIND_UV) || n < 5 || strcmp(disk + n - 5, ".rskm") || C.watched[at].skins) return;
    C.watched[at].skins = true; // (a Skeletal Mesh's geometry is in its skins' .rmesh files)
    SkelMesh* m = tlink_rskm_read(disk);
    if (!m) return;
    char(*sk)[TLINK_PATH_MAX] = calloc(ANIM_MAX_SKINS, TLINK_PATH_MAX);
    if (sk) {
        uint32_t found = tlink_rskm_skin_files(C.content, vpath, m, sk, ANIM_MAX_SKINS);
        for (uint32_t i = 0; i < m->nskins && i < ANIM_MAX_SKINS; i++)
            if (sk[i][0]) watch_add(sk[i]);
        char* sl = strrchr(disk, '/');
        if (found < m->nskins && sl) { // a missing one may appear
            *sl = 0;
            watch_add(disk);
            size_t l = strlen(disk);
            if (l + 8 < sizeof disk) memcpy(disk + l, "/Meshes", 8), watch_add(disk);
        }
    }
    free(sk);
    tlink_rskm_free(m);
}

// ---------------------------------------------------------------------------------------------------------------------
// Worker: the diff, the view, DIFF
// ---------------------------------------------------------------------------------------------------------------------
typedef struct Rows {
    TlinkViewRow* r;
    uint32_t n, cap;
} Rows;
static TlinkViewRow* row_add(Rows* a) {
    if (a->n == a->cap) {
        uint32_t cap = a->cap ? a->cap * 2 : 64;
        TlinkViewRow* r = realloc(a->r, sizeof *r * cap);
        if (!r) return NULL;
        a->r = r, a->cap = cap;
    }
    TlinkViewRow* r = &a->r[a->n++];
    memset(r, 0, sizeof *r);
    return r;
}

static void send_pull(const AskRow* rows, uint32_t n);

typedef struct Str {
    char* p;
    size_t n, cap;
} Str;
static uint32_t str_add(Str* s, const char* v) {
    if (!v || !*v) return 0;
    size_t l = strlen(v) + 1;
    if (s->n + l > s->cap) {
        size_t cap = (s->n + l) * 2 + 1024;
        char* p = realloc(s->p, cap);
        if (!p) return 0;
        s->p = p, s->cap = cap;
    }
    memcpy(s->p + s->n, v, l);
    uint32_t at = (uint32_t)s->n;
    s->n += l;
    return at;
}

static void send_diff(const ViewBlock* b) {
    Str s = { 0 };
    str_add(&s, " "); // (offset 0 is "")
    if (!s.p) return;
    s.p[0] = 0, s.n = 1;
    TlinkDiffModel* dm = calloc(b->v.model_count ? b->v.model_count : 1, sizeof *dm);
    TlinkDiffRow* dr = calloc(b->v.row_count ? b->v.row_count : 1, sizeof *dr);
    if (dm && dr) {
        for (uint32_t m = 0; m < b->v.model_count; m++) {
            const TlinkViewModel* vm = &b->models[m];
            memcpy(dm[m].uuid, vm->uuid, 16);
            dm[m].verdict = vm->verdict, dm[m].folder = str_add(&s, vm->folder), dm[m].first_row = vm->first_row, dm[m].row_count = vm->row_count;
        }
        for (uint32_t i = 0; i < b->v.row_count; i++) {
            const TlinkViewRow* r = &b->rows[i];
            dr[i].item_id = r->state == TLINK_ONLY_RV ? 0 : r->item_id;
            dr[i].kind = r->kind, dr[i].name = str_add(&s, r->name), dr[i].state = r->state, dr[i].reason = r->reason;
            dr[i].rv_asset = str_add(&s, r->asset);
        }
        TlinkDiffHead h = { b->v.model_count, b->v.row_count, (uint32_t)s.n, 0 };
        size_t total = sizeof h + sizeof *dm * h.model_count + sizeof *dr * h.row_count + s.n;
        uint8_t* p = total <= TLINK_MAX_MESSAGE ? malloc(total) : NULL;
        if (p) {
            memcpy(p, &h, sizeof h);
            memcpy(p + sizeof h, dm, sizeof *dm * h.model_count);
            memcpy(p + sizeof h + sizeof *dm * h.model_count, dr, sizeof *dr * h.row_count);
            memcpy(p + total - s.n, s.p, s.n);
            if (!tlink_net_post_msg_owned(TLINK_MSG_DIFF, 0, p, total)) free(p);
        }
    }
    free(dm), free(dr), free(s.p);
}

static void export_rows(const AskRow* rows, uint32_t n, uint32_t batch, uint32_t pull_request);
static void rediff(void) {
    TlinkListView v;
    C.nwatched = 0, C.watch_moved = false;
    if (!C.linked || !list_view(&v)) return;
    TlinkKnownModel* known = malloc(sizeof *known * MAX_KNOWN);
    uint32_t nk = known ? known_scan(known, MAX_KNOWN) : 0;
    TlinkViewModel* models = calloc(v.head->model_count ? v.head->model_count : 1, sizeof *models);
    Rows rows = { 0 };
    AskRow* automatic = NULL;
    uint32_t nauto = 0;
    AskRow* outgoing = NULL; // (R5) auto_out: what only the Rivora changed
    uint32_t nout = 0;
    TlinkClassifyCtx cx = { C.set.accept_in, C.set.offer_out & C.peer.accept, C.set.max_blob, C.peer.flags };
    uint32_t items = 0, differing = 0, conflicts = 0;
    for (uint32_t m = 0; models && m < v.head->model_count; m++) {
        const TlinkModel* tm = &v.models[m];
        TlinkViewModel* vm = &models[m];
        memcpy(vm->uuid, tm->uuid, 16);
        snprintf(vm->name, sizeof vm->name, "%s", lstr(&v, tm->name));
        vm->bone_count = tm->bone_count, vm->first_row = rows.n;
        vm->verdict = model_verdict(&v, m, known, nk, vm->folder, sizeof vm->folder);
        TlinkStore st;
        bool have = vm->verdict == TLINK_MODEL_KNOWN && store_open(vm->folder, &st);
        uint8_t* used = have ? calloc(st.head.entry_count ? st.head.entry_count : 1, 1) : NULL;
        for (uint32_t i = 0; i < tm->item_count; i++) {
            const TlinkItem* it = &v.items[tm->first_item + i];
            const char* name = lstr(&v, it->name);
            int e = have ? tlink_store_find(&st, it->kind, it->item_id, name) : -1;
            if (e >= 0 && used) used[e] = 1;
            const TlinkStoreEntry* en = e >= 0 ? &st.entries[e] : NULL;
            const char* asset = en ? tlink_store_string(&st, en->asset) : "";
            char disk[TLINK_PATH_MAX];
            watch_asset(asset, it->kind);
            bool exists = *asset && tlink_disk_of(C.content, asset, disk, sizeof disk) && tlink_file_exists(disk);
            uint8_t rh[32];
            bool hashed = exists && tlink_local_hash(C.content, asset, it->kind, C.set.keep_notifies, rh);
            TlinkReason why = TLINK_REASON_NONE;
            TlinkState s = tlink_classify_item(it, en, exists, hashed ? rh : NULL, false, name, &cx, &why);
            for (uint32_t q = 0; q < C.nover; q++)
                if (!memcmp(C.over[q].model, tm->uuid, 16) && C.over[q].kind == it->kind && C.over[q].item_id == it->item_id &&
                    !memcmp(C.over[q].hash, it->hash, 32) && s != TLINK_SAME)
                    s = TLINK_INCOMPATIBLE, why = (TlinkReason)C.over[q].reason;
            TlinkViewRow* r = row_add(&rows);
            if (!r) break;
            r->item_id = it->item_id, r->kind = it->kind, r->state = s, r->reason = why, r->flags = it->flags, r->model = m;
            memcpy(r->detail, it->detail, sizeof r->detail);
            r->tl_size = it->size_hint;
            snprintf(r->name, sizeof r->name, "%s", name);
            snprintf(r->asset, sizeof r->asset, "%s", asset);
            items++;
            bool asked = false;
            for (uint32_t q = 0; q < 256 && q < C.nauto && !asked; q++) asked = !memcmp(C.autoed[q], it->hash, 32);
            if (s == TLINK_TL_NEWER && !asked && (C.set.auto_in & TLINK_KIND_BIT(it->kind))) {
                memcpy(C.autoed[C.nauto++ % 256], it->hash, 32);
                AskRow* a = realloc(automatic, sizeof *a * (nauto + 1));
                if (a) {
                    automatic = a;
                    AskRow* q = &automatic[nauto++];
                    memset(q, 0, sizeof *q);
                    memcpy(q->key.model, tm->uuid, 16);
                    q->key.item_id = it->item_id, q->key.kind = it->kind;
                    snprintf(q->key.name, sizeof q->key.name, "%s", name);
                }
            }
            bool sent = false; // (once per content of the Rivora's asset)
            for (uint32_t q = 0; hashed && q < 256 && q < C.nauto && !sent; q++) sent = !memcmp(C.autoed[q], rh, 32);
            if (s == TLINK_RV_NEWER && hashed && !sent && nout < MAX_SEND && (C.set.auto_out & TLINK_KIND_BIT(it->kind))) {
                memcpy(C.autoed[C.nauto++ % 256], rh, 32);
                AskRow* a = realloc(outgoing, sizeof *a * (nout + 1));
                if (a) {
                    outgoing = a;
                    AskRow* q = &outgoing[nout++];
                    memset(q, 0, sizeof *q);
                    memcpy(q->key.model, tm->uuid, 16);
                    q->key.item_id = it->item_id, q->key.kind = it->kind;
                    snprintf(q->key.name, sizeof q->key.name, "%s", name);
                    snprintf(q->asset, sizeof q->asset, "%s", asset);
                }
            }
        }
        for (uint32_t e = 0; have && used && e < st.head.entry_count; e++) { // what only the Rivora has
            const TlinkStoreEntry* en = &st.entries[e];
            const char* asset = tlink_store_string(&st, en->asset);
            char disk[TLINK_PATH_MAX];
            if (used[e] || (en->flags & (TLINK_ENTRY_SUPERSEDED | TLINK_ENTRY_BESIDE)) || !*asset) continue;
            watch_asset(asset, en->kind);
            if (!tlink_disk_of(C.content, asset, disk, sizeof disk) || !tlink_file_exists(disk)) continue;
            TlinkReason why = TLINK_REASON_NONE;
            TlinkState s = tlink_classify_item(NULL, en, true, NULL, false, NULL, &cx, &why);
            TlinkViewRow* r = row_add(&rows);
            if (!r) break;
            r->item_id = en->item_id, r->kind = en->kind, r->state = s, r->reason = why, r->model = m;
            snprintf(r->asset, sizeof r->asset, "%s", asset);
            items++;
        }
        free(used);
        if (have) tlink_store_free(&st);
        vm->row_count = rows.n - vm->first_row;
    }
    for (uint32_t i = 0; i < rows.n; i++) {
        differing += rows.r[i].state != TLINK_SAME && rows.r[i].state != TLINK_PENDING;
        conflicts += rows.r[i].state == TLINK_CONFLICT;
    }
    ViewBlock* b = calloc(1, sizeof *b);
    if (b && models) {
        b->models = models, b->rows = rows.r;
        b->v.models = models, b->v.rows = rows.r, b->v.model_count = v.head->model_count, b->v.row_count = rows.n, b->v.generation = ++C.generation;
        b->items = items, b->differing = differing, b->conflicts = conflicts;
        send_diff(b);
        result_ptr(R_VIEW, 0, b);
    } else free(b), free(models), free(rows.r);
    if (nauto) send_pull(automatic, nauto);
    if (nout) export_rows(outgoing, nout, 0, 0);
    free(automatic), free(outgoing), free(known);
}

// A look at the watched files: after a change, once nothing moves between two looks (a file half written is left alone),
// the diff is made again (the new view, DIFF). Never between a staged item and its manifest.
static void watch_look(void) {
    if (!C.linked || !C.list || C.nwait || re_atomic_load(&C.staged)) return;
    bool moving = false;
    int64_t now = re_unix_time();
    for (uint32_t i = 0; i < C.nwatched; i++) {
        Watched* w = &C.watched[i];
        uint64_t size = 0;
        int64_t time = 0;
        bool dir = false, there = re_file_stat(w->path, &size, &time, &dir);
        if (!there) size = 0, time = 0;
        if (there != w->there || size != w->size || time != w->time) watch_stamp(w), moving = true;
        else if (w->racy && w->time + WATCH_RACY_S <= now) { // that second is over: was there a second write in it?
            uint8_t raw[32] = { 0 };
            w->racy = false;
            if (w->dir) C.watch_moved = true;
            else if (!re_sha256_file(w->path, raw) || memcmp(raw, w->raw, 32)) moving = true;
        }
    }
    if (moving) C.watch_moved = true;
    else if (C.watch_moved) {
        re_atomic_store(&C.moved, 1); // (until the new view is in the results: the worker stores it again after the job)
        rediff();
    }
}

// ---------------------------------------------------------------------------------------------------------------------
// Worker: asking and sending
// ---------------------------------------------------------------------------------------------------------------------
static void send_pull(const AskRow* rows, uint32_t n) {
    Str s = { 0 };
    str_add(&s, " ");
    if (!s.p) return;
    s.p[0] = 0, s.n = 1;
    TlinkRef* refs = calloc(n ? n : 1, sizeof *refs);
    for (uint32_t i = 0; refs && i < n; i++) {
        memcpy(refs[i].model, rows[i].key.model, 16);
        refs[i].item_id = rows[i].key.item_id, refs[i].kind = rows[i].key.kind, refs[i].name = str_add(&s, rows[i].key.name);
    }
    TlinkPullHead h = { n, (uint32_t)s.n };
    size_t total = sizeof h + sizeof *refs * n + s.n;
    uint8_t* p = refs && n && total <= TLINK_MAX_MESSAGE ? malloc(total) : NULL;
    if (p) {
        memcpy(p, &h, sizeof h), memcpy(p + sizeof h, refs, sizeof *refs * n), memcpy(p + total - s.n, s.p, s.n);
        if (!tlink_net_post_msg_owned(TLINK_MSG_PULL, tlink_net_next_request(), p, total)) free(p), say("%s", "the queue is full: ask again");
    }
    free(refs), free(s.p);
}

static void net_error(uint32_t request, TlinkErr e, const char* detail) {
    TlinkError er;
    tlink_error_make(&er, e, false, detail);
    tlink_net_post_msg(TLINK_MSG_ERROR, request, &er, sizeof er); // (256 bytes: inline)
}

// The rows asked of us (a PULL of the Tlender: batch its request; or the person's Send: batch 0)
static void export_rows(const AskRow* rows, uint32_t n, uint32_t batch, uint32_t pull_request) {
    SendList* l = calloc(1, sizeof *l);
    if (!l) return;
    l->batch = batch;
    for (uint32_t i = 0; i < n && l->n < MAX_SEND; i++) {
        const ItemKey* k = &rows[i].key;
        char folder[512], asset[512] = "", tl_name[TLINK_NAME_MAX];
        TlinkStore st;
        if (!known_folder(k->model, folder, sizeof folder) || !store_open(folder, &st)) {
            net_error(pull_request, TLINK_ERR_NOT_FOUND, "no such model here");
            continue;
        }
        int e = tlink_store_find(&st, k->kind, k->item_id, k->name);
        if (e < 0 && rows[i].asset[0])
            for (uint32_t q = 0; q < st.head.entry_count; q++)
                if (st.entries[q].kind == k->kind && !strcmp(tlink_store_string(&st, st.entries[q].asset), rows[i].asset)) e = (int)q;
        if (e >= 0) snprintf(asset, sizeof asset, "%s", tlink_store_string(&st, st.entries[e].asset));
        snprintf(tl_name, sizeof tl_name, "%s", e >= 0 ? tlink_store_string(&st, st.entries[e].tl_name) : k->name);
        uint64_t id = e >= 0 ? st.entries[e].item_id : k->item_id;
        tlink_store_free(&st);
        if (!*asset) {
            net_error(pull_request, TLINK_ERR_NOT_FOUND, "no asset for that item");
            continue;
        }
        if (k->kind == TLINK_KIND_SKELETON || !(C.set.offer_out & C.peer.accept & TLINK_KIND_BIT(k->kind))) {
            const char* why = k->kind == TLINK_KIND_SKELETON ? "a skeleton is not supported by the Tlender (send the Mesh)" : "this kind is not sent";
            net_error(pull_request, TLINK_ERR_KIND_REFUSED, why);
            say("%s", why);
            continue;
        }
        TlinkSendBegin* b = &l->begin[l->n];
        memset(b, 0, sizeof *b);
        memcpy(b->model, k->model, 16);
        b->item_id = id, b->kind = k->kind;
        snprintf(b->name, sizeof b->name, "%s", *tl_name ? tl_name : "Item");
        if (!*tl_name) { // (made in the Rivora: the asset's name)
            const char* base = strrchr(asset, '/');
            snprintf(b->name, sizeof b->name, "%s", base ? base + 1 : asset);
            char* dot = strrchr(b->name, '.');
            if (dot) *dot = 0;
        }
        if (k->kind == TLINK_KIND_MESH) b->flags |= TLINK_SEND_AS_NEW;
        char fd[TLINK_PATH_MAX], out[TLINK_PATH_MAX];
        if (!tlink_disk_of(C.content, folder, fd, sizeof fd) || snprintf(out, 512, "%s/.tlink/outgoing", fd) >= 480 || !re_make_dirs(out)) continue;
        size_t ol = strlen(out);
        snprintf(out + ol, 512 - ol, "/%u.blob", ++C.blob_serial);
        TlinkErr err = TLINK_ERR_INTERNAL;
        char note[160] = "", line[256];
        bool made = g_export ? g_export(C.content, asset, k->kind, out, b, &err)
                             : tlink_export_run(C.content, asset, k->kind, out, &C.set, C.peer.max_blob, b, note, sizeof note, &err);
        if (made && b->total > C.peer.max_blob) {
            made = false, err = TLINK_ERR_TOO_BIG;
            snprintf(note, sizeof note, "larger than the Tlender takes");
            re_remove_file(out);
        }
        if (!made) {
            net_error(pull_request, err, note[0] ? note : "export failed");
            snprintf(line, sizeof line, "cannot send %.64s: %s", b->name, note[0] ? note : "export failed");
            say("%s", line);
            continue;
        }
        if (note[0]) {
            snprintf(line, sizeof line, "%.64s: %s", b->name, note);
            say("%s", line);
        }
        snprintf(l->path[l->n], 512, "%s", out);
        snprintf(l->asset[l->n], 512, "%s", asset);
        l->n++;
    }
    if (l->n) result_ptr(R_SEND, 0, l);
    else free(l);
}

// ---------------------------------------------------------------------------------------------------------------------
// Worker: receiving
// ---------------------------------------------------------------------------------------------------------------------
static ItemKey* resolve_find(const uint8_t model[16], uint32_t kind, uint64_t id, const char* name) {
    for (uint32_t i = 0; i < C.nresolve; i++)
        if (!memcmp(C.resolves[i].model, model, 16) && same_item(C.resolves[i].item_id, C.resolves[i].name, C.resolves[i].kind, id, name, kind))
            return &C.resolves[i];
    return NULL;
}
static void resolve_set(const ItemKey* k) {
    ItemKey* r = resolve_find(k->model, k->kind, k->item_id, k->name);
    if (!r) {
        if (C.nresolve == C.cresolve) {
            uint32_t cap = C.cresolve ? C.cresolve * 2 : 16;
            ItemKey* a = realloc(C.resolves, sizeof *a * cap);
            if (!a) return;
            C.resolves = a, C.cresolve = cap;
        }
        r = &C.resolves[C.nresolve++];
    }
    *r = *k;
}
static void resolve_drop(ItemKey* r) {
    if (r) *r = C.resolves[--C.nresolve];
}

static void send_result(uint32_t request, TlinkErr code, TlinkState state, const uint8_t hash[32], uint32_t dropped, const char* detail) {
    TlinkResult r;
    tlink_result_make(&r, code, state, hash, detail);
    r.dropped = dropped;
    tlink_net_post_msg(TLINK_MSG_RESULT, request, &r, sizeof r); // (256 bytes: inline)
}

static void refuse_recv(const Msg* j, TlinkErr e, const char* detail) {
    const TlinkSendBegin* b = (const TlinkSendBegin*)j->d;
    char part[TLINK_PATH_MAX];
    tlink_net_part_path(j->request, part, sizeof part);
    re_remove_file(part);
    TlinkSendBegin c;
    memcpy(&c, b, sizeof c);
    send_result(j->request, e, e == TLINK_ERR_CONFLICT ? TLINK_CONFLICT : TLINK_INCOMPATIBLE, c.content_hash, 0, detail);
    say("%s", detail);
}

// A new "<model>/.tlink/backup/<stamp>-nnn" (out left as it was when the folder's path cannot be made)
static void backup_new(const char* folder, char* out, size_t cap) {
    char fd[TLINK_PATH_MAX], stamp[32];
    if (!tlink_disk_of(C.content, folder, fd, sizeof fd)) return;
    time_t t = time(NULL);
    struct tm tmv;
#ifdef _WIN32
    localtime_s(&tmv, &t);
#else
    localtime_r(&t, &tmv);
#endif
    strftime(stamp, sizeof stamp, "%Y%m%d-%H%M%S", &tmv);
    for (int k = 1; k < 1000; k++) { // (two updates in the same second keep both)
        uint64_t sz;
        int64_t mt;
        bool dir;
        snprintf(out, cap, "%s/.tlink/backup/%s-%03d", fd, stamp, k);
        if (!re_file_stat(out, &sz, &mt, &dir)) break;
    }
}

// The temps flushed and the old files copied to the backup, so the frame only renames; their size and time kept
static bool slot_prepare(Slot* s) {
    char why[160] = "";
    if (!tlink_commit_prepare(&s->res, s->backup[0] ? s->backup : NULL, why, sizeof why)) {
        for (uint32_t i = 0; i < s->res.count; i++) re_remove_file(s->res.files[i].temp_disk);
        s->res.count = 0, s->res.err = TLINK_ERR_IO;
        snprintf(s->res.detail, sizeof s->res.detail, "%s", why);
        return false;
    }
    for (uint32_t i = 0; i < s->res.count && i < TLINK_STAGE_MAX_FILES; i++) {
        bool dir;
        s->seen_size[i] = 0, s->seen_time[i] = 0;
        if (s->res.files[i].replaces && !re_file_stat(s->res.files[i].final_disk, &s->seen_size[i], &s->seen_time[i], &dir))
            s->seen_size[i] = 0, s->seen_time[i] = 0;
    }
    return true;
}

// ---- A skeleton that arrived: the model's animations received before it ("skeleton":"") are given its name ----------
static void fill_list(void* user, const char* name) {
    Slot* s = user;
    size_t n = strlen(name);
    if (n < 7 || n >= FILL_NAME || strcmp(name + n - 6, ".ranim")) return;
    if (s->fill_n == s->fill_cap) {
        uint32_t cap = s->fill_cap ? s->fill_cap * 2 : 32;
        char(*q)[FILL_NAME] = realloc(s->fill, (size_t)cap * FILL_NAME);
        if (!q) return;
        s->fill = q, s->fill_cap = cap;
    }
    snprintf(s->fill[s->fill_n++], FILL_NAME, "%s", name);
}

static void fill_start(Slot* s, const char* asset) {
    size_t n = strlen(asset);
    char v[600], d[TLINK_PATH_MAX];
    if (n < 5 || n >= sizeof s->fill_asset || strcmp(asset + n - 5, ".rskm")) return;
    snprintf(s->fill_asset, sizeof s->fill_asset, "%s", asset); // (asset may point into s->res, which the batches reuse)
    snprintf(v, sizeof v, "%s/Animations", s->folder);
    if (tlink_disk_of(C.content, v, d, sizeof d)) re_list_dir(d, fill_list, s);
}

// One .ranim: staged with the skeleton's name when it has none and at least half of its tracks are bones of it. Only
// that text changes (the rest of the file as it is)
static void fill_one(Slot* s, const SkelMesh* m, const char* name) {
    static const char EMPTY[] = "\"skeleton\":\"\"";
    char v[800], disk[TLINK_PATH_MAX];
    if (snprintf(v, sizeof v, "%s/Animations/%s", s->folder, name) >= 512 || !tlink_disk_of(C.content, v, disk, sizeof disk)) return;
    uint64_t size = 0;
    int64_t mt;
    bool dir = false;
    if (!re_file_stat(disk, &size, &mt, &dir) || dir || !size || size > (1u << 28)) return;
    FILE* f = re_fopen(disk, "rb");
    if (!f) return;
    char* t = calloc(1, (size_t)size + 1);
    bool ok = t && fread(t, 1, (size_t)size, f) == (size_t)size;
    fclose(f);
    const char* at = ok ? strstr(t, EMPTY) : NULL;
    JsonDoc doc;
    char err[160];
    if (at && json_parse(t, (size_t)size, &doc, err, sizeof err)) {
        const JsonValue* tracks = json_get(&doc.root, "tracks");
        size_t nt = json_len(tracks), score = 0;
        for (size_t i = 0; i < nt; i++) {
            const char* bone = json_get_str(json_at(tracks, i), "bone", "");
            for (uint32_t b = 0; b < m->nbones; b++)
                if (!strcmp(m->bones[b].name, bone)) {
                    score++;
                    break;
                }
        }
        bool fits = nt && score * 2 >= nt && !*json_get_str(&doc.root, "skeleton", "?");
        json_free(&doc);
        TlinkStaged* st = fits ? tlink_stage_add(&s->res, C.content, s->folder, disk, v) : NULL;
        if (st) {
            size_t head = (size_t)(at - t) + sizeof EMPTY - 2, tail = (size_t)size - head; // (between the value's quotes)
            FILE* w = re_fopen(st->temp_disk, "wb");
            bool wrote = w && fwrite(t, 1, head, w) == head && fputs(m->name, w) >= 0 && fwrite(t + head, 1, tail, w) == tail;
            if (w) wrote = fclose(w) == 0 && wrote;
            if (!wrote) re_remove_file(st->temp_disk), s->res.count--;
        }
    }
    free(t);
}

// The next batch staged into the slot (false: none left)
static bool fill_batch(Slot* s) {
    if (s->fill_at >= s->fill_n) return false;
    char disk[TLINK_PATH_MAX];
    SkelMesh* m = tlink_disk_of(C.content, s->fill_asset, disk, sizeof disk) ? tlink_rskm_read(disk) : NULL;
    if (!m) return false;
    memset(&s->res, 0, sizeof s->res);
    s->done = 0, s->commit_err = TLINK_OK, s->busy = 0, s->dirty_ok = false, s->hit_unsaved = false;
    while (m->nbones && s->fill_at < s->fill_n && s->res.count < TLINK_STAGE_MAX_FILES) fill_one(s, m, s->fill[s->fill_at++]);
    tlink_rskm_free(m);
    if (!s->res.count) return false;
    if (C.set.backups && !s->backup[0]) backup_new(s->folder, s->backup, sizeof s->backup);
    if (slot_prepare(s)) return true;
    say("the animations could not be given the skeleton: %s", s->res.detail);
    return false;
}

static void stage_one(const Msg* j) {
    TlinkSendBegin begin;
    memcpy(&begin, j->d, sizeof begin);
    TlinkListView v;
    bool listed = list_view(&v);
    int mi = listed ? list_model(&v, begin.model) : -1;
    const char* model_name = mi >= 0 ? lstr(&v, v.models[mi].name) : "";
    if (is_ignored(begin.model)) {
        refuse_recv(j, TLINK_ERR_KIND_REFUSED, "this model is not linked (ignored in the Rivora)");
        return;
    }
    char folder[512] = "";
    bool first = false;
    if (!known_folder(begin.model, folder, sizeof folder)) {
        if (mi >= 0) {
            TlinkKnownModel* known = malloc(sizeof *known * MAX_KNOWN);
            uint32_t nk = known ? known_scan(known, MAX_KNOWN) : 0;
            TlinkVerdict verdict = model_verdict(&v, (uint32_t)mi, known, nk, folder, sizeof folder);
            free(known);
            if (verdict == TLINK_MODEL_ADOPT_ASK) {
                refuse_recv(j, TLINK_ERR_CONFLICT, "a folder looks like this model: answer \"same model?\" in the Rivora first");
                return;
            }
        } else new_folder("Model", folder, sizeof folder);
        TlinkStore st;
        if (!folder[0] || !model_store_make(folder, begin.model, model_name, &st)) {
            refuse_recv(j, TLINK_ERR_IO, "the model folder cannot be made");
            return;
        }
        tlink_store_free(&st);
        first = true;
        if (C.nnew < 64) memcpy(C.new_models[C.nnew++], begin.model, 16);
    }
    for (uint32_t i = 0; i < C.nnew && !first; i++) first = !memcmp(C.new_models[i], begin.model, 16);
    ItemKey* r = resolve_find(begin.model, begin.kind, begin.item_id, begin.name);
    uint32_t resolve = r ? r->a : TLINK_RESOLVE_ASK;
    if (j->a && resolve != TLINK_RESOLVE_TAKE_THEIRS && resolve != TLINK_RESOLVE_KEEP_BOTH) { // unsaved edits in the editor
        refuse_recv(j, TLINK_ERR_CONFLICT, "the editor has unsaved changes of that asset");
        return;
    }
    Slot* s = NULL;
    for (int i = 0; i < SLOTS && !s; i++)
        if (!re_atomic_load(&C.slot[i].used)) s = &C.slot[i];
    if (!s) {
        refuse_recv(j, TLINK_ERR_BUSY, "no free slot");
        return;
    }
    TlinkStore st;
    if (!store_open(folder, &st)) {
        refuse_recv(j, TLINK_ERR_IO, "the manifest cannot be read");
        return;
    }
    int e = tlink_store_find(&st, begin.kind, begin.item_id, begin.name);
    char blob[TLINK_PATH_MAX];
    tlink_net_part_path(j->request, blob, sizeof blob);
    memset(s->sib, 0, sizeof s->sib);
    s->nsib = 0;
    if (begin.kind == TLINK_KIND_MESH || begin.kind == TLINK_KIND_UV || begin.kind == TLINK_KIND_SKELETON) // before it changes
        for (uint32_t q = 0; q < st.head.entry_count && s->nsib < MAX_SIB; q++) {
            const TlinkStoreEntry* x = &st.entries[q];
            const char* a = tlink_store_string(&st, x->asset);
            uint8_t h[32];
            if ((x->kind == TLINK_KIND_MESH || x->kind == TLINK_KIND_UV || x->kind == TLINK_KIND_SKELETON) && *a && (int)q != e &&
                tlink_local_hash(C.content, a, x->kind, C.set.keep_notifies, h) && !memcmp(h, x->base_local, 32))
                s->sib[s->nsib++] = q;
        }
    TlinkStageReq rq = { C.content, folder, blob, &begin, e >= 0 ? &st.entries[e] : NULL, &C.set, resolve };
    tlink_stage_blob(&rq, &s->res);
    tlink_store_free(&st);
    re_remove_file(blob);
    s->session = re_atomic_load(&C.session);
    s->request = j->request, s->resolve = resolve, s->done = 0, s->commit_err = TLINK_OK, s->busy = 0;
    s->dirty_ok = j->a && resolve == TLINK_RESOLVE_TAKE_THEIRS, s->hit_unsaved = false;
    s->begin = begin;
    snprintf(s->folder, sizeof s->folder, "%s", folder);
    s->first_send = first;
    s->beside = resolve == TLINK_RESOLVE_KEEP_BOTH || C.set.conflict == TLINK_RESOLVE_KEEP_BOTH || (begin.flags & TLINK_SEND_KEEP_BOTH);
    s->backup[0] = 0;
    if (C.set.backups && s->res.err == TLINK_OK) {
        bool replaces = false;
        for (uint32_t i = 0; i < s->res.count; i++) replaces |= s->res.files[i].replaces;
        if (replaces) backup_new(folder, s->backup, sizeof s->backup);
    }
    if (s->res.err == TLINK_OK) slot_prepare(s); // flushed and backed up here, so the frame only renames
    if (s->res.err == TLINK_ERR_INCOMPATIBLE && listed && mi >= 0) { // shown in the diff while the item stays as it is
        for (uint32_t i = 0; i < v.models[mi].item_count; i++) {
            const TlinkItem* it = &v.items[v.models[mi].first_item + i];
            if (!same_item(it->item_id, lstr(&v, it->name), it->kind, begin.item_id, begin.name, begin.kind) || C.nover >= 64) continue;
            Override* o = &C.over[C.nover++];
            memcpy(o->model, begin.model, 16), memcpy(o->hash, it->hash, 32);
            o->item_id = it->item_id, o->kind = it->kind;
            o->reason = it->kind == TLINK_KIND_UV ? TLINK_REASON_TOPOLOGY : it->kind == TLINK_KIND_ANIMATION || it->kind == TLINK_KIND_SKELETON ? TLINK_REASON_SKELETON : TLINK_REASON_NOT_SUPPORTED;
        }
    }
    re_atomic_store(&s->used, 1);
    re_atomic_add(&C.staged, 1);
    result_ptr(R_STAGED, (uint32_t)(s - C.slot), NULL);
}

static const char* main_vpath(const TlinkStageResult* r, uint32_t kind) {
    static const char* const WANT[TLINK_KIND_COUNT][2] = { { NULL, NULL }, { ".rskm", ".rmesh" }, { ".rskm", ".rmesh" },
        { ".rmat", NULL }, { "", NULL }, { ".rskm", NULL }, { ".ranim", NULL } };
    for (int p = 0; p < 2 && WANT[kind][p]; p++)
        for (uint32_t i = 0; i < r->count; i++) {
            const char* v = r->files[i].vpath;
            size_t n = strlen(v), t = strlen(WANT[kind][p]);
            if (n && n >= t && !strcmp(v + n - t, WANT[kind][p])) return v;
        }
    return "";
}

static void committed(uint32_t si) {
    Slot* s = &C.slot[si];
    bool more = false;
    if (s->fill) { // a batch of animations given the skeleton (their local hash does not count its name)
        more = s->session >= 0 && s->commit_err == TLINK_OK && fill_batch(s);
        if (!more && s->backup[0]) tlink_prune_backups(C.content, s->folder, C.set.backups);
    } else if (s->res.err == TLINK_OK && s->commit_err == TLINK_OK && s->session >= 0) {
        TlinkStore st;
        if (store_open(s->folder, &st)) {
            const TlinkSendBegin* b = &s->begin;
            const char* asset = main_vpath(&s->res, b->kind);
            uint8_t local[32] = { 0 };
            tlink_local_hash(C.content, asset, b->kind, C.set.keep_notifies, local);
            if (s->beside) { // the Rivora's stays (seen: RV_NEWER), the Tlender's is a copy beside
                int e = tlink_store_find(&st, b->kind, b->item_id, b->name);
                if (e >= 0) memcpy(st.entries[e].base_src, b->content_hash, 32);
                tlink_store_put(&st, b->item_id, b->kind, b->name, asset, TLINK_ENTRY_BESIDE, b->content_hash, local);
            } else tlink_store_put(&st, b->item_id, b->kind, b->name, asset, 0, b->content_hash, local);
            for (uint32_t i = 0; i < s->nsib && !s->beside; i++) { // what shares the mesh's asset and was not edited here
                if (s->sib[i] >= st.head.entry_count) continue;
                TlinkStoreEntry* x = &st.entries[s->sib[i]];
                uint8_t h[32];
                if (!(x->flags & (TLINK_ENTRY_BESIDE | TLINK_ENTRY_SUPERSEDED)) &&
                    tlink_local_hash(C.content, tlink_store_string(&st, x->asset), x->kind, C.set.keep_notifies, h))
                    memcpy(x->base_local, h, 32);
            }
            store_write(s->folder, &st);
            tlink_store_free(&st);
            if (C.set.backups) tlink_prune_backups(C.content, s->folder, C.set.backups);
            resolve_drop(resolve_find(b->model, b->kind, b->item_id, b->name));
            if ((b->kind == TLINK_KIND_MESH || b->kind == TLINK_KIND_SKELETON) && !s->beside) {
                fill_start(s, asset);
                more = s->fill && fill_batch(s);
            }
        }
    }
    if (more) { // the slot stays staged: the next item and the next look at the files wait
        result_ptr(R_STAGED, si, NULL);
        return;
    }
    free(s->fill);
    s->fill = NULL, s->fill_n = s->fill_cap = s->fill_at = 0;
    re_atomic_store(&s->used, 0);
    re_atomic_add(&C.staged, -1);
    rediff();
}

static void sent_result(uint32_t request, const TlinkResult* r) {
    uint32_t i = 0;
    while (i < C.nsent && C.sent[i].request != request) i++;
    if (i == C.nsent) return;
    Sent s = C.sent[i];
    C.sent[i] = C.sent[--C.nsent];
    if (r->code == TLINK_OK && s.begin.kind == TLINK_KIND_MESH) { // what the Tlender's new object is made of (UV updates)
        char nm[65], kept[TLINK_PATH_MAX], dir[TLINK_PATH_MAX];
        memcpy(nm, r->new_name, 64), nm[64] = 0;
        if (tlink_kept_blob_path(C.content, s.folder, r->new_item_id ? r->new_item_id : s.begin.item_id,
                                 nm[0] && tlink_name_valid(nm, sizeof nm) ? nm : s.begin.name, kept, sizeof kept)) {
            snprintf(dir, sizeof dir, "%s", kept);
            char* sl = strrchr(dir, '/');
            if (sl) *sl = 0;
            if (re_make_dirs(dir) && tlink_path_inside(C.content, kept)) re_replace_file(s.blob, kept);
        }
    }
    re_remove_file(s.blob);
    if (r->code == TLINK_OK && (r->dropped || r->detail[0])) {
        char line[256];
        snprintf(line, sizeof line, "%.64s in the Tlender: %u left out%s%.*s", s.begin.name, r->dropped, r->detail[0] ? ": " : "",
                 (int)sizeof r->detail, r->detail);
        say("%s", line);
    }
    if (r->code != TLINK_OK) {
        char d[sizeof r->detail + 1];
        memcpy(d, r->detail, sizeof r->detail), d[sizeof r->detail] = 0;
        say("the Tlender refused: %s", d);
        rediff();
        return;
    }
    TlinkStore st;
    if (!store_open(s.folder, &st)) return;
    int e = tlink_store_find(&st, s.begin.kind, s.begin.item_id, s.begin.name);
    if (e < 0)
        for (uint32_t q = 0; q < st.head.entry_count; q++)
            if (st.entries[q].kind == s.begin.kind && !strcmp(tlink_store_string(&st, st.entries[q].asset), s.asset)) e = (int)q;
    char nn[65];
    memcpy(nn, r->new_name, 64), nn[64] = 0;
    if (nn[0] && !tlink_name_valid(nn, sizeof nn)) nn[0] = 0;
    if (r->new_item_id && e >= 0 && r->new_item_id != st.entries[e].item_id)
        tlink_store_follow(&st, e, r->new_item_id, nn, r->content_hash, s.begin.content_hash);
    else
        tlink_store_put(&st, r->new_item_id ? r->new_item_id : s.begin.item_id, s.begin.kind, nn[0] ? nn : s.begin.name, s.asset, 0,
                        r->content_hash, s.begin.content_hash);
    store_write(s.folder, &st);
    tlink_store_free(&st);
    rediff();
}

// ---------------------------------------------------------------------------------------------------------------------
// Worker: the jobs
// ---------------------------------------------------------------------------------------------------------------------
static void session_reset(void) {
    free(C.list), C.list = NULL, C.list_len = 0;
    C.linked = C.filed = false;
    C.nresolve = 0, C.nover = 0, C.nwait = 0, C.nignored = 0, C.nnew = 0, C.nauto = 0;
    for (uint32_t i = 0; i < C.nsent; i++) re_remove_file(C.sent[i].blob);
    C.nsent = 0;
    C.nwatched = 0, C.watch_moved = false;
    re_atomic_store(&C.queued, 0);
}

static void run_job(Msg* j) {
    switch (j->type) {
    case J_SETTINGS:
        if (j->ptr) C.set = *(TlinkSettings*)j->ptr;
        free(j->ptr);
        rediff();
        break;
    case J_SESSION:
        session_reset();
        memcpy(&C.peer, j->d, sizeof C.peer);
        C.linked = true;
        break;
    case J_FILE:
        memcpy(&C.file, j->d, sizeof C.file);
        C.filed = true;
        free(C.list), C.list = NULL, C.list_len = 0;
        break;
    case J_RESET: session_reset(); break;
    case J_LIST: {
        uint32_t len = j->len;
        memcpy(&len, j->d, 4);
        TlinkListView v;
        char why[128];
        if (!j->ptr || !tlink_list_view(j->ptr, len, &v, why, sizeof why)) {
            free(j->ptr);
            break;
        }
        TlinkListView old;
        if ((v.head->flags & TLINK_LIST_DELTA) && list_view(&old)) {
            uint32_t nl = 0;
            uint8_t* m = list_merge(&old, &v, &nl);
            if (m) free(C.list), C.list = m, C.list_len = nl;
            free(j->ptr);
        } else free(C.list), C.list = j->ptr, C.list_len = len;
        rediff();
        break;
    }
    case J_DIFF_REQ: rediff(); break;
    case J_WATCH:
        watch_look();
        re_atomic_store(&C.watching, 0);
        break;
    case J_RECV:
        if (C.nwait == C.cwait) {
            uint32_t cap = C.cwait ? C.cwait * 2 : 16;
            Msg* a = realloc(C.wait, sizeof *a * cap);
            if (!a) {
                refuse_recv(j, TLINK_ERR_NO_MEMORY, "no memory");
                break;
            }
            C.wait = a, C.cwait = cap;
        }
        C.wait[C.nwait++] = *j;
        break;
    case J_COMMITTED: committed(j->a); break;
    case J_PULL_IN: {
        uint32_t len;
        memcpy(&len, j->d, 4);
        TlinkPullView p;
        char why[128];
        if (j->ptr && tlink_pull_view(j->ptr, len, &p, why, sizeof why)) {
            AskRow* rows = calloc(p.head->count ? p.head->count : 1, sizeof *rows);
            for (uint32_t i = 0; rows && i < p.head->count; i++) {
                memcpy(rows[i].key.model, p.refs[i].model, 16);
                rows[i].key.item_id = p.refs[i].item_id, rows[i].key.kind = p.refs[i].kind;
                snprintf(rows[i].key.name, sizeof rows[i].key.name, "%s", tlink_str(p.strings, p.string_bytes, p.refs[i].name));
            }
            if (rows) export_rows(rows, p.head->count, j->request, j->request);
            free(rows);
        }
        free(j->ptr);
        break;
    }
    case J_ASK: {
        Ask* a = j->ptr;
        if (a) {
            if (a->dir == TLINK_DIR_RECEIVE) send_pull(a->rows, a->n);
            else export_rows(a->rows, a->n, 0, 0);
        }
        free(a);
        break;
    }
    case J_SENT_IDS: {
        SendList* l = j->ptr;
        for (uint32_t i = 0; l && i < l->n; i++) {
            if (!l->ids[i]) {
                re_remove_file(l->path[i]);
                continue;
            }
            Sent* a = realloc(C.sent, sizeof *a * (C.nsent + 1));
            if (!a) break;
            C.sent = a;
            Sent* s = &C.sent[C.nsent++];
            memset(s, 0, sizeof *s);
            s->request = l->ids[i], s->begin = l->begin[i];
            snprintf(s->asset, sizeof s->asset, "%s", l->asset[i]);
            snprintf(s->blob, sizeof s->blob, "%s", l->path[i]);
            known_folder(s->begin.model, s->folder, sizeof s->folder);
        }
        free(l);
        break;
    }
    case J_XFER_END:
        for (uint32_t i = 0; i < C.nsent; i++)
            if (C.sent[i].request == j->request) {
                if (j->a != TLINK_OK || C.sent[i].begin.kind != TLINK_KIND_MESH) re_remove_file(C.sent[i].blob);
                if (j->a != TLINK_OK) C.sent[i] = C.sent[--C.nsent], say("%s", "an item could not be sent");
                break;
            }
        break;
    case J_RESULT: sent_result(j->request, (const TlinkResult*)j->d); break;
    case J_RESOLVE: {
        ItemKey k;
        memcpy(&k, j->d, sizeof k);
        if (k.a == TLINK_RESOLVE_KEEP_MINE || k.a == TLINK_RESOLVE_LOCK) {
            char folder[512];
            TlinkStore st;
            TlinkListView v;
            if (!known_folder(k.model, folder, sizeof folder) || !list_view(&v) || !store_open(folder, &st)) break;
            int mi = list_model(&v, k.model), e = tlink_store_find(&st, k.kind, k.item_id, k.name);
            for (uint32_t i = 0; mi >= 0 && e >= 0 && i < v.models[mi].item_count; i++) {
                const TlinkItem* it = &v.items[v.models[mi].first_item + i];
                if (!same_item(it->item_id, lstr(&v, it->name), it->kind, k.item_id, k.name, k.kind)) continue;
                memcpy(st.entries[e].base_src, it->hash, 32); // (seen: what differs now is the Rivora's)
                if (tlink_hash_is_zero(st.entries[e].base_local)) st.entries[e].base_local[0] = 1;
                if (k.a == TLINK_RESOLVE_LOCK) st.entries[e].flags |= TLINK_ENTRY_LOCKED;
            }
            store_write(folder, &st);
            tlink_store_free(&st);
            rediff();
        } else if (k.a == TLINK_RESOLVE_TAKE_THEIRS || k.a == TLINK_RESOLVE_KEEP_BOTH) {
            resolve_set(&k);
            AskRow row;
            memset(&row, 0, sizeof row);
            row.key = k;
            send_pull(&row, 1);
        }
        break;
    }
    case J_UNLOCK: {
        ItemKey k;
        memcpy(&k, j->d, sizeof k);
        char folder[512];
        TlinkStore st;
        if (!known_folder(k.model, folder, sizeof folder) || !store_open(folder, &st)) break;
        int e = tlink_store_find(&st, k.kind, k.item_id, k.name);
        if (e >= 0) st.entries[e].flags &= ~(uint32_t)TLINK_ENTRY_LOCKED, store_write(folder, &st);
        tlink_store_free(&st);
        rediff();
        break;
    }
    case J_IGNORE:
        if (C.nignored < 64) memcpy(C.ignored[C.nignored++], j->d, 16);
        rediff();
        break;
    case J_ADOPT: {
        TlinkListView v;
        if (!list_view(&v)) break;
        int mi = list_model(&v, j->d);
        if (mi < 0) break;
        const TlinkModel* tm = &v.models[mi];
        char folder[512] = "";
        TlinkKnownModel* known = malloc(sizeof *known * MAX_KNOWN);
        uint32_t nk = known ? known_scan(known, MAX_KNOWN) : 0;
        TlinkVerdict verdict = model_verdict(&v, (uint32_t)mi, known, nk, folder, sizeof folder);
        free(known);
        if (verdict != TLINK_MODEL_ADOPT_ASK) break;
        TlinkStore st;
        if (!j->a) { // a new folder "<Name>_2"
            if (new_folder(lstr(&v, tm->name), folder, sizeof folder) && model_store_make(folder, tm->uuid, lstr(&v, tm->name), &st)) tlink_store_free(&st);
        } else {
            TlinkStore had;
            bool old = store_open(folder, &had);
            if (!old && !model_store_make(folder, tm->uuid, lstr(&v, tm->name), &had)) break;
            memcpy(had.head.uuid, tm->uuid, 16); // this model's folder now
            if (C.filed) memcpy(had.head.file_uid, C.file.file_uid, 16);
            tlink_folder_make(C.content, folder);
            static const uint8_t zero[32] = { 0 };
            for (uint32_t i = 0; i < tm->item_count; i++) { // the assets that are there, matched by name
                const TlinkItem* it = &v.items[tm->first_item + i];
                const char* name = lstr(&v, it->name);
                if (it->kind == TLINK_KIND_UV || it->kind == TLINK_KIND_SKELETON || tlink_store_find(&had, it->kind, it->item_id, name) >= 0) continue;
                char file[80], vp[600], d[TLINK_PATH_MAX];
                if (!tlink_item_file_name(name, it->kind, &C.set, file, sizeof file)) continue;
                const char* const exts[3] = { it->kind == TLINK_KIND_MESH ? "rskm" : it->kind == TLINK_KIND_TEXTURE ? "png" : NULL,
                                              it->kind == TLINK_KIND_MESH ? "rmesh" : it->kind == TLINK_KIND_TEXTURE ? "jpg" : NULL,
                                              it->kind == TLINK_KIND_TEXTURE ? "exr" : NULL };
                for (int q = 0; q < 3; q++) {
                    if (q && !exts[q]) continue;
                    if (!tlink_asset_vpath(folder, it->kind, file, false, exts[q], vp, sizeof vp) || !tlink_disk_of(C.content, vp, d, sizeof d) || !tlink_file_exists(d)) continue;
                    uint8_t local[32] = { 0 };
                    tlink_local_hash(C.content, vp, it->kind, C.set.keep_notifies, local);
                    tlink_store_put(&had, it->item_id, it->kind, name, vp, TLINK_ENTRY_MAPPED, zero, local);
                    break;
                }
            }
            store_write(folder, &had);
            tlink_store_free(&had);
        }
        rediff();
        break;
    }
    case J_FREE: {
        ViewBlock* b = j->ptr;
        if (b) free(b->models), free(b->rows), free(b);
        break;
    }
    default: break;
    }
}

static int worker(void* arg) {
    (void)arg;
    re_thread_set_low_priority(true);
    int32_t seen = re_gate_wait(C.gate, -1);
    while (!re_atomic_load(&C.stop)) {
        Msg j;
        if (ring_pop(&C.jobs, &j)) {
            run_job(&j);
            re_atomic_store(&C.queued, (int32_t)C.nwait);
            re_atomic_store(&C.moved, C.watch_moved);
            re_atomic_add(&C.inflight, -job_counts(j.type));
            continue;
        }
        if (C.nwait && !re_atomic_load(&C.staged)) { // one item applied at a time
            Msg m = C.wait[0];
            memmove(C.wait, C.wait + 1, sizeof *C.wait * --C.nwait);
            stage_one(&m);
            re_atomic_store(&C.queued, (int32_t)C.nwait);
            continue;
        }
        seen = re_gate_wait(C.gate, seen);
    }
    return 0;
}

// ---------------------------------------------------------------------------------------------------------------------
// Main thread
// ---------------------------------------------------------------------------------------------------------------------
static void set_message(const char* m) {
    TlinkStatus* st = tlink_net_status_mut();
    snprintf(st->message, sizeof st->message, "%s", m);
}

void tlink_core_start(const TlinkHost* host, const TlinkSettings* s) {
    if (C.running || !host || !host->content_disk) return;
    ReGate* gate = C.gate;
    memset(&C, 0, sizeof C);
    C.gate = gate ? gate : re_gate_create();
    C.host = *host;
    snprintf(C.content, sizeof C.content, "%s", host->content_disk);
    C.set = *s;
    C.jobs.m = calloc(RING, sizeof(Msg)), C.results.m = calloc(RING, sizeof(Msg));
    C.slot = calloc(SLOTS, sizeof(Slot));
    C.changed = calloc(TLINK_STAGE_MAX_FILES, 512);
    if (!C.gate || !C.jobs.m || !C.results.m || !C.slot || !C.changed) return;
    C.running = true;
    C.thread = re_thread_start(worker, NULL);
    if (!C.thread) C.running = false;
}

static void slot_drop(Slot* s) {
    for (uint32_t i = s->done; i < s->res.count; i++) re_remove_file(s->res.files[i].temp_disk);
}

void tlink_core_stop(void) {
    if (!C.running) return;
    re_atomic_store(&C.stop, 1);
    re_gate_bump(C.gate);
    re_thread_join(C.thread);
    C.running = false;
    Msg m;
    while (ring_pop(&C.jobs, &m))
        if (m.ptr) {
            if (m.type == J_FREE) {
                ViewBlock* b = m.ptr;
                free(b->models), free(b->rows);
            }
            free(m.ptr);
        }
    while (ring_pop(&C.results, &m))
        if (m.type == R_VIEW) {
            ViewBlock* b = m.ptr;
            free(b->models), free(b->rows), free(b);
        } else free(m.ptr);
    for (int i = 0; i < SLOTS; i++) {
        if (C.slot[i].used) slot_drop(&C.slot[i]);
        free(C.slot[i].fill);
    }
    if (C.view) free(C.view->models), free(C.view->rows), free(C.view);
    session_reset();
    free(C.resolves), free(C.sent), free(C.wait), free(C.watched);
    free(C.jobs.m), free(C.results.m), free(C.slot), free(C.changed);
    ReGate* gate = C.gate;
    memset(&C, 0, sizeof C);
    C.gate = gate;
}

void tlink_core_settings(const TlinkSettings* s) {
    if (!C.running) return;
    TlinkSettings* c = malloc(sizeof *c);
    if (!c) return;
    *c = *s;
    if (!job_simple(J_SETTINGS, 0, 0, c, NULL, 0)) free(c);
}

static void view_drop(void) {
    if (C.view && job_simple(J_FREE, 0, 0, C.view, NULL, 0)) C.view = NULL;
}

// The editor holds unsaved edits of that item's asset
static bool item_dirty(const TlinkSendBegin* b) {
    if (!C.host.asset_dirty || !C.view) return false;
    for (uint32_t i = 0; i < C.view->v.row_count; i++) {
        const TlinkViewRow* r = &C.view->rows[i];
        if (r->kind == b->kind && r->asset[0] && !memcmp(C.view->models[r->model].uuid, b->model, 16) &&
            same_item(r->item_id, r->name, r->kind, b->item_id, b->name, b->kind))
            return C.host.asset_dirty(C.host.user, r->asset);
    }
    return false;
}

void tlink_core_event(TlinkNetEvent* ev) {
    if (!C.running) return;
    switch (ev->type) {
    case TLNE_WELCOME: job_simple(J_SESSION, 0, 0, NULL, tlink_net_peer(), sizeof(TlinkNetPeer)); break;
    case TLNE_FILE_OPEN:
        job_simple(J_FILE, 0, 0, NULL, ev->small, sizeof(TlinkFileOpen));
        tlink_net_post_msg(TLINK_MSG_LIST_REQ, tlink_net_next_request(), NULL, 0);
        break;
    case TLNE_FILE_CLOSED:
    case TLNE_CLOSED:
        re_atomic_add(&C.session, 1);
        view_drop();
        job_simple(J_RESET, 0, 0, NULL, NULL, 0);
        break;
    case TLNE_MSG:
        if (ev->msg_type == TLINK_MSG_LIST || ev->msg_type == TLINK_MSG_CHANGED) {
            if (ev->buf && job_simple(J_LIST, ev->request, 0, ev->buf, &ev->len, 4)) ev->buf = NULL;
        } else if (ev->msg_type == TLINK_MSG_PULL) {
            if (ev->buf && job_simple(J_PULL_IN, ev->request, 0, ev->buf, &ev->len, 4)) ev->buf = NULL;
        } else if (ev->msg_type == TLINK_MSG_RESULT && ev->small_len == sizeof(TlinkResult))
            job_simple(J_RESULT, ev->request, 0, NULL, ev->small, sizeof(TlinkResult));
        else if (ev->msg_type == TLINK_MSG_LIST_REQ) job_simple(J_DIFF_REQ, 0, 0, NULL, NULL, 0);
        break;
    case TLNE_RECV_DONE:
        if (!ev->buf || !job_simple(J_RECV, ev->request, item_dirty(ev->buf), NULL, ev->buf, sizeof(TlinkSendBegin))) {
            TlinkResult r;
            tlink_result_make(&r, TLINK_ERR_BUSY, TLINK_PENDING, NULL, "the Rivora's queue is full");
            tlink_net_post_msg(TLINK_MSG_RESULT, ev->request, &r, sizeof r);
        }
        break;
    case TLNE_SENT:
    case TLNE_SEND_FAIL: job_simple(J_XFER_END, ev->request, ev->type == TLNE_SENT ? TLINK_OK : ev->code, NULL, NULL, 0); break;
    default: break;
    }
}

// Edited in an editor since the item arrived, without the person's word to drop it: nothing (more) replaced. The files
// already renamed in an earlier frame are asked too, so assets_changed never reloads over edits made meanwhile
static bool commit_unsaved(const Slot* s) {
    if (s->dirty_ok || !C.host.asset_dirty) return false;
    for (uint32_t i = 0; i < s->res.count; i++)
        if (s->res.files[i].replaces && s->res.files[i].vpath[0] && C.host.asset_dirty(C.host.user, s->res.files[i].vpath)) return true;
    return false;
}

#define COMMIT_BUDGET_S 0.00008 // past this a frame starts no other rename (one always goes: ~0.3 ms on NTFS)
// A staged item: committed (at most `budget` files now and within the frame's time), answered, its assets reloaded; false:
// more files next frame
static bool commit_slot(uint32_t si, uint32_t* budget) {
    Slot* s = &C.slot[si];
    bool stale = s->session != re_atomic_load(&C.session);
    bool fill = s->fill != NULL;
    if (s->res.err == TLINK_OK && !stale) {
        double t0 = re_time_seconds();
        for (uint32_t now = 0; s->done < s->res.count; now++) {
            if (!*budget || (now && re_time_seconds() - t0 > COMMIT_BUDGET_S)) return false;
            TlinkStaged* f = &s->res.files[s->done];
            uint64_t size = 0;
            int64_t mt = 0;
            bool dir;
            bool saved = f->replaces && s->seen_time[s->done] && re_file_stat(f->final_disk, &size, &mt, &dir) &&
                         (size != s->seen_size[s->done] || mt != s->seen_time[s->done]); // saved in the editor since the stage
            if (fill && (saved || (C.host.asset_dirty && C.host.asset_dirty(C.host.user, f->vpath)))) { // that one left alone
                re_remove_file(f->temp_disk);
                f->vpath[0] = 0;
                s->done++;
                continue;
            }
            if (saved) {
                s->commit_err = TLINK_ERR_CONFLICT;
                slot_drop(s);
                break;
            }
            if (!fill && commit_unsaved(s)) {
                s->commit_err = TLINK_ERR_CONFLICT, s->hit_unsaved = true;
                slot_drop(s);
                break;
            }
            TlinkErr e = tlink_commit_one(f);
            (*budget)--;
            if (e == TLINK_ERR_BUSY && ++s->busy < 600) return false;
            if (e != TLINK_OK) {
                s->commit_err = TLINK_ERR_IO;
                slot_drop(s);
                break;
            }
            s->done++;
        }
    } else slot_drop(s);
    TlinkStatus* st = tlink_net_status_mut();
    if (!stale && fill) { // the animations renamed: reloaded (the item's RESULT went before)
        uint32_t n = 0;
        for (uint32_t i = 0; i < s->done; i++)
            if (s->res.files[i].vpath[0]) memcpy(C.changed[n++], s->res.files[i].vpath, 512);
        if (n && C.host.assets_changed) C.host.assets_changed(C.host.user, (const char(*)[512])C.changed, n);
        if (s->commit_err != TLINK_OK) set_message("the animations could not be given the skeleton");
    } else if (!stale) {
        TlinkErr code = s->res.err != TLINK_OK ? (TlinkErr)s->res.err : (TlinkErr)s->commit_err;
        TlinkResult r;
        tlink_result_make(&r, code, code == TLINK_OK ? TLINK_SAME : code == TLINK_ERR_CONFLICT ? TLINK_CONFLICT : TLINK_INCOMPATIBLE, s->begin.content_hash,
                          code == TLINK_OK ? s->res.detail : s->commit_err == TLINK_ERR_IO ? "the files could not be replaced"
                          : s->hit_unsaved ? "the editor has unsaved changes of that asset"
                          : s->commit_err == TLINK_ERR_CONFLICT ? "saved in the Rivora meanwhile: nothing replaced" : s->res.detail);
        r.dropped = s->res.dropped;
        tlink_net_post_msg(TLINK_MSG_RESULT, s->request, &r, sizeof r);
        if (code != TLINK_OK) {
            st->last_error = code;
            set_message(r.detail);
            if (code == TLINK_ERR_CONFLICT && C.host.show_window) C.host.show_window(C.host.user);
        } else {
            uint32_t n = 0;
            for (uint32_t i = 0; i < s->res.count; i++)
                if (s->res.files[i].vpath[0]) memcpy(C.changed[n++], s->res.files[i].vpath, 512);
            if (n && C.host.assets_changed) C.host.assets_changed(C.host.user, (const char(*)[512])C.changed, n);
            if (s->res.detail[0]) set_message(s->res.detail);
            if (s->first_send && C.set.place_first && s->begin.kind == TLINK_KIND_MESH && !C.place_pending) {
                const char* v = main_vpath(&s->res, TLINK_KIND_MESH);
                if (*v) C.place_pending = true, snprintf(C.place_vpath, sizeof C.place_vpath, "%s", v);
            }
            if ((s->begin.flags & TLINK_SEND_LAST) && C.place_pending) {
                C.place_pending = false;
                char msg[200] = "";
                if (C.host.place_model && !C.host.place_model(C.host.user, C.place_vpath, msg, sizeof msg)) set_message(msg);
            }
        }
    }
    Msg m;
    memset(&m, 0, sizeof m);
    m.type = J_COMMITTED, m.a = si;
    if (stale) s->session = -1;
    return job(&m);
}

void tlink_core_frame(double now) {
    if (!C.running) return;
    if (C.view && now - C.watch_at >= WATCH_S && !re_atomic_load(&C.watching)) { // (no view: no link, nothing to watch)
        C.watch_at = now;
        re_atomic_store(&C.watching, 1);
        if (!job_simple(J_WATCH, 0, 0, NULL, NULL, 0)) re_atomic_store(&C.watching, 0);
    }
    static Msg held; // a commit that did not fit this frame's budget
    static bool holding;
    uint32_t budget = 8;
    if (holding) {
        if (!commit_slot(held.a, &budget)) return;
        holding = false;
    }
    for (int i = 0; i < 32; i++) {
        Msg m;
        if (!ring_pop(&C.results, &m)) break;
        if (m.type == R_VIEW) {
            view_drop();
            C.view = m.ptr;
            C.dirty_at = 0;
            TlinkStatus* st = tlink_net_status_mut();
            st->models = C.view->v.model_count, st->items = C.view->items, st->differing = C.view->differing, st->conflicts = C.view->conflicts;
        } else if (m.type == R_STAGED) {
            if (!commit_slot(m.a, &budget)) {
                held = m, holding = true;
                break;
            }
        } else if (m.type == R_SEND) {
            SendList* l = m.ptr;
            const char* paths[MAX_SEND];
            for (uint32_t k = 0; k < l->n; k++) paths[k] = l->path[k];
            uint32_t batch = l->batch;
            if (!tlink_net_send_batch(l->begin, paths, l->n, &batch, l->ids)) {
                memset(l->ids, 0, sizeof l->ids);
                set_message("The transfer queue is full");
            }
            job_simple(J_SENT_IDS, 0, 0, l, NULL, 0);
        } else if (m.type == R_MESSAGE) set_message((const char*)m.d);
    }
    // unsaved edits in the editor count as "the Rivora changed it"
    for (uint32_t k = 0; C.view && C.host.asset_dirty && k < 128 && C.dirty_at < C.view->v.row_count; k++, C.dirty_at++) {
        TlinkViewRow* r = &C.view->rows[C.dirty_at];
        if (!r->asset[0] || (r->state != TLINK_SAME && r->state != TLINK_TL_NEWER) || r->reason == TLINK_REASON_SUPERSEDED) continue;
        if (C.host.asset_dirty(C.host.user, r->asset)) r->state = r->state == TLINK_SAME ? TLINK_RV_NEWER : TLINK_CONFLICT;
    }
}

uint32_t tlink_core_busy(void) {
    if (!C.running) return 0;
    return (uint32_t)(re_atomic_load(&C.inflight) + re_atomic_load(&C.staged) + re_atomic_load(&C.queued) + re_atomic_load(&C.moved)) +
           ring_count(&C.results);
}

// ---- tlink.h: the window's lists and what the person asks ----
const TlinkView* tlink_view(void) { return C.view ? &C.view->v : &C.empty; }

static bool view_ok(uint32_t generation) {
    uint32_t s = tlink_net_status_mut()->state;
    if (!C.running || !C.view || (s != TLINK_CONNECTED && s != TLINK_TRANSFERRING)) {
        if (C.running) set_message("The link is down");
        return false;
    }
    if (C.view->v.generation != generation) {
        set_message("The list changed: try again");
        return false;
    }
    return true;
}
static void row_key(uint32_t row, ItemKey* k, uint32_t a) {
    const TlinkViewRow* r = &C.view->rows[row];
    memset(k, 0, sizeof *k);
    memcpy(k->model, C.view->models[r->model].uuid, 16);
    k->item_id = r->item_id, k->kind = r->kind, k->a = a;
    snprintf(k->name, sizeof k->name, "%s", r->name);
}

bool tlink_request(int dir, const uint32_t* rows, uint32_t n, uint32_t generation) {
    if (!view_ok(generation) || !n || n > MAX_SEND) return false;
    for (uint32_t i = 0; i < n; i++) {
        if (rows[i] >= C.view->v.row_count) return false;
        uint32_t s = C.view->rows[rows[i]].state;
        const TlinkViewRow* r = &C.view->rows[rows[i]];
        // (R5) a changed mesh the Tlender never replaces still goes, as a NEW object (TLINK_SEND_AS_NEW, export_rows)
        bool as_new = r->kind == TLINK_KIND_MESH && s == TLINK_INCOMPATIBLE && r->reason == TLINK_REASON_NOT_SUPPORTED && r->asset[0];
        bool ok = dir == TLINK_DIR_RECEIVE ? s == TLINK_TL_NEWER || s == TLINK_ONLY_TL : s == TLINK_RV_NEWER || s == TLINK_ONLY_RV || as_new;
        if (!ok) {
            set_message(s == TLINK_CONFLICT ? "Both sides changed it: choose which one stays" : "That item cannot go that way");
            return false;
        }
    }
    Ask* a = calloc(1, sizeof *a + sizeof(AskRow) * n);
    if (!a) return false;
    a->dir = dir, a->n = n;
    for (uint32_t i = 0; i < n; i++) {
        row_key(rows[i], &a->rows[i].key, 0);
        snprintf(a->rows[i].asset, sizeof a->rows[i].asset, "%s", C.view->rows[rows[i]].asset);
    }
    if (job_simple(J_ASK, 0, 0, a, NULL, 0)) return true;
    free(a);
    return false;
}

bool tlink_request_all_changed(int dir) {
    if (!C.view) return false;
    uint32_t rows[MAX_SEND], n = 0, want = dir == TLINK_DIR_RECEIVE ? TLINK_TL_NEWER : TLINK_RV_NEWER;
    for (uint32_t i = 0; i < C.view->v.row_count && n < MAX_SEND; i++)
        if (C.view->rows[i].state == want) rows[n++] = i;
    return n && tlink_request(dir, rows, n, C.view->v.generation);
}

bool tlink_resolve(uint32_t row, uint32_t generation, TlinkResolve choice) {
    if (!view_ok(generation) || row >= C.view->v.row_count || choice == TLINK_RESOLVE_ASK) return false;
    uint32_t s = C.view->rows[row].state;
    if (s != TLINK_CONFLICT && s != TLINK_TL_NEWER && !(s == TLINK_INCOMPATIBLE && C.view->rows[row].reason == TLINK_REASON_LOCKED)) {
        set_message("Nothing to resolve there");
        return false;
    }
    ItemKey k;
    row_key(row, &k, choice);
    return job_simple(J_RESOLVE, 0, 0, NULL, &k, sizeof k);
}

bool tlink_unlock(uint32_t row, uint32_t generation) {
    if (!view_ok(generation) || row >= C.view->v.row_count) return false;
    ItemKey k;
    row_key(row, &k, 0);
    return job_simple(J_UNLOCK, 0, 0, NULL, &k, sizeof k);
}

bool tlink_adopt(uint32_t model, uint32_t generation, bool same_model) {
    if (!view_ok(generation) || model >= C.view->v.model_count || C.view->models[model].verdict != TLINK_MODEL_ADOPT_ASK) return false;
    return job_simple(J_ADOPT, 0, same_model, NULL, C.view->models[model].uuid, 16);
}

bool tlink_ignore(uint32_t model, uint32_t generation) {
    if (!view_ok(generation) || model >= C.view->v.model_count) return false;
    return job_simple(J_IGNORE, 0, 0, NULL, C.view->models[model].uuid, 16);
}
