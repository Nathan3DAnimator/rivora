// (2026-11-26, lote 2) The Mesh Paint and Modeling modes in the editor (modeling_ui.h): the session on the selected
// Static Mesh actor, the Modes panel's tools, the viewport's brush and PolyGroup picking. The operations themselves are
// modeling.c and mesh_paint.c (tested without the editor).
#define CIMGUI_DEFINE_ENUMS_AND_STRUCTS
#include <cimgui.h>
#include <math.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include "modeling_ui.h"

#include "components.h"
#include "content.h"
#include "editor.h"
#include "i18n.h"
#include "merge_actors.h"
#include "mesh_paint.h"
#include "modeling.h"
#include "platform.h"
#include "render.h"
#include "theme.h"
#include "ui_number.h"

#define MU_UNDO 32
#define MU_EDGES 60000u

static struct {
    int mode;
    // Modeling: the actor, its mesh as it was loaded, the editable copy and the selected PolyGroups
    Entity ent;
    uint32_t mesh;
    ModelMesh m;
    uint8_t* sel;
    uint32_t selcap;
    ModelMesh undo[MU_UNDO], redo[MU_UNDO];
    int nundo, nredo;
    char vpath[512];
    bool own; // (vpath is a mesh this mode wrote: overwritten; else the first change makes a new asset)
    float extrude, inset, bevel, angle, cut_at;
    int cut_axis, mirror_axis, bool_op;
    bool keep_b, sections_warned;
    double op_ms;
    uint32_t (*edges)[2], nedges, (*seledges)[2], nsel_edges;
    bool edges_dirty;
    int hover;
    // Mesh Paint
    PaintBrush brush;
    Entity pent;
    uint32_t pmesh, pgen;
    bool wait_colors, stroking;
    char pmsg[200];
} U = { .extrude = 20.0f, .inset = 10.0f, .bevel = 5.0f, .angle = 1.0f, .cut_at = 0.5f, .cut_axis = 2, .hover = -1,
        .brush = { .radius = 50.0f, .strength = 0.5f, .falloff = 0.5f, .color = { 255, 0, 0, 255 }, .channels = 15, .mode = PAINT_COLOR } };

int editor_tool_mode(void) { return U.mode; }

static bool g_sync_reload; // (the test: the meshes read again now, not on a worker)
static void reload_meshes(Editor* ed) {
    if (g_sync_reload) render_meshes_reload(ed->vk);
    else render_meshes_reload_async(ed->vk);
}

static void model_drop_session(void) {
    model_free(&U.m);
    for (int i = 0; i < U.nundo; i++) model_free(&U.undo[i]);
    for (int i = 0; i < U.nredo; i++) model_free(&U.redo[i]);
    U.nundo = U.nredo = 0, U.ent = ENTITY_NONE, U.mesh = 0, U.vpath[0] = 0, U.own = false, U.hover = -1, U.sections_warned = false;
    free(U.edges), free(U.seledges), U.edges = NULL, U.seledges = NULL, U.nedges = U.nsel_edges = 0;
}

void editor_set_tool_mode(Editor* ed, int mode, double now) {
    (void)now;
    if (mode == U.mode) return;
    if (U.mode == TOOL_MODE_PAINT) {
        if (U.stroking) mesh_paint_stroke_end(), U.stroking = false;
        mesh_paint_close(), U.pent = ENTITY_NONE, U.pmesh = 0;
    }
    if (U.mode == TOOL_MODE_MODEL) model_drop_session();
    U.mode = mode;
    if (mode) ed->land_tool = 0, ed->foliage_mode = false;
}

static bool sel_room(void) {
    if (U.m.ngroups <= U.selcap) return true;
    uint32_t c = U.m.ngroups + 64u;
    uint8_t* s = realloc(U.sel, c);
    if (!s) return false;
    memset(s + U.selcap, 0, c - U.selcap);
    U.sel = s, U.selcap = c;
    return true;
}
static void sel_clear(void) {
    if (U.sel) memset(U.sel, 0, U.selcap);
    U.edges_dirty = true;
}
static uint32_t sel_count(void) {
    uint32_t n = 0;
    for (uint32_t g = 0; g < U.m.ngroups && g < U.selcap; g++) n += U.sel[g] != 0;
    return n;
}

// A mesh's LOD 0 (section 0) as the renderer holds it, into an editable mesh
static bool load_mesh(ModelMesh* m, uint32_t mesh) {
    const GpuVertex* v;
    const uint32_t* idx;
    uint32_t first, count;
    int32_t off;
    render_mesh_cpu(mesh, &v, &idx, &first, &count, &off);
    if (!v || !idx || count < 3) return false;
    uint32_t* ix = malloc(4u * (size_t)count);
    if (!ix) return false;
    for (uint32_t i = 0; i < count; i++) ix[i] = (uint32_t)((int64_t)idx[first + i] + off);
    bool ok = model_from_vertices(m, v, UINT32_MAX, ix, count);
    free(ix);
    return ok;
}

static bool target_ok(Editor* ed, Entity e) {
    const CStaticMesh* sm = e ? ecs_get(&ed->world, e, COMP_STATIC_MESH) : NULL;
    return sm && ecs_get(&ed->world, e, COMP_TRANSFORM) && !render_mesh_is_skinned(sm->mesh) && !ecs_get(&ed->world, e, COMP_LANDSCAPE);
}

// The boolean's two actors (model_bool_roles: the first picked is A, the next one cuts) among the usable ones
static void bool_roles(Editor* ed, Entity* a, Entity* b) {
    Entity ok[2]; // (only the first two usable ones: never the selection's size on the stack, ED_MAX_SEL is 1 << 18)
    uint32_t n = 0;
    for (uint32_t i = 0; i < ed->nsel && n < 2; i++)
        if (target_ok(ed, ed->sel[i]) && (n == 0 || ed->sel[i] != ok[0])) ok[n++] = ed->sel[i];
    model_bool_roles(ok, n, a, b);
}

// The modeling session follows the selected actor (made again when it or its mesh changed from outside)
static bool model_attach(Editor* ed) {
    Entity e = ed->selected, cut = ENTITY_NONE;
    if (ed->nsel > 1) bool_roles(ed, &e, &cut); // (several picked: the first usable one is modeled, the boolean's A)
    if (!e) e = ed->selected;
    if (!target_ok(ed, e)) {
        if (U.ent) model_drop_session();
        return false;
    }
    const CStaticMesh* sm = ecs_get(&ed->world, e, COMP_STATIC_MESH);
    if (e == U.ent && sm->mesh == U.mesh && U.m.nt) return true;
    model_drop_session();
    if (!load_mesh(&U.m, sm->mesh)) return false;
    U.ent = e, U.mesh = sm->mesh;
    const char* vp = render_mesh_vpath(render_mesh_slot(sm->mesh));
    snprintf(U.vpath, sizeof U.vpath, "%s", vp ? vp : "");
    U.own = !strncmp(U.vpath, "/Content/Meshes/Modeling/", 25);
    sel_room(), sel_clear();
    return true;
}

// The actor's mesh written: its own Modeling asset (made the first time: /Content/Meshes/Modeling/SM_<actor>[_k].rmesh)
static bool model_commit(Editor* ed, double now) {
    char disk[1024];
    if (!U.own) {
        const CName* nm = ecs_get(&ed->world, U.ent, COMP_NAME);
        char clean[96];
        size_t j = 0;
        for (const char* c = nm && nm->text[0] ? nm->text : "Mesh"; *c && j + 1 < sizeof clean; c++)
            clean[j++] = (*c == ' ' || *c == '/' || *c == '\\' || *c == ':' || *c == '.') ? '_' : *c;
        clean[j] = 0;
        for (int k = 1; k < 1000; k++) {
            if (k == 1) snprintf(U.vpath, sizeof U.vpath, "/Content/Meshes/Modeling/SM_%s.rmesh", clean);
            else snprintf(U.vpath, sizeof U.vpath, "/Content/Meshes/Modeling/SM_%s_%d.rmesh", clean, k);
            snprintf(disk, sizeof disk, "%s%s", content_root(), U.vpath + 8);
            FILE* f = re_fopen(disk, "rb");
            if (!f) break;
            fclose(f);
        }
    } else
        snprintf(disk, sizeof disk, "%s%s", content_root(), U.vpath + 8);
    if (!model_save(&U.m, disk)) {
        editor_status(ed, now, "%s", TR("Modeling: the mesh could not be written."));
        return false;
    }
    if (!U.own) { // (the actor now wears its new mesh: a step of the level's undo)
        editor_undo_push(ed);
        CStaticMesh* sm = ecs_get(&ed->world, U.ent, COMP_STATIC_MESH);
        if (sm) sm->mesh = render_mesh_id_of(U.vpath), memset(sm->slot_material, 0, sizeof sm->slot_material);
        U.mesh = sm ? sm->mesh : 0, U.own = true;
        content_mark_dirty(); // (the new mesh listed; its viewer stays closed: content_created opened it on its own)
    }
    reload_meshes(ed);
    ed->dirty = true;
    U.edges_dirty = true;
    return true;
}

enum { OP_EXTRUDE, OP_INSET, OP_BEVEL, OP_DELETE, OP_MERGE, OP_CUT, OP_MIRROR, OP_REGROUP, OP_BOOL };

static Entity bool_other(Editor* ed) {
    Entity a, b;
    bool_roles(ed, &a, &b);
    return a == U.ent ? b : ENTITY_NONE;
}

static void model_op(Editor* ed, int op, double now) {
    ModelMesh before;
    if (!U.m.nt || !model_copy(&before, &U.m)) return;
    double t0 = re_time_seconds();
    bool ok = false, keep_sel = op == OP_EXTRUDE || op == OP_INSET || op == OP_BEVEL;
    float mn[3], mx[3];
    Entity b = ENTITY_NONE;
    switch (op) {
    case OP_EXTRUDE: ok = model_extrude(&U.m, U.sel, U.extrude); break;
    case OP_INSET: ok = model_inset(&U.m, U.sel, U.inset, 0.0f); break;
    case OP_BEVEL: ok = model_bevel(&U.m, U.sel, U.bevel); break;
    case OP_DELETE: ok = model_delete_faces(&U.m, U.sel); break;
    case OP_MERGE: ok = model_merge_faces(&U.m, U.sel); break;
    case OP_CUT:
        model_bounds(&U.m, mn, mx);
        ok = model_loop_cut(&U.m, U.cut_axis, mn[U.cut_axis] + (mx[U.cut_axis] - mn[U.cut_axis]) * U.cut_at);
        break;
    case OP_MIRROR: ok = model_mirror(&U.m, U.mirror_axis); break;
    case OP_REGROUP: model_regroup(&U.m, U.angle), ok = true; break;
    case OP_BOOL: {
        b = bool_other(ed);
        ModelMesh mb, out;
        float ra[3][4], rb[3][4];
        if (b && load_mesh(&mb, ((const CStaticMesh*)ecs_get(&ed->world, b, COMP_STATIC_MESH))->mesh)) {
            render_transform_rows(ecs_get(&ed->world, U.ent, COMP_TRANSFORM), ra);
            render_transform_rows(ecs_get(&ed->world, b, COMP_TRANSFORM), rb);
            ok = model_boolean(&out, &U.m, ra, &mb, rb, U.bool_op);
            model_free(&mb);
            if (ok) model_free(&U.m), U.m = out;
        }
        break;
    }
    }
    U.op_ms = (re_time_seconds() - t0) * 1000.0;
    if (!ok || !U.m.nt) {
        if (!U.m.nt) model_free(&U.m), U.m = before;
        else model_free(&before);
        editor_status(ed, now, "%s", op == OP_BOOL ? TR("Modeling: the boolean needs a second Static Mesh actor selected (and must leave a mesh).")
                                                   : TR("Modeling: nothing to do (select faces first: click them in the viewport)."));
        return;
    }
    if (U.nundo == MU_UNDO) model_free(&U.undo[0]), memmove(U.undo, U.undo + 1, sizeof U.undo[0] * (MU_UNDO - 1)), U.nundo--;
    U.undo[U.nundo++] = before;
    for (int i = 0; i < U.nredo; i++) model_free(&U.redo[i]);
    U.nredo = 0;
    sel_room();
    if (!keep_sel) sel_clear();
    U.edges_dirty = true;
    if (model_commit(ed, now) && op == OP_BOOL && b && !U.keep_b) { // (the second actor used up, as Unreal's default)
        editor_undo_push(ed);
        ecs_destroy(&ed->world, b);
        editor_select(ed, U.ent, SEL_REPLACE);
    }
    editor_status(ed, now, TR("Modeling: done in %.2f ms (%u triangles, %u PolyGroups)."), U.op_ms, U.m.nt, U.m.ngroups);
}

bool tool_mode_undo(Editor* ed, bool redo, double now) {
    if (U.mode == TOOL_MODE_PAINT && U.pent) {
        bool ok = redo ? mesh_paint_redo() : mesh_paint_undo();
        if (ok) editor_status(ed, now, "%s", redo ? TR("Mesh Paint: stroke redone.") : TR("Mesh Paint: stroke undone."));
        return ok;
    }
    if (U.mode != TOOL_MODE_MODEL || !U.ent) return false;
    ModelMesh* from = redo ? U.redo : U.undo, *to = redo ? U.undo : U.redo;
    int* nf = redo ? &U.nredo : &U.nundo, *nt = redo ? &U.nundo : &U.nredo;
    if (!*nf) return false;
    if (*nt == MU_UNDO) model_free(&to[0]), memmove(to, to + 1, sizeof to[0] * (MU_UNDO - 1)), (*nt)--;
    to[(*nt)++] = U.m;
    U.m = from[--*nf];
    sel_room(), sel_clear();
    model_commit(ed, now);
    editor_status(ed, now, "%s", redo ? TR("Modeling: redone.") : TR("Modeling: undone."));
    return true;
}

void tool_merge_selected(Editor* ed, double now) {
    MergeInfo info;
    char msg[600];
    merge_actors_selected(ed, now, &info, msg, sizeof msg);
    editor_status(ed, now, "%s", msg);
}

// --- Mesh Paint's session ---

static bool paint_attach(Editor* ed) {
    Entity e = ed->selected;
    const CStaticMesh* sm = target_ok(ed, e) ? ecs_get(&ed->world, e, COMP_STATIC_MESH) : NULL;
    const char* vp = sm ? render_mesh_vpath(render_mesh_slot(sm->mesh)) : NULL;
    if (!sm || !vp || !vp[0]) {
        if (U.pent) {
            if (U.stroking) mesh_paint_stroke_end(), U.stroking = false;
            mesh_paint_close(), U.pent = ENTITY_NONE, U.pmesh = 0;
        }
        return false;
    }
    if (e == U.pent && sm->mesh == U.pmesh) {
        if (U.wait_colors) { // (the file got its colors: once the renderer read it again; a reload after it reads them from the file)
            uint32_t ids[RMESH_MAX_SECTIONS];
            if (render_mesh_sections(sm->mesh, ids, RMESH_MAX_SECTIONS) && render_mesh_has_colors(ids[0])) mesh_paint_sync_gpu(), U.wait_colors = false;
        }
        return true;
    }
    char disk[1024];
    snprintf(disk, sizeof disk, "%s%s", content_root(), vp + 8);
    uint32_t ids[RMESH_MAX_SECTIONS], ns = render_mesh_sections(sm->mesh, ids, RMESH_MAX_SECTIONS);
    if (!ns) ids[0] = sm->mesh, ns = 1;
    bool added = false;
    if (!mesh_paint_begin(disk, ids, ns, &added)) {
        snprintf(U.pmsg, sizeof U.pmsg, "%s", TR("This mesh cannot be painted (unreadable, or a Skeletal Mesh's skin)."));
        return false;
    }
    U.pent = e, U.pmesh = sm->mesh, U.pmsg[0] = 0;
    U.wait_colors = added || !render_mesh_has_colors(ids[0]);
    if (added) reload_meshes(ed);
    return true;
}

// A basic shape (or a blockout) made a mesh asset of its own so it can be painted or modeled
static void make_asset(Editor* ed, double now) {
    if (!target_ok(ed, ed->selected)) return;
    model_drop_session();
    const CStaticMesh* sm = ecs_get(&ed->world, ed->selected, COMP_STATIC_MESH);
    if (!load_mesh(&U.m, sm->mesh)) return;
    U.ent = ed->selected, U.mesh = sm->mesh, U.own = false;
    sel_room(), sel_clear();
    if (model_commit(ed, now)) editor_status(ed, now, TR("Made the mesh asset %s."), U.vpath);
    if (U.mode != TOOL_MODE_MODEL) model_drop_session();
}

// --- the panel ---

static void panel_model(Editor* ed, double now) {
    if (!model_attach(ed)) {
        igTextWrapped("%s", TR("Select a Static Mesh actor: its PolyGroups are picked in the viewport (Shift adds, Ctrl removes)."));
        return;
    }
    const CName* nm = ecs_get(&ed->world, U.ent, COMP_NAME);
    igText("%s", nm ? nm->text : "");
    igTextDisabled(TR("%u triangles, %u PolyGroups, %u selected"), U.m.nt, U.m.ngroups, sel_count());
    uint32_t ids[RMESH_MAX_SECTIONS];
    if (render_mesh_sections(U.mesh, ids, RMESH_MAX_SECTIONS) > 1) igTextColored(THV(TK_ORANGE), "%s", TR("Only its first material slot is edited."));
    igSeparator();
    igTextDisabled("%s", TR("PolyGroups"));
    ui_num_float(TR("PolyGroup Angle"), &U.angle, 0.2f, 0.0f, 90.0f, 0.0f, 180.0f, "%.1f°", 0);
    if (igButton(TR("Generate PolyGroups"), (ImVec2){ -1, 0 })) model_op(ed, OP_REGROUP, now);
    if (igButton(TR("Select All Faces"), (ImVec2){ igGetContentRegionAvail().x * 0.5f - 2.0f, 0 }))
        sel_room(), memset(U.sel, 1, U.m.ngroups), U.edges_dirty = true;
    igSameLine(0, 4);
    if (igButton(TR("Clear Selection"), (ImVec2){ -1, 0 })) sel_clear();
    igSeparator();
    igTextDisabled("%s", TR("PolyEdit"));
    ui_num_float(TR("Extrude Distance"), &U.extrude, 0.5f, -500.0f, 500.0f, -100000.0f, 100000.0f, "%.1f cm", 0);
    if (igButton(TR("Extrude"), (ImVec2){ -1, 0 })) model_op(ed, OP_EXTRUDE, now);
    ui_num_float(TR("Inset Width"), &U.inset, 0.5f, 0.0f, 200.0f, 0.0f, 100000.0f, "%.1f cm", 0);
    if (igButton(TR("Inset"), (ImVec2){ -1, 0 })) model_op(ed, OP_INSET, now);
    ui_num_float(TR("Bevel Width"), &U.bevel, 0.5f, 0.0f, 200.0f, 0.0f, 100000.0f, "%.1f cm", 0);
    if (igButton(TR("Bevel"), (ImVec2){ -1, 0 })) model_op(ed, OP_BEVEL, now);
    if (igButton(TR("Delete Faces"), (ImVec2){ igGetContentRegionAvail().x * 0.5f - 2.0f, 0 })) model_op(ed, OP_DELETE, now);
    igSameLine(0, 4);
    if (igButton(TR("Merge Faces"), (ImVec2){ -1, 0 })) model_op(ed, OP_MERGE, now);
    igSeparator();
    static const char* const ax[3] = { "X", "Y", "Z" };
    igTextDisabled("%s", TR("Edge Loop"));
    igCombo_Str_arr(TR("Cut Axis"), &U.cut_axis, ax, 3, -1);
    ui_slider_float(TR("Cut Position"), &U.cut_at, 0.0f, 1.0f, 0.0f, 1.0f, "%.2f", 0);
    if (igButton(TR("Insert Edge Loop"), (ImVec2){ -1, 0 })) model_op(ed, OP_CUT, now);
    igCombo_Str_arr(TR("Mirror Axis"), &U.mirror_axis, ax, 3, -1);
    if (igButton(TR("Mirror"), (ImVec2){ -1, 0 })) model_op(ed, OP_MIRROR, now);
    igSeparator();
    igTextDisabled("%s", TR("Boolean"));
    const char* ops[3] = { TR("Union"), TR("Subtract"), TR("Intersect") };
    igCombo_Str_arr(TR("Boolean Operation"), &U.bool_op, ops, 3, -1);
    igCheckbox(TR("Keep the Second Actor"), &U.keep_b);
    Entity b = bool_other(ed);
    igBeginDisabled(!b);
    if (igButton(TR("Apply Boolean"), (ImVec2){ -1, 0 })) model_op(ed, OP_BOOL, now);
    igEndDisabled();
    if (!b) igTextDisabled("%s", TR("Shift+click a second actor to cut or join with it."));
    igSeparator();
    igBeginDisabled(!U.nundo);
    if (igButton(TR("Undo"), (ImVec2){ igGetContentRegionAvail().x * 0.5f - 2.0f, 0 })) tool_mode_undo(ed, false, now);
    igEndDisabled();
    igSameLine(0, 4);
    igBeginDisabled(!U.nredo);
    if (igButton(TR("Redo"), (ImVec2){ -1, 0 })) tool_mode_undo(ed, true, now);
    igEndDisabled();
    if (U.op_ms > 0.0) igTextDisabled(TR("Last operation: %.2f ms"), U.op_ms);
    if (U.vpath[0]) igTextDisabled("%s", U.vpath);
}

static void panel_paint(Editor* ed, double now) {
    bool on = paint_attach(ed);
    if (!on) {
        if (U.pmsg[0]) igTextWrapped("%s", U.pmsg);
        igTextWrapped("%s", TR("Select a Static Mesh actor whose mesh is an asset (a basic shape: make it one first)."));
        if (target_ok(ed, ed->selected) && igButton(TR("Make Mesh Asset"), (ImVec2){ -1, 0 })) make_asset(ed, now);
        return;
    }
    const CName* nm = ecs_get(&ed->world, U.pent, COMP_NAME);
    igText("%s", nm ? nm->text : "");
    igTextDisabled(TR("%u vertices"), mesh_paint_vertices());
    if (U.wait_colors) igTextColored(THV(TK_ORANGE), "%s", TR("Preparing the vertex colors..."));
    igSeparator();
    const char* modes[2] = { TR("Vertex Color"), TR("Texture Blend") };
    igCombo_Str_arr(TR("Paint Mode"), &U.brush.mode, modes, 2, -1);
    if (U.brush.mode == PAINT_COLOR) {
        float c[4];
        for (int k = 0; k < 4; k++) c[k] = U.brush.color[k] / 255.0f;
        if (igColorEdit4(TR("Paint Color"), c, ImGuiColorEditFlags_NoInputs))
            for (int k = 0; k < 4; k++) U.brush.color[k] = (uint8_t)lroundf(c[k] * 255.0f);
        static const char* const ch[4] = { "R##paint_r", "G##paint_g", "B##paint_b", "A##paint_a" };
        for (int k = 0; k < 4; k++) {
            bool b = (U.brush.channels >> k) & 1u;
            if (k) igSameLine(0, 6);
            if (igCheckbox(ch[k], &b)) U.brush.channels = b ? U.brush.channels | (1u << k) : U.brush.channels & ~(1u << k);
        }
    } else {
        static const char* const ch[4] = { "R", "G", "B", "A" };
        igCombo_Str_arr(TR("Blend Channel"), &U.brush.blend_channel, ch, 4, -1);
        igTextDisabled("%s", TR("Paints the weight a material's Color Attribute node mixes its textures by."));
    }
    ui_num_float(TR("Brush Radius"), &U.brush.radius, 0.5f, 1.0f, 1000.0f, 0.1f, 100000.0f, "%.0f cm", 0);
    ui_slider_float(TR("Brush Strength"), &U.brush.strength, 0.0f, 1.0f, 0.0f, 1.0f, "%.2f", 0);
    ui_slider_float(TR("Brush Falloff"), &U.brush.falloff, 0.0f, 1.0f, 0.0f, 1.0f, "%.2f", 0);
    igCheckbox(TR("Erase"), &U.brush.erase);
    igTextDisabled("%s", TR("Left button paints, Shift erases; Ctrl+Z undoes a stroke."));
    if (igButton(TR("Fill"), (ImVec2){ -1, 0 }) && mesh_paint_fill(&U.brush)) editor_status(ed, now, "%s", TR("Mesh Paint: filled."));
    igBeginDisabled(false);
    if (igButton(TR("Undo"), (ImVec2){ igGetContentRegionAvail().x * 0.5f - 2.0f, 0 })) tool_mode_undo(ed, false, now);
    igSameLine(0, 4);
    if (igButton(TR("Redo"), (ImVec2){ -1, 0 })) tool_mode_undo(ed, true, now);
    igEndDisabled();
    if (mesh_paint_last_ms() > 0.0) igTextDisabled(TR("Last dab: %.3f ms"), mesh_paint_last_ms());
}

void tool_mode_panel(Editor* ed, double now) {
    if (ed->land_tool || ed->foliage_mode) editor_set_tool_mode(ed, TOOL_MODE_NONE, now);
    if (U.mode == TOOL_MODE_MODEL) panel_model(ed, now);
    else if (U.mode == TOOL_MODE_PAINT) panel_paint(ed, now);
}

// --- the viewport ---

static void world_of(const float r[3][4], const float p[3], float o[3]) {
    for (int k = 0; k < 3; k++) o[k] = r[k][0] * p[0] + r[k][1] * p[1] + r[k][2] * p[2] + r[k][3];
}
static bool rows_inv(const float r[3][4], float o[3][4]) {
    float a = r[0][0], b = r[0][1], c = r[0][2], d = r[1][0], e = r[1][1], f = r[1][2], g = r[2][0], h = r[2][1], i = r[2][2];
    float A = e * i - f * h, B = -(d * i - f * g), C = d * h - e * g, det = a * A + b * B + c * C;
    if (fabsf(det) < 1e-20f) return false;
    float id = 1.0f / det, m[3][3] = { { A * id, -(b * i - c * h) * id, (b * f - c * e) * id }, { B * id, (a * i - c * g) * id, -(a * f - c * d) * id },
                                       { C * id, -(a * h - b * g) * id, (a * e - b * d) * id } };
    for (int k = 0; k < 3; k++) {
        o[k][0] = m[k][0], o[k][1] = m[k][1], o[k][2] = m[k][2];
        o[k][3] = -(m[k][0] * r[0][3] + m[k][1] * r[1][3] + m[k][2] * r[2][3]);
    }
    return true;
}

static void draw_edges(ImDrawList* dl, const float rows[3][4], uint32_t (*e)[2], uint32_t n, ToolProject proj, const void* view, uint32_t col, float w) {
    for (uint32_t i = 0; i < n; i++) {
        float a[3], b[3], sa[2], sb[2];
        if (e[i][0] >= U.m.np || e[i][1] >= U.m.np) continue;
        world_of(rows, U.m.p[e[i][0]], a), world_of(rows, U.m.p[e[i][1]], b);
        if (proj(view, a, sa) && proj(view, b, sb)) ImDrawList_AddLine(dl, (ImVec2){ sa[0], sa[1] }, (ImVec2){ sb[0], sb[1] }, col, w);
    }
}

static bool viewport_model(Editor* ed, ImDrawList* dl, const float ro[3], const float dir[3], ToolProject proj, const void* view, bool hovered, bool clicked, double now) {
    if (!model_attach(ed)) return false;
    float rows[3][4], inv[3][4], lo[3], ld[3];
    render_transform_rows(ecs_get(&ed->world, U.ent, COMP_TRANSFORM), rows);
    if (!rows_inv(rows, inv)) return false;
    for (int k = 0; k < 3; k++) {
        lo[k] = inv[k][0] * ro[0] + inv[k][1] * ro[1] + inv[k][2] * ro[2] + inv[k][3];
        ld[k] = inv[k][0] * dir[0] + inv[k][1] * dir[1] + inv[k][2] * dir[2];
    }
    float t;
    int g = hovered ? model_pick(&U.m, lo, ld, &t) : -1;
    if (U.edges_dirty || !U.edges) { // the PolyGroups' borders and the selection's outline, made again when they change
        if (!U.edges) U.edges = malloc(8u * MU_EDGES), U.seledges = malloc(8u * MU_EDGES);
        U.nedges = U.edges ? model_edges(&U.m, NULL, U.edges, MU_EDGES) : 0;
        U.nsel_edges = U.seledges && sel_count() ? model_edges(&U.m, U.sel, U.seledges, MU_EDGES) : 0;
        U.edges_dirty = false;
    }
    draw_edges(dl, rows, U.edges, U.nedges, proj, view, THA(TK_TEXT, 90), 1.0f);
    if (g >= 0 && U.m.nt <= 200000u) { // the PolyGroup under the mouse
        static uint8_t* hm;
        static uint32_t hcap;
        static uint32_t (*he)[2], nhe;
        if (g != U.hover || !he) {
            if ((uint32_t)g >= hcap) free(hm), hcap = U.m.ngroups + 64u, hm = calloc(hcap, 1);
            if (!he) he = malloc(8u * MU_EDGES);
            if (hm && he) {
                memset(hm, 0, hcap);
                hm[g] = 1;
                nhe = model_edges(&U.m, hm, he, MU_EDGES);
            }
            U.hover = g;
        }
        if (he) draw_edges(dl, rows, he, nhe, proj, view, THA(TK_LIME, 200), 2.0f);
    } else
        U.hover = -1;
    draw_edges(dl, rows, U.seledges, U.nsel_edges, proj, view, TH(TK_ORANGE), 2.5f);
    if (clicked && g >= 0 && sel_room()) {
        ImGuiIO* io = igGetIO_Nil();
        if (io->KeyCtrl) U.sel[g] = 0;
        else if (io->KeyShift) U.sel[g] = 1;
        else memset(U.sel, 0, U.selcap), U.sel[g] = 1;
        U.edges_dirty = true;
        editor_status(ed, now, TR("PolyGroup %d selected (%u triangles)."), g, model_group_tris(&U.m, (uint32_t)g));
    }
    return g >= 0; // (a click on another actor still selects it: the boolean's second one)
}

static bool viewport_paint(Editor* ed, ImDrawList* dl, const float ro[3], const float dir[3], ToolProject proj, const void* view, bool hovered, bool clicked,
                           float dt, double now) {
    if (!paint_attach(ed)) return false;
    float rows[3][4], t;
    render_transform_rows(ecs_get(&ed->world, U.pent, COMP_TRANSFORM), rows);
    bool hit = hovered && mesh_paint_trace(rows, ro, dir, &t);
    ImGuiIO* io = igGetIO_Nil();
    if (hit) { // the brush: its radius and where the falloff starts, facing the camera
        float p[3], q[3], sp[2], sq[2], up[3] = { 0, 0, 1 };
        for (int k = 0; k < 3; k++) p[k] = ro[k] + dir[k] * t;
        float side[3] = { dir[1] * up[2] - dir[2] * up[1], dir[2] * up[0] - dir[0] * up[2], dir[0] * up[1] - dir[1] * up[0] };
        float l = sqrtf(side[0] * side[0] + side[1] * side[1] + side[2] * side[2]);
        if (l < 1e-4f) side[0] = 1, side[1] = side[2] = 0, l = 1;
        for (int k = 0; k < 3; k++) q[k] = p[k] + side[k] / l * U.brush.radius;
        if (proj(view, p, sp) && proj(view, q, sq)) {
            float r = sqrtf((sq[0] - sp[0]) * (sq[0] - sp[0]) + (sq[1] - sp[1]) * (sq[1] - sp[1]));
            bool erase = U.brush.erase != io->KeyShift;
            uint32_t col = erase ? TH(TK_RED) : TH(TK_GREEN);
            ImDrawList_AddCircle(dl, (ImVec2){ sp[0], sp[1] }, r, col, 48, 2.0f);
            ImDrawList_AddCircle(dl, (ImVec2){ sp[0], sp[1] }, r * (1.0f - U.brush.falloff), THA(TK_TEXT, 120), 48, 1.0f);
        }
        bool down = igIsMouseDown_Nil(ImGuiMouseButton_Left) && (U.stroking || clicked);
        if (down) {
            PaintBrush b = U.brush;
            b.erase = U.brush.erase != io->KeyShift;
            mesh_paint_dab(rows, p, &b, dt);
            U.stroking = true;
        }
    }
    if (U.stroking && !igIsMouseDown_Nil(ImGuiMouseButton_Left)) {
        U.stroking = false;
        if (mesh_paint_stroke_end()) editor_status(ed, now, TR("Mesh Paint: stroke saved (%.3f ms a dab)."), mesh_paint_last_ms()), ed->dirty = true;
    }
    return hit || U.stroking;
}

bool tool_mode_viewport(Editor* ed, ImDrawList* dl, const float ro[3], const float dir[3], ToolProject proj, const void* view, bool hovered, bool clicked,
                        float dt, double now) {
    if (ed->land_tool || ed->foliage_mode) editor_set_tool_mode(ed, TOOL_MODE_NONE, now);
    if (U.mode == TOOL_MODE_MODEL) return viewport_model(ed, dl, ro, dir, proj, view, hovered, clicked, now);
    if (U.mode == TOOL_MODE_PAINT) return viewport_paint(ed, dl, ro, dir, proj, view, hovered, clicked, dt, now);
    return false;
}

// --- the test (merge_actors' second part): the modes as the panel and the viewport drive them, on the GPU's meshes ---
bool tool_modes_selftest(Editor* ed) {
    int fail = 0;
#define TCHK(c, what, got, want) do { bool ok_ = (c); printf("[RealEngine] merge_actors: modes: %-38s %10.3f (expected %.3f) %s\n", what, (double)(got), (double)(want), ok_ ? "ok" : "FAIL"); if (!ok_) fail++; } while (0)
    g_sync_reload = true;
    const float at[3] = { 0, -600, 50 };
    Entity e = editor_spawn_shape(ed, SHAPE_CUBE, at, 0.0);
    editor_select(ed, e, SEL_REPLACE);
    editor_set_tool_mode(ed, TOOL_MODE_MODEL, 0.0);
    bool att = model_attach(ed);
    float ro[3] = { 0, 0, 1000 }, rd[3] = { 0, 0, -1 }, t;
    int g = att ? model_pick(&U.m, ro, rd, &t) : -1;
    TCHK(att && g >= 0, "Modeling: the cube's top picked", g, 0);
    uint32_t nt0 = U.m.nt;
    if (g >= 0 && sel_room()) memset(U.sel, 0, U.selcap), U.sel[g] = 1;
    U.extrude = 20.0f;
    double t0 = re_time_seconds();
    model_op(ed, OP_EXTRUDE, 0.0);
    double op_ms = (re_time_seconds() - t0) * 1000.0;
    const CStaticMesh* sm = ecs_get(&ed->world, e, COMP_STATIC_MESH);
    float mn[3], mx[3];
    bool mine = sm && U.own && sm->mesh == render_mesh_id_of(U.vpath) && render_mesh_id(render_mesh_slot(sm->mesh)) == sm->mesh;
    if (sm) render_mesh_bounds(sm->mesh, mn, mx);
    TCHK(mine, "extruded: the actor wears its new asset", mine, 1);
    TCHK(sm && fabsf(mx[2] - 70.0f) < 0.05f, "extruded: the renderer's top (cm)", sm ? mx[2] : 0, 70);
    TCHK(tool_mode_undo(ed, false, 0.0) && U.m.nt == nt0, "Modeling undo", U.m.nt, nt0);
    if (sm) render_mesh_bounds(sm->mesh, mn, mx);
    TCHK(sm && fabsf(mx[2] - 50.0f) < 0.05f, "undone: the renderer's top (cm)", sm ? mx[2] : 0, 50);
    // Mesh Paint on that asset: its colors added, a dab written to the GPU, undone
    editor_set_tool_mode(ed, TOOL_MODE_PAINT, 0.0);
    bool pa = paint_attach(ed);
    pa = pa && paint_attach(ed); // (the second frame: the renderer has its colors now)
    TCHK(pa && !U.wait_colors && sm && render_mesh_has_colors(sm->mesh), "Mesh Paint: colors on the GPU", pa && !U.wait_colors, 1);
    float rows[3][4], hit[3] = { 0, -600, 100 };
    render_transform_rows(ecs_get(&ed->world, e, COMP_TRANSFORM), rows);
    PaintBrush b = U.brush;
    b.radius = 80.0f, b.strength = 1.0f;
    uint32_t n = pa ? mesh_paint_dab(rows, hit, &b, 1.0f / 30.0f) : 0;
    bool ended = mesh_paint_stroke_end();
    TCHK(n > 0 && ended, "a dab on the top", n, 4);
    TCHK(tool_mode_undo(ed, false, 0.0), "Mesh Paint undo", 1, 1);
    // (2026-11-26, regression) the Modeling Mode entered with 2 actors picked (Cube, then Shift+click on Cube2): it
    // overflowed the stack (bool_roles had an array of the selection's size); Subtract keeps Cube minus Cube2, Cube2 used up
    editor_set_tool_mode(ed, TOOL_MODE_NONE, 0.0);
    const float at2[3] = { at[0] + 50.0f, at[1], at[2] };
    Entity e2 = editor_spawn_shape(ed, SHAPE_CUBE, at2, 0.0);
    editor_select(ed, e, SEL_REPLACE);
    editor_select(ed, e2, SEL_ADD);
    editor_set_tool_mode(ed, TOOL_MODE_MODEL, 0.0);
    att = model_attach(ed);
    TCHK(att && U.ent == e, "2 picked: the first one modeled", U.ent == e, 1);
    double v0 = att ? model_volume(&U.m) : 0.0;
    U.bool_op = MODEL_BOOL_SUBTRACT, U.keep_b = false;
    if (att) model_op(ed, OP_BOOL, 0.0);
    double v1 = model_volume(&U.m);
    TCHK(att && v1 > v0 * 0.25 && v1 < v0 * 0.75, "Subtract: Cube minus half of Cube2 (cm3)", v1, v0 * 0.5);
    TCHK(ecs_alive(&ed->world, e) && !ecs_alive(&ed->world, e2), "Cube kept, Cube2 used up", ecs_alive(&ed->world, e2), 0);
    editor_set_tool_mode(ed, TOOL_MODE_NONE, 0.0);
    printf("[RealEngine] merge_actors: modes: measure: an extrude in the editor %.2f ms (written and read back by the renderer)\n", op_ms);
    g_sync_reload = false;
#undef TCHK
    return fail == 0;
}
