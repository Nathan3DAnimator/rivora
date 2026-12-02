// (2026-11-26, Q24.2) The EQS (eqs.h): the .rquery assets, the examples, the requests run on the workers.
// A request's life: eqs_run gathers its contexts on the main thread (the querier, the target, the tagged actors, the
// actors a generator wants: copies, the worker never reads the world) -> a worker generates the items and runs every
// test but the lines of sight (the NavMesh read under navmesh_read_begin) -> the next frame its lines of sight go as one
// async trace batch -> the frame after, the filters and the scores, the result. A query a worker at a time.
#include "eqs.h"

#include <ctype.h>
#include <math.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include "ai.h"
#include "async.h"
#include "components.h"
#include "gameplay_tags.h"
#include "i18n.h"
#include "io_json.h"
#include "navmesh.h"
#include "platform.h"
#include "platform_files.h"
#include "scene_query.h"

#define EQS_MAX_ASSETS 256
#define EQS_SLOTS 16
#define EQS_MAX_CTX 64      // tagged / candidate actors a request copies
#define EQS_DEBUG 4         // the last queries kept for the AI Debug view

static struct {
    char root[600];
    bool scanned;
    EqsQuery* q[EQS_MAX_ASSETS];
    uint32_t nq;
} S;

typedef struct EqsItem { float p[3]; Entity actor; float score; uint8_t out, tagged, pad[2]; } EqsItem;
typedef struct EqsReq {
    uint32_t id;
    uint8_t stage, status, needs_trace, pad;
    const EqsQuery* q;
    Entity querier, target;
    float qpos[3], qfwd[3], tpos[3], tfwd[3];
    bool has_target;
    float tagged[EQS_MAX_CTX][3];   // the tests' EQC_TAGGED context (the first such test's tag)
    uint32_t ntagged;
    float cand[EQS_MAX_CTX][3];     // EQG_ACTORS: the actors' places
    Entity cand_e[EQS_MAX_CTX];
    uint8_t cand_tag[EQS_MAX_CTX];  // each one has the EQT_TAG test's tag
    uint32_t ncand;
    EqsItem items[EQS_MAX_ITEMS];
    uint32_t nitems;
    float vals[EQS_MAX_TESTS][EQS_MAX_ITEMS];
    SqQuery traces[EQS_MAX_ITEMS]; // (the lines of sight, made by the worker: the game thread copies them)
    uint32_t ntraces;
    uint32_t sq_handle;
    volatile int32_t worker_done;
    double worker_ms, t_end;
    int32_t chosen;
    uint32_t seed;
} EqsReq;
enum { ST_FREE = 0, ST_QUEUED, ST_WORKING, ST_WORKED, ST_TRACING, ST_FINISHING, ST_DONE };

static EqsReq* g_req; // [EQS_SLOTS] (made once)
static uint32_t g_next_id = 1;
static EqsStats g_stats;
typedef struct DebugQ { float p[256][3]; float s[256]; uint32_t n; int32_t chosen; } DebugQ;
static DebugQ g_dbg[EQS_DEBUG];
static uint32_t g_dbg_next;

static uint32_t vpath_hash(const char* vpath) {
    uint32_t h = 2166136261u;
    for (const char* c = vpath; *c; c++) h = (h ^ (uint8_t)tolower((unsigned char)*c)) * 16777619u;
    return h ? h : 1u;
}
static void disk_of(const char* vpath, char* out, size_t cap) {
    if (!strncmp(vpath, "/Content", 8)) snprintf(out, cap, "%s%s", S.root, vpath + 8);
    else snprintf(out, cap, "%s", vpath);
}
static void vpath_of(const char* disk, char* out, size_t cap) {
    size_t rl = strlen(S.root);
    if (!strncmp(disk, S.root, rl)) snprintf(out, cap, "/Content%s", disk + rl);
    else snprintf(out, cap, "%s", disk);
}
static bool file_exists(const char* path) {
    FILE* f = re_fopen(path, "rb");
    if (f) fclose(f);
    return f != NULL;
}
static char* read_text(const char* path, size_t* len) {
    FILE* f = re_fopen(path, "rb");
    if (!f) return NULL;
    fseek(f, 0, SEEK_END);
    long n = ftell(f);
    fseek(f, 0, SEEK_SET);
    char* t = n > 0 ? malloc((size_t)n + 1) : NULL; // (a load, not a frame)
    if (t && fread(t, 1, (size_t)n, f) != (size_t)n) free(t), t = NULL;
    fclose(f);
    if (t) t[n] = 0, *len = (size_t)n;
    return t;
}

// --- the asset ---
bool eqs_save(EqsQuery* q) {
    JsonWriter w;
    jw_init(&w);
    jw_obj_begin(&w);
    jw_kint(&w, "version", EQS_VERSION);
    jw_kint(&w, "generator", q->generator);
    jw_kint(&w, "context", q->gen_context);
    jw_kint(&w, "result", q->result);
    jw_kbool(&w, "project", q->project != 0);
    jw_kfloats(&w, "size", (float[]){ q->radius, q->spacing, q->inner }, 3);
    jw_kint(&w, "rings", q->rings);
    jw_kint(&w, "per_ring", q->per_ring);
    jw_kstr(&w, "actors", q->gen_tag);
    jw_key(&w, "tests");
    jw_arr_begin(&w);
    for (uint32_t i = 0; i < q->ntests; i++) {
        const EqsTest* t = &q->tests[i];
        jw_obj_begin(&w);
        jw_kint(&w, "kind", t->kind);
        jw_kint(&w, "purpose", t->purpose);
        jw_kint(&w, "context", t->context);
        jw_kbool(&w, "prefer_greater", t->prefer_greater != 0);
        jw_kbool(&w, "visible", t->want_visible != 0);
        jw_kfloats(&w, "range", (float[]){ t->min, t->max }, 2);
        jw_kfloat(&w, "weight", t->weight);
        jw_kstr(&w, "tag", t->tag);
        jw_obj_end(&w);
    }
    jw_arr_end(&w);
    jw_obj_end(&w);
    bool ok = !w.fail;
    if (ok) {
        char tmp[720];
        snprintf(tmp, sizeof tmp, "%s.tmp", q->path);
        FILE* f = re_fopen(tmp, "wb");
        ok = f && fwrite(w.buf, 1, w.len, f) == w.len;
        if (f) ok = fclose(f) == 0 && ok;
        ok = ok && re_replace_file(tmp, q->path);
    }
    jw_free(&w);
    return ok;
}

static bool parse_into(EqsQuery* q, const char* text, size_t len) {
    JsonDoc doc;
    char err[160];
    if (!json_parse(text, len, &doc, err, sizeof err)) return false;
    q->generator = (uint8_t)json_get_int(&doc.root, "generator", EQG_GRID);
    if (q->generator >= EQG_COUNT) q->generator = EQG_GRID;
    q->gen_context = (uint8_t)json_get_int(&doc.root, "context", EQC_QUERIER);
    if (q->gen_context > EQC_TARGET) q->gen_context = EQC_QUERIER;
    q->result = (uint8_t)json_get_int(&doc.root, "result", EQR_BEST);
    q->project = json_get_bool(&doc.root, "project", true);
    float sz[3] = { 1000.0f, 150.0f, 0.0f };
    json_get_floats(&doc.root, "size", sz, 3);
    q->radius = sz[0], q->spacing = sz[1], q->inner = sz[2];
    q->rings = (uint32_t)json_get_int(&doc.root, "rings", 3);
    q->per_ring = (uint32_t)json_get_int(&doc.root, "per_ring", 16);
    snprintf(q->gen_tag, EQS_NAME, "%s", json_get_str(&doc.root, "actors", ""));
    const JsonValue* ts = json_get(&doc.root, "tests");
    q->ntests = 0;
    for (size_t i = 0; i < json_len(ts) && q->ntests < EQS_MAX_TESTS; i++) {
        const JsonValue* o = json_at(ts, i);
        EqsTest* t = &q->tests[q->ntests++];
        memset(t, 0, sizeof *t);
        t->kind = (uint8_t)json_get_int(o, "kind", EQT_DISTANCE);
        if (t->kind >= EQT_COUNT) t->kind = EQT_DISTANCE;
        t->purpose = (uint8_t)json_get_int(o, "purpose", EQP_FILTER_SCORE);
        t->context = (uint8_t)json_get_int(o, "context", EQC_QUERIER);
        if (t->context >= EQC_COUNT) t->context = EQC_QUERIER;
        t->prefer_greater = json_get_bool(o, "prefer_greater", false);
        t->want_visible = json_get_bool(o, "visible", false);
        float r[2] = { 0, 0 };
        json_get_floats(o, "range", r, 2);
        t->min = r[0], t->max = r[1];
        t->weight = (float)json_get_num(o, "weight", 1.0);
        snprintf(t->tag, EQS_NAME, "%s", json_get_str(o, "tag", ""));
    }
    json_free(&doc);
    return true;
}

EqsQuery* eqs_load(const char* vpath) {
    uint32_t h = vpath_hash(vpath);
    for (uint32_t i = 0; i < S.nq; i++)
        if (S.q[i]->hash == h) return S.q[i];
    if (S.nq >= EQS_MAX_ASSETS) return NULL;
    char path[700];
    disk_of(vpath, path, sizeof path);
    size_t len = 0;
    char* text = read_text(path, &len);
    if (!text) return NULL;
    EqsQuery* q = calloc(1, sizeof *q); // (an asset, not a frame)
    if (q && parse_into(q, text, len)) {
        snprintf(q->path, sizeof q->path, "%s", path);
        const char* sl = strrchr(path, '/');
        snprintf(q->name, sizeof q->name, "%s", sl ? sl + 1 : path);
        char* dot = strrchr(q->name, '.');
        if (dot) *dot = 0;
        q->hash = h;
        S.q[S.nq++] = q;
    } else
        free(q), q = NULL;
    free(text);
    return q;
}
static void scan_dir(const char* disk, int depth);
static void scan_entry(void* user, const ReDirEntry* e) {
    const char* dir = user;
    char path[800], vpath[800];
    snprintf(path, sizeof path, "%s/%s", dir, e->name);
    if (e->is_dir) {
        scan_dir(path, 1);
        return;
    }
    const char* dot = strrchr(e->name, '.');
    if (!dot || strcmp(dot, ".rquery")) return;
    vpath_of(path, vpath, sizeof vpath);
    eqs_load(vpath);
}
static void scan_dir(const char* disk, int depth) {
    if (depth <= 12) re_dir_walk(disk, scan_entry, (void*)disk);
}
static void scan(void) {
    if (!S.scanned) S.scanned = true, scan_dir(S.root, 0);
}
EqsQuery* eqs_query(uint32_t hash) {
    scan();
    for (uint32_t i = 0; i < S.nq; i++)
        if (S.q[i]->hash == hash) return S.q[i];
    return NULL;
}
EqsQuery* eqs_query_name(const char* name) {
    scan();
    for (uint32_t i = 0; i < S.nq; i++)
        if (!strcmp(S.q[i]->name, name)) return S.q[i];
    return NULL;
}
uint32_t eqs_count(void) { return scan(), S.nq; }
EqsQuery* eqs_at(uint32_t i) { return i < S.nq ? S.q[i] : NULL; }

EqsQuery* eqs_create(const char* folder_vpath, const char* name) {
    char vpath[700], path[720];
    for (int n = 0; n < 1000; n++) {
        if (n) snprintf(vpath, sizeof vpath, "%s/%s_%d.rquery", folder_vpath, name, n);
        else snprintf(vpath, sizeof vpath, "%s/%s.rquery", folder_vpath, name);
        disk_of(vpath, path, sizeof path);
        if (!file_exists(path)) break;
    }
    if (S.nq >= EQS_MAX_ASSETS) return NULL;
    EqsQuery* q = calloc(1, sizeof *q);
    if (!q) return NULL;
    snprintf(q->path, sizeof q->path, "%s", path);
    const char* sl = strrchr(vpath, '/');
    snprintf(q->name, sizeof q->name, "%s", sl ? sl + 1 : vpath);
    char* dot = strrchr(q->name, '.');
    if (dot) *dot = 0;
    q->hash = vpath_hash(vpath);
    q->generator = EQG_GRID, q->radius = 1000.0f, q->spacing = 150.0f, q->project = 1, q->rings = 3, q->per_ring = 16;
    q->ntests = 1, q->tests[0] = (EqsTest){ EQT_DISTANCE, EQP_SCORE, EQC_QUERIER, 0, 0, { 0 }, 0, 0, 1.0f, "" };
    char dir[720];
    snprintf(dir, sizeof dir, "%s", path);
    char* ds = strrchr(dir, '/');
    if (ds) *ds = 0, re_make_dirs(dir);
    if (!eqs_save(q)) {
        free(q);
        return NULL;
    }
    S.q[S.nq++] = q;
    return q;
}

// The examples: cover from the target (a grid round the querier, hidden from the target, not too near it, the nearest
// to the querier), and flight (a ring round the querier, as far as can be from the actors tagged Enemy)
void eqs_init(const char* content_root, bool defaults) {
    snprintf(S.root, sizeof S.root, "%s", content_root);
    for (char* c = S.root; *c; c++)
        if (*c == '\\') *c = '/';
    S.scanned = false;
    if (!defaults) return;
    char path[720];
    snprintf(path, sizeof path, "%s/AI/EQS_FindCover.rquery", S.root);
    if (!file_exists(path)) {
        EqsQuery* q = eqs_create("/Content/AI", "EQS_FindCover");
        if (q) {
            q->generator = EQG_GRID, q->gen_context = EQC_QUERIER, q->radius = 1000.0f, q->spacing = 140.0f, q->project = 1;
            q->ntests = 3;
            q->tests[0] = (EqsTest){ EQT_TRACE, EQP_FILTER, EQC_TARGET, 0, 0, { 0 }, 0, 0, 1.0f, "" };
            q->tests[1] = (EqsTest){ EQT_DISTANCE, EQP_FILTER, EQC_TARGET, 0, 0, { 0 }, 300.0f, 1e6f, 1.0f, "" };
            q->tests[2] = (EqsTest){ EQT_DISTANCE, EQP_SCORE, EQC_QUERIER, 0, 0, { 0 }, 0, 0, 1.0f, "" };
            eqs_save(q);
        }
    }
    snprintf(path, sizeof path, "%s/AI/EQS_Flee.rquery", S.root);
    if (!file_exists(path)) {
        EqsQuery* q = eqs_create("/Content/AI", "EQS_Flee");
        if (q) {
            q->generator = EQG_RING, q->gen_context = EQC_QUERIER, q->radius = 1600.0f, q->inner = 500.0f, q->rings = 4, q->per_ring = 24, q->project = 1;
            q->ntests = 2;
            q->tests[0] = (EqsTest){ EQT_DISTANCE, EQP_FILTER, EQC_TAGGED, 0, 0, { 0 }, 400.0f, 1e6f, 1.0f, "Enemy" };
            q->tests[1] = (EqsTest){ EQT_DISTANCE, EQP_SCORE, EQC_TAGGED, 1, 0, { 0 }, 0, 0, 1.0f, "Enemy" };
            eqs_save(q);
        }
    }
}

// --- a request ---
static bool actor_matches(World* w, Entity e, const char* what) {
    if (!what[0]) return false;
    if (gt_has(w, e, what, false)) return true;
    const CName* n = ecs_get(w, e, COMP_NAME);
    return n && !strncmp(n->text, what, strlen(what)); // (a class's actors: BP_Cover, BP_Cover_2...)
}
static void fwd_of(const CTransform* t, float out[3]) {
    float yaw = t->rotation[1] * 0.017453293f;
    out[0] = cosf(yaw), out[1] = sinf(yaw), out[2] = 0.0f;
}

uint32_t eqs_run(World* w, const char* name, Entity querier, Entity target) {
    const EqsQuery* q = name ? eqs_query_name(name) : NULL;
    const CTransform* qt = querier && ecs_alive(w, querier) ? ecs_get(w, querier, COMP_TRANSFORM) : NULL;
    if (!q || !qt) return 0;
    if (!g_req) {
        g_req = calloc(EQS_SLOTS, sizeof(EqsReq)); // (once)
        if (!g_req) return 0;
    }
    EqsReq* r = NULL;
    double now = re_time_seconds();
    for (uint32_t i = 0; i < EQS_SLOTS && !r; i++)
        if (g_req[i].stage == ST_FREE || (g_req[i].stage == ST_DONE && now - g_req[i].t_end > 4.0)) r = &g_req[i];
    if (!r) return 0;
    r->stage = ST_FREE, r->q = q, r->querier = querier, r->status = EQS_RUNNING, r->nitems = 0, r->chosen = -1, r->worker_done = 0;
    r->id = g_next_id++, r->seed = r->id * 2654435761u + 1u;
    memcpy(r->qpos, qt->location, 12), fwd_of(qt, r->qfwd);
    if (!target) { // (the querier's AI target)
        float v[4];
        if (ai_bb_get(w, querier, "TargetActor", v)) memcpy(&target, &v[0], 4);
    }
    r->target = target;
    const CTransform* tt = target && ecs_alive(w, target) ? ecs_get(w, target, COMP_TRANSFORM) : NULL;
    r->has_target = tt != NULL;
    if (tt) memcpy(r->tpos, tt->location, 12), fwd_of(tt, r->tfwd);
    else memcpy(r->tpos, r->qpos, 12), memcpy(r->tfwd, r->qfwd, 12);
    // the actors the tests and the generator want (copies)
    const char* tag = "";
    const char* item_tag = "";
    r->needs_trace = 0;
    for (uint32_t i = 0; i < q->ntests; i++) {
        if (q->tests[i].context == EQC_TAGGED && !tag[0]) tag = q->tests[i].tag;
        if (q->tests[i].kind == EQT_TAG && !item_tag[0]) item_tag = q->tests[i].tag;
        if (q->tests[i].kind == EQT_TRACE) r->needs_trace = 1;
    }
    r->ntagged = r->ncand = 0;
    for (uint32_t ai = 0; ai < w->archetype_count; ai++) {
        const EcsArchetype* a = &w->archetypes[ai];
        if (!a->count || !(a->mask & COMP_BIT(COMP_TRANSFORM))) continue;
        if (!(a->mask & (COMP_BIT(COMP_GAMEPLAY_TAGS) | COMP_BIT(COMP_NAME)))) continue;
        const CTransform* tr = ecs_arch_column(a, COMP_TRANSFORM);
        const Entity* es = ecs_arch_entities(a);
        for (uint32_t k = 0; k < a->count; k++) {
            if (es[k] == querier) continue;
            if (tag[0] && r->ntagged < EQS_MAX_CTX && actor_matches(w, es[k], tag)) memcpy(r->tagged[r->ntagged++], tr[k].location, 12);
            if (q->generator == EQG_ACTORS && r->ncand < EQS_MAX_CTX && actor_matches(w, es[k], q->gen_tag)) {
                memcpy(r->cand[r->ncand], tr[k].location, 12), r->cand_e[r->ncand] = es[k];
                r->cand_tag[r->ncand] = item_tag[0] && actor_matches(w, es[k], item_tag);
                r->ncand++;
            }
        }
    }
    r->stage = ST_QUEUED;
    return r->id;
}

static EqsReq* req_of(uint32_t id) {
    for (uint32_t i = 0; g_req && id && i < EQS_SLOTS; i++)
        if (g_req[i].stage != ST_FREE && g_req[i].id == id) return &g_req[i];
    return NULL;
}
int eqs_status(uint32_t id) {
    const EqsReq* r = req_of(id);
    return r ? r->status : EQS_NONE;
}
bool eqs_result(uint32_t id, float out[3], Entity* actor, float* score) {
    const EqsReq* r = req_of(id);
    if (!r || r->status != EQS_SUCCEEDED || r->chosen < 0) return false;
    const EqsItem* it = &r->items[r->chosen];
    if (out) memcpy(out, it->p, 12);
    if (actor) *actor = it->actor;
    if (score) *score = it->score;
    return true;
}
void eqs_release(uint32_t id) {
    EqsReq* r = req_of(id);
    if (r && (r->stage == ST_DONE || r->stage == ST_QUEUED)) r->stage = ST_FREE;
}

// The worker: the items, then each test's value (the lines of sight later)
static float ctx_dist(const EqsReq* r, uint8_t ctx, const float p[3]) {
    if (ctx == EQC_TAGGED) {
        float best = 1e9f;
        for (uint32_t i = 0; i < r->ntagged; i++) best = fminf(best, hypotf(p[0] - r->tagged[i][0], p[1] - r->tagged[i][1]));
        return best;
    }
    const float* c = ctx == EQC_TARGET ? r->tpos : r->qpos;
    return hypotf(p[0] - c[0], p[1] - c[1]);
}
static void add_item(EqsReq* r, const float p[3], Entity e, bool tagged) {
    if (r->nitems >= EQS_MAX_ITEMS) return;
    EqsItem* it = &r->items[r->nitems++];
    memcpy(it->p, p, 12), it->actor = e, it->score = 0.0f, it->out = 0, it->tagged = tagged;
}
static void work(AsyncTask* t, void* arg) {
    (void)t;
    EqsReq* r = arg;
    double t0 = re_time_seconds();
    const EqsQuery* q = r->q;
    bool nav = navmesh_read_begin();
    const float* c = q->gen_context == EQC_TARGET ? r->tpos : r->qpos;
    float ext[3] = { 60.0f, 60.0f, 250.0f };
    switch (q->generator) {
    case EQG_GRID: {
        float sp = q->spacing > 10.0f ? q->spacing : 150.0f, R = q->radius > sp ? q->radius : sp;
        int n = (int)floorf(R / sp);
        for (int y = -n; y <= n; y++)
            for (int x = -n; x <= n; x++) {
                float p[3] = { c[0] + (float)x * sp, c[1] + (float)y * sp, c[2] }, o[3];
                if (q->project && nav) {
                    if (!navmesh_project(p, ext, o)) continue;
                    memcpy(p, o, 12);
                }
                add_item(r, p, ENTITY_NONE, false);
            }
        break;
    }
    case EQG_RING: {
        uint32_t rings = q->rings ? q->rings : 1, per = q->per_ring ? q->per_ring : 16;
        float r1 = q->radius > 1.0f ? q->radius : 1000.0f, r0 = q->inner > 0.0f ? q->inner : r1;
        for (uint32_t k = 0; k < rings; k++) {
            float rad = rings > 1 ? r0 + (r1 - r0) * (float)k / (float)(rings - 1) : r1;
            for (uint32_t i = 0; i < per; i++) {
                float a = 6.2831853f * ((float)i + 0.5f * (float)(k & 1)) / (float)per;
                float p[3] = { c[0] + cosf(a) * rad, c[1] + sinf(a) * rad, c[2] }, o[3];
                if (q->project && nav) {
                    if (!navmesh_project(p, ext, o)) continue;
                    memcpy(p, o, 12);
                }
                add_item(r, p, ENTITY_NONE, false);
            }
        }
        break;
    }
    case EQG_NAV_POINTS: {
        static _Thread_local float pts[EQS_MAX_ITEMS][3];
        uint32_t want = q->spacing >= 1.0f ? (uint32_t)q->spacing : 64u;
        if (want > EQS_MAX_ITEMS) want = EQS_MAX_ITEMS;
        uint32_t got = nav ? navmesh_random_points(c, q->radius > 1.0f ? q->radius : 1000.0f, pts, want, r->seed) : 0;
        for (uint32_t i = 0; i < got; i++) add_item(r, pts[i], ENTITY_NONE, false);
        break;
    }
    case EQG_ACTORS:
        for (uint32_t i = 0; i < r->ncand; i++)
            if (!(q->radius > 1.0f) || hypotf(r->cand[i][0] - c[0], r->cand[i][1] - c[1]) <= q->radius) add_item(r, r->cand[i], r->cand_e[i], r->cand_tag[i] != 0);
        break;
    default: break;
    }
    for (uint32_t ti = 0; ti < q->ntests; ti++) {
        const EqsTest* te = &q->tests[ti];
        float* v = r->vals[ti];
        switch (te->kind) {
        case EQT_DISTANCE:
            for (uint32_t i = 0; i < r->nitems; i++) v[i] = ctx_dist(r, te->context, r->items[i].p);
            break;
        case EQT_ANGLE: { // the angle (degrees) between the context's forward and the way to the item
            const float* o = te->context == EQC_TARGET ? r->tpos : r->qpos;
            const float* f = te->context == EQC_TARGET ? r->tfwd : r->qfwd;
            for (uint32_t i = 0; i < r->nitems; i++) {
                float dx = r->items[i].p[0] - o[0], dy = r->items[i].p[1] - o[1], l = hypotf(dx, dy);
                float d = l > 1e-3f ? (dx * f[0] + dy * f[1]) / l : 1.0f;
                v[i] = acosf(fminf(fmaxf(d, -1.0f), 1.0f)) * 57.29578f;
            }
            break;
        }
        case EQT_PATH_LENGTH: {
            const float* o = te->context == EQC_TARGET ? r->tpos : r->qpos;
            for (uint32_t i = 0; i < r->nitems; i++) {
                float l = nav ? navmesh_path_length(o, r->items[i].p) : -1.0f;
                v[i] = l >= 0.0f ? l : 1e9f;
            }
            break;
        }
        case EQT_TAG:
            for (uint32_t i = 0; i < r->nitems; i++) v[i] = r->items[i].tagged ? 1.0f : 0.0f;
            break;
        default: break; // (EQT_TRACE: the main thread's batch)
        }
    }
    if (nav) navmesh_read_end();
    r->ntraces = 0;
    for (uint32_t ti = 0; ti < q->ntests; ti++) { // the lines of sight's queries, ready for the next frame's batch
        if (q->tests[ti].kind != EQT_TRACE) continue;
        const float* from = q->tests[ti].context == EQC_QUERIER ? r->qpos : r->tpos;
        for (uint32_t k = 0; k < r->nitems; k++) {
            SqQuery* s = &r->traces[k];
            memset(s, 0, sizeof *s);
            s->start[0] = from[0], s->start[1] = from[1], s->start[2] = from[2] + 60.0f;
            s->end[0] = r->items[k].p[0], s->end[1] = r->items[k].p[1], s->end[2] = r->items[k].p[2] + 60.0f;
            s->shape = SQ_LINE, s->objects = SQ_OBJ_STATIC | SQ_OBJ_DYNAMIC | SQ_OBJ_LANDSCAPE;
        }
        r->ntraces = r->nitems;
        break;
    }
    r->worker_ms = (re_time_seconds() - t0) * 1000.0;
    re_atomic_store(&r->worker_done, 1);
}
static void work_done(AsyncTask* t, void* arg, bool ok) {
    (void)t, (void)ok;
    EqsReq* r = arg;
    re_atomic_store(&r->worker_done, 1);
}
static void finish(EqsReq* r);
static void finish_work(AsyncTask* t, void* arg) { // (the filters and the scores on a worker too: the game thread only reads the result)
    (void)t;
    EqsReq* r = arg;
    finish(r);
    re_atomic_store(&r->worker_done, 1);
}
static void finish_kick(EqsReq* r) {
    re_atomic_store(&r->worker_done, 0);
    r->stage = ST_FINISHING;
    async_run(TR("Environment query"), finish_work, work_done, r, ASYNC_HIDDEN);
}

// The filters, then the scores (each over the items left, 0-1 by its range there, times its weight), the choice
static void finish(EqsReq* r) {
    const EqsQuery* q = r->q;
    for (uint32_t ti = 0; ti < q->ntests; ti++) {
        const EqsTest* te = &q->tests[ti];
        if (te->purpose == EQP_SCORE) continue;
        const float* v = r->vals[ti];
        for (uint32_t i = 0; i < r->nitems; i++) {
            if (r->items[i].out) continue;
            bool pass = true;
            if (te->kind == EQT_TRACE) pass = (v[i] != 0.0f) == (te->want_visible != 0);
            else if (te->kind == EQT_TAG) pass = v[i] != 0.0f;
            else if (te->max > te->min) pass = v[i] >= te->min && v[i] <= te->max;
            if (!pass) r->items[i].out = 1;
        }
    }
    for (uint32_t ti = 0; ti < q->ntests; ti++) {
        const EqsTest* te = &q->tests[ti];
        if (te->purpose == EQP_FILTER) continue;
        const float* v = r->vals[ti];
        float mn = 1e30f, mx = -1e30f;
        for (uint32_t i = 0; i < r->nitems; i++)
            if (!r->items[i].out) mn = fminf(mn, v[i]), mx = fmaxf(mx, v[i]);
        float span = mx - mn;
        for (uint32_t i = 0; i < r->nitems; i++) {
            if (r->items[i].out) continue;
            float s = span > 1e-6f ? (v[i] - mn) / span : 1.0f;
            if (!te->prefer_greater && te->kind != EQT_TRACE && te->kind != EQT_TAG) s = 1.0f - s;
            if ((te->kind == EQT_TRACE || te->kind == EQT_TAG) && !te->prefer_greater && !te->want_visible) s = 1.0f - s;
            r->items[i].score += s * te->weight;
        }
    }
    int32_t best = -1;
    float bs = -1e30f, top = -1e30f;
    uint32_t left = 0;
    for (uint32_t i = 0; i < r->nitems; i++)
        if (!r->items[i].out) {
            left++;
            if (r->items[i].score > bs) bs = r->items[i].score, best = (int32_t)i;
        }
    if (best >= 0 && q->result == EQR_RANDOM_BEST_25 && left > 3) { // (one of the best quarter, at random)
        float lo = 1e30f;
        for (uint32_t i = 0; i < r->nitems; i++)
            if (!r->items[i].out) lo = fminf(lo, r->items[i].score);
        top = bs - (bs - lo) * 0.25f;
        uint32_t k = 0, rng = r->seed;
        for (uint32_t i = 0; i < r->nitems; i++) // (reservoir sampling over the best quarter)
            if (!r->items[i].out && r->items[i].score >= top) {
                k++, rng = rng * 1664525u + 1013904223u;
                if ((rng >> 8) % k == 0) best = (int32_t)i;
            }
    }
    r->chosen = best;
    r->t_end = re_time_seconds();
    r->status = best >= 0 ? EQS_SUCCEEDED : EQS_FAILED; // (the stage: ST_DONE by the main thread once the worker said so)
    g_stats.queries++, g_stats.items = r->nitems, g_stats.worker_ms = r->worker_ms;
    if (r->worker_ms > g_stats.worker_ms_max) g_stats.worker_ms_max = r->worker_ms;
    DebugQ* d = &g_dbg[g_dbg_next++ % EQS_DEBUG]; // (the AI Debug view: its points by their score)
    d->n = 0, d->chosen = -1;
    float lo = 1e30f, hi = -1e30f;
    for (uint32_t i = 0; i < r->nitems; i++)
        if (!r->items[i].out) lo = fminf(lo, r->items[i].score), hi = fmaxf(hi, r->items[i].score);
    for (uint32_t i = 0; i < r->nitems && d->n < 256; i++) {
        memcpy(d->p[d->n], r->items[i].p, 12);
        d->s[d->n] = r->items[i].out ? -1.0f : hi > lo ? (r->items[i].score - lo) / (hi - lo) : 1.0f;
        if ((int32_t)i == best) d->chosen = (int32_t)d->n;
        d->n++;
    }
}

void eqs_update(World* w) {
    if (!g_req) return;
    double t0 = re_time_seconds();
    uint32_t working = 0;
    for (uint32_t i = 0; i < EQS_SLOTS; i++) working += g_req[i].stage == ST_WORKING;
    for (uint32_t i = 0; i < EQS_SLOTS; i++) {
        EqsReq* r = &g_req[i];
        switch (r->stage) {
        case ST_QUEUED: // (time-sliced: a query a worker at a time)
            if (working >= 2) break;
            r->stage = ST_WORKING, working++;
            async_run(TR("Environment query"), work, work_done, r, ASYNC_HIDDEN);
            break;
        case ST_WORKING:
            if (!re_atomic_load(&r->worker_done)) break;
            r->stage = ST_WORKED;
            /* fall through */
        case ST_WORKED: {
            uint32_t ti = EQS_MAX_TESTS;
            for (uint32_t k = 0; k < r->q->ntests; k++)
                if (r->q->tests[k].kind == EQT_TRACE) ti = k;
            if (ti == EQS_MAX_TESTS || !r->nitems) {
                finish_kick(r);
                break;
            }
            SqQuery* qs = r->ntraces ? sq_async_begin(w, r->ntraces, &r->sq_handle) : NULL; // the lines of sight: one batch, the next frame
            if (!qs) break;
            memcpy(qs, r->traces, sizeof(SqQuery) * r->ntraces); // (made by the worker; the actors left out are the request's)
            static Entity ign[EQS_SLOTS][2];
            uint32_t slot = (uint32_t)(r - g_req);
            ign[slot][0] = r->querier, ign[slot][1] = r->target;
            for (uint32_t k = 0; k < r->ntraces; k++) qs[k].ignore = ign[slot], qs[k].nignore = 2;
            sq_async_kick(r->sq_handle, 0u);
            r->stage = ST_TRACING;
            break;
        }
        case ST_TRACING: {
            const SqHit* hits = NULL;
            uint32_t n = 0;
            if (!sq_async_result(r->sq_handle, &hits, &n)) break;
            for (uint32_t k = 0; k < r->q->ntests; k++) {
                if (r->q->tests[k].kind != EQT_TRACE) continue;
                for (uint32_t it = 0; it < r->nitems; it++) r->vals[k][it] = it < n && hits[it].blocking ? 0.0f : 1.0f; // (1: seen)
            }
            finish_kick(r);
            break;
        }
        case ST_FINISHING:
            if (re_atomic_load(&r->worker_done)) r->stage = ST_DONE;
            break;
        default: break;
        }
    }
    g_stats.main_ms = (re_time_seconds() - t0) * 1000.0;
    if (g_stats.main_ms > g_stats.main_ms_max) g_stats.main_ms_max = g_stats.main_ms;
}

void eqs_end_play(void) {
    for (uint32_t i = 0; g_req && i < EQS_SLOTS; i++) // (a worker still on one: it ends with the play's async wait)
        if (g_req[i].stage != ST_WORKING && g_req[i].stage != ST_FINISHING) g_req[i].stage = ST_FREE;
    memset(g_dbg, 0, sizeof g_dbg);
}

void eqs_debug_points(EqsPointFn fn, void* user) {
    for (uint32_t k = 0; k < EQS_DEBUG; k++)
        for (uint32_t i = 0; i < g_dbg[k].n; i++) fn(user, g_dbg[k].p[i], g_dbg[k].s[i], (int32_t)i == g_dbg[k].chosen);
}
const EqsStats* eqs_stats(void) { return &g_stats; }
