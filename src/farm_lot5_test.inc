// (lote 5 fazenda) The machines' and the farm's tests (--farm-test gearbox | dirt | livestock | workers; included by
// farm_test.c after farm_lot4_test.inc):
//   gearbox (N14, S19): a tractor with Manual Gearbox: the clutch let out at once in 1st at a stop (it stalls); started
//     again and let out over 2 s with the throttle (it moves off); 2nd asked without the clutch (it grinds, stays out);
//     with the clutch (it goes in). The wheel's mapping and pedals: wheel_selftest.
//   dirt (N15, S29): a tractor with Mud & Dirt across a soaked strip (it gets muddy) and dry loam (dusty); at a Washer it
//     comes clean (On Washed); the dirt drawn: the RE_EXT set made again with the soil's code.
//   livestock (S16): a pen with 6 cows: they walk inside it; fed and watered, two days give their milk (by their needs),
//     sold into the money; left without food, they give less (On Hungry).
//   workers (S27): a tractor with a plow hired on a 20 x 6 m field: it drives the lanes alone and plows most of it, paid.

static float l5_drive(World* w, float* d) { // (the tractor's drivetrain: [2] stalled, [6] engine on, [7] km/h)
    return vehicle_drivetrain(w, T.tractor, d) ? d[7] : 0.0f;
}
static void l5_clutch(float pedal) {
    RePluginValue in[2];
    memset(in, 0, sizeof in);
    re_value_set_actor(&in[0], T.tractor), in[1].v[0] = pedal;
    call("Set Clutch", in, 2, NULL, 0);
}
static void l5_shift(int gear) {
    RePluginValue in[2];
    memset(in, 0, sizeof in);
    re_value_set_actor(&in[0], T.tractor), in[1].v[0] = (float)gear;
    call("Shift Gear", in, 2, NULL, 0);
}

// --- gearbox (N14, S19) ---
static bool gb_setup(Editor* ed) {
    World* w = &ed->world;
    T.tractor = spawn(w, "/Content/Plugins/FarmThreePoint/VH_Tractor.rvehicle", -4000.0f, 0.0f, 0.0f, "Tractor");
    CHECK(T.tractor, "the tractor");
    fp_comp(w, T.tractor, "Manual Gearbox");
    T.wheel_fails = wheel_selftest();
    ed->cam.pos[0] = -4600.0f, ed->cam.pos[1] = -900.0f, ed->cam.pos[2] = 300.0f, ed->cam.yaw = 55.0f, ed->cam.pitch = -12.0f;
    return !T.fail;
}
static void gb_step(Editor* ed, double el) {
    World* w = &ed->world;
    float d[8] = { 0 };
    VehControls c = { 0 };
    switch (T.pphase) {
    case 0:
        if (el < 0.5) break;
        vehicle_set_engine(w, T.tractor, true);
        l5_clutch(1.0f), l5_shift(1);
        T.pphase = 1, T.pt = el;
        break;
    case 1: // let out at once: it stalls
        if (el - T.pt > 0.8) l5_clutch(0.0f);
        if (el - T.pt > 2.0) l5_drive(w, d), T.stalled = d[2] != 0.0f && d[6] == 0.0f, T.pphase = 2, T.pt = el;
        break;
    case 2: // started again, clutch in, then let out over 2 s with some throttle
        if (el - T.pt < 0.1) l5_clutch(1.0f), vehicle_set_engine(w, T.tractor, true);
        {
            float u = (float)(el - T.pt - 0.8) / 2.0f;
            if (u > 0.0f) l5_clutch(fmaxf(1.0f - u, 0.0f));
            c.throttle = 0.5f;
            vehicle_set_controls(w, T.tractor, &c);
        }
        if (el - T.pt > 4.5) T.kmh_launch = l5_drive(w, d), T.stalled_launch = d[2] != 0.0f, T.pphase = 3, T.pt = el;
        break;
    case 3: { // 2nd without the clutch: it grinds and stays out
        c.throttle = 0.5f;
        vehicle_set_controls(w, T.tractor, &c);
        VehInfo vi;
        l5_shift(2);
        vehicle_info(w, T.tractor, &vi);
        T.gear_grind = vi.gear;
        l5_clutch(1.0f), l5_shift(2);
        vehicle_info(w, T.tractor, &vi);
        T.gear_clutch = vi.gear;
        l5_clutch(0.0f);
        T.pphase = 4, T.pt = el, T.done = true;
        break;
    }
    default: c.throttle = 0.0f, vehicle_set_controls(w, T.tractor, &c); break;
    }
}
static void gb_check(void) {
    printf("[RealEngine] farm_test gearbox: let out at once in 1st: stalled %d; let out over 2 s: %.1f km/h (stalled %d); 2nd without the clutch: gear %d; with it: gear %d; wheel selftest %d\n",
           T.stalled, T.kmh_launch, T.stalled_launch, T.gear_grind, T.gear_clutch, T.wheel_fails);
    CHECK(T.stalled, "the engine did not stall with the clutch let out at once");
    CHECK(T.kmh_launch > 2.0f && !T.stalled_launch, "a slow release did not move it off (%.1f km/h, stalled %d)", T.kmh_launch, T.stalled_launch);
    CHECK(T.gear_grind != 2 && T.gear_clutch == 2, "the gears (without the clutch %d, with it %d)", T.gear_grind, T.gear_clutch);
    CHECK(T.wheel_fails == 0, "the wheel's mapping (%d)", T.wheel_fails);
}

// --- dirt (N15, S29) ---
static bool di_setup(Editor* ed) {
    World* w = &ed->world;
    T.tractor = spawn(w, "/Content/Plugins/FarmThreePoint/VH_Tractor.rvehicle", -4000.0f, 0.0f, 0.0f, "Tractor");
    CHECK(T.tractor, "the tractor");
    fp_comp(w, T.tractor, "Mud & Dirt");
    fp_setf(w, T.tractor, "Mud & Dirt", "Mud Rate", 6.0f), fp_setf(w, T.tractor, "Mud & Dirt", "Dust Rate", 6.0f);
    GroundBrush b = { GF_OP_SET_TYPE, { -2600.0f, 0.0f }, { 1.0f, 0.0f }, 1200.0f, 1600.0f, 1.0f, (float)GF_SOIL_CLAY }; // (a soaked strip ahead)
    ground_field_brush(&b);
    b.op = GF_OP_WET, ground_field_brush(&b), ground_field_brush(&b);
    T.washer = actor(w, 0, "WashBay", 0.0f, 0.0f, 0.0f);
    fp_comp(w, T.washer, "Washer");
    fp_setf(w, T.washer, "Washer", "Active", 0.0f), fp_setf(w, T.washer, "Washer", "Wash Time", 3.0f), fp_setf(w, T.washer, "Washer", "Range", 6000.0f);
    ed->cam.pos[0] = -4800.0f, ed->cam.pos[1] = -900.0f, ed->cam.pos[2] = 350.0f, ed->cam.yaw = 50.0f, ed->cam.pitch = -15.0f;
    return !T.fail;
}
static void di_step(Editor* ed, double el) {
    World* w = &ed->world;
    VehInfo vi;
    vehicle_info(w, T.tractor, &vi);
    switch (T.pphase) {
    case 0:
        if (el < 0.5) break;
        vehicle_set_engine(w, T.tractor, true);
        T.pphase = 1, T.pt = el;
        break;
    case 1: // across the soaked strip, then the dry loam beyond
        drive(w, T.tractor, 0.8f);
        if (vi.pos[0] > -1800.0f && T.mud_wet <= 0.0f) dirt_get(T.tractor, &T.dust_wet, &T.mud_wet);
        if (vi.pos[0] > 1200.0f || el - T.pt > 20.0) {
            dirt_get(T.tractor, &T.dust_dry, &T.mud_dry);
            T.dirty_parts = dirt_count();
            T.pphase = 2, T.pt = el;
        }
        break;
    case 2: // stopped at the wash bay
        drive(w, T.tractor, 0.0f);
        if (el - T.pt > 1.5 && fp_getf(w, T.washer, "Washer", "Active") == 0.0f) fp_setf(w, T.washer, "Washer", "Active", 1.0f);
        if (el - T.pt > 6.0) dirt_get(T.tractor, &T.dust_clean, &T.mud_clean), T.pphase = 3, T.done = true;
        break;
    default: drive(w, T.tractor, 0.0f); break;
    }
}
static void di_check(void) {
    printf("[RealEngine] farm_test dirt: past the soaked clay: mud %.2f, dust %.2f; past the dry loam: mud %.2f, dust %.2f (%u followed); washed: mud %.2f, dust %.2f\n",
           T.mud_wet, T.dust_wet, T.mud_dry, T.dust_dry, T.dirty_parts, T.mud_clean, T.dust_clean);
    CHECK(T.mud_wet > 0.1f && T.mud_wet > T.dust_wet, "the soaked strip did not muddy it (mud %.2f, dust %.2f)", T.mud_wet, T.dust_wet);
    CHECK(T.dust_dry > T.dust_wet + 0.05f, "the dry soil did not dust it (%.2f -> %.2f)", T.dust_wet, T.dust_dry);
    CHECK(T.dirty_parts >= 1, "the dirt is not followed for the GPU");
    CHECK(T.mud_clean < 0.02f && T.dust_clean < 0.02f, "the washer did not clean it (mud %.2f, dust %.2f)", T.mud_clean, T.dust_clean);
}

// --- livestock (S16) ---
static bool lv_setup(Editor* ed) {
    World* w = &ed->world;
    l4_economy(w, 0.0f);
    T.pen = actor(w, 0, "CowPen", -2000.0f, 1500.0f, 0.0f);
    fp_comp(w, T.pen, "Animal Pen");
    fp_setf(w, T.pen, "Animal Pen", "Food", 400.0f), fp_setf(w, T.pen, "Animal Pen", "Water", 900.0f), fp_setf(w, T.pen, "Animal Pen", "Straw", 60.0f);
    ed->cam.pos[0] = -3600.0f, ed->cam.pos[1] = 200.0f, ed->cam.pos[2] = 700.0f, ed->cam.yaw = 40.0f, ed->cam.pitch = -24.0f;
    return !T.fail;
}
static void lv_step(Editor* ed, double el) {
    World* w = &ed->world;
    RePluginValue in[1], out[2];
    memset(in, 0, sizeof in), memset(out, 0, sizeof out);
    re_value_set_actor(&in[0], T.pen);
    switch (T.pphase) {
    case 0:
        if (el < 1.0) break;
        T.cows = l4_named(w, "CowPen_Cow_", &T.cow0) / 2; // (a body and a head each)
        {
            const CTransform* t = ecs_get(w, T.cow0, COMP_TRANSFORM);
            T.cow_x0 = t ? t->location[0] : 0.0f, T.cow_y0 = t ? t->location[1] : 0.0f;
        }
        T.pphase = 1, T.pt = el;
        break;
    case 1: // they walk; a day of their needs
        if (el - T.pt > 6.0) {
            const CTransform* t = ecs_get(w, T.cow0, COMP_TRANSFORM);
            T.cow_moved = t ? hypotf(t->location[0] - T.cow_x0, t->location[1] - T.cow_y0) : 0.0f;
            T.cow_inside = t && fabsf(t->location[0] + 2000.0f) < 1000.0f && fabsf(t->location[1] - 1500.0f) < 750.0f;
            calendar_skip(24.0f);
            T.pphase = 2, T.pt = el;
        }
        break;
    case 2: // the milk of a well kept day, sold
        if (el - T.pt > 0.5) {
            T.milk = fp_getf(w, T.pen, "Animal Pen", "Product"), T.food_left = fp_getf(w, T.pen, "Animal Pen", "Food");
            call("Collect Product", in, 1, out, 2);
            T.sold = out[1].v[0], T.money1 = l4_money(w);
            calendar_skip(72.0f); // (three days with what is left: not enough)
            T.pphase = 3, T.pt = el;
        }
        break;
    case 3:
        if (el - T.pt > 0.5) T.milk_hungry = fp_getf(w, T.pen, "Animal Pen", "Product"), T.prod_hungry = fp_getf(w, T.pen, "Animal Pen", "Productivity"), T.pphase = 4, T.done = true;
        break;
    default: break;
    }
}
static void lv_check(void) {
    printf("[RealEngine] farm_test livestock: %d cows; one walked %.0f cm (inside %d); a kept day: %.0f L of milk (%.0f kg of food left), sold for %.0f (money %.0f); "
           "three hungry days: %.0f L, productivity %.2f\n", T.cows, T.cow_moved, T.cow_inside, T.milk, T.food_left, T.sold, T.money1, T.milk_hungry, T.prod_hungry);
    CHECK(T.cows == 6 && T.cow_moved > 50.0f && T.cow_inside, "the cows (%d, walked %.0f, inside %d)", T.cows, T.cow_moved, T.cow_inside);
    CHECK(fabsf(T.milk - 150.0f) < 20.0f && fabsf(T.food_left - 250.0f) < 5.0f, "a kept day's milk (%.0f L, %.0f kg left)", T.milk, T.food_left);
    CHECK(T.sold > 60.0f && fabsf(T.money1 - T.sold) < 1.0f, "the milk was not sold (%.0f, %.0f)", T.sold, T.money1);
    CHECK(T.prod_hungry < 0.5f && T.milk_hungry < T.milk * 1.5f, "hungry, they gave as much (%.0f L, %.2f)", T.milk_hungry, T.prod_hungry);
}

// --- workers (S27) ---
static bool wo_setup(Editor* ed) {
    World* w = &ed->world;
    l4_economy(w, 5000.0f);
    T.field = actor(w, 0, "Field_West", -1000.0f, 0.0f, 0.0f);
    fp_comp(w, T.field, "Contract Field");
    fp_setf(w, T.field, "Contract Field", "Width", 2000.0f), fp_setf(w, T.field, "Contract Field", "Length", 600.0f);
    T.tractor = spawn(w, "/Content/Plugins/FarmThreePoint/VH_Tractor.rvehicle", -2600.0f, -240.0f, 0.0f, "Tractor");
    T.plow = plow(w, -2600.0f - 300.0f, -240.0f);
    CHECK(T.tractor && T.plow, "the tractor and the plow");
    fp_comp(w, T.tractor, "Farm Worker");
    fp_setf(w, T.tractor, "Farm Worker", "Lane Width", 120.0f), fp_setf(w, T.tractor, "Farm Worker", "Headland", 500.0f);
    fp_setf(w, T.tractor, "Farm Worker", "Speed", 12.0f);
    ed->cam.pos[0] = -1000.0f, ed->cam.pos[1] = -2600.0f, ed->cam.pos[2] = 1500.0f, ed->cam.yaw = 90.0f, ed->cam.pitch = -32.0f;
    return !T.fail;
}
static void wo_step(Editor* ed, double el) {
    World* w = &ed->world;
    RePluginValue in[2], out[4];
    memset(in, 0, sizeof in), memset(out, 0, sizeof out);
    switch (T.pphase) {
    case 0:
        if (el < 0.5) break;
        CHECK(vehicle_couple(w, T.plow, T.tractor, true), "the plow on the tractor");
        vehicle_set_engine(w, T.tractor, true);
        re_value_set_actor(&in[0], T.tractor), re_value_set_actor(&in[1], T.field);
        T.hired = l4_call1("Hire Worker", in, 2) != 0.0f;
        T.pphase = 1, T.pt = el;
        break;
    case 1: {
        re_value_set_actor(&in[0], T.tractor);
        call("Get Worker", in, 1, out, 4);
        T.lanes = (int)out[1].v[0], T.progress = out[2].v[0];
        bool working = fp_getf(w, T.tractor, "Farm Worker", "Working") != 0.0f;
        if ((!working && el - T.pt > 2.0) || el - T.pt > 110.0) {
            uint32_t total = 0;
            float mn[2] = { -2000.0f, -300.0f }, mx[2] = { 0.0f, 300.0f };
            T.plowed = ground_field_count_stages(mn, mx, GF_STAGE_PLOWED, GF_STAGE_PLOWED, &total);
            T.wo_cells = total;
            T.paid = out[3].v[0], T.work_s = el - T.pt, T.money1 = l4_money(w);
            T.pphase = 2, T.done = true;
        }
        break;
    }
    default: drive(w, T.tractor, 0.0f); break;
    }
}
static void wo_check(void) {
    printf("[RealEngine] farm_test workers: hired %d on a 20 x 6 m field: %d lanes, progress %.2f in %.0f s; %u of %u cells plowed; paid %.1f (money %.0f)\n", T.hired, T.lanes, T.progress,
           T.work_s, T.plowed, T.wo_cells, T.paid, T.money1);
    CHECK(T.hired && T.lanes == 5, "Hire Worker (%d, %d lanes)", T.hired, T.lanes);
    CHECK(T.progress >= 0.99f, "the worker did not finish the field (%.2f in %.0f s)", T.progress, T.work_s);
    CHECK(T.wo_cells && T.plowed > T.wo_cells / 2, "the field is not mostly plowed (%u of %u)", T.plowed, T.wo_cells);
    CHECK(T.paid > 0.0f && T.money1 < 5000.0f, "the worker was not paid (%.1f)", T.paid);
}
