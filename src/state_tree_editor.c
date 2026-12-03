// (2026-11-26, Q24.1) The State Tree editor (state_tree.h; notas-dev/ia.md "State Tree"), laid out like Unreal's: the
// states' hierarchy on the left (while playing, the debugged pawn's active states lit), the parameters and the global
// evaluators under it; the selected state's details on the right (its selection, utility, enter conditions, tasks and
// transitions). Save: Ctrl+S. Content Browser > Add > Artificial Intelligence > State Tree.
#include "state_tree_editor.h"

#include <stdio.h>
#include <string.h>

#define CIMGUI_DEFINE_ENUMS_AND_STRUCTS
#include <cimgui.h>

#include "ai.h"
#include "components.h"
#include "editor.h"
#include "editor_docs.h"
#include "content.h"
#include "i18n.h"
#include "state_tree.h"
#include "eqs.h"
#include "theme.h"
#include "ui_icons.h"
#include "ui_tips.h"

static const char* const k_task_names[STT_COUNT] = { N_("None"), N_("Patrol"), N_("Move To Target"), N_("Move To Last Seen"), N_("Move To Noise"),
                                                    N_("Move Home"), N_("Wait"), N_("Look Around"), N_("Face Target"), N_("Stop Movement"),
                                                    N_("Set Parameter"), N_("Blueprint Event"), N_("Set Speed"), N_("Move To Query Result") };
static const char* const k_cond_names[STC_COUNT] = { N_("None"), N_("Sees Target"), N_("Has Target"), N_("Heard Noise"), N_("Target Within"),
                                                    N_("Target Lost For"), N_("Time In State"), N_("Parameter Greater"), N_("Parameter Less"),
                                                    N_("Parameter True"), N_("Tasks Done"), N_("Observed") };
static const char* const k_trig_names[STR_COUNT] = { N_("On State Completed"), N_("On State Succeeded"), N_("On State Failed"), N_("On Tick"),
                                                    N_("On Event"), N_("After Time") };
static const char* const k_sel_names[2] = { N_("Try Children In Order"), N_("Utility (Best Score)") };
static const char* const k_curve_names[5] = { N_("Linear"), N_("Inverse"), N_("Step"), N_("Smooth"), N_("Bell") };

static struct {
    StateTree* t;
    int sel;
    bool unsaved, open;
    char status[96];
    Entity debug; // (playing: whose active states are lit; none: the first pawn running this tree)
} E;

void state_tree_editor_open(const char* vpath) {
    StateTree* t = state_tree_load(vpath);
    if (!t) return;
    E.t = t, E.sel = 0, E.unsaved = false, E.open = true, E.status[0] = 0, E.debug = ENTITY_NONE;
}

static bool combo(const char* id, int* v, const char* const* names, int n) {
    const char* lab[24];
    for (int i = 0; i < n && i < 24; i++) lab[i] = TR(names[i]);
    return igCombo_Str_arr(id, v, lab, n, -1);
}
static bool param_combo(const char* id, char* name) { // a parameter by name ("": none)
    bool ch = false;
    if (igBeginCombo(id, name[0] ? name : TR("None"), 0)) {
        if (igSelectable_Bool(TR("None"), !name[0], 0, (ImVec2){ 0, 0 })) name[0] = 0, ch = true;
        for (uint32_t i = 0; i < E.t->nparams; i++)
            if (igSelectable_Bool(E.t->params[i].name, !strcmp(name, E.t->params[i].name), 0, (ImVec2){ 0, 0 }))
                snprintf(name, ST_NAME, "%s", E.t->params[i].name), ch = true;
        igEndCombo();
    }
    return ch;
}
static bool needs_param(uint8_t kind) { return kind == STC_PARAM_GREATER || kind == STC_PARAM_LESS || kind == STC_PARAM_TRUE; }
static bool needs_value(uint8_t kind) { return kind == STC_OBSERVED || kind == STC_TARGET_NEAR || kind == STC_LOST_FOR || kind == STC_TIME_IN_STATE || kind == STC_PARAM_GREATER || kind == STC_PARAM_LESS; }

// A list of conditions; true: changed
static bool conditions(StCond* c, uint8_t* n) {
    bool ch = false;
    for (int i = 0; i < *n; i++) {
        igPushID_Int(i);
        int k = c[i].kind;
        igSetNextItemWidth(igGetFontSize() * 9.0f);
        if (combo(TR("Condition"), &k, k_cond_names, STC_COUNT)) c[i].kind = (uint8_t)k, ch = true;
        igSameLine(0, 6);
        bool inv = c[i].invert != 0;
        if (igCheckbox(TR("Invert"), &inv)) c[i].invert = inv, ch = true;
        igSameLine(0, 6);
        if (igSmallButton("x##delcond")) { // tips: none (removes this condition: the row's x)
            memmove(&c[i], &c[i + 1], sizeof *c * (size_t)(*n - i - 1));
            (*n)--, ch = true;
            igPopID();
            break;
        }
        if (needs_value(c[i].kind)) ch |= igDragFloat(TR("Value"), &c[i].value, 1.0f, -1e6f, 1e6f, "%.2f", 0);
        if (needs_param(c[i].kind)) ch |= param_combo(TR("Parameter"), c[i].pname);
        igPopID();
    }
    if (*n < ST_MAX_CONDS && igSmallButton(TR("Add Condition"))) memset(&c[*n], 0, sizeof *c), c[*n].kind = STC_SEES_TARGET, (*n)++, ch = true;
    return ch;
}

static const char* state_label(int16_t to) {
    if (to == ST_GOTO_NEXT) return TR("Next State");
    if (to == ST_GOTO_ROOT) return TR("Tree Start");
    if (to == ST_GOTO_PARENT) return TR("Parent State");
    return to >= 0 && to < (int16_t)E.t->nstates ? E.t->states[to].name : "-";
}

static bool details(StState* s) {
    bool ch = false;
    igPushItemWidth(-igGetFontSize() * 8.0f);
    ch |= igInputText(TR("State Name"), s->name, ST_NAME, 0, NULL, NULL);
    bool en = s->enabled != 0;
    if (igCheckbox(TR("Enabled"), &en)) s->enabled = en, ch = true;
    if (s->first_child >= 0) {
        int m = s->select;
        if (combo(TR("Selection"), &m, k_sel_names, 2)) s->select = (uint8_t)m, ch = true;
    }
    if (s->parent >= 0 && E.t->states[s->parent].select == ST_SELECT_UTILITY) {
        igSeparatorText(TR("Utility"));
        ch |= igDragFloat(TR("Utility Weight"), &s->util_weight, 0.01f, 0.0f, 100.0f, "%.2f", 0);
        ch |= param_combo(TR("Utility Parameter"), s->util_pname);
        ch |= igDragFloat(TR("Utility Low"), &s->util_lo, 1.0f, -1e6f, 1e6f, "%.1f", 0);
        ch |= igDragFloat(TR("Utility High"), &s->util_hi, 1.0f, -1e6f, 1e6f, "%.1f", 0);
        int cv = s->util_curve < 5 ? s->util_curve : 0;
        if (combo(TR("Utility Curve"), &cv, k_curve_names, 5)) s->util_curve = (uint8_t)cv, ch = true;
    }
    igSeparatorText(TR("Enter Conditions"));
    ch |= conditions(s->enter, &s->nenter);
    igSeparatorText(TR("Tasks"));
    for (int i = 0; i < s->ntasks; i++) {
        StTask* q = &s->tasks[i];
        igPushID_Int(100 + i);
        int k = q->kind;
        igSetNextItemWidth(igGetFontSize() * 10.0f);
        if (combo(TR("Task"), &k, k_task_names, STT_COUNT)) q->kind = (uint8_t)k, ch = true;
        igSameLine(0, 6);
        if (igSmallButton("x##deltask")) { // tips: none (removes this task: the row's x)
            memmove(q, q + 1, sizeof *q * (size_t)(s->ntasks - i - 1));
            s->ntasks--, ch = true;
            igPopID();
            break;
        }
        if (q->kind != STT_STOP && q->kind != STT_EVENT && q->kind != STT_MOVE_HOME) ch |= igDragFloat(TR("Value"), &q->value, 0.05f, 0.0f, 1e5f, "%.2f", 0);
        if (q->kind == STT_WAIT) ch |= igDragFloat(TR("Random Deviation"), &q->value2, 0.05f, 0.0f, 1e4f, "%.2f s", 0);
        if (q->kind == STT_SET_PARAM) ch |= param_combo(TR("Parameter"), q->pname);
        if (q->kind == STT_EVENT) ch |= igInputText(TR("Event Name"), q->pname, ST_NAME, 0, NULL, NULL);
        if (q->kind == STT_MOVE_TO_QUERY && igBeginCombo(TR("Query Template"), q->pname[0] ? q->pname : "-", 0)) { // (Q24.2) an EQS query
            for (uint32_t e = 0; e < eqs_count(); e++)
                if (igSelectable_Bool(eqs_at(e)->name, !strcmp(q->pname, eqs_at(e)->name), 0, (ImVec2){ 0, 0 })) // tips: none (an EQS query: its name)
                    snprintf(q->pname, ST_NAME, "%s", eqs_at(e)->name), ch = true;
            igEndCombo();
        }
        igPopID();
    }
    if (s->ntasks < ST_MAX_TASKS && igSmallButton(TR("Add Task"))) memset(&s->tasks[s->ntasks], 0, sizeof s->tasks[0]), s->tasks[s->ntasks].kind = STT_WAIT, s->tasks[s->ntasks].value = 1.0f, s->ntasks++, ch = true;
    igSeparatorText(TR("Transitions"));
    for (int i = 0; i < s->ntrans; i++) {
        StTrans* r = &s->trans[i];
        igPushID_Int(200 + i);
        int tg = r->trigger;
        igSetNextItemWidth(igGetFontSize() * 10.0f);
        if (combo(TR("Trigger"), &tg, k_trig_names, STR_COUNT)) r->trigger = (uint8_t)tg, ch = true;
        igSameLine(0, 6);
        if (igSmallButton("x##deltrans")) { // tips: none (removes this transition: the row's x)
            memmove(r, r + 1, sizeof *r * (size_t)(s->ntrans - i - 1));
            s->ntrans--, ch = true;
            igPopID();
            break;
        }
        if (igBeginCombo(TR("Go To"), state_label(r->to), 0)) {
            static const int16_t special[3] = { ST_GOTO_NEXT, ST_GOTO_PARENT, ST_GOTO_ROOT };
            for (int k = 0; k < 3; k++)
                if (igSelectable_Bool(state_label(special[k]), r->to == special[k], 0, (ImVec2){ 0, 0 })) r->to = special[k], ch = true;
            for (uint32_t k = 0; k < E.t->nstates; k++) {
                igPushID_Int((int)k);
                if (igSelectable_Bool(E.t->states[k].name, r->to == (int16_t)k, 0, (ImVec2){ 0, 0 })) r->to = (int16_t)k, ch = true;
                igPopID();
            }
            igEndCombo();
        }
        if (r->trigger == STR_ON_TIME) ch |= igDragFloat(TR("Delay"), &r->delay, 0.05f, 0.0f, 1e4f, "%.2f s", 0);
        if (r->trigger == STR_ON_EVENT) ch |= igInputText(TR("Event Tag"), r->event, ST_NAME, 0, NULL, NULL);
        igIndent(igGetFontSize());
        ch |= conditions(r->cond, &r->ncond);
        igUnindent(igGetFontSize());
        igPopID();
    }
    if (s->ntrans < ST_MAX_TRANS && igSmallButton(TR("Add Transition"))) {
        memset(&s->trans[s->ntrans], 0, sizeof s->trans[0]);
        s->trans[s->ntrans].trigger = STR_ON_COMPLETED, s->trans[s->ntrans].to = ST_GOTO_ROOT, s->ntrans++, ch = true;
    }
    igPopItemWidth();
    return ch;
}

static bool in_path(const int16_t* path, int n, int i) {
    for (int k = 0; k < n; k++)
        if (path[k] == i) return true;
    return false;
}
static void hierarchy(int16_t first, int depth, const int16_t* active, int nactive) {
    for (int16_t i = first; i >= 0; i = E.t->states[i].next_sibling) {
        const StState* s = &E.t->states[i];
        bool lit = in_path(active, nactive, i);
        igPushID_Int(i);
        igIndent((float)depth * igGetFontSize());
        if (lit) igPushStyleColor_U32(ImGuiCol_Text, TH(TK_OK));
        char lab[80];
        snprintf(lab, sizeof lab, "%s%s%s%s", lit ? "\xe2\x97\x8f " : "", s->name, s->enabled ? "" : " ", s->enabled ? "" : TR("(off)"));
        if (igSelectable_Bool(lab, E.sel == i, 0, (ImVec2){ 0, 0 })) E.sel = i; // tips: none (a state of the tree: its name)
        if (lit) igPopStyleColor(1);
        igUnindent((float)depth * igGetFontSize());
        igPopID();
        if (s->first_child >= 0) hierarchy(s->first_child, depth + 1, active, nactive);
    }
}

// The states' indices after one is removed (its children go with it)
static void remove_state(int idx) {
    StateTree* t = E.t;
    bool gone[ST_MAX_STATES] = { 0 };
    gone[idx] = true;
    for (uint32_t i = (uint32_t)idx + 1; i < t->nstates; i++) gone[i] = t->states[i].parent >= 0 && gone[t->states[i].parent];
    int16_t map[ST_MAX_STATES];
    uint32_t n = 0;
    for (uint32_t i = 0; i < t->nstates; i++) map[i] = gone[i] ? -1 : (int16_t)n++;
    uint32_t w = 0;
    for (uint32_t i = 0; i < t->nstates; i++) {
        if (gone[i]) continue;
        StState s = t->states[i];
        s.parent = s.parent >= 0 ? map[s.parent] : -1;
        for (uint32_t k = 0; k < s.ntrans; k++)
            if (s.trans[k].to >= 0) s.trans[k].to = map[s.trans[k].to] >= 0 ? map[s.trans[k].to] : ST_GOTO_ROOT;
        t->states[w++] = s;
    }
    t->nstates = w;
}

void state_tree_editor_draw(Editor* ed) {
    if (!E.open || !E.t) return;
    StateTree* t = E.t;
    char title[160];
    snprintf(title, sizeof title, "%s%s - %s###st_editor", t->name, E.unsaved ? "*" : "", TR("State Tree"));
    igSetNextWindowSize((ImVec2){ igGetFontSize() * 52.0f, igGetFontSize() * 36.0f }, ImGuiCond_FirstUseEver);
    bool open = true, ch = false;
    if (igBegin(title, &open, 0)) {
        if (igButton(TR("Save"), (ImVec2){ 0, 0 }) || (igIsWindowFocused(ImGuiFocusedFlags_RootAndChildWindows) && igGetIO_Nil()->KeyCtrl && igIsKeyPressed_Bool(ImGuiKey_S, false))) {
            state_tree_resolve(t);
            bool ok = state_tree_save(t);
            snprintf(E.status, sizeof E.status, "%s", ok ? TR("Saved.") : TR("Could not save."));
            if (ok) E.unsaved = false;
        }
        igSameLine(0, 8);
        if (igButton(TR("Add State"), (ImVec2){ 0, 0 }) && state_tree_add_state(t, "State", -1)) E.sel = (int)t->nstates - 1, ch = true;
        igSameLine(0, 8);
        if (igButton(TR("Add Child State"), (ImVec2){ 0, 0 }) && E.sel >= 0 && E.sel < (int)t->nstates) {
            // (a child goes after its parent's last descendant: the file's order is the children's)
            StState* c = state_tree_add_state(t, "State", -1);
            if (c) {
                c->parent = (int16_t)E.sel;
                StState tmp = *c;
                int at = E.sel + 1;
                while (at < (int)t->nstates - 1) {
                    int p = t->states[at].parent;
                    bool under = false;
                    while (p >= 0) under |= p == E.sel, p = t->states[p].parent;
                    if (!under) break;
                    at++;
                }
                for (int i = (int)t->nstates - 1; i > at; i--) t->states[i] = t->states[i - 1];
                t->states[at] = tmp;
                for (uint32_t i = 0; i < t->nstates; i++) { // (the indices after it moved one down)
                    if (i != (uint32_t)at && t->states[i].parent >= at) t->states[i].parent++;
                    for (uint32_t k = 0; k < t->states[i].ntrans; k++)
                        if (t->states[i].trans[k].to >= at) t->states[i].trans[k].to++;
                }
                E.sel = at, ch = true;
            }
        }
        igSameLine(0, 8);
        if (igButton(TR("Delete State"), (ImVec2){ 0, 0 }) && E.sel >= 0 && E.sel < (int)t->nstates && t->nstates > 1) remove_state(E.sel), E.sel = 0, ch = true;
        int16_t active[ST_MAX_DEPTH];
        int nactive = 0;
        if (ed && ed->playing) { // the pawn debugged: its active states lit
            const StateTree* rt = NULL;
            if (!E.debug || !ecs_alive(&ed->world, E.debug)) {
                E.debug = ENTITY_NONE;
                for (uint32_t ai = 0; ai < ed->world.archetype_count && !E.debug; ai++) {
                    const EcsArchetype* a = &ed->world.archetypes[ai];
                    if (!(a->mask & COMP_BIT(COMP_AI_AGENT))) continue;
                    const CAIAgent* c = ecs_arch_column(a, COMP_AI_AGENT);
                    const Entity* es = ecs_arch_entities(a);
                    for (uint32_t r = 0; r < a->count && !E.debug; r++)
                        if (c[r].mode == AI_MODE_STATE_TREE && c[r].asset == t->hash) E.debug = es[r];
                }
            }
            nactive = E.debug ? state_tree_active_path(E.debug, &rt, active, ST_MAX_DEPTH) : 0;
            if (rt != t) nactive = 0;
            igSameLine(0, 16);
            const CName* nm = E.debug ? ecs_get(&ed->world, E.debug, COMP_NAME) : NULL;
            igTextDisabled("%s: %s", TR("Debug Actor"), nm ? nm->text : TR("None"));
        }
        if (E.status[0]) igSameLine(0, 10), igTextDisabled("%s", E.status);
        igSeparator();
        ImVec2 avail = igGetContentRegionAvail();
        float left = avail.x * 0.38f;
        igBeginChild_Str("st_left", (ImVec2){ left, avail.y }, ImGuiChildFlags_Borders, 0);
        igSeparatorText(TR("States"));
        if (t->first_top >= 0) hierarchy(t->first_top, 0, active, nactive);
        igSeparatorText(TR("Parameters"));
        for (uint32_t i = 0; i < t->nparams; i++) {
            igPushID_Int((int)i);
            igSetNextItemWidth(igGetContentRegionAvail().x * 0.5f);
            ch |= igInputText("##pname", t->params[i].name, ST_NAME, 0, NULL, NULL); // tips: none (the parameter's name: the Parameters list's)
            igSameLine(0, 4);
            igSetNextItemWidth(-1);
            ch |= igDragFloat("##pval", &t->params[i].v[0], 0.1f, -1e6f, 1e6f, "%.2f", 0); // tips: none (its starting value)
            igPopID();
        }
        if (t->nparams < ST_MAX_PARAMS && igSmallButton(TR("Add Parameter"))) state_tree_param(t, "Param", true), ch = true;
        igSeparatorText(TR("Evaluators"));
        bool ev_t = (t->evaluators & ST_EVAL_TARGET) != 0, ev_h = (t->evaluators & ST_EVAL_HEALTH) != 0;
        if (igCheckbox(TR("Target Evaluator"), &ev_t)) t->evaluators = ev_t ? t->evaluators | ST_EVAL_TARGET : t->evaluators & ~ST_EVAL_TARGET, ch = true;
        if (igCheckbox(TR("Health Evaluator"), &ev_h)) t->evaluators = ev_h ? t->evaluators | ST_EVAL_HEALTH : t->evaluators & ~ST_EVAL_HEALTH, ch = true;
        igEndChild();
        igSameLine(0, 4);
        igBeginChild_Str("st_right", (ImVec2){ 0, avail.y }, ImGuiChildFlags_Borders, 0);
        if (E.sel >= 0 && E.sel < (int)t->nstates) ch |= details(&t->states[E.sel]);
        igEndChild();
    }
    igEnd();
    if (ch) E.unsaved = true, state_tree_resolve(t);
    if (!open) E.open = false;
}

bool state_tree_editor_add_menu(const char* folder_vpath) {
    bool ok = !strncmp(folder_vpath, "/Content", 8), made = false;
    if (!ui_begin_menu(ICON_GRAPH, TR("Artificial Intelligence"), ok)) return false; // (the same menu as the Behavior Tree's: items appended)
    if (ui_menu_item(ICON_GRAPH, TR("State Tree"), NULL, false, true)) {
        char vp[512];
        if (content_add_named(ASSET_STATE_TREE, folder_vpath, "ST_New", vp, sizeof vp))
            state_tree_editor_open(vp), made = true;
    }
    igEndMenu();
    return made;
}

int state_tree_editor_docs(int op, struct Editor* ed, char* names, size_t cap) {
    (void)ed;
    if (!E.open || !E.t) return 0;
    if (!editor_docs_matches(E.t->path)) return 0;
    if (op == DOCS_OPEN) return 1;
    if (op == DOCS_CLOSE) return E.open = false, E.unsaved = false, 1;
    if (!E.unsaved) return 0;
    if (op == DOCS_UNSAVED) return editor_docs_add_name(names, cap, E.t->name), 1;
    bool ok = state_tree_save(E.t);
    if (ok) E.unsaved = false;
    return !ok;
}
