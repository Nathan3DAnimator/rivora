// (farm: the deep soil) The subsoiler's and the rough soil's tests (--farm-test subsoiler | rough; included by farm_test.c
// after farm_lot5_test.inc; notas-dev/landscape.md "Subsolador e solo irregular"):
//   subsoiler: a tractor with VH_Subsoiler beside one with a plow at the same depth, on the same packed loam: the
//     subsoiler pulls harder (the draft), its tractor slips on the hard soil; behind it the compaction is broken to its depth
//     and the surface heaved up along its shanks.
//   rough: a tractor at 10 km/h across plowed soil (its furrows across the way), then harrowed, then a packed track: the
//     cab's vertical acceleration (RMS) is the highest on the plowed, then the harrowed, then the track.

// --- subsoiler ---
static Entity ss_plow(World* w, float x, float y, float depth) { // (the same three bottoms as the plow test's, deeper)
    VehicleAsset* a = veh_temp("VH_FarmTestDeepPlow", VT_TRUCK);
    if (!a) return ENTITY_NONE;
    a->nparts = 0, a->kind = VK_TRUCK, a->mass = 900, a->drag = 0.2f, a->ngears = 0;
    a->extent[0] = 70, a->extent[1] = 90, a->extent[2] = 20, a->com[0] = a->com[1] = a->com[2] = 0;
    VehPart* h = veh_add_part(a, VP_HITCH, "Hitch", NULL, 80, 0, 0);
    if (h) h->p[0] = VH_THREE_POINT;
    for (int k = 0; k < 3; k++) {
        char n[16];
        snprintf(n, sizeof n, "Bottom_%d", k);
        VehPart* t = veh_add_part(a, VP_TOOL, n, n, -40, -40.0f + 40.0f * k, -75);
        if (t) t->p[0] = VTOOL_MOLDBOARD, t->p[1] = 40, t->p[2] = depth, t->p[3] = GF_OP_PLOW;
    }
    return vehicle_spawn(w, a->hash, (float[3]){ x, y, 60.0f }, 0.0f, "DeepPlow");
}
static bool ss_setup(Editor* ed) {
    World* w = &ed->world;
    // (a deep implement wants a big tractor: VH_Tractor4WD, 7.5 t ballasted, all four driven, wide tires; the plow on one too)
    T.tractor = spawn(w, "/Content/Plugins/FarmThreePoint/VH_Tractor4WD.rvehicle", -4000.0f, -800.0f, 0.0f, "Tractor");
    T.tractor2 = spawn(w, "/Content/Plugins/FarmThreePoint/VH_Tractor4WD.rvehicle", -4000.0f, 800.0f, 0.0f, "Tractor2");
    T.seeder = spawn(w, "/Content/Plugins/FarmTillage/VH_Subsoiler.rvehicle", -4300.0f, -800.0f, 0.0f, "Subsoiler");
    T.plow = ss_plow(w, -4300.0f, 800.0f, 50.0f);
    CHECK(T.tractor && T.tractor2 && T.seeder && T.plow, "the tractors, the subsoiler and the plow");
    GroundBrush b = { GF_OP_COMPACT, { -1500.0f, 0.0f }, { 1.0f, 0.0f }, 3000.0f, 6000.0f, 0.4f, 0.0f }; // (a packed loam)
    ground_field_brush(&b);
    GroundSample g;
    ground_field_sample(-1500.0f, -800.0f - 60.0f, &g), T.comp_before = g.compaction;
    ed->cam.pos[0] = -3200.0f, ed->cam.pos[1] = -2200.0f, ed->cam.pos[2] = 500.0f, ed->cam.yaw = 70.0f, ed->cam.pitch = -18.0f;
    return !T.fail;
}
static void ss_step(Editor* ed, double el) {
    World* w = &ed->world;
    VehInfo a, b;
    switch (T.pphase) {
    case 0:
        if (el < 0.5) break;
        CHECK(vehicle_couple(w, T.seeder, T.tractor, true) && vehicle_couple(w, T.plow, T.tractor2, true), "the implements on the tractors");
        vehicle_set_engine(w, T.tractor, true), vehicle_set_engine(w, T.tractor2, true);
        vehicle_set_hitch_lift(w, T.tractor, 0.0f), vehicle_set_hitch_lift(w, T.tractor2, 0.0f);
        T.pphase = 1, T.pt = el;
        break;
    case 1:
        drive(w, T.tractor, 0.8f), drive(w, T.tractor2, 0.8f);
        if (el - T.pt > 3.0 && vehicle_info(w, T.seeder, &a) && vehicle_info(w, T.plow, &b)) {
            VehInfo ta, tb;
            vehicle_info(w, T.tractor, &ta), vehicle_info(w, T.tractor2, &tb);
            T.ss_draft += a.draft_n, T.pl_draft += b.draft_n, T.ss_depth += a.tool_depth_cm, T.pl_depth += b.tool_depth_cm;
            T.ss_slip += ta.drive_slip, T.pl_slip += tb.drive_slip, T.ss_n++;
            if (T.ss_n % 200 == 1)
                printf("[RealEngine] subsoiler at %.1f s: tractor %.1f km/h %.0f rpm gear %d engine %d, x %.0f; the plow's %.1f km/h %.0f rpm gear %d, x %.0f\n", el - T.pt,
                       ta.speed_kmh, ta.rpm, ta.gear, ta.engine_on, ta.pos[0], tb.speed_kmh, tb.rpm, tb.gear, tb.pos[0]);
        }
        if (el - T.pt > 12.0) {
            GroundSample g;
            // behind the subsoiler, halfway along where it went: across its width, its shanks' lines (the loosest, the
            // highest) and between them (the lowest)
            VehInfo si;
            const float* st = vehicle_info(w, T.tractor, &si) ? si.pos : NULL; // (the tractor: the coupled implement follows it)
            float went = st ? st[0] + 4000.0f : 0.0f, x = -4340.0f + went * 0.5f; // (its shanks started at -4340: half their way)
            T.comp_after = 1.0f, T.lift_cm = -1e9f, T.lift_out = 1e9f;
            for (float y = -1000.0f; y <= -600.0f; y += 5.0f)
                if (ground_field_sample(x, y, &g)) T.comp_after = fminf(T.comp_after, g.compaction), T.lift_cm = fmaxf(T.lift_cm, g.height_cm), T.lift_out = fminf(T.lift_out, g.height_cm);
            T.ss_went = went;
            T.pphase = 2, T.done = true;
        }
        break;
    default: drive(w, T.tractor, 0.0f), drive(w, T.tractor2, 0.0f); break;
    }
}
static void ss_check(void) {
    float n = T.ss_n ? (float)T.ss_n : 1.0f;
    printf("[RealEngine] farm_test subsoiler: draft %.0f N at %.0f cm (the plow's %.0f N at %.0f cm); slip %.2f (the plow's tractor %.2f); compaction %.2f -> %.2f behind it; "
           "the surface %.1f cm up on its shank's line, %.1f cm beside it\n",
           T.ss_draft / n, T.ss_depth / n, T.pl_draft / n, T.pl_depth / n, T.ss_slip / n, T.pl_slip / n, T.comp_before, T.comp_after, T.lift_cm, T.lift_out);
    printf("[RealEngine] farm_test subsoiler: it went %.1f m in 12 s\n", T.ss_went / 100.0f);
    CHECK(T.ss_n > 20 && T.ss_went > 200.0f, "the implements did not work (%d frames, %.1f m)", T.ss_n, T.ss_went / 100.0f);
    CHECK(T.ss_draft > T.pl_draft * 1.15f && fabsf(T.ss_depth - T.pl_depth) < 15.0f * n, "the subsoiler does not pull harder than the plow at that depth (%.0f, %.0f N)", T.ss_draft / n, T.pl_draft / n);
    CHECK(T.ss_slip / n > 0.08f, "its tractor does not slip on the hard soil (%.2f)", T.ss_slip / n); // (the plow's pulls its tractor down: more grip, its slip no measure)
    CHECK(T.comp_after < T.comp_before * 0.6f, "the compaction was not broken (%.2f -> %.2f)", T.comp_before, T.comp_after);
    CHECK(T.lift_cm > 3.0f && T.lift_cm > T.lift_out + 1.0f, "the surface did not heave along the shank (%.1f, beside %.1f cm)", T.lift_cm, T.lift_out);
}

// --- rough ---
#define RO_PLOW_X0 (-3600.0f)
#define RO_HARROW_X0 (-1400.0f)
#define RO_ROAD_X0 (800.0f)
#define RO_END_X (3000.0f)
static bool ro_setup(Editor* ed) {
    World* w = &ed->world;
    T.tractor = spawn(w, "/Content/Plugins/FarmThreePoint/VH_Tractor.rvehicle", -4400.0f, 0.0f, 0.0f, "Tractor");
    CHECK(T.tractor, "the tractor");
    // plowed (its furrows across the way), harrowed, a packed track
    GroundBrush b = { GF_OP_PLOW, { (RO_PLOW_X0 + RO_HARROW_X0) * 0.5f, 0.0f }, { 0.0f, 1.0f }, RO_HARROW_X0 - RO_PLOW_X0, 1200.0f, 1.0f, 25.0f };
    ground_field_brush(&b);
    GroundBrush h = { GF_OP_PLOW, { (RO_HARROW_X0 + RO_ROAD_X0) * 0.5f, 0.0f }, { 1.0f, 0.0f }, 1200.0f, RO_ROAD_X0 - RO_HARROW_X0, 1.0f, 25.0f };
    ground_field_brush(&h);
    h.op = GF_OP_HARROW, ground_field_brush(&h);
    GroundBrush r = { GF_OP_COMPACT, { (RO_ROAD_X0 + RO_END_X) * 0.5f, 0.0f }, { 1.0f, 0.0f }, 1200.0f, RO_END_X - RO_ROAD_X0, 1.0f, 0.0f };
    ground_field_brush(&r);
    ed->cam.pos[0] = -4800.0f, ed->cam.pos[1] = -1200.0f, ed->cam.pos[2] = 400.0f, ed->cam.yaw = 40.0f, ed->cam.pitch = -14.0f;
    return !T.fail;
}
static void ro_step(Editor* ed, double el) {
    World* w = &ed->world;
    VehInfo vi;
    if (!vehicle_info(w, T.tractor, &vi)) return;
    switch (T.pphase) {
    case 0:
        if (el < 0.5) break;
        vehicle_set_engine(w, T.tractor, true);
        T.pphase = 1, T.pt = el;
        break;
    case 1: { // ~10 km/h along x, the acceleration summed by zone (its first 3 m in each left out: the step into it)
        float th = vi.speed_kmh < 10.0f ? 0.7f : 0.1f;
        drive(w, T.tractor, th);
        float x = vi.pos[0], a2 = vi.accel_z * vi.accel_z;
        if (x > RO_PLOW_X0 + 300.0f && x < RO_HARROW_X0) T.rms_plow += a2, T.n_plow++;
        else if (x > RO_HARROW_X0 + 300.0f && x < RO_ROAD_X0) T.rms_harrow += a2, T.n_harrow++;
        else if (x > RO_ROAD_X0 + 300.0f && x < RO_END_X) T.rms_road += a2, T.n_road++;
        if (x > RO_END_X || el - T.pt > 40.0) T.pphase = 2, T.done = true;
        break;
    }
    default: drive(w, T.tractor, 0.0f); break;
    }
}
static void ro_check(void) {
    float p = T.n_plow ? sqrtf(T.rms_plow / T.n_plow) : 0.0f, h = T.n_harrow ? sqrtf(T.rms_harrow / T.n_harrow) : 0.0f, r = T.n_road ? sqrtf(T.rms_road / T.n_road) : 0.0f;
    printf("[RealEngine] farm_test rough: the cab's vertical acceleration RMS: plowed %.2f m/s2 (%d frames), harrowed %.2f (%d), packed track %.2f (%d)\n", p, T.n_plow, h, T.n_harrow, r,
           T.n_road);
    CHECK(T.n_plow > 30 && T.n_harrow > 30 && T.n_road > 30, "it did not cross the three (%d, %d, %d frames)", T.n_plow, T.n_harrow, T.n_road);
    CHECK(p > h * 1.2f && h > r * 1.1f, "the plowed field does not shake it more than the harrowed, nor that than the track (%.2f, %.2f, %.2f)", p, h, r);
}

// --- ground_deform (N16): a coarse landscape worked for the first time (a plowed strip, a dug hole, a rut): the fine
// blocks come by themselves around the camera (made by a worker, faded in), the frame without a hitch over 2 ms; then the
// GPU's surface (what mesh.vert moves a vertex by: the soil times its weight) against the wheels' (ground_field_surface_cm)
// at the blocks' vertices, and across the field tiles' and the blocks' edges ---
static void gd_make_deformable(Editor* ed) { // (Deformable: its chunks fine at once, the whole landscape)
    World* w = &ed->world;
    for (uint32_t ai = 0; ai < w->archetype_count; ai++) {
        EcsArchetype* ar = &w->archetypes[ai];
        if (!(ar->mask & COMP_BIT(COMP_LANDSCAPE)) || !ar->count) continue;
        CLandscape* lc = ecs_arch_column(ar, COMP_LANDSCAPE);
        for (uint32_t r = 0; r < ar->count; r++) lc[r].deformable = 1;
    }
    double t0 = re_time_seconds();
    landscape_update(w, ed->vk);
    T.deform_ms = (re_time_seconds() - t0) * 1000.0;
    T.deform_tris = landscape_stats()->triangles;
    T.deform_on = landscape_deform_grid(0.0f, 0.0f, &T.gd_min[0], &T.gd_min[1], &T.deform_step);
    ground_field_update(w);
}
static void gd_tiles(Editor* ed) { // (the field's tile: 32 cells as ground_field.c makes them)
    World* w = &ed->world;
    for (uint32_t ai = 0; ai < w->archetype_count; ai++) {
        EcsArchetype* ar = &w->archetypes[ai];
        if (!(ar->mask & COMP_BIT(COMP_LANDSCAPE)) || !ar->count) continue;
        CLandscape* lc = ecs_arch_column(ar, COMP_LANDSCAPE);
        uint32_t cells = (uint32_t)ceilf(lc[0].size / GF_CELL_CM);
        cells = (cells + GF_TILE - 1) / GF_TILE * GF_TILE;
        T.gd_tile = lc[0].size / (float)cells * (float)GF_TILE;
        const CTransform* t = ecs_get(w, ecs_arch_entities(ar)[0], COMP_TRANSFORM);
        T.gd_min[0] = t->location[0] - lc[0].size * 0.5f, T.gd_min[1] = t->location[1] - lc[0].size * 0.5f;
    }
}
static bool gd_setup(Editor* ed) {
    gd_tiles(ed);
    T.gd_first = -1.0;
    ed->cam.pos[0] = -1900.0f, ed->cam.pos[1] = -700.0f, ed->cam.pos[2] = 260.0f, ed->cam.yaw = 30.0f, ed->cam.pitch = -18.0f;
    return !T.fail;
}
#define GD_N 512
static float gd_pts[GD_N][2];
static float gd_dt[4096];
static int gd_ndt;
static int gd_cmp(const void* a, const void* b) {
    float x = *(const float*)a, y = *(const float*)b;
    return x < y ? -1 : x > y;
}
static struct { const char* name; double ms; } gd_gp[2][64];
static uint32_t gd_ngp[2];
static void gd_snap(int k) { // (each GPU pass's ms a frame since the reset)
    const GpuPassStat* ps;
    uint32_t n = vkctx_pass_stats(&ps, NULL);
    gd_ngp[k] = 0;
    for (uint32_t i = 0; i < n && i < 64u; i++) gd_gp[k][gd_ngp[k]].name = ps[i].name, gd_gp[k][gd_ngp[k]++].ms = ps[i].frames ? ps[i].ms / ps[i].frames : 0.0;
}
static void gd_step(Editor* ed, double el) {
    static double last;
    double now = re_time_seconds(), dt = last > 0.0 ? (now - last) * 1000.0 : 0.0;
    last = now;
    switch (T.pphase) {
    case 0: // the fine blocks' pool read (written at the landscape's first update), the frames steady
        if (el < 2.0 || render_meshes_reloading() || !render_mesh_has_colors(landscape_fine_mesh(0))) break;
        if (gd_ndt < 120) { // (the frames before: their median)
            if (!gd_ndt) vkctx_pass_timing(true), vkctx_pass_stats_reset();
            gd_dt[gd_ndt++] = (float)dt;
            break;
        }
        qsort(gd_dt, (size_t)gd_ndt, sizeof gd_dt[0], gd_cmp);
        T.gd_base_ms = gd_dt[gd_ndt * 95 / 100]; // (the frames' 95th percentile: a test machine's own spikes come and go)
        gd_snap(0);
        gd_ndt = 0;
        landscape_fine_reset_stats();
        T.gd_seg = 0;
        T.pphase = 1, T.pt = el;
        break;
    case 1: { // the blocks come and fade in: every frame's time kept
        if (T.gd_seg < 16) { // (the first work on the coarse landscape, as a plow goes: a strip plowed across three tiles a
            // meter a frame, a rut along it; then a hole)
            float x = -1800.0f + 100.0f * ((float)T.gd_seg + 0.5f);
            GroundBrush b = { GF_OP_PLOW, { x, 0.0f }, { 1.0f, 0.0f }, 800.0f, 100.0f, 1.0f, 30.0f };
            ground_field_brush(&b);
            GroundBrush r = { GF_OP_RUT, { x, -250.0f }, { 1.0f, 0.0f }, 50.0f, 100.0f, 0.6f, 9.0f };
            ground_field_brush(&r);
            if (++T.gd_seg == 16) {
                GroundBrush d = { GF_OP_DIG, { -400.0f, 200.0f }, { 1.0f, 0.0f }, 80.0f, 80.0f, 1.0f, 25.0f };
                ground_field_brush(&d);
            }
        }
        if (gd_ndt < 4096) gd_dt[gd_ndt++] = (float)dt;
        const LandFineStats* fs = landscape_fine_stats();
        if (dt > T.gd_base_ms + 2.0)
            printf("[RealEngine] ground_deform: a frame of %.2f ms at %.3f s (blocks %u live, %u made, %u fading; the fine part %.3f ms)\n", dt, el - T.pt, fs->live, fs->building, fs->fading, fs->update_ms);
        T.gd_live = (int)fs->live, T.gd_near = (int)fs->n_near;
        if (T.gd_first < 0.0 && fs->live) T.gd_first = el - T.pt;
        bool in = fs->live && !fs->fading && !fs->building;
        if (in && el - T.pt > 1.0) { // (all of them in; the frames' worst against before)
            qsort(gd_dt, (size_t)gd_ndt, sizeof gd_dt[0], gd_cmp);
            float worst = gd_ndt ? gd_dt[gd_ndt * 95 / 100] : 0.0f; // (the same percentile while the blocks came)
            T.gd_spike = worst - T.gd_base_ms, T.gd_upd = fs->update_ms_max, T.gd_job = fs->job_ms_max;
            T.gd_all_in = el - T.pt;
            gd_ndt = 0, vkctx_pass_stats_reset();
            T.pphase = 5;
        } else if (el - T.pt > 15.0) T.pphase = 4, T.done = true;
        break;
    }
    case 5: // the steady frames with the blocks in: their median and each GPU pass against before
        if (gd_ndt < 120) {
            gd_dt[gd_ndt++] = (float)dt;
            break;
        }
        qsort(gd_dt, (size_t)gd_ndt, sizeof gd_dt[0], gd_cmp);
        T.gd_steady_ms = gd_dt[gd_ndt / 2];
        T.gd_steady95 = gd_dt[gd_ndt * 95 / 100]; // (the blocks in place: their steady cost, N16's own, not a hitch)
        T.gd_spike -= fmaxf(T.gd_steady95 - T.gd_base_ms, 0.0f); // (a hitch: the frames while they came over the steady ones after)
        gd_snap(1);
        vkctx_pass_timing(false);
        for (uint32_t i = 0; i < gd_ngp[1]; i++) {
            double before = 0.0;
            for (uint32_t j = 0; j < gd_ngp[0]; j++)
                if (!strcmp(gd_gp[0][j].name, gd_gp[1][i].name)) before = gd_gp[0][j].ms;
            if (fabs(gd_gp[1][i].ms - before) > 0.02)
                printf("[RealEngine] ground_deform GPU pass %s: %.3f ms before, %.3f ms with the blocks\n", gd_gp[1][i].name, before, gd_gp[1][i].ms);
        }
        T.pphase = 2;
        break;
    case 2: { // the vertices of the blocks over the work, then pairs across the field tiles' and the blocks' edges
        float x0, y0, st;
        uint32_t n = 0;
        T.deform_on = landscape_deform_grid(-1000.0f, 0.0f, &x0, &y0, &st);
        T.deform_step = st;
        for (int k = 0; k < 400 && T.deform_on; k++) { // (a 20 x 20 sweep over the work, each snapped to its block's grid)
            float px = -1750.0f + (float)(k % 20) * 80.0f, py = -420.0f + (float)(k / 20) * 44.0f, bx, by, bs;
            if (!landscape_deform_grid(px, py, &bx, &by, &bs)) continue;
            gd_pts[n][0] = bx + roundf((px - bx) / bs) * bs, gd_pts[n][1] = by + roundf((py - by) / bs) * bs, n++;
        }
        T.gd_nv = (int)n;
        for (int k = 0; k < 24 && n + 1 < GD_N; k++) { // (across a field tile's edge in x, inside the strip: 0.2 mm apart, the slope's share nothing)
            float ex = T.gd_min[0] + (floorf((-1000.0f - T.gd_min[0]) / T.gd_tile) + (float)(k % 3)) * T.gd_tile, ey = -200.0f + (float)(k / 3) * 50.0f;
            gd_pts[n][0] = ex - 0.01f, gd_pts[n][1] = ey, n++;
            gd_pts[n][0] = ex + 0.01f, gd_pts[n][1] = ey, n++;
        }
        LandDeformTable tb;
        if (T.deform_on && landscape_deform_table(0, &tb) && tb.patch_cm > 0.0f) {
            for (int k = 0; k < 24 && n + 1 < GD_N; k++) { // (across the block's own edges: left and right of the strip's block)
                float ex = k < 12 ? x0 : x0 + tb.patch_cm, ey = -380.0f + (float)(k % 12) * 60.0f;
                gd_pts[n][0] = ex - 0.01f, gd_pts[n][1] = ey, n++;
                gd_pts[n][0] = ex + 0.01f, gd_pts[n][1] = ey, n++;
            }
        }
        T.gd_n = (int)n;
        render_gf_probe(ed->vk, (const float (*)[2])gd_pts, n);
        T.pphase = 3, T.pt = el;
        break;
    }
    case 3: {
        static float out[GD_N];
        if (!render_gf_probe_result(out, (uint32_t)T.gd_n)) {
            if (el - T.pt > 5.0) T.pphase = 4, T.done = true;
            break;
        }
        for (int i = 0; i < T.gd_nv; i++) {
            if (out[i] > 1e8f) continue;
            float cpu = ground_field_surface_cm(gd_pts[i][0], gd_pts[i][1]), d = fabsf(out[i] - cpu);
            T.gd_maxdiff = fmaxf(T.gd_maxdiff, d), T.gd_checked++;
            T.gd_maxh = fmaxf(T.gd_maxh, fabsf(cpu));
            T.gd_wmin = T.gd_checked == 1 ? landscape_deform_weight(gd_pts[i][0], gd_pts[i][1]) : fminf(T.gd_wmin, landscape_deform_weight(gd_pts[i][0], gd_pts[i][1]));
        }
        for (int i = T.gd_nv; i + 1 < T.gd_n; i += 2)
            if (out[i] < 1e8f && out[i + 1] < 1e8f) {
                float d = fabsf(out[i] - out[i + 1]);
                if (d > T.gd_seam)
                    printf("[RealEngine] ground_deform pair %d at (%.2f, %.2f): GPU %.3f / %.3f, wheels %.3f / %.3f, weights %.3f / %.3f\n", i, gd_pts[i][0], gd_pts[i][1], out[i], out[i + 1],
                           ground_field_surface_cm(gd_pts[i][0], gd_pts[i][1]), ground_field_surface_cm(gd_pts[i + 1][0], gd_pts[i + 1][1]),
                           landscape_deform_weight(gd_pts[i][0], gd_pts[i][1]), landscape_deform_weight(gd_pts[i + 1][0], gd_pts[i + 1][1]));
                T.gd_seam = fmaxf(T.gd_seam, d), T.gd_pairs++;
            }
        T.gd_probed = true, T.gd_pipes = render_deform_on();
        T.pphase = 4, T.done = true;
        break;
    }
    default: break;
    }
}
static void gd_check(void) {
    const LandFineStats* fs = landscape_fine_stats();
    printf("[RealEngine] farm_test ground_deform: a coarse landscape worked: %d fine blocks (%d near, grid %.1f cm) the first after %.2f s, all in after %.2f s; "
           "the frames (95th percentile) %.2f ms over the %.2f ms before (main thread %.3f ms at most, a block made in %.2f ms by a worker); pool %.1f MB; "
           "%d vertices: the GPU's surface against the wheels' at most %.3f cm (the work %.1f cm deep at most, weight %.2f at least); "
           "%d pairs across the tiles' and the blocks' edges: at most %.3f cm apart\n",
           T.gd_live, T.gd_near, T.deform_step, T.gd_first, T.gd_all_in, T.gd_spike, T.gd_base_ms, T.gd_upd, T.gd_job, (double)fs->pool_bytes / 1048576.0,
           T.gd_checked, T.gd_maxdiff, T.gd_maxh, T.gd_wmin, T.gd_pairs, T.gd_seam);
    CHECK(T.gd_live > 0 && T.gd_near > 0 && T.gd_all_in > 0.0, "no fine block came where the soil was worked (%d live, %d near)", T.gd_live, T.gd_near);
    CHECK(T.deform_on && T.deform_step < 20.0f, "the work is not on a fine grid (%d, %.1f cm)", T.deform_on, T.deform_step);
    CHECK(T.gd_pipes, "the meshes are not drawn with RE_DEFORM");
    CHECK(T.gd_probed && T.gd_checked > 200, "the GPU's probe did not come back (%d)", T.gd_checked);
    CHECK(T.gd_maxh > 5.0f, "the work did not move the surface (%.1f cm)", T.gd_maxh);
    CHECK(T.gd_wmin > 0.99f, "the blocks over the work are not all in (weight %.2f)", T.gd_wmin);
    CHECK(T.gd_maxdiff <= 1.0f, "the drawn surface is not the wheels' (%.3f cm)", T.gd_maxdiff);
    CHECK(T.gd_pairs > 30 && T.gd_seam <= 1.0f, "a seam across an edge (%.3f cm)", T.gd_seam);
    CHECK(T.gd_spike <= 2.0f && T.gd_upd <= 2.0, "a hitch when the blocks came (%.2f ms over, main thread %.3f ms)", T.gd_spike, T.gd_upd);
}
