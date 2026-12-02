// (2026-11-26, Q24.7) The Visual Logger's window (ai_vlog.h): Record, Clear, Save, Open, the timeline, the agents, the
// entries; the frame it shows is drawn in the viewport (editor_viewport.c draw_vlog)
#include "ai_vlog.h"

#include <stdlib.h>
#include <string.h>

#include "components.h"
#include "i18n.h"
#include "platform.h"
#include "theme.h"
#include "ui_tips.h"

#define CIMGUI_DEFINE_ENUMS_AND_STRUCTS
#include <cimgui.h>

static struct {
    bool open;
    int64_t frame_shown;
    Entity only;
    char note[200];
} L = { .frame_shown = -1 };

int64_t vlog_shown_frame(Entity* only_owner) {
    if (only_owner) *only_owner = L.only;
    return L.open ? L.frame_shown : -1;
}
void vlog_window_open(bool open) { L.open = open; }
bool vlog_window_is_open(void) { return L.open; }

static const char* cat_name(int c) {
    static const char* const N[VLOG_CAT_COUNT] = { "Behavior Tree", "Brain", "Perception", "Movement" };
    return c >= 0 && c < VLOG_CAT_COUNT ? N[c] : "";
}
void vlog_window_draw(struct World* w) {
    if (!L.open) return;
    char title[96];
    snprintf(title, sizeof title, "%s###vlog", TR("Visual Logger"));
    igSetNextWindowSize((ImVec2){ igGetFontSize() * 46.0f, igGetFontSize() * 28.0f }, ImGuiCond_FirstUseEver);
    if (!igBegin(title, &L.open, ImGuiWindowFlags_NoCollapse)) {
        igEnd();
        return;
    }
    bool rec = g_vlog_on;
    if (igCheckbox(TR("Record Decisions"), &rec)) vlog_set_recording(rec);
    ui_tip_last_item("Record Decisions");
    igSameLine(0, 10);
    if (igButton(TR("Clear"), (ImVec2){ 0, 0 })) vlog_clear();
    igSameLine(0, 6);
    if (igButton(TR("Save..."), (ImVec2){ 0, 0 })) {
        char p[512] = "ai.rvlog";
        if (platform_file_dialog_ext(NULL, true, TR("Save the Visual Log"), "rvlog", p, sizeof p))
            snprintf(L.note, sizeof L.note, vlog_save(p, w) ? TR("Saved %u entries.") : TR("Could not save."), vlog_count());
    }
    igSameLine(0, 6);
    if (igButton(TR("Open..."), (ImVec2){ 0, 0 })) {
        char p[512] = "";
        if (platform_file_dialog_ext(NULL, false, TR("Open a Visual Log"), "rvlog", p, sizeof p))
            snprintf(L.note, sizeof L.note, vlog_load(p) ? TR("Opened %u entries.") : TR("Could not open it."), vlog_count());
    }
    igSameLine(0, 10);
    igTextDisabled(TR("%u entries, logging %.3f ms"), vlog_count(), vlog_cost_ms());
    if (L.note[0]) igTextDisabled("%s", L.note);
    uint32_t first = 0, last = 0, nf = vlog_frames(&first, &last);
    if (!nf) {
        igTextWrapped("%s", TR("Nothing recorded yet: turn Record on and Play. Each agent's decisions (the tree's tasks, the Brain's behaviors, what it perceives and where it moves) go here, frame by frame."));
        igEnd();
        return;
    }
    if (L.frame_shown < (int64_t)first || L.frame_shown > (int64_t)last) L.frame_shown = last;
    int fr = (int)L.frame_shown;
    igSetNextItemWidth(-1);
    if (igSliderInt("##vlog_frame", &fr, (int)first, (int)last, TR("Frame %d"), 0)) L.frame_shown = fr; // tips: none (the timeline: a frame)
    // the agents (a click shows only one)
    igBeginChild_Str("vlog_owners", (ImVec2){ igGetFontSize() * 11.0f, 0 }, ImGuiChildFlags_Borders, 0);
    if (igSelectable_Bool(TR("(all)"), L.only == ENTITY_NONE, 0, (ImVec2){ 0, 0 })) L.only = ENTITY_NONE;
    Entity seen[256];
    uint32_t ns = 0, n = vlog_count();
    for (uint32_t i = 0; i < n && ns < 256; i++) {
        Entity o = vlog_at(i)->owner;
        bool dup = false;
        for (uint32_t k = 0; k < ns && !dup; k++) dup = seen[k] == o;
        if (dup) continue;
        seen[ns++] = o;
        const char* nm = vlog_owner_name(o);
        const CName* cn = !nm[0] && w ? ecs_get(w, o, COMP_NAME) : NULL;
        char lb[80];
        snprintf(lb, sizeof lb, "%s##vo%u", nm[0] ? nm : cn ? cn->text : "AI", o);
        if (igSelectable_Bool(lb, L.only == o, 0, (ImVec2){ 0, 0 })) L.only = o; // tips: none (an agent of the log)
    }
    igEndChild();
    igSameLine(0, 6);
    // the frame's entries (the one shown and the 30 before it: what led there)
    igBeginChild_Str("vlog_entries", (ImVec2){ 0, 0 }, ImGuiChildFlags_Borders, 0);
    for (uint32_t i = 0; i < n; i++) {
        const VlogEntry* e = vlog_at(i);
        if ((int64_t)e->frame > L.frame_shown || (int64_t)e->frame + 30 < L.frame_shown) continue;
        if (L.only && e->owner != L.only) continue;
        if (e->kind == VLOG_SEGMENT) continue;
        const char* nm = vlog_owner_name(e->owner);
        const CName* cn = !nm[0] && w ? ecs_get(w, e->owner, COMP_NAME) : NULL;
        ImVec4 col = e->color ? igColorConvertU32ToFloat4(e->color) : THV(TK_TEXT); // (an entry without its own color: the text's)
        igTextColored(col, "%6u  %7.2f s  %-12s  %-13s  %s", e->frame, e->time, nm[0] ? nm : cn ? cn->text : "AI", TR(cat_name(e->cat)),
                      e->text[0] ? e->text : e->kind == VLOG_ARROW ? "->" : e->kind == VLOG_SPHERE ? "o" : "");
    }
    igEndChild();
    igEnd();
}

