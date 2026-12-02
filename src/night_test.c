// (2026-11-26, lote 1 terror) The terror lane's tests (--night-test <mode>; notas-dev/plugins-genero.md):
//   capture (N7, scene_capture.h): a camera's picture on a screen (Examples/M_Screen). Three capturing cameras: Cam1 on
//     the screen in front of the view (rendered at its rate, the screen marks it seen), Cam2 on no screen and Cam3 on a
//     screen behind the view (each one picture, then nothing); the screens trade places: Cam3's in view, Cam1's not
//     (Cam3 renders, Cam1 stops); the budget at 1 a frame with two due every frame: never more than 1, both served. The
//     GPU's time of the captures (the per-pass timing, "Scene Capture") printed and kept under its budget.
#include "night_test.h"

#include <math.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include "components.h"
#include "content.h"
#include "ecs.h"
#include "editor.h"
#include "material.h"
#include "platform.h"
#include "scene_capture.h"
#include "gameplay_tags.h"
#include "interaction.h"
#include "plugins.h"
#include "plugin_api.h"
#include "blueprint.h"
#include "render.h"
#include "ui_widget.h"
#include "widget_world.h"
#include "platform_files.h"
#include "vkctx.h"

enum { M_CAPTURE = 1, M_WIDGET, M_NIGHT };

static struct {
    int mode;
    bool fail, done;
    int frame, phase;
    double t0;
    // capture
    Entity cam[3], screen[2];
    int slot[3];
    uint32_t r_phase1[3], r_phase2[3], r_phase3[3], max_per_frame, seen1;
    double gpu_ms, gpu_frames;
    // widget
    Entity panel;
    float pc[3], pax[3], pay[3]; // the plane's center and its local axes (scaled: a local cm each)
    int wphase;
    double wt;
    uint32_t clicks, clicks_off, drawn_at_hover;
    bool hovered_ok, widget_node_ok, side_ok;
    float side_px[2];
    float hover_px[2];
    // night
    Entity clock, grid, monitor, door[2], anim[2];
    int nphase;
    double nt;
    bool frozen_ok, moved_after, won1, attacked1, out2, opened2, attacked2, lost2;
    uint32_t moves_watched[2], frozen_watched[2], blocked1[2], hour_at_attack, closes1;
    float power_end1, power_at_out;
    double out_at, attack_at;
} T;

#define CHECK(c, ...) do { if (!(c)) { printf("[RealEngine] FAIL: night_test: " __VA_ARGS__); printf("\n"); T.fail = true; } } while (0)

static Entity actor(World* w, uint64_t extra, const char* name, float x, float y, float z) {
    Entity e = ecs_create(w, COMP_BIT(COMP_NAME) | COMP_BIT(COMP_TRANSFORM) | extra);
    if (!e) return e;
    snprintf(((CName*)ecs_get(w, e, COMP_NAME))->text, RE_NAME_MAX, "%s", name);
    CTransform* t = ecs_get(w, e, COMP_TRANSFORM);
    t->location[0] = x, t->location[1] = y, t->location[2] = z, t->flags = MOBILITY_STATIC;
    t->scale[0] = t->scale[1] = t->scale[2] = 1.0f;
    return e;
}
static Entity box(World* w, const char* name, int shape, float x, float y, float z, float sx, float sy, float sz, float r, float g, float b, uint32_t mat) {
    Entity e = actor(w, COMP_BIT(COMP_STATIC_MESH), name, x, y, z);
    if (!e) return e;
    CTransform* t = ecs_get(w, e, COMP_TRANSFORM);
    t->scale[0] = sx, t->scale[1] = sy, t->scale[2] = sz;
    CStaticMesh* m = ecs_get(w, e, COMP_STATIC_MESH);
    m->mesh = (uint32_t)shape, m->material = mat, m->uv_scale = 1.0f, m->roughness = 0.6f, m->cast_shadow = 1;
    m->base_color[0] = r, m->base_color[1] = g, m->base_color[2] = b;
    return e;
}
static Entity camera(World* w, const char* name, float x, float y, float z, float yaw) {
    Entity e = actor(w, COMP_BIT(COMP_CAMERA), name, x, y, z);
    if (!e) return e;
    ((CTransform*)ecs_get(w, e, COMP_TRANSFORM))->rotation[1] = yaw;
    CCamera* c = ecs_get(w, e, COMP_CAMERA);
    c->fov_deg = 80.0f;
    return e;
}
static uint32_t screen_material(void) {
    char p[1200];
    snprintf(p, sizeof p, "%s/Materials/Examples/M_Screen.rmat", content_root());
    Material* m = mat_load(p);
    return m ? m->hash : 0u;
}
// a floor, a sun and a sky
static void world_base(Editor* ed) {
    World* w = &ed->world;
    ecs_shutdown(w);
    ecs_init(w);
    ed->selected = ENTITY_NONE;
    box(w, "Floor", SHAPE_CUBE, 0, 0, -50, 60, 60, 1, 0.5f, 0.5f, 0.5f, 0);
    Entity s = actor(w, COMP_BIT(COMP_LIGHT), "Sun", 0, 0, 2000);
    CLight* sl = ecs_get(w, s, COMP_LIGHT);
    sl->type = LIGHT_DIRECTIONAL, sl->intensity = 4000.0f, sl->cast_shadows = 1, sl->color[0] = sl->color[1] = sl->color[2] = 1.0f;
    CTransform* st = ecs_get(w, s, COMP_TRANSFORM);
    st->rotation[0] = -45.0f, st->rotation[1] = 30.0f;
    Entity k = actor(w, COMP_BIT(COMP_LIGHT), "Sky", 0, 0, 1900);
    CLight* kl = ecs_get(w, k, COMP_LIGHT);
    kl->type = LIGHT_SKY, kl->intensity = 1.0f, kl->color[0] = kl->color[1] = kl->color[2] = 1.0f;
}

// --- capture (N7) ---
static bool cap_setup(Editor* ed) {
    World* w = &ed->world;
    uint32_t mat = screen_material();
    CHECK(mat, "Examples/M_Screen.rmat could not be read");
    if (!mat) return false;
    // what Cam1 sees (a red ball and a blue box ahead of it), Cam2 and Cam3 elsewhere
    box(w, "Ball", SHAPE_SPHERE, 1500, 0, 60, 1.2f, 1.2f, 1.2f, 0.8f, 0.05f, 0.03f, 0);
    box(w, "BlueBox", SHAPE_CUBE, 1500, 220, 50, 1, 1, 1, 0.05f, 0.1f, 0.8f, 0);
    T.cam[0] = camera(w, "Cam1", 900, 0, 120, 0.0f);
    T.cam[1] = camera(w, "Cam2", 900, 800, 120, 90.0f);
    T.cam[2] = camera(w, "Cam3", -900, 0, 120, 180.0f);
    // the screens: one ahead of the view, one behind it (a thin box, its -X face to the view)
    T.screen[0] = box(w, "Screen1", SHAPE_CUBE, 0, 0, 150, 0.04f, 1.6f, 0.9f, 1, 1, 1, mat);
    T.screen[1] = box(w, "Screen3", SHAPE_CUBE, -700, 0, 150, 0.04f, 1.6f, 0.9f, 1, 1, 1, mat);
    for (int i = 0; i < 2; i++) ((CTransform*)ecs_get(w, T.screen[i], COMP_TRANSFORM))->flags = MOBILITY_MOVABLE; // (moved in phase 2)
    ed->cam.pos[0] = -300.0f, ed->cam.pos[1] = 0.0f, ed->cam.pos[2] = 150.0f;
    ed->cam.yaw = 0.0f, ed->cam.pitch = 0.0f;
    return true;
}
static void cap_step(Editor* ed, double el) {
    World* w = &ed->world;
    const SceneCaptureStats* s = scene_capture_stats();
    if (T.phase == 0) { // (the screens' material compiles in the background: shown once it can be)
        bool a = scene_capture_show(w, T.screen[0], T.cam[0]), b = scene_capture_show(w, T.screen[1], T.cam[2]);
        if (!a || !b) {
            CHECK(el < 8.0, "Screen1 / Screen3 are not screens (their material's Capture: %d %d)", a, b);
            if (T.fail) T.done = true;
            return;
        }
        scene_capture_set_camera(w, T.cam[1], 256, 10.0f);
        T.t0 = re_time_seconds(); // (the phases from now)
        for (int i = 0; i < 3; i++) T.slot[i] = scene_capture_slot(w, T.cam[i]);
        CHECK(T.slot[0] >= 0 && T.slot[1] >= 0 && T.slot[2] >= 0, "a camera has no slot (%d %d %d)", T.slot[0], T.slot[1], T.slot[2]);
        vkctx_pass_timing(true);
        vkctx_pass_stats_reset();
        T.phase = 1;
        return;
    }
    if (T.phase == 0 || T.slot[0] < 0 || T.slot[1] < 0 || T.slot[2] < 0) return;
    if (s->rendered > T.max_per_frame && T.phase == 3) T.max_per_frame = s->rendered;
    if (T.phase == 1) {
        if (s->seen >> T.slot[0] & 1u) T.seen1++;
        if (el >= 4.0) { // its GPU time while one capture runs at 15 a second
            const GpuPassStat* ps;
            uint32_t n = vkctx_pass_stats(&ps, NULL);
            for (uint32_t i = 0; i < n; i++)
                if (!strcmp(ps[i].name, "Scene Capture")) T.gpu_ms = ps[i].frames ? ps[i].ms / ps[i].frames : 0.0, T.gpu_frames = ps[i].frames;
            for (int i = 0; i < 3; i++) T.r_phase1[i] = s->renders[T.slot[i]];
            // the screens trade places: Screen3 ahead of the view, Screen1 behind it
            CTransform* a = ecs_get(w, T.screen[0], COMP_TRANSFORM);
            CTransform* b = ecs_get(w, T.screen[1], COMP_TRANSFORM);
            float tmp = a->location[0];
            a->location[0] = b->location[0], b->location[0] = tmp;
            ecs_touch(w, T.screen[0]), ecs_touch(w, T.screen[1]);
            T.phase = 2;
        }
    } else if (T.phase == 2) {
        if (el >= 7.0) {
            for (int i = 0; i < 3; i++) T.r_phase2[i] = s->renders[T.slot[i]];
            // the budget: Cam2 always, Cam3 shown, both due every frame; one a frame
            CCamera* c2 = ecs_get(w, T.cam[1], COMP_CAMERA);
            c2->capture_flags |= SCAP_ALWAYS, c2->capture_hz = 0.0f;
            ((CCamera*)ecs_get(w, T.cam[2], COMP_CAMERA))->capture_hz = 0.0f;
            scene_capture_set_budget(1);
            T.phase = 3;
        }
    } else if (T.phase == 3) {
        if (el >= 9.0) {
            for (int i = 0; i < 3; i++) T.r_phase3[i] = s->renders[T.slot[i]];
            scene_capture_set_budget(0);
            vkctx_pass_timing(false);
            T.phase = 4, T.done = true;
        }
    }
}
static void cap_check(void) {
    uint32_t c1 = T.r_phase1[0], c2 = T.r_phase1[1], c3 = T.r_phase1[2];
    printf("[RealEngine] night_test capture: phase 1 renders %u %u %u (seen %u frames), phase 2 %u %u %u, phase 3 %u %u %u, max %u a frame; "
           "GPU %.3f ms a capture frame (%.0f frames, 320x180)\n",
           c1, c2, c3, T.seen1, T.r_phase2[0], T.r_phase2[1], T.r_phase2[2], T.r_phase3[0], T.r_phase3[1], T.r_phase3[2], T.max_per_frame, T.gpu_ms, T.gpu_frames);
    CHECK(T.seen1 > 30, "Screen1 did not mark Cam1 as seen (%u frames)", T.seen1);
    CHECK(c1 >= 30 && c1 <= 62, "Cam1 was not rendered at its rate (15/s for ~4 s: %u)", c1);
    CHECK(c2 == 1, "Cam2 (on no screen) was rendered %u times, not once", c2);
    CHECK(c3 == 1, "Cam3 (its screen behind the view) was rendered %u times, not once", c3);
    CHECK(T.r_phase2[2] >= c3 + 20, "Cam3 was not rendered when its screen came into view (%u -> %u)", c3, T.r_phase2[2]);
    CHECK(T.r_phase2[0] <= c1 + 4, "Cam1 kept rendering with its screen out of view (%u -> %u)", c1, T.r_phase2[0]);
    CHECK(T.r_phase2[1] == c2, "Cam2 rendered with no screen (%u -> %u)", c2, T.r_phase2[1]);
    CHECK(T.max_per_frame <= 1, "the budget of 1 a frame was passed (%u)", T.max_per_frame);
    CHECK(T.r_phase3[1] >= T.r_phase2[1] + 20 && T.r_phase3[2] >= T.r_phase2[2] + 20, "the budget did not serve both cameras (Cam2 %u -> %u, Cam3 %u -> %u)",
          T.r_phase2[1], T.r_phase3[1], T.r_phase2[2], T.r_phase3[2]);
    CHECK(T.gpu_frames > 10 && T.gpu_ms > 0.0 && T.gpu_ms < 0.6, "the captures' GPU time is out of its budget (%.3f ms, 0.6 allowed; %.0f frames)", T.gpu_ms, T.gpu_frames);
}

// --- widget (N7): a Widget Component's button clicked by the ray ---
#define WT_W 512
#define WT_H 288
static void wt_events(World* w, Entity e, const char* event, const char* widget) {
    (void)w, (void)e;
    if (!strcmp(event, "OnClicked") && !strcmp(widget, "Btn")) T.wphase >= 5 ? T.clicks_off++ : T.clicks++;
}
// a Widget Blueprint made here: a panel with a button in the middle
static uint32_t wt_widget(void) {
    BpAsset* a = bp_load("/Content/NightTest/WBP_NightTestPanel.rbp");
    if (a && a->ui) return a->hash;
    char dir[1100];
    snprintf(dir, sizeof dir, "%s/NightTest", ui_content_root());
    re_make_dirs(dir);
    a = bp_create(BPA_CLASS, "/Content/NightTest", "WBP_NightTestPanel", "User Widget");
    if (!a) return 0;
    if (!a->ui) a->ui = calloc(1, sizeof(UiTree));
    if (!a->ui) return 0;
    UiTree* t = a->ui;
    ui_tree_default(t);
    int b = ui_tree_add(t, UIW_BUTTON, 0);
    if (b < 0) return 0;
    UiWidget* u = &t->w[b];
    snprintf(u->name, UI_NAME, "Btn");
    u->anchor[0] = u->anchor[2] = 0.5f, u->anchor[1] = u->anchor[3] = 0.5f, u->align[0] = u->align[1] = 0.5f;
    u->pos[0] = u->pos[1] = 0.0f, u->size[0] = 600.0f, u->size[1] = 300.0f;
    u->bg[0] = 0.1f, u->bg[1] = 0.35f, u->bg[2] = 0.8f, u->bg[3] = 1.0f;
    int x = ui_tree_add(t, UIW_TEXT, b);
    if (x >= 0) {
        UiWidget* tx = &t->w[x];
        snprintf(tx->name, UI_NAME, "Label");
        snprintf(tx->text, sizeof tx->text, "PRESS");
        tx->font_size = 96.0f, tx->bold = 1;
    }
    bp_save(a);
    return a->hash;
}
// a point of the panel's picture (px) in the world
static void wt_point(const float px[2], float out[3]) {
    float lx = px[0] / (float)WT_W * 100.0f - 50.0f, ly = 50.0f - px[1] / (float)WT_H * 100.0f;
    for (int k = 0; k < 3; k++) out[k] = T.pc[k] + T.pax[k] * lx + T.pay[k] * ly;
}
static void wt_aim(const float px[2], bool down) {
    float p[3], o[3] = { -300.0f, 0.0f, 150.0f }, d[3], l = 0.0f;
    wt_point(px, p);
    for (int k = 0; k < 3; k++) d[k] = p[k] - o[k], l += d[k] * d[k];
    l = sqrtf(l);
    for (int k = 0; k < 3; k++) d[k] /= l;
    widget_world_set_pointer(true, o, d, down);
}
static bool wt_setup(Editor* ed) {
    World* w = &ed->world;
    uint32_t cls = wt_widget();
    CHECK(cls, "the test's Widget Blueprint could not be made");
    if (!cls) return false;
    // a Plane 512 x 288 px (160 x 90 cm), standing, its face (+Z) to the view (-X), its +Y up: the rotation that does it
    T.panel = box(w, "Panel", SHAPE_PLANE, 0, 0, 150, 1.6f, 0.9f, 1.0f, 1, 1, 1, 0);
    CTransform* t = ecs_get(w, T.panel, COMP_TRANSFORM);
    static const float ang[4] = { 0.0f, 90.0f, 180.0f, -90.0f };
    bool found = false;
    for (int a = 0; a < 4 && !found; a++)
        for (int b = 0; b < 4 && !found; b++)
            for (int c = 0; c < 4 && !found; c++) {
                t->rotation[0] = ang[a], t->rotation[1] = ang[b], t->rotation[2] = ang[c];
                float r[3][4];
                render_transform_rows(t, r);
                float nz = r[0][2] / 1.0f, uy = r[2][1] / 0.9f, xr = r[1][0] / 1.6f;
                found = nz < -0.99f && uy > 0.99f && xr < -0.99f; // (its +X to the view's right: -Y)
            }
    CHECK(found, "no rotation stands the plane up facing the view");
    float r[3][4];
    render_transform_rows(t, r);
    for (int k = 0; k < 3; k++) T.pc[k] = r[k][3], T.pax[k] = r[k][0], T.pay[k] = r[k][1];
    CStaticMesh* m = ecs_get(w, T.panel, COMP_STATIC_MESH);
    m->widget = cls, m->widget_w = WT_W, m->widget_h = WT_H, m->cast_shadow = 0;
    ed->cam.pos[0] = -300.0f, ed->cam.pos[1] = 0.0f, ed->cam.pos[2] = 150.0f;
    ed->cam.yaw = 0.0f, ed->cam.pitch = 0.0f;
    ui_set_native_events(wt_events);
    return found;
}
static void wt_step(Editor* ed, double el) {
    World* w = &ed->world;
    const WidgetWorldStats* s = widget_world_stats();
    float on[2] = { WT_W * 0.5f, WT_H * 0.5f }, off[2] = { 40.0f, 30.0f };
    switch (T.wphase) {
    case 0: // its widget made and drawn
        if (s->widgets == 1 && s->total > 0) {
            T.widget_node_ok = scene_capture_widget(T.panel) != ENTITY_NONE && scene_capture_widget(T.panel) == widget_world_widget(w, T.panel);
            T.wphase = 1, T.wt = el;
        } else CHECK(el < 10.0, "the Widget Component was not made (%u widgets, %u pictures)", s->widgets, s->total);
        if (T.fail) T.done = true;
        break;
    case 1: // the ray off the middle (right, high), then on the button, not pressed: hovered there
        if (el - T.wt < 0.6) {
            float side[2] = { WT_W * 0.8f, WT_H * 0.3f };
            wt_aim(side, false);
            if (el - T.wt > 0.4) {
                T.side_ok = s->hovered == T.panel && fabsf(s->hover_px[0] - side[0]) < 3.0f && fabsf(s->hover_px[1] - side[1]) < 3.0f;
                T.side_px[0] = s->hover_px[0], T.side_px[1] = s->hover_px[1];
            }
            break;
        }
        wt_aim(on, false);
        if (el - T.wt > 1.1) {
            T.hovered_ok = s->hovered == T.panel && fabsf(s->hover_px[0] - on[0]) < 3.0f && fabsf(s->hover_px[1] - on[1]) < 3.0f;
            T.hover_px[0] = s->hover_px[0], T.hover_px[1] = s->hover_px[1];
            T.drawn_at_hover = s->total;
            T.wphase = 2, T.wt = el;
        }
        break;
    case 2: wt_aim(on, true); if (el - T.wt > 0.15) T.wphase = 3, T.wt = el; break; // (pressed...)
    case 3: wt_aim(on, false); if (el - T.wt > 0.3) T.wphase = 5, T.wt = el; break; // (... released over it: a click)
    case 5: wt_aim(off, true); if (el - T.wt > 0.15) T.wphase = 6, T.wt = el; break; // (pressed off the button)
    case 6: wt_aim(off, false); if (el - T.wt > 0.3) T.wphase = 7, T.wt = el; break;
    case 7: // the ray off the panel: nothing hovered; then a few seconds of its pictures (its rate) and their GPU time
        widget_world_set_pointer(false, NULL, NULL, false);
        if (el - T.wt > 2.5) {
            const GpuPassStat* ps;
            uint32_t n = vkctx_pass_stats(&ps, NULL);
            for (uint32_t i = 0; i < n; i++)
                if (!strcmp(ps[i].name, "Widget Component")) T.gpu_ms = ps[i].frames ? ps[i].ms / ps[i].frames : 0.0, T.gpu_frames = ps[i].frames;
            T.wphase = 8, T.done = true;
        }
        break;
    default: break;
    }
    if (T.wphase == 1 && T.frame % 2 == 0) vkctx_pass_timing(true);
}
static void wt_check(void) {
    const WidgetWorldStats* s = widget_world_stats();
    printf("[RealEngine] night_test widget: hover %.1f %.1f, clicks %u (off the button %u), pictures %u, GPU %.3f ms a picture frame (%.0f frames, %dx%d), CPU %.3f ms\n",
           T.hover_px[0], T.hover_px[1], T.clicks, T.clicks_off, s->total, T.gpu_ms, T.gpu_frames, WT_W, WT_H, s->cpu_ms);
    CHECK(T.widget_node_ok, "Get Widget (Widget Component) does not give the panel's widget");
    CHECK(T.hovered_ok, "the ray on the button was not on the panel there (%.1f %.1f)", T.hover_px[0], T.hover_px[1]);
    CHECK(T.side_ok, "the ray right and high on the panel was not there on its picture (%.1f %.1f; 409.6 86.4 wanted)", T.side_px[0], T.side_px[1]);
    CHECK(T.clicks == 1, "the button was clicked %u times by the ray (1 wanted)", T.clicks);
    CHECK(T.clicks_off == 0, "a press off the button clicked it (%u)", T.clicks_off);
    CHECK(s->total >= 30, "the panel's picture was drawn %u times (30 a second while seen)", s->total);
    CHECK(T.gpu_frames > 10 && T.gpu_ms < 0.3, "the Widget Component's GPU time out of its budget (%.3f ms, 0.3 allowed)", T.gpu_ms);
    ui_set_native_events(NULL);
}

// --- the night shift (lote 1 terror: T1-T5): an office, 4 security cameras, 2 security doors, two animatronics ---
static bool pcomp(World* w, Entity e, const char* comp) {
    int ci = plugin_comp_find(comp);
    return e && ci >= 0 && plugin_comp_add(w, e, ci) != 0;
}
static void pset(World* w, Entity e, const char* comp, const char* field, float x) {
    RePluginValue v;
    memset(&v, 0, sizeof v);
    v.v[0] = x;
    plugin_comp_set(w, e, comp, field, &v);
}
static void pset_s(World* w, Entity e, const char* comp, const char* field, const char* s) {
    RePluginValue v;
    memset(&v, 0, sizeof v);
    plugin_value_string(&v, s);
    plugin_comp_set(w, e, comp, field, &v);
}
static void pset_a(World* w, Entity e, const char* comp, const char* field, Entity a) {
    RePluginValue v;
    memset(&v, 0, sizeof v);
    re_value_set_actor(&v, a);
    plugin_comp_set(w, e, comp, field, &v);
}
static Entity light(World* w, const char* name, float x, float y, float z, float cd, float radius, float r, float g, float b) {
    Entity e = actor(w, COMP_BIT(COMP_LIGHT), name, x, y, z);
    CLight* l = ecs_get(w, e, COMP_LIGHT);
    l->type = LIGHT_POINT, l->intensity = cd, l->attenuation_radius = radius, l->source_radius = 8.0f, l->cast_shadows = 1;
    l->color[0] = r, l->color[1] = g, l->color[2] = b;
    return e;
}
static Entity wall(World* w, float x, float y, float z, float sx, float sy, float sz) { return box(w, "Wall", SHAPE_CUBE, x, y, z, sx, sy, sz, 0.32f, 0.31f, 0.3f, 0); }
static Entity room(World* w, const char* name, const char* route, int step, float x, float y, float yaw, Entity door) {
    Entity e = actor(w, 0, name, x, y, 95.0f);
    ((CTransform*)ecs_get(w, e, COMP_TRANSFORM))->rotation[1] = yaw;
    pcomp(w, e, "Animatronic Room");
    pset_s(w, e, "Animatronic Room", "Route", route);
    pset(w, e, "Animatronic Room", "Step", (float)step);
    if (door) pset_a(w, e, "Animatronic Room", "Door", door);
    return e;
}
static Entity sec_camera(World* w, const char* name, float x, float y, float z, float yaw, float pitch) {
    Entity e = camera(w, name, x, y, z, yaw);
    ((CTransform*)ecs_get(w, e, COMP_TRANSFORM))->rotation[0] = pitch;
    ((CCamera*)ecs_get(w, e, COMP_CAMERA))->fov_deg = 85.0f;
    gt_add(w, e, "Security.Camera");
    return e;
}
static Entity sec_door(World* w, const char* name, float x, float y) {
    Entity e = actor(w, COMP_BIT(COMP_DEVICE) | COMP_BIT(COMP_INTERACTABLE) | COMP_BIT(COMP_STATIC_MESH), name, x, y, 100.0f);
    interaction_setup_device(w, e, DEV_DOOR);
    CStaticMesh* m = ecs_get(w, e, COMP_STATIC_MESH);
    if (m) m->base_color[0] = 0.25f, m->base_color[1] = 0.27f, m->base_color[2] = 0.3f, m->metallic = 0.8f, m->roughness = 0.4f; // (steel)
    pcomp(w, e, "Security Door");
    pcomp(w, e, "Power Load");
    pset(w, e, "Power Load", "Drain", 2.0f), pset(w, e, "Power Load", "On", 0.0f);
    return e;
}
static Entity animatronic(World* w, const char* name, const char* route, int seed) {
    Entity e = box(w, name, SHAPE_CYLINDER, 900, 0, 95, 0.7f, 0.7f, 1.9f, 0.18f, 0.12f, 0.08f, 0);
    ((CTransform*)ecs_get(w, e, COMP_TRANSFORM))->flags = MOBILITY_MOVABLE;
    CStaticMesh* m = ecs_get(w, e, COMP_STATIC_MESH);
    m->emissive[0] = 0.02f, m->emissive[1] = 0.004f, m->emissive[2] = 0.0f; // (a faint glow: its eyes in the dark)
    pcomp(w, e, "Animatronic");
    pset_s(w, e, "Animatronic", "Route", route);
    pset(w, e, "Animatronic", "Seed", (float)seed);
    return e;
}
static bool night_build(Editor* ed) {
    World* w = &ed->world;
    ecs_shutdown(w);
    ecs_init(w);
    ed->selected = ENTITY_NONE;
    const char* need[] = { "Animatronic", "Animatronic Room", "Security Monitor", "Power Grid", "Power Load", "Night Clock", "Security Door" };
    for (size_t i = 0; i < sizeof need / sizeof need[0]; i++)
        if (plugin_comp_find(need[i]) < 0) {
            printf("[RealEngine] FAIL: night_test: the Horror plugins are not enabled (no %s component)\n", need[i]);
            return false;
        }
    uint32_t mat = screen_material();
    if (!mat) {
        printf("[RealEngine] FAIL: night_test: Materials/Examples/M_Screen.rmat could not be read\n");
        return false;
    }
    // the night outside: a faint sky
    Entity k = actor(w, COMP_BIT(COMP_LIGHT), "Sky", 0, 0, 1900);
    CLight* kl = ecs_get(w, k, COMP_LIGHT);
    kl->type = LIGHT_SKY, kl->intensity = 0.03f, kl->color[0] = 0.5f, kl->color[1] = 0.6f, kl->color[2] = 1.0f;
    // the building: the ground, the office (6 x 5 m, a door in each side wall), the stage beyond its front wall, the halls
    box(w, "Ground", SHAPE_CUBE, 400, 0, -5, 30, 30, 0.1f, 0.22f, 0.2f, 0.19f, 0);
    box(w, "Ceiling", SHAPE_CUBE, 400, 0, 305, 30, 30, 0.1f, 0.2f, 0.2f, 0.2f, 0);
    wall(w, -300, 0, 150, 0.2f, 5.0f, 3.0f);   // back
    wall(w, 300, 0, 150, 0.2f, 5.0f, 3.0f);    // front (the stage behind it)
    for (int s = -1; s <= 1; s += 2) {          // the side walls, a doorway at x 50..150 in each
        float y = 250.0f * (float)s;
        wall(w, -125, y, 150, 3.5f, 0.2f, 3.0f);
        wall(w, 225, y, 150, 1.5f, 0.2f, 3.0f);
        wall(w, 100, y, 255, 1.0f, 0.2f, 0.9f);
        wall(w, 300, 1100.0f * (float)s, 150, 12.0f, 0.2f, 3.0f); // (the hall's far wall)
        wall(w, -300, 675.0f * (float)s, 150, 0.2f, 8.5f, 3.0f);  // (the hall's back)
    }
    wall(w, 1300, 0, 150, 0.2f, 22.0f, 3.0f); // the stage's back
    box(w, "Desk", SHAPE_CUBE, 120, 0, 37, 1.2f, 2.2f, 0.75f, 0.28f, 0.2f, 0.13f, 0);
    box(w, "Stage", SHAPE_CUBE, 1000, 0, 15, 5.0f, 6.0f, 0.3f, 0.3f, 0.06f, 0.05f, 0);
    // the monitor on the desk, its face to the chair (-X)
    T.monitor = box(w, "Security Monitor", SHAPE_CUBE, 150, 0, 120, 0.04f, 0.9f, 0.55f, 1, 1, 1, mat);
    pcomp(w, T.monitor, "Security Monitor");
    pcomp(w, T.monitor, "Power Load");
    pset(w, T.monitor, "Power Load", "Drain", 0.5f), pset(w, T.monitor, "Power Load", "On", 0.0f);
    pset(w, T.monitor, "Security Monitor", "Up", 1.0f);
    // the cameras (by name: the monitor's order)
    sec_camera(w, "Cam 1 Stage", 620, 0, 260, 0.0f, -18.0f);
    sec_camera(w, "Cam 2 West Hall", 300, 420, 260, 90.0f, -22.0f);
    sec_camera(w, "Cam 3 East Hall", 300, -420, 260, -90.0f, -22.0f);
    sec_camera(w, "Cam 4 Office Door West", -250, 650, 260, -45.0f, -25.0f);
    // the doors, the power, the clock
    T.door[0] = sec_door(w, "West Door", 100, 250);
    T.door[1] = sec_door(w, "East Door", 100, -250);
    T.grid = actor(w, 0, "Power", -250, 0, 50);
    pcomp(w, T.grid, "Power Grid");
    pset(w, T.grid, "Power Grid", "Base Drain", 0.3f);
    T.clock = actor(w, 0, "Night Clock", -250, 40, 50);
    pcomp(w, T.clock, "Night Clock");
    // the lights: the office's on the power (a load), the stage's and the halls' dim and red
    Entity ol = light(w, "Office Light", 0, 0, 280, 900.0f, 1000.0f, 1.0f, 0.86f, 0.7f);
    pcomp(w, ol, "Power Load"), pset(w, ol, "Power Load", "Drain", 0.2f);
    light(w, "Stage Light", 950, 0, 280, 160.0f, 900.0f, 1.0f, 0.55f, 0.45f);
    light(w, "West Hall Light", 300, 700, 280, 90.0f, 700.0f, 0.9f, 0.3f, 0.25f);
    light(w, "East Hall Light", 300, -700, 280, 90.0f, 700.0f, 0.9f, 0.3f, 0.25f);
    // the routes: the stage, a hall, the office's door (Route A west, B east)
    room(w, "A0 Stage", "A", 0, 950, 90, 180.0f, ENTITY_NONE);
    room(w, "A1 West Hall", "A", 1, 300, 760, -90.0f, ENTITY_NONE);
    room(w, "A2 West Door", "A", 2, 100, 340, -90.0f, T.door[0]);
    room(w, "B0 Stage", "B", 0, 950, -90, 180.0f, ENTITY_NONE);
    room(w, "B1 East Hall", "B", 1, 300, -760, 90.0f, ENTITY_NONE);
    room(w, "B2 East Door", "B", 2, 100, -340, 90.0f, T.door[1]);
    T.anim[0] = animatronic(w, "Animatronic A", "A", 1);
    T.anim[1] = animatronic(w, "Animatronic B", "B", 2);
    // the chair's view: the monitor ahead
    ed->cam.pos[0] = -170.0f, ed->cam.pos[1] = 0.0f, ed->cam.pos[2] = 165.0f;
    ed->cam.yaw = 0.0f, ed->cam.pitch = -8.0f;
    return true;
}
bool night_test_scene(Editor* ed) {
    memset(&T, 0, sizeof T);
    return night_build(ed);
}

// the plugins' nodes (the test as the player)
static bool call(const char* fn, const RePluginValue* in, uint32_t nin, RePluginValue* out, uint32_t nout) {
    int f = plugin_fn_find(fn);
    CHECK(f >= 0, "the plugin's node %s is missing", fn);
    return f >= 0 && plugin_fn_call_v(f, in, nin, out, nout);
}
static RePluginValue va(Entity e) {
    RePluginValue v;
    memset(&v, 0, sizeof v);
    re_value_set_actor(&v, e);
    return v;
}
static void n_door(int i, bool closed) {
    RePluginValue in[2] = { va(T.door[i]) }, out[1];
    in[1].v[0] = closed ? 1.0f : 0.0f;
    memset(out, 0, sizeof out);
    call("Set Security Door", in, 2, out, 1);
}
static bool n_door_closed(int i) {
    RePluginValue in[1] = { va(T.door[i]) }, out[1];
    memset(out, 0, sizeof out);
    call("Is Door Closed", in, 1, out, 1);
    return out[0].v[0] != 0.0f;
}
static void n_monitor(bool up, int cam) {
    RePluginValue in[2] = { va(T.monitor) }, out[1];
    in[1].v[0] = up ? 1.0f : 0.0f;
    call("Raise Monitor", in, 2, out, 0);
    in[1].v[0] = (float)cam;
    call("Switch Camera", in, 2, out, 0);
}
static void n_anim(int i, int* step, bool* attacked, uint32_t* moves, uint32_t* frozen) {
    RePluginValue in[1] = { va(T.anim[i]) }, out[4];
    memset(out, 0, sizeof out);
    call("Get Animatronic State", in, 1, out, 4);
    if (step) *step = (int)out[0].v[0];
    if (attacked) *attacked = out[1].v[0] != 0.0f;
    if (moves) *moves = (uint32_t)out[2].v[0];
    if (frozen) *frozen = (uint32_t)out[3].v[0];
}
static uint32_t n_blocked(int i) {
    RePluginValue in[1] = { va(T.anim[i]) }, out[1];
    memset(out, 0, sizeof out);
    call("Get Animatronic Blocked", in, 1, out, 1);
    return (uint32_t)out[0].v[0];
}
static void n_time(int* hour, int* state) {
    RePluginValue in[1] = { va(T.clock) }, out[4];
    memset(out, 0, sizeof out);
    call("Get Night Time", in, 1, out, 4);
    *hour = (int)out[0].v[0], *state = (int)out[3].v[0];
}
static float n_power(bool* out_) {
    RePluginValue in[1] = { va(T.grid) }, out[3];
    memset(out, 0, sizeof out);
    call("Get Power", in, 1, out, 3);
    if (out_) *out_ = out[2].v[0] != 0.0f;
    return out[0].v[0];
}

static bool nt_setup(Editor* ed) {
    if (!night_build(ed)) return T.fail = true, false;
    World* w = &ed->world;
    // a quick night: an hour every 5 s (30 s), the machines eager (a chance every second, every time), 2 s at the door
    pset(w, T.clock, "Night Clock", "Hour Seconds", 5.0f);
    for (int i = 0; i < 2; i++) {
        pset(w, T.anim[i], "Animatronic", "Move Seconds", 1.0f);
        pset(w, T.anim[i], "Animatronic", "Aggression", 20.0f);
        pset(w, T.anim[i], "Animatronic", "Attack Seconds", 2.0f);
    }
    pset(w, T.monitor, "Security Monitor", "Up", 0.0f);
    return true;
}
// night 1, played well: the stage watched on the monitor (both hold still), then the doors shut only while one is there;
// 6 AM comes. Night 2, the doors shut all night: the power runs out, the doors fail open, one gets in before 6 AM
static void nt_step(Editor* ed, double el) {
    (void)ed;
    int hour = 0, state = 0;
    n_time(&hour, &state);
    switch (T.nphase) {
    case 0: // the monitor up on the stage: they are seen there, neither moves
        n_monitor(true, 0);
        if (el > 4.5) {
            for (int i = 0; i < 2; i++) n_anim(i, NULL, NULL, &T.moves_watched[i], &T.frozen_watched[i]);
            T.frozen_ok = T.moves_watched[0] == 0 && T.moves_watched[1] == 0 && T.frozen_watched[0] + T.frozen_watched[1] >= 4;
            n_monitor(false, 0);
            T.nphase = 1;
        }
        break;
    case 1: // the monitor down: they walk; each door shut while its animatronic is at it
        for (int i = 0; i < 2; i++) {
            int st;
            uint32_t mv;
            n_anim(i, &st, NULL, &mv, NULL);
            if (mv > T.moves_watched[i]) T.moved_after = true;
            bool want = st == 2;
            if (want != n_door_closed(i)) n_door(i, want), T.closes1 += want;
        }
        if (state != 0) { // the night over
            T.won1 = state == 1;
            bool a0, a1;
            n_anim(0, NULL, &a0, NULL, NULL), n_anim(1, NULL, &a1, NULL, NULL);
            T.attacked1 = a0 || a1;
            T.blocked1[0] = n_blocked(0), T.blocked1[1] = n_blocked(1);
            T.power_end1 = n_power(NULL);
            // night 2: power full, the machines at the start, both doors shut, the monitor down
            RePluginValue in[2] = { va(T.clock) }, out[1];
            in[1].v[0] = 2.0f;
            call("Start Night", in, 2, out, 0);
            in[0] = va(T.grid), in[1].v[0] = 100.0f;
            call("Restore Power", in, 2, out, 0);
            for (int i = 0; i < 2; i++) {
                RePluginValue a = va(T.anim[i]);
                call("Reset Animatronic", &a, 1, out, 0);
                n_door(i, true);
            }
            T.nphase = 2, T.nt = el;
        }
        break;
    case 2: { // night 2: the doors stay shut while they can
        bool out_ = false;
        float p = n_power(&out_);
        if (out_ && !T.out2) {
            T.out2 = true, T.out_at = el - T.nt, T.power_at_out = p;
            T.opened2 = !n_door_closed(0) || !n_door_closed(1);
        }
        if (!out_) n_door(0, true), n_door(1, true); // (the player keeps them shut)
        bool a0, a1;
        n_anim(0, NULL, &a0, NULL, NULL), n_anim(1, NULL, &a1, NULL, NULL);
        if ((a0 || a1) && !T.attacked2) T.attacked2 = true, T.attack_at = el - T.nt, T.hour_at_attack = (uint32_t)hour;
        if (state != 0 || el - T.nt > 45.0) {
            T.lost2 = state == 2;
            T.opened2 = T.opened2 || (T.out2 && !n_door_closed(0) && !n_door_closed(1));
            T.nphase = 3, T.done = true;
        }
        break;
    }
    default: break;
    }
}
static void nt_check(void) {
    printf("[RealEngine] night_test night: night 1 %s (watched: moves %u %u, held %u %u; doors shut %u times, blocked %u %u, power left %.1f%%)\n",
           T.won1 ? "won at 6 AM" : "LOST", T.moves_watched[0], T.moves_watched[1], T.frozen_watched[0], T.frozen_watched[1], T.closes1,
           T.blocked1[0], T.blocked1[1], T.power_end1);
    printf("[RealEngine] night_test night: night 2 with the doors shut: power out after %.1f s, the doors opened %s, attack after %.1f s at %u AM, night %s\n",
           T.out_at, T.opened2 ? "yes" : "no", T.attack_at, T.hour_at_attack, T.lost2 ? "lost" : "NOT lost");
    CHECK(T.frozen_ok, "watched on the stage camera they moved (moves %u %u, held %u %u)", T.moves_watched[0], T.moves_watched[1], T.frozen_watched[0], T.frozen_watched[1]);
    CHECK(T.moved_after, "with the monitor down they did not move");
    CHECK(T.won1 && !T.attacked1, "night 1 played well was not won at 6 AM (won %d, attacked %d)", T.won1, T.attacked1);
    CHECK(T.blocked1[0] + T.blocked1[1] >= 2, "the closed doors sent them back only %u times", T.blocked1[0] + T.blocked1[1]);
    CHECK(T.out2 && T.out_at < 30.0, "with both doors shut the power did not run out before 6 AM (%.1f s)", T.out_at);
    CHECK(T.opened2, "the blackout did not open the doors");
    CHECK(T.attacked2 && T.lost2 && T.attack_at > T.out_at, "after the blackout no animatronic got in (attacked %d, lost %d)", T.attacked2, T.lost2);
}

static void step(Editor* ed, double dt) {
    (void)dt;
    T.frame++;
    double now = re_time_seconds();
    if (T.frame == 1) T.t0 = now;
    double el = now - T.t0;
    if (T.done) return;
    if (T.mode == M_CAPTURE) cap_step(ed, el);
    if (T.mode == M_WIDGET) wt_step(ed, el);
    if (T.mode == M_NIGHT && T.frame > 2) nt_step(ed, el);
}

bool night_test_setup(Editor* ed, const char* mode) {
    memset(&T, 0, sizeof T);
    T.slot[0] = T.slot[1] = T.slot[2] = -1;
    T.mode = !strcmp(mode, "capture") ? M_CAPTURE : !strcmp(mode, "widget") ? M_WIDGET : !strcmp(mode, "night") ? M_NIGHT : 0;
    CHECK(T.mode, "no such mode %s", mode);
    if (T.fail) return false;
    if (T.mode != M_NIGHT) world_base(ed);
    bool ok = T.mode == M_CAPTURE ? cap_setup(ed) : T.mode == M_WIDGET ? wt_setup(ed) : T.mode == M_NIGHT ? nt_setup(ed) : false;
    if (!ok) return false;
    ed->test_step = step;
    editor_play(ed, 0.0);
    return true;
}

bool night_test_check(Editor* ed) {
    (void)ed;
    CHECK(T.done, "the test's time was not reached");
    if (!T.fail && T.mode == M_CAPTURE) cap_check();
    if (!T.fail && T.mode == M_NIGHT) nt_check();
    if (T.mode == M_WIDGET) {
        if (!T.fail) wt_check();
        ui_set_native_events(NULL);
        widget_world_set_pointer(false, NULL, NULL, false);
    }
    printf("[RealEngine] night_test: %s\n", T.fail ? "failed" : "Night shift test OK");
    return !T.fail;
}
