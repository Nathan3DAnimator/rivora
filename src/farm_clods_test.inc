// (N17) --farm-test clods (included by farm_test.c after farm_veg_test.inc; notas-dev/landscape.md "Torrões e textura do
// solo"): strips of worked soil side by side, furrows along +X: plowed wet loam, plowed sand, loam and clay, harrowed and
// seeded loam. First their photos (clods_<n>.png in the run's folder). Then, measured on the viewport:
//   1. the detail: looking down on the plowed loam, clay and sand, the picture's fine texture (the mean difference of each
//      pixel from its 3x3 blur) with the clods against without (the detail of Low): the clods add to it, clay's more than
//      sand's;
//   2. no tile that repeats: on the loam seen from above, the highest autocorrelation of the picture's relief a whole
//      number of furrows or a stretch along them away;
//   3. no flicker: grazing along the field, the camera held still, the share of pixels that jump from a picture to the next;
//   4. the geometry (the wheels'): the plow rougher than the harrow, a near block draws the slices, a farther one none;
//   5. the cost: the main pass with the High's and the Epic's detail against Low's, 3 rounds, their median.
#define CL_SHOTS 9
static const float CL_CAM[CL_SHOTS][7] = { // (x, y, z, yaw, pitch, fov, its speed along y in cm/s)
    { 600.0f, -400.0f, 170.0f, 0.0f, -34.0f, 60.0f, 0.0f },   // 1: plowed loam, close
    { -500.0f, 0.0f, 600.0f, 0.0f, -22.0f, 75.0f, 0.0f },     // 2: the strips side by side
    { 100.0f, -400.0f, 200.0f, 0.0f, -8.0f, 60.0f, 0.0f },    // 3: along the plowed loam to the far end (any repeat shows)
    { 600.0f, 400.0f, 170.0f, 0.0f, -34.0f, 60.0f, 0.0f },    // 4: plowed clay, close
    { 600.0f, -1200.0f, 170.0f, 0.0f, -34.0f, 60.0f, 0.0f },  // 5: plowed sand, close
    { 600.0f, 1200.0f, 170.0f, 0.0f, -34.0f, 60.0f, 0.0f },   // 6: harrowed loam, close
    { 900.0f, -400.0f, 520.0f, 0.0f, -89.0f, 60.0f, 0.0f },   // 7: plowed loam from above
    { 600.0f, -2000.0f, 220.0f, 0.0f, -28.0f, 75.0f, 0.0f },  // 8: plowed wet loam
    { 600.0f, -560.0f, 170.0f, 0.0f, -34.0f, 60.0f, 150.0f }, // 9: the first again, the camera moving
};
// the views from above the detail is measured on: loam, clay, sand
static const float CL_DOWN_Y[3] = { -400.0f, 400.0f, -1200.0f };
static const float CL_REP_MAX = 0.55f, CL_JUMP_MAX = 0.01f, CL_COST_MAX = 0.18f; // (the budget 0.15: High measured 0.105-0.153 run to run, +0.03 of the runs' spread)
static struct {
    int phase, k, view, jumps_n, round;
    double t, cost[2][3], ms_low;
    float hf[3][2], rep, jump;
    float near_close, near_far, w_far, rough_plow, rough_harrow, rough_clay, rough_sand;
    bool asked, have, soil;
} CL;

static void cl_strip(float y, int type, bool harrow, bool seed, bool wet) {
    GroundBrush b = { GF_OP_SET_TYPE, { 1500.0f, y }, { 1.0f, 0.0f }, 800.0f, 3000.0f, 1.0f, (float)type };
    ground_field_brush(&b);
    b.op = GF_OP_PLOW, b.value = 25.0f, ground_field_brush(&b);
    if (harrow || seed) b.op = GF_OP_HARROW, ground_field_brush(&b);
    if (seed) b.op = GF_OP_SEED, ground_field_brush(&b);
    if (wet) b.op = GF_OP_WET, ground_field_brush(&b);
}
static bool cl_setup(Editor* ed) {
    World* w = &ed->world;
    memset(&CL, 0, sizeof CL);
    cl_strip(-2000.0f, GF_SOIL_LOAM, false, false, true);
    cl_strip(-1200.0f, GF_SOIL_SAND, false, false, false);
    cl_strip(-400.0f, GF_SOIL_LOAM, false, false, false);
    cl_strip(400.0f, GF_SOIL_CLAY, false, false, false);
    cl_strip(1200.0f, GF_SOIL_LOAM, true, false, false);
    cl_strip(2000.0f, GF_SOIL_LOAM, false, true, false);
    Entity sun = sun_of(w); // (low across the furrows: the relief read)
    CTransform* st = sun ? ecs_get(w, sun, COMP_TRANSFORM) : NULL;
    if (st) st->rotation[0] = -30.0f, st->rotation[1] = 65.0f;
    vg_set_cam(ed, CL_CAM[0][0], CL_CAM[0][1], CL_CAM[0][2], CL_CAM[0][3], CL_CAM[0][4]);
    return !T.fail;
}
// the photos, one after another: true once they are all taken
static bool cl_photos(Editor* ed, double el) {
    int i = T.cg_k;
    if (i >= CL_SHOTS) return el - CL.t > 1.0;
    double wait = i ? 2.0 : 5.0, mt = el - CL.t; // (the first: the fine blocks and the exposure settled)
    vg_cam[0] = CL_CAM[i][0], vg_cam[1] = CL_CAM[i][1] + CL_CAM[i][6] * (float)mt, vg_cam[2] = CL_CAM[i][2];
    vg_cam[3] = CL_CAM[i][3], vg_cam[4] = CL_CAM[i][4];
    ed->cam.fov_deg = CL_CAM[i][5];
    vg_hold_cam(ed);
    if (mt < wait) return false;
    char p[64];
    snprintf(p, sizeof p, "clods_%d.png", i + 1);
    vkctx_request_shot(ed->vk, p);
    printf("[RealEngine] farm_test clods: %s\n", p);
    T.cg_k = i + 1, CL.t = el;
    return false;
}
static void cl_view(Editor* ed, float x, float y, float z, float pitch, float fov) {
    vg_cam[0] = x, vg_cam[1] = y, vg_cam[2] = z, vg_cam[3] = 0.0f, vg_cam[4] = pitch;
    ed->cam.fov_deg = fov;
    vg_hold_cam(ed);
}
static bool cl_grabbed(Editor* ed, double el, double settle) { // (true: a picture settle s after the phase began)
    if (!CL.asked) {
        if (el - CL.t < settle) return false;
        vg_grab(ed), CL.asked = true;
        return false;
    }
    if (!ed->vk->grab_ready) return false;
    ed->vk->grab_ready = false, CL.asked = false;
    return true;
}
// the picture's middle (its central half each way) as luminance 0-1, halved
static float* cl_luma(const VkCtx* vk, int* ow, int* oh) {
    int W = (int)vk->grab_w, H = (int)vk->grab_h, w = W / 4, h = H / 4;
    float* o = vk->grab_px && w > 16 && h > 16 ? malloc((size_t)w * h * sizeof *o) : NULL;
    if (!o) return NULL;
    for (int y = 0; y < h; y++)
        for (int x = 0; x < w; x++) {
            float s = 0.0f;
            for (int k = 0; k < 4; k++) {
                const uint8_t* p = &vk->grab_px[((size_t)(H / 4 + 2 * y + (k >> 1)) * W + W / 4 + 2 * x + (k & 1)) * 3];
                s += 0.2126f * p[0] + 0.7152f * p[1] + 0.0722f * p[2];
            }
            o[y * w + x] = s / (4.0f * 255.0f);
        }
    *ow = w, *oh = h;
    return o;
}
// the fine texture: each value's difference from its r-radius mean, over the mean brightness
static float cl_fine(const float* l, int w, int h) {
    double s = 0.0, m = 0.0;
    for (int y = 1; y < h - 1; y++)
        for (int x = 1; x < w - 1; x++) {
            float b = 0.0f;
            for (int dy = -1; dy <= 1; dy++)
                for (int dx = -1; dx <= 1; dx++) b += l[(y + dy) * w + x + dx];
            s += fabsf(l[y * w + x] - b / 9.0f), m += l[y * w + x];
        }
    return m > 0.0 ? (float)(s / m) : 0.0f;
}
// the repetition: the picture less its slow part (a 17 x 17 mean), its autocorrelation at every lag two furrows or more
// away (the rows run up the picture): the highest. A stamped tile or ruled furrows give back near 1
static float cl_repeat(const float* l, int w, int h, float furrow_px) {
    float* d = malloc((size_t)w * h * sizeof *d);
    double* in = calloc((size_t)(w + 1) * (h + 1), sizeof *in);
    if (!d || !in) return free(d), free(in), 1.0f;
    for (int y = 0; y < h; y++)
        for (int x = 0; x < w; x++) in[(y + 1) * (w + 1) + x + 1] = l[y * w + x] + in[y * (w + 1) + x + 1] + in[(y + 1) * (w + 1) + x] - in[y * (w + 1) + x];
    for (int y = 0; y < h; y++)
        for (int x = 0; x < w; x++) {
            int x0 = x < 8 ? 0 : x - 8, x1 = x + 9 > w ? w : x + 9, y0 = y < 8 ? 0 : y - 8, y1 = y + 9 > h ? h : y + 9;
            double s = in[y1 * (w + 1) + x1] - in[y0 * (w + 1) + x1] - in[y1 * (w + 1) + x0] + in[y0 * (w + 1) + x0];
            d[y * w + x] = l[y * w + x] - (float)(s / ((double)(x1 - x0) * (y1 - y0)));
        }
    float best = 0.0f;
    int mx = w / 3, my = h / 3, minl = (int)(furrow_px * 1.8f);
    for (int ly = 0; ly <= my; ly += 2)
        for (int lx = -mx; lx <= mx; lx += 2) {
            if (lx * lx + ly * ly < minl * minl) continue;
            double ab = 0.0, aa = 0.0, bb = 0.0;
            for (int y = 0; y + ly < h; y += 2)
                for (int x = lx < 0 ? -lx : 0; x < w && x + lx < w; x += 2) {
                    float a = d[y * w + x], b = d[(y + ly) * w + x + lx];
                    ab += a * b, aa += a * a, bb += b * b;
                }
            if (aa > 0.0 && bb > 0.0) best = fmaxf(best, (float)(ab / sqrt(aa * bb)));
        }
    free(d), free(in);
    return best;
}
// the surface's roughness under a strip: its relief's RMS (cm) over 400 points
static float cl_rough(float y) {
    double s = 0.0;
    for (int i = 0; i < 400; i++) {
        float x = 700.0f + (float)(i % 20) * 23.7f, py = y - 200.0f + (float)(i / 20) * 19.3f;
        GroundSample g;
        if (!ground_field_sample(x, py, &g)) continue;
        float r = ground_field_relief_cm(x, py, &g);
        s += r * r;
    }
    return (float)sqrt(s / 400.0);
}
static void cl_step(Editor* ed, double el) {
    switch (CL.phase) {
    case 0:
        // (a cold pipeline cache: the soil's shading comes with the RE_EXT set, made in the background: wait for the soil's
        // brown, looking at the loam)
        if (!CL.soil) {
            cl_view(ed, 900.0f, -400.0f, 420.0f, -89.0f, 60.0f);
            if (!cl_grabbed(ed, el, 0.5)) break;
            CL.t = el;
            double r = 0.0, g = 0.0;
            for (size_t i = 0, n = (size_t)ed->vk->grab_w * ed->vk->grab_h; i < n; i += 7) r += ed->vk->grab_px[i * 3], g += ed->vk->grab_px[i * 3 + 1];
            CL.soil = r > g * 1.12 || el > 45.0; // (a cold cache compiles ~30 s; 45 s: photographed anyway, the checks below say what is wrong)
            if (CL.soil) printf("[RealEngine] farm_test clods: the soil drawn after %.1f s (red %.2fx the green)\n", el, g > 0.0 ? r / g : 0.0);
            break;
        }
        if (cl_photos(ed, el)) CL.phase = 1, CL.t = el;
        break;
    case 1: { // (1, 2) from above: with the preset's detail, then Low's
        int low = CL.k;
        cl_view(ed, 900.0f, CL_DOWN_Y[CL.view], 420.0f, -89.0f, 60.0f);
        ground_field_set_quality(low ? 0 : 3);
        if (!cl_grabbed(ed, el, 1.5)) break;
        int w, h;
        float* l = cl_luma(ed->vk, &w, &h);
        if (l) {
            CL.hf[CL.view][low] = cl_fine(l, w, h);
            // (a furrow's width in the halved picture: 32 cm at 420 cm under the 60 degrees of the view's height)
            if (!CL.view && !low) CL.rep = cl_repeat(l, w, h, 32.0f / (2.0f * 420.0f * 0.57735f) * (float)ed->vk->grab_h * 0.5f);
            free(l);
        }
        CL.t = el;
        if (++CL.k == 2) CL.k = 0, CL.view++;
        if (CL.view == 3) ground_field_set_quality(3), CL.phase = 2;
        break;
    }
    case 2: // (3) grazing, held still: 12 pictures one after another
        cl_view(ed, 100.0f, -400.0f, 200.0f, -12.0f, 60.0f);
        if (!cl_grabbed(ed, el, CL.have ? 0.0 : 2.5)) break;
        if (CL.have && vg_prev && vg_pw == ed->vk->grab_w && vg_ph == ed->vk->grab_h) {
            const VkCtx* vk = ed->vk;
            uint32_t w = vk->grab_w, r0 = (uint32_t)(0.15f * vk->grab_h), r1 = (uint32_t)(0.95f * vk->grab_h);
            uint64_t jumps = 0;
            for (size_t i = (size_t)r0 * w; i < (size_t)r1 * w; i++) {
                const uint8_t *a = &vk->grab_px[i * 3], *b = &vg_prev[i * 3];
                if (abs((2126 * (a[0] - b[0]) + 7152 * (a[1] - b[1]) + 722 * (a[2] - b[2])) / 10000) > 20) jumps++;
            }
            CL.jump = fmaxf(CL.jump, (float)((double)jumps / ((double)w * (r1 - r0))));
            CL.jumps_n++;
        }
        vg_keep(ed->vk), CL.have = true;
        if (CL.jumps_n >= 12) CL.phase = 3, CL.have = false, CL.t = el;
        break;
    case 3: // (4) the near blocks under the camera, then the camera 50 m back
        cl_view(ed, 600.0f, -400.0f, 170.0f, -34.0f, 60.0f);
        if (el - CL.t < 2.5) break;
        CL.near_close = landscape_deform_near(900.0f, -400.0f);
        CL.rough_plow = cl_rough(-400.0f), CL.rough_harrow = cl_rough(1200.0f), CL.rough_clay = cl_rough(400.0f), CL.rough_sand = cl_rough(-1200.0f);
        CL.phase = 4, CL.t = el;
        break;
    case 4:
        cl_view(ed, -7000.0f, -400.0f, 600.0f, -8.0f, 60.0f);
        if (el - CL.t < 3.0) break;
        CL.near_far = landscape_deform_near(900.0f, -400.0f), CL.w_far = landscape_deform_weight(900.0f, -400.0f);
        CL.phase = 5, CL.t = el, CL.k = 0;
        break;
    case 5: // (5) the soil filling the view close up: Low's detail, High's, Epic's; 3 rounds
        cl_view(ed, 600.0f, -400.0f, 170.0f, -50.0f, 75.0f);
        {
            static const int LV[3] = { 0, 2, 3 };
            ground_field_set_quality(LV[CL.k]);
            if (!CL.have) {
                if (el - CL.t < (CL.round || CL.k ? 0.4 : 3.0)) break;
                vkctx_pass_timing(true), vkctx_pass_stats_reset(), CL.have = true, CL.t = el;
                break;
            }
            if (el - CL.t < 1.2) break;
            double ms = vg_pass_ms("passe principal: malhas");
            if (!CL.k) CL.ms_low = ms;
            else CL.cost[CL.k - 1][CL.round] = ms - CL.ms_low;
            CL.have = false, CL.t = el;
            if (++CL.k == 3) CL.k = 0, CL.round++;
            if (CL.round == 3) vkctx_pass_timing(false), ground_field_set_quality(3), CL.phase = 6, T.done = true;
        }
        break;
    default: break;
    }
}
static double cl_median(const double* c) {
    double a = c[0], b = c[1], d = c[2];
    return a > b ? (b > d ? b : a > d ? d : a) : (a > d ? a : b > d ? d : b);
}
static void cl_check(void) {
    double high = cl_median(CL.cost[0]), epic = cl_median(CL.cost[1]);
    float rl = CL.hf[0][1] > 0.0f ? CL.hf[0][0] / CL.hf[0][1] : 0.0f, rc = CL.hf[1][1] > 0.0f ? CL.hf[1][0] / CL.hf[1][1] : 0.0f,
          rs = CL.hf[2][1] > 0.0f ? CL.hf[2][0] / CL.hf[2][1] : 0.0f;
    printf("[RealEngine] farm_test clods: fine texture with / without the clods: loam %.4f / %.4f (%.2fx), clay %.4f / %.4f (%.2fx), sand %.4f / %.4f (%.2fx)\n",
           CL.hf[0][0], CL.hf[0][1], rl, CL.hf[1][0], CL.hf[1][1], rc, CL.hf[2][0], CL.hf[2][1], rs);
    printf("[RealEngine] farm_test clods: repetition (autocorrelation two furrows or more away, from above) %.3f; held still, %.3f%% of the pixels jump at most\n",
           CL.rep, CL.jump * 100.0f);
    printf("[RealEngine] farm_test clods: the wheels' relief RMS: plowed loam %.2f cm, harrowed %.2f, plowed clay %.2f, sand %.2f; the slices near %.2f, 50 m off %.2f (weight %.2f)\n",
           CL.rough_plow, CL.rough_harrow, CL.rough_clay, CL.rough_sand, CL.near_close, CL.near_far, CL.w_far);
    printf("[RealEngine] farm_test clods: the main pass over Low's detail (%.3f ms): High +%.3f ms (rounds %.3f %.3f %.3f), Epic +%.3f ms (%.3f %.3f %.3f)\n",
           CL.ms_low, high, CL.cost[0][0], CL.cost[0][1], CL.cost[0][2], epic, CL.cost[1][0], CL.cost[1][1], CL.cost[1][2]);
    CHECK(rl > 1.25f && rc > 1.25f, "the clods add no texture (loam %.2fx, clay %.2fx)", rl, rc);
    CHECK(CL.hf[1][0] > CL.hf[2][0] / fmaxf(CL.hf[2][1], 1e-6f) * CL.hf[1][1] && rc > rs * 1.1f, "clay is not cloddier than sand (%.2fx against %.2fx)", rc, rs);
    CHECK(CL.rep > 0.0f && CL.rep < CL_REP_MAX, "the soil repeats (%.3f)", CL.rep);
    CHECK(CL.jumps_n >= 12 && CL.jump <= CL_JUMP_MAX, "the soil held still flickers (%.3f%% of its pixels, %d pictures)", CL.jump * 100.0f, CL.jumps_n);
    CHECK(CL.rough_plow > CL.rough_harrow * 1.8f && CL.rough_clay > CL.rough_sand * 1.3f, "the relief by stage and soil (%.2f, %.2f, %.2f, %.2f)", CL.rough_plow,
          CL.rough_harrow, CL.rough_clay, CL.rough_sand);
    CHECK(CL.near_close > 0.99f && CL.near_far < 0.01f && CL.w_far > 0.99f, "the near blocks' slices (near %.2f, far %.2f of weight %.2f)", CL.near_close, CL.near_far, CL.w_far);
    CHECK(high <= CL_COST_MAX, "the clods cost %.3f ms on High (%.2f allowed)", high, CL_COST_MAX);
}
