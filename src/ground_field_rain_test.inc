// (2026-11-27, chuva no solo) --ground-field-test rain (included by ground_field_test.c; the suite's ground_field_rain):
// a flat 120 m landscape, a 6 x 6 m roof 3 m up, a long one over a car lane, a hole dug where water stands.
//   (a) no Rain: moisture 60/255 exactly, the layer off; a car's sinkage and drive slip as vehicle_soil's car A (the
//       base: dry, on the lane the car under the roof takes; then that car gone and the soil as before it);
//   (b) 30 s of 50 mm/h (Soil Wet Time 20 s): the open ground soaked, under the roof dry, the hole at least as wet;
//       the layer's CPU cost and pass 16's GPU time;
//   (f) saved and read back; a v2 save opens dry;
//   (c) the same car on a lane in the open (sinks and slips more) and on one under the roof (the base's);
//   (d) 5 s paused: not a bit changes;
//   (e) the rain stopped, Soil Dry Time 10 s: dry after 40 s (the standing water drained: Infiltration 500 mm/h, or the
//       puddles would keep the soil wet), and after an hour asleep.
// RE_FIXED_DT makes the game's steps the same every run. With REALENGINE_NO_RAIN_SOIL=1, (b) and (c) fail.
#define RAIN_LAND "GroundFieldRainTestLand"
#define RCHECK(c, ...) do { if (!(c)) { printf("[RealEngine] FAIL: ground_field_rain: " __VA_ARGS__); printf("\n"); R.fail = true; } } while (0)

enum { RP_BASE, RP_SOAK, RP_DRIVE, RP_PAUSE, RP_DRY, RP_DONE };
enum { RC_BASE, RC_OPEN, RC_ROOF, RC_COUNT };
static const float k_rain_lane[RC_COUNT] = { -2000.0f, 2000.0f, -2000.0f };
static const float k_open_at[2] = { 3012.5f, 3512.5f }, k_roof_at[2] = { 3012.5f, -3787.5f }, k_hole_at[2] = { -987.5f, -487.5f };

static struct {
    bool fail, timing;
    int phase, frames;
    double t, wall;
    Entity rain, car[RC_COUNT];
    float sink[RC_COUNT], slip_sum[RC_COUNT];
    int slip_n[RC_COUNT];
    double cpu_sum, cpu_max, gpu_ms, copy_ms;
    int cpu_n;
    uint32_t gpu_frames;
    float held[3], held_mean;
} R;

static void rain_remove_files(void) {
    const char* ext[] = { ".rland", ".rlw", ".rgf" };
    char p[1200];
    for (int k = 0; k < 3; k++) snprintf(p, sizeof p, "%s/Landscapes/%s%s", content_root(), RAIN_LAND, ext[k]), remove(p);
    for (int i = 0; i < 4; i++) snprintf(p, sizeof p, "%s/Landscapes/%s_%d.rmesh", content_root(), RAIN_LAND, i), remove(p);
}

static void rain_spawn(World* w, int i) {
    VehicleAsset* a = veh_temp("VH_RainTestCar", VT_CAR);
    char nm[24];
    snprintf(nm, sizeof nm, "RainCar_%c", 'A' + i);
    R.car[i] = a ? vehicle_spawn(w, a->hash, (float[3]){ -4000.0f, k_rain_lane[i], veh_rest_height(a) + 5.0f }, 0.0f, nm) : ENTITY_NONE;
    RCHECK(R.car[i] != ENTITY_NONE, "the car %s", nm);
    if (R.car[i]) vehicle_set_engine(w, R.car[i], true);
}

static void rain_drive(World* w, int car, bool go) {
    if (!R.car[car]) return;
    VehControls c = { 0 };
    c.throttle = go ? 0.45f : 0.0f, c.brake = go ? 0.0f : 1.0f;
    vehicle_set_controls(w, R.car[car], &c);
    VehInfo vi;
    if (go && R.t > 1.0 && vehicle_info(w, R.car[car], &vi)) {
        R.sink[car] = fmaxf(R.sink[car], vi.sink_cm);
        R.slip_sum[car] += vi.drive_slip, R.slip_n[car]++;
    }
}
static float rain_slip(int car) { return R.slip_n[car] ? R.slip_sum[car] / (float)R.slip_n[car] : 0.0f; }

static void rain_next(int phase) { R.phase = phase, R.t = 0.0, R.frames = 0, R.wall = re_time_seconds(); }

static void rain_values(float v[3]) {
    v[0] = ground_field_rain_moisture(k_open_at[0], k_open_at[1]);
    v[1] = ground_field_rain_moisture(k_roof_at[0], k_roof_at[1]);
    v[2] = ground_field_rain_moisture(k_hole_at[0], k_hole_at[1]);
}

static void rain_save_check(void) { // (f)
    static uint8_t buf[1u << 20];
    float before[3], v2[3], back[3];
    rain_values(before);
    const GroundSample s0 = at(k_open_at[0], k_open_at[1]);
    uint32_t n = ground_field_save_write(buf, sizeof buf), version = 0;
    if (n >= 4) memcpy(&version, buf, 4);
    RCHECK(n > 32768u && version == GF_SAVE_VERSION && GF_SAVE_VERSION == 3u, "(f) the save: %u bytes, version %u", n, version);
    const uint32_t two = 2;
    memcpy(buf, &two, 4);
    bool ok2 = ground_field_save_read(buf, n);
    rain_values(v2);
    const GroundSample dry = at(k_open_at[0], k_open_at[1]);
    RCHECK(ok2 && v2[0] == 0.0f && v2[1] == 0.0f && v2[2] == 0.0f && dry.rain_moisture == 0.0f && dry.moisture == (float)GF_DEF_MOIST / 255.0f,
           "(f) a v2 save opens dry (%.5f %.5f %.5f, moisture %.5f)", v2[0], v2[1], v2[2], dry.moisture);
    memcpy(buf, &version, 4);
    bool ok3 = ground_field_save_read(buf, n);
    rain_values(back);
    const GroundSample s1 = at(k_open_at[0], k_open_at[1]);
    const float tol = 1.0f / 65535.0f;
    RCHECK(ok3 && before[0] > 0.1f && fabsf(back[0] - before[0]) <= tol && fabsf(back[1] - before[1]) <= tol && fabsf(back[2] - before[2]) <= tol &&
           fabsf(s1.moisture - s0.moisture) <= tol,
           "(f) read back: open %.6f -> %.6f, roof %.6f -> %.6f, hole %.6f -> %.6f", before[0], back[0], before[1], back[1], before[2], back[2]);
    printf("[RealEngine] ground_field_rain: (f) GRND %u bytes: open %.6f -> %.6f, hole %.6f -> %.6f; as v2: %.6f\n", n, before[0], back[0],
           before[2], back[2], v2[0]);
}

static void rain_step(Editor* ed, double dt) {
    World* w = &ed->world;
    if (R.phase == RP_DONE) return;
    if (!R.frames && R.phase == RP_BASE) {
        calendar_set(45, 30, 12.0f); // (midsummer noon)
        rain_spawn(w, RC_BASE);
        R.wall = re_time_seconds();
    }
    R.frames++;
    if (R.phase != RP_PAUSE) R.t += dt;
    for (int i = 0; i < RC_COUNT; i++) rain_drive(w, i, (R.phase == RP_BASE && i == RC_BASE && R.t < 6.0) || (R.phase == RP_DRIVE && i != RC_BASE && R.t < 6.0));
    const GroundStats* gs = ground_field_stats();
    switch (R.phase) {
    case RP_BASE:
        if (R.t < 7.0) break;
        { // (a) bit for bit the cell's own
            const GroundSample s = at(k_open_at[0], k_open_at[1]), u = at(k_roof_at[0], k_roof_at[1]);
            RCHECK(s.moisture == (float)GF_DEF_MOIST / 255.0f && u.moisture == (float)GF_DEF_MOIST / 255.0f && s.rain_moisture == 0.0f && !gs->rain_on,
                   "(a) without a Rain: moisture %.9f and %.9f (60/255 = %.9f), rain %.6f, on %d", s.moisture, u.moisture,
                   (float)GF_DEF_MOIST / 255.0f, s.rain_moisture, gs->rain_on);
            // (vehicle_soil's car A, the same car on untouched loam: 1.3 cm, slip 0.04)
            RCHECK(fabsf(R.sink[RC_BASE] - 1.3f) <= 0.25f && fabsf(rain_slip(RC_BASE) - 0.04f) <= 0.02f,
                   "(a) the base car against vehicle_soil's A: sinkage %.2f cm, slip %.3f", R.sink[RC_BASE], rain_slip(RC_BASE));
            printf("[RealEngine] ground_field_rain: (a) moisture %.9f (60/255 %.9f), layer off; base car: sinkage %.2f cm, slip %.3f\n",
                   s.moisture, (float)GF_DEF_MOIST / 255.0f, R.sink[RC_BASE], rain_slip(RC_BASE));
        }
        // (the base car gone, its ruts with it: Play's soil as the level's again)
        ecs_destroy(w, R.car[RC_BASE]), R.car[RC_BASE] = ENTITY_NONE;
        ground_field_end_play(), ground_field_begin_play();
        R.rain = actor(w, COMP_BIT(COMP_RAIN), "Rain", 0, 0, 1000);
        {
            CRain* r = ecs_get(w, R.rain, COMP_RAIN);
            if (r) {
                RCHECK(r->soil_wetting == 1 && r->soil_wet_time == 600.0f && r->soil_puddle_time == 90.0f && r->soil_dry_time == 2400.0f,
                       "the Rain's defaults (%u, %.0f, %.0f, %.0f)", r->soil_wetting, r->soil_wet_time, r->soil_puddle_time, r->soil_dry_time);
                r->intensity = 50.0f, r->wind_speed = 1.0f, r->wind_dir = 0.0f, r->gusts = 0.0f, r->soil_wet_time = 20.0f; // (a slanted map: the cost with the heights)
            }
        }
        rain_next(RP_SOAK);
        break;
    case RP_SOAK:
        if (R.frames > 10) R.cpu_sum += gs->rain_ms, R.cpu_max = fmax(R.cpu_max, gs->rain_ms), R.cpu_n++;
        if (R.t >= 10.0 && !R.timing && !R.gpu_frames) vkctx_pass_timing(true), vkctx_pass_stats_reset(), R.timing = true;
        if (R.t >= 20.0 && R.timing) {
            const GpuPassStat* ps;
            uint32_t n = vkctx_pass_stats(&ps, NULL);
            for (uint32_t i = 0; i < n; i++)
                if (!strcmp(ps[i].name, "agua: chuva no solo (passe 16)") && ps[i].frames) R.gpu_ms = ps[i].ms / ps[i].frames, R.gpu_frames = ps[i].frames;
            for (uint32_t i = 0; i < n; i++) // (the 64 KB to the CPU, apart from the pass)
                if (!strcmp(ps[i].name, "agua: chuva no solo (copia para a CPU)") && ps[i].frames) R.copy_ms = ps[i].ms / ps[i].frames;
            vkctx_pass_timing(false), R.timing = false;
        }
        if (R.t < 30.0) break;
        {
            float v[3];
            rain_values(v);
            WaterGroundMap m = { 0 };
            bool has = water_ground_map(&m);
            float open_cell = -1.0f, roof_cell = -1.0f, water_cm = -1.0f;
            if (has) {
                for (int k = 0; k < 2; k++) {
                    const float* p = k ? k_roof_at : k_open_at;
                    int i = (int)floorf((p[0] - m.u0[0]) / m.cell_cm), j = (int)floorf((p[1] - m.u0[1]) / m.cell_cm);
                    if (i < 0 || j < 0 || i >= (int)WATER_GW_N || j >= (int)WATER_GW_N) continue;
                    const WaterGroundCell* c = &m.cells[j * (int)WATER_GW_N + i];
                    if (k) roof_cell = c->open;
                    else open_cell = c->open, water_cm = c->water_cm;
                }
            }
            printf("[RealEngine] ground_field_rain: (b) 30 s of 50 mm/h: rain moisture open %.4f, under the roof %.4f, the hole %.4f; the map %d "
                   "(age %u, %u read back, open there %.2f / %.2f, water %.2f cm); window %u cells, mean %.3f, open value %.3f\n",
                   v[0], v[1], v[2], has, m.age, water_stats()->ground_maps, open_cell, roof_cell, water_cm, gs->rain_cells, gs->rain_mean, gs->rain_open);
            RCHECK(has && open_cell > 0.99f && roof_cell == 0.0f, "(b) the coarse map (open %.2f, roof %.2f)", open_cell, roof_cell);
            RCHECK(v[0] >= 0.6f, "(b) open sky: rain moisture %.4f < 0.6", v[0]);
            RCHECK(v[1] <= 0.02f, "(b) under the roof: rain moisture %.4f > 0.02", v[1]);
            RCHECK(v[2] >= v[0] - 1.0f / 65535.0f && v[2] >= 0.6f, "(b) the hole: %.4f against the open sky's %.4f", v[2], v[0]);
            const GroundSample s = at(k_open_at[0], k_open_at[1]);
            const float cell = (float)GF_DEF_MOIST / 255.0f;
            RCHECK(fabsf(s.moisture - (1.0f - (1.0f - cell) * (1.0f - s.rain_moisture))) < 1e-6f, "(b) the sample's moisture %.6f with rain %.6f",
                   s.moisture, s.rain_moisture);
            double cpu = R.cpu_n ? R.cpu_sum / R.cpu_n : 0.0;
            printf("[RealEngine] ground_field_rain: cost: CPU %.4f ms a frame (max %.4f, %d frames); GPU pass 16 %.4f ms (%u frames), its copy to the CPU %.4f ms\n", cpu,
                   R.cpu_max, R.cpu_n, R.gpu_ms, R.gpu_frames, R.copy_ms);
            RCHECK(R.cpu_n > 100 && cpu <= 0.05, "cost: CPU %.4f ms > 0.05", cpu);
            RCHECK(R.gpu_frames > 20 && R.gpu_ms <= 0.01, "cost: GPU pass 16 %.4f ms > 0.01 (%u frames)", R.gpu_ms, R.gpu_frames);
        }
        rain_save_check();
        // (the cars of (c) spawned now: the same start as the base's)
        rain_spawn(w, RC_OPEN), rain_spawn(w, RC_ROOF);
        rain_next(RP_DRIVE);
        break;
    case RP_DRIVE:
        if (R.t < 6.5) break;
        {
            const float bs = R.sink[RC_BASE], bl = rain_slip(RC_BASE);
            printf("[RealEngine] ground_field_rain: (c) base %.2f cm slip %.3f; open sky %.2f cm slip %.3f; under the roof %.2f cm slip %.3f\n", bs, bl,
                   R.sink[RC_OPEN], rain_slip(RC_OPEN), R.sink[RC_ROOF], rain_slip(RC_ROOF));
            RCHECK(R.sink[RC_OPEN] > 1.3f * bs && rain_slip(RC_OPEN) > bl, "(c) in the open: sinkage %.2f (base %.2f), slip %.3f (base %.3f)",
                   R.sink[RC_OPEN], bs, rain_slip(RC_OPEN), bl);
            RCHECK(fabsf(R.sink[RC_ROOF] - bs) <= 0.05f * bs && fabsf(rain_slip(RC_ROOF) - bl) <= 0.05f * bl,
                   "(c) under the roof: sinkage %.3f (base %.3f), slip %.4f (base %.4f), not within 5%%", R.sink[RC_ROOF], bs, rain_slip(RC_ROOF), bl);
        }
        rain_values(R.held);
        game_set_paused(true);
        rain_next(RP_PAUSE);
        break;
    case RP_PAUSE:
        if (R.frames == 3) rain_values(R.held), R.held_mean = gs->rain_mean; // (the pause in)
        if (R.frames <= 3 || re_time_seconds() - R.wall < 5.0) break;
        {
            float v[3];
            rain_values(v);
            RCHECK(!memcmp(v, R.held, sizeof v) && gs->rain_mean == R.held_mean && gs->rain_slice == 0,
                   "(d) paused: open %.9f -> %.9f, the window's mean %.9f -> %.9f", R.held[0], v[0], R.held_mean, gs->rain_mean);
            printf("[RealEngine] ground_field_rain: (d) %d frames paused: open %.9f -> %.9f, mean %.9f -> %.9f\n", R.frames, R.held[0], v[0],
                   R.held_mean, gs->rain_mean);
        }
        game_set_paused(false);
        {
            CRain* r = ecs_get(w, R.rain, COMP_RAIN);
            if (r) r->intensity = 0.0f, r->soil_dry_time = 10.0f, r->infiltration = 500.0f;
        }
        rain_next(RP_DRY);
        break;
    case RP_DRY:
        if (R.t < 40.0) break;
        {
            float v[3], z[3];
            rain_values(v);
            ground_field_rain_skip(3600.0f);
            rain_values(z);
            printf("[RealEngine] ground_field_rain: (e) 40 s without rain: open %.4f, the hole %.4f; an hour asleep: %.5f, %.5f\n", v[0], v[2], z[0], z[2]);
            RCHECK(v[0] <= 0.05f, "(e) 40 s dry: %.4f > 0.05", v[0]);
            RCHECK(z[0] <= 0.001f && z[2] <= 0.001f, "(e) an hour later: %.5f, %.5f", z[0], z[2]);
        }
        R.phase = RP_DONE;
        break;
    default: break;
    }
}

bool ground_field_rain_test_done(void) { return R.phase == RP_DONE; }

bool ground_field_rain_test_setup(Editor* ed) {
    memset(&R, 0, sizeof R);
    rain_remove_files();
    World* w = &ed->world;
    ecs_shutdown(w);
    ecs_init(w);
    ed->selected = ENTITY_NONE;
    Entity land = actor(w, COMP_BIT(COMP_LANDSCAPE), "Landscape", 0, 0, 0);
    CLandscape* lc = ecs_get(w, land, COMP_LANDSCAPE);
    snprintf(lc->name, sizeof lc->name, RAIN_LAND);
    lc->size = 12000.0f, lc->res = 128, lc->chunks = 2, lc->height = 0.0f, lc->roughness = 0.0f, lc->seed = 5;
    lc->color[0] = 0.16f, lc->color[1] = 0.20f, lc->color[2] = 0.09f;
    Entity s = actor(w, COMP_BIT(COMP_LIGHT), "Sun", 0, 0, 5000);
    CLight* sl = ecs_get(w, s, COMP_LIGHT);
    sl->type = LIGHT_DIRECTIONAL, sl->intensity = 120000.0f, sl->cast_shadows = 1, sl->color[0] = sl->color[1] = sl->color[2] = 1.0f;
    CTransform* st = ecs_get(w, s, COMP_TRANSFORM);
    st->rotation[0] = -40.0f, st->rotation[1] = 20.0f;
    Entity k = actor(w, COMP_BIT(COMP_LIGHT), "Sky", 0, 0, 4800);
    CLight* kl = ecs_get(w, k, COMP_LIGHT);
    kl->type = LIGHT_SKY, kl->intensity = 1.0f, kl->color[0] = kl->color[1] = kl->color[2] = 1.0f;
    landscape_update(w, ed->vk);
    ground_field_update(w);
    RCHECK(ground_field_stats()->fields == 1, "the landscape's Ground Field");
    if (R.fail) return false;
    GroundBrush hole = { GF_OP_DIG, { -1000.0f, -500.0f }, { 1.0f, 0.0f }, 300.0f, 300.0f, 1.0f, 12.0f };
    ground_field_brush(&hole);
    // the roofs, their underside 3 m up: 6 x 6 m over the sample, 70 x 8 m over the lane
    const float roofs[2][4] = { { 3000.0f, -3800.0f, 6.0f, 6.0f }, { -1000.0f, -2000.0f, 70.0f, 8.0f } };
    for (int i = 0; i < 2; i++) {
        Entity e = editor_spawn_shape(ed, SHAPE_CUBE, (float[3]){ roofs[i][0], roofs[i][1], 310.0f }, 0.0);
        CTransform* t = ecs_get(w, e, COMP_TRANSFORM);
        if (t) t->location[2] = 310.0f, t->scale[0] = roofs[i][2], t->scale[1] = roofs[i][3], t->scale[2] = 0.2f, t->flags = MOBILITY_STATIC;
    }
    ed->cam.pos[0] = -200.0f, ed->cam.pos[1] = -200.0f, ed->cam.pos[2] = 2600.0f;
    ed->cam.yaw = 20.0f, ed->cam.pitch = -62.0f;
    ed->test_step = rain_step;
    editor_play(ed, 0.0);
    return !R.fail;
}

bool ground_field_rain_test_check(Editor* ed) {
    editor_stop(ed, 0.0);
    RCHECK(R.phase == RP_DONE, "stopped at phase %d after %.1f s of it", R.phase, R.t);
    RCHECK(ground_field_rain_moisture(k_open_at[0], k_open_at[1]) == 0.0f, "Stop: the layer 0");
    rain_remove_files();
    printf("[RealEngine] ground_field_rain: %s\n", R.fail ? "failed" : "Rain on the soil OK");
    return !R.fail;
}
