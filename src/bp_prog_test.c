// (2026-11-26, lote 2: Programação) The tests of the Blueprint Function Library (--bp-funclib-test, ctest
// "bp_function_library"), the hot reload in the Play (--hot-reload-test, "hot_reload") and the conditional and hit-count
// breakpoints (--bp-breakpoint-cond-test, "bp_breakpoint_cond"). Assets made through the editor's API, played in the
// editor, checked with numbers. notas-dev/blueprints.md "Function Library, testes do jogo, hot reload".
#include <math.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include "bp_debug.h"
#include "bp_internal.h"
#include "bp_prog_test.h"
#include "components.h"
#include "content.h"
#include "editor.h"
#include "platform.h"
#include "platform_files.h"
#include "script.h"

static bool g_fail, g_done;
static int g_mode, g_phase, g_wait;
static char g_stamp[16];
#define PFAIL(...) (printf("[RealEngine] FAIL: bp-prog: " __VA_ARGS__), printf("\n"), g_fail = true)

static int pin(BpGraph* g, uint32_t id, int out, const char* name) {
    BpNode* n = bp_node(g, id);
    for (int i = 0; n && i < n->npins; i++)
        if (n->pins[i].out == out && !strcmp(n->pins[i].name, name)) return i;
    PFAIL("node %u has no %s pin \"%s\"", id, out ? "output" : "input", name);
    return 0;
}
static void link(BpGraph* g, uint32_t a, const char* ap, uint32_t b, const char* bpn) {
    if (!bp_link(g, a, (uint8_t)pin(g, a, 1, ap), b, (uint8_t)pin(g, b, 0, bpn))) PFAIL("link %u.%s -> %u.%s refused", a, ap, b, bpn);
}
static uint32_t node2(BpAsset* a, BpGraph* g, uint16_t kind, float x, const char* text, const char* text2) {
    BpNode* n = bp_add_node(a, g, kind, fmodf(x, 6.0f) * 300.0f, floorf(x / 6.0f) * 190.0f, text, text2);
    if (!n) g_fail = true;
    return n ? n->id : 0;
}
static uint32_t node(BpAsset* a, BpGraph* g, uint16_t kind, float x, const char* text) { return node2(a, g, kind, x, text, NULL); }
static void lit(BpGraph* g, uint32_t id, const char* name, float x) {
    BpNode* n = bp_node(g, id);
    int p = pin(g, id, 0, name);
    if (n) n->pins[p].lit = (BpValue){ { x, 0, 0, 0 } };
}
static bool write_file(const char* path, const char* text) {
    FILE* f = re_fopen(path, "wb");
    if (!f) return false;
    bool ok = fwrite(text, 1, strlen(text), f) == strlen(text);
    fclose(f);
    return ok;
}
static BpAsset* reg_of(BpAsset* a) {
    BpAsset* r = a ? bp_find_hash(a->hash) : NULL;
    return r ? r : a;
}
static const char* F = "/Content/BpProgTest";
static void fresh_dir(void) {
    char dir[1024];
    snprintf(dir, sizeof dir, "%s/BpProgTest", content_root());
    re_remove_tree(dir);
    re_make_dirs(dir);
    snprintf(g_stamp, sizeof g_stamp, "%u", (unsigned)(re_time_seconds() * 1000.0) % 1000000u);
}
static float var_f(World* w, Entity e, const char* name) {
    BpValue v = { { -999.0f } };
    return bp_instance_var(w, e, name, &v) ? v.v[0] : -999.0f;
}

// ===================================================================== Function Library
// BPFL_Math: Twice(X) -> X * 2; AddThree(X) -> Twice(X) / 2 + 3 (a sibling's call). Two classes call it: A's Run sets
// Result = AddThree(4) (7), B's Run sets Result = Twice(AddThree(1)) (8). A third calls a missing function: its error
// names the library. A library graph that reads a variable doesn't compile.
static bool funclib_test(Editor* ed) {
    fresh_dir();
    char lname[64], an[64], bn[64], cn[64];
    snprintf(lname, sizeof lname, "BPFL_Math%s", g_stamp);
    BpAsset* L = bp_create(BPA_FUNCLIB, F, lname, NULL);
    if (!L || L->ngraphs != 1 || L->graphs[0].gkind != BPG_FUNCTION) return PFAIL("the library wasn't made with a function"), false;
    // Twice: graph 0 renamed
    BpGraph* g = &L->graphs[0];
    snprintf(g->name, sizeof g->name, "Twice");
    for (uint32_t i = 0; i < g->nnodes; i++) // (the entry and return nodes name their function, as a rename in the editor does)
        if (g->nodes[i].kind == BPK_FUNC_ENTRY || g->nodes[i].kind == BPK_FUNC_RETURN) snprintf(g->nodes[i].text, sizeof g->nodes[i].text, "Twice");
    g->nparams = 1, g->nresults = 1;
    memset(&g->params[0], 0, sizeof g->params[0]), memset(&g->results[0], 0, sizeof g->results[0]);
    snprintf(g->params[0].name, BP_NAME, "X"), g->params[0].type = BPT_FLOAT;
    snprintf(g->results[0].name, BP_NAME, "Result"), g->results[0].type = BPT_FLOAT;
    for (uint32_t i = 0; i < g->nnodes; i++) bp_refresh_pins(L, g, &g->nodes[i]);
    uint32_t en = g->nodes[0].id, rt = g->nodes[1].id, mul = node(L, g, BPK_MUL, 1, NULL);
    link(g, en, "", rt, ""), link(g, en, "X", mul, "A"), lit(g, mul, "B", 2), link(g, mul, "", rt, "Result");
    // AddThree: Twice(X) / 2 + 3
    bp_add_function(L, "AddThree");
    g = &L->graphs[L->ngraphs - 1];
    g->nparams = 1, g->nresults = 1;
    memset(&g->params[0], 0, sizeof g->params[0]), memset(&g->results[0], 0, sizeof g->results[0]);
    snprintf(g->params[0].name, BP_NAME, "X"), g->params[0].type = BPT_FLOAT;
    snprintf(g->results[0].name, BP_NAME, "Result"), g->results[0].type = BPT_FLOAT;
    for (uint32_t i = 0; i < g->nnodes; i++) bp_refresh_pins(L, g, &g->nodes[i]);
    en = g->nodes[0].id, rt = g->nodes[1].id;
    uint32_t call = node(L, g, BPK_CALL_FUNCTION, 1, "Twice"), dv = node(L, g, BPK_DIV, 2, NULL), ad = node(L, g, BPK_ADD, 3, NULL);
    link(g, en, "", call, ""), link(g, en, "X", call, "X"), link(g, call, "", rt, "");
    link(g, call, "Result", dv, "A"), lit(g, dv, "B", 2), link(g, dv, "", ad, "A"), lit(g, ad, "B", 3), link(g, ad, "", rt, "Result");
    if (g_fail || !bp_save(L)) return PFAIL("the library's save"), false;
    // the classes
    snprintf(an, sizeof an, "BP_LibUserA%s", g_stamp), snprintf(bn, sizeof bn, "BP_LibUserB%s", g_stamp), snprintf(cn, sizeof cn, "BP_LibBad%s", g_stamp);
    BpAsset* cls[3] = { bp_create(BPA_CLASS, F, an, "Actor"), bp_create(BPA_CLASS, F, bn, "Actor"), bp_create(BPA_CLASS, F, cn, "Actor") };
    for (int k = 0; k < 3; k++) {
        BpAsset* a = cls[k];
        if (!a) return PFAIL("class %d", k), false;
        bp_add_var(a, "Result", BPT_FLOAT);
        BpGraph* eg = &a->graphs[0];
        while (eg->nnodes) bp_remove_node(eg, eg->nodes[0].id);
        uint32_t ev = node(a, eg, BPK_EVENT_CUSTOM, 0, "Run"), set = node(a, eg, BPK_VAR_SET, 3, "Result");
        if (k == 0) {
            uint32_t c = node2(a, eg, BPK_CALL_FUNCTION, 1, "AddThree", lname);
            lit(eg, c, "X", 4);
            link(eg, ev, "", c, ""), link(eg, c, "", set, ""), link(eg, c, "Result", set, "Result");
        } else if (k == 1) {
            uint32_t c1 = node2(a, eg, BPK_CALL_FUNCTION, 1, "AddThree", lname), c2 = node2(a, eg, BPK_CALL_FUNCTION, 2, "Twice", lname);
            lit(eg, c1, "X", 1);
            link(eg, ev, "", c1, ""), link(eg, c1, "", c2, ""), link(eg, c1, "Result", c2, "X"), link(eg, c2, "", set, ""), link(eg, c2, "Result", set, "Result");
        } else {
            uint32_t c = node2(a, eg, BPK_CALL_FUNCTION, 1, "Missing", lname);
            link(eg, ev, "", c, "");
        }
        if (!bp_save(a)) return PFAIL("save %s", a->name), false;
        cls[k] = reg_of(a);
    }
    double t0 = re_time_seconds();
    bool ca = bp_compile(cls[0]), cb = bp_compile(cls[1]);
    double cms = (re_time_seconds() - t0) * 1000.0;
    bool cc = bp_compile(cls[2]);
    if (!ca || !cb) PFAIL("the users didn't compile: %s / %s", cls[0]->error, cls[1]->error);
    printf("[RealEngine] bp-prog: funclib: the missing function's error: %s\n", cls[2]->error);
    if (cc || !strstr(cls[2]->error, "Missing") || !strstr(cls[2]->error, lname)) PFAIL("the missing function compiled or its error doesn't name it");
    BpValue ra = { { 0 } }, rb = { { 0 } };
    bp_run_event_read(&ed->world, cls[0], "Run", "Result", &ra);
    bp_run_event_read(&ed->world, cls[1], "Run", "Result", &rb);
    printf("[RealEngine] bp-prog: funclib: A AddThree(4) = %.2f (7), B Twice(AddThree(1)) = %.2f (8); compiled both in %.2f ms\n", ra.v[0], rb.v[0], cms);
    if (fabsf(ra.v[0] - 7.0f) > 1e-4f || fabsf(rb.v[0] - 8.0f) > 1e-4f) PFAIL("the library's results");
    // the call's pins come from the library (X in, Result out)
    BpNode* cn0 = NULL;
    for (uint32_t i = 0; i < cls[0]->graphs[0].nnodes; i++)
        if (cls[0]->graphs[0].nodes[i].kind == BPK_CALL_FUNCTION) cn0 = &cls[0]->graphs[0].nodes[i];
    bool pins = cn0 && cn0->npins == 4;
    printf("[RealEngine] bp-prog: funclib: the call has %d pins (exec in, X, exec out, Result: 4)\n", cn0 ? cn0->npins : -1);
    if (!pins) PFAIL("the call's pins");
    // the file: kind rbfl, read back
    char path[1200], buf[256] = "";
    snprintf(path, sizeof path, "%s/BpProgTest/%s.rbfl", content_root(), lname);
    FILE* f = re_fopen(path, "rb");
    if (f) buf[fread(buf, 1, sizeof buf - 1, f)] = 0, fclose(f);
    if (!strstr(buf, "\"rbfl\"")) PFAIL("the .rbfl file (%s)", path);
    // a library function that reads a variable: an error
    g = &L->graphs[0];
    uint32_t gv = node(L, g, BPK_VAR_GET, 5, "Result"), gmul = 0;
    for (uint32_t i = 0; i < g->nnodes; i++)
        if (g->nodes[i].kind == BPK_MUL) gmul = g->nodes[i].id;
    BpNode* gvn = bp_node(g, gv);
    if (gvn && gvn->npins) bp_link(g, gv, 0, gmul, (uint8_t)pin(g, gmul, 0, "B")); // (used: a pure node compiles where it is read)
    bp_compile(cls[0]);
    printf("[RealEngine] bp-prog: funclib: a variable in a library: %s\n", cls[0]->compiled ? "compiled (wrong)" : cls[0]->error);
    if (cls[0]->compiled) PFAIL("a variable inside a library compiled");
    g_done = true;
    return !g_fail;
}

// ===================================================================== Hot reload
// BP_HotReload: Count, Tick: Count = Count + Step (1). 100 of them play; after 20 frames the Add's literal becomes 10 and
// a new variable Extra (7) is added; compiled in the Play: the 100 keep their Count, gain Extra 7, count by 10 now. A Real
// script the same way: its n kept when the file changes from n += 1 to n += 100.
static BpAsset* g_hr;
static uint32_t g_hr_add;
static Entity g_hr_e[100], g_hr_s;
static ScriptFile* g_hr_sf;
static float g_c_before, g_n_before;
static const char* const g_hr_script1 =
    "class HrScript extends Actor\n"
    "    var n = 0.0\n"
    "\n"
    "    event Tick(dt: float)\n"
    "        n += 1.0\n";
static const char* const g_hr_script2 =
    "class HrScript extends Actor\n"
    "    var n = 0.0\n"
    "    var bonus = 5.0\n"
    "\n"
    "    event Tick(dt: float)\n"
    "        n += 100.0\n";

static bool hot_setup(Editor* ed) {
    fresh_dir();
    char nm[64], path[1200];
    snprintf(nm, sizeof nm, "BP_HotReload%s", g_stamp);
    BpAsset* a = bp_create(BPA_CLASS, F, nm, "Actor");
    if (!a) return PFAIL("the class"), false;
    bp_add_var(a, "Count", BPT_FLOAT);
    BpGraph* g = &a->graphs[0];
    while (g->nnodes) bp_remove_node(g, g->nodes[0].id);
    uint32_t tick = node(a, g, BPK_EVENT_TICK, 0, NULL), get = node(a, g, BPK_VAR_GET, 6, "Count");
    g_hr_add = node(a, g, BPK_ADD, 7, NULL);
    uint32_t set = node(a, g, BPK_VAR_SET, 1, "Count");
    lit(g, g_hr_add, "B", 1);
    link(g, tick, "", set, ""), link(g, get, "Count", g_hr_add, "A"), link(g, g_hr_add, "", set, "Count");
    if (g_fail || !bp_save(a)) return PFAIL("save"), false;
    a = reg_of(a);
    if (!bp_compile(a)) return PFAIL("compile: %s", a->error), false;
    g_hr = a;
    for (int i = 0; i < 100; i++) g_hr_e[i] = bp_spawn(&ed->world, a, (float[3]){ (float)(i % 10) * 200.0f, 2000.0f + (float)(i / 10) * 200.0f, 50 }, (float[3]){ 0, 0, 0 });
    snprintf(path, sizeof path, "%s/BpProgTest/HrScript.real", content_root());
    if (!write_file(path, g_hr_script1)) return PFAIL("the script's file"), false;
    g_hr_sf = script_load("/Content/BpProgTest/HrScript.real");
    if (!g_hr_sf || !g_hr_sf->ok || !g_hr_sf->cls) return PFAIL("the script didn't compile"), false;
    g_hr_s = bp_spawn(&ed->world, g_hr_sf->cls, (float[3]){ 0, 4500, 50 }, (float[3]){ 0, 0, 0 });
    editor_play(ed, 0.0);
    return !g_fail;
}

static void hot_frame(Editor* ed) {
    World* w = &ed->world;
    g_wait++;
    switch (g_phase) {
    case 0: // counting by 1
        if (g_wait < 20) break;
        {
            g_c_before = var_f(w, g_hr_e[0], "Count"), g_n_before = var_f(w, g_hr_s, "n");
            printf("[RealEngine] bp-prog: hot reload: before: Count %.0f, n %.0f\n", g_c_before, g_n_before);
            if (g_c_before < 10.0f || g_n_before < 10.0f) PFAIL("the Ticks didn't count (Count %.0f, n %.0f)", g_c_before, g_n_before);
            // the change: + 10, a new variable Extra (7)
            BpNode* n = bp_node(&g_hr->graphs[0], g_hr_add);
            int p = n ? pin(&g_hr->graphs[0], g_hr_add, 0, "B") : 0;
            if (n) n->pins[p].lit.v[0] = 10.0f;
            int vi = bp_add_var(g_hr, "Extra", BPT_FLOAT);
            if (vi >= 0) g_hr->vars[vi].def.v[0] = 7.0f;
            uint32_t r0 = bp_hot_reload_stats()->reloads;
            if (!bp_compile(g_hr)) PFAIL("the change didn't compile: %s", g_hr->error);
            const BpHotReloadStats* st = bp_hot_reload_stats();
            float c_after = var_f(w, g_hr_e[0], "Count"), extra = var_f(w, g_hr_e[57], "Extra");
            printf("[RealEngine] bp-prog: hot reload: Blueprint: %u instances moved, %u values kept, %u new, %.3f ms (snapshot %.3f + swap %.3f); Count %.0f, Extra %.0f\n",
                   st->instances, st->vars_kept, st->vars_dropped, st->snapshot_ms + st->swap_ms, st->snapshot_ms, st->swap_ms, c_after, extra);
            if (st->reloads != r0 + 1 || st->instances != 100) PFAIL("%u instances moved (100)", st->instances);
            if (c_after < g_c_before) PFAIL("Count went back (%.0f < %.0f)", c_after, g_c_before);
            if (fabsf(extra - 7.0f) > 1e-4f) PFAIL("the new variable Extra %.1f (7)", extra);
            if (st->snapshot_ms + st->swap_ms > 2.0) PFAIL("the swap took %.3f ms for 100 instances (2)", st->snapshot_ms + st->swap_ms);
            // the script: n += 100 and a new var bonus (5)
            uint32_t r1 = st->reloads;
            if (!script_compile_text(g_hr_sf, g_hr_script2, strlen(g_hr_script2), true)) PFAIL("the script's change didn't compile");
            float n_after = var_f(w, g_hr_s, "n"), bonus = var_f(w, g_hr_s, "bonus");
            printf("[RealEngine] bp-prog: hot reload: script: %u reload, n %.0f (kept), bonus %.0f\n", bp_hot_reload_stats()->reloads - r1, n_after, bonus);
            if (bp_hot_reload_stats()->reloads != r1 + 1) PFAIL("the script's instance wasn't moved");
            if (n_after < g_n_before) PFAIL("n went back (%.0f < %.0f)", n_after, g_n_before);
            if (fabsf(bonus - 5.0f) > 1e-4f) PFAIL("the script's new variable bonus %.1f (5)", bonus);
            g_c_before = c_after, g_n_before = n_after;
        }
        g_phase++, g_wait = 0;
        break;
    case 1: // 5 frames later: + 10 a tick, + 100 a tick
        if (g_wait < 5) break;
        {
            float c = var_f(w, g_hr_e[99], "Count"), c0 = var_f(w, g_hr_e[0], "Count"), n = var_f(w, g_hr_s, "n");
            float dc = c0 - g_c_before, dn = n - g_n_before;
            printf("[RealEngine] bp-prog: hot reload: after 5 frames: Count +%.0f (by 10s), n +%.0f (by 100s); instance 99 Count %.0f\n", dc, dn, c);
            if (dc < 40.0f || fmodf(dc, 10.0f) != 0.0f) PFAIL("Count didn't count by 10 (+%.0f)", dc);
            if (dn < 400.0f || fmodf(dn, 100.0f) != 0.0f) PFAIL("n didn't count by 100 (+%.0f)", dn);
            if (fabsf(c - c0) > 0.5f) PFAIL("the instances differ (%.0f, %.0f)", c, c0);
        }
        g_phase++, g_done = true;
        break;
    }
}

// ===================================================================== Conditional and hit-count breakpoints
// BP_CondBreak: Tick: Count = Count + 1, a breakpoint on the Set. With "Count >= 5" it stops at Count 5 (passes 6); a
// condition that never holds ("Count == -3") doesn't stop for 20 frames; a hit count of 4 stops at the 4th pass after it
// is set; then removed, the game goes on.
static BpAsset* g_cb;
static uint32_t g_cb_set;
static Entity g_cb_e;
static float g_cb_at;

static bool cond_setup(Editor* ed) {
    fresh_dir();
    char nm[64];
    snprintf(nm, sizeof nm, "BP_CondBreak%s", g_stamp);
    BpAsset* a = bp_create(BPA_CLASS, F, nm, "Actor");
    if (!a) return PFAIL("the class"), false;
    bp_add_var(a, "Count", BPT_FLOAT);
    BpGraph* g = &a->graphs[0];
    while (g->nnodes) bp_remove_node(g, g->nodes[0].id);
    uint32_t tick = node(a, g, BPK_EVENT_TICK, 0, NULL), get = node(a, g, BPK_VAR_GET, 6, "Count"), add = node(a, g, BPK_ADD, 7, NULL);
    g_cb_set = node(a, g, BPK_VAR_SET, 1, "Count");
    lit(g, add, "B", 1);
    link(g, tick, "", g_cb_set, ""), link(g, get, "Count", add, "A"), link(g, add, "", g_cb_set, "Count");
    if (g_fail || !bp_save(a)) return PFAIL("save"), false;
    a = reg_of(a);
    if (!bp_compile(a)) return PFAIL("compile: %s", a->error), false;
    g_cb = a;
    if (!bp_debug_toggle(a, 0, g_cb_set) || !bp_debug_set_condition(a, 0, g_cb_set, "Count >= 5", 0)) PFAIL("the conditional breakpoint");
    g_cb_e = bp_spawn(&ed->world, a, (float[3]){ 0, 300, 50 }, (float[3]){ 0, 0, 0 });
    editor_play(ed, 0.0);
    return !g_fail;
}

static float paused_count(void) {
    char nm[64], val[64];
    for (uint32_t i = 0; i < 64; i++) {
        nm[0] = 0;
        bool ok = bp_debug_var_text(bp_debug_paused_actor(), i, nm, sizeof nm, val, sizeof val);
        if (!nm[0]) break;
        if (ok && !strcmp(nm, "Count")) return (float)atof(val);
    }
    return -999.0f;
}

static void cond_frame(Editor* ed) {
    World* w = &ed->world;
    g_wait++;
    uint32_t passes = 0, hc = 0;
    char cond[64];
    switch (g_phase) {
    case 0: // stopped at Count 5
        if (!bp_debug_paused()) {
            if (g_wait > 200) PFAIL("the condition Count >= 5 never stopped"), g_done = true;
            break;
        }
        bp_debug_get_condition(g_cb, 0, g_cb_set, cond, sizeof cond, &hc, &passes);
        g_cb_at = paused_count();
        printf("[RealEngine] bp-prog: cond: \"%s\" stopped at Count %.0f after %u passes\n", cond, g_cb_at, passes);
        if (g_cb_at != 5.0f || passes != 6) PFAIL("stopped at Count %.0f, %u passes (5, 6)", g_cb_at, passes);
        bp_debug_set_condition(g_cb, 0, g_cb_set, "Count == -3", 0); // (never)
        bp_debug_command(BPD_CONTINUE);
        g_phase++, g_wait = 0;
        break;
    case 1: // 20 frames without stopping
        if (bp_debug_paused()) {
            PFAIL("a condition that never holds stopped at Count %.0f", paused_count());
            bp_debug_command(BPD_CONTINUE);
            break;
        }
        if (g_wait < 20) break;
        g_cb_at = var_f(w, g_cb_e, "Count");
        printf("[RealEngine] bp-prog: cond: \"Count == -3\": 20 frames, no stop (Count %.0f)\n", g_cb_at);
        bp_debug_set_condition(g_cb, 0, g_cb_set, "", 4); // (the 4th pass from now)
        g_phase++, g_wait = 0;
        break;
    case 2: // the hit count: Count + 3 when it stops
        if (!bp_debug_paused()) {
            if (g_wait > 100) PFAIL("the hit count never stopped"), g_done = true;
            break;
        }
        bp_debug_get_condition(g_cb, 0, g_cb_set, cond, sizeof cond, &hc, &passes);
        {
            float c = paused_count();
            printf("[RealEngine] bp-prog: cond: hit count %u stopped at Count %.0f (set at %.0f), passes %u\n", hc, c, g_cb_at, passes);
            if (passes != 4 || c < g_cb_at + 3.0f || c > g_cb_at + 4.0f) PFAIL("the hit count stopped at pass %u, Count %.0f", passes, c);
        }
        bp_debug_toggle(g_cb, 0, g_cb_set);
        bp_debug_command(BPD_CONTINUE);
        g_phase++, g_wait = 0;
        break;
    case 3:
        if (bp_debug_paused()) PFAIL("paused with no breakpoint"), bp_debug_command(BPD_CONTINUE);
        if (g_wait < 10) break;
        if (var_f(w, g_cb_e, "Count") <= g_cb_at + 4.0f) PFAIL("the game didn't go on");
        g_phase++, g_done = true;
        break;
    }
}

// ===================================================================== the three modes

bool bp_prog_test_setup(Editor* ed, int mode) {
    g_mode = mode, g_phase = 0, g_wait = 0, g_fail = false, g_done = false;
    if (mode == BP_PROG_FUNCLIB) return funclib_test(ed);
    if (mode == BP_PROG_HOT_RELOAD) return hot_setup(ed);
    if (mode == BP_PROG_BREAK_COND) return cond_setup(ed);
    return false;
}

void bp_prog_test_frame(Editor* ed) {
    if (g_done || !ed->playing) return;
    if (++g_wait > 2000) {
        PFAIL("phase %d didn't happen", g_phase);
        g_done = true;
        if (bp_debug_paused()) bp_debug_command(BPD_CONTINUE);
        return;
    }
    g_wait--;
    if (g_mode == BP_PROG_HOT_RELOAD) hot_frame(ed);
    else if (g_mode == BP_PROG_BREAK_COND) cond_frame(ed);
}

bool bp_prog_test_check(Editor* ed) {
    static const char* const nm[] = { "", "bp_function_library", "hot_reload", "bp_breakpoint_cond" };
    bool ok = !g_fail && g_done;
    if (!g_done) printf("[RealEngine] FAIL: bp-prog: the steps didn't all run (phase %d)\n", g_phase);
    if (bp_debug_paused()) printf("[RealEngine] FAIL: bp-prog: still paused at the end\n"), ok = false;
    if (ed->playing) editor_stop(ed, 0.0);
    bp_debug_clear(NULL);
    char dir[1024];
    snprintf(dir, sizeof dir, "%s/BpProgTest", content_root());
    re_remove_tree(dir);
    printf("[RealEngine] bp-prog %s test: %s\n", nm[g_mode & 3], ok ? "OK" : "FAIL");
    return ok;
}
