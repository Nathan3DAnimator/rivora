// (2026-11-26, Q23-1) --static-mesh-test (ctest static_mesh_editor, notas-dev/content-browser.md "Static Mesh Editor"):
// a bumpy grid of 8192 triangles made into 4 LODs; Screen Sizes 0.5 / 0.25 / 0.1 saved as the viewer saves them
// (.rlod version 3) and read by the renderer: the LOD picked at each screen size, just above and just below each
// threshold (the CPU picker runs the cull's own test); the asset's Simple Collision (sphere, then capsule) used by an
// actor of the mesh, the actor's own shape still winning; the settings read back the same; the viewer opened in ms.
#include "asset_viewer.h"
#include "components.h"
#include "content.h"
#include "editor.h"
#include "mesh_build.h"
#include "physics.h"
#include "platform.h"
#include "platform_files.h"
#include "render.h"

#include <math.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#define SMT_MESH "/Content/Q231Test/SM_Q231.rmesh"

bool static_mesh_editor_test(Editor* ed) {
    int fails = 0;
#define SFAIL(...) do { printf("[RealEngine] FAIL: static mesh editor: " __VA_ARGS__); printf("\n"); fails++; } while (0)
    char dir[1100], disk[1200];
    snprintf(dir, sizeof dir, "%s/Q231Test", content_root());
    re_make_dirs(dir);
    snprintf(disk, sizeof disk, "%s/SM_Q231.rmesh", dir);
    enum { N = 64 };
    GpuVertex* v = calloc((N + 1) * (N + 1), sizeof(GpuVertex));
    uint32_t* idx = malloc(sizeof(uint32_t) * N * N * 6);
    MeshBuilt mb;
    bool made = false;
    if (v && idx) {
        for (int y = 0; y <= N; y++)
            for (int x = 0; x <= N; x++) {
                GpuVertex* g = &v[y * (N + 1) + x];
                g->pos[0] = x * 100.0f / N - 50.0f, g->pos[1] = y * 100.0f / N - 50.0f, g->pos[2] = 6.0f * sinf(x * 0.31f) * cosf(y * 0.23f);
                g->uv[0] = (float)x / N, g->uv[1] = (float)y / N, g->uv2[0] = g->uv2[1] = -1.0f;
            }
        uint32_t ni = 0;
        for (int y = 0; y < N; y++)
            for (int x = 0; x < N; x++) {
                uint32_t a = y * (N + 1) + x, b = a + 1, c = a + N + 1, d = c + 1;
                idx[ni++] = a, idx[ni++] = b, idx[ni++] = d, idx[ni++] = a, idx[ni++] = d, idx[ni++] = c;
            }
        made = mesh_build_indexed(v, (N + 1) * (N + 1), idx, ni, false, false, &mb) && rmesh_write(disk, &mb);
        if (made) mesh_built_free(&mb);
    }
    free(v), free(idx);
    if (!made) {
        SFAIL("the test mesh wasn't written");
        return false;
    }
    char msg[240];
    AssetMeshBuild b;
    asset_mesh_settings_load(SMT_MESH, &b);
    b.lods = 4, b.percent[1] = 50.0f, b.percent[2] = 25.0f, b.percent[3] = 12.5f;
    double t0 = re_time_seconds();
    if (!asset_mesh_rebuild(SMT_MESH, &b, false, false, msg, sizeof msg)) SFAIL("the 4 LODs: %s", msg);
    double rebuild_ms = (re_time_seconds() - t0) * 1000.0;
    // the Screen Sizes and the Simple Collision, saved as the viewer saves them; the meshes read again
    asset_mesh_settings_load(SMT_MESH, &b);
    b.screen_size[1] = 0.5f, b.screen_size[2] = 0.25f, b.screen_size[3] = 0.1f, b.shape = COLSHAPE_SPHERE;
    asset_mesh_settings_save(SMT_MESH, &b);
    t0 = re_time_seconds();
    render_meshes_reload(ed->vk);
    double reload_ms = (re_time_seconds() - t0) * 1000.0;
    uint32_t id = render_mesh_id_of(SMT_MESH), tris[4] = { 0 };
    float err[4] = { 0 };
    uint32_t nl = render_mesh_lods(id, tris, err);
    float mn[3], mx[3];
    render_mesh_bounds(render_mesh_slot(id), mn, mx);
    float he[3] = { (mx[0] - mn[0]) * 0.5f, (mx[1] - mn[1]) * 0.5f, (mx[2] - mn[2]) * 0.5f };
    float rad = sqrtf(he[0] * he[0] + he[1] * he[1] + he[2] * he[2]);
    printf("[RealEngine] static mesh editor: %u LODs (%u / %u / %u / %u triangles) rebuilt in %.1f ms, meshes read again in %.1f ms, radius %.1f cm\n", nl,
           tris[0], tris[1], tris[2], tris[3], rebuild_ms, reload_ms, rad);
    if (nl != 4) SFAIL("%u LODs", nl);
    // the LOD at a screen size s (the bounds' diameter over a 1440-line screen): the distance that makes it, the focal
    // of that screen (720 px a unit of the view's tangent)
    static const struct { float s; uint32_t want; } C[] = { { 1.2f, 0 }, { 0.51f, 0 }, { 0.49f, 1 }, { 0.3f, 1 }, { 0.255f, 1 }, { 0.245f, 2 }, { 0.15f, 2 },
                                                            { 0.102f, 2 }, { 0.098f, 3 }, { 0.02f, 3 } };
    for (size_t k = 0; k < sizeof C / sizeof C[0]; k++) {
        float focal = RE_LOD_SCREEN_LINES * 0.5f, dist = rad / C[k].s + rad; // (the picker: radius over (distance - radius))
        uint32_t got = render_mesh_lod_for(id, 1.0f, dist, focal);
        printf("[RealEngine] static mesh editor: screen size %.3f (%.0f cm away): LOD %u (wanted %u)\n", C[k].s, dist, got, C[k].want);
        if (got != C[k].want) SFAIL("screen size %.3f: LOD %u, wanted %u", C[k].s, got, C[k].want);
    }
    // the collision: an actor of the mesh with no shape of its own takes the asset's; its own wins
    CStaticMesh sm;
    memset(&sm, 0, sizeof sm);
    sm.mesh = id;
    CTransform t = { { 0, 0, 0 }, { 0, 0, 0 }, { 1, 1, 1 }, 0 };
    CRigidBody rb;
    memset(&rb, 0, sizeof rb);
    const char* s1 = physics_shape_name(&sm, &t, &rb, false);
    rb.collision_shape = COLSHAPE_BOX;
    const char* s2 = physics_shape_name(&sm, &t, &rb, false);
    rb.collision_shape = COLSHAPE_AUTO;
    b.shape = COLSHAPE_CAPSULE;
    asset_mesh_settings_save(SMT_MESH, &b);
    render_meshes_reload(ed->vk);
    const char* s3 = physics_shape_name(&sm, &t, &rb, false);
    printf("[RealEngine] static mesh editor: collision: the asset's sphere -> %s, the actor's box -> %s, the asset's capsule -> %s\n", s1, s2, s3);
    if (strcmp(s1, "sphere") || strcmp(s2, "box") || strcmp(s3, "capsule")) SFAIL("the collision shapes");
    // read back the same
    AssetMeshBuild r;
    asset_mesh_settings_load(SMT_MESH, &r);
    if (r.screen_size[1] != 0.5f || r.screen_size[2] != 0.25f || r.screen_size[3] != 0.1f || r.shape != COLSHAPE_CAPSULE || r.lods != 4)
        SFAIL("the settings read back: %g %g %g shape %d lods %d", r.screen_size[1], r.screen_size[2], r.screen_size[3], r.shape, r.lods);
    // a version 2 file (no screen sizes, no shape): by the error, automatic
    {
        char side[1300];
        snprintf(side, sizeof side, "%s/.SM_Q231.rmesh.rlod", dir);
        FILE* f = re_fopen(side, "wb");
        if (f) fputs("{ \"version\": 2, \"lods\": 4, \"percent\": [100, 50, 25, 12.5], \"min_tris\": 64, \"smoothing\": 60, \"nanite\": -1, \"fallback\": 100, \"collision\": 0 }\n", f), fclose(f);
        render_meshes_reload(ed->vk);
        uint32_t t2[4];
        float e2[4];
        render_mesh_lods(id, t2, e2);
        const char* s4 = physics_shape_name(&sm, &t, &rb, false);
        printf("[RealEngine] static mesh editor: a version 2 .rlod: LOD 1 error %.3f cm (by the mesh: %.3f), collision %s\n", e2[1], err[1], s4);
        if (!strcmp(s4, "capsule") || !strcmp(s4, "sphere")) SFAIL("a version 2 file kept a shape: %s", s4);
    }
    // the viewer opened on it
    t0 = re_time_seconds();
    asset_viewer_open(SMT_MESH);
    double open_ms = (re_time_seconds() - t0) * 1000.0;
    asset_viewer_close();
    printf("[RealEngine] static mesh editor: the viewer opened in %.1f ms\n", open_ms);
    re_remove_tree(dir);
    render_meshes_reload(ed->vk);
    printf("[RealEngine] static mesh editor: %s\n", fails ? "FAILED" : "ok");
#undef SFAIL
    return !fails;
}
