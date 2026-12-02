// (2026-11-26, Q24.1) The State Tree (state_tree.h): the .rstatetree assets, the example ST_Guard, the run on an agent.
// Each frame of an agent (ai.c's ai_update, AI component in State Tree mode): the evaluators fill the parameters, the
// active states' tasks run, then the transitions from the deepest active state up (the first that matches: its target
// selected, the states left exited and the new ones entered); a finished tree with no transition starts again at the root.
#include "state_tree.h"
#include "scene_capture.h" // (N7: the cameras the screens show)

#include <ctype.h>
#include <math.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include "ai.h"
#include "blueprint.h"
#include "components.h"
#include "scene_query.h"
#include "eqs.h"
#include "io_json.h"
#include "platform.h"
#include "platform_files.h"

#define ST_MAX_ASSETS 256

static struct {
    char root[600];
    bool scanned;
    StateTree* trees[ST_MAX_ASSETS];
    uint32_t ntrees;
} S;

static uint32_t vpath_hash(const char* vpath) { // (ai.c's: the AI component keeps the asset as this hash)
    uint32_t h = 2166136261u;
    for (const char* c = vpath; *c; c++) h = (h ^ (uint8_t)tolower((unsigned char)*c)) * 16777619u;
    return h ? h : 1u;
}
static uint32_t name_hash(const char* s) {
    uint32_t h = 2166136261u;
    for (; s && *s; s++) h = (h ^ (uint8_t)tolower((unsigned char)*s)) * 16777619u;
    return h;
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
int state_tree_param(StateTree* t, const char* name, bool make) {
    if (!name || !name[0]) return -1;
    for (uint32_t i = 0; i < t->nparams; i++)
        if (!strcmp(t->params[i].name, name)) return (int)i;
    if (!make || t->nparams >= ST_MAX_PARAMS) return -1;
    StParam* p = &t->params[t->nparams];
    memset(p, 0, sizeof *p);
    snprintf(p->name, ST_NAME, "%s", name);
    return (int)t->nparams++;
}

void state_tree_resolve(StateTree* t) {
    t->p_dist = (int8_t)((t->evaluators & ST_EVAL_TARGET) ? state_tree_param(t, "TargetDistance", true) : -1);
    t->p_lost = (int8_t)((t->evaluators & ST_EVAL_TARGET) ? state_tree_param(t, "LostTime", true) : -1);
    t->p_health = (int8_t)((t->evaluators & ST_EVAL_HEALTH) ? state_tree_param(t, "Health", true) : -1);
    t->first_top = -1;
    t->uses_observed = 0, t->observed_dist = 0.0f;
    for (uint32_t i = 0; i < t->nstates; i++) { // ((N8) the Observed sense: only the trees that ask for it pay for it)
        const StState* s = &t->states[i];
        for (uint32_t k = 0; k < s->nenter; k++)
            if (s->enter[k].kind == STC_OBSERVED) t->uses_observed = 1, t->observed_dist = fmaxf(t->observed_dist, s->enter[k].value > 1.0f ? s->enter[k].value : 6000.0f);
        for (uint32_t k = 0; k < s->ntrans; k++)
            for (uint32_t c = 0; c < s->trans[k].ncond; c++)
                if (s->trans[k].cond[c].kind == STC_OBSERVED)
                    t->uses_observed = 1, t->observed_dist = fmaxf(t->observed_dist, s->trans[k].cond[c].value > 1.0f ? s->trans[k].cond[c].value : 6000.0f);
    }
    int16_t last_top = -1;
    for (uint32_t i = 0; i < t->nstates; i++) t->states[i].first_child = t->states[i].next_sibling = -1;
    int16_t last_child[ST_MAX_STATES];
    for (uint32_t i = 0; i < ST_MAX_STATES; i++) last_child[i] = -1;
    for (uint32_t i = 0; i < t->nstates; i++) { // (children in the file's order)
        StState* s = &t->states[i];
        if (s->parent >= (int16_t)i || s->parent < -1) s->parent = -1;
        if (s->parent < 0) {
            if (last_top < 0) t->first_top = (int16_t)i;
            else t->states[last_top].next_sibling = (int16_t)i;
            last_top = (int16_t)i;
        } else {
            StState* p = &t->states[s->parent];
            if (last_child[s->parent] < 0) p->first_child = (int16_t)i;
            else t->states[last_child[s->parent]].next_sibling = (int16_t)i;
            last_child[s->parent] = (int16_t)i;
        }
        for (uint32_t k = 0; k < s->ntasks; k++) s->tasks[k].param = (int8_t)state_tree_param(t, s->tasks[k].pname, s->tasks[k].kind == STT_SET_PARAM);
        for (uint32_t k = 0; k < s->nenter; k++) s->enter[k].param = (int8_t)state_tree_param(t, s->enter[k].pname, false);
        for (uint32_t k = 0; k < s->ntrans; k++) {
            StTrans* tr = &s->trans[k];
            tr->event_hash = tr->event[0] ? name_hash(tr->event) : 0;
            for (uint32_t c = 0; c < tr->ncond; c++) tr->cond[c].param = (int8_t)state_tree_param(t, tr->cond[c].pname, false);
            if (tr->to >= (int16_t)t->nstates) tr->to = ST_GOTO_ROOT;
        }
        s->util_param = (int8_t)state_tree_param(t, s->util_pname, false);
    }
}

StState* state_tree_add_state(StateTree* t, const char* name, int parent) {
    if (t->nstates >= ST_MAX_STATES) return NULL;
    StState* s = &t->states[t->nstates++];
    memset(s, 0, sizeof *s);
    snprintf(s->name, ST_NAME, "%s", name ? name : "State");
    s->parent = (int16_t)(parent >= 0 && parent < (int)t->nstates - 1 ? parent : -1);
    s->enabled = 1, s->util_weight = 1.0f, s->util_hi = 1.0f;
    s->first_child = s->next_sibling = -1;
    return s;
}

static void write_cond(JsonWriter* w, const StCond* c) {
    jw_obj_begin(w);
    jw_kint(w, "kind", c->kind);
    jw_kbool(w, "invert", c->invert != 0);
    jw_kfloat(w, "value", c->value);
    jw_kstr(w, "param", c->pname);
    jw_obj_end(w);
}
bool state_tree_save(StateTree* t) {
    JsonWriter w;
    jw_init(&w);
    jw_obj_begin(&w);
    jw_kint(&w, "version", ST_VERSION);
    jw_kint(&w, "evaluators", t->evaluators);
    jw_key(&w, "params");
    jw_arr_begin(&w);
    for (uint32_t i = 0; i < t->nparams; i++) {
        jw_obj_begin(&w);
        jw_kstr(&w, "name", t->params[i].name);
        jw_kint(&w, "type", t->params[i].type);
        jw_kfloats(&w, "value", t->params[i].v, 4);
        jw_obj_end(&w);
    }
    jw_arr_end(&w);
    jw_key(&w, "states");
    jw_arr_begin(&w);
    for (uint32_t i = 0; i < t->nstates; i++) {
        const StState* s = &t->states[i];
        jw_obj_begin(&w);
        jw_kstr(&w, "name", s->name);
        jw_kint(&w, "parent", s->parent);
        jw_kint(&w, "select", s->select);
        jw_kbool(&w, "enabled", s->enabled != 0);
        jw_kfloats(&w, "pos", (float[]){ s->x, s->y }, 2);
        jw_kfloats(&w, "utility", (float[]){ s->util_weight, s->util_lo, s->util_hi, s->util_curve_param }, 4);
        jw_kint(&w, "utility_curve", s->util_curve);
        jw_kstr(&w, "utility_param", s->util_pname);
        jw_key(&w, "enter");
        jw_arr_begin(&w);
        for (uint32_t k = 0; k < s->nenter; k++) write_cond(&w, &s->enter[k]);
        jw_arr_end(&w);
        jw_key(&w, "tasks");
        jw_arr_begin(&w);
        for (uint32_t k = 0; k < s->ntasks; k++) {
            const StTask* q = &s->tasks[k];
            jw_obj_begin(&w);
            jw_kint(&w, "kind", q->kind);
            jw_kfloats(&w, "value", (float[]){ q->value, q->value2 }, 2);
            jw_kstr(&w, "param", q->pname);
            jw_obj_end(&w);
        }
        jw_arr_end(&w);
        jw_key(&w, "transitions");
        jw_arr_begin(&w);
        for (uint32_t k = 0; k < s->ntrans; k++) {
            const StTrans* q = &s->trans[k];
            jw_obj_begin(&w);
            jw_kint(&w, "trigger", q->trigger);
            jw_kint(&w, "to", q->to);
            jw_kfloat(&w, "delay", q->delay);
            jw_kstr(&w, "event", q->event);
            jw_key(&w, "conditions");
            jw_arr_begin(&w);
            for (uint32_t c = 0; c < q->ncond; c++) write_cond(&w, &q->cond[c]);
            jw_arr_end(&w);
            jw_obj_end(&w);
        }
        jw_arr_end(&w);
        jw_obj_end(&w);
    }
    jw_arr_end(&w);
    jw_obj_end(&w);
    bool ok = !w.fail;
    if (ok) {
        char tmp[720];
        snprintf(tmp, sizeof tmp, "%s.tmp", t->path);
        FILE* f = re_fopen(tmp, "wb");
        ok = f && fwrite(w.buf, 1, w.len, f) == w.len;
        if (f) ok = fclose(f) == 0 && ok;
        ok = ok && re_replace_file(tmp, t->path);
    }
    jw_free(&w);
    return ok;
}

static void read_cond(const JsonValue* o, StCond* c) {
    memset(c, 0, sizeof *c);
    c->kind = (uint8_t)json_get_int(o, "kind", 0);
    if (c->kind >= STC_COUNT) c->kind = STC_NONE;
    c->invert = json_get_bool(o, "invert", false);
    c->value = (float)json_get_num(o, "value", 0.0);
    snprintf(c->pname, ST_NAME, "%s", json_get_str(o, "param", ""));
}
static bool parse_into(StateTree* t, const char* text, size_t len) {
    JsonDoc doc;
    char err[160];
    if (!json_parse(text, len, &doc, err, sizeof err)) return false;
    // (version 1; a newer one still opens what it knows)
    t->evaluators = (uint32_t)json_get_int(&doc.root, "evaluators", (int)ST_EVAL_TARGET);
    const JsonValue* ps = json_get(&doc.root, "params");
    t->nparams = 0;
    for (size_t i = 0; i < json_len(ps) && t->nparams < ST_MAX_PARAMS; i++) {
        const JsonValue* o = json_at(ps, i);
        StParam* p = &t->params[t->nparams++];
        memset(p, 0, sizeof *p);
        snprintf(p->name, ST_NAME, "%s", json_get_str(o, "name", "Param"));
        p->type = (uint8_t)json_get_int(o, "type", 0);
        json_get_floats(o, "value", p->v, 4);
    }
    const JsonValue* ss = json_get(&doc.root, "states");
    t->nstates = 0;
    for (size_t i = 0; i < json_len(ss) && t->nstates < ST_MAX_STATES; i++) {
        const JsonValue* o = json_at(ss, i);
        StState* s = state_tree_add_state(t, json_get_str(o, "name", "State"), -1);
        s->parent = (int16_t)json_get_int(o, "parent", -1);
        s->select = (uint8_t)json_get_int(o, "select", 0);
        s->enabled = json_get_bool(o, "enabled", true);
        float pos[2] = { 0, 0 }, u[4] = { 1, 0, 1, 0 };
        json_get_floats(o, "pos", pos, 2);
        json_get_floats(o, "utility", u, 4);
        s->x = pos[0], s->y = pos[1];
        s->util_weight = u[0], s->util_lo = u[1], s->util_hi = u[2], s->util_curve_param = u[3];
        s->util_curve = (uint8_t)json_get_int(o, "utility_curve", 0);
        snprintf(s->util_pname, ST_NAME, "%s", json_get_str(o, "utility_param", ""));
        const JsonValue* en = json_get(o, "enter");
        for (size_t k = 0; k < json_len(en) && s->nenter < ST_MAX_CONDS; k++) read_cond(json_at(en, k), &s->enter[s->nenter++]);
        const JsonValue* ts = json_get(o, "tasks");
        for (size_t k = 0; k < json_len(ts) && s->ntasks < ST_MAX_TASKS; k++) {
            const JsonValue* q = json_at(ts, k);
            StTask* x = &s->tasks[s->ntasks++];
            x->kind = (uint8_t)json_get_int(q, "kind", STT_WAIT);
            if (x->kind >= STT_COUNT) x->kind = STT_WAIT;
            float v[2] = { 0, 0 };
            json_get_floats(q, "value", v, 2);
            x->value = v[0], x->value2 = v[1];
            snprintf(x->pname, ST_NAME, "%s", json_get_str(q, "param", ""));
        }
        const JsonValue* rs = json_get(o, "transitions");
        for (size_t k = 0; k < json_len(rs) && s->ntrans < ST_MAX_TRANS; k++) {
            const JsonValue* q = json_at(rs, k);
            StTrans* x = &s->trans[s->ntrans++];
            memset(x, 0, sizeof *x);
            x->trigger = (uint8_t)json_get_int(q, "trigger", STR_ON_COMPLETED);
            if (x->trigger >= STR_COUNT) x->trigger = STR_ON_COMPLETED;
            x->to = (int16_t)json_get_int(q, "to", ST_GOTO_ROOT);
            x->delay = (float)json_get_num(q, "delay", 0.0);
            snprintf(x->event, ST_NAME, "%s", json_get_str(q, "event", ""));
            const JsonValue* cs = json_get(q, "conditions");
            for (size_t c = 0; c < json_len(cs) && x->ncond < ST_MAX_CONDS; c++) read_cond(json_at(cs, c), &x->cond[x->ncond++]);
        }
    }
    json_free(&doc);
    state_tree_resolve(t);
    return true;
}

StateTree* state_tree_load(const char* vpath) {
    uint32_t h = vpath_hash(vpath);
    for (uint32_t i = 0; i < S.ntrees; i++)
        if (S.trees[i]->hash == h) return S.trees[i];
    if (S.ntrees >= ST_MAX_ASSETS) return NULL;
    char path[700];
    disk_of(vpath, path, sizeof path);
    size_t len = 0;
    char* text = read_text(path, &len);
    if (!text) return NULL;
    StateTree* t = calloc(1, sizeof *t); // (an asset, not a frame)
    if (t && parse_into(t, text, len)) {
        snprintf(t->path, sizeof t->path, "%s", path);
        const char* sl = strrchr(path, '/');
        snprintf(t->name, sizeof t->name, "%s", sl ? sl + 1 : path);
        char* dot = strrchr(t->name, '.');
        if (dot) *dot = 0;
        t->hash = h;
        S.trees[S.ntrees++] = t;
    } else
        free(t), t = NULL;
    free(text);
    return t;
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
    if (!dot || strcmp(dot, ".rstatetree")) return;
    vpath_of(path, vpath, sizeof vpath);
    state_tree_load(vpath);
}
static void scan_dir(const char* disk, int depth) {
    if (depth <= 12) re_dir_walk(disk, scan_entry, (void*)disk);
}
static void scan(void) {
    if (!S.scanned) S.scanned = true, scan_dir(S.root, 0);
}
StateTree* state_tree(uint32_t hash) {
    scan();
    for (uint32_t i = 0; i < S.ntrees; i++)
        if (S.trees[i]->hash == hash) return S.trees[i];
    return NULL;
}
StateTree* state_tree_name(const char* name) {
    scan();
    for (uint32_t i = 0; i < S.ntrees; i++)
        if (!strcmp(S.trees[i]->name, name)) return S.trees[i];
    return NULL;
}
uint32_t state_tree_count(void) { return scan(), S.ntrees; }
StateTree* state_tree_at(uint32_t i) { return i < S.ntrees ? S.trees[i] : NULL; }

StateTree* state_tree_create(const char* folder_vpath, const char* name) {
    char vpath[700], path[720];
    for (int n = 0; n < 1000; n++) {
        if (n) snprintf(vpath, sizeof vpath, "%s/%s_%d.rstatetree", folder_vpath, name, n);
        else snprintf(vpath, sizeof vpath, "%s/%s.rstatetree", folder_vpath, name);
        disk_of(vpath, path, sizeof path);
        if (!file_exists(path)) break;
    }
    if (S.ntrees >= ST_MAX_ASSETS) return NULL;
    StateTree* t = calloc(1, sizeof *t);
    if (!t) return NULL;
    snprintf(t->path, sizeof t->path, "%s", path);
    const char* sl = strrchr(vpath, '/');
    snprintf(t->name, sizeof t->name, "%s", sl ? sl + 1 : vpath);
    char* dot = strrchr(t->name, '.');
    if (dot) *dot = 0;
    t->hash = vpath_hash(vpath);
    t->evaluators = ST_EVAL_TARGET;
    StState* r = state_tree_add_state(t, "Idle", -1);
    if (r) r->ntasks = 1, r->tasks[0].kind = STT_WAIT, r->tasks[0].value = 1.0f;
    state_tree_resolve(t);
    char dir[720];
    snprintf(dir, sizeof dir, "%s", path);
    char* ds = strrchr(dir, '/');
    if (ds) *ds = 0, re_make_dirs(dir);
    if (!state_tree_save(t)) {
        free(t);
        return NULL;
    }
    S.trees[S.ntrees++] = t;
    return t;
}

// The example (Unreal's guard): Patrol (walk to a place near home, pause) -> Alert on seeing the target (stop, face it)
// -> Combat (chase it) -> Search when it is lost for a second (its last place, look around) -> Patrol again
static StTask task(uint8_t kind, float v, float v2) { return (StTask){ kind, -1, { 0, 0 }, v, v2, "" }; }
static StCond cond(uint8_t kind, bool invert, float v) { return (StCond){ kind, invert, -1, 0, v, "" }; }
static void trans(StState* s, uint8_t trigger, int16_t to, int nc, StCond c0, StCond c1) {
    if (s->ntrans >= ST_MAX_TRANS) return;
    StTrans* t = &s->trans[s->ntrans++];
    memset(t, 0, sizeof *t);
    t->trigger = trigger, t->to = to, t->ncond = (uint8_t)nc, t->cond[0] = c0, t->cond[1] = c1;
}
static void make_guard(StateTree* t) {
    t->nstates = 0, t->nparams = 0, t->evaluators = ST_EVAL_TARGET;
    enum { PATROL = 0, WALK, PAUSE, ALERT, COMBAT, SEARCH, GO_LAST, LOOK };
    StCond none = { 0 };
    StState* s = state_tree_add_state(t, "Patrol", -1);
    s->x = 0, s->y = 0;
    trans(s, STR_ON_TICK, ALERT, 1, cond(STC_SEES_TARGET, false, 0), none);
    s = state_tree_add_state(t, "Walk", PATROL);
    s->tasks[s->ntasks++] = task(STT_SPEED, 0.4f, 0), s->tasks[s->ntasks++] = task(STT_PATROL, 700.0f, 0);
    trans(s, STR_ON_COMPLETED, ST_GOTO_NEXT, 0, none, none);
    s = state_tree_add_state(t, "Pause", PATROL);
    s->tasks[s->ntasks++] = task(STT_WAIT, 0.6f, 0.8f);
    trans(s, STR_ON_COMPLETED, WALK, 0, none, none);
    s = state_tree_add_state(t, "Alert", -1);
    s->tasks[s->ntasks++] = task(STT_STOP, 0, 0), s->tasks[s->ntasks++] = task(STT_FACE_TARGET, 0.6f, 0);
    trans(s, STR_ON_COMPLETED, COMBAT, 1, cond(STC_HAS_TARGET, false, 0), none);
    trans(s, STR_ON_COMPLETED, SEARCH, 0, none, none);
    s = state_tree_add_state(t, "Combat", -1);
    s->tasks[s->ntasks++] = task(STT_SPEED, 1.0f, 0), s->tasks[s->ntasks++] = task(STT_MOVE_TO_TARGET, 150.0f, 0);
    trans(s, STR_ON_TICK, SEARCH, 1, cond(STC_LOST_FOR, false, 1.0f), none);
    trans(s, STR_ON_COMPLETED, COMBAT, 0, none, none);
    s = state_tree_add_state(t, "Search", -1);
    trans(s, STR_ON_TICK, COMBAT, 1, cond(STC_SEES_TARGET, false, 0), none);
    s = state_tree_add_state(t, "Go To Last Seen", SEARCH);
    s->tasks[s->ntasks++] = task(STT_SPEED, 0.6f, 0), s->tasks[s->ntasks++] = task(STT_MOVE_TO_LAST_KNOWN, 80.0f, 0);
    trans(s, STR_ON_COMPLETED, ST_GOTO_NEXT, 0, none, none);
    s = state_tree_add_state(t, "Look Around", SEARCH);
    s->tasks[s->ntasks++] = task(STT_LOOK_AROUND, 2.5f, 0);
    trans(s, STR_ON_COMPLETED, PATROL, 0, none, none);
    for (uint32_t i = 0; i < t->nstates; i++) t->states[i].x = (float)(t->states[i].parent >= 0) * 30.0f, t->states[i].y = (float)i * 30.0f;
    state_tree_resolve(t);
}

void state_tree_init(const char* content_root, bool defaults) {
    snprintf(S.root, sizeof S.root, "%s", content_root);
    for (char* c = S.root; *c; c++)
        if (*c == '\\') *c = '/';
    S.scanned = false;
    if (!defaults) return;
    char path[720];
    snprintf(path, sizeof path, "%s/AI/ST_Guard.rstatetree", S.root);
    if (file_exists(path)) return;
    StateTree* t = state_tree_create("/Content/AI", "ST_Guard");
    if (t) make_guard(t), state_tree_save(t);
}

// --- the run ---
typedef struct StInst {
    uint32_t asset;
    const StateTree* tree;
    Entity pawn;
    int16_t path[ST_MAX_DEPTH];
    uint8_t depth, status;                 // status: the deepest state's tasks: 0 running, 1 succeeded, 2 failed
    float t_state[ST_MAX_DEPTH];
    float task_t[ST_MAX_DEPTH][ST_MAX_TASKS], task_len[ST_MAX_DEPTH][ST_MAX_TASKS];
    uint8_t task_done[ST_MAX_DEPTH][ST_MAX_TASKS]; // 0 running, 1 succeeded, 2 failed
    float goal[ST_MAX_DEPTH][ST_MAX_TASKS][3];
    uint32_t eqs[ST_MAX_DEPTH][ST_MAX_TASKS]; // (Q24.2) a Move To Query Result's request (0: walking to it)
    float params[ST_MAX_PARAMS][4];
    uint32_t events[4];
    uint8_t nevents, started;
    uint32_t rng;
    float watch_t;    // (N8) the Observed sense's next look (s), its answer, the distance it was asked for
    uint8_t watched;
} StInst;

static StInst* g_inst;
static uint32_t g_cap;
static StEventFn g_event_fn;
static StStats g_stats, g_frame;
static uint32_t g_frame_no; // ((N8) the frames: the watchers once a frame)
static World* g_w;

void state_tree_set_event_hook(StEventFn fn) { g_event_fn = fn; }
const StStats* state_tree_stats(void) { return &g_stats; }
void state_tree_stats_frame(void) {
    g_frame_no++; // ((N8) the watchers gathered again)
    g_stats = g_frame;
    memset(&g_frame, 0, sizeof g_frame);
}
void state_tree_end_play(void) {
    if (g_inst) memset(g_inst, 0, sizeof(StInst) * g_cap);
    memset(&g_frame, 0, sizeof g_frame), memset(&g_stats, 0, sizeof g_stats);
}

static float rnd01(StInst* in) {
    in->rng ^= in->rng << 13, in->rng ^= in->rng >> 17, in->rng ^= in->rng << 5;
    return (float)(in->rng & 0xFFFFFF) / 16777216.0f;
}
static float d2(const float a[3], const float b[3]) { return hypotf(a[0] - b[0], a[1] - b[1]); }

// (N8) The Observed sense: the watchers of the frame (the player's camera, the Camera actors not attached to a pawn),
// gathered once a frame; a pawn is seen when it is inside one's view (its horizontal FOV, 16:9) within the distance,
// with nothing between (a line to its chest and one to its head; pawns don't block)
#define ST_WATCHERS 32
typedef struct Watcher { float pos[3], fwd[3], right[3], up[3], tan_h, tan_v; Entity e; } Watcher;
static Watcher g_watch[ST_WATCHERS];
static uint32_t g_nwatch, g_watch_frame;
static void watcher_add(const float pos[3], float yaw, float pitch, float fov, Entity e) {
    if (g_nwatch >= ST_WATCHERS) return;
    Watcher* c = &g_watch[g_nwatch++];
    float y = yaw * 0.017453293f, p = pitch * 0.017453293f;
    memcpy(c->pos, pos, 12);
    c->fwd[0] = cosf(y) * cosf(p), c->fwd[1] = sinf(y) * cosf(p), c->fwd[2] = sinf(p);
    c->right[0] = -sinf(y), c->right[1] = cosf(y), c->right[2] = 0.0f;
    c->up[0] = -cosf(y) * sinf(p), c->up[1] = -sinf(y) * sinf(p), c->up[2] = cosf(p);
    float f = fov > 1.0f && fov < 179.0f ? fov : 90.0f;
    c->tan_h = tanf(f * 0.5f * 0.017453293f), c->tan_v = c->tan_h * 9.0f / 16.0f, c->e = e;
}
static void watchers_gather(World* w) {
    if (g_watch_frame == g_frame_no && g_frame_no) return;
    g_watch_frame = g_frame_no, g_nwatch = 0;
    float pos[3], yaw, pitch, roll, fov;
    if (bp_player_camera_ex(w, pos, &yaw, &pitch, &roll, &fov)) watcher_add(pos, yaw, pitch, fov, bp_player(w));
    for (uint32_t ai = 0; ai < w->archetype_count; ai++) {
        const EcsArchetype* a = &w->archetypes[ai];
        if (!a->count || !(a->mask & COMP_BIT(COMP_CAMERA)) || !(a->mask & COMP_BIT(COMP_TRANSFORM)) || (a->mask & COMP_BIT(COMP_ATTACH))) continue;
        const CTransform* t = ecs_arch_column(a, COMP_TRANSFORM);
        const CCamera* c = ecs_arch_column(a, COMP_CAMERA);
        const Entity* es = ecs_arch_entities(a);
        for (uint32_t i = 0; i < a->count; i++)
            if (!c[i].capture_w || scene_capture_watched(es[i])) // ((N7) a security camera watches while a screen shows it)
                watcher_add(t[i].location, t[i].rotation[1], t[i].rotation[0], c[i].fov_deg, es[i]);
    }
}
static bool observed(World* w, Entity pawn, const float at[3], float max_d) {
    if (!w) return false;
    watchers_gather(w);
    double t0 = re_time_seconds();
    bool seen = false;
    for (uint32_t k = 0; k < g_nwatch && !seen; k++) {
        const Watcher* c = &g_watch[k];
        if (c->e == pawn) continue;
        for (int pt = 0; pt < 2 && !seen; pt++) {
            float p[3] = { at[0], at[1], at[2] + (pt ? 70.0f : 0.0f) }, d[3] = { p[0] - c->pos[0], p[1] - c->pos[1], p[2] - c->pos[2] };
            float z = d[0] * c->fwd[0] + d[1] * c->fwd[1] + d[2] * c->fwd[2];
            if (z <= 1.0f || z > max_d) continue;
            float x = d[0] * c->right[0] + d[1] * c->right[1] + d[2] * c->right[2], y = d[0] * c->up[0] + d[1] * c->up[1] + d[2] * c->up[2];
            if (fabsf(x) > z * c->tan_h || fabsf(y) > z * c->tan_v) continue;
            SqQuery q;
            memset(&q, 0, sizeof q);
            memcpy(q.start, c->pos, 12), memcpy(q.end, p, 12);
            q.shape = SQ_LINE, q.objects = SQ_OBJ_STATIC | SQ_OBJ_DYNAMIC | SQ_OBJ_LANDSCAPE;
            Entity ign[2] = { pawn, c->e };
            q.ignore = ign, q.nignore = 2;
            SqHit h;
            seen = !sq_trace(w, &q, &h) || !h.blocking;
            g_frame.watch_checks++;
        }
    }
    g_frame.watch_ms += (re_time_seconds() - t0) * 1000.0;
    return seen;
}

// (lote 1 terror) the Observed sense for anyone (the plugins: api actor_observed): the watchers gathered now
bool state_tree_observed(World* w, Entity actor, float max_d) {
    const CTransform* t = w && ecs_alive(w, actor) ? ecs_get(w, actor, COMP_TRANSFORM) : NULL;
    if (!t) return false;
    g_watch_frame = g_frame_no + 1u; // (gathered again: no tree may be ticking)
    bool r = observed(w, actor, t->location, max_d > 1.0f ? max_d : 6000.0f);
    g_watch_frame = g_frame_no;
    return r;
}

static bool cond_ok(const StInst* in, const StCond* c, const AiStView* v, int depth) {
    bool r = true;
    const float* p = c->param >= 0 ? in->params[c->param] : NULL;
    switch (c->kind) {
    case STC_SEES_TARGET: r = v->sees != 0; break;
    case STC_HAS_TARGET: r = v->has_target != 0; break;
    case STC_HEARD_NOISE: r = v->heard != 0; break;
    case STC_TARGET_NEAR: r = v->has_target && v->target_dist <= c->value; break;
    case STC_LOST_FOR: r = v->since_seen >= c->value; break;
    case STC_TIME_IN_STATE: r = depth >= 0 && in->t_state[depth] >= c->value; break;
    case STC_PARAM_GREATER: r = p && p[0] > c->value; break;
    case STC_PARAM_LESS: r = p && p[0] < c->value; break;
    case STC_PARAM_TRUE: r = p && p[0] != 0.0f; break;
    case STC_TASKS_DONE: r = in->status != 0; break;
    case STC_OBSERVED: r = in->watched != 0; break; // (N8: looked at 10 times a second, state_tree_tick)
    default: r = true; break;
    }
    return c->invert ? !r : r;
}
static bool conds_ok(const StInst* in, const StCond* c, uint32_t n, const AiStView* v, int depth) {
    for (uint32_t i = 0; i < n; i++)
        if (!cond_ok(in, &c[i], v, depth)) return false;
    return true;
}
static float utility(const StInst* in, const StState* s) {
    float x = s->util_param >= 0 ? in->params[s->util_param][0] : 0.0f;
    float span = s->util_hi - s->util_lo;
    float n = fabsf(span) > 1e-6f ? (x - s->util_lo) / span : 0.0f;
    return s->util_weight * ai_curve(s->util_curve, n, s->util_curve_param);
}

// From a state down: its enter conditions, then a child by its parent's way (the first that enters; the best utility),
// else the state itself when it has tasks. out[depth..]: the states entered
static bool select_down(const StInst* in, const StateTree* t, int16_t idx, const AiStView* v, int16_t* out, int depth, int* nout) {
    if (idx < 0 || idx >= (int16_t)t->nstates || depth >= ST_MAX_DEPTH) return false;
    const StState* s = &t->states[idx];
    if (!s->enabled || !conds_ok(in, s->enter, s->nenter, v, -1)) return false;
    out[depth] = idx;
    if (s->first_child < 0) return *nout = depth + 1, true;
    if (s->select == ST_SELECT_UTILITY) {
        int16_t order[ST_MAX_STATES];
        float score[ST_MAX_STATES];
        int n = 0;
        for (int16_t c = s->first_child; c >= 0 && n < ST_MAX_STATES; c = t->states[c].next_sibling) {
            float u = utility(in, &t->states[c]);
            int k = n++;
            while (k > 0 && score[k - 1] < u) order[k] = order[k - 1], score[k] = score[k - 1], k--;
            order[k] = c, score[k] = u;
        }
        for (int k = 0; k < n; k++)
            if (select_down(in, t, order[k], v, out, depth + 1, nout)) return true;
    } else
        for (int16_t c = s->first_child; c >= 0; c = t->states[c].next_sibling)
            if (select_down(in, t, c, v, out, depth + 1, nout)) return true;
    if (s->ntasks) return *nout = depth + 1, true;
    return false;
}
// A target state: its ancestors (as they are) then down from it
static bool select_path(const StInst* in, const StateTree* t, int16_t idx, const AiStView* v, int16_t* out, int* nout) {
    if (idx == ST_GOTO_ROOT) {
        for (int16_t c = t->first_top; c >= 0; c = t->states[c].next_sibling)
            if (select_down(in, t, c, v, out, 0, nout)) return true;
        return false;
    }
    if (idx < 0 || idx >= (int16_t)t->nstates) return false;
    int16_t up[ST_MAX_DEPTH];
    int n = 0;
    for (int16_t p = t->states[idx].parent; p >= 0 && n < ST_MAX_DEPTH - 1; p = t->states[p].parent) up[n++] = p;
    for (int k = 0; k < n; k++) out[k] = up[n - 1 - k];
    return select_down(in, t, idx, v, out, n, nout);
}

static void task_enter(StInst* in, int d, int k, const StTask* q, const AiStView* v, AiStRequest* req) {
    in->task_t[d][k] = 0.0f, in->task_len[d][k] = 0.0f, in->task_done[d][k] = 0;
    float* g = in->goal[d][k];
    switch (q->kind) {
    case STT_PATROL: {
        float r = q->value > 1.0f ? q->value : 800.0f;
        if (!ai_nav_random_point(v->home, r, g)) {
            float a = rnd01(in) * 6.2831853f;
            g[0] = v->home[0] + cosf(a) * r * 0.5f, g[1] = v->home[1] + sinf(a) * r * 0.5f, g[2] = v->home[2];
        }
        req->move = 1, memcpy(req->move_to, g, 12), req->move_actor = ENTITY_NONE, req->accept = 60.0f;
        break;
    }
    case STT_MOVE_TO_LAST_KNOWN: case STT_MOVE_TO_NOISE: case STT_MOVE_HOME: {
        const float* at = q->kind == STT_MOVE_TO_LAST_KNOWN ? v->last_known : q->kind == STT_MOVE_TO_NOISE ? v->noise : v->home;
        if (q->kind == STT_MOVE_TO_LAST_KNOWN && v->since_seen >= 1e5f) {
            in->task_done[d][k] = 2;
            break;
        }
        memcpy(g, at, 12);
        req->move = 1, memcpy(req->move_to, g, 12), req->move_actor = ENTITY_NONE, req->accept = q->value > 1.0f ? q->value : 60.0f;
        break;
    }
    case STT_MOVE_TO_TARGET:
        if (!v->has_target) in->task_done[d][k] = 2;
        else req->move = 1, memcpy(req->move_to, v->target_loc, 12), req->move_actor = v->target, req->accept = q->value > 1.0f ? q->value : 150.0f;
        break;
    case STT_WAIT: in->task_len[d][k] = q->value + rnd01(in) * q->value2; break;
    case STT_LOOK_AROUND: { // (its sweep about the way to where the target was last, else ahead)
        in->task_len[d][k] = q->value;
        float dx = v->last_known[0] - v->self[0], dy = v->last_known[1] - v->self[1];
        if (fabsf(dx) + fabsf(dy) < 1.0f) dx = 1.0f, dy = 0.0f;
        g[0] = dx, g[1] = dy;
        break;
    }
    case STT_FACE_TARGET: in->task_len[d][k] = q->value; break;
    case STT_STOP: req->stop = 1, in->task_done[d][k] = 1; break;
    case STT_SET_PARAM:
        if (q->param >= 0) in->params[q->param][0] = q->value;
        in->task_done[d][k] = 1;
        break;
    case STT_EVENT:
        if (g_event_fn && q->pname[0]) g_event_fn(g_w, in->pawn, q->pname);
        in->task_done[d][k] = 1;
        break;
    case STT_SPEED: req->speed_set = 1, req->speed = q->value > 0.0f ? q->value : 0.5f, in->task_done[d][k] = 1; break;
    case STT_MOVE_TO_QUERY: // (Q24.2) the query on the workers first
        in->eqs[d][k] = eqs_run(g_w, q->pname, in->pawn, v->target);
        if (!in->eqs[d][k]) in->task_done[d][k] = 2;
        break;
    default: in->task_done[d][k] = 1; break;
    }
}

static void task_tick(StInst* in, int d, int k, const StTask* q, const AiStView* v, float dt, AiStRequest* req) {
    if (in->task_done[d][k]) return;
    float t = (in->task_t[d][k] += dt);
    float* g = in->goal[d][k];
    switch (q->kind) {
    case STT_PATROL: case STT_MOVE_TO_LAST_KNOWN: case STT_MOVE_TO_NOISE: case STT_MOVE_HOME: {
        float acc = q->kind == STT_PATROL ? 60.0f : q->value > 1.0f ? q->value : 60.0f, dd = d2(v->self, g);
        if (dd < acc + 40.0f) in->task_done[d][k] = 1;
        else if (!v->moving && t > 0.4f) in->task_done[d][k] = dd < acc + 150.0f ? 1 : 2;
        break;
    }
    case STT_MOVE_TO_QUERY:
        if (in->eqs[d][k]) { // (its query: done, the walk to its place starts)
            int st = eqs_status(in->eqs[d][k]);
            if (st == EQS_RUNNING) break;
            bool ok = st == EQS_SUCCEEDED && eqs_result(in->eqs[d][k], g, NULL, NULL);
            eqs_release(in->eqs[d][k]), in->eqs[d][k] = 0, in->task_t[d][k] = 0.0f;
            if (!ok) {
                in->task_done[d][k] = 2;
                break;
            }
            req->move = 1, memcpy(req->move_to, g, 12), req->move_actor = ENTITY_NONE, req->accept = q->value > 1.0f ? q->value : 60.0f;
            break;
        }
        {
            float acc = q->value > 1.0f ? q->value : 60.0f, dd = d2(v->self, g);
            if (dd < acc + 40.0f) in->task_done[d][k] = 1;
            else if (!v->moving && t > 0.4f) in->task_done[d][k] = dd < acc + 150.0f ? 1 : 2;
        }
        break;
    case STT_MOVE_TO_TARGET: {
        float acc = q->value > 1.0f ? q->value : 150.0f;
        if (!v->has_target) in->task_done[d][k] = 2;
        else if (v->target_dist <= acc + 20.0f) in->task_done[d][k] = 1;
        else if (in->task_len[d][k] -= dt, in->task_len[d][k] <= 0.0f) { // (its place again 4 times a second)
            req->move = 1, memcpy(req->move_to, v->target_loc, 12), req->move_actor = v->target, req->accept = acc;
            in->task_len[d][k] = 0.25f;
        }
        break;
    }
    case STT_WAIT:
        if (t >= in->task_len[d][k]) in->task_done[d][k] = 1;
        break;
    case STT_LOOK_AROUND: {
        float a = t * 2.4f, base = atan2f(g[1], g[0]); // (a sweep left and right)
        float yaw = base + sinf(a) * 1.6f;
        req->face = 1, req->face_at[0] = v->self[0] + cosf(yaw) * 300.0f, req->face_at[1] = v->self[1] + sinf(yaw) * 300.0f, req->face_at[2] = v->self[2];
        if (t >= in->task_len[d][k]) in->task_done[d][k] = 1;
        break;
    }
    case STT_FACE_TARGET:
        if (v->has_target) req->face = 1, memcpy(req->face_at, v->target_loc, 12);
        if (in->task_len[d][k] > 0.0f && t >= in->task_len[d][k]) in->task_done[d][k] = 1;
        break;
    default: break;
    }
}

static void enter_path(StInst* in, const int16_t* np, int n, const AiStView* v, AiStRequest* req) {
    const StateTree* t = in->tree;
    int same = 0;
    while (same < n && same < in->depth && in->path[same] == np[same]) same++;
    if (same == n && n == in->depth && n) same = n - 1; // (the same leaf again: entered anew)
    for (int d = same; d < n; d++) {
        in->path[d] = np[d], in->t_state[d] = 0.0f;
        const StState* s = &t->states[np[d]];
        for (int k = 0; k < ST_MAX_TASKS; k++) in->task_done[d][k] = 1;
        for (uint32_t k = 0; k < s->ntasks; k++) task_enter(in, d, (int)k, &s->tasks[k], v, req);
    }
    in->depth = (uint8_t)n, in->status = 0;
    g_frame.transitions++;
}

static StInst* inst_for(uint32_t slot) {
    if (slot >= g_cap) {
        uint32_t nc = g_cap ? g_cap : 256;
        while (nc <= slot) nc *= 2;
        StInst* ni = realloc(g_inst, sizeof(StInst) * nc); // (an agent more than ever before: not every frame)
        if (!ni) return NULL;
        memset(ni + g_cap, 0, sizeof(StInst) * (nc - g_cap));
        g_inst = ni, g_cap = nc;
    }
    return &g_inst[slot];
}

static void tick_inst(StInst* in, const AiStView* v, float dt, AiStRequest* req) {
    const StateTree* t = in->tree;
    if (!t || !t->nstates) return;
    // 1. the evaluators
    if (t->p_dist >= 0) in->params[t->p_dist][0] = v->has_target ? v->target_dist : 1e6f;
    if (t->p_lost >= 0) in->params[t->p_lost][0] = v->since_seen;
    if (t->p_health >= 0) in->params[t->p_health][0] = v->health;
    int16_t np[ST_MAX_DEPTH];
    int n = 0;
    if (!in->started) {
        in->started = 1;
        if (select_path(in, t, ST_GOTO_ROOT, v, np, &n)) enter_path(in, np, n, v, req);
        else in->depth = 0;
    }
    // 2. the active states' tasks; the deepest's finish it
    for (int d = 0; d < in->depth; d++) {
        const StState* s = &t->states[in->path[d]];
        in->t_state[d] += dt;
        for (uint32_t k = 0; k < s->ntasks; k++) task_tick(in, d, (int)k, &s->tasks[k], v, dt, req);
    }
    if (in->depth) {
        int d = in->depth - 1;
        const StState* leaf = &t->states[in->path[d]];
        bool all = true, fail = false;
        for (uint32_t k = 0; k < leaf->ntasks; k++) all &= in->task_done[d][k] != 0, fail |= in->task_done[d][k] == 2;
        in->status = all ? (fail ? 2 : 1) : 0;
    }
    // 3. the transitions, the deepest state first
    bool moved = false;
    for (int d = in->depth - 1; d >= 0 && !moved; d--) {
        const StState* s = &t->states[in->path[d]];
        for (uint32_t k = 0; k < s->ntrans && !moved; k++) {
            const StTrans* tr = &s->trans[k];
            bool fire = false;
            switch (tr->trigger) {
            case STR_ON_COMPLETED: fire = in->status != 0; break;
            case STR_ON_SUCCEEDED: fire = in->status == 1; break;
            case STR_ON_FAILED: fire = in->status == 2; break;
            case STR_ON_TICK: fire = true; break;
            case STR_ON_TIME: fire = in->t_state[d] >= tr->delay; break;
            case STR_ON_EVENT:
                for (uint32_t e = 0; e < in->nevents && !fire; e++) fire = in->events[e] == tr->event_hash;
                break;
            default: break;
            }
            if (!fire || !conds_ok(in, tr->cond, tr->ncond, v, d)) continue;
            int16_t to = tr->to;
            if (to == ST_GOTO_NEXT) to = s->next_sibling;
            else if (to == ST_GOTO_PARENT) to = s->parent >= 0 ? s->parent : ST_GOTO_ROOT;
            if (to == -1) continue;
            if (select_path(in, t, to, v, np, &n)) enter_path(in, np, n, v, req), moved = true;
        }
    }
    if (!moved && (in->status || !in->depth) && select_path(in, t, ST_GOTO_ROOT, v, np, &n)) enter_path(in, np, n, v, req); // (done: again from the root)
    in->nevents = 0;
}

void state_tree_tick(World* w, uint32_t slot, uint32_t asset, const AiStView* v, float dt, AiStRequest* req) {
    double t0 = re_time_seconds();
    memset(req, 0, sizeof *req);
    StInst* in = inst_for(slot);
    if (!in) return;
    g_w = w;
    if (in->asset != asset || in->pawn != v->pawn || !in->tree) {
        memset(in, 0, sizeof *in);
        in->asset = asset, in->pawn = v->pawn, in->tree = state_tree(asset), in->rng = 0x9E3779B9u ^ (slot * 2654435761u);
        if (in->tree)
            for (uint32_t i = 0; i < in->tree->nparams; i++) memcpy(in->params[i], in->tree->params[i].v, 16);
    }
    if (!in->tree || !in->tree->nstates) return;
    if (in->tree->uses_observed && (in->watch_t -= dt) <= 0.0f) // ((N8) someone sees it: 10 times a second, staggered)
        in->watched = observed(w, v->pawn, v->self, in->tree->observed_dist), in->watch_t = 0.08f + rnd01(in) * 0.04f;
    tick_inst(in, v, dt, req);
    g_frame.agents++;
    g_frame.ms += (re_time_seconds() - t0) * 1000.0;
}

static StInst* inst_of(Entity pawn) {
    for (uint32_t i = 0; i < g_cap; i++)
        if (g_inst[i].tree && g_inst[i].pawn == pawn) return &g_inst[i];
    return NULL;
}
bool state_tree_send_event(World* w, Entity pawn, const char* tag) {
    (void)w;
    StInst* in = inst_of(pawn);
    if (!in || in->nevents >= 4) return false;
    in->events[in->nevents++] = name_hash(tag);
    return true;
}
const char* state_tree_active_name(Entity pawn) {
    const StInst* in = inst_of(pawn);
    return in && in->depth ? in->tree->states[in->path[in->depth - 1]].name : "";
}
int state_tree_active_path(Entity pawn, const StateTree** tree, int16_t* out, int cap) {
    const StInst* in = inst_of(pawn);
    if (!in) return 0;
    if (tree) *tree = in->tree;
    int n = in->depth < cap ? in->depth : cap;
    for (int i = 0; i < n; i++) out[i] = in->path[i];
    return n;
}

// --- the self test (no world: a tree run on views made by hand) ---
bool state_tree_selftest(void) {
    StateTree* t = calloc(1, sizeof *t);
    if (!t) return false;
    make_guard(t);
    bool ok = t->nstates == 8 && t->first_top == 0 && t->states[0].first_child == 1 && t->states[1].next_sibling == 2;
    // saved and read back the same
    char dir[700];
    snprintf(dir, sizeof dir, "%s/StateTreeTest", S.root[0] ? S.root : ".");
    re_make_dirs(dir);
    snprintf(t->path, sizeof t->path, "%s/ST_Test.rstatetree", dir);
    ok = state_tree_save(t) && ok;
    size_t len = 0;
    char* text = read_text(t->path, &len);
    StateTree* r = calloc(1, sizeof *r);
    bool same = text && r && parse_into(r, text, len) && r->nstates == t->nstates && r->nparams == t->nparams;
    for (uint32_t i = 0; same && i < t->nstates; i++)
        same = !strcmp(r->states[i].name, t->states[i].name) && r->states[i].parent == t->states[i].parent && r->states[i].ntasks == t->states[i].ntasks &&
               r->states[i].ntrans == t->states[i].ntrans && r->states[i].first_child == t->states[i].first_child;
    free(text);
    // run on a hand-made view: Patrol > Walk; seeing: Alert; after 0.6 s: Combat; lost 1 s: Search > Go To Last Seen
    StInst in;
    memset(&in, 0, sizeof in);
    in.tree = r ? r : t, in.asset = 1, in.pawn = 1, in.rng = 7;
    AiStView v;
    memset(&v, 0, sizeof v);
    v.pawn = 1, v.since_seen = 1e6f, v.target_dist = 1e6f, v.health = 1.0f;
    AiStRequest q;
    int16_t np[ST_MAX_DEPTH];
    int n = 0;
    bool seq = select_path(&in, in.tree, ST_GOTO_ROOT, &v, np, &n) && n == 2 && np[0] == 0 && np[1] == 1;
    if (seq) enter_path(&in, np, n, &v, &q);
    const char* want[] = { "Walk", "Alert", "Combat", "Go To Last Seen" };
    int got = 0;
    for (int f = 0; f < 400 && seq; f++) {
        float tt = (float)f * 0.02f;
        v.sees = tt >= 1.0f && tt < 3.0f, v.has_target = tt >= 1.0f && tt < 6.0f;
        v.since_seen = tt < 1.0f ? 1e6f : v.sees ? 0.0f : tt - 3.0f;
        v.target_dist = v.has_target ? 600.0f : 1e6f, v.moving = 1;
        v.target_loc[0] = 600.0f, v.last_known[0] = 600.0f;
        tick_inst(&in, &v, 0.02f, &q);
        StInst* ip = &in;
        const char* cur = ip->tree->states[ip->path[ip->depth - 1]].name;
        if (got < 4 && !strcmp(cur, want[got])) got++;
    }
    bool run = seq && got == 4;
    printf("[RealEngine] state tree selftest: %u states, saved and read back %s, the guard's states in order %d / 4%s\n", t->nstates, same ? "the same" : "DIFFERENT",
           got, run ? "" : " (FAIL)");
    free(r), free(t);
    return ok && same && run;
}
