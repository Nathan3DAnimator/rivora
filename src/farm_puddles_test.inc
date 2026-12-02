// (N18) --farm-test puddles (included by farm_test.c after farm_clods_test.inc; notas-dev/landscape.md "Água no campo"):
// a plowed strip (furrows along +X) and a harrowed one with a wheel's rut, 4 mm of water standing on them (a Rain actor
// with its drops, splashes and rings off, so only the water changes a picture). First the photos (puddles_<n>.png).
// Then, measured on the viewport, on the open water's own picture (white on black: REALENGINE_WATER_MASK in the Unlit
// view; the same for the water of before N18):
//   1. the furrows: looking down, where the micro relief is low (ground_field_relief_cm: the lowest quarter, the furrows'
//      bottoms and the hollows) the water stands, on the highest quarter not;
//   2. the rut: the same, in the wheel's track against the flat ground beside it;
//   3. the cost: the water's passes and the main pass with the soil's water against without (3 rounds, their median);
//   4. drying: the rain stops, the ground drinks: the water left in the furrows' view shrinks.
// Last, a ripe field to the horizon seen grazing (n20.png: the canopy past the stalks, N20).
// REALENGINE_NO_SOIL_WATER=1 runs it as before N18 (the photos puddles_before_<n>.png; 1 and 2 must fail).
#define PU_SHOTS 4
static const float PU_CAM[PU_SHOTS][5] = { // (x, y, z, yaw, pitch)
    { 600.0f, -400.0f, 190.0f, 0.0f, -30.0f }, // 1: the plowed strip, close
    { 100.0f, -400.0f, 130.0f, 0.0f, -9.0f },  // 2: grazing along its furrows
    { 700.0f, 600.0f, 220.0f, 0.0f, -32.0f },  // 3: the rut
    { -300.0f, 100.0f, 560.0f, 0.0f, -22.0f }, // 4: both strips
};
static const float PU_COST_MAX = 0.30f; // (ms over the same frame without the soil's water: the budget 0.2 and the runs' spread)
typedef struct PuMeasure {
    float low_share, high_share, all_share; // the share of the pixels under water in the low places, on the high ones, of all
    int nlow, nhigh;
} PuMeasure;
static struct {
    int phase, k, round, shot;
    double t, cost[3], gpu_on[3], ms_off;
    bool asked, soil, before;
    Entity rain;
    PuMeasure furrow, rut, dry;
} PU;

static void pu_setenv(const char* name, bool on) { // (water.c reads them every frame)
#ifdef _WIN32
    _putenv_s(name, on ? "1" : "");
#else
    if (on) setenv(name, "1", 1);
    else unsetenv(name);
#endif
}
static void pu_env(bool off) { pu_setenv("REALENGINE_NO_SOIL_WATER", off); }
static CRain* pu_rain(Editor* ed) { return PU.rain ? ecs_get(&ed->world, PU.rain, COMP_RAIN) : NULL; }
static bool pu_setup(Editor* ed) {
    World* w = &ed->world;
    memset(&PU, 0, sizeof PU);
    PU.before = getenv("REALENGINE_NO_SOIL_WATER") != NULL;
    cl_strip(-400.0f, GF_SOIL_LOAM, false, false, false);
    cl_strip(600.0f, GF_SOIL_LOAM, true, false, false);
    GroundBrush rut = { GF_OP_RUT, { 1500.0f, 600.0f }, { 1.0f, 0.0f }, 60.0f, 3000.0f, 0.7f, 10.0f };
    ground_field_brush(&rut);
    PU.rain = actor(w, COMP_BIT(COMP_RAIN), "Rain", 0, 0, 500);
    CRain* r = pu_rain(ed);
    CHECK(r, "no Rain actor");
    if (!r) return false;
    r->intensity = 5.0f, r->water_gain = 1.0f, r->start_water = 4.0f, r->infiltration = 0.0f, r->evaporation = 0.0f;
    r->drops = 0.0f, r->splashes = 0.0f, r->ripples = 0.0f, r->streaks = 0.0f, r->surface_splashes = 0.0f, r->wall_drops = 0.0f;
    r->mist = 0.0f, r->thunder = 0.0f, r->lightning = 0.0f, r->lens_water = 0.0f, r->gusts = 0.0f, r->sound_volume = 0.0f;
    r->puddles = 1.0f, r->wetness = 1.0f, r->flow = 1.0f;
    Entity sun = sun_of(w);
    CTransform* st = sun ? ecs_get(w, sun, COMP_TRANSFORM) : NULL;
    if (st) st->rotation[0] = -28.0f, st->rotation[1] = 70.0f; // (low, across the furrows)
    vg_set_cam(ed, PU_CAM[0][0], PU_CAM[0][1], PU_CAM[0][2], PU_CAM[0][3], PU_CAM[0][4]);
    return !T.fail;
}
static void pu_view(Editor* ed, float x, float y, float z, float yaw, float pitch) {
    vg_cam[0] = x, vg_cam[1] = y, vg_cam[2] = z, vg_cam[3] = yaw, vg_cam[4] = pitch;
    ed->cam.fov_deg = 60.0f;
    vg_hold_cam(ed);
}
static bool pu_grabbed(Editor* ed, double el, double settle) {
    if (!PU.asked) {
        if (el - PU.t < settle) return false;
        vg_grab(ed), PU.asked = true;
        return false;
    }
    if (!ed->vk->grab_ready) return false;
    ed->vk->grab_ready = false, PU.asked = false;
    return true;
}
static int pu_cmp(const void* a, const void* b) { return *(const float*)a < *(const float*)b ? -1 : 1; }
// The open water's picture: each sampled pixel's place on the ground (the view's ray down to the soil there), under water
// (over half white) or not, in the low places and on the high ones. rut: by the cells' height (the track against the flat
// ground beside it); else by the micro relief (its lowest and highest quarters)
static void pu_measure(Editor* ed, bool rut, PuMeasure* m) {
    memset(m, 0, sizeof *m);
    const VkCtx* vk = ed->vk;
    if (!vk->grab_px) return;
    int W = (int)vk->grab_w, H = (int)vk->grab_h;
    float fwd[3], right[3], up[3];
    level_camera_basis(&ed->cam, fwd, right, up);
    float th = tanf(ed->cam.fov_deg * 0.5f * 0.017453293f), asp = (float)W / (float)H;
    enum { PU_MAX = 40000 };
    static float key[PU_MAX], sorted[PU_MAX];
    static uint8_t wet[PU_MAX];
    int n = 0, under = 0;
    for (int py = H / 6; py < H * 5 / 6 && n < PU_MAX; py += 5)
        for (int px = W / 6; px < W * 5 / 6 && n < PU_MAX; px += 5) {
            float nx = (((float)px + 0.5f) / (float)W * 2.0f - 1.0f) * th, ny = (1.0f - ((float)py + 0.5f) / (float)H * 2.0f) * th / asp; // (the FOV is horizontal)
            float d[3];
            for (int k = 0; k < 3; k++) d[k] = fwd[k] + right[k] * nx + up[k] * ny;
            if (d[2] > -0.05f) continue;
            float x = 0.0f, y = 0.0f, z = 0.0f;
            GroundSample g;
            bool on = true;
            for (int it = 0; it < 3 && on; it++) { // (down to the soil's own height there)
                float t = (z - ed->cam.pos[2]) / d[2];
                x = ed->cam.pos[0] + d[0] * t, y = ed->cam.pos[1] + d[1] * t;
                on = ground_field_sample(x, y, &g);
                z = g.height_cm;
            }
            if (!on || !g.touched) continue;
            const uint8_t* a = &vk->grab_px[((size_t)py * W + px) * 3];
            key[n] = rut ? g.height_cm : ground_field_relief_cm(x, y, &g);
            wet[n] = a[1] > 128, under += wet[n], n++;
        }
    if (n < 1000) return;
    float lo, hi;
    if (rut) lo = -6.0f, hi = -0.3f;
    else {
        memcpy(sorted, key, (size_t)n * sizeof *key);
        qsort(sorted, (size_t)n, sizeof *sorted, pu_cmp);
        lo = sorted[n / 4], hi = sorted[n * 3 / 4];
    }
    int cl = 0, chh = 0;
    for (int i = 0; i < n; i++) {
        if (key[i] <= lo) cl += wet[i], m->nlow++;
        else if (key[i] >= hi) chh += wet[i], m->nhigh++;
    }
    if (m->nlow) m->low_share = (float)cl / (float)m->nlow;
    if (m->nhigh) m->high_share = (float)chh / (float)m->nhigh;
    m->all_share = (float)under / (float)n;
}
// from above, the open water's own picture: true once measured
static bool pu_water(Editor* ed, double el, float y, bool rut, PuMeasure* m, double settle) {
    pu_view(ed, 900.0f, y, 300.0f, 0.0f, -89.0f);
    ed->view_mode = VIEW_UNLIT, pu_setenv("REALENGINE_WATER_MASK", true);
    if (!pu_grabbed(ed, el, settle)) return false;
    PU.t = el;
    pu_measure(ed, rut, m);
    ed->view_mode = VIEW_LIT, pu_setenv("REALENGINE_WATER_MASK", false);
    return true;
}
static void pu_shot(Editor* ed, const char* what) {
    char p[64];
    snprintf(p, sizeof p, "puddles_%s%s.png", PU.before ? "before_" : "", what);
    vkctx_request_shot(ed->vk, p);
    printf("[RealEngine] farm_test puddles: %s\n", p);
}
static double pu_gpu_ms(double* water_main) {
    const GpuPassStat* ps;
    uint32_t n = vkctx_pass_stats(&ps, NULL);
    double all = 0.0, wm = 0.0;
    for (uint32_t i = 0; i < n; i++) {
        double ms = ps[i].frames ? ps[i].ms / ps[i].frames : 0.0;
        all += ms;
        if (!strcmp(ps[i].name, "passe principal: malhas") || !strcmp(ps[i].name, "agua (chuva, ondas, oceano)")) wm += ms;
    }
    *water_main = wm;
    return all;
}
static void pu_step(Editor* ed, double el) {
    switch (PU.phase) {
    case 0: // (the soil drawn: a cold pipeline cache makes the RE_EXT set in the background; the water run down into place)
        pu_view(ed, PU_CAM[0][0], PU_CAM[0][1], PU_CAM[0][2], PU_CAM[0][3], PU_CAM[0][4]);
        // (a cold pipeline cache: until the RE_EXT set is made the landscape is drawn plain: wait for the soil's brown)
        if (!PU.soil) {
            if (el < 12.0 || !pu_grabbed(ed, el, 0.5)) break;
            PU.t = el;
            double rr = 0.0, gg = 0.0;
            for (size_t i = 0, n = (size_t)ed->vk->grab_w * ed->vk->grab_h; i < n; i += 7) rr += ed->vk->grab_px[i * 3], gg += ed->vk->grab_px[i * 3 + 1];
            PU.soil = rr > gg * 1.12 || el > 130.0; // (a cold cache: the RE_EXT set compiles for over a minute; 130 s: photographed anyway, the checks below say what is wrong)
            if (PU.soil) printf("[RealEngine] farm_test puddles: the soil drawn after %.1f s (red %.2fx the green)\n", el, gg > 0.0 ? rr / gg : 0.0);
            break;
        }
        if (el - PU.t < 2.0) break;
        PU.phase = 1, PU.t = el;
        break;
    case 1: { // the photos
        const float* c = PU_CAM[PU.shot];
        pu_view(ed, c[0], c[1], c[2], c[3], c[4]);
        if (el - PU.t < 2.0) break;
        char what[8];
        snprintf(what, sizeof what, "%d", PU.shot + 1);
        pu_shot(ed, what);
        PU.t = el;
        if (++PU.shot == PU_SHOTS) PU.phase = 2;
        break;
    }
    case 2: // 1: the furrows
        if (pu_water(ed, el, -400.0f, false, &PU.furrow, 2.0)) PU.phase = 3;
        break;
    case 3: // 2: the rut
        if (pu_water(ed, el, 600.0f, true, &PU.rut, 2.0)) PU.phase = 4, PU.asked = false, PU.k = 0, PU.t = el;
        break;
    case 4: { // 3: the cost, the soil filling the view: without the soil's water, then with it; 3 rounds
        pu_view(ed, 600.0f, -400.0f, 190.0f, 0.0f, -35.0f);
        int on = PU.k & 1;
        pu_env(!on || PU.before);
        if (!PU.asked) {
            if (el - PU.t < 1.0) break;
            vkctx_pass_timing(true), vkctx_pass_stats_reset(), PU.asked = true, PU.t = el;
            break;
        }
        if (el - PU.t < 1.2) break;
        double wm, all = pu_gpu_ms(&wm);
        if (!on) PU.ms_off = wm;
        else PU.cost[PU.round] = wm - PU.ms_off, PU.gpu_on[PU.round] = all;
        PU.asked = false, PU.t = el;
        if (++PU.k == 2) PU.k = 0, PU.round++;
        if (PU.round == 3) {
            vkctx_pass_timing(false), pu_env(PU.before);
            CRain* r = pu_rain(ed);
            if (r) r->intensity = 0.0f, r->infiltration = 1800.0f, r->dry_time = 5.0f; // (it stops; the ground drinks 5 mm every 10 s)
            PU.phase = 5, PU.t = el;
        }
        break;
    }
    case 5: // 4: 16 s later
        pu_view(ed, 900.0f, -400.0f, 300.0f, 0.0f, -89.0f);
        if (el - PU.t < 16.0) break;
        PU.phase = 6, PU.t = el;
        break;
    case 6:
        if (pu_water(ed, el, -400.0f, false, &PU.dry, 1.5)) PU.phase = 7, PU.t = el;
        break;
    case 7:
        pu_view(ed, PU_CAM[0][0], PU_CAM[0][1], PU_CAM[0][2], PU_CAM[0][3], PU_CAM[0][4]);
        if (el - PU.t < 2.0) break;
        pu_shot(ed, "dry");
        PU.phase = 8, PU.t = el;
        break;
    case 8: { // N20: no rain; a ripe field to the landscape's far side
        if (el - PU.t < 0.5) break;
        if (PU.rain) ecs_destroy(&ed->world, PU.rain), PU.rain = 0;
        GroundBrush b = { GF_OP_PLOW, { 500.0f, 0.0f }, { 1.0f, 0.0f }, 16000.0f, 28000.0f, 1.0f, 25.0f };
        ground_field_brush(&b);
        b.op = GF_OP_SEED, ground_field_brush(&b);
        b.op = GF_OP_SET_STAGE, b.value = (float)GF_STAGE_RIPE, ground_field_brush(&b);
        PU.phase = 9, PU.t = el;
        break;
    }
    case 9:
        pu_view(ed, -13000.0f, 0.0f, 330.0f, 0.0f, -4.0f);
        if (el - PU.t < 6.0) break;
        vkctx_request_shot(ed->vk, "n20.png");
        printf("[RealEngine] farm_test puddles: n20.png\n");
        PU.phase = 10, PU.t = el;
        break;
    case 10:
        pu_view(ed, -13000.0f, 0.0f, 330.0f, 0.0f, -4.0f);
        if (el - PU.t > 1.0) PU.phase = 11, T.done = true;
        break;
    default: break;
    }
}
static void pu_check(void) {
    const PuMeasure *f = &PU.furrow, *r = &PU.rut, *d = &PU.dry;
    double cost = cl_median(PU.cost), gpu = cl_median(PU.gpu_on);
    printf("[RealEngine] farm_test puddles: furrows: under water %.1f%% of the low quarter, %.1f%% of the high quarter (%.1f%% of all); %d + %d samples\n",
           f->low_share * 100.0f, f->high_share * 100.0f, f->all_share * 100.0f, f->nlow, f->nhigh);
    printf("[RealEngine] farm_test puddles: rut: under water %.1f%% of the track, %.1f%% of the ground beside it; %d + %d samples\n", r->low_share * 100.0f,
           r->high_share * 100.0f, r->nlow, r->nhigh);
    printf("[RealEngine] farm_test puddles: dried: under water in the furrows' view %.1f%% -> %.1f%%\n", f->all_share * 100.0f, d->all_share * 100.0f);
    printf("[RealEngine] farm_test puddles: the soil's water over the same frame without it (water + main pass): %+.3f ms (rounds %+.3f %+.3f %+.3f); the frame's GPU passes %.2f ms\n",
           cost, PU.cost[0], PU.cost[1], PU.cost[2], gpu);
    CHECK(f->nlow > 200 && f->nhigh > 200, "the soil was not in the view (%d, %d samples)", f->nlow, f->nhigh);
    CHECK(f->low_share > 0.25f && f->low_share > f->high_share * 4.0f, "the water does not gather in the furrows (%.1f%% of the low, %.1f%% of the crests)",
          f->low_share * 100.0f, f->high_share * 100.0f);
    CHECK(r->nlow > 100 && r->low_share > 0.8f && r->low_share > r->high_share * 1.8f, "the water does not gather in the rut (%.1f%% against %.1f%%, %d samples)",
          r->low_share * 100.0f, r->high_share * 100.0f, r->nlow);
    CHECK(d->all_share < f->all_share * 0.5f, "the field does not dry (%.1f%% -> %.1f%%)", f->all_share * 100.0f, d->all_share * 100.0f);
    CHECK(cost <= PU_COST_MAX, "the soil's water costs %.3f ms (%.2f allowed)", cost, PU_COST_MAX);
    CHECK(gpu > 0.0 && gpu <= 11.1, "the frame's GPU time is out of the farm's budget (%.2f ms, 11.1 allowed)", gpu);
}
