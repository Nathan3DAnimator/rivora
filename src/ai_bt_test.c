// (2026-11-26, Q24.8) --bt-test (ctest bt_ext; notas-dev/ia.md "Behavior Tree: Simple Parallel, Run Behavior, Blueprint"):
//   * BT_Ext (made here, more than 64 nodes: read back from its file the same): Sequence [ Run Behavior BT_ExtSub (sets
//     SubRan), Simple Parallel (main: Wait 1 s; background: Blueprint Task BP_TaskCount, Count += 1 at once, and Wait
//     0.2 s, over and over), Blueprint Task BP_TaskDelay (Delay 0.3 s, then Finish Execute), Selector [ Set Blocked under a
//     Blueprint Decorator that answers false, Set Fallback ], Set Done under a Blueprint Decorator that answers true,
//     Wait 100 s ] and a Selector of 70 Waits never reached. The agent must run them all in order: SubRan, Count 3..7
//     while the main Wait ran, Done after ~1.3 s plus the frames, Fallback set and Blocked not.
//   * AI MoveTo with its result: BP_Mover's BeginPlay moves it; On Success / On Fail write the Movement Result. Three of
//     them: one reaches its place (Success), one is sent off the floor (Blocked), one is stopped by Stop Movement after
//     0.3 s (Aborted).
#include "ai_bt_test.h"

#include <math.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include "ai.h"
#include "bp_internal.h"
#include "components.h"
#include "content.h"
#include "ecs.h"
#include "editor.h"
#include "platform.h"
#include "platform_files.h"

static struct {
    bool on, fail;
    float t, done_at;
    Entity agent, mover[3];
    uint32_t nodes, nodes_read;
} T;

static int pin(BpGraph* g, uint32_t id, int out, const char* name) {
    BpNode* n = bp_node(g, id);
    for (int i = 0; n && i < n->npins; i++)
        if (n->pins[i].out == out && !strcmp(n->pins[i].name, name)) return i;
    printf("[RealEngine] FAIL: bt-test: node %u has no %s pin \"%s\"\n", id, out ? "output" : "input", name);
    T.fail = true;
    return 0;
}
static void link(BpGraph* g, uint32_t a, const char* ap, uint32_t b, const char* bpn) {
    if (!bp_link(g, a, (uint8_t)pin(g, a, 1, ap), b, (uint8_t)pin(g, b, 0, bpn))) printf("[RealEngine] FAIL: bt-test: link %s -> %s\n", ap, bpn), T.fail = true;
}
static uint32_t node(BpAsset* a, BpGraph* g, uint16_t kind, float x, const char* text) {
    BpNode* n = bp_add_node(a, g, kind, fmodf(x, 6.0f) * 300.0f, floorf(x / 6.0f) * 190.0f, text, NULL);
    if (!n) T.fail = true;
    return n ? n->id : 0;
}
static void lit(BpGraph* g, uint32_t id, const char* name, float x) {
    BpNode* n = bp_node(g, id);
    if (n) n->pins[pin(g, id, 0, name)].lit = (BpValue){ { x, 0, 0, 0 } };
}
static void lit3(BpGraph* g, uint32_t id, const char* name, float x, float y, float z) {
    BpNode* n = bp_node(g, id);
    if (n) n->pins[pin(g, id, 0, name)].lit = (BpValue){ { x, y, z, 0 } };
}
static BpAsset* klass(const char* name) {
    BpAsset* a = bp_create(BPA_CLASS, "/Content/BtTest", name, "Actor");
    if (!a) return NULL;
    BpGraph* g = &a->graphs[0];
    while (g->nnodes) bp_remove_node(g, g->nodes[0].id);
    return a;
}
static bool done(BpAsset* a) {
    if (T.fail || !bp_save(a) || !bp_compile(a)) {
        printf("[RealEngine] FAIL: bt-test: %s didn't compile: %s\n", a ? a->name : "?", a ? a->error : "");
        return false;
    }
    return true;
}
static void var(BpAsset* a, const char* name, uint8_t type) {
    BpVar* v = &a->vars[a->nvars++];
    memset(v, 0, sizeof *v);
    snprintf(v->name, BP_NAME, "%s", name);
    v->type = type;
}

static bool make_classes(void) {
    // BP_TaskCount: Receive Execute AI -> Count (the pawn's Blackboard) += 1 -> Finish Execute (true)
    BpAsset* a = klass("BP_TaskCount");
    if (!a) return false;
    BpGraph* g = &a->graphs[0];
    uint32_t ev = node(a, g, BPK_EVENT_BT_EXECUTE, 0, NULL), get = node(a, g, BPK_BB_GET_FLOAT, 1, "Count"), add = node(a, g, BPK_ADD, 2, NULL);
    uint32_t set = node(a, g, BPK_BB_SET_FLOAT, 3, "Count"), fin = node(a, g, BPK_BT_FINISH_EXECUTE, 4, NULL);
    link(g, ev, "Controlled Pawn", get, "Target"), link(g, get, "Return Value", add, "A"), lit(g, add, "B", 1.0f);
    link(g, ev, "", set, ""), link(g, ev, "Controlled Pawn", set, "Target"), link(g, add, "", set, "Value");
    link(g, set, "", fin, ""), lit(g, fin, "Success", 1.0f);
    if (!done(a)) return false;
    // BP_TaskDelay: Receive Execute AI -> Delay 0.3 -> Finish Execute (true)
    a = klass("BP_TaskDelay");
    if (!a) return false;
    g = &a->graphs[0];
    ev = node(a, g, BPK_EVENT_BT_EXECUTE, 0, NULL);
    uint32_t d = node(a, g, BPK_DELAY, 1, NULL);
    fin = node(a, g, BPK_BT_FINISH_EXECUTE, 2, NULL);
    lit(g, d, "Duration", 0.3f), link(g, ev, "", d, ""), link(g, d, "Completed", fin, ""), lit(g, fin, "Success", 1.0f);
    if (!done(a)) return false;
    // BP_DecoTrue / BP_DecoFalse: Perform Condition Check AI -> Finish Condition Check (true / false)
    for (int k = 0; k < 2; k++) {
        a = klass(k ? "BP_DecoFalse" : "BP_DecoTrue");
        if (!a) return false;
        g = &a->graphs[0];
        ev = node(a, g, BPK_EVENT_BT_CONDITION, 0, NULL);
        uint32_t fc = node(a, g, BPK_BT_FINISH_CONDITION, 1, NULL);
        link(g, ev, "", fc, ""), lit(g, fc, "Result", k ? 0.0f : 1.0f);
        if (!done(a)) return false;
    }
    // BP_Mover: BeginPlay -> AI MoveTo (self, Goal) -> On Success: Outcome 1 | On Fail: Outcome 2; Result <- Movement Result
    a = klass("BP_Mover");
    if (!a) return false;
    var(a, "Goal", BPT_VECTOR), var(a, "Outcome", BPT_FLOAT), var(a, "Result", BPT_STRING), var(a, "StopAfter", BPT_FLOAT);
    g = &a->graphs[0];
    uint32_t bp = node(a, g, BPK_EVENT_BEGIN_PLAY, 0, NULL), gg = node(a, g, BPK_VAR_GET, 1, "Goal"), mv = node(a, g, BPK_AI_MOVE_TO_LATENT, 2, NULL);
    uint32_t s1 = node(a, g, BPK_VAR_SET, 3, "Outcome"), s2 = node(a, g, BPK_VAR_SET, 4, "Outcome");
    uint32_t r1 = node(a, g, BPK_VAR_SET, 5, "Result"), r2 = node(a, g, BPK_VAR_SET, 6, "Result");
    uint32_t d0 = node(a, g, BPK_DELAY, 12, NULL); // (the test sets Goal and StopAfter once Play made the instance)
    lit(g, d0, "Duration", 0.05f);
    link(g, bp, "", d0, ""), link(g, d0, "Completed", mv, ""), link(g, gg, "Goal", mv, "Destination"), lit(g, mv, "Acceptance Radius", 50.0f);
    uint32_t one = node(a, g, BPK_ADD, 13, NULL), two = node(a, g, BPK_ADD, 14, NULL); // (the outcomes as values wired in)
    lit(g, one, "A", 1.0f), lit(g, one, "B", 0.0f), lit(g, two, "A", 2.0f), lit(g, two, "B", 0.0f);
    link(g, mv, "On Success", s1, ""), link(g, one, "", s1, "Outcome"), link(g, s1, "", r1, ""), link(g, mv, "Movement Result", r1, "Result");
    link(g, mv, "On Fail", s2, ""), link(g, two, "", s2, "Outcome"), link(g, s2, "", r2, ""), link(g, mv, "Movement Result", r2, "Result");
    // its first output: StopAfter > 0 -> Delay StopAfter -> Stop Movement (self)
    uint32_t sa = node(a, g, BPK_VAR_GET, 7, "StopAfter"), br = node(a, g, BPK_BRANCH, 8, NULL), gt = node(a, g, BPK_GREATER, 9, NULL);
    uint32_t dl = node(a, g, BPK_DELAY, 10, NULL), st = node(a, g, BPK_AI_STOP_MOVEMENT, 11, NULL);
    link(g, mv, "", br, ""), link(g, sa, "StopAfter", gt, "A"), lit(g, gt, "B", 0.0f), link(g, gt, "", br, "Condition");
    link(g, br, "True", dl, ""), link(g, sa, "StopAfter", dl, "Duration"), link(g, dl, "Completed", st, "");
    (void)lit3;
    return done(a);
}

static BtNode* add(BehaviorTree* t, uint8_t kind, int parent, float x, const char* key, const char* text, float value) {
    BtNode* n = ai_tree_add_node(t);
    if (!n) return NULL;
    n->kind = kind, n->parent = (int16_t)parent, n->x = x, n->y = 100.0f * (float)(parent + 1);
    if (key) snprintf(n->key, AI_NAME, "%s", key);
    if (text) snprintf(n->text, AI_NAME, "%s", text);
    n->value = value;
    return n;
}
static int last(const BehaviorTree* t) { return (int)t->nnodes - 1; }
static void key(BehaviorTree* t, const char* name) {
    if (t->nkeys < AI_MAX_KEYS) snprintf(t->keys[t->nkeys].name, AI_NAME, "%s", name), t->keys[t->nkeys++].type = BB_FLOAT;
}
static void deco_bp(BtNode* n, const char* cls) {
    BtDeco* d = &n->decos[n->ndecos++];
    memset(d, 0, sizeof *d);
    d->kind = BTD_BP;
    snprintf(d->key, AI_NAME, "%s", cls);
}

static bool make_trees(void) {
    BehaviorTree* sub = ai_tree_create("/Content/BtTest", "BT_ExtSub");
    BehaviorTree* t = ai_tree_create("/Content/BtTest", "BT_Ext");
    if (!sub || !t) return false;
    key(sub, "SubRan");
    add(sub, BT_SEQUENCE, 0, 0, NULL, NULL, 0);
    add(sub, BT_SET_KEY, 1, 0, "SubRan", NULL, 1.0f);
    if (!ai_tree_save(sub)) return false;
    key(t, "SubRan"), key(t, "Count"), key(t, "Done"), key(t, "Fallback"), key(t, "Blocked");
    add(t, BT_SEQUENCE, 0, 0, NULL, NULL, 0);
    int seq = last(t);
    add(t, BT_RUN_BEHAVIOR, seq, -400, NULL, "BT_ExtSub", 0);
    add(t, BT_SIMPLE_PARALLEL, seq, -200, NULL, NULL, 0);
    int par = last(t);
    add(t, BT_WAIT, par, -250, NULL, NULL, 1.0f);
    add(t, BT_SEQUENCE, par, -150, NULL, NULL, 0);
    int bg = last(t);
    add(t, BT_BP_TASK, bg, -170, NULL, "BP_TaskCount", 0);
    add(t, BT_WAIT, bg, -130, NULL, NULL, 0.2f);
    add(t, BT_BP_TASK, seq, 0, NULL, "BP_TaskDelay", 0);
    add(t, BT_SELECTOR, seq, 100, NULL, NULL, 0);
    int sel = last(t);
    BtNode* blocked = add(t, BT_SET_KEY, sel, 80, "Blocked", NULL, 1.0f);
    if (blocked) deco_bp(blocked, "BP_DecoFalse");
    add(t, BT_SET_KEY, sel, 120, "Fallback", NULL, 1.0f);
    BtNode* dn = add(t, BT_SET_KEY, seq, 200, "Done", NULL, 1.0f);
    if (dn) deco_bp(dn, "BP_DecoTrue");
    add(t, BT_WAIT, seq, 300, NULL, NULL, 100.0f);
    add(t, BT_SELECTOR, 0, 1000, NULL, NULL, 0); // (not under the root's one child: loose, never run; its 70 Waits make the count)
    int big = last(t);
    t->nodes[big].parent = BT_DETACHED;
    for (int i = 0; i < 70; i++) add(t, BT_WAIT, big, 1000.0f + (float)i * 10.0f, NULL, NULL, 1.0f);
    T.nodes = t->nnodes;
    if (!ai_tree_save(t)) return false;
    // read back from its file under another name: every node
    char a[1100], b[1100];
    snprintf(a, sizeof a, "%s/BtTest/BT_Ext.rbt", content_root());
    snprintf(b, sizeof b, "%s/BtTest/BT_ExtCopy.rbt", content_root());
    re_copy_file(a, b);
    BehaviorTree* back = ai_tree_load("/Content/BtTest/BT_ExtCopy.rbt");
    T.nodes_read = back ? back->nnodes : 0;
    return true;
}

static const float MOVE[3][5] = { { -600, 600, -300, 600, 0.0f }, { -600, 900, 40000, 900, 0.0f }, { -600, 1200, 1200, 1200, 0.3f } };

bool ai_bt_test_setup(Editor* ed) {
    memset(&T, 0, sizeof T);
    T.done_at = -1.0f;
    char dir[1024];
    snprintf(dir, sizeof dir, "%s/BtTest", content_root());
    re_remove_tree(dir);
    re_make_dirs(dir);
    ecs_shutdown(&ed->world);
    ecs_init(&ed->world);
    ed->selected = ENTITY_NONE;
    World* w = &ed->world;
    Entity fl = ecs_create(w, COMP_BIT(COMP_TRANSFORM) | COMP_BIT(COMP_STATIC_MESH));
    CTransform* ft = ecs_get(w, fl, COMP_TRANSFORM);
    ft->scale[0] = ft->scale[1] = 30.0f, ft->scale[2] = 1.0f, ft->flags = MOBILITY_STATIC;
    ((CStaticMesh*)ecs_get(w, fl, COMP_STATIC_MESH))->mesh = SHAPE_PLANE;
    Entity sun = ecs_create(w, COMP_BIT(COMP_TRANSFORM) | COMP_BIT(COMP_LIGHT));
    ((CTransform*)ecs_get(w, sun, COMP_TRANSFORM))->rotation[0] = -50.0f;
    ((CLight*)ecs_get(w, sun, COMP_LIGHT))->type = LIGHT_DIRECTIONAL;
    if (!make_classes() || !make_trees()) {
        printf("[RealEngine] FAIL: bt-test: the classes or the trees\n");
        return false;
    }
    T.agent = ecs_create(w, COMP_BIT(COMP_NAME) | COMP_BIT(COMP_TRANSFORM) | COMP_BIT(COMP_STATIC_MESH) | COMP_BIT(COMP_AI_AGENT));
    snprintf(((CName*)ecs_get(w, T.agent, COMP_NAME))->text, RE_NAME_MAX, "BtAgent");
    CTransform* at = ecs_get(w, T.agent, COMP_TRANSFORM);
    at->location[2] = 90.0f, at->scale[0] = at->scale[1] = at->scale[2] = 0.5f, at->flags = MOBILITY_MOVABLE;
    ((CStaticMesh*)ecs_get(w, T.agent, COMP_STATIC_MESH))->mesh = SHAPE_CUBE;
    CAIAgent* c = ecs_get(w, T.agent, COMP_AI_AGENT);
    ecs_component_defaults(COMP_AI_AGENT, c);
    BehaviorTree* t = ai_tree_name("BT_Ext");
    c->mode = AI_MODE_TREE, c->asset = t ? t->hash : 0, c->team = 0, c->sight_radius = 1.0f;
    BpAsset* mv = bp_find_name(BPA_CLASS, "BP_Mover"); // (0 reaches it: Success; 1 far off the floor: Blocked; 2 stopped at 0.3 s: Aborted)
    for (int k = 0; k < 3; k++) T.mover[k] = bp_spawn(w, mv, (float[3]){ MOVE[k][0], MOVE[k][1], 90 }, (float[3]){ 0, 0, 0 });
    ed->cam.pos[0] = 0.0f, ed->cam.pos[1] = -1500.0f, ed->cam.pos[2] = 1200.0f;
    ed->cam.yaw = 90.0f, ed->cam.pitch = -40.0f;
    editor_play(ed, 0.0);
    for (int k = 0; k < 3; k++) { // (their instances now: the Goal and StopAfter their BeginPlay's Delay then reads)
        bp_set_instance_var(w, T.mover[k], "Goal", (BpValue[]){ { { MOVE[k][2], MOVE[k][3], 90, 0 } } }, 1);
        bp_set_instance_var(w, T.mover[k], "StopAfter", (BpValue[]){ { { MOVE[k][4], 0, 0, 0 } } }, 1);
    }
    T.on = true;
    return true;
}

static float bb(World* w, const char* k) {
    float v[4] = { 0 };
    return ai_bb_get(w, T.agent, k, v) ? v[0] : -1.0f;
}
void ai_bt_test_tick(Editor* ed, float dt) {
    if (!T.on || !ed->playing) return;
    T.t += dt;
    if (T.done_at < 0.0f && bb(&ed->world, "Done") > 0.5f) T.done_at = T.t;
}

bool ai_bt_test_check(Editor* ed) {
    if (!T.on) return true;
    T.on = false;
    World* w = &ed->world;
    bool ok = !T.fail;
    float sub = bb(w, "SubRan"), count = bb(w, "Count"), fb = bb(w, "Fallback"), blk = bb(w, "Blocked");
    printf("[RealEngine] bt-test: %u nodes (%u read back from its file); SubRan %.0f, background Count %.0f, Done at %.2f s, Fallback %.0f, Blocked %.0f\n",
           T.nodes, T.nodes_read, sub, count, T.done_at, fb, blk);
    if (T.nodes <= 64 || T.nodes_read != T.nodes) printf("[RealEngine] FAIL: bt-test: the node count\n"), ok = false;
    if (sub != 1.0f) printf("[RealEngine] FAIL: bt-test: Run Behavior didn't run BT_ExtSub\n"), ok = false;
    if (count < 3.0f || count > 7.0f) printf("[RealEngine] FAIL: bt-test: the parallel's background ran %.0f times (wanted 3..7 in 1 s)\n", count), ok = false;
    if (T.done_at < 1.2f || T.done_at > 2.2f) printf("[RealEngine] FAIL: bt-test: Done at %.2f s (wanted ~1.3: Wait 1 s, the task's Delay 0.3 s)\n", T.done_at), ok = false;
    if (fb != 1.0f || blk > 0.5f) printf("[RealEngine] FAIL: bt-test: the Blueprint decorators (Fallback %.0f, Blocked %.0f)\n", fb, blk), ok = false;
    static const char* const want[3] = { "Success", "Blocked", "Aborted" };
    for (int k = 0; k < 3; k++) {
        BpValue o;
        char res[64] = "";
        float outcome = bp_instance_var(w, T.mover[k], "Outcome", &o) ? o.v[0] : -1.0f;
        bp_instance_var_text(w, T.mover[k], "Result", res, sizeof res);
        const CTransform* mt = ecs_get(w, T.mover[k], COMP_TRANSFORM);
        printf("[RealEngine] bt-test: AI MoveTo %d: %s (Outcome %.0f), at x %.0f\n", k, res, outcome, mt ? mt->location[0] : 0.0f);
        if (strcmp(res, want[k]) || outcome != (k ? 2.0f : 1.0f)) printf("[RealEngine] FAIL: bt-test: AI MoveTo %d: wanted %s\n", k, want[k]), ok = false;
    }
    printf("[RealEngine] bt-test: %s\n", ok ? "ok" : "FAILED");
    return ok;
}
