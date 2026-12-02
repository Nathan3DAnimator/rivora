// (lote 3 fazenda) The parts' tests (--farm-test parts | wear | fuel | workshop | cab; included by farm_test.c, its T,
// world and helpers; notas-dev/veiculos.md "Peças com vida", notas-dev/plugins-genero.md):
//   parts (N5): a tractor with a trailer; the trailer's left wheel taken off (a loose actor: it falls and lies, the
//     trailer leans onto that side), a spare put back (it stands level again, its wheel shown in place); the tractor's
//     engine broken (it stalls under throttle) and mended; the use counted (meters, hours); the ms of each call.
//   wear (S9, FarmWearParts): Wear & Parts on both at a fast Wear Rate; towing, the wheels and the engine wear by their
//     use, the trailer's wheel goes flat (Get Worst Part names it, the trailer sinks on it); Set Part Health mends it.
//   fuel (S10, FarmFuelFluids): Fuel & Fluids on the tractor: idle and full throttle burn by the power; no DEF derates
//     it; no diesel stalls it; a Fuel Pump fills it; it starts again.
//   workshop (S11, FarmWorkshop + S9): the trailer's wheel breaks being towed in a Workshop's bay; the lift raises it;
//     Diagnose names the wheel; Remove Part: the wheel falls to the floor with physics; Buy Part: a new one on the shelf
//     (the money less its price); Install Part: on in its place; the lift down; towed away level.
//   cab (S18, FarmCabInterior): the tractor's Cab Interior and its dashboard (a Plane with a Widget Blueprint on it); the
//     player drives from the seat (the camera there), the look's ray is on the dashboard; its Engine and PTO buttons
//     clicked by the pointer start the engine and the PTO; its gauges written.

#define WB_W 768
#define WB_H 384
static Entity fp_trailer_coupled(World* w, float x) {
    T.tractor = spawn(w, "/Content/Plugins/FarmThreePoint/VH_Tractor.rvehicle", x, 0.0f, 0.0f, "Tractor");
    T.trailer = spawn(w, "/Content/Plugins/FarmTrailers/VH_FarmTrailer.rvehicle", x - 600.0f, 0.0f, 0.0f, "FarmTrailer");
    return T.tractor && T.trailer ? T.trailer : ENTITY_NONE;
}
static float fp_roll(World* w, Entity v) {
    VehInfo vi;
    return vehicle_info(w, v, &vi) ? vi.roll_deg : 0.0f;
}
static float fp_z(World* w, Entity e) {
    const CTransform* t = e && ecs_alive(w, e) ? ecs_get(w, e, COMP_TRANSFORM) : NULL;
    return t ? t->location[2] : -1e9f;
}
static float fp_dist(World* w, Entity e, const float p[3]) {
    const CTransform* t = e && ecs_alive(w, e) ? ecs_get(w, e, COMP_TRANSFORM) : NULL;
    if (!t) return 1e9f;
    float dx = t->location[0] - p[0], dy = t->location[1] - p[1], dz = t->location[2] - p[2];
    return sqrtf(dx * dx + dy * dy + dz * dz);
}
static void fp_comp(World* w, Entity e, const char* comp) {
    int ci = plugin_comp_find(comp);
    CHECK(ci >= 0 && plugin_comp_add(w, e, ci), "the plugin component %s (its plugin enabled?)", comp);
}
static void fp_setf(World* w, Entity e, const char* comp, const char* field, float x) {
    RePluginValue v;
    memset(&v, 0, sizeof v);
    v.v[0] = x;
    CHECK(plugin_comp_set(w, e, comp, field, &v), "%s's %s", comp, field);
}
static float fp_getf(World* w, Entity e, const char* comp, const char* field) {
    RePluginValue v;
    memset(&v, 0, sizeof v);
    return plugin_comp_get(w, e, comp, field, &v) ? v.v[0] : -1.0f;
}
static void fp_setactor(World* w, Entity e, const char* comp, const char* field, Entity a) {
    RePluginValue v;
    memset(&v, 0, sizeof v);
    re_value_set_actor(&v, a);
    CHECK(plugin_comp_set(w, e, comp, field, &v), "%s's %s", comp, field);
}
static VehPartState fp_part(World* w, Entity v, const char* name) {
    VehPartState s;
    memset(&s, 0, sizeof s);
    int k = vehicle_part_index(w, v, name);
    if (k < 0 || !vehicle_part_state(w, v, k, &s)) s.health = -1.0f;
    return s;
}

// --- parts (N5) ---
static bool pa_setup(Editor* ed) {
    World* w = &ed->world;
    CHECK(fp_trailer_coupled(w, -4000.0f), "the tractor and the trailer");
    ed->cam.pos[0] = -4800.0f, ed->cam.pos[1] = -900.0f, ed->cam.pos[2] = 350.0f, ed->cam.yaw = 50.0f, ed->cam.pitch = -15.0f;
    return !T.fail;
}
static void pa_step(Editor* ed, double el) {
    World* w = &ed->world;
    int k = vehicle_part_index(w, T.trailer, "Wheel_L");
    switch (T.pphase) {
    case 0:
        if (el < 0.3) break;
        CHECK(vehicle_couple(w, T.trailer, T.tractor, true), "the trailer on the tractor");
        vehicle_set_engine(w, T.tractor, true);
        T.pphase = 1;
        break;
    case 1: // towed 2.5 s (the use counted), then stopped
        drive(w, T.tractor, el < 3.0 ? 0.5f : 0.0f);
        if (el > 4.5) {
            VehPartState wl = fp_part(w, T.tractor, "Wheel_RL"), en = fp_part(w, T.tractor, "Engine");
            T.use_m = wl.use_m, T.use_h = en.use_h * 3600.0f, T.roll0 = fp_roll(w, T.trailer);
            double t0 = re_time_seconds();
            T.loose = vehicle_part_detach(w, T.trailer, k);
            T.detach_ms = (re_time_seconds() - t0) * 1000.0;
            T.loose_z0 = fp_z(w, T.loose), T.pphase = 2, T.pt = el;
        }
        break;
    case 2: // the wheel falls and lies; the trailer leans onto that side
        drive(w, T.tractor, 0.0f);
        if (el - T.pt > 3.0) {
            T.loose_z1 = fp_z(w, T.loose), T.roll_off = fp_roll(w, T.trailer);
            const CRigidBody* rb = T.loose && ecs_alive(w, T.loose) ? ecs_get(w, T.loose, COMP_RIGID_BODY) : NULL;
            T.loose_body = rb && rb->simulate;
            T.loose_speed = rb ? sqrtf(rb->velocity[0] * rb->velocity[0] + rb->velocity[1] * rb->velocity[1] + rb->velocity[2] * rb->velocity[2]) : 1e9f;
            VehInfo vi;
            vehicle_info(w, T.trailer, &vi);
            T.off_count = vi.parts_off;
            VehPartState s = fp_part(w, T.trailer, "Wheel_L");
            double t0 = re_time_seconds();
            Entity spare = vehicle_part_spare(w, T.trailer, k, s.pos);
            T.spare_ok = spare != ENTITY_NONE && vehicle_part_attach(w, T.trailer, k, spare, 1.0f);
            T.attach_ms = (re_time_seconds() - t0) * 1000.0;
            T.spare_gone = !ecs_alive(w, spare);
            T.pphase = 3, T.pt = el;
        }
        break;
    case 3: // level again; the tractor's engine broken: it stalls under throttle
        if (el - T.pt > 2.5) {
            T.roll_back = fp_roll(w, T.trailer);
            VehPartState s = fp_part(w, T.trailer, "Wheel_L");
            T.wheel_on = !s.off && s.health == 1.0f;
            vehicle_part_set_health(w, T.tractor, vehicle_part_index(w, T.tractor, "Engine"), 0.0f);
            T.pphase = 4, T.pt = el;
        }
        break;
    case 4:
        drive(w, T.tractor, 1.0f);
        if (el - T.pt > 1.5) {
            VehInfo vi;
            vehicle_info(w, T.tractor, &vi);
            T.rpm_broken = vi.rpm, T.engine_on_broken = vi.engine_on;
            vehicle_part_set_health(w, T.tractor, vehicle_part_index(w, T.tractor, "Engine"), 1.0f);
            vehicle_set_engine(w, T.tractor, true);
            T.pphase = 5, T.pt = el;
        }
        break;
    case 5:
        drive(w, T.tractor, 0.6f);
        if (el - T.pt > 1.5) {
            VehInfo vi;
            vehicle_info(w, T.tractor, &vi);
            T.rpm_mended = vi.rpm, T.veh_ms = vehicle_stats()->ms;
            T.pphase = 6, T.done = true;
        }
        break;
    default: drive(w, T.tractor, 0.0f); break;
    }
}
static void pa_check(void) {
    printf("[RealEngine] farm_test parts: towed: a tractor wheel rolled %.1f m, the engine ran %.1f s; Wheel_L off (%.3f ms): the loose wheel fell from %.0f to %.0f cm, "
           "the trailer leaned %.1f -> %.1f deg (%u off), the wheel a body %d at %.0f cm/s; a spare on (%.3f ms, the piece taken in: %d): %.1f deg, wheel on %d; the engine broken: %.0f rpm (on %d), mended %.0f rpm; vehicles %.3f ms\n",
           T.use_m, T.use_h, T.detach_ms, T.loose_z0, T.loose_z1, T.roll0, T.roll_off, T.off_count, T.loose_body, T.loose_speed, T.attach_ms, T.spare_gone, T.roll_back, T.wheel_on, T.rpm_broken,
           T.engine_on_broken, T.rpm_mended, T.veh_ms);
    CHECK(T.use_m > 1.0f && T.use_h > 0.5f, "the use was not counted (%.1f m, %.1f s)", T.use_m, T.use_h);
    CHECK(T.loose != ENTITY_NONE && T.loose_body && T.loose_z1 > -20.0f && T.loose_z1 < 80.0f && T.loose_speed < 20.0f, "the wheel taken off is not a body lying on the ground (%d, %.0f -> %.0f cm, %.0f cm/s)",
          T.loose_body, T.loose_z0, T.loose_z1, T.loose_speed);
    CHECK(fabsf(T.roll_off - T.roll0) > 3.0f && T.off_count == 1, "the trailer did not lean without its wheel (%.1f -> %.1f deg)", T.roll0, T.roll_off);
    CHECK(T.spare_ok && T.spare_gone && T.wheel_on && fabsf(T.roll_back - T.roll0) < 1.5f, "the spare did not go back on (%d %d %d, %.1f deg)", T.spare_ok, T.spare_gone, T.wheel_on, T.roll_back);
    CHECK(T.rpm_broken < 1.0f && !T.engine_on_broken && T.rpm_mended > 500.0f, "a broken engine still ran, or the mended one did not (%.0f, %.0f rpm)", T.rpm_broken, T.rpm_mended);
    CHECK(T.detach_ms < 1.0 && T.attach_ms < 1.0, "taking off / putting on took too long (%.3f, %.3f ms)", T.detach_ms, T.attach_ms);
}

// --- wear (S9) ---
static bool we_setup(Editor* ed) {
    World* w = &ed->world;
    CHECK(fp_trailer_coupled(w, -4000.0f), "the tractor and the trailer");
    fp_comp(w, T.tractor, "Wear & Parts"), fp_comp(w, T.trailer, "Wear & Parts");
    fp_setf(w, T.tractor, "Wear & Parts", "Wear Rate", 2.0e4f), fp_setf(w, T.trailer, "Wear & Parts", "Wear Rate", 3.0e4f); // (a new trailer tire in ~25 m)
    ed->cam.pos[0] = -4800.0f, ed->cam.pos[1] = -900.0f, ed->cam.pos[2] = 350.0f, ed->cam.yaw = 50.0f, ed->cam.pitch = -15.0f;
    return !T.fail;
}
static void we_step(Editor* ed, double el) {
    World* w = &ed->world;
    if (T.pphase == 0 && el > 0.3) {
        CHECK(vehicle_couple(w, T.trailer, T.tractor, true), "the trailer on the tractor");
        vehicle_set_engine(w, T.tractor, true);
        vehicle_part_set_health(w, T.trailer, vehicle_part_index(w, T.trailer, "Wheel_L"), 0.3f); // (the older tire: it goes first)
        T.pphase = 1;
    }
    if (T.pphase == 1) {
        drive(w, T.tractor, T.broken_at > 0.0 ? 0.0f : 0.6f); // (broken: it stops, the other tire kept)
        VehInfo vi;
        if (vehicle_info(w, T.trailer, &vi) && vi.parts_broken && !T.broken_at) T.broken_at = el, T.roll_flat = vi.roll_deg;
        if (T.broken_at > 0.0 && el - T.broken_at > 1.5) {
            T.roll_flat = fp_roll(w, T.trailer);
            RePluginValue in[1], out[2];
            memset(in, 0, sizeof in), memset(out, 0, sizeof out);
            re_value_set_actor(&in[0], T.trailer);
            call("Get Worst Part", in, 1, out, 2);
            snprintf(T.worst, sizeof T.worst, "%s", re_value_string(&out[0]));
            T.worst_hp = out[1].v[0];
            T.hp_tr_wheel = fp_part(w, T.tractor, "Wheel_RL").health, T.hp_engine = fp_part(w, T.tractor, "Engine").health;
            T.hp_gearbox = fp_part(w, T.tractor, "Gearbox").health;
            T.ms_tick = 0.0;
            double ms;
            uint32_t fr;
            plugins_tick_stats(&ms, &fr, true);
            T.pphase = 2, T.pt = el;
        }
        if (el > 25.0) T.pphase = 2, T.pt = el;
    }
    if (T.pphase == 2) { // stopped, mended by Set Part Health
        drive(w, T.tractor, 0.0f);
        if (el - T.pt > 0.5 && !T.mended_set) {
            RePluginValue in[3];
            memset(in, 0, sizeof in);
            re_value_set_actor(&in[0], T.trailer), plugin_value_string(&in[1], T.worst), in[2].v[0] = 1.0f;
            call("Set Part Health", in, 3, NULL, 0);
            T.mended_set = true;
        }
        if (el - T.pt > 3.0) {
            T.roll_mended = fp_roll(w, T.trailer);
            double ms;
            uint32_t fr;
            plugins_tick_stats(&ms, &fr, false);
            T.ms_tick = fr ? ms / fr : 0.0;
            T.pphase = 3, T.done = true;
        }
    }
    if (T.pphase == 3) drive(w, T.tractor, 0.0f);
}
static void we_check(void) {
    printf("[RealEngine] farm_test wear: the trailer's %s broke at %.1f s (health %.2f), it rides on it at %.1f deg; the tractor's rear wheel %.3f, engine %.3f, gearbox %.3f; "
           "mended: %.1f deg; the plugins' ticks %.4f ms a frame\n",
           T.worst, T.broken_at, T.worst_hp, T.roll_flat, T.hp_tr_wheel, T.hp_engine, T.hp_gearbox, T.roll_mended, T.ms_tick);
    CHECK(T.broken_at > 0.0 && !strncmp(T.worst, "Wheel_", 6) && T.worst_hp <= 0.0f, "no trailer wheel broke by its wear (%s %.2f)", T.worst, T.worst_hp);
    CHECK(fabsf(T.roll_flat) > 1.0f && fabsf(T.roll_mended) < fabsf(T.roll_flat) - 0.5f, "the flat tire did not show (%.1f, mended %.1f deg)", T.roll_flat, T.roll_mended);
    CHECK(T.hp_tr_wheel < 1.0f && T.hp_engine < 1.0f && T.hp_gearbox < 1.0f, "the tractor's parts did not wear (%.3f %.3f %.3f)", T.hp_tr_wheel, T.hp_engine, T.hp_gearbox);
    CHECK(T.ms_tick < 0.5, "the plugins' ticks cost %.3f ms a frame", T.ms_tick);
}

// --- fuel (S10) ---
static bool fu_setup(Editor* ed) {
    World* w = &ed->world;
    T.tractor = spawn(w, "/Content/Plugins/FarmThreePoint/VH_Tractor.rvehicle", -4000.0f, 0.0f, 0.0f, "Tractor");
    CHECK(T.tractor, "the tractor");
    fp_comp(w, T.tractor, "Fuel & Fluids");
    fp_setf(w, T.tractor, "Fuel & Fluids", "Burn Rate", 40.0f);
    T.pump = actor(w, COMP_BIT(COMP_STATIC_MESH), "DieselPump", -2500.0f, 600.0f, 60.0f);
    if (T.pump) {
        CStaticMesh* m = ecs_get(w, T.pump, COMP_STATIC_MESH);
        m->mesh = SHAPE_CUBE, m->base_color[0] = 0.7f, m->base_color[1] = 0.1f, m->base_color[2] = 0.05f, m->roughness = 0.5f, m->cast_shadow = 1;
        CTransform* t = ecs_get(w, T.pump, COMP_TRANSFORM);
        t->scale[0] = 0.5f, t->scale[1] = 0.5f, t->scale[2] = 1.2f;
    }
    fp_comp(w, T.pump, "Fuel Pump");
    fp_setf(w, T.pump, "Fuel Pump", "Active", 0.0f), fp_setf(w, T.pump, "Fuel Pump", "Rate", 3000.0f), fp_setf(w, T.pump, "Fuel Pump", "Range", 2500.0f);
    ed->cam.pos[0] = -4800.0f, ed->cam.pos[1] = -900.0f, ed->cam.pos[2] = 350.0f, ed->cam.yaw = 50.0f, ed->cam.pitch = -15.0f;
    return !T.fail;
}
static float fu_get(World* w, const char* f) { return fp_getf(w, T.tractor, "Fuel & Fluids", f); }
static void fu_step(Editor* ed, double el) {
    World* w = &ed->world;
    VehInfo vi;
    vehicle_info(w, T.tractor, &vi);
    switch (T.pphase) {
    case 0: vehicle_set_engine(w, T.tractor, true), T.pphase = 1, T.pt = el, T.d0 = fu_get(w, "Diesel"); break;
    case 1: // idle 2 s
        drive(w, T.tractor, 0.0f);
        if (el - T.pt > 2.0) T.lph_idle = (T.d0 - fu_get(w, "Diesel")) / 40.0f / (float)(el - T.pt) * 3600.0f, T.pphase = 2, T.pt = el, T.d0 = fu_get(w, "Diesel");
        break;
    case 2: { // full throttle in a low gear 3 s (the engine's power)
        VehControls c = { 0 };
        c.throttle = 1.0f, c.handbrake = 0.0f;
        vehicle_set_controls(w, T.tractor, &c);
        if (el - T.pt > 0.8) T.kw_full = fmaxf(T.kw_full, vi.engine_kw);
        if (el - T.pt > 3.0) {
            T.lph_full = (T.d0 - fu_get(w, "Diesel")) / 40.0f / (float)(el - T.pt) * 3600.0f;
            fp_setf(w, T.tractor, "Fuel & Fluids", "DEF", 0.0f);
            T.pphase = 3, T.pt = el;
        }
        break;
    }
    case 3: // no DEF: derated
        drive(w, T.tractor, 1.0f);
        if (el - T.pt > 0.8) T.kw_def = fmaxf(T.kw_def, vi.engine_kw);
        if (el - T.pt > 2.5) fp_setf(w, T.tractor, "Fuel & Fluids", "DEF", 20.0f), fp_setf(w, T.tractor, "Fuel & Fluids", "Diesel", 0.02f), T.pphase = 4, T.pt = el;
        break;
    case 4: // the last of the diesel: it stalls
        drive(w, T.tractor, 1.0f);
        if (el - T.pt > 3.0) T.rpm_dry = vi.rpm, T.on_dry = vi.engine_on, T.pphase = 5, T.pt = el;
        break;
    case 5: // the pump (brought beside it where it stopped)
        drive(w, T.tractor, 0.0f);
        if (el - T.pt > 1.0 && fp_getf(w, T.pump, "Fuel Pump", "Active") == 0.0f) {
            CTransform* pt = ecs_get(w, T.pump, COMP_TRANSFORM);
            pt->location[0] = vi.pos[0], pt->location[1] = vi.pos[1] + 400.0f, ecs_touch(w, T.pump);
            fp_setf(w, T.pump, "Fuel Pump", "Active", 1.0f);
        }
        if (el - T.pt > 6.0) {
            T.diesel_pumped = fu_get(w, "Diesel"), T.delivered = fp_getf(w, T.pump, "Fuel Pump", "Delivered");
            fp_setf(w, T.pump, "Fuel Pump", "Active", 0.0f);
            vehicle_set_engine(w, T.tractor, true);
            T.pphase = 6, T.pt = el;
        }
        break;
    case 6:
        drive(w, T.tractor, 0.5f);
        if (el - T.pt > 2.0) T.rpm_again = vi.rpm, T.pphase = 7, T.done = true;
        break;
    default: drive(w, T.tractor, 0.0f); break;
    }
}
static void fu_check(void) {
    printf("[RealEngine] farm_test fuel: idle %.1f L/h, full throttle %.1f L/h at %.0f kW; no DEF: %.0f kW; out of diesel: %.0f rpm (on %d); the pump: %.0f L in it (%.0f L delivered); started again %.0f rpm\n",
           T.lph_idle, T.lph_full, T.kw_full, T.kw_def, T.rpm_dry, T.on_dry, T.diesel_pumped, T.delivered, T.rpm_again);
    CHECK(T.lph_idle > 0.5f && T.lph_idle < 4.0f, "the idle burn is not an idle's (%.1f L/h)", T.lph_idle);
    CHECK(T.kw_full > 20.0f && T.lph_full > T.lph_idle * 3.0f, "full throttle did not burn by its power (%.1f L/h at %.0f kW)", T.lph_full, T.kw_full);
    float expect = T.kw_full * 230.0f / 1000.0f / 0.835f + 1.5f;
    CHECK(T.lph_full < expect * 1.4f, "it burned more than its power (%.1f L/h, at most %.1f)", T.lph_full, expect);
    CHECK(T.kw_def < T.kw_full * 0.7f && T.kw_def > T.kw_full * 0.3f, "no DEF did not derate it (%.0f of %.0f kW)", T.kw_def, T.kw_full);
    CHECK(T.rpm_dry < 1.0f && !T.on_dry, "out of diesel it still ran (%.0f rpm)", T.rpm_dry);
    CHECK(T.diesel_pumped > 150.0f && T.delivered > 150.0f, "the pump did not fill it (%.0f L)", T.diesel_pumped);
    CHECK(T.rpm_again > 500.0f, "refueled it did not start (%.0f rpm)", T.rpm_again);
}

// --- workshop (S11, with S9) ---
#define WS_X (-1500.0f)
static Entity ws_box(World* w, const char* name, float x, float y, float z, float sx, float sy, float sz, float r, float g, float b) {
    Entity e = actor(w, COMP_BIT(COMP_STATIC_MESH), name, x, y, z);
    if (!e) return e;
    CStaticMesh* m = ecs_get(w, e, COMP_STATIC_MESH);
    m->mesh = SHAPE_CUBE, m->base_color[0] = r, m->base_color[1] = g, m->base_color[2] = b, m->roughness = 0.7f, m->cast_shadow = 1;
    CTransform* t = ecs_get(w, e, COMP_TRANSFORM);
    t->scale[0] = sx, t->scale[1] = sy, t->scale[2] = sz;
    return e;
}
// the workshop: its floor, back wall and shelf, the bay (the Workshop actor), the lift's posts
static Entity ws_build(World* w, float x, float y) {
    ws_box(w, "Workshop_Floor", x, y, 2.0f, 12.0f, 8.0f, 0.04f, 0.32f, 0.32f, 0.33f);
    ws_box(w, "Workshop_Wall", x, y + 420.0f, 250.0f, 12.0f, 0.2f, 5.0f, 0.55f, 0.5f, 0.42f);
    ws_box(w, "Workshop_Shelf", x, y - 360.0f, 50.0f, 5.0f, 0.8f, 1.0f, 0.25f, 0.2f, 0.15f);
    ws_box(w, "Lift_Post_L", x - 380.0f, y + 220.0f, 100.0f, 0.25f, 0.25f, 2.0f, 0.8f, 0.6f, 0.1f);
    ws_box(w, "Lift_Post_R", x + 380.0f, y + 220.0f, 100.0f, 0.25f, 0.25f, 2.0f, 0.8f, 0.6f, 0.1f);
    Entity ws = actor(w, 0, "Workshop", x, y, 0.0f);
    fp_comp(w, ws, "Workshop");
    fp_setf(w, ws, "Workshop", "Shelf Side", 330.0f);
    return ws;
}
static bool wk_setup(Editor* ed) {
    World* w = &ed->world;
    T.tractor = spawn(w, "/Content/Plugins/FarmThreePoint/VH_Tractor.rvehicle", WS_X - 300.0f, 0.0f, 0.0f, "Tractor");
    T.trailer = spawn(w, "/Content/Plugins/FarmTrailers/VH_FarmTrailer.rvehicle", WS_X - 900.0f, 0.0f, 0.0f, "FarmTrailer");
    CHECK(T.tractor && T.trailer, "the tractor and the trailer");
    T.ws = ws_build(w, WS_X, 0.0f);
    fp_comp(w, T.trailer, "Wear & Parts");
    fp_setf(w, T.trailer, "Wear & Parts", "Wear Rate", 2.0e4f);
    ed->cam.pos[0] = WS_X - 200.0f, ed->cam.pos[1] = -1300.0f, ed->cam.pos[2] = 420.0f, ed->cam.yaw = 75.0f, ed->cam.pitch = -16.0f;
    return !T.fail;
}
static void wk_step(Editor* ed, double el) {
    World* w = &ed->world;
    RePluginValue in[3], out[3];
    memset(in, 0, sizeof in), memset(out, 0, sizeof out);
    switch (T.pphase) {
    case 0:
        if (el < 0.3) break;
        CHECK(vehicle_couple(w, T.trailer, T.tractor, true), "the trailer on the tractor");
        vehicle_set_engine(w, T.tractor, true);
        vehicle_part_set_health(w, T.trailer, vehicle_part_index(w, T.trailer, "Wheel_L"), 0.05f); // (its left tire nearly worn out: it breaks on the way in)
        T.pphase = 1, T.pt = el;
        break;
    case 1: { // towed into the bay: the left wheel breaks on the way
        VehInfo vi;
        vehicle_info(w, T.trailer, &vi);
        if (vi.parts_broken && !T.broken_at) T.broken_at = el;
        if (vi.pos[0] < WS_X - 80.0f) drive(w, T.tractor, 0.45f);
        else drive(w, T.tractor, 0.0f), T.pphase = 2, T.pt = el;
        if (el > 20.0) T.pphase = 2, T.pt = el;
        break;
    }
    case 2: // stopped: unhitched, the lift up
        drive(w, T.tractor, 0.0f);
        if (el - T.pt > 1.5 && !T.lift_set) {
            vehicle_uncouple(w, T.trailer);
            T.z_before_lift = fp_part(w, T.trailer, "Wheel_R").pos[2];
            re_value_set_actor(&in[0], T.ws), in[1].v[0] = 1.0f;
            call("Set Lift", in, 2, NULL, 0);
            T.lift_set = true;
        }
        if (el - T.pt > 7.0) {
            T.z_lifted = fp_part(w, T.trailer, "Wheel_R").pos[2];
            vehicle_held(w, T.trailer, &T.rise);
            re_value_set_actor(&in[0], T.trailer);
            call("Diagnose", in, 1, out, 3);
            snprintf(T.report, sizeof T.report, "%s", re_value_string(&out[0]));
            snprintf(T.worst, sizeof T.worst, "%s", re_value_string(&out[1]));
            T.worst_hp = out[2].v[0];
            plugin_value_string(&in[1], T.worst);
            memset(out, 0, sizeof out);
            call("Remove Part", in, 2, out, 1);
            T.loose = re_value_actor(&out[0]);
            T.loose_z0 = fp_z(w, T.loose);
            T.pphase = 3, T.pt = el;
        }
        break;
    case 3: // the wheel on the floor; a new one bought
        if (el - T.pt > 3.0) {
            T.loose_z1 = fp_z(w, T.loose);
            T.money0 = fp_getf(w, T.ws, "Workshop", "Money");
            re_value_set_actor(&in[0], T.ws), re_value_set_actor(&in[1], T.trailer), plugin_value_string(&in[2], "Wheel_L");
            call("Buy Part", in, 3, out, 2);
            T.spare = re_value_actor(&out[0]), T.bought = out[1].v[0] != 0.0f;
            T.money1 = fp_getf(w, T.ws, "Workshop", "Money");
            T.pphase = 4, T.pt = el;
        }
        break;
    case 4: // carried to its place, put on
        if (el - T.pt > 1.5) {
            VehPartState s = fp_part(w, T.trailer, "Wheel_L");
            CTransform* st = T.spare && ecs_alive(w, T.spare) ? ecs_get(w, T.spare, COMP_TRANSFORM) : NULL;
            if (st) memcpy(st->location, s.pos, 12), ecs_touch(w, T.spare);
            re_value_set_actor(&in[0], T.trailer), plugin_value_string(&in[1], "Wheel_L"), re_value_set_actor(&in[2], T.spare);
            call("Install Part", in, 3, out, 1);
            T.installed = out[0].v[0] != 0.0f;
            T.pphase = 5, T.pt = el;
        }
        break;
    case 5: // in place, shown; the lift down
        if (el - T.pt > 0.5 && !T.lift_down) {
            VehPartState s = fp_part(w, T.trailer, "Wheel_L");
            T.wheel_on = !s.off && s.health == 1.0f;
            Entity ce = s.comp;
            const CTransform* ct = ce ? ecs_get(w, ce, COMP_TRANSFORM) : NULL;
            T.comp_shown = ct && !(ct->flags & TRANSFORM_HIDDEN_GAME);
            T.comp_gap = ct ? fp_dist(w, ce, s.pos) : 1e9f;
            re_value_set_actor(&in[0], T.ws), in[1].v[0] = 0.0f;
            call("Set Lift", in, 2, NULL, 0);
            T.lift_down = true;
        }
        if (el - T.pt > 7.0) {
            T.released = !vehicle_held(w, T.trailer, NULL);
            CHECK(vehicle_couple(w, T.trailer, T.tractor, true), "the trailer on the tractor again");
            T.pphase = 6, T.pt = el;
        }
        break;
    case 6: // towed out
        drive(w, T.tractor, 0.5f);
        if (el - T.pt > 3.0) T.roll_back = fp_roll(w, T.trailer), T.veh_ms = vehicle_stats()->ms, T.pphase = 7, T.done = true;
        break;
    default: drive(w, T.tractor, 0.0f); break;
    }
}
static void wk_check(void) {
    printf("[RealEngine] farm_test workshop: the wheel broke at %.1f s; lifted %.0f cm (the wheel %.0f -> %.0f cm); Diagnose: \"%s\", worst %s %.2f; "
           "Remove Part: the wheel fell %.0f -> %.0f cm; Buy Part %d (money %.0f -> %.0f); Install Part %d: on %d, shown %d, %.1f cm from its place; let down %d; towed out at %.1f deg; vehicles %.3f ms\n",
           T.broken_at, T.rise, T.z_before_lift, T.z_lifted, T.report, T.worst, T.worst_hp, T.loose_z0, T.loose_z1, T.bought, T.money0, T.money1, T.installed, T.wheel_on, T.comp_shown,
           T.comp_gap, T.released, T.roll_back, T.veh_ms);
    CHECK(T.broken_at > 0.0, "the trailer's wheel did not break on the way in");
    CHECK(T.rise > 90.0f && T.z_lifted > T.z_before_lift + 90.0f, "the lift did not raise it (%.0f cm)", T.rise);
    CHECK(!strcmp(T.worst, "Wheel_L") && T.worst_hp <= 0.0f && strstr(T.report, "BROKEN"), "Diagnose did not find the broken wheel (%s, %s)", T.worst, T.report);
    CHECK(T.loose && T.loose_z1 < T.loose_z0 - 80.0f && T.loose_z1 < 80.0f, "the wheel taken off did not fall to the floor (%.0f -> %.0f)", T.loose_z0, T.loose_z1);
    CHECK(T.bought && fabsf(T.money0 - T.money1 - 450.0f) < 0.5f, "Buy Part (%d, %.0f -> %.0f)", T.bought, T.money0, T.money1);
    CHECK(T.installed && T.wheel_on && T.comp_shown && T.comp_gap < 30.0f, "the new wheel did not go on in its place (%d %d %d, %.1f cm)", T.installed, T.wheel_on, T.comp_shown, T.comp_gap);
    CHECK(T.released && fabsf(T.roll_back) < 2.0f, "it did not come down and roll level (%d, %.1f deg)", T.released, T.roll_back);
}

// --- cab (S18) ---
// the dashboard's Widget Blueprint: Speed, RPM, Gear, Power texts; Fuel and Health bars; Engine, PTO, Hitch buttons
static const float CAB_BTN[3][2] = { { -620.0f, 300.0f }, { 0.0f, 300.0f }, { 620.0f, 300.0f } }; // (design px from the middle)
static uint32_t cab_widget(void) {
    BpAsset* a = bp_load("/Content/FarmTest/WBP_TractorDash.rbp");
    if (a && a->ui && a->ui->n > 9) return a->hash;
    char dir[1100];
    snprintf(dir, sizeof dir, "%s/FarmTest", content_root());
    re_make_dirs(dir);
    if (!a) a = bp_create(BPA_CLASS, "/Content/FarmTest", "WBP_TractorDash", "User Widget");
    if (!a || (!a->ui && !(a->ui = calloc(1, sizeof(UiTree))))) return 0;
    UiTree* t = a->ui;
    ui_tree_default(t);
    static const char* const TX[4] = { "Speed", "RPM", "Gear", "Power" };
    for (int i = 0; i < 4; i++) {
        int x = ui_tree_add(t, UIW_TEXT, 0);
        if (x < 0) return 0;
        UiWidget* u = &t->w[x];
        snprintf(u->name, UI_NAME, "%s", TX[i]), snprintf(u->text, sizeof u->text, "-");
        u->anchor[0] = u->anchor[2] = 0.5f, u->anchor[1] = u->anchor[3] = 0.5f, u->align[0] = u->align[1] = 0.5f;
        u->pos[0] = -810.0f + 540.0f * (float)i, u->pos[1] = -330.0f, u->size[0] = 500.0f, u->size[1] = 140.0f, u->font_size = 80.0f, u->bold = 1;
    }
    static const char* const BAR[2] = { "Fuel", "Health" };
    for (int i = 0; i < 2; i++) {
        int x = ui_tree_add(t, UIW_PROGRESS, 0);
        if (x < 0) return 0;
        UiWidget* u = &t->w[x];
        snprintf(u->name, UI_NAME, "%s", BAR[i]);
        u->anchor[0] = u->anchor[2] = 0.5f, u->anchor[1] = u->anchor[3] = 0.5f, u->align[0] = u->align[1] = 0.5f;
        u->pos[0] = -480.0f + 960.0f * (float)i, u->pos[1] = -40.0f, u->size[0] = 880.0f, u->size[1] = 90.0f;
    }
    static const char* const BT[3] = { "Engine", "PTO", "Hitch" };
    for (int i = 0; i < 3; i++) {
        int b = ui_tree_add(t, UIW_BUTTON, 0);
        if (b < 0) return 0;
        UiWidget* u = &t->w[b];
        snprintf(u->name, UI_NAME, "%s", BT[i]);
        u->anchor[0] = u->anchor[2] = 0.5f, u->anchor[1] = u->anchor[3] = 0.5f, u->align[0] = u->align[1] = 0.5f;
        u->pos[0] = CAB_BTN[i][0], u->pos[1] = CAB_BTN[i][1], u->size[0] = 540.0f, u->size[1] = 260.0f;
        u->bg[0] = 0.12f, u->bg[1] = 0.45f, u->bg[2] = 0.2f, u->bg[3] = 1.0f;
        int x = ui_tree_add(t, UIW_TEXT, b);
        if (x >= 0) snprintf(t->w[x].name, UI_NAME, "%s_Label", BT[i]), snprintf(t->w[x].text, sizeof t->w[x].text, "%s", BT[i]), t->w[x].font_size = 80.0f, t->w[x].bold = 1;
    }
    bp_save(a);
    return a->hash;
}
// the dashboard on the tractor: a Plane in front of the seat facing it (its +Y up, its +X to the driver's right)
static Entity cab_dash(World* w, Entity tractor) {
    uint32_t cls = cab_widget();
    CHECK(cls, "the dashboard's Widget Blueprint");
    float loc[3] = { 160.0f, 0.0f, 213.0f }, rot[3] = { 0, 0, 0 }, sc[3] = { 0.6f, 0.3f, 1.0f };
    CTransform tmp;
    memset(&tmp, 0, sizeof tmp);
    memcpy(tmp.scale, sc, 12);
    static const float ang[4] = { 0.0f, 90.0f, 180.0f, -90.0f };
    bool found = false;
    for (int a = 0; a < 4 && !found; a++)
        for (int b = 0; b < 4 && !found; b++)
            for (int c = 0; c < 4 && !found; c++) {
                tmp.rotation[0] = ang[a], tmp.rotation[1] = ang[b], tmp.rotation[2] = ang[c];
                float r[3][4];
                render_transform_rows(&tmp, r);
                found = r[0][2] < -0.99f && r[2][1] / sc[1] > 0.99f && r[1][0] / sc[0] < -0.99f; // (facing -X: the driver looks +X)
            }
    CHECK(found, "no rotation stands the dashboard up facing the seat");
    memcpy(rot, tmp.rotation, 12);
    Entity d = vehicle_add_component(w, tractor, "Dashboard", SHAPE_PLANE, loc, rot, sc);
    CStaticMesh* m = d ? ecs_get(w, d, COMP_STATIC_MESH) : NULL;
    if (m) m->widget = cls, m->widget_w = WB_W, m->widget_h = WB_H, m->cast_shadow = 0;
    return d;
}
static bool cb_setup(Editor* ed) {
    World* w = &ed->world;
    T.tractor = spawn(w, "/Content/Plugins/FarmThreePoint/VH_Tractor.rvehicle", -4000.0f, 0.0f, 0.0f, "Tractor");
    CHECK(T.tractor, "the tractor");
    T.dash = cab_dash(w, T.tractor);
    fp_comp(w, T.tractor, "Cab Interior"), fp_comp(w, T.tractor, "Fuel & Fluids");
    fp_setactor(w, T.tractor, "Cab Interior", "Dashboard", T.dash);
    fp_setf(w, T.tractor, "Cab Interior", "Seat X", 40.0f), fp_setf(w, T.tractor, "Cab Interior", "Seat Z", 230.0f);
    return !T.fail;
}
// a point of the dashboard's picture (design px from its middle) in the world, the pointer aimed at it from the seat
static void cb_aim(World* w, const float design[2], bool down) {
    const CTransform* t = ecs_get(w, T.dash, COMP_TRANSFORM);
    float r[3][4], k = (float)WB_H / UI_REF_HEIGHT;
    render_transform_rows(t, r);
    float px = WB_W * 0.5f + design[0] * k, py = WB_H * 0.5f + design[1] * k;
    float lx = px / (float)WB_W * 100.0f - 50.0f, ly = 50.0f - py / (float)WB_H * 100.0f, p[3], o[3], d[3], yaw, pitch, l = 0.0f;
    for (int i = 0; i < 3; i++) p[i] = r[i][3] + r[i][0] * lx + r[i][1] * ly;
    vehicle_camera(w, T.tractor, o, &yaw, &pitch);
    for (int i = 0; i < 3; i++) d[i] = p[i] - o[i], l += d[i] * d[i];
    l = sqrtf(l);
    for (int i = 0; i < 3; i++) d[i] /= l;
    widget_world_set_pointer(true, o, d, down);
}
// (2026-11-26, regression) the slowest frame over the whole run (the --bench measure starts later: the first draw's ~97 ms
// at 0.8 s fell outside it), and when. From the frame after the setup's meshes are in place (the tractor's spawn reads
// them all again: loading, ~25 ms waiting for the GPU, spawn_hitch's matter), or 3 s in if none was read again
static double g_cab_last, g_cab_worst, g_cab_worst_at, g_cab_from = -1.0;
static uint32_t g_cab_gen0;
static bool g_cab_gen_set;
static void cb_step(Editor* ed, double el) {
    World* w = &ed->world;
    double now_w = re_time_seconds();
    if (!g_cab_gen_set) g_cab_gen0 = render_meshes_generation(), g_cab_gen_set = true;
    if (g_cab_from < 0.0 && !render_meshes_reloading() && (render_meshes_generation() != g_cab_gen0 || el > 3.0)) g_cab_from = el, g_cab_last = 0.0;
    if (g_cab_from >= 0.0 && !T.done) { // (until the cab's steps end: not the --bench's own end, ~60 ms at 15 s)
        if (g_cab_last > 0.0 && now_w - g_cab_last > g_cab_worst) g_cab_worst = now_w - g_cab_last, g_cab_worst_at = el;
        g_cab_last = now_w;
    }
    VehInfo vi;
    vehicle_info(w, T.tractor, &vi);
    T.widget_ms = fmax(T.widget_ms, widget_world_stats()->cpu_ms);
    switch (T.pphase) {
    case 0:
        if (el < 0.5) break;
        CHECK(vehicle_enter(w, T.tractor), "the player in the tractor");
        T.pphase = 1, T.pt = el;
        break;
    case 1: // the camera at the seat; the look straight ahead is on the dashboard
        if (el - T.pt > 1.0) {
            float o[3], yaw, pitch;
            vehicle_camera(w, T.tractor, o, &yaw, &pitch);
            const CTransform* tt = ecs_get(w, T.tractor, COMP_TRANSFORM);
            T.eye_up = o[2] - tt->location[2];
            T.look_on_dash = widget_world_stats()->hovered == T.dash;
            vehicle_set_engine(w, T.tractor, false); // (off: the Engine button starts it)
            T.pphase = 2, T.pt = el;
        }
        break;
    case 2: cb_aim(w, CAB_BTN[0], false); if (el - T.pt > 1.0) T.rpm_before = vi.rpm, T.pphase = 3, T.pt = el; break;
    case 3: cb_aim(w, CAB_BTN[0], true); if (el - T.pt > 0.15) T.pphase = 4, T.pt = el; break;
    case 4: cb_aim(w, CAB_BTN[0], false); if (el - T.pt > 2.0) T.rpm_after = vi.rpm, T.pphase = 5, T.pt = el; break; // (Engine clicked: it starts)
    case 5: cb_aim(w, CAB_BTN[1], false); if (el - T.pt > 0.3) T.pphase = 6, T.pt = el; break;
    case 6: cb_aim(w, CAB_BTN[1], true); if (el - T.pt > 0.15) T.pphase = 7, T.pt = el; break;
    case 7:
        cb_aim(w, CAB_BTN[1], false);
        if (el - T.pt > 1.0) {
            T.pto = vi.pto_on;
            Entity wi = widget_world_widget(w, T.dash);
            const char* sp = wi ? ui_get_text(wi, "RPM") : NULL;
            snprintf(T.rpm_text, sizeof T.rpm_text, "%s", sp ? sp : "");
            widget_world_set_pointer(false, NULL, NULL, false);
            T.pphase = 8, T.done = true;
        }
        break;
    default: break;
    }
}
static void cb_check(void) {
    printf("[RealEngine] farm_test cab: the eye %.0f cm above the tractor, the look on the dashboard %d; Engine clicked: %.0f -> %.0f rpm; PTO clicked: on %d; RPM shows \"%s\"; widget %.3f ms\n",
           T.eye_up, T.look_on_dash, T.rpm_before, T.rpm_after, T.pto, T.rpm_text, T.widget_ms);
    CHECK(T.eye_up > 200.0f && T.eye_up < 260.0f, "the camera is not at the seat (%.0f cm up)", T.eye_up);
    CHECK(T.look_on_dash, "the look from the seat is not on the dashboard");
    CHECK(T.rpm_before < 1.0f && T.rpm_after > 500.0f, "the Engine button did not start it (%.0f -> %.0f rpm)", T.rpm_before, T.rpm_after);
    CHECK(T.pto, "the PTO button did not turn the PTO on");
    CHECK(strstr(T.rpm_text, "rpm") != NULL, "the RPM gauge was not written (\"%s\")", T.rpm_text);
    printf("[RealEngine] farm_test cab: the slowest frame %.1f ms (at %.2f s; counted from %.2f s, the setup's meshes in place)\n", g_cab_worst * 1000.0, g_cab_worst_at, g_cab_from);
    CHECK(g_cab_from >= 0.0, "the window never started (the meshes still being read)");
    CHECK(g_cab_worst < 0.030, "a frame of %.1f ms at %.2f s (30 at most: something made at the first draw?)", g_cab_worst * 1000.0, g_cab_worst_at);
}

// --- (lote 3 fazenda) the farm scene's workshop (--scene farm): its bay with a trailer up on the lift, a diesel pump; the
// tractor's dashboard, its fluids; the trailer's wear ---
static bool fp_farm_workshop(Editor* ed) {
    World* w = &ed->world;
    T.ws = ws_build(w, -2600.0f, -1300.0f);
    fp_setf(w, T.ws, "Workshop", "Lift Up", 1.0f);
    Entity shop = spawn(w, "/Content/Plugins/FarmTrailers/VH_FarmTrailer.rvehicle", -2600.0f, -1300.0f, 0.0f, "ShopTrailer");
    CHECK(shop, "the workshop's trailer");
    fp_comp(w, shop, "Wear & Parts");
    T.pump = ws_box(w, "DieselPump", -3300.0f, -900.0f, 70.0f, 0.5f, 0.5f, 1.4f, 0.7f, 0.1f, 0.05f);
    fp_comp(w, T.pump, "Fuel Pump");
    if (T.tractor) {
        T.dash = cab_dash(w, T.tractor);
        fp_comp(w, T.tractor, "Cab Interior"), fp_comp(w, T.tractor, "Fuel & Fluids"), fp_comp(w, T.tractor, "Wear & Parts");
        fp_setactor(w, T.tractor, "Cab Interior", "Dashboard", T.dash);
        fp_setf(w, T.tractor, "Cab Interior", "Cab View", 0.0f); // (the scene's camera is the level's, not the driver's)
    }
    return !T.fail;
}
