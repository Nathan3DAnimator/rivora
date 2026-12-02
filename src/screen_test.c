// (2026-11-26, screen emissive, builder-basic) --screen-test (screen_test.c): a Scene Capture's screen is a light like a
// real monitor's. A closed dark room, no lamp: a screen (Examples/M_Screen) shows a camera looking at a red glowing wall
// in another room; the floor and the desk in front of the screen, read back from the view, turn red (the screen's light:
// its picture's mean color, lights.c); the screen off (Static -1) lights nothing; Screen Brightness 3 lights it brighter.
// The cost: the scene captures' CPU ms and the frame's GPU with the screen against with it hidden.
#include "screen_test.h"

#include <math.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include "components.h"
#include "content.h"
#include "ecs.h"
#include "editor.h"
#include "lights.h"
#include "material.h"
#include "render_gpu.h"
#include "platform.h"
#include "render.h"
#include "scene_capture.h"
#include "vkctx.h"

static struct {
    bool fail, done, asked;
    int phase, frame;
    double t0, tp;
    Entity cam, screen;
    uint8_t* px;
    uint32_t pw, ph;
    float on[4], off[4], bright[4], base_ratio; // the floor's mean r, g, b and luminance
    float scr_on, scr_off;                      // the screen's own pixels (luminance)
    float light_on[3], light_bright[3];         // the screen's light (lights.c: its radiance)
    bool light_off;                             // ... while it is off: none
    uint32_t lights_on, lights_off;             // the frame's lights (the screen's the only one)
    double gpu_on, gpu_hidden, cap_ms;
    int n_on, n_hidden;
} T;

#define CHECK(c, ...) do { if (!(c)) { printf("[RealEngine] FAIL: screen_test: " __VA_ARGS__); printf("\n"); T.fail = true; } } while (0)

static Entity box(World* w, const char* name, float x, float y, float z, float sx, float sy, float sz, float r, float g, float b, uint32_t mat) {
    Entity e = ecs_create(w, COMP_BIT(COMP_NAME) | COMP_BIT(COMP_TRANSFORM) | COMP_BIT(COMP_STATIC_MESH));
    if (!e) return e;
    snprintf(((CName*)ecs_get(w, e, COMP_NAME))->text, RE_NAME_MAX, "%s", name);
    CTransform* t = ecs_get(w, e, COMP_TRANSFORM);
    t->location[0] = x, t->location[1] = y, t->location[2] = z, t->flags = MOBILITY_STATIC;
    t->scale[0] = sx, t->scale[1] = sy, t->scale[2] = sz;
    CStaticMesh* m = ecs_get(w, e, COMP_STATIC_MESH);
    m->mesh = SHAPE_CUBE, m->material = mat, m->uv_scale = 1.0f, m->roughness = 0.7f, m->cast_shadow = 1;
    m->base_color[0] = r, m->base_color[1] = g, m->base_color[2] = b;
    return e;
}
// a closed box of walls (inside x0..x1, y0..y1, 0..300 cm)
static void room(World* w, float x0, float x1, float y0, float y1, float gray) {
    float cx = (x0 + x1) * 0.5f, cy = (y0 + y1) * 0.5f, sx = (x1 - x0) / 100.0f + 0.4f, sy = (y1 - y0) / 100.0f + 0.4f;
    box(w, "Floor", cx, cy, -10, sx, sy, 0.2f, gray, gray, gray, 0);
    box(w, "Ceiling", cx, cy, 310, sx, sy, 0.2f, gray, gray, gray, 0);
    box(w, "WallA", x0 - 10, cy, 150, 0.2f, sy, 3.2f, gray, gray, gray, 0);
    box(w, "WallB", x1 + 10, cy, 150, 0.2f, sy, 3.2f, gray, gray, gray, 0);
    box(w, "WallC", cx, y0 - 10, 150, sx, 0.2f, 3.2f, gray, gray, gray, 0);
    box(w, "WallD", cx, y1 + 10, 150, sx, 0.2f, 3.2f, gray, gray, gray, 0);
}

static bool grab(Editor* ed) {
    VkCtx* vk = ed->vk;
    if (!T.asked) {
        const RenderView* rv = &ed->render_view;
        vk->grab_rect[0] = rv->x, vk->grab_rect[1] = rv->y, vk->grab_rect[2] = rv->w, vk->grab_rect[3] = rv->h;
        vk->grab_ready = false, vk->grab_req = true;
        T.asked = true;
        return false;
    }
    if (!vk->grab_ready) return false;
    vk->grab_ready = false, T.asked = false;
    size_t n = (size_t)vk->grab_w * vk->grab_h * 3;
    uint8_t* p = realloc(T.px, n);
    if (!p) return false;
    T.px = p, memcpy(T.px, vk->grab_px, n), T.pw = vk->grab_w, T.ph = vk->grab_h;
    return true;
}
// the floor and the desk under the screen: the view's lower middle (r, g, b, luminance; 0-1 as shown); the picture saved
// as screen_<name>.png beside the executable (what the test saw)
static void floor_mean(float out[4], const char* name) {
    memset(out, 0, 16);
    if (!T.px) return;
    char path[256];
    snprintf(path, sizeof path, "screen_%s.png", name);
    vkctx_png_write_rgb(path, T.px, T.pw, T.ph);
    uint32_t ax = T.pw * 25 / 100, bx = T.pw * 75 / 100, ay = T.ph * 70 / 100, by = T.ph * 92 / 100;
    double s[3] = { 0, 0, 0 }, n = 0;
    for (uint32_t y = ay; y < by; y++)
        for (uint32_t x = ax; x < bx; x++) {
            const uint8_t* q = T.px + ((size_t)y * T.pw + x) * 3;
            for (int k = 0; k < 3; k++) s[k] += q[k] / 255.0;
            n += 1.0;
        }
    for (int k = 0; k < 3; k++) out[k] = (float)(s[k] / fmax(n, 1.0));
    out[3] = 0.2126f * out[0] + 0.7152f * out[1] + 0.0722f * out[2];
}
// the screen itself: the view's middle (luminance)
static float screen_lum(void) {
    if (!T.px) return 0.0f;
    double s = 0, n = 0;
    for (uint32_t y = T.ph * 33 / 100; y < T.ph * 40 / 100; y++)
        for (uint32_t x = T.pw * 46 / 100; x < T.pw * 54 / 100; x++) {
            const uint8_t* q = T.px + ((size_t)y * T.pw + x) * 3;
            s += (0.2126 * q[0] + 0.7152 * q[1] + 0.0722 * q[2]) / 255.0, n += 1.0;
        }
    return (float)(s / fmax(n, 1.0));
}
static bool screen_set(World* w, const char* name, float v) {
    CStaticMesh* m = ecs_get(w, T.screen, COMP_STATIC_MESH);
    Material* mat = m && m->material ? mat_find_hash(m->material) : NULL;
    float val[4] = { v, v, v, 1.0f };
    return mat && mat_set_param(mat_dynamic_for(T.screen, mat), name, val);
}
static double gpu_frame(void) {
    const RenderStats* r = render_stats();
    return r->gpu_scene_ms + r->gpu_gi_ms + r->gpu_shadow_ms + r->gpu_main_ms + r->gpu_mask_ms + r->gpu_exposure_ms + r->gpu_composite_ms + r->gpu_post_ms;
}

static void step(Editor* ed, double dt) {
    (void)dt;
    World* w = &ed->world;
    T.frame++;
    double now = re_time_seconds();
    if (T.frame == 1) T.t0 = T.tp = now;
    double ph = now - T.tp;
    if (T.done) return;
    switch (T.phase) {
    case 0: // the screen's material compiles in the background: shown once it can be
        if (!scene_capture_show(w, T.screen, T.cam)) {
            CHECK(now - T.t0 < 10.0, "the screen's material has no Capture parameter");
            if (T.fail) T.done = true;
            break;
        }
        T.phase = 5, T.tp = now;
        break;
    case 5: { // the camera's first picture read back (its mean color): then the light settles (the GI's bounce)
        float rgb[3];
        int s = scene_capture_slot(w, T.cam);
        CHECK(now - T.t0 < 12.0, "the screen's picture never came (slot %d)", s);
        if (T.fail) T.done = true;
        if (s >= 0 && render_capture_avg((uint32_t)s, rgb) && rgb[0] > 0.02f) T.phase = 1, T.tp = now; // (the red room seen)
        break;
    }
    case 1: // on: the floor red
        if (ph < 2.5 || !grab(ed)) break;
        floor_mean(T.on, "on");
        T.scr_on = screen_lum(), T.lights_on = render_stats()->lights;
        { GpuLight g; if (lights_emissive_light(w, T.screen, false, &g)) memcpy(T.light_on, g.radiance, 12); }
        { // (what the screen's slot holds: its capture, Static, Screen Brightness; the picture's mean)
            CStaticMesh* sm = ecs_get(w, T.screen, COMP_STATIC_MESH);
            Material* mm = sm ? mat_find_hash(sm->material) : NULL;
            float st[3] = { -9, -9, -9 }, rgb[3] = { -1, -1, -1 };
            uint32_t sl = mm ? mat_slot_of(T.screen, mm) : 0;
            bool ok = sl && mat_screen_state(sl, st);
            int cs = scene_capture_slot(w, T.cam);
            render_capture_avg(cs >= 0 ? (uint32_t)cs : 99u, rgb);
            printf("[RealEngine] Screen emissive: slot %u (screen %d): capture %.2f static %.2f brightness %.2f; camera slot %d, mean %.3f %.3f %.3f\n", sl, ok, st[0], st[1], st[2], cs, rgb[0], rgb[1], rgb[2]);
        }
        T.cap_ms = scene_capture_stats()->cpu_ms;
        screen_set(w, "Screen Brightness", 3.0f);
        T.phase = 2, T.tp = now;
        break;
    case 2: // brighter
        if (ph < 2.0 || !grab(ed)) break;
        floor_mean(T.bright, "bright");
        { GpuLight g; if (lights_emissive_light(w, T.screen, false, &g)) memcpy(T.light_bright, g.radiance, 12); }
        screen_set(w, "Screen Brightness", 1.0f);
        scene_capture_static(w, T.screen, -1.0f);
        T.phase = 3, T.tp = now;
        break;
    case 3: // off: nothing lit
        if (ph < 2.0 || !grab(ed)) break;
        floor_mean(T.off, "off");
        T.scr_off = screen_lum(), T.lights_off = render_stats()->lights;
        T.light_off = lights_emissive_light(w, T.screen, false, NULL);
        scene_capture_static(w, T.screen, 0.0f);
        T.phase = 4, T.tp = now;
        break;
    case 4: { // the cost: the screen shown against hidden, in turns of 30 frames
        if (ph < 1.0) break;
        CTransform* t = ecs_get(w, T.screen, COMP_TRANSFORM);
        bool hidden = (t->flags & TRANSFORM_HIDDEN_GAME) != 0;
        if (hidden) T.gpu_hidden += gpu_frame(), T.n_hidden++;
        else T.gpu_on += gpu_frame(), T.n_on++;
        if ((T.n_on + T.n_hidden) % 30 == 0) t->flags ^= TRANSFORM_HIDDEN_GAME;
        if (T.n_on + T.n_hidden >= 480) t->flags &= ~TRANSFORM_HIDDEN_GAME, T.done = true;
        break;
    }
    default: break;
    }
}

bool screen_test_setup(Editor* ed) {
    memset(&T, 0, sizeof T);
    World* w = &ed->world;
    char p[1200];
    snprintf(p, sizeof p, "%s/Materials/Examples/M_Screen.rmat", content_root());
    Material* mat = mat_load(p);
    if (!mat) {
        printf("[RealEngine] FAIL: screen_test: Materials/Examples/M_Screen.rmat could not be read\n");
        return false;
    }
    ecs_shutdown(w);
    ecs_init(w);
    ed->selected = ENTITY_NONE;
    // the dark office (no light at all) with a desk; the screen at its front, its face to the view (-X)
    room(w, -400, 300, -250, 250, 0.6f);
    box(w, "Desk", 150, 0, 37, 1.2f, 2.0f, 0.75f, 0.55f, 0.55f, 0.55f, 0);
    T.screen = box(w, "Screen", 240, 0, 140, 0.04f, 1.6f, 0.9f, 1, 1, 1, mat->hash);
    // the other room: a red wall glowing (its own light), the camera looking at it
    room(w, 3000, 4000, -400, 400, 0.3f);
    box(w, "RedWall", 3900, 0, 150, 0.2f, 7.0f, 3.0f, 0.9f, 0.05f, 0.03f, 0);
    Entity lamp = ecs_create(w, COMP_BIT(COMP_NAME) | COMP_BIT(COMP_TRANSFORM) | COMP_BIT(COMP_LIGHT)); // (lit at once: a lamp, not the GI)
    snprintf(((CName*)ecs_get(w, lamp, COMP_NAME))->text, RE_NAME_MAX, "RedLamp");
    CTransform* lt = ecs_get(w, lamp, COMP_TRANSFORM);
    lt->location[0] = 3500, lt->location[2] = 250, lt->scale[0] = lt->scale[1] = lt->scale[2] = 1.0f, lt->flags = MOBILITY_STATIC;
    CLight* ll = ecs_get(w, lamp, COMP_LIGHT);
    ll->type = LIGHT_POINT, ll->intensity = 400.0f, ll->color[0] = 1.0f, ll->color[1] = 0.04f, ll->color[2] = 0.03f, ll->cast_shadows = 0;
    T.cam = ecs_create(w, COMP_BIT(COMP_NAME) | COMP_BIT(COMP_TRANSFORM) | COMP_BIT(COMP_CAMERA));
    snprintf(((CName*)ecs_get(w, T.cam, COMP_NAME))->text, RE_NAME_MAX, "Cam");
    CTransform* ct = ecs_get(w, T.cam, COMP_TRANSFORM);
    ct->location[0] = 3200, ct->location[2] = 150, ct->scale[0] = ct->scale[1] = ct->scale[2] = 1.0f, ct->flags = MOBILITY_STATIC;
    ((CCamera*)ecs_get(w, T.cam, COMP_CAMERA))->fov_deg = 70.0f;
    ed->cam.pos[0] = -300.0f, ed->cam.pos[1] = 0.0f, ed->cam.pos[2] = 160.0f, ed->cam.yaw = 0.0f, ed->cam.pitch = -12.0f;
    ed->test_step = step;
    editor_play(ed, 0.0);
    return true;
}

bool screen_test_check(Editor* ed) {
    (void)ed;
    CHECK(T.done, "the test's time was not reached (phase %d)", T.phase);
    if (T.phase >= 4) {
        double on = T.n_on ? T.gpu_on / T.n_on : 0.0, hid = T.n_hidden ? T.gpu_hidden / T.n_hidden : 0.0;
        printf("[RealEngine] Screen emissive: the screen's light on %.1f %.1f %.1f, brightness 3 %.1f %.1f %.1f, off %s; the screen's pixels on %.3f, off %.3f\n",
               T.light_on[0], T.light_on[1], T.light_on[2], T.light_bright[0], T.light_bright[1], T.light_bright[2], T.light_off ? "still lit" : "none", T.scr_on, T.scr_off);
        printf("[RealEngine] Screen emissive: the floor in front on r %.3f g %.3f b %.3f (lum %.4f); brightness 3 lum %.4f; off r %.3f g %.3f (lum %.4f); "
               "GPU frame %.3f ms with the screen, %.3f hidden (%+.3f); captures' CPU %.3f ms\n",
               T.on[0], T.on[1], T.on[2], T.on[3], T.bright[3], T.off[0], T.off[1], T.off[3], on, hid, on - hid, T.cap_ms);
        CHECK(T.on[0] > 0.04f && T.on[0] > T.on[1] * 1.6f && T.on[0] > T.on[2] * 1.6f, "the floor in front of the red screen isn't red (r %.3f g %.3f b %.3f)", T.on[0], T.on[1], T.on[2]);
        CHECK(T.light_on[0] > 0.0f && T.light_on[0] > T.light_on[1] * 4.0f && !T.light_off, "the screen's light: on %.2f %.2f %.2f, off %d", T.light_on[0], T.light_on[1], T.light_on[2], T.light_off);
        CHECK(T.scr_off < T.scr_on * 0.3f, "the screen off still glows (its pixels %.3f, on %.3f)", T.scr_off, T.scr_on);
        CHECK(T.light_bright[0] > T.light_on[0] * 2.0f, "Screen Brightness 3 isn't brighter (its light %.2f, at 1 %.2f)", T.light_bright[0], T.light_on[0]);
    }
    if (!T.fail) printf("[RealEngine] screen_test: PASSED\n");
    free(T.px), T.px = NULL;
    return !T.fail;
}
