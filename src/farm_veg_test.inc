// (farm: the vegetation of the realism plan) The crops' tests (--farm-test <mode>; included by farm_test.c after
// farm_soil_test.inc; notas-dev/landscape.md "Lavoura: sombra, horizonte, vida e beira"):
//   cropshadow (N19): a ripe wheat field near the camera under a low sun: the field's picture (the viewport, grabbed) with
//     the stalks' shadows off, then on: darker with them (they shade each other and the ground), their near tiles in the
//     sun's maps, the sun's maps' GPU time against before (the preset's budget).
//   cropfar (N20): a ripe field to 300 m: the canopy's shell past the stalks, its look and its GPU time.
//   cropgust (N21): the same field in the wind: the gusts rolling over it, seen as the picture changing over time.

#define CIMGUI_DEFINE_ENUMS_AND_STRUCTS // (the viewport's place in the window: the grab's rectangle)
#include "cimgui.h"

// --- cropshadow (N19) ---
static float vg_luma(const VkCtx* vk) { // (the grabbed picture's mean luminance, 0-1)
    uint32_t n = vk->grab_w * vk->grab_h;
    if (!n || !vk->grab_px) return 0.0f;
    double s = 0.0;
    for (uint32_t i = 0; i < n; i++) {
        const uint8_t* p = &vk->grab_px[(size_t)i * 3];
        s += 0.2126 * p[0] + 0.7152 * p[1] + 0.0722 * p[2];
    }
    return (float)(s / (double)n / 255.0);
}
static float vg_luma_rows(const VkCtx* vk, float y0, float y1) { // (the rows y0..y1 of the picture, 0 top .. 1 bottom)
    uint32_t w = vk->grab_w, h = vk->grab_h, r0 = (uint32_t)(y0 * (float)h), r1 = (uint32_t)(y1 * (float)h);
    if (!w || !h || !vk->grab_px || r1 <= r0) return 0.0f;
    double s = 0.0;
    for (uint32_t y = r0; y < r1; y++)
        for (uint32_t x = 0; x < w; x++) {
            const uint8_t* p = &vk->grab_px[((size_t)y * w + x) * 3];
            s += 0.2126 * p[0] + 0.7152 * p[1] + 0.0722 * p[2];
        }
    return (float)(s / ((double)w * (r1 - r0)) / 255.0);
}
static uint8_t* vg_prev; // (a picture kept: the next one's difference)
static uint32_t vg_pw, vg_ph;
static void vg_keep(const VkCtx* vk) {
    size_t n = (size_t)vk->grab_w * vk->grab_h * 3;
    uint8_t* p = realloc(vg_prev, n ? n : 1);
    if (!p || !vk->grab_px) return;
    vg_prev = p, memcpy(vg_prev, vk->grab_px, n), vg_pw = vk->grab_w, vg_ph = vk->grab_h;
}
static float vg_diff(const VkCtx* vk, float y0, float y1) { // (the mean absolute difference from the kept one, rows y0..y1, 0-1)
    uint32_t w = vk->grab_w, h = vk->grab_h, r0 = (uint32_t)(y0 * (float)h), r1 = (uint32_t)(y1 * (float)h);
    if (!vg_prev || w != vg_pw || h != vg_ph || !vk->grab_px || r1 <= r0) return 0.0f;
    double s = 0.0;
    for (size_t i = (size_t)r0 * w * 3; i < (size_t)r1 * w * 3; i++) s += abs((int)vk->grab_px[i] - (int)vg_prev[i]);
    return (float)(s / ((double)w * (r1 - r0) * 3.0) / 255.0);
}
static float vg_cam[5]; // (the tests' view: x, y, z, yaw, pitch)
static void vg_set_cam(Editor* ed, float x, float y, float z, float yaw, float pitch) {
    ed->auto_exposure = false, ed->exposure_ev100 = 14.5f; // (held: the pictures compare the crops, not the exposure adapting)
    vg_cam[0] = x, vg_cam[1] = y, vg_cam[2] = z, vg_cam[3] = yaw, vg_cam[4] = pitch;
    ed->cam.pos[0] = x, ed->cam.pos[1] = y, ed->cam.pos[2] = z, ed->cam.yaw = yaw, ed->cam.pitch = pitch;
}
static void vg_hold_cam(Editor* ed) { // (each frame: ejected from the pawn, the editor's camera held still: no mouse moves it)
    if (ed->possessed) editor_set_possessed(ed, false);
    ed->cam.pos[0] = vg_cam[0], ed->cam.pos[1] = vg_cam[1], ed->cam.pos[2] = vg_cam[2], ed->cam.yaw = vg_cam[3], ed->cam.pitch = vg_cam[4];
}
static void vg_grab(Editor* ed) { // (the viewport's rectangle, in the window's pixels: as the movie render's)
    float r[4] = { ed->vp_rect[0], ed->vp_rect[1], ed->vp_rect[2], ed->vp_rect[3] };
    const ImGuiViewport* mv = igGetMainViewport();
    if (mv) r[0] -= mv->Pos.x, r[1] -= mv->Pos.y;
    ed->vk->grab_ready = false;
    vkctx_request_grab(ed->vk, r);
}
static double vg_pass_ms(const char* name) {
    const GpuPassStat* ps;
    uint32_t n = vkctx_pass_stats(&ps, NULL);
    for (uint32_t i = 0; i < n; i++)
        if (!strcmp(ps[i].name, name)) return ps[i].frames ? ps[i].ms / ps[i].frames : 0.0;
    return 0.0;
}
static bool cs_setup(Editor* ed) {
    World* w = &ed->world;
    GroundBrush b = { GF_OP_PLOW, { 1500.0f, 0.0f }, { 1.0f, 0.0f }, 4000.0f, 4000.0f, 1.0f, 25.0f };
    ground_field_brush(&b);
    b.op = GF_OP_SEED, ground_field_brush(&b);
    b.op = GF_OP_SET_STAGE, b.value = (float)GF_STAGE_RIPE, ground_field_brush(&b);
    Entity sun = sun_of(w); // (low: long shadows across the rows)
    CTransform* st = sun ? ecs_get(w, sun, COMP_TRANSFORM) : NULL;
    if (st) st->rotation[0] = -22.0f, st->rotation[1] = 60.0f;
    vg_set_cam(ed, -400.0f, -300.0f, 420.0f, 15.0f, -32.0f);
    return !T.fail;
}
static void cs_step(Editor* ed, double el) {
    vg_hold_cam(ed);
    switch (T.vphase) {
    case 0: // the shadows off: the picture and the sun maps' time
        if (el < 2.0) break;
        crops_set_shadows(false);
        vkctx_pass_timing(true), vkctx_pass_stats_reset();
        T.vphase = 1, T.vt = el;
        break;
    case 1:
        if (el - T.vt < 2.0) break;
        T.cs_vsm_off = vg_pass_ms("sombras virtuais do sol");
        vg_grab(ed), T.vphase = 2;
        break;
    case 2:
        if (!ed->vk->grab_ready) break;
        T.cs_luma_off = vg_luma(ed->vk), ed->vk->grab_ready = false;
        crops_set_shadows(true), vkctx_pass_stats_reset();
        T.vphase = 3, T.vt = el;
        break;
    case 3: // on: the same
        if (el - T.vt < 2.0) break;
        T.cs_vsm_on = vg_pass_ms("sombras virtuais do sol");
        T.cs_tiles = crops_stats()->tiles_shadow;
        vg_grab(ed), T.vphase = 4;
        break;
    case 4:
        if (!ed->vk->grab_ready) break;
        T.cs_luma_on = vg_luma(ed->vk), ed->vk->grab_ready = false;
        T.cs_cost[T.cs_rep++] = T.cs_vsm_on - T.cs_vsm_off;
        if (T.cs_rep < 3) { // (3 rounds off, on: their median, the machine's own noise out)
            crops_set_shadows(false), vkctx_pass_stats_reset();
            T.vphase = 1, T.vt = el;
            break;
        }
        vkctx_pass_timing(false);
        T.vphase = 5, T.done = true;
        break;
    default: break;
    }
}
static void cs_check(void) {
    double c0 = T.cs_cost[0], c1 = T.cs_cost[1], c2 = T.cs_cost[2];
    double med = c0 > c1 ? (c1 > c2 ? c1 : c0 > c2 ? c2 : c0) : (c0 > c2 ? c0 : c1 > c2 ? c2 : c1);
    printf("[RealEngine] farm_test cropshadow: the shadows' cost in 3 rounds %.3f, %.3f, %.3f ms: median %.3f ms\n", c0, c1, c2, med);
    T.cs_vsm_off = 0.0, T.cs_vsm_on = med; // (the check below: the median)
    printf("[RealEngine] farm_test cropshadow: the field %.4f bright without the stalks' shadows, %.4f with them (%.1f%% darker); %u near tiles in the sun's maps; "
           "the sun's maps %.3f ms a frame without, %.3f ms with (+%.3f ms)\n",
           T.cs_luma_off, T.cs_luma_on, T.cs_luma_off > 0.0f ? (1.0f - T.cs_luma_on / T.cs_luma_off) * 100.0f : 0.0f, T.cs_tiles, T.cs_vsm_off, T.cs_vsm_on,
           T.cs_vsm_on - T.cs_vsm_off);
    CHECK(T.cs_luma_off > 0.02f, "no picture of the field (%.4f)", T.cs_luma_off);
    CHECK(T.cs_tiles > 0, "no crop tile in the sun's maps");
    CHECK(T.cs_luma_on < T.cs_luma_off * 0.975f, "the stalks cast no shadow (%.4f against %.4f)", T.cs_luma_on, T.cs_luma_off);
    CHECK(T.cs_vsm_on - T.cs_vsm_off <= 0.6, "the stalks' shadows cost %.3f ms (Epic's budget 0.6)", T.cs_vsm_on - T.cs_vsm_off);
}

// --- cropfar (N20): a ripe field from 30 m to 300 m, the camera low over it looking along it: the canopy's shell past
// the stalks (its tiles), the picture with it against without (the far half: its height and light change the look), its
// GPU time against High's budget; a screenshot (farm_crop_far.png) to look at ---
static bool cz_setup(Editor* ed) {
    World* w = &ed->world;
    GroundBrush b = { GF_OP_PLOW, { 15000.0f, 0.0f }, { 1.0f, 0.0f }, 12000.0f, 27000.0f, 1.0f, 25.0f };
    ground_field_brush(&b);
    b.op = GF_OP_SEED, ground_field_brush(&b);
    b.op = GF_OP_SET_STAGE, b.value = (float)GF_STAGE_RIPE, ground_field_brush(&b);
    Entity sun = sun_of(w);
    CTransform* st = sun ? ecs_get(w, sun, COMP_TRANSFORM) : NULL;
    if (st) st->rotation[0] = -18.0f, st->rotation[1] = 160.0f; // (low, ahead: the light through the ears)
    vg_set_cam(ed, -500.0f, 0.0f, 260.0f, 0.0f, -4.0f);
    return !T.fail;
}
static void cz_step(Editor* ed, double el) {
    vg_hold_cam(ed);
    switch (T.vphase) {
    case 0:
        if (el < 2.0) break;
        crops_set_shell(0.0f), vkctx_pass_timing(true), vkctx_pass_stats_reset();
        T.vphase = 1, T.vt = el;
        break;
    case 1:
        if (el - T.vt < 1.5) break;
        T.cf_main_off = vg_pass_ms("passe principal: malhas");
        vg_grab(ed), T.vphase = 2;
        break;
    case 2:
        if (!ed->vk->grab_ready) break;
        T.cf_far_off = vg_luma_rows(ed->vk, 0.25f, 0.55f), vg_keep(ed->vk), ed->vk->grab_ready = false;
        crops_set_shell(300.0f), vkctx_pass_stats_reset();
        T.vphase = 3, T.vt = el;
        break;
    case 3:
        if (el - T.vt < 1.5) break;
        T.cf_shell_ms = vg_pass_ms("Cultivos: dossel ao longe (N20)"), T.cf_main_on = vg_pass_ms("passe principal: malhas");
        T.cf_tiles = crops_stats()->tiles_shell, T.cf_cpu = crops_stats()->cpu_ms;
        vg_grab(ed), T.vphase = 4;
        break;
    case 4:
        if (!ed->vk->grab_ready) break;
        T.cf_far_on = vg_luma_rows(ed->vk, 0.25f, 0.55f), T.cf_diff = vg_diff(ed->vk, 0.0f, 1.0f), ed->vk->grab_ready = false;
        vkctx_pass_timing(false);
        vkctx_request_shot(ed->vk, "farm_crop_far.png");
        T.vphase = 5, T.vt = el;
        break;
    case 5:
        if (el - T.vt > 0.5) T.vphase = 6, T.done = true;
        break;
    default: break;
    }
}
static void cz_check(void) {
    printf("[RealEngine] farm_test cropfar: %u canopy tiles past the stalks (CPU %.3f ms); the far half of the picture %.4f bright without, %.4f with; "
           "the canopy %.3f ms a frame on the GPU (the meshes' pass %.3f -> %.3f ms); the pictures %.4f apart a pixel; farm_crop_far.png\n",
           T.cf_tiles, T.cf_cpu, T.cf_far_off, T.cf_far_on, T.cf_shell_ms, T.cf_main_off, T.cf_main_on, T.cf_diff);
    CHECK(T.cf_tiles > 50, "the canopy's tiles did not come (%u)", T.cf_tiles);
    CHECK(T.cf_diff > 0.002f, "the canopy changed nothing (%.4f per pixel)", T.cf_diff);
    CHECK(T.cf_shell_ms <= 0.2, "the canopy costs %.3f ms (High's budget 0.2)", T.cf_shell_ms);
}

// --- cropgust (N21): the ripe field to 300 m in the wind: the picture's middle band sampled every 0.25 s for 3 s with
// the gusts off, on, off again: the gusts rolling over it make it change over time far more than the stalks' own flutter ---
// (the field's band in 16 x 16 pixel blocks, their mean brightness: a stalk's own sway averages out in a block, a gust's
// patch moving over the field doesn't. Each block's standard deviation over the window's pictures, their mean: the slow
// swell of a gust counts in full, the frame to frame noise (the TSR's jitter, a flutter) barely)
#define CG_BX 160
#define CG_BY 32
#define CG_NS 12
#define CG_SETTLE 0.25 // (s a sample)
#define CG_AVG 8
static float cg_ser[CG_NS][CG_BY][CG_BX];
static uint32_t cg_bx, cg_by;
// (the crops' own time pinned: sample k of every window at the same instant, 0.25 s apart, so each window sees the same
// sway and the same gust passing: the measure the same in every run; the wall clock's windows swung from 1.1x to 1.9x with
// the gust's phase, and from 0.7x to 1.3x without any gust)
static bool cg_asked; // (this sample's picture asked for)
static int cg_got;    // (this sample's pictures so far: CG_AVG of them averaged, the TSR's jitter out)
static bool cg_sample(Editor* ed, int k, double el) { // (true: sample k taken)
    crops_set_clock(20.0 + 0.25 * k);
    if (!cg_asked) {
        if (el - T.vt < CG_SETTLE) return false; // (the TSR's history settled on this instant)
        vg_grab(ed), cg_asked = true;
        return false;
    }
    if (!ed->vk->grab_ready) return false;
    const VkCtx* vk = ed->vk;
    uint32_t w = vk->grab_w, h = vk->grab_h, r0 = (uint32_t)(0.38f * h), r1 = (uint32_t)(0.53f * h);
    uint32_t bx = w / 16u < CG_BX ? w / 16u : CG_BX, by = (r1 - r0) / 16u < CG_BY ? (r1 - r0) / 16u : CG_BY;
    for (uint32_t j = 0; j < by; j++)
        for (uint32_t i = 0; i < bx; i++) {
            double sm = 0.0;
            for (uint32_t y = 0; y < 16u; y++)
                for (uint32_t x = 0; x < 16u; x++) {
                    const uint8_t* px = &vk->grab_px[((size_t)(r0 + j * 16u + y) * w + i * 16u + x) * 3];
                    sm += 0.2126 * px[0] + 0.7152 * px[1] + 0.0722 * px[2];
                }
            cg_ser[k][j][i] = (cg_got ? cg_ser[k][j][i] : 0.0f) + (float)(sm / 256.0 / 255.0 / CG_AVG);
        }
    cg_bx = bx, cg_by = by;
    ed->vk->grab_ready = false;
    if (++cg_got < CG_AVG) {
        vg_grab(ed);
        return false;
    }
    cg_got = 0, cg_asked = false, T.vt = el;
    return true;
}
static float cg_std(int n) { // (the window's n pictures: each block's deviation over time, their mean)
    if (n < 2 || !cg_bx || !cg_by) return 0.0f;
    double t = 0.0;
    for (uint32_t j = 0; j < cg_by; j++)
        for (uint32_t i = 0; i < cg_bx; i++) {
            double m = 0.0, v = 0.0;
            for (int k = 0; k < n; k++) m += cg_ser[k][j][i];
            m /= n;
            for (int k = 0; k < n; k++) v += (cg_ser[k][j][i] - m) * (cg_ser[k][j][i] - m);
            t += sqrt(v / (n - 1));
        }
    return (float)(t / ((double)cg_bx * cg_by));
}
static bool cg_setup(Editor* ed) {
    if (!cz_setup(ed)) return false;
    vg_set_cam(ed, -500.0f, 0.0f, 320.0f, 0.0f, -9.0f);
    crops_set_shell(300.0f);
    return true;
}
static void cg_step(Editor* ed, double el) {
    vg_hold_cam(ed);
    switch (T.vphase) {
    case 0: // (5 s in: the exposure and the canopy settled) three windows: the gusts off, on, off again
        crops_set_clock(20.0);
        if (el < 5.0) break;
        crops_set_gusts(false), T.vphase = 1, T.vt = el, T.cg_k = 0, cg_asked = false, cg_got = 0;
        break;
    case 1:
    case 2:
    case 3:
        if (!cg_sample(ed, T.cg_k, el)) break;
        if (T.cg_k == 5 && T.vphase < 3) vkctx_request_shot(ed->vk, T.vphase == 1 ? "farm_crop_gust_off.png" : "farm_crop_gust_on.png");
        if (++T.cg_k < CG_NS) break;
        if (T.vphase == 1) T.cg_off[0] = cg_std(CG_NS), T.cg_n = CG_NS, crops_set_gusts(!getenv("REALENGINE_TEST_NO_GUST")); // (the variable: a gust missing, to see the check fail)
        else if (T.vphase == 2) T.cg_on[0] = cg_std(CG_NS), T.cg_m = CG_NS, crops_set_gusts(false);
        else T.cg_off2[0] = cg_std(CG_NS), T.cg_o2 = CG_NS, crops_set_gusts(true), crops_set_clock(-1.0), T.done = true;
        T.vphase++, T.cg_k = 0;
        break;
    default: break;
    }
}
static void cg_check(void) {
    float off1 = T.cg_off[0], on = T.cg_on[0], off2 = T.cg_off2[0], off = fmaxf(off1, off2);
    printf("[RealEngine] farm_test cropgust: the field's blocks vary %.5f over 3 s without the gusts (%d pictures; %.5f again after, %d), %.5f with them (%d): %.2fx\n",
           off1, T.cg_n, off2, T.cg_o2, on, T.cg_m, off > 0.0f ? on / off : 0.0f);
    CHECK(T.cg_n >= 10 && T.cg_m >= 10, "the pictures did not come (%d, %d)", T.cg_n, T.cg_m);
    CHECK(on > off * 1.5f, "no gust rolls over the field (%.5f against %.5f)", on, off);
}

// --- cropawns (N19b): do the awns flicker? The camera inside the ripe field at the ears' height (the awns drawn within
// 6 m), the crops' time pinned (no wind): held still, then drifting slowly ahead; each with the awns, then without: the
// pictures one after another, the share of pixels whose brightness jumps more than 20/255 from the one before (held
// still, only the TSR's flicker; drifting, the motion too: the awns' share is the difference). The view
// kept: farm_crop_awns.png
#define CA_N 16
#define CA_STILL_MAX 0.02 // (2% of the pixels; measured 0.12-1.0% with and without the awns)
static bool ca_asked, ca_have;
static double ca_jump[4], ca_mean[4];
static float ca_x; // (the drift: a step a frame, not by the clock: the same motion between the pictures in every run)
static bool ca_setup(Editor* ed) {
    if (!cz_setup(ed)) return false;
    vg_set_cam(ed, 3000.0f, 300.0f, 150.0f, 0.0f, -18.0f);
    return true;
}
static void ca_step(Editor* ed, double el) {
    int ph = T.vphase; // (1..4: still with, still without, drifting with, drifting without)
    crops_set_clock(20.0);
    if (ph == 3 || ph == 4) ca_x += 0.04f; // (0.4 mm a frame: under half a pixel at the ears, a slow walk at 100 fps)
    vg_cam[0] = 3000.0f + ca_x;
    vg_hold_cam(ed);
    if (ph == 0) {
        if (el < 5.0) return;
        crops_set_awns(true), T.vphase = 1, T.vt = el, T.cg_k = 0, ca_asked = ca_have = false;
        return;
    }
    if (ph > 4 || el - T.vt < 1.5) return; // (the history settled)
    if (!ca_asked) {
        vg_grab(ed), ca_asked = true;
        return;
    }
    if (!ed->vk->grab_ready) return;
    const VkCtx* vk = ed->vk;
    if (ca_have && vg_prev && vg_pw == vk->grab_w && vg_ph == vk->grab_h) {
        uint32_t w = vk->grab_w, r0 = (uint32_t)(0.3f * vk->grab_h), r1 = (uint32_t)(0.95f * vk->grab_h);
        uint64_t jumps = 0;
        for (size_t i = (size_t)r0 * w; i < (size_t)r1 * w; i++) {
            const uint8_t *a = &vk->grab_px[i * 3], *b = &vg_prev[i * 3];
            int d = abs((2126 * (a[0] - b[0]) + 7152 * (a[1] - b[1]) + 722 * (a[2] - b[2])) / 10000);
            if (d > 20) jumps++;
        }
        ca_jump[ph - 1] += (double)jumps / ((double)w * (r1 - r0)) / CA_N;
        ca_mean[ph - 1] += vg_diff(vk, 0.3f, 0.95f) / CA_N;
        if (ph == 1 && T.cg_k == 10) vkctx_request_shot(ed->vk, "farm_crop_awns.png"); // (the view, still: to look at)
        T.cg_k++;
    }
    vg_keep(vk), ca_have = true, ed->vk->grab_ready = false, ca_asked = false;
    if (T.cg_k >= CA_N) {
        T.vphase++, T.vt = el, T.cg_k = 0, ca_have = false, ca_x = 0.0f;
        crops_set_awns(T.vphase == 1 || T.vphase == 3);
        if (T.vphase > 4) crops_set_awns(true), T.done = true;
    }
}
static void ca_check(void) {
    static const char* N[4] = { "still, with the awns", "still, without", "drifting, with the awns", "drifting, without" };
    for (int i = 0; i < 4; i++)
        printf("[RealEngine] farm_test cropawns: %s: %.3f%% of the pixels jump over 20/255 a picture, mean difference %.5f\n", N[i], ca_jump[i] * 100.0, ca_mean[i]);
    CHECK(ca_jump[0] <= CA_STILL_MAX, "the picture held still flickers (%.3f%% of its pixels)", ca_jump[0] * 100.0);
}

// --- cropshots (the Lead's look at N20, N19b): the same field photographed: wide at 20 m from its edge, a 12 degree zoom
// on its nearest row's foot, wide at 35 m, from inside the field along it (the stalks giving way to the canopy ~40 m
// ahead), and the first and the last again with the camera moving (sideways at 2 m/s, ahead at 3 m/s: the TSR's history
// in motion, no pattern may show); farm_crop_shot_<n>.png ---
static bool ch_setup(Editor* ed) { return cz_setup(ed); }
static void ch_step(Editor* ed, double el) {
    static const float CAM[6][8] = { // (x, y, z, yaw, pitch, fov, its speed x, y in cm/s)
        { -500.0f, 0.0f, 260.0f, 0.0f, -4.0f, 75.0f, 0.0f, 0.0f }, { -500.0f, 0.0f, 260.0f, 0.0f, -6.5f, 12.0f, 0.0f, 0.0f },
        { -2000.0f, 0.0f, 300.0f, 0.0f, -4.0f, 75.0f, 0.0f, 0.0f }, { 3000.0f, 300.0f, 250.0f, 0.0f, -5.0f, 75.0f, 0.0f, 0.0f },
        { -500.0f, -300.0f, 260.0f, 0.0f, -4.0f, 75.0f, 0.0f, 200.0f }, { 2700.0f, 300.0f, 250.0f, 0.0f, -5.0f, 75.0f, 300.0f, 0.0f } };
    int i = T.vphase;
    if (i >= 6) {
        if (el - T.vt > 1.0) T.done = true;
        return;
    }
    double t0 = i ? T.vt : 0.0, wait = i ? 2.0 : 3.0, mt = el - t0; // (a moving one: 2 s of motion before its picture)
    vg_cam[0] = CAM[i][0] + CAM[i][6] * (float)mt, vg_cam[1] = CAM[i][1] + CAM[i][7] * (float)mt, vg_cam[2] = CAM[i][2];
    vg_cam[3] = CAM[i][3], vg_cam[4] = CAM[i][4];
    ed->cam.fov_deg = CAM[i][5];
    vg_hold_cam(ed);
    if (mt < wait) return;
    char p[64];
    snprintf(p, sizeof p, "farm_crop_shot_%d.png", i + 1);
    vkctx_request_shot(ed->vk, p);
    printf("[RealEngine] farm_test cropshots: %s%s\n", p, CAM[i][6] != 0.0f || CAM[i][7] != 0.0f ? " (moving)" : "");
    T.vphase = i + 1, T.vt = el;
}

// --- cropedge (N29): the field's edge. A 3 m strip of ripe wheat seen along it: the stalks counted with the edge against
// crops_set_edge_draw(false) (15% fewer at least: thinned and bare past the ragged outline). Then a wide ripe field, the
// camera 20 m from its edge (High): the crops' passes with and without the edge, 5 rounds (their median: +0.06 ms at
// most), crops_fill's time (+0.02 ms). Pictures, with the edge and without: farm_crop_edge_<view>.png / _off.png (20 m
// out, close, grazing along it, the strip against the clean soil). REALENGINE_NO_CROP_EDGE=1: the "on" side stays off
// (it must fail) ---
#define CE_ROUNDS 5
#define CE_VIEWS 4
static struct {
    uint32_t on, off, tiles_edge, shell_edge, dropped;
    double gpu[2][CE_ROUNDS], cpu[2], cpu_sum;
    int cpu_n, round, view;
    bool allowed;
} CE;
static const float CE_CAM[CE_VIEWS][5] = { // (x, y, z, yaw, pitch)
    { -2000.0f, 8000.0f, 300.0f, 0.0f, -7.0f },   // (20 m from the wide field's edge)
    { -420.0f, 7900.0f, 230.0f, 20.0f, -24.0f },  // (close)
    { -60.0f, 6500.0f, 135.0f, 84.0f, -7.0f },    // (grazing, along the edge)
    { -1750.0f, -9000.0f, 330.0f, 0.0f, -22.0f }, // (the 3 m strip against the clean soil)
};
static void ce_draw(bool on) { crops_set_edge_draw(on && CE.allowed); }
static void ce_view(Editor* ed, int v) { vg_set_cam(ed, CE_CAM[v][0], CE_CAM[v][1], CE_CAM[v][2], CE_CAM[v][3], CE_CAM[v][4]); }
static void ce_ripe(float x, float y, float len, float width) {
    GroundBrush b = { GF_OP_PLOW, { x, y }, { 1.0f, 0.0f }, width, len, 1.0f, 12.0f };
    ground_field_brush(&b);
    b.op = GF_OP_SEED, ground_field_brush(&b);
    b.op = GF_OP_SET_STAGE, b.value = (float)GF_STAGE_RIPE, ground_field_brush(&b);
}
static bool ce_setup(Editor* ed) {
    memset(&CE, 0, sizeof CE);
    const char* no = getenv("REALENGINE_NO_CROP_EDGE");
    CE.allowed = !(no && !strcmp(no, "1"));
    ce_ripe(0.0f, -9000.0f, 3000.0f, 300.0f);
    ce_ripe(6000.0f, 8000.0f, 12000.0f, 9000.0f);
    Entity sun = sun_of(&ed->world);
    CTransform* st = sun ? ecs_get(&ed->world, sun, COMP_TRANSFORM) : NULL;
    if (st) st->rotation[0] = -35.0f, st->rotation[1] = 60.0f;
    ce_view(ed, 3);
    return !T.fail;
}
static double ce_gpu(void) { return vg_pass_ms("Cultivos (N6)") + vg_pass_ms("Cultivos: dossel ao longe (N20)"); }
static double ce_median(double* v) {
    for (int i = 1; i < CE_ROUNDS; i++) {
        double x = v[i];
        int j = i;
        for (; j > 0 && v[j - 1] > x; j--) v[j] = v[j - 1];
        v[j] = x;
    }
    return v[CE_ROUNDS / 2];
}
static void ce_next(int phase, double el) { T.vphase = phase, T.vt = el, CE.cpu_sum = 0.0, CE.cpu_n = 0; }
static void ce_step(Editor* ed, double el) {
    vg_hold_cam(ed);
    crops_set_clock(20.0); // (the wind the same in every picture and count)
    char p[64];
    switch (T.vphase) {
    case 0: // the strip: counted with the edge (as it starts), then without
        if (el < 4.0) break;
        crops_count(true), ce_next(1, el);
        break;
    case 1:
        if (el - T.vt < 1.5) break;
        CE.on = crops_stats()->counted;
        ce_draw(false), ce_next(2, el);
        break;
    case 2:
        if (el - T.vt < 1.5) break;
        CE.off = crops_stats()->counted;
        crops_count(false), ce_draw(true), ce_view(ed, 0), vkctx_pass_timing(true), ce_next(3, el);
        break;
    case 3: // the cost, 20 m from the wide field's edge: settle with the edge ...
    case 5: // ... and without
        if (el - T.vt < 0.7) {
            vkctx_pass_stats_reset();
            break;
        }
        CE.cpu_sum += crops_stats()->cpu_ms, CE.cpu_n++;
        if (el - T.vt < 2.2) break;
        {
            const int off = T.vphase == 5;
            CE.gpu[off][CE.round] = ce_gpu();
            CE.cpu[off] += CE.cpu_sum / (CE.cpu_n ? CE.cpu_n : 1) / CE_ROUNDS;
            if (!off) {
                CE.tiles_edge = crops_stats()->tiles_edge, CE.shell_edge = crops_stats()->shell_edge, CE.dropped += crops_stats()->edge_dropped;
                ce_draw(false), ce_next(5, el);
            } else if (++CE.round < CE_ROUNDS) ce_draw(true), ce_next(3, el);
            else vkctx_pass_timing(false), CE.view = 0, ce_draw(true), ce_view(ed, 0), ce_next(6, el);
        }
        break;
    case 6: // the pictures: each view with the edge ...
        if (el - T.vt < 2.0) break;
        snprintf(p, sizeof p, "farm_crop_edge_%d.png", CE.view + 1);
        vkctx_request_shot(ed->vk, p), ce_next(7, el);
        break;
    case 7:
        if (el - T.vt < 0.5) break;
        ce_draw(false), ce_next(8, el);
        break;
    case 8: // ... and without
        if (el - T.vt < 2.0) break;
        snprintf(p, sizeof p, "farm_crop_edge_%d_off.png", CE.view + 1);
        vkctx_request_shot(ed->vk, p), ce_next(9, el);
        break;
    case 9:
        if (el - T.vt < 0.5) break;
        ce_draw(true);
        if (++CE.view < CE_VIEWS) ce_view(ed, CE.view), ce_next(6, el);
        else crops_set_clock(-1.0), crops_set_edge_draw(CE.allowed), T.vphase = 10, T.done = true;
        break;
    default: break;
    }
}
static void ce_check(void) {
    const double on = ce_median(CE.gpu[0]), off = ce_median(CE.gpu[1]);
    const float cut = CE.off ? 1.0f - (float)CE.on / (float)CE.off : 0.0f;
    printf("[RealEngine] farm_test cropedge: the 3 m strip: %u stalks with the edge, %u without (%.1f%% fewer)\n", CE.on, CE.off, cut * 100.0f);
    printf("[RealEngine] farm_test cropedge: 20 m from an edge: %u stalk and %u canopy tiles with a grid (%u dropped); the crops' passes %.3f ms "
           "with the edge, %.3f without (+%.3f ms, median of %d); crops_fill %.3f ms with, %.3f without (+%.3f)\n",
           CE.tiles_edge, CE.shell_edge, CE.dropped, on, off, on - off, CE_ROUNDS, CE.cpu[0], CE.cpu[1], CE.cpu[0] - CE.cpu[1]);
    CHECK(CE.off > 1000u, "no strip counted (%u)", CE.off);
    CHECK(cut >= 0.15f, "the edge thins the strip too little (%u against %u)", CE.on, CE.off);
    CHECK(CE.tiles_edge > 0 && CE.shell_edge > 0 && CE.dropped == 0, "the edge tiles (%u stalks', %u canopy's, %u dropped)", CE.tiles_edge, CE.shell_edge, CE.dropped);
    CHECK(on > 0.0 && off > 0.0, "the crops' passes were not timed");
    CHECK(on - off <= 0.06, "the edge costs the GPU %.3f ms (budget 0.06)", on - off);
    CHECK(CE.cpu[0] - CE.cpu[1] <= 0.02, "the edge costs crops_fill %.3f ms (budget 0.02)", CE.cpu[0] - CE.cpu[1]);
}
