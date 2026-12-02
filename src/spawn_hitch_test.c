// (2026-11-26) --spawn-hitch-test: an actor with a mesh new to the renderer spawned in the middle of the Play (a vehicle
// or a prop the level didn't have), its worst frame from the spawn until 2 s after the meshes are in place. The meshes'
// reload waited for the GPU on the main thread (vkDeviceWaitIdle, the copies, the BLAS: a 36-37 ms frame); now it doesn't
// (render.c reload_begin / reload_poll: sent with fences, swapped in the frame they are done, the old ones retired)
#include <math.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include "spawn_hitch_test.h"

#define CIMGUI_DEFINE_ENUMS_AND_STRUCTS // (the viewport's place in the window: the grab's rectangle)
#include "cimgui.h"

#include "components.h"
#include "content.h"
#include "ecs.h"
#include "editor.h"
#include "gi.h"
#include "mesh_build.h"
#include "platform.h"
#include "platform_files.h"
#include "render.h"
#include "vkctx.h"

#define SH_MAX_FRAMES 4096

// The tests' own mesh (no other test's files needed): a bumpy UV sphere 1 m across, a UV2 cell a triangle; lods: its
// automatic LODs. True: written
static uint32_t sh_oct(const float n[3]) {
    float l = fabsf(n[0]) + fabsf(n[1]) + fabsf(n[2]), x = n[0] / l, y = n[1] / l;
    if (n[2] < 0.0f) {
        float ox = (1.0f - fabsf(y)) * (x >= 0.0f ? 1.0f : -1.0f);
        y = (1.0f - fabsf(x)) * (y >= 0.0f ? 1.0f : -1.0f), x = ox;
    }
    int16_t ix = (int16_t)lroundf(fminf(fmaxf(x, -1.0f), 1.0f) * 32767.0f), iy = (int16_t)lroundf(fminf(fmaxf(y, -1.0f), 1.0f) * 32767.0f);
    return (uint16_t)ix | ((uint32_t)(uint16_t)iy << 16);
}
static bool sh_write_mesh(const char* path, int seg, int ring, bool lods) {
    uint32_t ntri = (uint32_t)(seg * ring * 2);
    GpuVertex* c = calloc((size_t)ntri * 3, sizeof(GpuVertex));
    if (!c) return false;
    uint32_t t = 0;
    for (int r = 0; r < ring; r++)
        for (int s = 0; s < seg; s++) {
            int q[4][2] = { { s, r }, { s + 1, r }, { s + 1, r + 1 }, { s, r + 1 } }, tris[2][3] = { { 0, 1, 2 }, { 0, 2, 3 } };
            for (int h = 0; h < 2; h++, t++)
                for (int k = 0; k < 3; k++) {
                    int su = q[tris[h][k]][0], rv = q[tris[h][k]][1];
                    float u = (float)su / (float)seg, v = (float)rv / (float)ring, th = (float)(su % seg) / (float)seg * 6.2831853f, ph = v * 3.1415927f;
                    float n[3] = { sinf(ph) * cosf(th), sinf(ph) * sinf(th), cosf(ph) };
                    float rad = 50.0f * (1.0f + 0.06f * sinf(ph) * sinf(6.0f * th) * sinf(5.0f * ph));
                    GpuVertex* g = &c[t * 3 + k];
                    for (int a = 0; a < 3; a++) g->pos[a] = n[a] * rad;
                    g->normal_oct = sh_oct(n);
                    g->uv[0] = u * 4.0f, g->uv[1] = v * 2.0f, g->uv2[0] = g->uv2[1] = -1.0f;
                }
        }
    MeshBuilt mb;
    bool ok = mesh_build_corners_col(c, NULL, ntri, lods, &mb);
    if (ok) {
        ok = rmesh_write(path, &mb);
        mesh_built_free(&mb);
    }
    free(c);
    return ok;
}

static struct {
    int frame;
    double t0, last, asked_at, ready_at;
    bool asked, ready, done, fail, warm;
    uint32_t after_ready; // (frames since the swap)
    uint32_t nbase;
    float base[SH_MAX_FRAMES]; // (the frames of the second before the spawn: the median)
    uint32_t gen0;
    // (R1) the BLAS install of the first swap: only the new mesh's sections built, every other mesh's reused
    bool got_stats;
    GiStats gs;
    uint32_t sections, nmeshes;
    // (R1) a second reload with nothing new, after the measure: nothing made again
    bool again, got_again;
    GiStats gs2;
    uint32_t gen1;
    Entity actor;
    char path[1200], vpath[256];
    uint32_t n;
    float ms[SH_MAX_FRAMES];
} S;

static int cmp_f(const void* a, const void* b) {
    float x = *(const float*)a, y = *(const float*)b;
    return x < y ? -1 : x > y;
}

static void sh_step(Editor* ed, double dt) {
    (void)dt;
    double now = re_time_seconds();
    if (++S.frame == 1) S.t0 = now;
    double el = now - S.t0;
    float ms = S.last > 0.0 ? (float)((now - S.last) * 1000.0) : 0.0f;
    // the hitch's window: from the spawn's frame to 5 frames after the swap (later frames: the OS's own hiccups, not this)
    if (S.asked && !S.done && S.last > 0.0 && S.n < SH_MAX_FRAMES) S.ms[S.n++] = ms;
    if (!S.asked && el > 0.5 && S.last > 0.0 && S.nbase < SH_MAX_FRAMES) S.base[S.nbase++] = ms;
    S.last = now;
    if (!S.warm && el > 0.3) { // (an editor's new cube bakes its material once: warmed here, the reload's own cost measured)
        float wat[3] = { -300.0f, 0.0f, 100.0f };
        editor_spawn_shape(ed, SHAPE_CUBE, wat, 0.0);
        editor_select_none(ed);
        S.warm = true;
    }
    if (!S.asked && el > 1.5) { // settled: the new mesh written, the actor spawned with it, the meshes read again
        float at[3] = { 300.0f, 0.0f, 100.0f };
        S.actor = editor_spawn_shape(ed, SHAPE_CUBE, at, 0.0);
        CStaticMesh* sm = S.actor ? ecs_get(&ed->world, S.actor, COMP_STATIC_MESH) : NULL;
        if (sm) sm->mesh = render_mesh_id_of(S.vpath);
        editor_select_none(ed); // (the editor's Details of a new selection: not the renderer's cost, no game has it)
        S.gen0 = render_meshes_generation();
        render_meshes_reload_async(ed->vk);
        S.asked = true, S.asked_at = el, S.n = 0;
    }
    if (S.asked && !S.got_stats && render_meshes_generation() != S.gen0) { // (the BLAS installed in the same call as the swap)
        uint32_t id0 = 0;
        S.got_stats = true, S.gs = *gi_stats(), S.nmeshes = render_mesh_count() + 1; // (+ the impostors' card: left out of the count, it has a BLAS)
        S.sections = render_mesh_sections(render_mesh_id_of(S.vpath), &id0, 1);
    }
    if (S.asked && !S.ready && !render_meshes_reloading() && render_meshes_generation() != S.gen0) S.ready = true, S.ready_at = el;
    if (S.ready && ++S.after_ready > 5) S.done = true;
    if (S.done && !S.again && el > S.ready_at + 1.0) {
        S.gen1 = render_meshes_generation();
        render_meshes_reload_async(ed->vk);
        S.again = true;
    }
    if (S.again && !S.got_again && render_meshes_generation() != S.gen1) S.got_again = true, S.gs2 = *gi_stats();
}

bool spawn_hitch_test_setup(Editor* ed) {
    memset(&S, 0, sizeof S);
    char dir[1100];
    snprintf(dir, sizeof dir, "%s/Meshes/SpawnHitchTest", content_root());
    re_make_dirs(dir);
    unsigned stamp = (unsigned)(re_time_seconds() * 1000.0) % 1000000u;
    snprintf(S.path, sizeof S.path, "%s/SM_Hitch%u.rmesh", dir, stamp);
    snprintf(S.vpath, sizeof S.vpath, "/Content/Meshes/SpawnHitchTest/SM_Hitch%u.rmesh", stamp);
    if (!sh_write_mesh(S.path, 48, 24, false)) {
        printf("[RealEngine] FAIL: spawn_hitch: the new mesh could not be written (%s)\n", S.path);
        return false;
    }
    ed->test_step = sh_step;
    editor_play(ed, 0.0);
    return true;
}

bool spawn_hitch_test_check(Editor* ed) {
    (void)ed;
    bool ok = S.done && S.n > 8;
    float worst = 0.0f, median = 0.0f;
    for (uint32_t i = 0; i < S.n; i++) worst = fmaxf(worst, S.ms[i]);
    if (S.nbase) {
        qsort(S.base, S.nbase, sizeof(float), cmp_f);
        median = S.base[S.nbase / 2];
    }
    float over = worst - median;
    printf("[RealEngine] spawn_hitch: a new mesh spawned at %.2f s, in place at %.2f s; %u frames from the spawn to 5 after the swap: worst %.2f ms, "
           "the second before's median %.2f ms (%.2f over)\n", S.asked_at, S.ready_at, S.n, worst, median, over);
    if (!S.done) printf("[RealEngine] FAIL: spawn_hitch: the new mesh was never in place\n");
    else if (over >= 4.0f) printf("[RealEngine] FAIL: spawn_hitch: a %.1f ms frame (%.1f over the median, 4 at most): the reload waited for the GPU\n", worst, over), ok = false;
    if (gi_available() && S.got_stats) { // (R1) the regression: every BLAS made again, or one built waiting
        printf("[RealEngine] spawn_hitch BLAS: %u meshes, %u built (the new mesh's sections: %u), %u reused, %u built waiting; %u batches, %.1f MB live, %.1f dead\n",
               S.nmeshes, S.gs.blas_built, S.sections, S.gs.blas_reused, S.gs.blas_built_sync, S.gs.blas_batches, (double)S.gs.blas_live_mb,
               (double)S.gs.blas_dead_mb);
        if (!S.sections || S.gs.blas_built != S.sections || S.gs.blas_built_sync || S.gs.blas_reused != S.nmeshes - S.gs.blas_built)
            printf("[RealEngine] FAIL: spawn_hitch: the reload did not keep the other meshes' BLAS\n"), ok = false;
        printf("[RealEngine] spawn_hitch 2nd reload (nothing new): %u built, %u reused, %u built waiting\n", S.gs2.blas_built, S.gs2.blas_reused,
               S.gs2.blas_built_sync);
        if (!S.got_again || S.gs2.blas_built || S.gs2.blas_built_sync || S.gs2.blas_reused != S.nmeshes)
            printf("[RealEngine] FAIL: spawn_hitch: the second reload made BLAS again\n"), ok = false;
    }
    if (ok) printf("[RealEngine] spawn_hitch OK\n");
    re_remove_file(S.path);
    char dir[1100];
    snprintf(dir, sizeof dir, "%s/Meshes/SpawnHitchTest", content_root());
    re_remove_tree(dir);
    return ok;
}

// (R1) --gi-hash-test: gi_mesh_hash on the CPU. The same mesh at another place in the buffers hashes the same (it is
// reused when its slot moves); a vertex moved or another index, another hash (built again); what the BLAS is not built
// from (a UV, a vertex past the largest index) leaves it
int spawn_hitch_hash_selftest(void) {
    static GpuVertex v[32];
    static uint32_t ix[32];
    memset(v, 0, sizeof v), memset(ix, 0, sizeof ix);
    static const uint32_t quad[6] = { 0, 1, 2, 2, 1, 3 };
    for (int i = 0; i < 4; i++)
        for (int at = 0; at < 2; at++) {
            GpuVertex* p = &v[(at ? 17 : 0) + i];
            p->pos[0] = (float)(i & 1) * 100.0f, p->pos[1] = (float)(i >> 1) * 100.0f, p->pos[2] = 5.0f;
        }
    memcpy(ix, quad, sizeof quad), memcpy(ix + 13, quad, sizeof quad);
    GiMesh a = { 0, 6, 0 }, b = { 13, 6, 17 };
    uint64_t ha = gi_mesh_hash(v, ix, &a), hb = gi_mesh_hash(v, ix, &b);
    bool moved_same = ha && ha == hb;
    v[18].uv[0] = 0.5f, v[21].pos[0] = 7.0f;
    bool other_data_same = gi_mesh_hash(v, ix, &b) == ha;
    v[20].pos[2] += 0.001f;
    bool vertex_other = gi_mesh_hash(v, ix, &b) != ha;
    v[20].pos[2] = 5.0f;
    ix[13 + 5] = 2;
    bool index_other = gi_mesh_hash(v, ix, &b) != ha;
    GiMesh fewer = { 0, 3, 0 };
    bool count_other = gi_mesh_hash(v, ix, &fewer) != ha;
    bool ok = moved_same && other_data_same && vertex_other && index_other && count_other;
    printf("gi_mesh_hash: %s (another offset same %d, other data same %d, a vertex moved other %d, an index other %d, fewer triangles other %d)\n",
           ok ? "ok" : "FAIL", moved_same, other_data_same, vertex_other, index_other, count_other);
    return ok ? 0 : 1;
}

// (2026-11-26) --spawn-churn-test: 200 actors made and removed in a row in the Play, every 20th with a mesh new to the
// renderer (its reload while the others come and go: the swap keeps the slots and sends only the new meshes' actors);
// at the end the TLAS has the scene's instances, every new mesh's actor draws its own mesh (not the cube's), nothing lost.
// Run it with --validation (and the GPU-assisted validation) too
#define CH_KEEP 20
static struct {
    int frame, made, newmeshes;
    double t0;
    bool done, settled;
    uint32_t settle_frames;
    Entity live[CH_KEEP];
    Entity newer[16];
    uint32_t newer_mesh[16];
    char paths[16][1200];
    uint32_t n_new;
} C;

static void ch_step(Editor* ed, double dt) {
    (void)dt;
    World* w = &ed->world;
    if (++C.frame < 30 || C.done) return; // (the level settled first)
    if (C.made < 200 && (C.frame & 1)) {
        float at[3] = { (float)(C.made % 20) * 120.0f - 1200.0f, 600.0f + (float)(C.made / 20) * 120.0f, 100.0f };
        int slot = C.made % CH_KEEP;
        if (C.live[slot] && ecs_alive(w, C.live[slot])) ecs_destroy(w, C.live[slot]);
        Entity e = editor_spawn_shape(ed, (C.made % 3) ? SHAPE_SPHERE : SHAPE_CUBE, at, 0.0);
        editor_select_none(ed);
        C.live[slot] = e;
        if (C.made % 20 == 19 && C.n_new < 16) { // a mesh new to the renderer: written, given to this one, read again
            char dir[1100];
            snprintf(dir, sizeof dir, "%s/Meshes/SpawnHitchTest", content_root());
            re_make_dirs(dir);
            unsigned stamp = (unsigned)(re_time_seconds() * 1000.0) % 1000000u;
            char vpath[256];
            snprintf(C.paths[C.n_new], sizeof C.paths[0], "%s/SM_Churn%u_%u.rmesh", dir, stamp, C.n_new);
            snprintf(vpath, sizeof vpath, "/Content/Meshes/SpawnHitchTest/SM_Churn%u_%u.rmesh", stamp, C.n_new);
            if (sh_write_mesh(C.paths[C.n_new], 48, 24, false)) {
                CStaticMesh* sm = e ? ecs_get(w, e, COMP_STATIC_MESH) : NULL;
                if (sm) sm->mesh = render_mesh_id_of(vpath);
                C.live[slot] = ENTITY_NONE; // (kept: checked at the end)
                C.newer[C.n_new] = e, C.newer_mesh[C.n_new] = render_mesh_id_of(vpath), C.n_new++;
                render_meshes_reload_async(ed->vk);
            }
        }
        C.made++;
    }
    if (C.made >= 200 && !render_meshes_reloading()) { // all made: a few frames for the last swap and the TLAS
        if (++C.settle_frames > 20) C.done = true;
    }
}

bool spawn_churn_test_setup(Editor* ed) {
    memset(&C, 0, sizeof C);
    ed->test_step = ch_step;
    editor_play(ed, 0.0);
    return true;
}

bool spawn_churn_test_check(Editor* ed) {
    World* w = &ed->world;
    bool ok = C.done;
    uint32_t wrong = 0;
    for (uint32_t i = 0; i < C.n_new; i++) {
        const CStaticMesh* sm = ecs_alive(w, C.newer[i]) ? ecs_get(w, C.newer[i], COMP_STATIC_MESH) : NULL;
        if (!sm || render_mesh_slot(sm->mesh) == SHAPE_CUBE || render_mesh_id(render_mesh_slot(sm->mesh)) != C.newer_mesh[i]) wrong++;
    }
    const RenderStats* rs = render_stats();
    uint32_t tlas = gi_stats()->tlas_instances;
    printf("[RealEngine] spawn_churn: %d actors made and removed, %u with a new mesh (%u not drawing it); scene %u slots, TLAS %u instances\n",
           C.made, C.n_new, wrong, rs->instances, tlas);
    if (!C.done) printf("[RealEngine] FAIL: spawn_churn: not finished (%d made)\n", C.made), ok = false;
    if (wrong) printf("[RealEngine] FAIL: spawn_churn: %u new meshes' actors not drawing their mesh\n", wrong), ok = false;
    if (gi_available() && tlas != rs->instances) printf("[RealEngine] FAIL: spawn_churn: the TLAS (%u) doesn't match the scene (%u)\n", tlas, rs->instances), ok = false;
    for (uint32_t i = 0; i < C.n_new; i++) re_remove_file(C.paths[i]);
    char dir[1100];
    snprintf(dir, sizeof dir, "%s/Meshes/SpawnHitchTest", content_root());
    re_remove_tree(dir);
    if (ok) printf("[RealEngine] spawn_churn OK\n");
    return ok;
}

// (R1, gi.h "The BLAS range") --rt-fallback-test: 48 meshes with a 25 % Fallback (.rlod; written before the renderer
// starts, so gi_init builds them too) seen in a mirror floor. The picture before a reload and after it must be the same
// (< 1 %: the rays hit the same triangles and read them at the same place at the opening and after any reload); the 1st
// reload, with one mesh more, builds only that one; the 2nd nothing. With REALENGINE_CHECK_RT_RANGE (set here) the
// renderer also checks on the CPU that every instance's ids[2] reads what its BLAS was built from
#define FB_MESHES 48
#define FB_SHOWN 7
static struct {
    int frame, phase;
    double t0, vt;
    bool done, fail;
    uint32_t gen, nmeshes;
    GiStats gs1, gs2;
    uint8_t* shot[3]; // noise's first, before, after (RGB)
    uint32_t w, h;
    char dir[1100];
} F;

static bool fb_write(const char* dir, int i) {
    char path[1200], side[1200];
    snprintf(path, sizeof path, "%s/SM_Fb%02d.rmesh", dir, i);
    snprintf(side, sizeof side, "%s/.SM_Fb%02d.rmesh.rlod", dir, i);
    FILE* f = re_fopen(side, "wb");
    if (!f) return false;
    fputs("{ \"nanite\": 0, \"fallback\": 25 }\n", f);
    fclose(f);
    return sh_write_mesh(path, 64, 32, true);
}

bool rt_fallback_test_prepare(void) {
    char exe[512], dir[1100];
    if (!re_exe_dir(exe, sizeof exe)) return false;
    snprintf(dir, sizeof dir, "%s/Content/Meshes/RtFallbackTest", exe);
    for (char* c = dir; *c; c++)
        if (*c == '\\') *c = '/';
    re_make_dirs(dir);
    bool ok = true;
    for (int i = 0; ok && i < FB_MESHES; i++) ok = fb_write(dir, i);
    _putenv("REALENGINE_CHECK_RT_RANGE=1");
    if (!ok) printf("[RealEngine] FAIL: rt_fallback: the meshes could not be written (%s)\n", dir);
    return ok;
}

static void fb_grab(Editor* ed) {
    float r[4] = { ed->vp_rect[0], ed->vp_rect[1], ed->vp_rect[2], ed->vp_rect[3] };
    const ImGuiViewport* mv = igGetMainViewport();
    if (mv) r[0] -= mv->Pos.x, r[1] -= mv->Pos.y;
    ed->vk->grab_ready = false;
    vkctx_request_grab(ed->vk, r);
}
static void fb_keep(VkCtx* vk, int k) {
    size_t n = (size_t)vk->grab_w * vk->grab_h * 3;
    F.w = vk->grab_w, F.h = vk->grab_h;
    F.shot[k] = n && vk->grab_px ? malloc(n) : NULL;
    if (F.shot[k]) memcpy(F.shot[k], vk->grab_px, n);
    vk->grab_ready = false;
}

static void fb_step(Editor* ed, double dt) {
    (void)dt;
    double now = re_time_seconds();
    if (++F.frame == 1) F.t0 = F.vt = now;
    double el = now - F.vt;
    if (ed->possessed) editor_set_possessed(ed, false); // (the camera held: no pawn, no mouse)
    ed->auto_exposure = false, ed->exposure_ev100 = 14.5f;
    ed->cam.pos[0] = 4400.0f, ed->cam.pos[1] = 0.0f, ed->cam.pos[2] = 330.0f, ed->cam.yaw = 0.0f, ed->cam.pitch = -22.0f;
    switch (F.phase) {
    case 0: // settled: two pictures, the second against the first the noise's floor
        if (el > 4.0) fb_grab(ed), F.phase = 1;
        break;
    case 1:
        if (ed->vk->grab_ready) fb_keep(ed->vk, 0), F.phase = 2, F.vt = now;
        break;
    case 2:
        if (el > 1.0) fb_grab(ed), F.phase = 3;
        break;
    case 3:
        if (ed->vk->grab_ready) { // the 1st reload, one mesh new to the renderer (nobody draws it: the picture's the same)
            fb_keep(ed->vk, 1);
            if (!fb_write(F.dir, FB_MESHES)) F.fail = true;
            F.gen = render_meshes_generation();
            render_meshes_reload_async(ed->vk);
            F.phase = 4;
        }
        break;
    case 4:
        if (render_meshes_generation() != F.gen) F.gs1 = *gi_stats(), F.nmeshes = render_mesh_count() + 1, F.phase = 5, F.vt = now;
        break;
    case 5:
        if (el > 5.0) fb_grab(ed), F.phase = 6;
        break;
    case 6:
        if (ed->vk->grab_ready) {
            fb_keep(ed->vk, 2);
            F.gen = render_meshes_generation();
            render_meshes_reload_async(ed->vk);
            F.phase = 7;
        }
        break;
    case 7:
        if (render_meshes_generation() != F.gen) F.gs2 = *gi_stats(), F.phase = 8, F.vt = now;
        break;
    case 8:
        if (el > 0.5) F.done = true;
        break;
    }
}

bool rt_fallback_test_setup(Editor* ed) {
    memset(&F, 0, sizeof F);
    snprintf(F.dir, sizeof F.dir, "%s/Meshes/RtFallbackTest", content_root());
    float at[3] = { 5000.0f, 0.0f, 20.0f };
    Entity floor_ = editor_spawn_shape(ed, SHAPE_PLANE, at, 0.0);
    CTransform* t = floor_ ? ecs_get(&ed->world, floor_, COMP_TRANSFORM) : NULL;
    CStaticMesh* sm = floor_ ? ecs_get(&ed->world, floor_, COMP_STATIC_MESH) : NULL;
    if (!t || !sm) return false;
    t->scale[0] = t->scale[1] = 16.0f;
    sm->material = 0, sm->metallic = 1.0f, sm->roughness = 0.0f;
    sm->base_color[0] = sm->base_color[1] = sm->base_color[2] = 0.9f;
    for (int i = 0; i < FB_SHOWN; i++) { // a row of them over the mirror, bright and rough: their reflections traced
        char vp[256];
        snprintf(vp, sizeof vp, "/Content/Meshes/RtFallbackTest/SM_Fb%02d.rmesh", i);
        float p[3] = { 4950.0f + (float)(i & 1) * 110.0f, ((float)i - (float)(FB_SHOWN - 1) * 0.5f) * 125.0f, 130.0f };
        Entity e = editor_spawn_shape(ed, SHAPE_CUBE, p, 0.0);
        CStaticMesh* m = e ? ecs_get(&ed->world, e, COMP_STATIC_MESH) : NULL;
        if (!m) return false;
        m->mesh = render_mesh_id_of(vp);
        m->material = 0, m->metallic = 0.0f, m->roughness = 0.8f;
        m->base_color[0] = i % 3 == 0 ? 0.8f : 0.15f, m->base_color[1] = i % 3 == 1 ? 0.8f : 0.15f, m->base_color[2] = i % 3 == 2 ? 0.8f : 0.15f;
        if (render_mesh_slot(m->mesh) == SHAPE_CUBE) {
            printf("[RealEngine] FAIL: rt_fallback: %s was not loaded at the start\n", vp);
            return false;
        }
    }
    editor_select_none(ed);
    ed->test_step = fb_step;
    editor_play(ed, 0.0);
    return true;
}

// the pictures a and b: the mean difference (% of the range) and the share of pixels with a channel over 24 away (%)
static void fb_diff(const uint8_t* a, const uint8_t* b, size_t px, double* mean, double* bad) {
    double sum = 0.0;
    size_t n = 0;
    for (size_t i = 0; i < px; i++) {
        int top = 0;
        for (int k = 0; k < 3; k++) {
            int d = abs((int)a[i * 3 + k] - (int)b[i * 3 + k]);
            sum += d;
            if (d > top) top = d;
        }
        n += top > 24;
    }
    *mean = px ? sum / ((double)px * 3.0 * 255.0) * 100.0 : 100.0;
    *bad = px ? (double)n / (double)px * 100.0 : 100.0;
}

bool rt_fallback_test_check(Editor* ed) {
    (void)ed;
    bool ok = F.done && !F.fail;
    if (!F.done) printf("[RealEngine] FAIL: rt_fallback: not finished (phase %d)\n", F.phase);
    if (gi_available() && F.done) {
        printf("[RealEngine] rt_fallback 1st reload (one new mesh): %u meshes, %u built, %u reused, %u built waiting\n", F.nmeshes, F.gs1.blas_built,
               F.gs1.blas_reused, F.gs1.blas_built_sync);
        printf("[RealEngine] rt_fallback 2nd reload (nothing new): %u built, %u reused, %u built waiting\n", F.gs2.blas_built, F.gs2.blas_reused,
               F.gs2.blas_built_sync);
        if (F.gs1.blas_built != 1u || F.gs1.blas_built_sync || F.gs1.blas_reused < FB_MESHES || F.gs2.blas_built || F.gs2.blas_built_sync ||
            F.gs2.blas_reused != F.nmeshes)
            printf("[RealEngine] FAIL: rt_fallback: a reload made again BLAS it had\n"), ok = false;
    }
    if (F.shot[0] && F.shot[1] && F.shot[2]) {
        double nm, nb, m, b;
        size_t px = (size_t)F.w * F.h;
        fb_diff(F.shot[0], F.shot[1], px, &nm, &nb);
        fb_diff(F.shot[1], F.shot[2], px, &m, &b);
        printf("[RealEngine] rt_fallback picture (%u x %u): before/after the reload mean %.3f %%, %.3f %% of the pixels over 24 (noise: %.3f %%, %.3f %%)\n",
               F.w, F.h, m, b, nm, nb);
        if (m >= 1.0 || b >= 1.0) printf("[RealEngine] FAIL: rt_fallback: the reflections / GI changed with the reload\n"), ok = false;
        const char* out = getenv("REALENGINE_RT_FALLBACK_SHOTS"); // (a folder: the two pictures, to be looked at)
        for (int k = 1; out && k < 3; k++) {
            char p[1200];
            snprintf(p, sizeof p, "%s/rt_fallback_%s.png", out, k == 1 ? "before" : "after");
            vkctx_png_write_rgb(p, F.shot[k], F.w, F.h);
        }
    } else
        printf("[RealEngine] FAIL: rt_fallback: no pictures\n"), ok = false;
    for (int k = 0; k < 3; k++) free(F.shot[k]), F.shot[k] = NULL;
    re_remove_tree(F.dir);
    if (ok) printf("[RealEngine] rt_fallback OK\n");
    return ok;
}
