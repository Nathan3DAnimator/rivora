// (Q23-2) The IK Retargeter's editor (retarget.h): Window > IK Retargeter, or Create > IK Retargeter on a Skeletal Mesh.
// The source and target meshes, Auto Map (the map by the rigs' roles), the options (IK on the feet and hands, the
// alignment of the bind poses, the pelvis' scale), the map as a table (each bone's source and target, its retarget
// pose), a preview of both side by side (a sequence of the source playing, its retargeted pose beside it, seen from the
// front), Export Animations (every sequence of the source saved for the target) and Save (Ctrl+S).
#include "retarget.h"

#include <math.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#define CIMGUI_DEFINE_ENUMS_AND_STRUCTS
#include <cimgui.h>

#include "charmap.h"
#include "i18n.h"
#include "theme.h"
#include "ui_tips.h"

static struct {
    bool open;
    int cur;            // the retargeter shown (retarget_at)
    int preview_seq;    // its source's sequence playing in the preview (anim_seq_at; -1: the bind pose)
    char status[160];
} E = { .cur = -1, .preview_seq = -1 };

bool retarget_editor_is_open(void) { return E.open; }

void retarget_editor_open(const char* vpath) {
    E.open = true, E.status[0] = 0;
    if (!vpath || !vpath[0]) return;
    Retargeter* r = retarget_load(vpath);
    for (uint32_t i = 0; r && i < retarget_count(); i++)
        if (retarget_at(i) == r) E.cur = (int)i;
}

// a mesh's bone chosen in a combo (none: "")
static bool bone_combo(const char* id, const SkelMesh* m, char* bone) {
    bool ch = false;
    if (igBeginCombo(id, bone[0] ? bone : TR("(none)"), 0)) {
        if (igSelectable_Bool(TR("(none)"), !bone[0], 0, (ImVec2){ 0, 0 })) bone[0] = 0, ch = true;
        for (uint32_t b = 0; m && b < m->nbones; b++)
            if (igSelectable_Bool(m->bones[b].name, !strcmp(bone, m->bones[b].name), 0, (ImVec2){ 0, 0 }))
                snprintf(bone, ANIM_NAME, "%s", m->bones[b].name), ch = true;
        igEndCombo();
    }
    return ch;
}

static bool mesh_combo(const char* label, char* name) {
    bool ch = false;
    if (igBeginCombo(label, name[0] ? name : TR("(none)"), 0)) {
        for (uint32_t i = 0; i < anim_mesh_count(); i++) {
            const SkelMesh* m = anim_mesh_at(i);
            if (m && igSelectable_Bool(m->name, !strcmp(name, m->name), 0, (ImVec2){ 0, 0 })) snprintf(name, ANIM_NAME, "%s", m->name), ch = true;
        }
        igEndCombo();
    }
    return ch;
}

// a skeleton seen from the front (its y to the right, z up) in a box: bones as lines from their parents
static void draw_skeleton(ImDrawList* dl, const SkelMesh* m, const float (*rows)[3][4], ImVec2 p0, float w, float h, float scale, ImU32 col) {
    float cx = p0.x + w * 0.5f, base = p0.y + h * 0.92f;
    for (uint32_t b = 1; b < m->nbones; b++) {
        int p = m->bones[b].parent;
        if (p < 0) continue;
        ImVec2 a = { cx + rows[p][1][3] * scale, base - rows[p][2][3] * scale }, c = { cx + rows[b][1][3] * scale, base - rows[b][2][3] * scale };
        ImDrawList_AddLine(dl, a, c, col, 2.0f);
        ImDrawList_AddCircleFilled(dl, c, 2.5f, col, 8);
    }
}

static void preview(Retargeter* r) {
    if (!r->ready || !r->rs || !r->rd) {
        igTextDisabled("%s", TR("Pick a source and a target with mapped bones to see the preview."));
        return;
    }
    // the sequence: one of the source's
    const AnimSeq* q = E.preview_seq >= 0 ? anim_seq_at((uint32_t)E.preview_seq) : NULL;
    if (q && strcmp(q->skeleton, r->source)) q = NULL, E.preview_seq = -1;
    if (igBeginCombo(TR("Preview Animation"), q ? q->name : TR("(bind pose)"), 0)) {
        if (igSelectable_Bool(TR("(bind pose)"), !q, 0, (ImVec2){ 0, 0 })) E.preview_seq = -1; // tips: none (a choice of the Preview Animation list: its tip says it)
        for (uint32_t i = 0; i < anim_seq_count(); i++) {
            const AnimSeq* s = anim_seq_at(i);
            if (s && !strcmp(s->skeleton, r->source) && igSelectable_Bool(s->name, (int)i == E.preview_seq, 0, (ImVec2){ 0, 0 })) E.preview_seq = (int)i;
        }
        igEndCombo();
    }
    ui_item_tip(TR("A sequence of the source playing on the left, retargeted onto the target on the right."));
    // (E2: by the two skeletons' real bone counts: the editor's buffers, grown when a bigger pair is shown; the main thread)
    static AnimXf* sp;
    static AnimXf* dp;
    static float (*sw)[3][4];
    static float (*dw)[3][4];
    static uint32_t cap;
    uint32_t need = r->rs->nbones > r->rd->nbones ? r->rs->nbones : r->rd->nbones;
    if (need > cap) {
        free(sp), free(dp), free(sw), free(dw);
        sp = calloc(need, sizeof *sp), dp = calloc(need, sizeof *dp), sw = calloc(need, sizeof *sw), dw = calloc(need, sizeof *dw);
        cap = sp && dp && sw && dw ? need : 0u;
        if (!cap) {
            free(sp), free(dp), free(sw), free(dw), sp = dp = NULL, sw = dw = NULL;
            return;
        }
    }
    const float id[3][4] = { { 1, 0, 0, 0 }, { 0, 1, 0, 0 }, { 0, 0, 1, 0 } };
    if (q) anim_sample(q, r->rs, q->length > 0.0f ? fmodf((float)igGetTime(), q->length) : 0.0f, sp);
    else
        for (uint32_t b = 0; b < r->rs->nbones; b++) sp[b] = r->rs->bones[b].bind;
    retarget_pose(r, sp, dp);
    anim_world(r->rs, sp, id, sw);
    anim_world(r->rd, dp, id, dw);
    ImVec2 p0 = igGetCursorScreenPos(), avail = igGetContentRegionAvail();
    float w = avail.x > 120.0f ? avail.x : 120.0f, h = igGetFontSize() * 14.0f;
    igInvisibleButton("##rtg_preview", (ImVec2){ w, h }, 0); // tips: none (the preview drawn under its own title)
    ImDrawList* dl = igGetWindowDrawList();
    ImDrawList_AddRectFilled(dl, p0, (ImVec2){ p0.x + w, p0.y + h }, TH(TK_GRAPH_BG), 4.0f, 0);
    float top = 1.0f; // (both drawn at one scale: the taller fits)
    for (uint32_t b = 0; b < r->rs->nbones; b++) top = fmaxf(top, sw[b][2][3]);
    for (uint32_t b = 0; b < r->rd->nbones; b++) top = fmaxf(top, dw[b][2][3]);
    float scale = h * 0.82f / top;
    draw_skeleton(dl, r->rs, (const float(*)[3][4])sw, p0, w * 0.5f, h, scale, TH(TK_CYAN));
    draw_skeleton(dl, r->rd, (const float(*)[3][4])dw, (ImVec2){ p0.x + w * 0.5f, p0.y }, w * 0.5f, h, scale, TH(TK_ORANGE));
    ImDrawList_AddText_Vec2(dl, (ImVec2){ p0.x + 6, p0.y + 4 }, TH(TK_CYAN), r->source, NULL);
    ImDrawList_AddText_Vec2(dl, (ImVec2){ p0.x + w * 0.5f + 6, p0.y + 4 }, TH(TK_ORANGE), r->target, NULL);
}

void retarget_editor_draw(void) {
    if (!E.open) return;
    Retargeter* r = E.cur >= 0 ? retarget_at((uint32_t)E.cur) : NULL;
    char title[160];
    snprintf(title, sizeof title, "%s%s - %s###retarget_editor", r ? r->name : TR("(none)"), r && r->dirty ? "*" : "", TR("IK Retargeter"));
    igSetNextWindowSize((ImVec2){ igGetFontSize() * 36.0f, igGetFontSize() * 40.0f }, ImGuiCond_FirstUseEver);
    if (!igBegin(title, &E.open, 0)) {
        igEnd();
        return;
    }
    if (igBeginCombo(TR("Retargeter"), r ? r->name : TR("(none)"), 0)) {
        for (uint32_t i = 0; i < retarget_count(); i++)
            if (igSelectable_Bool(retarget_at(i)->name, (int)i == E.cur, 0, (ImVec2){ 0, 0 })) E.cur = (int)i, E.preview_seq = -1;
        igEndCombo();
    }
    ui_item_tip(TR("The IK Retargeter edited here (a .rretarget: make one with the Content Browser's Create > IK Retargeter on a Skeletal Mesh)."));
    if (!r) {
        igTextWrapped("%s", TR("No IK Retargeter: right click a Skeletal Mesh in the Content Browser, Create > IK Retargeter."));
        igEnd();
        return;
    }
    bool ch = false, remap = false;
    remap |= mesh_combo(TR("Source"), r->source);
    ui_item_tip(TR("The Skeletal Mesh the animations were made for."));
    remap |= mesh_combo(TR("Target"), r->target);
    ui_item_tip(TR("The Skeletal Mesh that receives them."));
    if (igButton(TR("Auto Map"), (ImVec2){ 0, 0 }) || remap) {
        // (the fields kept one by one: a Retargeter's per-bone buffers are its own, never copied by value)
        char keep_name[ANIM_NAME], keep_path[512], keep_src[ANIM_NAME], keep_dst[ANIM_NAME];
        snprintf(keep_name, sizeof keep_name, "%s", r->name), snprintf(keep_path, sizeof keep_path, "%s", r->path);
        snprintf(keep_src, sizeof keep_src, "%s", r->source), snprintf(keep_dst, sizeof keep_dst, "%s", r->target);
        bool keep_hands = r->ik_hands, keep_feet = r->ik_feet, keep_align = r->auto_align;
        float keep_scale = r->pelvis_scale;
        uint32_t keep_version = r->version;
        retarget_auto(r, anim_mesh_name(keep_src), anim_mesh_name(keep_dst));
        snprintf(r->name, sizeof r->name, "%s", keep_name), snprintf(r->path, sizeof r->path, "%s", keep_path);
        r->ik_hands = keep_hands, r->ik_feet = keep_feet, r->auto_align = keep_align, r->pelvis_scale = keep_scale;
        r->version = keep_version;
        ch = true;
    }
    ui_item_tip(TR("Maps the bones again by what each one is (the rig detection: hips, spine, arms, legs, fingers), whatever the rigs call them."));
    igSameLine(0, 10);
    if (igButton(TR("Save"), (ImVec2){ 0, 0 }) ||
        (igIsWindowFocused(ImGuiFocusedFlags_RootAndChildWindows) && igGetIO_Nil()->KeyCtrl && igIsKeyPressed_Bool(ImGuiKey_S, false)))
        snprintf(E.status, sizeof E.status, "%s", retarget_save(r) ? TR("Saved.") : TR("Could not save."));
    ui_item_tip(TR("Writes the IK Retargeter (Ctrl+S): the game retargets the source's animations on the target with it."));
    igSameLine(0, 10);
    if (igButton(TR("Export Animations"), (ImVec2){ 0, 0 })) {
        char folder[700];
        snprintf(folder, sizeof folder, "%s", r->path);
        char* sl = strrchr(folder, '/');
        if (sl) snprintf(sl, sizeof folder - (size_t)(sl - folder), "/Retargeted_%s", r->target);
        double secs = 0.0;
        uint32_t n = retarget_export(r, folder, 0, &secs);
        snprintf(E.status, sizeof E.status, TR("%u animations exported in %.1f s."), n, secs);
    }
    ui_item_tip(TR("Saves every animation of the source retargeted for the target (RTG_<name>, in a folder beside the retargeter)."));
    if (E.status[0]) igTextDisabled("%s", E.status);
    igSeparatorText(TR("Options"));
    ch |= igCheckbox(TR("IK on Feet"), &r->ik_feet);
    ui_item_tip(TR("The feet planted where the source plants them (their steps scaled to the target's legs): no sliding."));
    igSameLine(0, 16);
    ch |= igCheckbox(TR("IK on Hands"), &r->ik_hands);
    ui_item_tip(TR("The hands reach where the source's reach, from the shoulder, scaled to the target's arms."));
    igSameLine(0, 16);
    ch |= igCheckbox(TR("Auto Align"), &r->auto_align);
    ui_item_tip(TR("Turns each target bone at rest to point as its source bone does: a T pose onto an A pose."));
    ch |= igDragFloat(TR("Pelvis Scale"), &r->pelvis_scale, 0.01f, 0.0f, 10.0f, r->pelvis_scale > 0.0f ? "%.2f" : TR("auto"), 0);
    ui_item_tip(TR("The pelvis' travel times this (0: the hips' heights, target over source)."));
    if (r->ready) igTextDisabled(TR("Travel scale %.3f, %u bones mapped."), r->k, r->n);
    igSeparatorText(TR("Preview"));
    preview(r);
    igSeparatorText(TR("Bone Map"));
    if (igBeginTable("##rtg_map", 4, ImGuiTableFlags_RowBg | ImGuiTableFlags_BordersInnerV | ImGuiTableFlags_ScrollY, (ImVec2){ 0, igGetFontSize() * 16.0f }, 0)) {
        igTableSetupColumn(TR("Role"), 0, 0, 0);
        igTableSetupColumn(TR("Source Bone"), 0, 0, 0);
        igTableSetupColumn(TR("Target Bone"), 0, 0, 0);
        igTableSetupColumn(TR("Retarget Pose"), 0, 0, 0);
        igTableHeadersRow();
        for (uint32_t i = 0; i < r->n; i++) {
            RetargetEntry* e = &r->map[i];
            igPushID_Int((int)i);
            igTableNextRow(0, 0);
            igTableNextColumn();
            char lab[64];
            int role = charrole_from_code(e->role);
            if (role > 0) charrole_label(role, lab, sizeof lab);
            else snprintf(lab, sizeof lab, "%s", e->role[0] ? e->role : "-");
            igTextUnformatted(lab, NULL);
            igTableNextColumn();
            igSetNextItemWidth(-1);
            ch |= bone_combo("##src", r->rs, e->src); // tips: none (a cell of the Bone Map: its column's title says it)
            igTableNextColumn();
            igSetNextItemWidth(-1);
            ch |= bone_combo("##dst", r->rd, e->dst); // tips: none (a cell of the Bone Map)
            igTableNextColumn();
            igSetNextItemWidth(-1);
            ch |= igDragFloat3("##pose", e->pose, 0.5f, -180.0f, 180.0f, "%.0f", 0); // tips: none (a cell of the Bone Map: degrees on the target bone)
            igPopID();
        }
        igEndTable();
    }
    if (ch) {
        r->dirty = true;
        retarget_prepare(r); // (the game's lookups see the new version: anim.c's cache follows it)
    }
    igEnd();
}
