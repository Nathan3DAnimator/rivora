// (lote 4 fazenda) The economy's tests (--farm-test economy | contracts | land | placeables | machines | bales; included by
// farm_test.c after farm_parts_test.inc, its T, world and helpers; notas-dev/plugins-genero.md "Lote 4, fazenda"):
//   economy (S12): a grain trailer with 4 t stopped at a Sell Point: sold at the price, the market fuller (the price
//     down), the season's price (winter dearer than summer), a loan's interest by the days skipped, repaid; the ledger.
//   contracts (S13): the board's offers; a field plowed by the contract (paid), grain delivered (paid), a late one
//     (the penalty).
//   land (S14): a plot for sale: a plow on it only pulls; bought (the money less its price, the borders green), it plows.
//   placeables (S15): a shed placed on the grid (snapped, paid, its pieces up), refused over it, on land for sale and
//     without the money; a stable; one removed (the refund).
//   machines (S31): a tractor bought red on wide tires with ballast (paid; its body red, its wheels wider), repainted,
//     sold back.
//   bales (S8): a tractor with VH_Baler over a swath: round bales drop behind with physics, then square ones; a wrapper
//     wraps a round one; one stacked on another; sold at a Sell Point.

static uint32_t l4_named(World* w, const char* prefix, Entity* first) { // (the actors whose name starts so)
    uint32_t n = 0;
    size_t l = strlen(prefix);
    if (first) *first = ENTITY_NONE;
    for (uint32_t ai = 0; ai < w->archetype_count; ai++) {
        EcsArchetype* ar = &w->archetypes[ai];
        if (!(ar->mask & COMP_BIT(COMP_NAME)) || !ar->count) continue;
        const CName* nm = ecs_arch_column(ar, COMP_NAME);
        const Entity* ents = ecs_arch_entities(ar);
        for (uint32_t r = 0; r < ar->count; r++)
            if (!strncmp(nm[r].text, prefix, l)) {
                if (first && !*first) *first = ents[r];
                n++;
            }
    }
    return n;
}
static Entity l4_find(World* w, const char* name) { // (the actor named so exactly)
    for (uint32_t ai = 0; ai < w->archetype_count; ai++) {
        EcsArchetype* ar = &w->archetypes[ai];
        if (!(ar->mask & COMP_BIT(COMP_NAME)) || !ar->count) continue;
        const CName* nm = ecs_arch_column(ar, COMP_NAME);
        const Entity* ents = ecs_arch_entities(ar);
        for (uint32_t r = 0; r < ar->count; r++)
            if (!strcmp(nm[r].text, name)) return ents[r];
    }
    return ENTITY_NONE;
}
static float l4_money(World* w) { return fp_getf(w, T.eco, "Farm Economy", "Money"); }
static Entity l4_economy(World* w, float money) {
    T.eco = actor(w, 0, "FarmEconomy", 0.0f, 0.0f, 0.0f);
    fp_comp(w, T.eco, "Farm Economy");
    fp_setf(w, T.eco, "Farm Economy", "Money", money);
    return T.eco;
}
static float l4_call1(const char* fn, const RePluginValue* in, uint32_t nin) {
    RePluginValue out[6];
    memset(out, 0, sizeof out);
    call(fn, in, nin, out, 6);
    return out[0].v[0];
}
static float l4_price(const char* product) {
    RePluginValue in[1];
    memset(in, 0, sizeof in);
    plugin_value_string(&in[0], product);
    return l4_call1("Get Price", in, 1);
}

// --- economy (S12) ---
static bool ec_setup(Editor* ed) {
    World* w = &ed->world;
    l4_economy(w, 10000.0f);
    T.sell = actor(w, 0, "GrainSilo", -2600.0f, 0.0f, 0.0f);
    fp_comp(w, T.sell, "Sell Point");
    T.trailer = spawn(w, "/Content/Plugins/FarmBulkCargo/VH_GrainTrailer.rvehicle", -4000.0f, 0.0f, 0.0f, "GrainTrailer");
    CHECK(T.trailer, "the grain trailer");
    fp_setf(w, T.sell, "Sell Point", "Auto Sell", 0.0f); // (on once it is loaded)
    ed->cam.pos[0] = -4800.0f, ed->cam.pos[1] = -1400.0f, ed->cam.pos[2] = 500.0f, ed->cam.yaw = 50.0f, ed->cam.pitch = -18.0f;
    return !T.fail;
}
static void ec_step(Editor* ed, double el) {
    World* w = &ed->world;
    RePluginValue in[2];
    memset(in, 0, sizeof in);
    switch (T.pphase) {
    case 0:
        if (el < 0.5) break;
        calendar_set(calendar_state()->days_per_season + 2, 0, 9.0f); // (summer: in play, the Play's calendar)
        T.poured = vehicle_bin_add(w, T.trailer, CARGO_GRAIN, 4000.0f, NULL);
        T.price0 = l4_price("Grain"), T.money0 = l4_money(w);
        fp_setf(w, T.sell, "Sell Point", "Range", 2000.0f), fp_setf(w, T.sell, "Sell Point", "Auto Sell", 1.0f);
        T.pphase = 1, T.pt = el;
        break;
    case 1: // sold where it stands
        if (el - T.pt > 1.5) {
            VehBinInfo b;
            vehicle_bin_info(w, T.trailer, &b);
            T.left = b.kg, T.money1 = l4_money(w), T.price1 = l4_price("Grain");
            RePluginValue fo[3];
            memset(fo, 0, sizeof fo);
            call("Get Finances", NULL, 0, fo, 3);
            T.income = fo[0].v[0]; // (before the season turns: its ledger starts again)
            calendar_set(calendar_state()->days_per_season * 3 + 2, 0, 9.0f); // (winter)
            T.pphase = 2, T.pt = el;
        }
        break;
    case 2:
        if (el - T.pt > 0.5) {
            T.price_winter = l4_price("Grain");
            in[0].v[0] = 50000.0f;
            T.loan_ok = l4_call1("Take Loan", in, 1) != 0.0f;
            T.money2 = l4_money(w);
            calendar_skip(24.0f * 10.0f); // (ten days)
            T.pphase = 3, T.pt = el;
        }
        break;
    case 3:
        if (el - T.pt > 0.5) {
            T.money3 = l4_money(w);
            in[0].v[0] = 50000.0f;
            T.repay_ok = l4_call1("Repay Loan", in, 1) != 0.0f;
            T.loan_left = fp_getf(w, T.eco, "Farm Economy", "Loan");
            RePluginValue out[3];
            memset(out, 0, sizeof out);
            call("Get Finances", NULL, 0, out, 3);
            T.expenses = out[1].v[0];
            double ms;
            uint32_t fr;
            plugins_tick_stats(&ms, &fr, false);
            T.ms_tick = fr ? ms / fr : 0.0;
            T.pphase = 4, T.done = true;
        }
        break;
    default: break;
    }
}
static void ec_check(void) {
    float interest = 50000.0f * 0.06f * 10.0f / (4.0f * (float)calendar_state()->days_per_season);
    printf("[RealEngine] farm_test economy: %.0f kg of grain sold at %.1f a t: money %.0f -> %.0f (%.0f kg left), the price after %.1f; winter %.1f; a loan of 50000: %.0f, "
           "ten days later %.0f (%.0f interest expected), repaid %d (loan %.0f); the season's income %.0f, expenses %.0f; the plugins' ticks %.4f ms\n",
           T.poured, T.price0, T.money0, T.money1, T.left, T.price1, T.price_winter, T.money2, T.money3, interest, T.repay_ok, T.loan_left, T.income, T.expenses, T.ms_tick);
    CHECK(T.poured > 3900.0f && T.left < 1.0f, "the cargo was not sold (%.0f kg left)", T.left);
    CHECK(fabsf((T.money1 - T.money0) - T.poured / 1000.0f * T.price0) < 5.0f, "the sale is not the price's (%.0f, %.0f)", T.money1 - T.money0, T.poured / 1000.0f * T.price0);
    CHECK(T.price1 < T.price0 - 0.5f, "the market did not fill (%.1f -> %.1f)", T.price0, T.price1);
    CHECK(T.price_winter > T.price1 * 1.2f, "winter's price is not higher (%.1f, summer %.1f)", T.price_winter, T.price1);
    CHECK(T.loan_ok && fabsf(T.money2 - T.money1 - 50000.0f) < 1.0f, "the loan (%d, %.0f)", T.loan_ok, T.money2 - T.money1);
    CHECK(fabsf((T.money2 - T.money3) - interest) < interest * 0.1f + 1.0f, "the interest is not the days' (%.0f, %.0f expected)", T.money2 - T.money3, interest);
    CHECK(T.repay_ok && T.loan_left < 1.0f, "the loan was not repaid (%.0f)", T.loan_left);
    CHECK(T.income >= T.money1 - T.money0 - 1.0f && T.expenses >= interest * 0.9f, "the ledger (income %.0f, expenses %.0f)", T.income, T.expenses);
    CHECK(T.ms_tick < 0.3, "the ticks cost %.3f ms", T.ms_tick);
}

// --- contracts (S13) ---
static bool co_setup(Editor* ed) {
    World* w = &ed->world;
    l4_economy(w, 5000.0f);
    T.board = actor(w, 0, "ContractBoard", -3000.0f, 600.0f, 0.0f);
    fp_comp(w, T.board, "Contract Board");
    T.field = actor(w, 0, "Field_North", 0.0f, 2000.0f, 0.0f);
    fp_comp(w, T.field, "Contract Field");
    fp_setf(w, T.field, "Contract Field", "Width", 2000.0f), fp_setf(w, T.field, "Contract Field", "Length", 1000.0f);
    T.deliv = actor(w, 0, "ValleyMill", -4000.0f, 0.0f, 0.0f);
    fp_comp(w, T.deliv, "Delivery Point");
    T.trailer = spawn(w, "/Content/Plugins/FarmBulkCargo/VH_GrainTrailer.rvehicle", -4000.0f, 300.0f, 0.0f, "GrainTrailer");
    CHECK(T.trailer, "the grain trailer");
    ed->cam.pos[0] = -4800.0f, ed->cam.pos[1] = -1400.0f, ed->cam.pos[2] = 500.0f, ed->cam.yaw = 50.0f, ed->cam.pitch = -18.0f;
    return !T.fail;
}
static void co_job(int i, char* out, size_t cap, float* pay) {
    RePluginValue in[1], o[4];
    memset(in, 0, sizeof in), memset(o, 0, sizeof o);
    in[0].v[0] = (float)i;
    call("Get Contract", in, 1, o, 4);
    snprintf(out, cap, "%s", re_value_string(&o[0]));
    if (pay) *pay = o[2].v[0];
}
static void co_step(Editor* ed, double el) {
    World* w = &ed->world;
    RePluginValue in[1];
    memset(in, 0, sizeof in);
    switch (T.pphase) {
    case 0:
        if (el < 0.5) break;
        T.offers = (int)l4_call1("Get Contract Count", NULL, 0);
        co_job(0, T.job0, sizeof T.job0, NULL);
        T.money0 = l4_money(w);
        in[0].v[0] = 0.0f;
        T.c_accepted = l4_call1("Accept Contract", in, 1) != 0.0f;
        T.pphase = 1, T.pt = el;
        break;
    case 1: { // the field plowed (as a plow would)
        if (el - T.pt < 0.5) break;
        GroundBrush b = { GF_OP_PLOW, { 0.0f, 2000.0f }, { 1.0f, 0.0f }, 1000.0f, 2000.0f, 1.0f, 25.0f };
        ground_field_brush(&b);
        T.pphase = 2, T.pt = el;
        break;
    }
    case 2:
        if (el - T.pt > 1.0) {
            T.money1 = l4_money(w);
            co_job(0, T.job1, sizeof T.job1, NULL); // (the next one: the delivery)
            in[0].v[0] = 0.0f;
            l4_call1("Accept Contract", in, 1);
            T.poured = vehicle_bin_add(w, T.trailer, CARGO_GRAIN, 3500.0f, NULL);
            T.pphase = 3, T.pt = el;
        }
        break;
    case 3: // delivered at the mill (the trailer stands within its range)
        if (el - T.pt > 2.0) {
            VehBinInfo b;
            vehicle_bin_info(w, T.trailer, &b);
            T.left = b.kg, T.money2 = l4_money(w);
            co_job(0, T.job2, sizeof T.job2, &T.pay2); // (then the sowing: left undone past its days)
            in[0].v[0] = 0.0f;
            l4_call1("Accept Contract", in, 1);
            T.pphase = 4, T.pt = el;
        }
        break;
    case 4:
        if (el - T.pt > 0.5) calendar_skip(24.0f * 4.0f), T.pphase = 5, T.pt = el;
        break;
    case 5:
        if (el - T.pt > 1.0) {
            T.money3 = l4_money(w);
            co_job(0, T.job3, sizeof T.job3, NULL);
            T.pphase = 6, T.done = true;
        }
        break;
    default: break;
    }
}
static void co_check(void) {
    printf("[RealEngine] farm_test contracts: %d offers, the first \"%s\" (accepted %d); plowed: money %.0f -> %.0f; then \"%s\": %.0f kg delivered (%.0f left), money %.0f; "
           "then \"%s\" (pay %.0f) left late: money %.0f; the board now shows \"%s\"\n",
           T.offers, T.job0, T.c_accepted, T.money0, T.money1, T.job1, T.poured - T.left, T.left, T.money2, T.job2, T.pay2, T.money3, T.job3);
    CHECK(T.offers == 3 && strstr(T.job0, "Plow") && T.c_accepted, "the board's offers (%d, %s)", T.offers, T.job0);
    CHECK(fabsf(T.money1 - T.money0 - 1800.0f) < 1.0f, "the plowing was not paid (%.0f)", T.money1 - T.money0);
    CHECK(strstr(T.job1, "Deliver") && fabsf(T.left - 500.0f) < 5.0f && fabsf(T.money2 - T.money1 - 1400.0f) < 1.0f, "the delivery (%s, %.0f left, %.0f)", T.job1, T.left, T.money2 - T.money1);
    CHECK(strstr(T.job2, "Sow") && fabsf(T.money2 - T.money3 - T.pay2 * 0.1f) < 1.0f, "the late contract's penalty (%s, %.0f)", T.job2, T.money2 - T.money3);
    CHECK(!strstr(T.job3, "Sow"), "the failed contract is still offered (%s)", T.job3);
}

// --- land (S14) ---
static bool la_setup(Editor* ed) {
    World* w = &ed->world;
    l4_economy(w, 100000.0f);
    T.lplot = actor(w, 0, "Plot_A", -1000.0f, 0.0f, 0.0f);
    fp_comp(w, T.lplot, "Land Plot");
    fp_setf(w, T.lplot, "Land Plot", "Width", 6000.0f), fp_setf(w, T.lplot, "Land Plot", "Length", 3000.0f), fp_setf(w, T.lplot, "Land Plot", "Price", 60000.0f);
    T.tractor = spawn(w, "/Content/Plugins/FarmThreePoint/VH_Tractor.rvehicle", -3500.0f, 0.0f, 0.0f, "Tractor");
    T.plow = plow(w, -3500.0f - 300.0f, 0.0f);
    CHECK(T.tractor && T.plow, "the tractor and the plow");
    ed->cam.pos[0] = -5200.0f, ed->cam.pos[1] = -1500.0f, ed->cam.pos[2] = 700.0f, ed->cam.yaw = 30.0f, ed->cam.pitch = -20.0f;
    return !T.fail;
}
static uint32_t la_plowed(void) {
    uint32_t total = 0;
    float mn[2] = { -4000.0f, -300.0f }, mx[2] = { 2000.0f, 300.0f };
    return ground_field_count_stages(mn, mx, GF_STAGE_PLOWED, GF_STAGE_PLOWED, &total);
}
static void la_step(Editor* ed, double el) {
    World* w = &ed->world;
    RePluginValue in[1];
    memset(in, 0, sizeof in);
    switch (T.pphase) {
    case 0:
        if (el < 0.5) break;
        CHECK(vehicle_couple(w, T.plow, T.tractor, true), "the plow on the tractor");
        vehicle_set_engine(w, T.tractor, true);
        vehicle_set_hitch_lift(w, T.tractor, 0.0f);
        T.borders = l4_named(w, "Plot_A_Border", &T.border0);
        T.pphase = 1, T.pt = el;
        break;
    case 1: // on land for sale: it only pulls
        drive(w, T.tractor, 0.6f);
        if (el - T.pt > 4.0) {
            T.plowed_sale = la_plowed();
            const CStaticMesh* m = T.border0 ? ecs_get(w, T.border0, COMP_STATIC_MESH) : NULL;
            T.border_g0 = m ? m->base_color[1] : -1.0f;
            T.money0 = l4_money(w);
            re_value_set_actor(&in[0], T.lplot);
            T.bought = l4_call1("Buy Land", in, 1) != 0.0f;
            T.money1 = l4_money(w);
            T.pphase = 2, T.pt = el;
        }
        break;
    case 2: // the farm's: it plows
        drive(w, T.tractor, 0.6f);
        if (el - T.pt > 5.0) {
            T.plowed_owned = la_plowed();
            const CStaticMesh* m = T.border0 && ecs_alive(w, T.border0) ? ecs_get(w, T.border0, COMP_STATIC_MESH) : NULL;
            T.border_g1 = m ? m->base_color[1] : -1.0f;
            double ms;
            uint32_t fr;
            plugins_tick_stats(&ms, &fr, false);
            T.ms_tick = fr ? ms / fr : 0.0;
            T.pphase = 3, T.done = true;
        }
        break;
    default: drive(w, T.tractor, 0.0f); break;
    }
}
static void la_check(void) {
    printf("[RealEngine] farm_test land: %u border lines; on land for sale %u cells plowed; bought %d (money %.0f -> %.0f), the border green %.2f -> %.2f; on the farm's %u cells plowed; ticks %.4f ms\n",
           T.borders, T.plowed_sale, T.bought, T.money0, T.money1, T.border_g0, T.border_g1, T.plowed_owned, T.ms_tick);
    CHECK(T.borders == 4, "the plot's borders (%u)", T.borders);
    CHECK(T.plowed_sale < 20, "the plow worked land for sale (%u cells)", T.plowed_sale);
    CHECK(T.bought && fabsf(T.money0 - T.money1 - 60000.0f) < 1.0f, "Buy Land (%d, %.0f)", T.bought, T.money0 - T.money1);
    CHECK(T.border_g1 > T.border_g0 + 0.1f, "the border did not turn green (%.2f -> %.2f)", T.border_g0, T.border_g1);
    CHECK(T.plowed_owned > T.plowed_sale + 80, "it does not plow the farm's land (%u cells)", T.plowed_owned);
}

// --- placeables (S15) ---
static bool pl_setup(Editor* ed) {
    World* w = &ed->world;
    l4_economy(w, 60000.0f);
    T.area = actor(w, 0, "BuildArea", 0.0f, 0.0f, 0.0f);
    fp_comp(w, T.area, "Build Area");
    T.lplot = actor(w, 0, "HomePlot", 0.0f, 0.0f, 0.0f);
    fp_comp(w, T.lplot, "Land Plot");
    fp_setf(w, T.lplot, "Land Plot", "Width", 8000.0f), fp_setf(w, T.lplot, "Land Plot", "Length", 6000.0f), fp_setf(w, T.lplot, "Land Plot", "Owned", 1.0f);
    fp_setf(w, T.lplot, "Land Plot", "Show Borders", 0.0f);
    Entity other = actor(w, 0, "SalePlot", 9000.0f, 0.0f, 0.0f);
    fp_comp(w, other, "Land Plot");
    fp_setf(w, other, "Land Plot", "Width", 4000.0f), fp_setf(w, other, "Land Plot", "Length", 4000.0f), fp_setf(w, other, "Land Plot", "Show Borders", 0.0f);
    ed->cam.pos[0] = -1500.0f, ed->cam.pos[1] = -3200.0f, ed->cam.pos[2] = 1200.0f, ed->cam.yaw = 70.0f, ed->cam.pitch = -22.0f;
    return !T.fail;
}
static int pl_place(const char* item, float x, float y, float yaw, char* why, size_t cap) {
    RePluginValue in[3], out[2];
    memset(in, 0, sizeof in), memset(out, 0, sizeof out);
    plugin_value_string(&in[0], item), in[1].v[0] = x, in[1].v[1] = y, in[2].v[0] = yaw;
    call("Can Place", in, 3, out, 2);
    if (why) snprintf(why, cap, "%s", re_value_string(&out[1]));
    memset(out, 0, sizeof out);
    double t0 = re_time_seconds();
    call("Place Building", in, 3, out, 2);
    T.place_ms = fmax(T.place_ms, (re_time_seconds() - t0) * 1000.0);
    return out[1].v[0] != 0.0f ? (int)out[0].v[0] : -1;
}
static void pl_step(Editor* ed, double el) {
    World* w = &ed->world;
    if (T.pphase == 0 && el > 0.5) {
        T.money0 = l4_money(w);
        T.shed = pl_place("Shed", 1234.0f, 567.0f, 10.0f, NULL, 0);
        T.shed_pieces = l4_named(w, "Shed_0_", &T.piece0);
        const CTransform* t = T.piece0 ? ecs_get(w, T.piece0, COMP_TRANSFORM) : NULL;
        T.static_piece = t && (t->flags & 3u) == MOBILITY_STATIC && !(t->flags & TRANSFORM_NO_COLLISION);
        T.money1 = l4_money(w);
        T.over = pl_place("Silo", 1500.0f, 600.0f, 0.0f, T.why_over, sizeof T.why_over);
        T.sale = pl_place("Silo", 9000.0f, 0.0f, 0.0f, T.why_sale, sizeof T.why_sale);
        T.stable = pl_place("Stable", -2500.0f, 0.0f, 90.0f, NULL, 0);
        T.money2 = l4_money(w);
        T.poor = pl_place("Stable", -2500.0f, -2000.0f, 0.0f, T.why_poor, sizeof T.why_poor);
        T.pphase = 1, T.pt = el;
    }
    if (T.pphase == 1 && el - T.pt > 1.0) {
        RePluginValue in[1];
        memset(in, 0, sizeof in);
        in[0].v[0] = (float)T.shed;
        T.removed = l4_call1("Remove Building", in, 1) != 0.0f;
        T.money3 = l4_money(w);
        T.shed_after = l4_named(w, "Shed_0_", NULL);
        T.count = (int)l4_call1("Get Building Count", NULL, 0);
        T.pphase = 2, T.done = true;
    }
}
static void pl_check(void) {
    printf("[RealEngine] farm_test placeables: the shed %d (%u pieces, static and blocking %d, money %.0f -> %.0f, %.3f ms at most); over it: %d \"%s\"; on land for sale: %d \"%s\"; "
           "the stable %d (money %.0f); without the money: %d \"%s\"; the shed removed %d (money %.0f, %u pieces left), %d standing\n",
           T.shed, T.shed_pieces, T.static_piece, T.money0, T.money1, T.place_ms, T.over, T.why_over, T.sale, T.why_sale, T.stable, T.money2, T.poor, T.why_poor, T.removed, T.money3,
           T.shed_after, T.count);
    CHECK(T.shed == 0 && T.shed_pieces == 6 && T.static_piece && fabsf(T.money0 - T.money1 - 18000.0f) < 1.0f, "the shed (%d, %u pieces, %.0f)", T.shed, T.shed_pieces, T.money0 - T.money1);
    CHECK(T.over < 0 && strstr(T.why_over, "another"), "a silo went up over the shed (%d %s)", T.over, T.why_over);
    CHECK(T.sale < 0 && strstr(T.why_sale, "land"), "a silo went up on land for sale (%d %s)", T.sale, T.why_sale);
    CHECK(T.stable == 1 && T.poor < 0 && strstr(T.why_poor, "money"), "the stable, then none without the money (%d %d %s)", T.stable, T.poor, T.why_poor);
    CHECK(T.removed && fabsf(T.money3 - T.money2 - 9000.0f) < 1.0f && T.shed_after == 0 && T.count == 1, "the shed removed (%d, %.0f, %u, %d)", T.removed, T.money3 - T.money2, T.shed_after, T.count);
    CHECK(T.place_ms < 1.0, "placing took %.3f ms", T.place_ms);
}

// --- machines (S31) ---
static bool ma_setup(Editor* ed) {
    World* w = &ed->world;
    l4_economy(w, 200000.0f);
    T.shop = actor(w, 0, "Dealer", -4000.0f, 0.0f, 0.0f);
    fp_comp(w, T.shop, "Machine Shop");
    ed->cam.pos[0] = -4200.0f, ed->cam.pos[1] = -1000.0f, ed->cam.pos[2] = 400.0f, ed->cam.yaw = 60.0f, ed->cam.pitch = -18.0f;
    return !T.fail;
}
static float ma_body_red(World* w, Entity v, float* wheel_w) { // (a body component's red; a wheel's width over its made one)
    float red = -1.0f;
    *wheel_w = 0.0f;
    for (uint32_t ai = 0; ai < w->archetype_count; ai++) {
        EcsArchetype* ar = &w->archetypes[ai];
        const uint64_t need = COMP_BIT(COMP_ATTACH) | COMP_BIT(COMP_STATIC_MESH) | COMP_BIT(COMP_NAME);
        if ((ar->mask & need) != need || !ar->count) continue;
        const CAttach* at = ecs_arch_column(ar, COMP_ATTACH);
        const CStaticMesh* m = ecs_arch_column(ar, COMP_STATIC_MESH);
        const CName* nm = ecs_arch_column(ar, COMP_NAME);
        for (uint32_t r = 0; r < ar->count; r++) {
            if (at[r].owner != v) continue;
            if (strstr(nm[r].text, "Wheel")) {
                float a = at[r].scale[0], b = at[r].scale[1], c = at[r].scale[2];
                *wheel_w = fabsf(a - b) < 1e-3f ? c / a : fabsf(a - c) < 1e-3f ? b / a : a / b;
            } else if (red < 0.0f) red = m[r].base_color[0];
        }
    }
    return red;
}
static void ma_step(Editor* ed, double el) {
    World* w = &ed->world;
    RePluginValue in[5], out[2];
    memset(in, 0, sizeof in), memset(out, 0, sizeof out);
    switch (T.pphase) {
    case 0:
        if (el < 0.5) break;
        T.machines = (int)l4_call1("Get Machine Count", NULL, 0);
        T.money0 = l4_money(w);
        re_value_set_actor(&in[0], T.shop), plugin_value_string(&in[1], "Tractor"), plugin_value_string(&in[2], "Red"), plugin_value_string(&in[3], "Wide"), in[4].v[0] = 600.0f;
        call("Buy Machine", in, 5, out, 2);
        T.bought_v = re_value_actor(&out[0]), T.bought = out[1].v[0] != 0.0f;
        T.money1 = l4_money(w);
        T.pphase = 1, T.pt = el;
        break;
    case 1:
        if (el - T.pt > 1.5) {
            T.red1 = ma_body_red(w, T.bought_v, &T.wide);
            re_value_set_actor(&in[0], T.bought_v), plugin_value_string(&in[1], "Green"), plugin_value_string(&in[2], "Standard"), in[3].v[0] = 600.0f;
            T.configured = l4_call1("Configure Machine", in, 4) != 0.0f;
            T.pphase = 2, T.pt = el;
        }
        break;
    case 2:
        if (el - T.pt > 1.0) {
            T.red2 = ma_body_red(w, T.bought_v, &T.wide2);
            T.money2 = l4_money(w);
            re_value_set_actor(&in[0], T.shop), re_value_set_actor(&in[1], T.bought_v);
            T.sold_for = l4_call1("Sell Machine", in, 2);
            T.money3 = l4_money(w);
            T.pphase = 3, T.pt = el;
        }
        break;
    case 3:
        if (el - T.pt > 0.5) T.gone = !ecs_alive(w, T.bought_v), T.pphase = 4, T.done = true;
        break;
    default: break;
    }
}
static void ma_check(void) {
    printf("[RealEngine] farm_test machines: %d in the catalog; a red tractor on wide tires with 600 kg bought %d (money %.0f -> %.0f): its body red %.2f, its wheels %.2f (width over radius); "
           "repainted green on standard tires %d: red %.2f, %.2f (money %.0f); sold for %.0f (money %.0f), gone %d\n",
           T.machines, T.bought, T.money0, T.money1, T.red1, T.wide, T.configured, T.red2, T.wide2, T.money2, T.sold_for, T.money3, T.gone);
    CHECK(T.machines >= 5 && T.bought && fabsf(T.money0 - T.money1 - 100000.0f) < 1.0f, "Buy Machine (%d, %.0f)", T.bought, T.money0 - T.money1);
    CHECK(T.red1 > 0.4f, "it was not painted red (%.2f)", T.red1);
    CHECK(T.configured && T.red2 < 0.2f && T.wide2 > 0.0f && fabsf(T.wide / T.wide2 - 1.4f) < 0.05f, "Configure Machine, or the wide tires not 1.4x the standard ones (%d, red %.2f, %.2f / %.2f)",
          T.configured, T.red2, T.wide, T.wide2);
    CHECK(fabsf(T.sold_for - 70000.0f) < 50.0f && fabsf(T.money3 - T.money2 - T.sold_for) < 1.0f && T.gone, "Sell Machine (%.0f, %d)", T.sold_for, T.gone);
}

// --- bales (S8) ---
static bool ba_setup(Editor* ed) {
    World* w = &ed->world;
    T.tractor = spawn(w, "/Content/Plugins/FarmThreePoint/VH_Tractor.rvehicle", -4000.0f, 0.0f, 0.0f, "Tractor");
    T.baler = spawn(w, "/Content/Plugins/FarmBales/VH_Baler.rvehicle", -4000.0f - 600.0f, 0.0f, 0.0f, "Baler");
    CHECK(T.tractor && T.baler, "the tractor and the baler");
    fp_comp(w, T.baler, "Baler");
    // the swath a harvester left: a 2 m strip of straw 45 m long ahead of it
    GroundBrush b = { GF_OP_SET_STAGE, { -1200.0f, 0.0f }, { 1.0f, 0.0f }, 200.0f, 4500.0f, 1.0f, (float)GF_STAGE_HARVESTED };
    ground_field_brush(&b);
    b.op = GF_OP_WINDROW, b.value = 0.0f;
    T.swath = ground_field_brush(&b);
    ed->cam.pos[0] = -3800.0f, ed->cam.pos[1] = -1500.0f, ed->cam.pos[2] = 500.0f, ed->cam.yaw = 75.0f, ed->cam.pitch = -18.0f;
    return !T.fail;
}
static void ba_step(Editor* ed, double el) {
    World* w = &ed->world;
    RePluginValue in[2], out[2];
    memset(in, 0, sizeof in), memset(out, 0, sizeof out);
    switch (T.pphase) {
    case 0:
        if (el < 0.5) break;
        CHECK(vehicle_couple(w, T.baler, T.tractor, true), "the baler on the tractor");
        vehicle_set_engine(w, T.tractor, true);
        T.pphase = 1, T.pt = el;
        break;
    case 1: { // across the swath: round bales, then square ones
        drive(w, T.tractor, 0.45f);
        re_value_set_actor(&in[0], T.baler);
        call("Get Baler", in, 1, out, 2);
        int made = (int)out[1].v[0];
        if (made >= 3 && !T.square_set) fp_setf(w, T.baler, "Baler", "Bale Kind", 1.0f), T.square_set = true;
        VehInfo vi;
        vehicle_info(w, T.tractor, &vi);
        if (vi.pos[0] > 2600.0f || el - T.pt > 25.0) {
            T.made = made;
            T.pphase = 2, T.pt = el;
        }
        break;
    }
    case 2:
        drive(w, T.tractor, 0.0f);
        if (el - T.pt > 2.5) { // the bales lie: round ones and square ones; the swath gone
            Entity b1 = l4_find(w, "Bale_1"), b4 = l4_find(w, "Bale_4");
            T.bales_round = 0, T.bales_square = 0;
            for (int k = 1; k <= T.made; k++) {
                char n[16];
                snprintf(n, sizeof n, "Bale_%d", k);
                Entity e = l4_find(w, n);
                if (e) {
                    const CStaticMesh* m = ecs_get(w, e, COMP_STATIC_MESH);
                    const CRigidBody* rb = ecs_get(w, e, COMP_RIGID_BODY);
                    if (m && rb && rb->simulate) m->mesh == SHAPE_CYLINDER ? T.bales_round++ : T.bales_square++;
                }
            }
            T.b1 = b1, T.b4 = b4, T.z_bale1 = fp_z(w, b1);
            uint32_t total = 0;
            float mn[2] = { -3450.0f, -100.0f }, mx[2] = { 1000.0f, 100.0f };
            ground_field_count_lay(mn, mx, &T.swath_left, &total);
            // a wrapper by the first one; the fifth (square) stacked on the fourth (square)
            const CTransform* t1 = b1 ? ecs_get(w, b1, COMP_TRANSFORM) : NULL;
            T.wrapper = actor(w, 0, "Wrapper", t1 ? t1->location[0] : 0.0f, t1 ? t1->location[1] + 150.0f : 0.0f, 0.0f);
            fp_comp(w, T.wrapper, "Bale Wrapper");
            Entity b5 = l4_find(w, "Bale_5");
            T.b2 = b4, T.b4 = b5; // (the one under, the one on top)
            re_value_set_actor(&in[0], b5), re_value_set_actor(&in[1], b4);
            T.stacked = l4_call1("Stack Bale", in, 2) != 0.0f;
            T.pphase = 3, T.pt = el;
        }
        break;
    case 3:
        if (el - T.pt > 2.5) {
            const CStaticMesh* m = T.b1 && ecs_alive(w, T.b1) ? ecs_get(w, T.b1, COMP_STATIC_MESH) : NULL;
            T.wrapped_white = m ? m->base_color[2] : -1.0f;
            T.z_top = fp_z(w, T.b4), T.z_under = fp_z(w, T.b2);
            // the market buys them
            l4_economy(w, 0.0f);
            Entity sp = actor(w, 0, "BaleBuyer", 0.0f, 0.0f, 0.0f);
            fp_comp(w, sp, "Sell Point");
            fp_setf(w, sp, "Sell Point", "Range", 6000.0f);
            T.before_sale = (int)l4_named(w, "Bale_", NULL);
            T.pphase = 4, T.pt = el;
        }
        break;
    case 4:
        if (el - T.pt > 1.0) T.after_sale = (int)l4_named(w, "Bale_", NULL), T.money1 = l4_money(w), T.pphase = 5, T.done = true;
        break;
    default: drive(w, T.tractor, 0.0f); break;
    }
}
static void ba_check(void) {
    printf("[RealEngine] farm_test bales: a swath of %u cells; %d bales (%u round, %u square, bodies); %u swath cells left; the first lies at %.0f cm; wrapped (blue %.2f); "
           "stacked %d: on top at %.0f cm over %.0f cm; sold: %d -> %d bales, money %.0f\n",
           T.swath, T.made, T.bales_round, T.bales_square, T.swath_left, T.z_bale1, T.wrapped_white, T.stacked, T.z_top, T.z_under, T.before_sale, T.after_sale, T.money1);
    CHECK(T.made >= 5 && T.bales_round >= 3 && T.bales_square >= 1, "the bales (%d: %u round, %u square)", T.made, T.bales_round, T.bales_square);
    CHECK(T.swath_left < T.swath / 4, "the swath was not gathered (%u of %u left)", T.swath_left, T.swath);
    CHECK(T.z_bale1 > 30.0f && T.z_bale1 < 120.0f, "the first bale does not lie on the ground (%.0f cm)", T.z_bale1);
    CHECK(T.wrapped_white > 0.7f, "the wrapper did not wrap the round bale (%.2f)", T.wrapped_white);
    CHECK(T.stacked && T.z_top > T.z_under + 80.0f, "the bale was not stacked (%.0f over %.0f)", T.z_top, T.z_under);
    CHECK(T.after_sale == 0 && T.money1 > 100.0f, "the bales were not sold (%d left, %.0f)", T.after_sale, T.money1);
}
