// (2026-11-26, lote 2) Merge Actors (merge_actors.h): the selection's triangles in the world, grouped by material,
// built (welded, LODs) and written as one .rmesh of sections (rmesh_write_sections), its slots' materials beside it.
#include "merge_actors.h"

#include <math.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include "components.h"
#include "content.h"
#include "editor.h"
#include "i18n.h"
#include "material.h"
#include "asset_viewer.h"
#include "mesh_build.h"
#include "mesh_sections.h"
#include "modeling.h"
#include "modeling_ui.h"
#include "platform.h"
#include "platform_files.h"
#include "render.h"

typedef struct MGroup {
    uint32_t material;
    GpuVertex* c; // corners
    uint32_t n, cap; // (triangles)
} MGroup;

static bool group_room(MGroup* g, uint32_t more) {
    if (g->n + more <= g->cap) return true;
    uint32_t c = g->cap ? g->cap : 256u;
    while (c < g->n + more) c *= 2u;
    void* r = realloc(g->c, sizeof(GpuVertex) * 3u * (size_t)c);
    if (!r) return false;
    g->c = r, g->cap = c;
    return true;
}

static bool mergeable(World* w, Entity e) {
    if (!ecs_get(w, e, COMP_STATIC_MESH) || !ecs_get(w, e, COMP_TRANSFORM)) return false;
    const CAttach* a = ecs_get(w, e, COMP_ATTACH);
    if (a && a->kind == ATTACH_SECTION) return false; // (a section's piece: its owner brings it)
    const CStaticMesh* sm = ecs_get(w, e, COMP_STATIC_MESH);
    return !render_mesh_is_skinned(sm->mesh);
}

// A section's LOD 0 triangles into the world, less the pivot (positions, normals, UV x the actor's tiling)
static bool add_section(MGroup* g, uint32_t mesh, const float rows[3][4], float uv_scale, const float pivot[3]) {
    const GpuVertex* v;
    const uint32_t* idx;
    uint32_t first, count;
    int32_t off;
    render_mesh_cpu(mesh, &v, &idx, &first, &count, &off);
    if (!v || !idx || count < 3) return true;
    float det = rows[0][0] * (rows[1][1] * rows[2][2] - rows[1][2] * rows[2][1]) - rows[0][1] * (rows[1][0] * rows[2][2] - rows[1][2] * rows[2][0]) +
                rows[0][2] * (rows[1][0] * rows[2][1] - rows[1][1] * rows[2][0]);
    // the normals by the cofactors (the inverse transpose times the determinant: normalized after)
    float nm[3][3] = { { rows[1][1] * rows[2][2] - rows[1][2] * rows[2][1], rows[1][2] * rows[2][0] - rows[1][0] * rows[2][2], rows[1][0] * rows[2][1] - rows[1][1] * rows[2][0] },
                       { rows[0][2] * rows[2][1] - rows[0][1] * rows[2][2], rows[0][0] * rows[2][2] - rows[0][2] * rows[2][0], rows[0][1] * rows[2][0] - rows[0][0] * rows[2][1] },
                       { rows[0][1] * rows[1][2] - rows[0][2] * rows[1][1], rows[0][2] * rows[1][0] - rows[0][0] * rows[1][2], rows[0][0] * rows[1][1] - rows[0][1] * rows[1][0] } };
    float sgn = det < 0.0f ? -1.0f : 1.0f;
    uint32_t ntri = count / 3u;
    if (!group_room(g, ntri)) return false;
    float us = uv_scale > 0.0f ? uv_scale : 1.0f;
    for (uint32_t t = 0; t < ntri; t++) {
        GpuVertex* o = &g->c[(size_t)(g->n + t) * 3u];
        for (int k = 0; k < 3; k++) {
            int kk = det < 0.0f ? 2 - k : k; // (mirrored: the winding kept outward)
            const GpuVertex* s = &v[(int64_t)idx[first + t * 3u + (uint32_t)kk] + off];
            GpuVertex* d = &o[k];
            for (int q = 0; q < 3; q++)
                d->pos[q] = rows[q][0] * s->pos[0] + rows[q][1] * s->pos[1] + rows[q][2] * s->pos[2] + rows[q][3] - pivot[q];
            float n[3], wn[3];
            model_oct_decode(s->normal_oct, n);
            for (int q = 0; q < 3; q++) wn[q] = sgn * (nm[0][q] * n[0] + nm[1][q] * n[1] + nm[2][q] * n[2]);
            d->normal_oct = model_oct_encode(wn);
            d->uv[0] = s->uv[0] * us, d->uv[1] = s->uv[1] * us;
            d->uv2[0] = d->uv2[1] = 0.0f;
        }
    }
    g->n += ntri;
    return true;
}

// The meshes of ents (n) into one file: info filled (its pivot, sections, materials). False: nothing to merge
static bool merge_build(World* w, const Entity* ents, uint32_t n, const char* disk, MergeInfo* info) {
    double t0 = re_time_seconds();
    memset(info->material, 0, sizeof info->material);
    info->actors = info->sections = info->tris = 0;
    // the pivot: the bottom middle of the actors' bounds
    float mn[3] = { 1e30f, 1e30f, 1e30f }, mx[3] = { -1e30f, -1e30f, -1e30f };
    for (uint32_t i = 0; i < n; i++) {
        if (!mergeable(w, ents[i])) continue;
        const CStaticMesh* sm = ecs_get(w, ents[i], COMP_STATIC_MESH);
        float rows[3][4], lo[3], hi[3];
        render_transform_rows(ecs_get(w, ents[i], COMP_TRANSFORM), rows);
        render_mesh_bounds(sm->mesh, lo, hi);
        for (int c = 0; c < 8; c++) {
            float p[3] = { c & 1 ? hi[0] : lo[0], c & 2 ? hi[1] : lo[1], c & 4 ? hi[2] : lo[2] };
            for (int q = 0; q < 3; q++) {
                float wq = rows[q][0] * p[0] + rows[q][1] * p[1] + rows[q][2] * p[2] + rows[q][3];
                mn[q] = fminf(mn[q], wq), mx[q] = fmaxf(mx[q], wq);
            }
        }
        info->actors++;
    }
    if (info->actors < 1) return false;
    info->pivot[0] = (mn[0] + mx[0]) * 0.5f, info->pivot[1] = (mn[1] + mx[1]) * 0.5f, info->pivot[2] = mn[2];
    MGroup g[RMESH_MAX_SECTIONS];
    memset(g, 0, sizeof g);
    uint32_t ng = 0;
    bool ok = true;
    for (uint32_t i = 0; ok && i < n; i++) {
        if (!mergeable(w, ents[i])) continue;
        const CStaticMesh* sm = ecs_get(w, ents[i], COMP_STATIC_MESH);
        float rows[3][4];
        render_transform_rows(ecs_get(w, ents[i], COMP_TRANSFORM), rows);
        uint32_t ids[RMESH_MAX_SECTIONS], ns = render_mesh_sections(sm->mesh, ids, RMESH_MAX_SECTIONS);
        if (!ns) ids[0] = sm->mesh, ns = 1; // (a basic shape)
        for (uint32_t k = 0; ok && k < ns; k++) {
            uint32_t mat = mesh_sections_material(sm, k), gi = 0;
            while (gi < ng && g[gi].material != mat) gi++;
            if (gi == ng) {
                if (ng < RMESH_MAX_SECTIONS) g[ng++].material = mat;
                else gi = ng - 1u; // (past the 8 slots: the last one's material)
            }
            ok = add_section(&g[gi], ids[k], rows, sm->uv_scale, info->pivot);
        }
    }
    MeshBuilt mb[RMESH_MAX_SECTIONS];
    memset(mb, 0, sizeof mb);
    uint32_t nb = 0;
    for (uint32_t k = 0; ok && k < ng; k++) {
        if (!g[k].n) continue;
        model_corners_uv2(g[k].c, g[k].n);
        if (!mesh_build_corners(g[k].c, g[k].n, true, &mb[nb])) {
            ok = false;
            break;
        }
        info->material[nb] = g[k].material, info->tris += g[k].n, nb++;
    }
    ok = ok && nb > 0;
    if (ok) {
        char dir[1024];
        snprintf(dir, sizeof dir, "%s", disk);
        char* s = strrchr(dir, '/');
        if (s) *s = 0, re_make_dirs(dir);
        ok = nb > 1 ? rmesh_write_sections(disk, mb, nb) : rmesh_write(disk, &mb[0]);
        if (ok) content_mesh_materials_set_disk(disk, info->material, nb);
    }
    info->sections = nb;
    for (uint32_t k = 0; k < RMESH_MAX_SECTIONS; k++) free(g[k].c), mesh_built_free(&mb[k]);
    info->ms = (re_time_seconds() - t0) * 1000.0;
    return ok;
}

Entity merge_actors_selected(Editor* ed, double now, MergeInfo* info, char* msg, size_t cap) {
    MergeInfo local;
    if (!info) info = &local;
    memset(info, 0, sizeof *info);
    World* w = &ed->world;
    uint32_t n = 0;
    Entity first = ENTITY_NONE;
    for (uint32_t i = 0; i < ed->nsel; i++)
        if (mergeable(w, ed->sel[i])) n++, first = first ? first : ed->sel[i];
    if (n < 2) {
        snprintf(msg, cap, "%s", TR("Merge Actors: select two or more Static Mesh actors."));
        return ENTITY_NONE;
    }
    // the new mesh's file: /Content/Meshes/Merged/SM_Merged_<first actor>[_k].rmesh
    const CName* nm = ecs_get(w, first, COMP_NAME);
    char base[96], clean[96];
    snprintf(base, sizeof base, "%s", nm && nm->text[0] ? nm->text : "Actor");
    size_t j = 0;
    for (const char* c = base; *c && j + 1 < sizeof clean; c++) clean[j++] = (*c == ' ' || *c == '/' || *c == '\\' || *c == ':' || *c == '.') ? '_' : *c;
    clean[j] = 0;
    char disk[1024];
    for (int k = 1; k < 1000; k++) {
        if (k == 1) snprintf(info->vpath, sizeof info->vpath, "/Content/Meshes/Merged/SM_Merged_%s.rmesh", clean);
        else snprintf(info->vpath, sizeof info->vpath, "/Content/Meshes/Merged/SM_Merged_%s_%d.rmesh", clean, k);
        snprintf(disk, sizeof disk, "%s%s", content_root(), info->vpath + 8);
        FILE* f = re_fopen(disk, "rb");
        if (!f) break;
        fclose(f);
    }
    if (!merge_build(w, ed->sel, ed->nsel, disk, info)) {
        snprintf(msg, cap, "%s", TR("Merge Actors: the meshes could not be written."));
        return ENTITY_NONE;
    }
    editor_undo_push(ed);
    const CStaticMesh* fs = ecs_get(w, first, COMP_STATIC_MESH);
    CStaticMesh look = *fs;
    Entity* gone = malloc(sizeof(Entity) * ed->nsel + 1u);
    uint32_t ngone = 0;
    for (uint32_t i = 0; gone && i < ed->nsel; i++)
        if (mergeable(w, ed->sel[i])) gone[ngone++] = ed->sel[i];
    editor_select_none(ed);
    for (uint32_t i = 0; i < ngone; i++) ecs_destroy(w, gone[i]);
    free(gone);
    Entity e = editor_spawn_shape(ed, SHAPE_CUBE, info->pivot, now);
    CStaticMesh* sm = e ? ecs_get(w, e, COMP_STATIC_MESH) : NULL;
    if (sm) {
        *sm = look; // (the first actor's look: shadows, outline, channels; its colors for a slot without a material)
        sm->mesh = render_mesh_id_of(info->vpath);
        sm->material = info->material[0], sm->uv_scale = 1.0f;
        memset(sm->slot_material, 0, sizeof sm->slot_material);
        for (uint32_t k = 1; k < info->sections && k < 8; k++) sm->slot_material[k - 1] = info->material[k];
        CName* cn = ecs_get(w, e, COMP_NAME);
        const char* f = strrchr(info->vpath, '/');
        if (cn) snprintf(cn->text, sizeof cn->text, "%.*s", (int)(strlen(f + 1) - 6), f + 1);
        editor_select(ed, e, SEL_REPLACE);
    }
    content_mark_dirty(); // (the new mesh listed; its viewer is not opened: content_created would, with old details before the reload)
    render_meshes_reload_async(ed->vk);
    ed->dirty = true;
    snprintf(msg, cap, TR("Merge Actors: %u actors into %s (%u triangles, %u materials), %.1f ms."), info->actors, info->vpath, info->tris, info->sections, info->ms);
    return e;
}

// --- the test ---

// Every Static Mesh triangle of ents in the world: the sum of their corners (cm) and their count
static void world_sum(World* w, const Entity* ents, uint32_t n, double sum[3], uint32_t* tris) {
    sum[0] = sum[1] = sum[2] = 0.0, *tris = 0;
    static const float zero[3] = { 0, 0, 0 };
    for (uint32_t i = 0; i < n; i++) {
        if (!ecs_alive(w, ents[i]) || !mergeable(w, ents[i])) continue;
        const CStaticMesh* sm = ecs_get(w, ents[i], COMP_STATIC_MESH);
        float rows[3][4];
        render_transform_rows(ecs_get(w, ents[i], COMP_TRANSFORM), rows);
        uint32_t ids[RMESH_MAX_SECTIONS], ns = render_mesh_sections(sm->mesh, ids, RMESH_MAX_SECTIONS);
        if (!ns) ids[0] = sm->mesh, ns = 1;
        for (uint32_t k = 0; k < ns; k++) {
            MGroup g = { 0 };
            add_section(&g, ids[k], rows, 1.0f, zero);
            for (uint32_t c = 0; c < g.n * 3u; c++)
                for (int q = 0; q < 3; q++) sum[q] += g.c[c].pos[q];
            *tris += g.n;
            free(g.c);
        }
    }
}

static uint32_t count_meshes(World* w) {
    uint32_t n = 0;
    for (uint32_t i = 1; i < w->slot_count; i++) {
        Entity e = ecs_entity_at(w, i);
        if (e && ecs_get(w, e, COMP_STATIC_MESH)) n++;
    }
    return n;
}

bool merge_actors_selftest(Editor* ed) {
    World* w = &ed->world;
    int fail = 0;
    char path[700];
    snprintf(path, sizeof path, "%s/Materials/M_Grid.rmat", content_root());
    Material* grid = mat_load(path);
    uint32_t mgrid = grid ? grid->hash : 0u;
    // three actors: two cubes with M_Grid (one turned 30 degrees and scaled), a sphere with no material
    const float at[3][3] = { { 0, 0, 50 }, { 300, 0, 50 }, { 0, 400, 100 } };
    Entity e[3];
    for (int i = 0; i < 3; i++) {
        e[i] = editor_spawn_shape(ed, i == 2 ? SHAPE_SPHERE : SHAPE_CUBE, at[i], 0.0);
        CStaticMesh* sm = e[i] ? ecs_get(w, e[i], COMP_STATIC_MESH) : NULL;
        if (sm) sm->material = i == 2 ? 0u : mgrid;
    }
    CTransform* t1 = ecs_get(w, e[1], COMP_TRANSFORM);
    if (t1) t1->rotation[1] = 30.0f, t1->scale[0] = 1.5f, t1->scale[2] = 2.0f;
    double s0[3], s1[3];
    uint32_t tri0, tri1;
    world_sum(w, e, 3, s0, &tri0);
    uint32_t meshes0 = count_meshes(w);
    editor_select(ed, e[0], SEL_REPLACE), editor_select(ed, e[1], SEL_ADD), editor_select(ed, e[2], SEL_ADD);
    MergeInfo info;
    char msg[512];
    Entity m = merge_actors_selected(ed, 0.0, &info, msg, sizeof msg);
    printf("[RealEngine] merge_actors: %s\n", msg);
    render_meshes_reload(ed->vk); // (the new file read now, not in the background)
    mesh_sections_update(w);
    uint32_t meshes1 = count_meshes(w);
    bool gone = !ecs_alive(w, e[0]) && !ecs_alive(w, e[1]) && !ecs_alive(w, e[2]);
    const CStaticMesh* sm = m ? ecs_get(w, m, COMP_STATIC_MESH) : NULL;
    uint32_t ids[RMESH_MAX_SECTIONS], ns = sm ? render_mesh_sections(sm->mesh, ids, RMESH_MAX_SECTIONS) : 0;
    world_sum(w, &m, 1, s1, &tri1);
    double err = 0.0;
    for (int q = 0; q < 3; q++) err = fmax(err, fabs(s1[q] - s0[q]) / fmax(fabs(s0[q]), 1000.0));
#define MCHK(c, what, got, want) do { bool ok_ = (c); printf("[RealEngine] merge_actors: %-44s %10.3f (expected %.3f) %s\n", what, (double)(got), (double)(want), ok_ ? "ok" : "FAIL"); if (!ok_) fail++; } while (0)
    MCHK(m != ENTITY_NONE && gone, "3 actors merged into 1 (originals removed)", gone, 1);
    MCHK(info.sections == 2 && ns == 2, "sections (one per material)", ns, 2);
    MCHK(sm && mesh_sections_material(sm, 0) == mgrid && mesh_sections_material(sm, 1) == 0u, "slot 0 M_Grid, slot 1 none", sm ? mesh_sections_material(sm, 0) == mgrid : 0, 1);
    MCHK(tri1 == tri0 && info.tris == tri0, "triangles kept", tri1, tri0);
    MCHK(err < 1e-4, "world positions kept (relative error)", err, 0);
    MCHK(!asset_viewer_state().open, "the Static Mesh viewer stays closed", asset_viewer_state().open, 0);
    MCHK(meshes1 + 1u == meshes0, "Static Mesh draws (3 -> owner + 1 piece)", meshes1, meshes0 - 1u);
    // undo: the three back, the merged one gone
    editor_undo(ed, 0.0);
    bool back = count_meshes(w) == meshes0;
    MCHK(back, "undo: the three actors back", count_meshes(w), meshes0);
    printf("[RealEngine] merge_actors: measure: %u actors, %u triangles merged and written in %.2f ms; their draws %u -> %u\n", info.actors, info.tris, info.ms,
           3u, 3u - (meshes0 - meshes1));
    if (!tool_modes_selftest(ed)) fail++;
    printf("[RealEngine] merge_actors: %s (%d failures)\n", fail ? "FAILED" : "PASSED", fail);
#undef MCHK
    return fail == 0;
}
