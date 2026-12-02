// S3/N21: compare identical camera and field states while toggling lodging, stalks and ground color.
enum { LY_TALL_BEFORE, LY_TALL_AFTER, LY_COSTS, LY_LUMA_BEFORE, LY_LUMA_HIGH, LY_LUMA_LOW_BEFORE, LY_LUMA_LOW, LY_PHOTOS, LY_DONE };
enum { LY_LODGE, LY_STALKS, LY_SHADE, LY_COST_COUNT };
static struct {
    int phase, round, cost, side, frames, photo, preset;
    uint32_t count[2], tall[2];
    double start, cpu, gpu[LY_COST_COUNT][3][2];
    float luma[4];
    Entity machine;
    bool enabled, grab, photo_pending;
    const char* shots;
} LY;

static void ly_work(int op, float y, float width, float strength, float value) {
    GroundBrush b = { op, { 2000.0f, y }, { 1, 0 }, width, 4000.0f, strength, value };
    ground_field_brush(&b);
}

// Four tire stamps and one combine stamp per iteration, rearmed outside the timed interval.
static double ly_cpu(void) {
    double elapsed[2] = { 0 };
    GroundBrush wheels[4];
    for (int i = 0; i < 4; i++) {
        wheels[i] = (GroundBrush){ GF_OP_RUT, { 5000.0f + (float)i * 175.0f, 0.0f }, { -1, 0 }, 55, 32, 0.6f, 3 };
    }
    GroundBrush head = { GF_OP_SET_STAGE, { 6000, 0 }, { 1, 0 }, 200, 40, 1, GF_STAGE_HARVESTED };
    GroundBrush plot = { GF_OP_SET_STAGE, { 5225, 0 }, { 1, 0 }, 150, 750, 1, GF_STAGE_RIPE };
    GroundBrush windrow = head;
    windrow.op = GF_OP_WINDROW, windrow.value = 0;
    for (int r = 0; r < 256; r++) {
        for (int k = 0; k < 2; k++) {
            int on = (r + k) & 1;
            plot.op = GF_OP_RESET;
            ground_field_brush(&plot);
            plot.op = GF_OP_SET_STAGE;
            plot.value = on ? GF_STAGE_RIPE : GF_STAGE_HARVESTED;
            ground_field_brush(&plot);
            ground_field_brush(&head);
            double start = re_time_seconds();
            for (int i = 0; i < 4; i++) ground_field_brush(&wheels[i]);
            if (on) ground_field_brush(&windrow);
            else ground_field_brush(&head);
            elapsed[on] += (re_time_seconds() - start) * 1000.0;
        }
    }
    plot.op = GF_OP_RESET;
    ground_field_brush(&plot);
    head.op = GF_OP_RESET;
    ground_field_brush(&head);
    return (elapsed[1] - elapsed[0]) / 256.0;
}

static bool ly_setup(Editor* ed) {
    memset(&LY, 0, sizeof LY);
    LY.preset = ed->scalability;
    LY.shots = getenv("REALENGINE_LAY_SHOTS");
    const char* no_lay = getenv("REALENGINE_TEST_NO_LAY");
    LY.enabled = !no_lay || strcmp(no_lay, "1") != 0;
    LY.cpu = ly_cpu();
    cr_stage(-2000, 2000, GF_STAGE_RIPE);
    ly_work(GF_OP_LODGE, 0, 4000, 1, 0);
    vg_set_cam(ed, -300, 0, 220, 0, -12);
    crops_set_clock(2.0f);
    ground_field_set_lay_draw(false, false);
    crops_count(true);
    return true;
}

static void ly_cost_prepare(Editor* ed) {
    bool on = LY.side != 0;
    if (LY.cost == LY_LODGE) {
        ground_field_set_lay_draw(on && LY.enabled, false);
    } else {
        // Put the camera inside the field, with harvested ground filling the view.
        vg_set_cam(ed, 600, 0, 210, 0, -35);
        cr_stage(-2000, 2000, GF_STAGE_HARVESTED);
        if (LY.cost == LY_STALKS || on) ly_work(GF_OP_WINDROW, 0, 4000, 1, 0);
        crops_set_enabled(LY.cost == LY_STALKS);
        ground_field_set_lay_draw(LY.enabled, LY.cost == LY_STALKS && on && LY.enabled);
    }
}

// Capture the same patch of harvested ground at both presets. The grazing views below are for visual review.
static bool ly_sample_luma(Editor* ed, double el, int sample) {
    if (!LY.grab) {
        if (el - LY.start < 2.0) return false;
        vg_grab(ed);
        LY.grab = true;
        return false;
    }
    if (!ed->vk->grab_ready) return false;
    ed->vk->grab_ready = false;
    LY.grab = false;
    LY.luma[sample] = vg_luma_rows(ed->vk, 0.35f, 0.65f);
    LY.start = el;
    return true;
}

static void ly_photo_setup(Editor* ed) {
    static const float camera[4][5] = {
        { 1420, -330, 245, 20, -19 }, { 350, -130, 145, 1, -9 },
        { 1220, -420, 255, 23, -20 }, { 350, 0, 135, 1, -8 }
    };
    int view = LY.photo / 2;
    bool after = (LY.photo & 1) != 0;
    const float* v = camera[view];
    vg_set_cam(ed, v[0], v[1], v[2], v[3], v[4]);
    if (LY.photo == 0) {
        LY.machine = spawn(&ed->world, "/Content/Plugins/FarmThreePoint/VH_Tractor.rvehicle", 2500, 0, 0, "Tractor");
        CHECK(LY.machine, "lay: tractor for the photos");
    } else if (LY.photo == 4) {
        if (LY.machine) ecs_destroy(&ed->world, LY.machine);
        LY.machine = spawn(&ed->world, "/Content/Plugins/FarmHarvester/VH_Harvester.rvehicle", 2750, 0, 0, "Harvester");
        CHECK(LY.machine, "lay: harvester for the photos");
    }
    if (view < 2) {
        cr_stage(-2000, 2000, GF_STAGE_RIPE);
        if (after) {
            GroundBrush rut = { GF_OP_RUT, { 1200, -100 }, { 1, 0 }, 65, 2400, 0.65f, 3 };
            ground_field_brush(&rut);
            rut.at[1] = 100;
            ground_field_brush(&rut);
        }
    } else {
        cr_stage(-2000, 2000, GF_STAGE_HARVESTED);
        if (after) {
            GroundBrush row = { GF_OP_WINDROW, { 1150, 0 }, { 1, 0 }, 200, 2000, 1, 0 };
            ground_field_brush(&row);
        }
    }
}

static void ly_step(Editor* ed, double el) {
    vg_hold_cam(ed);
    // The first Ground Field frame requests RE_EXT asynchronously. Comparisons need the installed pipeline.
    if (render_pipelines_pending()) {
        LY.start = el;
        LY.frames = 0;
        return;
    }
    LY.frames++;
    if (LY.phase <= LY_TALL_AFTER) {
        if (el - LY.start < 2.0 || LY.frames < 30) return;
        LY.count[LY.phase] = crops_stats()->counted;
        LY.tall[LY.phase] = crops_stats()->counted_tall;
        LY.start = el;
        LY.frames = 0;
        if (LY.phase++ == LY_TALL_BEFORE) {
            ground_field_set_lay_draw(LY.enabled, LY.enabled);
        } else {
            crops_count(false);
            // Time four wheel tracks in the same camera/field as farm_crops.
            cr_stage(-2000, 2000, GF_STAGE_RIPE);
            for (int wheel = 0; wheel < 4; wheel++) {
                float y = wheel * 250.0f - 375.0f;
                ly_work(GF_OP_RUT, y, 65, 0.65f, 3.0f);
            }
            vkctx_pass_timing(true);
            ly_cost_prepare(ed);
        }
        return;
    }
    if (LY.phase == LY_COSTS) {
        if (LY.frames == 10) vkctx_pass_stats_reset();
        if (LY.frames < 55 || el - LY.start < 1.0) return;
        double ms = vg_pass_ms(LY.cost == LY_SHADE ? "passe principal: malhas" : "Cultivos (N6)");
        if (LY.cost == LY_SHADE && ms <= 0) ms = render_stats()->gpu_main_ms;
        LY.gpu[LY.cost][LY.round][LY.side] = ms;
        // Reverse the order on alternating pairs to reduce clock/temperature drift.
        int last = (LY.round & 1) == 0;
        if (LY.side == last) {
            LY.round++;
            if (LY.round == 3) LY.round = 0, LY.cost++;
            LY.side = LY.round & 1;
        } else LY.side ^= 1;
        LY.start = el;
        LY.frames = 0;
        if (LY.cost < LY_COST_COUNT) {
            ly_cost_prepare(ed);
        } else {
            vkctx_pass_timing(false);
            crops_set_enabled(true);
            editor_set_scalability(ed, 2, 0.0);
            ground_field_set_lay_draw(LY.enabled, LY.enabled);
            cr_stage(-2000, 2000, GF_STAGE_HARVESTED);
            vg_set_cam(ed, 1400, 0, 150, 0, -70);
            ed->cam.fov_deg = 50;
            LY.phase = LY_LUMA_BEFORE;
        }
        return;
    }
    if (LY.phase <= LY_LUMA_LOW) {
        if (!ly_sample_luma(ed, el, LY.phase - LY_LUMA_BEFORE)) return;
        switch (LY.phase++) {
        case LY_LUMA_BEFORE: ly_work(GF_OP_WINDROW, 0, 220, 1, 0); break;
        case LY_LUMA_HIGH:
            editor_set_scalability(ed, 0, 0.0);
            cr_stage(-2000, 2000, GF_STAGE_HARVESTED);
            break;
        case LY_LUMA_LOW_BEFORE: ly_work(GF_OP_WINDROW, 0, 220, 1, 0); break;
        case LY_LUMA_LOW:
            editor_set_scalability(ed, LY.preset, 0.0);
            if (LY.shots && *LY.shots) { ed->cam.fov_deg = 65; ly_photo_setup(ed); }
            else T.done = true;
            break;
        }
        return;
    }
    if (LY.phase != LY_PHOTOS) return;
    if (LY.photo_pending) {
        if (ed->vk->shot_path[0]) return;
        CHECK(ed->vk->shot_ok, "lay: screenshot %d", LY.photo);
        LY.start = el;
        LY.photo_pending = false;
        if (++LY.photo < 8) ly_photo_setup(ed);
        else LY.phase = LY_DONE, T.done = true;
    } else if (el - LY.start >= 1.5) {
        static const char* names[] = { "trator_perto", "trator_rasante", "colheitadeira_perto", "colheitadeira_rasante" };
        char path[700];
        snprintf(path, sizeof path, "%s/%s_%s.png", LY.shots, names[LY.photo / 2], LY.photo & 1 ? "depois" : "antes");
        vkctx_request_shot(ed->vk, path);
        LY.photo_pending = true;
    }
}

static double ly_cost(int type) {
    double d[3];
    for (int i = 0; i < 3; i++) {
        CHECK(LY.gpu[type][i][0] > 0 && LY.gpu[type][i][1] > 0, "lay: missing GPU timing for %d", type);
        d[i] = LY.gpu[type][i][1] - LY.gpu[type][i][0];
    }
    return d[0] + d[1] + d[2] - fmin(d[0], fmin(d[1], d[2])) - fmax(d[0], fmax(d[1], d[2]));
}

static void ly_check(void) {
    double lodge = ly_cost(LY_LODGE), stalks = ly_cost(LY_STALKS), shade = ly_cost(LY_SHADE);
    float high = LY.luma[0] > 0 ? LY.luma[1] / LY.luma[0] : 0;
    float low = LY.luma[2] > 0 ? LY.luma[3] / LY.luma[2] : 0;
    printf("[RealEngine] farm_test lay: count %u -> %u, tall %u -> %u, windrow/stubble High %.3fx Low %.3fx; CPU %+.3f ms, lodge %+.3f ms, stalks %+.3f ms, shade %+.3f ms\n",
           LY.count[0], LY.count[1], LY.tall[0], LY.tall[1], high, low, LY.cpu, lodge, stalks, shade);
    CHECK(LY.count[0] > 0 && LY.count[0] == LY.count[1] && LY.tall[0] > 0 && LY.tall[1] <= 0.15 * LY.tall[0],
          "lay: tall stalks must fall by 85 percent at unchanged count");
    CHECK(high >= 1.15f && low >= 1.08f, "lay: windrow luminance High %.3fx Low %.3fx", high, low);
    CHECK(LY.cpu <= 0.02 && lodge <= 0.03 && stalks <= 0.10 && shade <= 0.03, "lay: exceeded a CPU/GPU budget");
    crops_set_clock(-1.0f);
}
