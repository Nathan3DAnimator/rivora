// (2026-11-26, lote 2) The game's automated tests (game_tests.h): the runner (one test at a time in the Play), the
// window Tools > Game Tests, the JUnit report, and the suite's own test of them.
#define CIMGUI_DEFINE_ENUMS_AND_STRUCTS
#include <cimgui.h>
#include <math.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include "game_tests.h"

#include "bp_internal.h"
#include "content.h"
#include "editor.h"
#include "i18n.h"
#include "platform.h"
#include "platform_files.h"
#include "script.h"
#include "theme.h"

#define GT_MAX 128

static struct {
    bool running, done, started_play, finished, finish_pass, show;
    uint32_t n, cur, frames, passed, failed;
    GameTestResult r[GT_MAX];
    BpAsset* cls[GT_MAX];
    Entity e;
    double t0;
    float limit;
    char filter[64];
} G;

bool* game_tests_show_flag(void) { return &G.show; }
bool game_tests_running(void) { return G.running; }
uint32_t game_tests_count(void) { return G.n; }
const GameTestResult* game_tests_result(uint32_t i) { return i < G.n ? &G.r[i] : NULL; }
bool game_tests_done(uint32_t* passed, uint32_t* failed) {
    if (passed) *passed = G.passed;
    if (failed) *failed = G.failed;
    return G.done;
}

static GameTestResult* current(World* w, Entity e) {
    (void)w;
    return G.running && G.e && G.e == e && G.cur < G.n ? &G.r[G.cur] : NULL;
}

void game_tests_assert(World* w, Entity e, bool ok, const char* msg) {
    GameTestResult* r = current(w, e);
    if (!r) {
        if (!ok) printf("[RealEngine] aviso: Assert failed: %s\n", msg && msg[0] ? msg : "(no message)");
        return;
    }
    r->asserts++;
    if (ok) return;
    if (!r->failed++) snprintf(r->msg, sizeof r->msg, "%s", msg && msg[0] ? msg : "Assert failed");
    printf("[RealEngine] game test %s: assert failed: %s\n", r->name, msg && msg[0] ? msg : "(no message)");
}

void game_tests_finish(World* w, Entity e, bool passed, const char* msg) {
    GameTestResult* r = current(w, e);
    if (!r || G.finished) return;
    G.finished = true, G.finish_pass = passed;
    if (!r->failed || !passed) snprintf(r->msg, sizeof r->msg, "%s", msg && msg[0] ? msg : passed ? "Finished" : "Finished as failed");
}

uint32_t game_tests_start(Editor* ed, const char* filter, double now) {
    if (G.running) return 0;
    bool show = G.show;
    memset(&G, 0, sizeof G);
    G.show = show;
    snprintf(G.filter, sizeof G.filter, "%s", filter ? filter : "");
    for (uint32_t i = 0; i < bp_asset_count() && G.n < GT_MAX; i++) {
        BpAsset* a = bp_asset_at(i);
        if (a->kind != BPA_CLASS || !bp_class_is_test(a) || (G.filter[0] && !strstr(a->name, G.filter))) continue;
        G.cls[G.n] = a;
        snprintf(G.r[G.n].name, sizeof G.r[G.n].name, "%s", a->name);
        G.n++;
    }
    printf("[RealEngine] game tests: %u found%s%s\n", G.n, G.filter[0] ? " for " : "", G.filter);
    if (!G.n) {
        G.done = true;
        return 0;
    }
    static const BpTestHooks hooks = { game_tests_assert, game_tests_finish };
    bp_set_test_hooks(&hooks);
    if (!ed->playing) editor_play(ed, now), G.started_play = true;
    G.running = true;
    return G.n;
}

static void end_test(Editor* ed, double now, int state, const char* why) {
    GameTestResult* r = &G.r[G.cur];
    r->state = state;
    if (why && (!r->msg[0] || state == GT_FAILED)) snprintf(r->msg, sizeof r->msg, "%s", why);
    r->seconds = now - G.t0;
    if (state == GT_PASSED) G.passed++;
    else G.failed++;
    printf("[RealEngine] game test %s: %s (%u asserts, %u failed) %.2f s: %s\n", r->name, state == GT_PASSED ? "PASSED" : "FAILED", r->asserts, r->failed,
           r->seconds, r->msg);
    if (G.e && ecs_alive(&ed->world, G.e)) bp_destroy_actor(&ed->world, G.e, true);
    G.e = ENTITY_NONE;
    G.cur++;
    if (G.cur >= G.n) {
        G.running = false, G.done = true;
        printf("[RealEngine] game tests: %u passed, %u failed\n", G.passed, G.failed);
        if (G.started_play && ed->playing) editor_stop(ed, now);
    }
}

void game_tests_frame(Editor* ed, double now) {
    if (!G.running) return;
    World* w = &ed->world;
    if (!ed->playing) { // (the Play stopped from outside: the rest can't run)
        while (G.running) end_test(ed, now, GT_FAILED, "the Play stopped before it ran");
        return;
    }
    if (!G.e) {
        GameTestResult* r = &G.r[G.cur];
        r->state = GT_RUNNING;
        G.finished = G.finish_pass = false, G.frames = 0, G.t0 = now;
        const float at[3] = { 0, 0, 0 }, rot[3] = { 0, 0, 0 };
        G.e = bp_spawn(w, G.cls[G.cur], at, rot);
        BpValue lim = { { 0 } };
        G.limit = G.e && bp_instance_var(w, G.e, "Time Limit", &lim) && lim.v[0] > 0.0f ? lim.v[0] : 10.0f;
        if (!G.e || !bp_run_test_event(w, G.e)) end_test(ed, now, GT_FAILED, "it couldn't be spawned or run (compile errors?)");
        return;
    }
    GameTestResult* r = &G.r[G.cur];
    G.frames++;
    if (G.finished) end_test(ed, now, G.finish_pass && !r->failed ? GT_PASSED : GT_FAILED, NULL);
    else if (!ecs_alive(w, G.e)) end_test(ed, now, r->failed ? GT_FAILED : GT_PASSED, "the test actor was destroyed");
    else if (now - G.t0 > G.limit) {
        char m[96];
        snprintf(m, sizeof m, "timed out after %.1f s (Time Limit)", (double)G.limit);
        end_test(ed, now, GT_FAILED, m);
    } else if (G.frames >= 2 && !bp_instance_waiting(w, G.e))
        end_test(ed, now, r->failed ? GT_FAILED : GT_PASSED, r->failed ? NULL : "ended with nothing waiting");
}

static void xml_text(FILE* f, const char* s) {
    for (; *s; s++) {
        if (*s == '<') fputs("&lt;", f);
        else if (*s == '>') fputs("&gt;", f);
        else if (*s == '&') fputs("&amp;", f);
        else if (*s == '"') fputs("&quot;", f);
        else fputc(*s, f);
    }
}
bool game_tests_write_junit(const char* path) {
    FILE* f = re_fopen(path, "wb");
    if (!f) return false;
    fprintf(f, "<?xml version=\"1.0\" encoding=\"UTF-8\"?>\n<testsuite name=\"GameTests\" tests=\"%u\" failures=\"%u\">\n", G.n, G.failed);
    for (uint32_t i = 0; i < G.n; i++) {
        fputs("  <testcase name=\"", f);
        xml_text(f, G.r[i].name);
        fprintf(f, "\" time=\"%.3f\"", G.r[i].seconds);
        if (G.r[i].state == GT_PASSED) fputs("/>\n", f);
        else {
            fputs("><failure message=\"", f);
            xml_text(f, G.r[i].msg);
            fputs("\"/></testcase>\n", f);
        }
    }
    fputs("</testsuite>\n", f);
    fclose(f);
    return true;
}

void game_tests_window(Editor* ed, double now) {
    if (!G.show) return;
    igSetNextWindowSize((ImVec2){ 560, 420 }, ImGuiCond_FirstUseEver);
    if (!igBegin(TR("Game Tests"), &G.show, 0)) {
        igEnd();
        return;
    }
    static char filter[64];
    igSetNextItemWidth(220.0f);
    igInputTextWithHint("##gt_filter", TR("Filter by name"), filter, sizeof filter, 0, NULL, NULL);
    igSameLine(0, 8);
    igBeginDisabled(G.running);
    if (igButton(TR("Run Tests"), (ImVec2){ 0, 0 }) && !game_tests_start(ed, filter, now))
        editor_status(ed, now, "%s", TR("Game Tests: no test found (a class with an Event Run Test)."));
    igEndDisabled();
    if (G.running) igSameLine(0, 8), igTextColored(THV(TK_ACCENT), TR("Running %u of %u..."), G.cur + 1, G.n);
    else if (G.done && G.n) igSameLine(0, 8), igTextColored(G.failed ? THV(TK_ERROR) : THV(TK_GREEN), TR("%u passed, %u failed"), G.passed, G.failed);
    igSeparator();
    if (!G.n) igTextWrapped("%s", TR("A game test is a Blueprint or script class with an Event Run Test: its Assert nodes check the game, Finish Test ends it."));
    if (igBeginTable("gt_table", 3, ImGuiTableFlags_RowBg | ImGuiTableFlags_BordersInnerV | ImGuiTableFlags_ScrollY, (ImVec2){ 0, 0 }, 0)) {
        igTableSetupColumn(TR("Test"), ImGuiTableColumnFlags_WidthStretch, 0.4f, 0);
        igTableSetupColumn(TR("Result"), ImGuiTableColumnFlags_WidthFixed, 90.0f, 0);
        igTableSetupColumn(TR("Message"), ImGuiTableColumnFlags_WidthStretch, 0.6f, 0);
        igTableHeadersRow();
        for (uint32_t i = 0; i < G.n; i++) {
            const GameTestResult* r = &G.r[i];
            igTableNextRow(0, 0);
            igTableNextColumn();
            igTextUnformatted(r->name, NULL);
            igTableNextColumn();
            if (r->state == GT_PASSED) igTextColored(THV(TK_GREEN), "%s", TR("Passed"));
            else if (r->state == GT_FAILED) igTextColored(THV(TK_ERROR), "%s", TR("Failed"));
            else if (r->state == GT_RUNNING) igTextColored(THV(TK_ACCENT), "%s", TR("Running"));
            else igTextDisabled("%s", TR("Waiting"));
            igTableNextColumn();
            igTextWrapped("%s", r->msg);
        }
        igEndTable();
    }
    igEnd();
}

// --- the test ---

static bool g_fail;
static char g_stamp[16];
#define GFAIL(...) (printf("[RealEngine] FAIL: game tests: " __VA_ARGS__), printf("\n"), g_fail = true)

static int pin(BpGraph* g, uint32_t id, int out, const char* name) {
    BpNode* n = bp_node(g, id);
    for (int i = 0; n && i < n->npins; i++)
        if (n->pins[i].out == out && !strcmp(n->pins[i].name, name)) return i;
    GFAIL("node %u has no pin %s", id, name);
    return 0;
}
static void link(BpGraph* g, uint32_t a, const char* ap, uint32_t b, const char* bpn) {
    if (!bp_link(g, a, (uint8_t)pin(g, a, 1, ap), b, (uint8_t)pin(g, b, 0, bpn))) GFAIL("link %u.%s -> %u.%s refused", a, ap, b, bpn);
}
static uint32_t node(BpAsset* a, BpGraph* g, uint16_t kind, float x, const char* text) {
    BpNode* n = bp_add_node(a, g, kind, fmodf(x, 6.0f) * 300.0f, floorf(x / 6.0f) * 190.0f, text, NULL);
    if (!n) g_fail = true;
    return n ? n->id : 0;
}
static void lit(BpGraph* g, uint32_t id, const char* name, float x) {
    BpNode* n = bp_node(g, id);
    int p = pin(g, id, 0, name);
    if (n) n->pins[p].lit = (BpValue){ { x, 0, 0, 0 } };
}
static void slit(BpGraph* g, uint32_t id, const char* name, const char* s) {
    BpNode* n = bp_node(g, id);
    int p = pin(g, id, 0, name);
    if (n) snprintf(n->pins[p].slit, sizeof n->pins[p].slit, "%s", s);
}

static BpAsset* test_class(const char* what) {
    char name[64];
    snprintf(name, sizeof name, "GT%s%s", what, g_stamp);
    BpAsset* a = bp_create(BPA_CLASS, "/Content/GameTestsTest", name, "Actor");
    if (!a) return GFAIL("the class %s", name), NULL;
    BpGraph* g = &a->graphs[0];
    while (g->nnodes) bp_remove_node(g, g->nodes[0].id);
    return a;
}
static bool finish_class(BpAsset* a) {
    if (g_fail || !bp_save(a)) return GFAIL("save %s", a->name), false;
    BpAsset* reg = bp_find_hash(a->hash);
    if (reg) a = reg;
    if (!bp_compile(a)) return GFAIL("compile %s: %s", a->name, a->error), false;
    return true;
}

bool game_tests_selftest_setup(Editor* ed) {
    char dir[1024];
    snprintf(dir, sizeof dir, "%s/GameTestsTest", content_root());
    re_remove_tree(dir);
    re_make_dirs(dir);
    snprintf(g_stamp, sizeof g_stamp, "%u", (unsigned)(re_time_seconds() * 1000.0) % 1000000u);
    // 1. passes: 2 + 2 == 4, true, Finish Test (passed)
    BpAsset* a = test_class("Pass");
    if (!a) return false;
    BpGraph* g = &a->graphs[0];
    uint32_t ev = node(a, g, BPK_EVENT_RUN_TEST, 0, NULL), add = node(a, g, BPK_ADD, 6, NULL), eq = node(a, g, BPK_ASSERT_EQUAL, 1, NULL);
    uint32_t tr = node(a, g, BPK_ASSERT_TRUE, 2, NULL), fin = node(a, g, BPK_FINISH_TEST, 3, NULL);
    lit(g, add, "A", 2), lit(g, add, "B", 2), lit(g, eq, "Expected", 4), slit(g, eq, "Message", "two and two");
    lit(g, tr, "Condition", 1), slit(g, tr, "Message", "always true");
    lit(g, fin, "Passed", 1), slit(g, fin, "Message", "all good");
    link(g, ev, "", eq, ""), link(g, add, "", eq, "Actual"), link(g, eq, "", tr, ""), link(g, tr, "", fin, "");
    if (!finish_class(a)) return false;
    // 2. fails an assert and ends with nothing waiting
    a = test_class("Fail");
    if (!a) return false;
    g = &a->graphs[0];
    ev = node(a, g, BPK_EVENT_RUN_TEST, 0, NULL), tr = node(a, g, BPK_ASSERT_TRUE, 1, NULL);
    lit(g, tr, "Condition", 0), slit(g, tr, "Message", "the door should be open");
    link(g, ev, "", tr, "");
    if (!finish_class(a)) return false;
    // 3. waits 100 s with a Time Limit of 0.5 s
    a = test_class("Timeout");
    if (!a) return false;
    int vi = bp_add_var(a, "Time Limit", BPT_FLOAT);
    if (vi >= 0) a->vars[vi].def.v[0] = 0.5f;
    g = &a->graphs[0];
    ev = node(a, g, BPK_EVENT_RUN_TEST, 0, NULL);
    uint32_t dl = node(a, g, BPK_DELAY, 1, NULL);
    fin = node(a, g, BPK_FINISH_TEST, 2, NULL);
    lit(g, dl, "Duration", 100), lit(g, fin, "Passed", 1);
    link(g, ev, "", dl, ""), link(g, dl, "Completed", fin, "");
    if (!finish_class(a)) return false;
    // 4. (2026-11-26, regression) a script's event RunTest() is a game test too (script_lower.c: EV_RUN_TEST; it was a
    // Custom Event, and the class no test): Rivora Script, Assert True and Finish Test from the code
    {
        char cls[64], path[1200], vpath[256];
        snprintf(cls, sizeof cls, "GTScriptPass%s", g_stamp);
        snprintf(path, sizeof path, "%s/%s.rvs", dir, cls);
        snprintf(vpath, sizeof vpath, "/Content/GameTestsTest/%s.rvs", cls);
        FILE* sf = re_fopen(path, "wb");
        if (!sf) return GFAIL("write %s", path), false;
        fprintf(sf, "class %s extends Actor\n    event RunTest()\n        AssertTrue(2 + 2 == 4, \"from a script\")\n"
                    "        FinishTest(true, \"all good\")\n", cls);
        fclose(sf);
        if (!script_load(vpath)) return GFAIL("the script %s", vpath), false;
    }
    uint32_t n = game_tests_start(ed, g_stamp, 0.0);
    if (n != 4) GFAIL("%u tests found (4: 3 Blueprints and a script)", n);
    return !g_fail;
}

bool game_tests_selftest_check(Editor* ed) {
    bool ok = !g_fail;
    uint32_t p = 0, f = 0;
    if (!game_tests_done(&p, &f)) ok = false, printf("[RealEngine] FAIL: game tests: the run didn't finish (%u of %u)\n", G.cur, G.n);
    for (uint32_t i = 0; i < G.n; i++) {
        const GameTestResult* r = &G.r[i];
        bool want_pass = strstr(r->name, "Pass") != NULL;
        const char* want_msg = strstr(r->name, "Fail") ? "door" : strstr(r->name, "Timeout") ? "timed out" : "all good";
        bool good = (r->state == GT_PASSED) == want_pass && (r->state == GT_PASSED || r->state == GT_FAILED) && strstr(r->msg, want_msg);
        printf("[RealEngine] game tests: %-24s %s, %u asserts, \"%s\" %s\n", r->name, r->state == GT_PASSED ? "passed" : "failed", r->asserts, r->msg, good ? "ok" : "FAIL");
        if (!good) ok = false;
    }
    if (p != 2 || f != 2) ok = false, printf("[RealEngine] FAIL: game tests: %u passed, %u failed (2 and 2: a script's RunTest among the passed)\n", p, f);
    char path[1024];
    snprintf(path, sizeof path, "%s/GameTestsTest/report.xml", content_root());
    FILE* x = game_tests_write_junit(path) ? re_fopen(path, "rb") : NULL;
    char buf[2048] = "";
    if (x) buf[fread(buf, 1, sizeof buf - 1, x)] = 0, fclose(x);
    if (!strstr(buf, "failures=\"2\"") || !strstr(buf, "the door should be open")) ok = false, printf("[RealEngine] FAIL: game tests: the JUnit report\n");
    if (ed->playing) editor_stop(ed, 0.0);
    char dir[1024];
    snprintf(dir, sizeof dir, "%s/GameTestsTest", content_root());
    re_remove_tree(dir);
    printf("[RealEngine] game tests test: %s\n", ok ? "OK" : "FAIL");
    return ok;
}
