// (2026-11-26, Q24.2) The EQS editor (eqs.h; notas-dev/ia.md "EQS"): one window like Unreal's Environment Query
// asset: the generator (its kind, its context, its sizes) and the tests, each a filter and / or a score. While playing
// the AI Debug key (') draws the queries' points. Save: Ctrl+S. Content Browser > Add > Artificial Intelligence > EQS Query.
#include "eqs_editor.h"

#include <stdio.h>
#include <string.h>

#define CIMGUI_DEFINE_ENUMS_AND_STRUCTS
#include <cimgui.h>

#include "editor_docs.h"
#include "content.h"
#include "eqs.h"
#include "i18n.h"
#include "ui_icons.h"
#include "ui_tips.h"

static const char* const k_gen_names[EQG_COUNT] = { N_("Grid"), N_("Ring"), N_("Points on the NavMesh"), N_("Actors of Class or Tag") };
static const char* const k_ctx_names[EQC_COUNT] = { N_("Querier"), N_("Target"), N_("Actors with the Tag") };
static const char* const k_test_names[EQT_COUNT] = { N_("Distance"), N_("Angle"), N_("Line of Sight"), N_("Path Length"), N_("Has Tag") };
static const char* const k_purpose_names[3] = { N_("Filter and Score"), N_("Filter Only"), N_("Score Only") };
static const char* const k_result_names[2] = { N_("Single Best Item"), N_("Random Best 25%") };

static struct {
    EqsQuery* q;
    bool open, unsaved;
    char status[96];
} E;

void eqs_editor_open(const char* vpath) {
    EqsQuery* q = eqs_load(vpath);
    if (!q) return;
    E.q = q, E.open = true, E.unsaved = false, E.status[0] = 0;
}

static bool combo(const char* id, uint8_t* v, const char* const* names, int n) {
    const char* lab[8];
    for (int i = 0; i < n && i < 8; i++) lab[i] = TR(names[i]);
    int k = *v < n ? *v : 0;
    if (!igCombo_Str_arr(id, &k, lab, n, -1)) return false;
    *v = (uint8_t)k;
    return true;
}

static bool test_row(EqsTest* t) {
    bool ch = false;
    ch |= combo(TR("Test"), &t->kind, k_test_names, EQT_COUNT);
    ch |= combo(TR("Test Purpose"), &t->purpose, k_purpose_names, 3);
    if (t->kind != EQT_TAG) ch |= combo(TR("Context"), &t->context, k_ctx_names, EQC_COUNT);
    if (t->kind == EQT_TAG || t->context == EQC_TAGGED) ch |= igInputText(TR("Tag"), t->tag, EQS_NAME, 0, NULL, NULL);
    if (t->kind == EQT_TRACE && t->purpose != EQP_SCORE) {
        bool vis = t->want_visible != 0;
        if (igCheckbox(TR("Keep Visible Items"), &vis)) t->want_visible = vis, ch = true;
    }
    if (t->kind != EQT_TRACE && t->kind != EQT_TAG && t->purpose != EQP_SCORE) {
        ch |= igDragFloat(TR("Filter Min"), &t->min, 1.0f, -1e6f, 1e6f, "%.0f", 0);
        ch |= igDragFloat(TR("Filter Max"), &t->max, 1.0f, -1e6f, 1e6f, "%.0f", 0);
    }
    if (t->purpose != EQP_FILTER) {
        bool pg = t->prefer_greater != 0;
        if (igCheckbox(TR("Prefer Greater"), &pg)) t->prefer_greater = pg, ch = true;
        ch |= igDragFloat(TR("Scoring Factor"), &t->weight, 0.01f, 0.0f, 100.0f, "%.2f", 0);
    }
    return ch;
}

void eqs_editor_draw(void) {
    if (!E.open || !E.q) return;
    EqsQuery* q = E.q;
    char title[160];
    snprintf(title, sizeof title, "%s%s - %s###eqs_editor", q->name, E.unsaved ? "*" : "", TR("EQS Query"));
    igSetNextWindowSize((ImVec2){ igGetFontSize() * 30.0f, igGetFontSize() * 34.0f }, ImGuiCond_FirstUseEver);
    bool open = true, ch = false;
    if (igBegin(title, &open, 0)) {
        if (igButton(TR("Save"), (ImVec2){ 0, 0 }) || (igIsWindowFocused(ImGuiFocusedFlags_RootAndChildWindows) && igGetIO_Nil()->KeyCtrl && igIsKeyPressed_Bool(ImGuiKey_S, false))) {
            bool ok = eqs_save(q);
            snprintf(E.status, sizeof E.status, "%s", ok ? TR("Saved.") : TR("Could not save."));
            if (ok) E.unsaved = false;
        }
        if (E.status[0]) igSameLine(0, 10), igTextDisabled("%s", E.status);
        igPushItemWidth(-igGetFontSize() * 10.0f);
        igSeparatorText(TR("Generator"));
        ch |= combo(TR("Generator Type"), &q->generator, k_gen_names, EQG_COUNT);
        uint8_t gc = q->gen_context;
        if (combo(TR("Generate Around"), &gc, k_ctx_names, 2)) q->gen_context = gc, ch = true;
        if (q->generator == EQG_GRID) {
            ch |= igDragFloat(TR("Grid Half Size"), &q->radius, 5.0f, 50.0f, 1e5f, "%.0f cm", 0);
            ch |= igDragFloat(TR("Space Between"), &q->spacing, 1.0f, 20.0f, 5000.0f, "%.0f cm", 0);
        } else if (q->generator == EQG_RING) {
            ch |= igDragFloat(TR("Outer Radius"), &q->radius, 5.0f, 50.0f, 1e5f, "%.0f cm", 0);
            ch |= igDragFloat(TR("Inner Radius"), &q->inner, 5.0f, 0.0f, 1e5f, "%.0f cm", 0);
            int rg = (int)q->rings, pr = (int)q->per_ring;
            if (igDragInt(TR("Number of Rings"), &rg, 0.1f, 1, 32, "%d", 0)) q->rings = (uint32_t)rg, ch = true;
            if (igDragInt(TR("Points per Ring"), &pr, 0.2f, 3, 256, "%d", 0)) q->per_ring = (uint32_t)pr, ch = true;
        } else if (q->generator == EQG_NAV_POINTS) {
            ch |= igDragFloat(TR("Search Radius"), &q->radius, 5.0f, 50.0f, 1e5f, "%.0f cm", 0);
            ch |= igDragFloat(TR("Number of Points"), &q->spacing, 1.0f, 1.0f, (float)EQS_MAX_ITEMS, "%.0f", 0);
        } else {
            ch |= igInputText(TR("Class or Tag"), q->gen_tag, EQS_NAME, 0, NULL, NULL);
            ch |= igDragFloat(TR("Search Radius"), &q->radius, 5.0f, 0.0f, 1e6f, "%.0f cm", 0);
        }
        if (q->generator == EQG_GRID || q->generator == EQG_RING) {
            bool pj = q->project != 0;
            if (igCheckbox(TR("Project onto NavMesh"), &pj)) q->project = pj, ch = true;
        }
        ch |= combo(TR("Run Mode"), &q->result, k_result_names, 2);
        igSeparatorText(TR("Tests"));
        for (uint32_t i = 0; i < q->ntests; i++) {
            igPushID_Int((int)i);
            char head[64];
            snprintf(head, sizeof head, "%u. %s###t", i + 1, TR(k_test_names[q->tests[i].kind < EQT_COUNT ? q->tests[i].kind : 0]));
            bool keep = true;
            if (igCollapsingHeader_BoolPtr(head, &keep, ImGuiTreeNodeFlags_DefaultOpen)) ch |= test_row(&q->tests[i]); // tips: none (a test of the query: its kind)
            if (!keep) {
                memmove(&q->tests[i], &q->tests[i + 1], sizeof q->tests[0] * (q->ntests - i - 1));
                q->ntests--, ch = true;
                igPopID();
                break;
            }
            igPopID();
        }
        if (q->ntests < EQS_MAX_TESTS && igButton(TR("Add Test"), (ImVec2){ 0, 0 })) {
            q->tests[q->ntests] = (EqsTest){ EQT_DISTANCE, EQP_SCORE, EQC_QUERIER, 0, 0, { 0 }, 0, 0, 1.0f, "" };
            q->ntests++, ch = true;
        }
        igPopItemWidth();
        igSeparator();
        const EqsStats* s = eqs_stats();
        igTextDisabled(TR("Queries run: %u, the last %u items in %.3f ms on a worker"), s->queries, s->items, s->worker_ms);
    }
    igEnd();
    if (ch) E.unsaved = true;
    if (!open) E.open = false;
}

bool eqs_editor_add_menu(const char* folder_vpath) {
    bool ok = !strncmp(folder_vpath, "/Content", 8), made = false;
    if (!ui_begin_menu(ICON_GRAPH, TR("Artificial Intelligence"), ok)) return false; // (the same menu: items appended)
    if (ui_menu_item(ICON_SEARCH, TR("EQS Query"), NULL, false, true)) {
        char vp[512];
        if (content_add_named(ASSET_EQS_QUERY, folder_vpath, "EQS_New", vp, sizeof vp))
            eqs_editor_open(vp), made = true;
    }
    igEndMenu();
    return made;
}

int eqs_editor_docs(int op, struct Editor* ed, char* names, size_t cap) {
    (void)ed;
    if (!E.open || !E.q) return 0;
    if (!editor_docs_matches(E.q->path)) return 0;
    if (op == DOCS_OPEN) return 1;
    if (op == DOCS_CLOSE) return E.open = false, E.unsaved = false, 1;
    if (!E.unsaved) return 0;
    if (op == DOCS_UNSAVED) return editor_docs_add_name(names, cap, E.q->name), 1;
    bool ok = eqs_save(E.q);
    if (ok) E.unsaved = false;
    return !ok;
}
