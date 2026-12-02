// (2026-11-26, lote 1 fazenda) The farm plugins' tests (--farm-test <mode>; notas-dev/plugins-genero.md, the plugins in
// plugins/Farm*), on a flat 300 m landscape, each plugin enabled by the test's environment:
//   threepoint (S5, FarmThreePoint): a tractor (its VH_Tractor) with a plow; Lower Implement and Get Implement Work through
//     the plugin's nodes; its Implement Controls raise the plow by themselves backing up and lower it going forward, and
//     turn the PTO on with it down.
//   trailers (S6, FarmTrailers + FarmThreePoint's tractor): the tractor with a Coupling Assist backs slowly to its
//     VH_FarmTrailer and hitches it by itself; pulls it round (the gap, the Guide's trailer angle); Uncouple Trailers; a
//     VH_TruckTractor hitches its VH_SemiTrailer by Couple Nearest Trailer (a fifth wheel) and pulls it round.
//   fields (S1, FarmFieldStates): a sown 20 m field with a Crop Field (a stage every 1.5 s) ripens; Harvest Area cuts
//     half of it (the grain); left, that half turns weedy; Mulch Area cuts it down; Get Field Progress / Main Stage.
//   tillage (S3, FarmTillage + FarmThreePoint's tractor): a tractor sows a plowed strip with VH_Seeder, its Implement
//     Supply runs out of seed (the strip past it not sown), Refill Implement (sown again); a second one fertilizes with
//     VH_Sprayer (fertility up behind it).
//   farm (the lot's scene: --farm-test farm; --scene farm for the frame rate): a saved level, a field with a strip of
//     soaked clay across the way; a tractor (S5's) with a plow (S3's) plows from the dry soil into it: there the draft is
//     heavier and the grip weaker, the tractor slips and sinks; Save Progress; the furrow wiped on purpose; Load Progress
//     (the level opened again) brings the furrow back.
#include "farm_test.h"

#include <math.h>
#include <stdio.h>
#include <stdlib.h> // ((lote 3 fazenda) calloc: the dashboard's widget tree)
#include <string.h>

#include "components.h"
#include "content.h"
#include "ecs.h"
#include "editor.h"
#include "ground_field.h"
#include "landscape.h"
#include "level.h"
#include "platform.h"
#include "platform_files.h"
#include "plugins.h"
#include "save_progress.h"
#include "vehicle.h"
#include "crops.h"
#include "calendar.h"
#include "city.h"
#include "vkctx.h"
#include "blueprint.h"   // (lote 3 fazenda: the dashboard's widget)
#include "plugin_api.h"
#include "render.h"
#include "water.h"
#include "ui_widget.h"
#include "widget_world.h"
#include "input_wheel.h" // (lote 5 fazenda)
#include "dirt.h"
#include <GLFW/glfw3.h> // (N31: the window sized around a 2560 x 1440 viewport)

#define LAND_NAME "FarmTestLand"
static void step(struct Editor* ed, double dt);
enum { M_THREEPOINT = 1, M_TRAILERS, M_FIELDS, M_TILLAGE, M_FARM, M_CROPS, M_SEASONS, M_CROPFIELDS, M_BULK, M_HARVEST, M_PARTS, M_WEAR, M_FUEL, M_WORKSHOP, M_CAB, M_ECONOMY, M_CONTRACTS, M_LAND, M_PLACEABLES, M_MACHINES, M_BALES, M_GEARBOX, M_DIRT, M_LIVESTOCK, M_WORKERS, M_SUBSOILER, M_ROUGH, M_DEFORM, M_CROPSHADOW, M_CROPFAR, M_CROPGUST, M_CROPSHOTS, M_CROPAWNS, M_CLODS, M_PUDDLES, M_LAY, M_CROPEDGE, M_REALISM, M_REALISM_SCENE };

static struct {
    int mode;
    bool fail, done;
    int frame;
    double t0;
    Entity tractor, plow;
    // threepoint
    bool lowered_by_node, auto_raised, lowered_again, pto_with;
    float depth_working, draft_working, lift_back;
    // trailers
    Entity trailer, truck, semi;
    float start_tr[2], start_semi[2];
    bool auto_coupled, semi_coupled, uncoupled;
    double coupled_at;
    float gap_max, semi_gap_max, angle_max, semi_angle_max, tr_dist, semi_dist;
    uint32_t uncouple_count;
    // fields
    Entity field;
    float ripe_share, harvested_share, grain, weedy_share, mulched_share;
    uint32_t harvest_cells, mulch_cells;
    char main_ripe[32];
    int fphase;
    // tillage
    Entity seeder, tractor2, sprayer;
    bool empty_seen, refilled;
    float x_empty, x_refill, sown_first, sown_after_empty, sown_after_refill, fert_behind, seed_left;
    float worked_ha;
    // farm
    int fstate;
    double fstate_t;
    uint32_t loads0, furrow_saved, furrow_wiped, furrow_back;
    float dry_slip, wet_slip, dry_sink, wet_sink, dry_kmh, wet_kmh, wet_draft, dry_draft;
    int dry_n, wet_n;
    // crops (N6)
    int cphase;
    uint32_t c_sprout, c_sprout_tall, c_grow_tall, c_ripe, c_ripe_tall, c_after_tall, c_tiles_near, c_tiles_far;
    uint64_t c_max;
    double c_gpu_ms, c_gpu_frames, c_cpu_ms;
    // seasons (N13)
    int sphase;
    uint32_t s_day_ran, s_season_sum, s_season_win, s_day_after_skip;
    float s_elev_sum, s_elev_win, s_temp_sum, s_temp_win, s_temp_night_sum, s_day_len_sum, s_day_len_win, s_sun_pitch, s_elev_now;
    double s_ms;
    // crop types and field weather (S2, S17)
    Entity plot[3], weather;
    int fphase2;
    double ft;
    uint32_t sown_corn, sown_canola, kind_cell, ripe_cells, ripe_total, mulched3, frost_kind;
    bool canola_season, corn_season, corn3_season;
    char st_sprout[16], st_grow[16], st_ripe[16];
    float m_dry0, m_wet, m_dried;
    bool can_wet, can_dry;
    // bulk cargo (N10)
    Entity tk[2];
    int bphase;
    double bt;
    float z_empty, z_full, poured, accepted, b_peak, b_level, b_com_x, b_cap, t1_before, t1_after, t2_got, t2_before, heap_kg, heap_r, heap_h, t2_left;
    double b_ms_max;
    // harvest (S4, S7)
    Entity hv, gtr, chute, fw;
    int hphase;
    double ht;
    float hv_area_wet, hv_grain, hv_area, hv_lost, hv_expect, tr_got, heap_got, silage_got, chute_left, hv_left, hv_start_x;
    uint32_t cut_cells, straw_cells, field_cells;
    // (lote 3 fazenda) parts, wear, fuel, workshop, cab (farm_parts_test.inc)
    int pphase;
    double pt, broken_at, detach_ms, attach_ms, veh_ms, ms_tick, widget_ms;
    Entity loose, spare, ws, pump, dash;
    float use_m, use_h, roll0, roll_off, roll_back, roll_flat, roll_mended, loose_z0, loose_z1, rpm_broken, rpm_mended;
    uint32_t off_count;
    bool spare_ok, spare_gone, wheel_on, engine_on_broken, mended_set, lift_set, lift_down, bought, installed, comp_shown, released, look_on_dash, pto, on_dry;
    char worst[32], report[512], rpm_text[32];
    float worst_hp, hp_tr_wheel, hp_engine, hp_gearbox;
    float d0, lph_idle, lph_full, kw_full, kw_def, rpm_dry, diesel_pumped, delivered, rpm_again;
    float z_before_lift, z_lifted, rise, money0, money1, comp_gap, eye_up, rpm_before, rpm_after;
    bool loose_body;
    float loose_speed;
    // (lote 4 fazenda) economy, contracts, land, placeables, machines, bales (farm_lot4_test.inc)
    Entity eco, sell, board, deliv, lplot, area, shop, baler, wrapper, piece0, border0, b1, b2, b4, bought_v;
    float left, price0, price1, price_winter, money2, money3, income, expenses, pay2, loan_left, z_bale1, z_top, z_under, wrapped_white;
    float red1, red2, wide, wide2, sold_for, border_g0, border_g1;
    double place_ms;
    int offers, shed, over, sale, stable, poor, count, machines, made, before_sale, after_sale;
    bool loan_ok, repay_ok, c_accepted, static_piece, removed, configured, gone, stacked, square_set;
    uint32_t borders, plowed_sale, plowed_owned, shed_pieces, shed_after, swath, swath_left, bales_round, bales_square;
    char job0[96], job1[96], job2[96], job3[96], why_over[48], why_sale[48], why_poor[48];
    // (lote 5 fazenda) gearbox, dirt, livestock, workers (farm_lot5_test.inc)
    int wheel_fails, gear_grind, gear_clutch, cows, lanes;
    bool stalled, stalled_launch, cow_inside, hired;
    float kmh_launch, mud_wet, dust_wet, mud_dry, dust_dry, mud_clean, dust_clean, cow_x0, cow_y0, cow_moved, milk, food_left, sold, milk_hungry, prod_hungry, progress, paid;
    double work_s;
    Entity washer, pen, cow0;
    uint32_t dirty_parts, plowed, wo_cells;
    // (farm: the deep soil) subsoiler, rough (farm_soil_test.inc)
    float ss_went, comp_before, comp_after, lift_cm, lift_out, ss_draft, pl_draft, ss_depth, pl_depth, ss_slip, pl_slip, rms_plow, rms_harrow, rms_road;
    int ss_n, n_plow, n_harrow, n_road;
    // (N16) ground_deform
    int deform_on, gd_n, gd_nv, gd_checked, gd_pairs;
    uint32_t deform_tris;
    float deform_step, gd_maxdiff, gd_maxh, gd_seam, gd_tile, gd_min[2];
    double deform_ms;
    bool gd_probed, gd_pipes;
    int gd_live, gd_near, gd_seg;
    float gd_base_ms, gd_spike, gd_wmin, gd_steady_ms, gd_steady95;
    double gd_first, gd_all_in, gd_upd, gd_job;
    // (farm: the vegetation) farm_veg_test.inc
    int vphase;
    double vt, cs_vsm_off, cs_vsm_on;
    float cs_luma_off, cs_luma_on;
    uint32_t cs_tiles, cf_tiles;
    int cs_rep;
    double cs_cost[3];
    double cf_main_off, cf_main_on, cf_shell_ms, cf_cpu;
    float cf_far_off, cf_far_on, cf_diff, cg_off[16], cg_on[16];
    int cg_n, cg_m, cg_k, cg_o2, cg_shot;
    float cg_off2[16];
} T;

#define CHECK(c, ...) do { if (!(c)) { printf("[RealEngine] FAIL: farm_test: " __VA_ARGS__); printf("\n"); T.fail = true; } } while (0)

static Entity actor(World* w, uint64_t extra, const char* name, float x, float y, float z) {
    Entity e = ecs_create(w, COMP_BIT(COMP_NAME) | COMP_BIT(COMP_TRANSFORM) | extra);
    if (!e) return e;
    snprintf(((CName*)ecs_get(w, e, COMP_NAME))->text, RE_NAME_MAX, "%s", name);
    CTransform* t = ecs_get(w, e, COMP_TRANSFORM);
    t->location[0] = x, t->location[1] = y, t->location[2] = z, t->flags = MOBILITY_STATIC;
    t->scale[0] = t->scale[1] = t->scale[2] = 1.0f;
    return e;
}
static void remove_files(void) {
    const char* ext[] = { ".rland", ".rlw", ".rgf" };
    char p[1200];
    for (int k = 0; k < 3; k++) snprintf(p, sizeof p, "%s/Landscapes/%s%s", content_root(), LAND_NAME, ext[k]), remove(p);
    for (int i = 0; i < 16; i++) snprintf(p, sizeof p, "%s/Landscapes/%s_%d.rmesh", content_root(), LAND_NAME, i), remove(p);
}
// the flat landscape, a sun and a sky
static bool world_make(Editor* ed) {
    World* w = &ed->world;
    remove_files();
    ecs_shutdown(w);
    ecs_init(w);
    ed->selected = ENTITY_NONE;
    Entity land = actor(w, COMP_BIT(COMP_LANDSCAPE), "Landscape", 0, 0, 0);
    CLandscape* lc = ecs_get(w, land, COMP_LANDSCAPE);
    snprintf(lc->name, sizeof lc->name, LAND_NAME);
    lc->size = 30000.0f, lc->res = 128, lc->chunks = 2, lc->height = 0.0f, lc->roughness = 0.0f, lc->seed = 11;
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
    return ground_field_stats()->fields == 1;
}
// a vehicle of a plugin's Content (its .rvehicle), standing at x, y
static Entity spawn(World* w, const char* vpath, float x, float y, float yaw, const char* name) {
    VehicleAsset* a = veh_load(vpath);
    if (!a) {
        printf("[RealEngine] farm_test: %s could not be read\n", vpath);
        return ENTITY_NONE;
    }
    return vehicle_spawn(w, a->hash, (float[3]){ x, y, veh_rest_height(a) + 20.0f }, yaw, name);
}
// a three-bottom plow on a three-point (the S3 plugin brings its own; this test only needs one)
static Entity plow(World* w, float x, float y) {
    VehicleAsset* a = veh_temp("VH_FarmTestPlow", VT_TRUCK);
    if (!a) return ENTITY_NONE;
    a->nparts = 0, a->kind = VK_TRUCK, a->mass = 700, a->drag = 0.2f, a->ngears = 0;
    a->extent[0] = 70, a->extent[1] = 90, a->extent[2] = 20, a->com[0] = a->com[1] = a->com[2] = 0;
    VehPart* h = veh_add_part(a, VP_HITCH, "Hitch", NULL, 80, 0, 0);
    if (h) h->p[0] = VH_THREE_POINT;
    for (int k = 0; k < 3; k++) {
        char n[16];
        snprintf(n, sizeof n, "Bottom_%d", k);
        VehPart* t = veh_add_part(a, VP_TOOL, n, n, -40, -40.0f + 40.0f * k, -60);
        if (t) t->p[0] = VTOOL_MOLDBOARD, t->p[1] = 40, t->p[2] = 25, t->p[3] = GF_OP_PLOW;
    }
    return vehicle_spawn(w, a->hash, (float[3]){ x, y, 60.0f }, 0.0f, "Plow");
}
static bool call(const char* fn, const RePluginValue* in, uint32_t nin, RePluginValue* out, uint32_t nout) {
    int f = plugin_fn_find(fn);
    if (f < 0) {
        printf("[RealEngine] FAIL: farm_test: the plugin's node %s is missing\n", fn);
        T.fail = true;
        return false;
    }
    return plugin_fn_call_v(f, in, nin, out, nout);
}
static void drive(World* w, Entity v, float throttle) {
    VehControls c = { 0 };
    c.throttle = throttle, c.brake = throttle == 0.0f ? 1.0f : 0.0f;
    vehicle_set_controls(w, v, &c);
}

// --- threepoint (S5) ---
static void tp_work(RePluginValue* out) { // Lowered, Lift, Draft, Depth, PTO On
    RePluginValue in[1];
    memset(in, 0, sizeof in), memset(out, 0, sizeof(RePluginValue) * 7);
    re_value_set_actor(&in[0], T.tractor);
    call("Get Implement Work", in, 1, out, 4);
    call("Get PTO State", in, 1, out + 4, 2);
}
static void tp_step(Editor* ed, double el) {
    World* w = &ed->world;
    RePluginValue wk[7];
    if (el < 1.0) return;
    if (!T.lowered_by_node) {
        RePluginValue in[1];
        memset(in, 0, sizeof in);
        re_value_set_actor(&in[0], T.tractor);
        call("Lower Implement", in, 1, NULL, 0);
        T.lowered_by_node = true;
    }
    if (el < 5.0) drive(w, T.tractor, 0.7f); // forward, plowing
    else if (el < 7.5) drive(w, T.tractor, -0.6f); // backing up: the controls raise it
    else drive(w, T.tractor, 0.6f); // forward again: lowered again
    tp_work(wk);
    if (el > 3.5 && el < 5.0) T.depth_working = fmaxf(T.depth_working, wk[3].v[0]), T.draft_working = fmaxf(T.draft_working, wk[2].v[0]), T.pto_with |= wk[4].v[0] != 0.0f;
    if (el > 6.5 && el < 7.5 && wk[1].v[0] > 0.9f) T.auto_raised = true;
    if (el > 9.5 && wk[0].v[0] != 0.0f) T.lowered_again = true;
    if (el > 10.0) T.done = true, T.lift_back = wk[1].v[0];
}
static bool tp_setup(Editor* ed) {
    World* w = &ed->world;
    T.tractor = spawn(w, "/Content/Plugins/FarmThreePoint/VH_Tractor.rvehicle", -4000.0f, 0.0f, 0.0f, "Tractor");
    T.plow = plow(w, -4400.0f, 0.0f);
    int ci = plugin_comp_find("Implement Controls");
    CHECK(T.tractor && T.plow && ci >= 0 && plugin_comp_add(w, T.tractor, ci), "the tractor, the plow and its Implement Controls");
    return !T.fail;
}
static bool tp_check(void) {
    printf("[RealEngine] farm_test threepoint: Lower Implement: depth %.1f cm, draft %.0f N, PTO with it %s; backing up raised it %s; forward lowered it again %s\n",
           T.depth_working, T.draft_working, T.pto_with ? "on" : "OFF", T.auto_raised ? "yes" : "NO", T.lowered_again ? "yes" : "NO");
    CHECK(T.depth_working > 15.0f && T.draft_working > 3000.0f, "the plow lowered by the node (depth %.1f, draft %.0f)", T.depth_working, T.draft_working);
    CHECK(T.pto_with, "the PTO with the implement down");
    CHECK(T.auto_raised && T.lowered_again, "the Implement Controls (raised backing up %d, lowered again %d)", T.auto_raised, T.lowered_again);
    return !T.fail;
}

// --- trailers (S6) ---
static float guide_angle(Entity tw) {
    RePluginValue in[1], out[4];
    memset(in, 0, sizeof in), memset(out, 0, sizeof out);
    re_value_set_actor(&in[0], tw);
    call("Get Coupling Guide", in, 1, out, 4);
    return out[3].v[0];
}
static void tr_step(Editor* ed, double el) {
    World* w = &ed->world;
    VehInfo ti, si, tri;
    if (!vehicle_info(w, T.tractor, &ti)) return;
    bool tr_ok = vehicle_info(w, T.trailer, &tri);
    if (!T.auto_coupled) { // backing up slowly: the assist hitches it
        drive(w, T.tractor, ti.speed_kmh < -2.5f ? 0.0f : -0.35f);
        if (tr_ok && tri.towed_by == T.tractor) T.auto_coupled = true, T.coupled_at = el;
        if (el > 12.0) T.done = true;
    } else if (el - T.coupled_at < 7.0) { // pulling it round
        VehControls c = { 0 };
        c.throttle = 0.6f, c.steer = el - T.coupled_at > 2.0 ? 0.6f : 0.0f;
        vehicle_set_controls(w, T.tractor, &c);
        if (tr_ok) T.gap_max = fmaxf(T.gap_max, tri.hitch_gap_cm);
        T.angle_max = fmaxf(T.angle_max, fabsf(guide_angle(T.tractor)));
    } else if (!T.uncoupled) {
        drive(w, T.tractor, 0.0f);
        if (tr_ok) T.tr_dist = hypotf(tri.pos[0] - T.start_tr[0], tri.pos[1] - T.start_tr[1]) * 0.01f;
        RePluginValue in[1], out[1];
        memset(in, 0, sizeof in), memset(out, 0, sizeof out);
        re_value_set_actor(&in[0], T.tractor);
        call("Uncouple Trailers", in, 1, out, 1);
        T.uncouple_count = (uint32_t)out[0].v[0];
        T.uncoupled = vehicle_info(w, T.trailer, &tri) && tri.towed_by == 0;
    }
    // the semi-trailer: hitched by the node at 1 s, pulled round
    if (el > 1.0 && !T.semi_coupled) {
        RePluginValue in[1], out[1];
        memset(in, 0, sizeof in), memset(out, 0, sizeof out);
        re_value_set_actor(&in[0], T.truck);
        call("Couple Nearest Trailer", in, 1, out, 1);
        T.semi_coupled = re_value_actor(&out[0]) == T.semi;
    }
    if (T.semi_coupled && el < 11.0) {
        VehControls c = { 0 };
        c.throttle = 0.5f, c.steer = el > 4.0 ? 0.35f : 0.0f;
        vehicle_set_controls(w, T.truck, &c);
        if (vehicle_info(w, T.semi, &si)) T.semi_gap_max = fmaxf(T.semi_gap_max, si.hitch_gap_cm);
        T.semi_angle_max = fmaxf(T.semi_angle_max, fabsf(guide_angle(T.truck)));
    } else if (T.semi_coupled) {
        drive(w, T.truck, 0.0f);
        if (vehicle_info(w, T.semi, &si) && T.semi_dist == 0.0f) T.semi_dist = hypotf(si.pos[0] - T.start_semi[0], si.pos[1] - T.start_semi[1]) * 0.01f;
    }
    if (T.uncoupled && el > 12.0) T.done = true;
}
static bool tr_setup(Editor* ed) {
    World* w = &ed->world;
    T.tractor = spawn(w, "/Content/Plugins/FarmThreePoint/VH_Tractor.rvehicle", -4000.0f, 0.0f, 0.0f, "Tractor");
    // the trailer's tongue 1.5 m behind the tractor's hitch
    T.start_tr[0] = -4000.0f - 230.0f - 260.0f - 150.0f, T.start_tr[1] = 0.0f;
    T.trailer = spawn(w, "/Content/Plugins/FarmTrailers/VH_FarmTrailer.rvehicle", T.start_tr[0], 0.0f, 0.0f, "FarmTrailer");
    T.truck = spawn(w, "/Content/Plugins/FarmTrailers/VH_TruckTractor.rvehicle", -4000.0f, 3000.0f, 0.0f, "TruckTractor");
    // (3.5 m back: its box's front, which rides over the fifth wheel once hitched, clear of the truck's until then)
    T.start_semi[0] = -4000.0f - 120.0f - 450.0f - 350.0f, T.start_semi[1] = 3000.0f;
    T.semi = spawn(w, "/Content/Plugins/FarmTrailers/VH_SemiTrailer.rvehicle", T.start_semi[0], 3000.0f, 0.0f, "SemiTrailer");
    int ci = plugin_comp_find("Coupling Assist");
    CHECK(T.tractor && T.trailer && T.truck && T.semi && ci >= 0 && plugin_comp_add(w, T.tractor, ci) && plugin_comp_add(w, T.truck, ci), "the vehicles and the Coupling Assists");
    if (T.fail) return false;
    RePluginValue v; // (the truck's: by the node only, within 4 m)
    memset(&v, 0, sizeof v);
    v.v[0] = 400.0f, plugin_comp_set(w, T.truck, "Coupling Assist", "Reach", &v);
    v.v[0] = 0.0f, plugin_comp_set(w, T.truck, "Coupling Assist", "Auto Couple", &v);
    return !T.fail;
}
static bool tr_check(void) {
    printf("[RealEngine] farm_test trailers: the assist hitched the trailer %s (at %.1f s); pulled round: %.1f m, gap %.2f cm at most, the guide's angle %.0f deg; Uncouple Trailers: %u, free %s\n",
           T.auto_coupled ? "yes" : "NO", T.coupled_at, T.tr_dist, T.gap_max, T.angle_max, T.uncouple_count, T.uncoupled ? "yes" : "NO");
    printf("[RealEngine] farm_test trailers: semi-trailer by Couple Nearest Trailer %s: %.1f m, gap %.2f cm at most, angle %.0f deg\n", T.semi_coupled ? "yes" : "NO",
           T.semi_dist, T.semi_gap_max, T.semi_angle_max);
    CHECK(T.auto_coupled, "the Coupling Assist did not hitch the trailer");
    CHECK(T.tr_dist > 8.0f && T.gap_max < 5.0f && T.angle_max > 10.0f, "the trailer pulled round (%.1f m, gap %.2f, angle %.0f)", T.tr_dist, T.gap_max, T.angle_max);
    CHECK(T.uncouple_count == 1 && T.uncoupled, "Uncouple Trailers (%u, free %d)", T.uncouple_count, T.uncoupled);
    CHECK(T.semi_coupled && T.semi_dist > 10.0f && T.semi_gap_max < 5.0f && T.semi_angle_max > 10.0f, "the semi-trailer (%d, %.1f m, gap %.2f, angle %.0f)", T.semi_coupled,
          T.semi_dist, T.semi_gap_max, T.semi_angle_max);
    return !T.fail;
}

// --- fields (S1) ---
static void fl_progress(float* out4) {
    RePluginValue in[1], out[4];
    memset(in, 0, sizeof in), memset(out, 0, sizeof out);
    re_value_set_actor(&in[0], T.field);
    call("Get Field Progress", in, 1, out, 4);
    for (int k = 0; k < 4; k++) out4[k] = out[k].v[0];
}
static void fl_area(const char* fn, float x0, float x1, float* o0, float* o1) {
    RePluginValue in[5], out[2];
    memset(in, 0, sizeof in), memset(out, 0, sizeof out);
    in[0].v[0] = (x0 + x1) * 0.5f, in[0].v[1] = 0.0f, in[1].v[0] = 1.0f, in[2].v[0] = 2000.0f, in[3].v[0] = x1 - x0, in[4].v[0] = 7.0f;
    call(fn, in, !strcmp(fn, "Harvest Area") ? 5 : 4, out, !strcmp(fn, "Harvest Area") ? 2 : 1);
    *o0 = out[0].v[0];
    if (o1) *o1 = out[1].v[0];
}
static void fl_step(Editor* ed, double el) {
    (void)ed;
    float p[4], c0, c1;
    if (T.fphase == 0 && el > 6.0) { // ripe by now: 3 stages x 1.5 s
        fl_progress(p);
        T.ripe_share = p[2];
        RePluginValue in[1], out[1];
        memset(in, 0, sizeof in), memset(out, 0, sizeof out);
        re_value_set_actor(&in[0], T.field);
        call("Get Field Main Stage", in, 1, out, 1);
        snprintf(T.main_ripe, sizeof T.main_ripe, "%s", re_value_string(&out[0]));
        fl_area("Harvest Area", -1000.0f, 0.0f, &c0, &c1); // (the west half)
        T.harvest_cells = (uint32_t)c0, T.grain = c1;
        fl_progress(p);
        T.harvested_share = p[3];
        T.fphase = 1;
    }
    if (T.fphase == 1 && el > 9.5) { // Weeds After 2 s: the harvested half weedy
        uint32_t total = 0, n = ground_field_count_stages((float[2]){ -990.0f, -990.0f }, (float[2]){ -10.0f, 990.0f }, GF_STAGE_WEEDY, GF_STAGE_WEEDY, &total);
        T.weedy_share = total ? (float)n / (float)total : 0.0f;
        fl_area("Mulch Area", -1000.0f, 0.0f, &c0, NULL);
        T.mulch_cells = (uint32_t)c0;
        n = ground_field_count_stages((float[2]){ -990.0f, -990.0f }, (float[2]){ -10.0f, 990.0f }, GF_STAGE_MULCHED, GF_STAGE_MULCHED, &total);
        T.mulched_share = total ? (float)n / (float)total : 0.0f;
        T.fphase = 2, T.done = true;
    }
}
static bool fl_setup(Editor* ed) {
    World* w = &ed->world;
    T.field = actor(w, 0, "Field_1", 0.0f, 0.0f, 0.0f);
    int ci = plugin_comp_find("Crop Field");
    uint32_t pc = ci >= 0 ? plugin_comp_add(w, T.field, ci) : 0;
    CHECK(T.field && pc, "the field and its Crop Field");
    if (T.fail) return false;
    RePluginValue v;
    memset(&v, 0, sizeof v);
    v.v[0] = 2000.0f, plugin_comp_set(w, T.field, "Crop Field", "Width", &v), plugin_comp_set(w, T.field, "Crop Field", "Length", &v);
    v.v[0] = 1.5f, plugin_comp_set(w, T.field, "Crop Field", "Stage Seconds", &v);
    v.v[0] = 2.0f, plugin_comp_set(w, T.field, "Crop Field", "Weeds After", &v);
    GroundBrush b = { GF_OP_PLOW, { 0.0f, 0.0f }, { 1.0f, 0.0f }, 2000.0f, 2000.0f, 1.0f, 25.0f }; // (plowed and sown, as a seeder would)
    ground_field_brush(&b);
    b.op = GF_OP_SEED;
    ground_field_brush(&b);
    return true;
}
static bool fl_check(void) {
    printf("[RealEngine] farm_test fields: ripe %.0f%% (main stage %s); Harvest Area: %u cells, %.0f kg, harvested %.0f%%; left 2 s: weedy %.0f%%; Mulch Area: %u cells, mulched %.0f%%\n",
           T.ripe_share * 100.0f, T.main_ripe, T.harvest_cells, T.grain, T.harvested_share * 100.0f, T.weedy_share * 100.0f, T.mulch_cells, T.mulched_share * 100.0f);
    CHECK(T.ripe_share > 0.95f && !strcmp(T.main_ripe, "Ripe"), "the crop ripened (%.2f, %s)", T.ripe_share, T.main_ripe);
    // (half of 20 x 20 m: 200 m2, 3200 cells of 25 cm; 7 t/ha: 140 kg)
    CHECK(T.harvest_cells > 3000 && T.grain > 120.0f && T.harvested_share > 0.45f && T.harvested_share < 0.55f, "Harvest Area (%u cells, %.0f kg, %.2f)", T.harvest_cells,
          T.grain, T.harvested_share);
    CHECK(T.weedy_share > 0.95f && T.mulch_cells > 3000 && T.mulched_share > 0.95f, "weeds and mulch (%.2f, %u, %.2f)", T.weedy_share, T.mulch_cells, T.mulched_share);
    return !T.fail;
}

// --- tillage (S3) ---
static float sown_share(float x0, float x1, float y) {
    uint32_t total = 0, n = ground_field_count_stages((float[2]){ fminf(x0, x1), y - 100.0f }, (float[2]){ fmaxf(x0, x1), y + 100.0f }, GF_STAGE_SEEDED, GF_STAGE_SEEDED, &total);
    return total ? (float)n / (float)total : 0.0f;
}
static void ti_supply(Entity e, float* out4) {
    RePluginValue in[1], out[4];
    memset(in, 0, sizeof in), memset(out, 0, sizeof out);
    re_value_set_actor(&in[0], e);
    call("Get Implement Supply", in, 1, out, 4);
    for (int k = 0; k < 4; k++) out4[k] = out[k].v[0];
}
static void ti_step(Editor* ed, double el) {
    World* w = &ed->world;
    VehInfo si;
    if (el > 0.5) vehicle_set_hitch_lift(w, T.tractor, 0.0f), vehicle_set_hitch_lift(w, T.tractor2, 0.0f);
    drive(w, T.tractor, el > 1.5 && el < 15.0 ? 0.6f : 0.0f);
    drive(w, T.tractor2, el > 1.5 && el < 8.0 ? 0.6f : 0.0f);
    float sup[4];
    ti_supply(T.seeder, sup);
    if (!T.empty_seen && sup[0] <= 0.0f && vehicle_info(w, T.seeder, &si)) T.empty_seen = true, T.x_empty = si.pos[0];
    if (T.empty_seen && !T.refilled && vehicle_info(w, T.seeder, &si) && si.pos[0] > T.x_empty + 600.0f) { // (6 m unsown, then refilled)
        RePluginValue in[3], out[1];
        memset(in, 0, sizeof in), memset(out, 0, sizeof out);
        re_value_set_actor(&in[0], T.seeder);
        plugin_value_string(&in[1], "Seed");
        in[2].v[0] = 100.0f;
        call("Refill Implement", in, 3, out, 1);
        T.refilled = true, T.x_refill = si.pos[0];
    }
    if (el > 15.5 && !T.done) {
        T.done = true;
        ti_supply(T.seeder, sup);
        T.seed_left = sup[0], T.worked_ha = sup[2];
        VehInfo e;
        float xe = vehicle_info(w, T.seeder, &e) ? e.pos[0] : T.x_refill + 600.0f;
        T.sown_first = sown_share(T.start_tr[0] + 200.0f, T.x_empty - 300.0f, 0.0f);
        T.sown_after_empty = sown_share(T.x_empty + 150.0f, T.x_empty + 450.0f, 0.0f);
        T.sown_after_refill = sown_share(T.x_refill + 300.0f, xe - 200.0f, 0.0f);
        GroundSample g;
        T.fert_behind = 0.0f;
        for (float x = T.start_semi[0] + 400.0f; x < T.start_semi[0] + 1200.0f; x += 25.0f)
            if (ground_field_sample(x, 3000.0f, &g)) T.fert_behind = fmaxf(T.fert_behind, g.fertility);
    }
}
static bool ti_setup(Editor* ed) {
    World* w = &ed->world;
    T.tractor = spawn(w, "/Content/Plugins/FarmThreePoint/VH_Tractor.rvehicle", -4000.0f, 0.0f, 0.0f, "Tractor");
    T.seeder = spawn(w, "/Content/Plugins/FarmTillage/VH_Seeder.rvehicle", -4400.0f, 0.0f, 0.0f, "Seeder");
    T.tractor2 = spawn(w, "/Content/Plugins/FarmThreePoint/VH_Tractor.rvehicle", -4000.0f, 3000.0f, 0.0f, "Tractor2");
    T.sprayer = spawn(w, "/Content/Plugins/FarmTillage/VH_Sprayer.rvehicle", -4400.0f, 3000.0f, 0.0f, "Sprayer");
    int ci = plugin_comp_find("Implement Supply");
    CHECK(T.tractor && T.seeder && T.tractor2 && T.sprayer && ci >= 0 && plugin_comp_add(w, T.seeder, ci) && plugin_comp_add(w, T.sprayer, ci), "the vehicles and their Implement Supply");
    if (T.fail) return false;
    RePluginValue v;
    memset(&v, 0, sizeof v);
    // the seeder: 0.6 kg of seed at 150 kg/ha over 3 m: 13 m of strip
    v.v[0] = 0.6f, plugin_comp_set(w, T.seeder, "Implement Supply", "Seed", &v);
    v.v[0] = 150.0f, plugin_comp_set(w, T.seeder, "Implement Supply", "Seed Rate", &v);
    // the sprayer: 100 l at 200 l/ha over 12 m
    v.v[0] = 100.0f, plugin_comp_set(w, T.sprayer, "Implement Supply", "Fertilizer", &v);
    v.v[0] = 200.0f, plugin_comp_set(w, T.sprayer, "Implement Supply", "Fertilizer Rate", &v);
    v.v[0] = 1200.0f, plugin_comp_set(w, T.sprayer, "Implement Supply", "Working Width", &v);
    v.v[0] = 0.0f, plugin_comp_set(w, T.sprayer, "Implement Supply", "Seed", &v);
    GroundBrush b = { GF_OP_PLOW, { 0.0f, 0.0f }, { 1.0f, 0.0f }, 400.0f, 12000.0f, 1.0f, 25.0f }; // (a plowed strip to sow)
    ground_field_brush(&b);
    T.start_tr[0] = -4400.0f, T.start_semi[0] = -4400.0f;
    return true;
}
static bool ti_check(void) {
    printf("[RealEngine] farm_test tillage: sown %.0f%% before the seed ran out (at %.0f m), %.0f%% past it, %.0f%% after Refill Implement; %.4f ha worked, %.0f kg left; fertility behind the sprayer %.2f\n",
           T.sown_first * 100.0f, (T.x_empty - T.start_tr[0]) * 0.01f, T.sown_after_empty * 100.0f, T.sown_after_refill * 100.0f, T.worked_ha, T.seed_left, T.fert_behind);
    CHECK(T.empty_seen && T.refilled, "the seed ran out (%d) and was refilled (%d)", T.empty_seen, T.refilled);
    CHECK(T.sown_first > 0.6f && T.sown_after_empty < 0.2f && T.sown_after_refill > 0.6f, "sown, then not, then again (%.2f, %.2f, %.2f)", T.sown_first, T.sown_after_empty,
          T.sown_after_refill);
    CHECK(T.worked_ha > 0.003f && T.fert_behind > GF_DEF_FERT / 255.0f + 0.05f, "the area worked %.4f ha, the sprayer's fertility %.2f", T.worked_ha, T.fert_behind);
    return !T.fail;
}

// --- farm (the scene: S5 + S3 on the soil, the save) ---
#define WET_X0 (-2600.0f)
#define WET_X1 (0.0f)
static uint32_t furrow(void) { // (the plowed cells along the tractor's way)
    uint32_t total = 0;
    return ground_field_count_stages((float[2]){ -5000.0f, -150.0f }, (float[2]){ 3000.0f, 150.0f }, GF_STAGE_PLOWED, GF_STAGE_PLOWED, &total);
}
static void fm_step(Editor* ed, double el) {
    World* w = &ed->world;
    VehInfo ti, pi;
    switch (T.fstate) {
    case 0: // plowing from the dry soil into the soaked clay
        if (el > 1.0) vehicle_set_hitch_lift(w, T.tractor, 0.0f);
        drive(w, T.tractor, el > 1.5 ? 0.8f : 0.0f);
        if (el > 3.0 && vehicle_info(w, T.tractor, &ti) && vehicle_info(w, T.plow, &pi)) {
            bool wet = ti.pos[0] - 110.0f > WET_X0 + 50.0f; // (the tractor's driven wheels in the clay)
            float *slip = wet ? &T.wet_slip : &T.dry_slip, *sink = wet ? &T.wet_sink : &T.dry_sink, *kmh = wet ? &T.wet_kmh : &T.dry_kmh;
            float* dr = wet ? &T.wet_draft : &T.dry_draft;
            int* n = wet ? &T.wet_n : &T.dry_n;
            *slip += ti.drive_slip, *sink = fmaxf(*sink, ti.sink_cm), *kmh += ti.speed_kmh, *dr += pi.draft_n, (*n)++;
        }
        if (el > 16.0) {
            drive(w, T.tractor, 0.0f);
            T.furrow_saved = furrow();
            CHECK(progress_save(w, "FarmTest", "Farm", 0), "Save Progress");
            T.fstate = 1, T.fstate_t = el;
        }
        break;
    case 1: // the file written; the furrow wiped on purpose
        if (el - T.fstate_t < 1.0) break;
        {
            GroundBrush b = { GF_OP_RESET, { -1000.0f, 0.0f }, { 1.0f, 0.0f }, 400.0f, 8000.0f, 1.0f, 0.0f };
            ground_field_brush(&b);
        }
        T.furrow_wiped = furrow();
        T.loads0 = progress_stats()->loads;
        CHECK(progress_load(w, "FarmTest"), "Load Progress");
        T.fstate = 2, T.fstate_t = el;
        break;
    case 2: // the level opened again: its field read from the .rgf, the save's furrow put back on it
        if (progress_stats()->loads == T.loads0 || el - T.fstate_t < 2.0) {
            if (el - T.fstate_t > 10.0) {
                CHECK(false, "the load did not end");
                T.done = true;
            }
            break;
        }
        T.furrow_back = furrow();
        T.done = true;
        break;
    }
}
// the scene: the field, the soaked strip, the tractor and its plow (the bench's --scene farm and this test)
static bool fm_scene(Editor* ed) {
    World* w = &ed->world;
    GroundBrush b = { GF_OP_SET_TYPE, { (WET_X0 + WET_X1) * 0.5f, 0.0f }, { 1.0f, 0.0f }, 1600.0f, WET_X1 - WET_X0, 1.0f, (float)GF_SOIL_CLAY };
    ground_field_brush(&b);
    b.op = GF_OP_WET;
    ground_field_brush(&b);
    // a ripe field beside the way (its rows), a harvested one, a sown one
    GroundBrush c = { GF_OP_PLOW, { 0.0f, 2500.0f }, { 1.0f, 0.0f }, 2000.0f, 8000.0f, 1.0f, 25.0f };
    ground_field_brush(&c);
    c.op = GF_OP_SEED, ground_field_brush(&c);
    c.op = GF_OP_SET_STAGE, c.value = GF_STAGE_RIPE, c.at[0] = 2000.0f, c.length = 4000.0f, ground_field_brush(&c);
    c.value = GF_STAGE_GROWING, c.at[0] = -2000.0f, ground_field_brush(&c);
    // (N6) a ripe wheat field (50 x 40 m) south of the way, in the camera's view: its stalks on the GPU
    GroundBrush wh = { GF_OP_PLOW, { 0.0f, -3500.0f }, { 1.0f, 0.0f }, 4000.0f, 5000.0f, 1.0f, 25.0f };
    ground_field_brush(&wh);
    wh.op = GF_OP_SEED, ground_field_brush(&wh);
    wh.op = GF_OP_SET_STAGE, wh.value = GF_STAGE_RIPE, ground_field_brush(&wh);
    T.tractor = spawn(w, "/Content/Plugins/FarmThreePoint/VH_Tractor.rvehicle", -4000.0f, 0.0f, 0.0f, "Tractor");
    VehicleAsset* pa = veh_load("/Content/Plugins/FarmTillage/VH_Plow.rvehicle"); // (its hitch on the raised three-point: 1 m up)
    T.plow = pa ? vehicle_spawn(w, pa->hash, (float[3]){ -4000.0f - 230.0f - 80.0f, 0.0f, 100.0f }, 0.0f, "Plow") : ENTITY_NONE;
    T.trailer = spawn(w, "/Content/Plugins/FarmTrailers/VH_FarmTrailer.rvehicle", -3000.0f, -2500.0f, 30.0f, "FarmTrailer");
    CVehicle* cv = T.plow ? ecs_get(w, T.plow, COMP_VEHICLE) : NULL;
    if (cv) snprintf(cv->couple_to, sizeof cv->couple_to, "Tractor"); // (hitched from the start: the level keeps it)
    CVehicle* tv = T.tractor ? ecs_get(w, T.tractor, COMP_VEHICLE) : NULL;
    if (tv) tv->start_engine = 1;
    CHECK(T.tractor && T.plow && T.trailer, "the farm's vehicles");
    ed->cam.pos[0] = -4200.0f, ed->cam.pos[1] = -900.0f, ed->cam.pos[2] = 350.0f; // ((N6) near the wheat: its stalks in the measure)
    ed->cam.yaw = 10.0f, ed->cam.pitch = -14.0f;
    return !T.fail;
}
static bool fm_setup(Editor* ed) {
    if (!fm_scene(ed)) return false;
    char dir[1100], lp[1200];
    snprintf(dir, sizeof dir, "%s/FarmTest", content_root());
    re_make_dirs(dir);
    snprintf(lp, sizeof lp, "%s/L_Farm.rlevel", dir);
    CHECK(editor_save_level(ed, lp, 0.0), "the level could not be saved in %s", lp);
    return !T.fail;
}
static bool fm_check(void) {
    float dn = T.dry_n ? (float)T.dry_n : 1.0f, wn = T.wet_n ? (float)T.wet_n : 1.0f;
    printf("[RealEngine] farm_test farm: dry loam: %.1f km/h, slip %.2f, sinkage %.1f cm, draft %.0f N; soaked clay: %.1f km/h, slip %.2f, sinkage %.1f cm, draft %.0f N\n",
           T.dry_kmh / dn, T.dry_slip / dn, T.dry_sink, T.dry_draft / dn, T.wet_kmh / wn, T.wet_slip / wn, T.wet_sink, T.wet_draft / wn);
    printf("[RealEngine] farm_test farm: the furrow %u cells when saved, %u wiped, %u after Load Progress\n", T.furrow_saved, T.furrow_wiped, T.furrow_back);
    CHECK(T.dry_n > 10 && T.wet_n > 10, "the plow reached the soaked strip (%d frames dry, %d wet)", T.dry_n, T.wet_n);
    CHECK(T.wet_slip / wn > T.dry_slip / dn + 0.1f && T.wet_sink > T.dry_sink + 1.0f && T.wet_kmh / wn < 0.8f * T.dry_kmh / dn,
          "in the soaked clay it slips and sinks (slip %.2f / %.2f, sinkage %.1f / %.1f, %.1f / %.1f km/h)", T.wet_slip / wn, T.dry_slip / dn, T.wet_sink, T.dry_sink,
          T.wet_kmh / wn, T.dry_kmh / dn);
    CHECK(T.furrow_saved > 200 && T.furrow_wiped < T.furrow_saved / 10 && T.furrow_back > T.furrow_saved * 9 / 10, "the furrow came back with the save (%u, %u, %u)",
          T.furrow_saved, T.furrow_wiped, T.furrow_back);
    return !T.fail;
}
static bool fp_farm_workshop(Editor* ed); // (lote 3 fazenda: farm_parts_test.inc)
static void gd_make_deformable(Editor* ed); // (farm_soil_test.inc)
bool farm_test_scene(Editor* ed) {
    memset(&T, 0, sizeof T);
    if (!world_make(ed)) return false;
    // (N16) the farm's worked fields get their fine blocks around the camera (their cost measured against
    // REALENGINE_FARM_NO_DEFORM=1: none, the soil a normal map as before; =2: the whole landscape Deformable)
    const char* nd = getenv("REALENGINE_FARM_NO_DEFORM");
    if (nd && nd[0] == '1') landscape_fine_enable(false), printf("[RealEngine] farm scene: no fine blocks (REALENGINE_FARM_NO_DEFORM)\n");
    else if (nd && nd[0] == '2') {
        gd_make_deformable(ed);
        printf("[RealEngine] farm scene: Deformable landscape (its grid %.1f cm, %u triangles, made in %.0f ms)\n", T.deform_step, T.deform_tris, T.deform_ms);
    }
    if (!fm_scene(ed)) return false;
    { // (farm: the deep soil) the big 4WD tractor with the subsoiler hitched, beside the plow's (its hitch on the raised three-point)
        World* w = &ed->world;
        Entity big = spawn(w, "/Content/Plugins/FarmThreePoint/VH_Tractor4WD.rvehicle", -4000.0f, 1200.0f, 0.0f, "Tractor4WD");
        VehicleAsset* sa = veh_load("/Content/Plugins/FarmTillage/VH_Subsoiler.rvehicle");
        Entity ss = sa ? vehicle_spawn(w, sa->hash, (float[3]){ -4000.0f - 230.0f - 80.0f, 1200.0f, 100.0f }, 0.0f, "Subsoiler") : ENTITY_NONE;
        CVehicle* cv = ss ? ecs_get(w, ss, COMP_VEHICLE) : NULL;
        if (cv) snprintf(cv->couple_to, sizeof cv->couple_to, "Tractor4WD");
        CHECK(big && ss, "the 4WD tractor and the subsoiler");
    }
    return !T.fail && fp_farm_workshop(ed);
}

// --- crops (N6): a 40 x 40 m field sprouts, grows, ripens before the camera; half of it harvested: its tall stalks go ---
static void cr_stage(float y0, float y1, int stage) {
    GroundBrush b = { GF_OP_SET_STAGE, { 2000.0f, (y0 + y1) * 0.5f }, { 1.0f, 0.0f }, y1 - y0, 4000.0f, 1.0f, (float)stage };
    ground_field_brush(&b);
}
static bool cr_setup(Editor* ed) {
    GroundBrush b = { GF_OP_PLOW, { 2000.0f, 0.0f }, { 1.0f, 0.0f }, 4000.0f, 4000.0f, 1.0f, 25.0f };
    ground_field_brush(&b);
    b.op = GF_OP_SEED, ground_field_brush(&b);
    cr_stage(-2000.0f, 2000.0f, GF_STAGE_SPROUTED);
    ed->cam.pos[0] = -300.0f, ed->cam.pos[1] = 0.0f, ed->cam.pos[2] = 220.0f;
    ed->cam.yaw = 0.0f, ed->cam.pitch = -12.0f;
    crops_count(true);
    return true;
}
static void cr_step(Editor* ed, double el) {
    (void)ed;
    const CropStats* s = crops_stats();
    switch (T.cphase) {
    case 0: if (el > 1.5) T.c_sprout = s->counted, T.c_sprout_tall = s->counted_tall, cr_stage(-2000.0f, 2000.0f, GF_STAGE_GROWING), T.cphase = 1; break;
    case 1: if (el > 3.0) T.c_grow_tall = s->counted_tall, cr_stage(-2000.0f, 2000.0f, GF_STAGE_RIPE), T.cphase = 2; break;
    case 2: // ripe: its numbers, then its GPU time over 3 s (the count off: as drawn in a game)
        if (el > 4.5) {
            T.c_ripe = s->counted, T.c_ripe_tall = s->counted_tall, T.c_max = s->stalks_max;
            T.c_tiles_near = s->tiles_near, T.c_tiles_far = s->tiles_far;
            crops_count(false);
            vkctx_pass_timing(true), vkctx_pass_stats_reset();
            T.cphase = 3;
        }
        break;
    case 3:
        if (el > 7.5) {
            const GpuPassStat* ps;
            uint32_t n = vkctx_pass_stats(&ps, NULL);
            for (uint32_t i = 0; i < n; i++)
                if (!strcmp(ps[i].name, "Cultivos (N6)")) T.c_gpu_ms = ps[i].frames ? ps[i].ms / ps[i].frames : 0.0, T.c_gpu_frames = ps[i].frames;
            T.c_cpu_ms = s->cpu_ms;
            vkctx_pass_timing(false);
            crops_count(true);
            cr_stage(-2000.0f, 0.0f, GF_STAGE_HARVESTED); // (the right half, y < 0: harvested, stubble)
            T.cphase = 4;
        }
        break;
    case 4: if (el > 9.0) T.c_after_tall = s->counted_tall, T.cphase = 5, T.done = true, crops_count(false); break;
    default: break;
    }
}
static void cr_check(void) {
    printf("[RealEngine] farm_test crops: sprouted %u stalks (%u tall), growing %u tall, ripe %u (%u tall), after half harvested %u tall; tiles %u near + %u far (%llu stalks at most); GPU %.3f ms a frame (%.0f frames), CPU %.3f ms\n",
           T.c_sprout, T.c_sprout_tall, T.c_grow_tall, T.c_ripe, T.c_ripe_tall, T.c_after_tall, T.c_tiles_near, T.c_tiles_far, (unsigned long long)T.c_max,
           T.c_gpu_ms, T.c_gpu_frames, T.c_cpu_ms);
    CHECK(T.c_sprout > 50000 && T.c_sprout_tall == 0, "the sprouted field stands low (%u stalks, %u tall)", T.c_sprout, T.c_sprout_tall);
    CHECK(T.c_grow_tall > T.c_sprout / 2, "growing, it did not grow tall (%u of %u)", T.c_grow_tall, T.c_sprout);
    CHECK(T.c_ripe_tall > 50000, "ripe, its stalks are not standing (%u tall)", T.c_ripe_tall);
    CHECK(T.c_after_tall < T.c_ripe_tall * 7 / 10 && T.c_after_tall > T.c_ripe_tall / 5, "the harvested half still stands (%u of %u tall)", T.c_after_tall, T.c_ripe_tall);
    CHECK(T.c_gpu_frames > 30 && T.c_gpu_ms < 1.5, "the crops' GPU time is out of its budget (%.3f ms, 1.5 allowed)", T.c_gpu_ms);
    CHECK(T.c_cpu_ms < 0.3, "the crops' CPU time is out of its budget (%.3f ms)", T.c_cpu_ms);
}

// --- seasons (N13): a day every 6 s of play (3 days a season); the days run, a skip into summer and one into winter ---
static Entity sun_of(World* w) {
    for (uint32_t ai = 0; ai < w->archetype_count; ai++) {
        EcsArchetype* ar = &w->archetypes[ai];
        if (!(ar->mask & COMP_BIT(COMP_LIGHT)) || !ar->count) continue;
        const CLight* l = ecs_arch_column(ar, COMP_LIGHT);
        for (uint32_t r = 0; r < ar->count; r++)
            if (l[r].type == LIGHT_DIRECTIONAL) return ecs_arch_entities(ar)[r];
    }
    return ENTITY_NONE;
}
static void se_step(Editor* ed, double el) {
    World* w = &ed->world;
    const CalendarState* c = calendar_state();
    switch (T.sphase) {
    case 0:
        calendar_set(0, 3, 6.0f), city_set_time(6.0f, 86400.0f / 6.0f), calendar_set_drive_sun(true);
        T.sphase = 1;
        break;
    case 1: // 13 s of play: two midnights
        if (el > 13.5) {
            T.s_day_ran = c->day, T.s_ms = c->ms;
            city_set_time(c->hour, 1.0f); // (the clock nearly still: the readings below at their hours)
            calendar_skip(24.0f * 3.0f + (12.0f - c->hour)); // (into summer, at noon)
            T.sphase = 2, T.s_day_after_skip = c->day;
        }
        break;
    case 2: { // summer noon: the sun high; the afternoon warm; the long day
        T.s_season_sum = c->season, T.s_elev_sum = c->sun_elevation, T.s_day_len_sum = c->daylight_hours;
        CTransform* st = ecs_get(w, sun_of(w), COMP_TRANSFORM);
        T.s_sun_pitch = st ? st->rotation[0] : 0.0f, T.s_elev_now = c->sun_elevation;
        T.s_temp_sum = calendar_temperature_at(c->days, 15.0f), T.s_temp_night_sum = calendar_temperature_at(c->days, 4.0f);
        calendar_skip(24.0f * 6.0f); // (into winter, at noon)
        T.sphase = 3;
        break;
    }
    case 3:
        T.s_season_win = c->season, T.s_elev_win = c->sun_elevation, T.s_day_len_win = c->daylight_hours;
        T.s_temp_win = calendar_temperature_at(c->days, 15.0f);
        T.sphase = 4, T.done = true;
        break;
    default: break;
    }
}
static void se_check(void) {
    printf("[RealEngine] farm_test seasons: %u days ran in 13 s (a day every 6 s); summer (season %u): noon sun %.1f deg, %.1f h of day, %.1f C at 15h, %.1f C at 4h; "
           "winter (season %u): noon sun %.1f deg, %.1f h of day, %.1f C; the sun light's pitch %.1f; update %.4f ms\n",
           T.s_day_ran, T.s_season_sum, T.s_elev_sum, T.s_day_len_sum, T.s_temp_sum, T.s_temp_night_sum, T.s_season_win, T.s_elev_win, T.s_day_len_win, T.s_temp_win,
           T.s_sun_pitch, T.s_ms);
    CHECK(T.s_day_ran == 2, "the days did not run with the clock (%u in 13 s, 2 wanted)", T.s_day_ran);
    CHECK(T.s_season_sum == SEASON_SUMMER && T.s_season_win == SEASON_WINTER, "the skips did not reach summer and winter (%u, %u)", T.s_season_sum, T.s_season_win);
    CHECK(T.s_elev_sum > T.s_elev_win + 25.0f && T.s_day_len_sum > T.s_day_len_win + 3.0f, "the summer's sun is not higher and its day longer (%.1f / %.1f deg, %.1f / %.1f h)",
          T.s_elev_sum, T.s_elev_win, T.s_day_len_sum, T.s_day_len_win);
    CHECK(T.s_temp_sum > T.s_temp_win + 12.0f && T.s_temp_sum > T.s_temp_night_sum + 6.0f, "the temperatures (summer %.1f, winter %.1f, a summer night %.1f)", T.s_temp_sum, T.s_temp_win, T.s_temp_night_sum);
    CHECK(fabsf(T.s_sun_pitch + T.s_elev_now) < 0.5f, "Drive Sun did not move the level's sun (pitch %.1f, the sun %.1f deg up)", T.s_sun_pitch, T.s_elev_now);
    CHECK(T.s_ms < 0.05, "the calendar's update costs %.4f ms", T.s_ms);
}

// --- crop types and field weather (S2, S17): 10 days a season; corn sown in spring grows by the days to ripe; canola
// refused in summer; rain wets a plot (no harvest), the sun dries it; a winter frost kills corn sown late ---
static Entity cf_plot(World* w, const char* name, float x, float y) {
    Entity e = actor(w, 0, name, x, y, 0.0f);
    int ci = plugin_comp_find("Crop Plot");
    CHECK(e && ci >= 0 && plugin_comp_add(w, e, ci), "the plot %s and its Crop Plot", name);
    RePluginValue v;
    memset(&v, 0, sizeof v);
    v.v[0] = 2000.0f, plugin_comp_set(w, e, "Crop Plot", "Width", &v), plugin_comp_set(w, e, "Crop Plot", "Length", &v);
    GroundBrush b = { GF_OP_PLOW, { x, y }, { 1.0f, 0.0f }, 2000.0f, 2000.0f, 1.0f, 25.0f };
    ground_field_brush(&b);
    return e;
}
static bool cf_setup(Editor* ed) {
    World* w = &ed->world;
    T.plot[0] = cf_plot(w, "Plot_Corn", 2000.0f, 0.0f);
    T.plot[1] = cf_plot(w, "Plot_Canola", 2000.0f, 3000.0f);
    T.plot[2] = cf_plot(w, "Plot_LateCorn", 2000.0f, -3000.0f);
    T.weather = actor(w, 0, "Farm Weather", 0.0f, 0.0f, 0.0f);
    int ci = plugin_comp_find("Field Weather");
    CHECK(T.weather && ci >= 0 && plugin_comp_add(w, T.weather, ci), "the Field Weather");
    RePluginValue v;
    memset(&v, 0, sizeof v);
    v.v[0] = 0.0f, plugin_comp_set(w, T.weather, "Field Weather", "Rain Chance", &v); // (no rain of its own: Set Rain's only)
    ed->cam.pos[0] = -300.0f, ed->cam.pos[1] = 0.0f, ed->cam.pos[2] = 260.0f, ed->cam.yaw = 0.0f, ed->cam.pitch = -12.0f;
    return !T.fail;
}
static bool cf_sow(Entity p, const char* crop, uint32_t* cells) {
    RePluginValue in[2], out[2];
    memset(in, 0, sizeof in), memset(out, 0, sizeof out);
    re_value_set_actor(&in[0], p);
    plugin_value_string(&in[1], crop);
    call("Sow Crop", in, 2, out, 2);
    *cells = (uint32_t)out[0].v[0];
    return out[1].v[0] != 0.0f;
}
static void cf_stage(Entity p, char* out) {
    RePluginValue in[1], o[4];
    memset(in, 0, sizeof in), memset(o, 0, sizeof o);
    re_value_set_actor(&in[0], p);
    call("Get Crop Plot", in, 1, o, 4);
    snprintf(out, 16, "%s", re_value_string(&o[2]));
}
static bool cf_can(Entity p, float* m) {
    RePluginValue in[1], o[2];
    memset(in, 0, sizeof in), memset(o, 0, sizeof o);
    re_value_set_actor(&in[0], p);
    call("Can Harvest", in, 1, o, 2);
    *m = o[1].v[0];
    return o[0].v[0] != 0.0f;
}
static void cf_rain(bool on, float hours) {
    RePluginValue in[2], o[1];
    memset(in, 0, sizeof in);
    in[0].v[0] = on ? 1.0f : 0.0f, in[1].v[0] = hours;
    call("Set Rain", in, 2, o, 0);
}
static void cf_step(Editor* ed, double el) {
    (void)ed;
    switch (T.fphase2) {
    case 0: // spring, day 0: corn sown (in season), its kind in the cells
        calendar_set(0, 20, 8.0f), city_set_time(8.0f, 1.0f);
        T.corn_season = cf_sow(T.plot[0], "Corn", &T.sown_corn);
        { GroundSample s; if (ground_field_sample(2000.0f, 0.0f, &s)) T.kind_cell = s.kind; }
        T.fphase2 = 1, T.ft = el;
        break;
    case 1: // day 5: the corn 5 days old: sprouted
        if (el - T.ft < 0.5) break;
        calendar_set(5, 0, 8.0f);
        T.fphase2 = 2, T.ft = el;
        break;
    case 2: // 20 days on (summer, day 25): growing; canola refused (its seasons: spring, autumn)
        if (el - T.ft < 0.6) break;
        cf_stage(T.plot[0], T.st_sprout);
        calendar_skip(24.0f * 20.0f);
        T.canola_season = cf_sow(T.plot[1], "Canola", &T.sown_canola);
        T.fphase2 = 3, T.ft = el;
        break;
    case 3:
        if (el - T.ft < 0.6) break;
        cf_stage(T.plot[0], T.st_grow);
        calendar_skip(24.0f * 12.0f); // (day 37, still summer: 37 days, ripe)
        T.fphase2 = 4, T.ft = el;
        break;
    case 4: {
        if (el - T.ft < 0.6) break;
        cf_stage(T.plot[0], T.st_ripe);
        float mn[2] = { 1000.0f, -1000.0f }, mx[2] = { 3000.0f, 1000.0f };
        T.ripe_cells = ground_field_count_stage(mn, mx, GF_STAGE_RIPE, &T.ripe_total);
        // the field weather: dry first (two days of sun), then rain
        calendar_skip(48.0f);
        T.fphase2 = 5, T.ft = el;
        break;
    }
    case 5:
        if (el - T.ft < 0.4) break;
        cf_can(T.plot[0], &T.m_dry0);
        cf_rain(true, 10.0f);
        calendar_skip(4.0f); // (4 hours of rain)
        T.fphase2 = 6, T.ft = el;
        break;
    case 6:
        if (el - T.ft < 0.4) break;
        T.can_wet = cf_can(T.plot[0], &T.m_wet);
        cf_rain(false, 0.0f);
        calendar_skip(36.0f); // (a day and a half of sun)
        T.fphase2 = 7, T.ft = el;
        break;
    case 7:
        if (el - T.ft < 0.4) break;
        T.can_dry = cf_can(T.plot[0], &T.m_dried);
        // the frost: late corn (summer's last day, noon), grown into the winter, then a late winter's dawn
        calendar_set(39, 0, 12.0f);
        T.corn3_season = cf_sow(T.plot[2], "Corn", &T.frost_kind);
        T.fphase2 = 8, T.ft = el;
        break;
    case 8:
        if (el - T.ft < 0.6) break;
        calendar_skip(24.0f * 27.0f); // (day 66, noon: above 0; 27 days old: growing)
        T.fphase2 = 81, T.ft = el;
        break;
    case 81:
        if (el - T.ft < 0.6) break;
        calendar_skip(16.0f); // (day 67, 4 AM: frost)
        T.fphase2 = 9, T.ft = el;
        break;
    case 9:
        if (el - T.ft < 0.6) break;
        {
            float mn[2] = { 1000.0f, -4000.0f }, mx[2] = { 3000.0f, -2000.0f };
            uint32_t total = 0;
            T.mulched3 = ground_field_count_stages(mn, mx, GF_STAGE_MULCHED, GF_STAGE_MULCHED, &total);
        }
        T.fphase2 = 10, T.done = true;
        break;
    default: break;
    }
}
static void cf_check(void) {
    const CalendarState* c = calendar_state();
    printf("[RealEngine] farm_test cropfields: corn sown %u cells (in season %d, kind %u); canola in summer %d (%u cells); corn %s, %s, %s; ripe %u of %u cells; "
           "moisture dry %.2f, after rain %.2f (can harvest %d), dried %.2f (can harvest %d); late corn %u cells, after the frost (%.1f C) %u mulched\n",
           T.sown_corn, T.corn_season, T.kind_cell, T.canola_season, T.sown_canola, T.st_sprout, T.st_grow, T.st_ripe, T.ripe_cells, T.ripe_total,
           T.m_dry0, T.m_wet, T.can_wet, T.m_dried, T.can_dry, T.frost_kind, c->temperature, T.mulched3);
    CHECK(T.corn_season && T.sown_corn > 5000 && T.kind_cell == 2, "corn was not sown in spring with its kind (%d, %u cells, kind %u)", T.corn_season, T.sown_corn, T.kind_cell);
    CHECK(!T.canola_season && T.sown_canola == 0, "canola was sown in summer (out of its window)");
    CHECK(!strcmp(T.st_sprout, "Sprouted") && !strcmp(T.st_grow, "Growing") && !strcmp(T.st_ripe, "Ripe"), "the corn did not grow by the days (%s, %s, %s)", T.st_sprout, T.st_grow, T.st_ripe);
    CHECK(T.ripe_total > 0 && T.ripe_cells > T.ripe_total * 8 / 10, "the ripe corn's cells (%u of %u)", T.ripe_cells, T.ripe_total);
    CHECK(T.m_wet > T.m_dry0 + 0.15f && !T.can_wet, "the rain did not wet the plot and stop the harvest (%.2f -> %.2f, can %d)", T.m_dry0, T.m_wet, T.can_wet);
    CHECK(T.m_dried < T.m_wet - 0.1f && T.can_dry, "the sun did not dry it for the harvest (%.2f, can %d)", T.m_dried, T.can_dry);
    CHECK(T.corn3_season && T.frost_kind > 5000 && T.mulched3 > T.frost_kind * 8 / 10, "the frost did not kill the late corn (%u of %u mulched)", T.mulched3, T.frost_kind);
}

// --- bulk cargo (N10): two trucks with a bin; grain poured at the front of the first heaps and slides; its weight sinks
// it; its outlet over the second's bin moves grain into it; the second unloads onto the ground: a heap of its volume ---
static Entity bk_truck(World* w, const char* name, float x) {
    char an[32];
    snprintf(an, sizeof an, "VH_Bulk_%s", name);
    VehicleAsset* a = veh_temp(an, VT_TRUCK);
    if (!a) return ENTITY_NONE;
    VehPart* b = veh_add_part(a, VP_BIN, "Bin", NULL, -60.0f, 0.0f, 60.0f);
    if (b) b->p[0] = 300, b->p[1] = 200, b->p[2] = 100, b->p[3] = -1, b->p[4] = 0, b->p[5] = 400, b->p[6] = 90, b->p[7] = 400; // (its outlet out to the left: a pipe)
    if (b && x != 0.0f) b->p[5] = -400; // (the second's out to its right: nothing under it)
    return vehicle_spawn(w, a->hash, (float[3]){ 0.0f, x, veh_rest_height(a) + 10.0f }, 0.0f, name);
}
static bool bk_setup(Editor* ed) {
    World* w = &ed->world;
    T.tk[0] = bk_truck(w, "Truck_A", 0.0f);
    T.tk[1] = bk_truck(w, "Truck_B", 400.0f); // (beside the first, to its left)
    CHECK(T.tk[0] && T.tk[1], "the two trucks with their bins");
    ed->cam.pos[0] = -300.0f, ed->cam.pos[1] = -900.0f, ed->cam.pos[2] = 450.0f, ed->cam.yaw = 70.0f, ed->cam.pitch = -22.0f;
    return !T.fail;
}
static float bk_z(World* w, Entity e) {
    const CTransform* t = ecs_get(w, e, COMP_TRANSFORM);
    return t ? t->location[2] : 0.0f;
}
static void bk_step(Editor* ed, double el) {
    World* w = &ed->world;
    VehBinInfo bi;
    const VehBinStats* st = vehicle_bin_stats();
    if (st->ms > T.b_ms_max && el > 1.0) T.b_ms_max = st->ms;
    switch (T.bphase) {
    case 0: if (el > 3.5) T.z_empty = bk_z(w, T.tk[0]), T.bphase = 1, T.bt = el; break; // (settled empty)
    case 1: { // 4000 kg poured over 2 s at the bin's front (+x)
        const CTransform* t = ecs_get(w, T.tk[0], COMP_TRANSFORM);
        float at[3] = { t->location[0] + 60.0f, t->location[1], t->location[2] + 250.0f };
        float kg = fminf(4000.0f / 120.0f, 4000.0f - T.poured);
        T.poured += kg, T.accepted += vehicle_bin_add(w, T.tk[0], CARGO_GRAIN, kg, at);
        if (T.poured >= 4000.0f - 1.0f) T.bphase = 2, T.bt = el;
        break;
    }
    case 2:
        if (el - T.bt > 3.0) { // settled: the heap, its center, the sink
            vehicle_bin_info(w, T.tk[0], &bi);
            T.b_peak = bi.peak_cm, T.b_level = bi.level_cm, T.b_com_x = bi.com[0], T.b_cap = bi.capacity_kg;
            T.z_full = bk_z(w, T.tk[0]);
            T.t1_before = bi.kg;
            vehicle_bin_info(w, T.tk[1], &bi);
            T.t2_before = bi.kg;
            vehicle_bin_unload(w, T.tk[0], true, 400.0f); // (its outlet over the second's bin)
            T.bphase = 3, T.bt = el;
        }
        break;
    case 3:
        if (el - T.bt > 3.0) {
            vehicle_bin_unload(w, T.tk[0], false, 0.0f);
            vehicle_bin_info(w, T.tk[0], &bi), T.t1_after = bi.kg;
            vehicle_bin_info(w, T.tk[1], &bi), T.t2_got = bi.kg - T.t2_before;
            vehicle_bin_unload(w, T.tk[1], true, 600.0f); // (nothing under its outlet: the ground)
            T.bphase = 4, T.bt = el;
        }
        break;
    case 4:
        if (el - T.bt > 4.0) {
            vehicle_bin_info(w, T.tk[1], &bi), T.t2_left = bi.kg;
            VehHeap hp[8];
            uint32_t n = vehicle_heaps(hp, 8);
            for (uint32_t i = 0; i < n; i++)
                if (hp[i].kg > T.heap_kg) T.heap_kg = hp[i].kg, T.heap_r = hp[i].radius_cm, T.heap_h = hp[i].height_cm;
            T.bphase = 5, T.done = true;
        }
        break;
    default: break;
    }
}
static void bk_check(void) {
    printf("[RealEngine] farm_test bulk: %.0f kg poured, %.0f taken (capacity %.0f); level %.1f cm, peak %.1f cm, its center %.1f cm from the bin's middle; the truck sank %.1f cm; "
           "%.0f kg moved by the outlet into the second (%.0f -> %.0f left); the second unloaded onto the ground: a heap of %.0f kg, %.0f cm wide, %.0f cm high (%.0f left); bins %.3f ms at most\n",
           T.poured, T.accepted, T.b_cap, T.b_level, T.b_peak, T.b_com_x + 60.0f, T.z_empty - T.z_full, T.t2_got, T.t1_before, T.t1_after, T.heap_kg, 2.0f * T.heap_r, T.heap_h, T.t2_left, T.b_ms_max);
    CHECK(T.accepted > 3900.0f && T.accepted <= 4000.5f, "the bin did not take the 4000 kg (%.0f)", T.accepted);
    CHECK(T.b_peak > T.b_level + 5.0f && T.b_com_x + 60.0f > 10.0f, "poured at the front, no heap there (peak %.1f, level %.1f, center %+.1f cm)", T.b_peak, T.b_level, T.b_com_x + 60.0f);
    float slope_max = tanf(28.0f * 3.14159265f / 180.0f) * 300.0f; // (from the peak to the farthest cell: never steeper than its repose)
    CHECK(T.b_peak - T.b_level < slope_max, "steeper than its angle of repose (peak %.1f over level %.1f)", T.b_peak, T.b_level);
    CHECK(T.z_empty - T.z_full > 1.0f, "4 t of grain did not weigh on the truck (it sank %.1f cm)", T.z_empty - T.z_full);
    CHECK(T.t2_got > 900.0f && fabsf((T.t1_before - T.t1_after) - T.t2_got) < 50.0f, "the outlet did not move the grain into the second bin (%.0f got, %.0f out)", T.t2_got, T.t1_before - T.t1_after);
    float vol = T.heap_kg / 780.0f, cone = 3.14159265f / 3.0f * (T.heap_r / 100.0f) * (T.heap_r / 100.0f) * (T.heap_h / 100.0f);
    CHECK(T.heap_kg > T.t2_got * 0.9f && T.t2_left < 50.0f && fabsf(cone - vol) < vol * 0.05f, "the heap on the ground (%.0f kg, %.2f m3 as a cone, %.2f m3 of grain; %.0f left)", T.heap_kg, cone, vol, T.t2_left);
    CHECK(T.b_ms_max < 0.2, "the bins cost %.3f ms", T.b_ms_max);
}

// --- harvest (S4, S7): a ripe 40 x 20 m field; rain wets it (the header cuts nothing); dried, the harvester crosses it
// (its tank by the yield, the straw behind); its pipe into a grain trailer beside it; the trailer dumps it on the ground
// (a heap); a silo's chute fills the trailer with silage ---
static void hv_get(float out[4]) {
    RePluginValue in[1], o[4];
    memset(in, 0, sizeof in), memset(o, 0, sizeof o);
    re_value_set_actor(&in[0], T.hv);
    call("Get Harvester", in, 1, o, 4);
    for (int k = 0; k < 4; k++) out[k] = o[k].v[0];
}
static void hv_call2(const char* fn, Entity a, float b) {
    RePluginValue in[2], o[1];
    memset(in, 0, sizeof in);
    re_value_set_actor(&in[0], a);
    in[1].v[0] = b;
    call(fn, in, 2, o, 0);
}
static float cargo_of(Entity v) {
    RePluginValue in[1], o[4];
    memset(in, 0, sizeof in), memset(o, 0, sizeof o);
    re_value_set_actor(&in[0], v);
    call("Get Cargo", in, 1, o, 4);
    return o[1].v[0];
}
static bool hv_setup(Editor* ed) {
    World* w = &ed->world;
    GroundBrush b = { GF_OP_PLOW, { 2000.0f, 0.0f }, { 1.0f, 0.0f }, 2000.0f, 4000.0f, 1.0f, 25.0f };
    ground_field_brush(&b);
    b.op = GF_OP_SEED, ground_field_brush(&b);
    b.op = GF_OP_SET_STAGE, b.value = GF_STAGE_RIPE, ground_field_brush(&b);
    T.hv = spawn(w, "/Content/Plugins/FarmHarvester/VH_Harvester.rvehicle", -700.0f, 0.0f, 0.0f, "Harvester");
    int ci = plugin_comp_find("Harvester");
    CHECK(T.hv && ci >= 0 && plugin_comp_add(w, T.hv, ci), "the harvester and its Harvester");
    RePluginValue v;
    memset(&v, 0, sizeof v);
    v.v[0] = 8.0f, plugin_comp_set(w, T.hv, "Harvester", "Default Yield", &v);
    v.v[0] = 1.0f, plugin_comp_set(w, T.hv, "Harvester", "Straw Output", &v);
    T.fw = actor(w, 0, "Farm Weather", 0.0f, 0.0f, 0.0f);
    ci = plugin_comp_find("Field Weather");
    CHECK(T.fw && ci >= 0 && plugin_comp_add(w, T.fw, ci), "the Field Weather");
    v.v[0] = 0.0f, plugin_comp_set(w, T.fw, "Field Weather", "Rain Chance", &v);
    ed->cam.pos[0] = -1800.0f, ed->cam.pos[1] = -2200.0f, ed->cam.pos[2] = 900.0f, ed->cam.yaw = 40.0f, ed->cam.pitch = -22.0f;
    return !T.fail;
}
static void hv_drive(World* w, float thr, float brk) {
    VehControls c = { thr, brk, 0, 0, 0, 0, 0, 0 };
    vehicle_set_controls(w, T.hv, &c);
}
static void hv_step(Editor* ed, double el) {
    World* w = &ed->world;
    float h[4];
    switch (T.hphase) {
    case 0: // rain on the field: 4 hours of it
        calendar_set(40, 10, 8.0f), city_set_time(8.0f, 1.0f);
        vehicle_set_engine(w, T.hv, true);
        { RePluginValue in[2], o[1]; memset(in, 0, sizeof in); in[0].v[0] = 1.0f, in[1].v[0] = 6.0f; call("Set Rain", in, 2, o, 0); }
        calendar_skip(4.0f);
        hv_call2("Lower Header", T.hv, 1.0f);
        T.hphase = 1, T.ht = el;
        break;
    case 1: // the header down, a little way into the wet field: it cuts nothing
        hv_drive(w, el - T.ht < 4.0 ? 0.45f : 0.0f, el - T.ht < 4.0 ? 0.0f : 1.0f);
        if (el - T.ht > 5.0) {
            hv_get(h), T.hv_area_wet = h[2];
            { RePluginValue in[2], o[1]; memset(in, 0, sizeof in); call("Set Rain", in, 2, o, 0); }
            calendar_skip(36.0f); // (a day and a half of sun: dry)
            const CTransform* t = ecs_get(w, T.hv, COMP_TRANSFORM);
            T.hv_start_x = t ? t->location[0] : 0.0f;
            T.hphase = 2, T.ht = el;
        }
        break;
    case 2: { // dry: across the field
        const CTransform* t = ecs_get(w, T.hv, COMP_TRANSFORM);
        bool past = t && t->location[0] > 4300.0f;
        hv_drive(w, past ? 0.0f : 0.55f, past ? 1.0f : 0.0f);
        if (past || el - T.ht > 40.0) {
            hv_call2("Lower Header", T.hv, 0.0f);
            T.hphase = 3, T.ht = el;
        }
        break;
    }
    case 3:
        hv_drive(w, 0.0f, 1.0f);
        if (el - T.ht > 2.0) { // stopped: its numbers; a grain trailer beside its pipe
            hv_get(h), T.hv_grain = h[0], T.hv_area = h[2], T.hv_lost = h[3];
            float mn[2] = { 0.0f, -1000.0f }, mx[2] = { 4000.0f, 1000.0f }, tot = 0;
            uint32_t total = 0;
            T.cut_cells = ground_field_count_stage(mn, mx, GF_STAGE_HARVESTED, &total) + ground_field_count_stages(mn, mx, GF_STAGE_MULCHED, GF_STAGE_MULCHED, &total);
            ground_field_count_lay(mn, mx, &T.straw_cells, &total), T.field_cells = total;
            (void)tot;
            T.hv_expect = T.hv_area * 8.0f * 1000.0f * 0.98f;
            const CTransform* ht = ecs_get(w, T.hv, COMP_TRANSFORM);
            float yaw = ht->rotation[1] * 0.0174533f, px = ht->location[0] + 20.0f * cosf(yaw) - 430.0f * sinf(yaw), py = ht->location[1] + 20.0f * sinf(yaw) + 430.0f * cosf(yaw);
            VehicleAsset* ga = veh_load("/Content/Plugins/FarmBulkCargo/VH_GrainTrailer.rvehicle");
            T.gtr = ga ? vehicle_spawn(w, ga->hash, (float[3]){ px, py, veh_rest_height(ga) + 10.0f }, ht->rotation[1], "GrainTrailer") : ENTITY_NONE;
            CHECK(T.gtr, "the grain trailer");
            T.hphase = 4, T.ht = el;
        }
        break;
    case 4:
        if (el - T.ht > 1.5) hv_call2("Unload Grain", T.hv, 1.0f), T.hphase = 5, T.ht = el;
        break;
    case 5:
        if (el - T.ht > 4.0) { // its tank into the trailer; then the trailer dumps it on the ground
            hv_call2("Unload Grain", T.hv, 0.0f);
            hv_get(h), T.hv_left = h[0];
            T.tr_got = cargo_of(T.gtr);
            RePluginValue in[3], o[1];
            memset(in, 0, sizeof in);
            re_value_set_actor(&in[0], T.gtr), in[1].v[0] = 1.0f, in[2].v[0] = 600.0f;
            call("Unload Cargo", in, 3, o, 0);
            T.hphase = 6, T.ht = el;
        }
        break;
    case 6:
        if (el - T.ht > 3.0) {
            RePluginValue in[3], o[1];
            memset(in, 0, sizeof in), memset(o, 0, sizeof o);
            re_value_set_actor(&in[0], T.gtr);
            call("Unload Cargo", in, 3, o, 0);
            const CTransform* gt = ecs_get(w, T.gtr, COMP_TRANSFORM);
            memset(in, 0, sizeof in);
            in[0].v[0] = gt->location[0], in[0].v[1] = gt->location[1], in[1].v[0] = 1500.0f;
            plugin_value_string(&in[2], "Grain");
            call("Get Heap", in, 3, o, 1);
            T.heap_got = o[0].v[0];
            // a silo's chute over it: silage
            T.chute = actor(w, 0, "Silo Chute", gt->location[0], gt->location[1], gt->location[2] + 320.0f);
            int ci = plugin_comp_find("Bulk Loader");
            CHECK(T.chute && ci >= 0 && plugin_comp_add(w, T.chute, ci), "the chute and its Bulk Loader");
            RePluginValue v;
            memset(&v, 0, sizeof v);
            plugin_value_string(&v, "Silage"), plugin_comp_set(w, T.chute, "Bulk Loader", "Material", &v);
            memset(&v, 0, sizeof v);
            v.v[0] = 800.0f, plugin_comp_set(w, T.chute, "Bulk Loader", "Stock", &v);
            v.v[0] = 400.0f, plugin_comp_set(w, T.chute, "Bulk Loader", "Rate", &v);
            v.v[0] = 1.0f, plugin_comp_set(w, T.chute, "Bulk Loader", "On", &v);
            T.hphase = 7, T.ht = el;
        }
        break;
    case 7:
        if (el - T.ht > 3.5) {
            T.silage_got = cargo_of(T.gtr);
            RePluginValue v;
            memset(&v, 0, sizeof v);
            T.chute_left = plugin_comp_get(w, T.chute, "Bulk Loader", "Stock", &v) ? v.v[0] : -1.0f;
            T.hphase = 8, T.done = true;
        }
        break;
    default: break;
    }
}
static void hv_check(void) {
    printf("[RealEngine] farm_test harvest: in the rain it cut %.4f ha; dry: %.4f ha (%u cells harvested, %u with straw of %u), %.0f kg of grain (%.0f expected by the yield), %.0f lost; "
           "its pipe moved %.0f kg into the trailer (%.0f left); the trailer dumped %.0f kg on the ground; the chute filled %.0f kg of silage (%.0f left in it)\n",
           T.hv_area_wet, T.hv_area, T.cut_cells, T.straw_cells, T.field_cells, T.hv_grain, T.hv_expect, T.hv_lost, T.tr_got, T.hv_left, T.heap_got, T.silage_got, T.chute_left);
    CHECK(T.hv_area_wet == 0.0f, "the header cut a wet field (%.4f ha)", T.hv_area_wet);
    CHECK(T.hv_area > 0.015f && T.cut_cells > 2500, "the dry field was not cut (%.4f ha, %u cells)", T.hv_area, T.cut_cells);
    CHECK(fabsf(T.hv_grain - T.hv_expect) < T.hv_expect * 0.05f + 5.0f, "the grain is not the yield's (%.0f, %.0f expected)", T.hv_grain, T.hv_expect);
    CHECK(T.straw_cells > T.cut_cells / 6, "no straw behind it (%u of %u)", T.straw_cells, T.cut_cells);
    CHECK(T.tr_got > T.hv_grain * 0.9f && T.hv_left < T.hv_grain * 0.1f, "its pipe did not empty into the trailer (%.0f of %.0f)", T.tr_got, T.hv_grain);
    CHECK(T.heap_got > T.tr_got * 0.9f, "the trailer's grain is not a heap on the ground (%.0f of %.0f)", T.heap_got, T.tr_got);
    CHECK(fabsf(T.silage_got - 800.0f) < 5.0f && T.chute_left < 5.0f, "the chute did not fill the trailer with its 800 kg (%.0f, %.0f left)", T.silage_got, T.chute_left);
}

#include "farm_parts_test.inc" // (lote 3 fazenda: N5, S9, S10, S11, S18)
#include "farm_lot4_test.inc" // (lote 4 fazenda: S12, S13, S14, S15, S31, S8)
#include "farm_lot5_test.inc" // (lote 5 fazenda: N14, S19, N15, S29, S16, S27)
#include "farm_soil_test.inc" // (farm: the subsoiler, the rough soil)
#include "farm_veg_test.inc"  // (farm: the vegetation of the realism plan, N19 N20 N21 N29)
#include "farm_clods_test.inc" // (N17: the clods and the soil's texture)
#include "farm_puddles_test.inc" // (N18: the water on the field)
#include "farm_lay_test.inc" // (S3/N21: lodging and windrows)
#include "farm_realism_test.inc" // (N31: the farm_realism scene)

static void step(Editor* ed, double dt) {
    (void)dt;
    World* w = &ed->world;
    T.frame++;
    if (T.frame == 2) {
        T.t0 = re_time_seconds();
        if (T.mode == M_THREEPOINT) {
            CHECK(vehicle_couple(w, T.plow, T.tractor, true), "the plow on the tractor");
            vehicle_set_engine(w, T.tractor, true);
        }
        if (T.mode == M_TRAILERS) vehicle_set_engine(w, T.tractor, true), vehicle_set_engine(w, T.truck, true);
        if (T.mode == M_TILLAGE) {
            CHECK(vehicle_couple(w, T.seeder, T.tractor, true) && vehicle_couple(w, T.sprayer, T.tractor2, true), "the seeder and the sprayer on their tractors");
            vehicle_set_engine(w, T.tractor, true), vehicle_set_engine(w, T.tractor2, true);
        }
    }
    if (T.t0 <= 0.0) return;
    double el = re_time_seconds() - T.t0;
    if (T.mode == M_THREEPOINT) tp_step(ed, el);
    if (T.mode == M_TRAILERS) tr_step(ed, el);
    if (T.mode == M_FIELDS) fl_step(ed, el);
    if (T.mode == M_TILLAGE) ti_step(ed, el);
    if (T.mode == M_FARM) fm_step(ed, el);
    if (T.mode == M_CROPS) cr_step(ed, el);
    if (T.mode == M_SEASONS) se_step(ed, el);
    if (T.mode == M_CROPFIELDS) cf_step(ed, el);
    if (T.mode == M_BULK) bk_step(ed, el);
    if (T.mode == M_HARVEST) hv_step(ed, el);
    if (T.mode == M_PARTS) pa_step(ed, el);
    if (T.mode == M_WEAR) we_step(ed, el);
    if (T.mode == M_FUEL) fu_step(ed, el);
    if (T.mode == M_WORKSHOP) wk_step(ed, el);
    if (T.mode == M_CAB) cb_step(ed, el);
    if (T.mode == M_ECONOMY) ec_step(ed, el);
    if (T.mode == M_CONTRACTS) co_step(ed, el);
    if (T.mode == M_LAND) la_step(ed, el);
    if (T.mode == M_PLACEABLES) pl_step(ed, el);
    if (T.mode == M_MACHINES) ma_step(ed, el);
    if (T.mode == M_BALES) ba_step(ed, el);
    if (T.mode == M_GEARBOX) gb_step(ed, el);
    if (T.mode == M_DIRT) di_step(ed, el);
    if (T.mode == M_LIVESTOCK) lv_step(ed, el);
    if (T.mode == M_WORKERS) wo_step(ed, el);
    if (T.mode == M_SUBSOILER) ss_step(ed, el);
    if (T.mode == M_ROUGH) ro_step(ed, el);
    if (T.mode == M_DEFORM) gd_step(ed, el);
    if (T.mode == M_CROPSHADOW) cs_step(ed, el);
    if (T.mode == M_CROPFAR) cz_step(ed, el);
    if (T.mode == M_CROPGUST) cg_step(ed, el);
    if (T.mode == M_CROPSHOTS) ch_step(ed, el);
    if (T.mode == M_CROPAWNS) ca_step(ed, el);
    if (T.mode == M_CROPEDGE) ce_step(ed, el);
    if (T.mode == M_CLODS) cl_step(ed, el);
    if (T.mode == M_PUDDLES) pu_step(ed, el);
    if (T.mode == M_LAY && !T.done) ly_step(ed, el);
    if (T.mode == M_REALISM || T.mode == M_REALISM_SCENE) rf_run(ed, el);
    if (T.mode == M_REALISM && !T.done) rf_step(ed, el);
}

bool farm_test_setup(Editor* ed, const char* mode) {
    memset(&T, 0, sizeof T);
    T.mode = !strcmp(mode, "threepoint") ? M_THREEPOINT : !strcmp(mode, "trailers") ? M_TRAILERS : !strcmp(mode, "fields") ? M_FIELDS : !strcmp(mode, "tillage") ? M_TILLAGE : !strcmp(mode, "farm") ? M_FARM : !strcmp(mode, "crops") ? M_CROPS : !strcmp(mode, "seasons") ? M_SEASONS : !strcmp(mode, "cropfields") ? M_CROPFIELDS : !strcmp(mode, "bulk") ? M_BULK : !strcmp(mode, "harvest") ? M_HARVEST
           : !strcmp(mode, "parts") ? M_PARTS : !strcmp(mode, "wear") ? M_WEAR : !strcmp(mode, "fuel") ? M_FUEL : !strcmp(mode, "workshop") ? M_WORKSHOP : !strcmp(mode, "cab") ? M_CAB
           : !strcmp(mode, "economy") ? M_ECONOMY : !strcmp(mode, "contracts") ? M_CONTRACTS : !strcmp(mode, "land") ? M_LAND : !strcmp(mode, "placeables") ? M_PLACEABLES
           : !strcmp(mode, "machines") ? M_MACHINES : !strcmp(mode, "bales") ? M_BALES
           : !strcmp(mode, "gearbox") ? M_GEARBOX : !strcmp(mode, "dirt") ? M_DIRT : !strcmp(mode, "livestock") ? M_LIVESTOCK : !strcmp(mode, "workers") ? M_WORKERS
           : !strcmp(mode, "subsoiler") ? M_SUBSOILER : !strcmp(mode, "rough") ? M_ROUGH : !strcmp(mode, "deform") ? M_DEFORM : !strcmp(mode, "cropshadow") ? M_CROPSHADOW : !strcmp(mode, "cropfar") ? M_CROPFAR : !strcmp(mode, "cropgust") ? M_CROPGUST : !strcmp(mode, "cropshots") ? M_CROPSHOTS : !strcmp(mode, "cropawns") ? M_CROPAWNS : !strcmp(mode, "clods") ? M_CLODS : !strcmp(mode, "puddles") ? M_PUDDLES : !strcmp(mode, "lay") ? M_LAY : !strcmp(mode, "cropedge") ? M_CROPEDGE : !strcmp(mode, "realism") ? M_REALISM : 0;
    CHECK(T.mode, "no such mode %s", mode);
    if (!T.fail && T.mode == M_REALISM && !wear_test_tractor_assets(ed)) return false; // (its meshes before the world's actors)
    if (T.fail || !world_make(ed)) return false;
    if (T.mode == M_FARM) ed->cam.pos[2] = 0.0f; // (the farm's camera: set by its scene)
    bool ok = T.mode == M_THREEPOINT ? tp_setup(ed) : T.mode == M_TRAILERS ? tr_setup(ed) : T.mode == M_FIELDS ? fl_setup(ed) : T.mode == M_TILLAGE ? ti_setup(ed) : T.mode == M_FARM ? fm_setup(ed) : T.mode == M_CROPS ? cr_setup(ed) : T.mode == M_SEASONS ? true : T.mode == M_CROPFIELDS ? cf_setup(ed) : T.mode == M_BULK ? bk_setup(ed) : T.mode == M_HARVEST ? hv_setup(ed)
            : T.mode == M_PARTS ? pa_setup(ed) : T.mode == M_WEAR ? we_setup(ed) : T.mode == M_FUEL ? fu_setup(ed) : T.mode == M_WORKSHOP ? wk_setup(ed) : T.mode == M_CAB ? cb_setup(ed)
            : T.mode == M_ECONOMY ? ec_setup(ed) : T.mode == M_CONTRACTS ? co_setup(ed) : T.mode == M_LAND ? la_setup(ed) : T.mode == M_PLACEABLES ? pl_setup(ed)
            : T.mode == M_MACHINES ? ma_setup(ed) : T.mode == M_BALES ? ba_setup(ed)
            : T.mode == M_GEARBOX ? gb_setup(ed) : T.mode == M_DIRT ? di_setup(ed) : T.mode == M_LIVESTOCK ? lv_setup(ed) : T.mode == M_WORKERS ? wo_setup(ed)
            : T.mode == M_SUBSOILER ? ss_setup(ed) : T.mode == M_ROUGH ? ro_setup(ed) : T.mode == M_DEFORM ? gd_setup(ed) : T.mode == M_CROPSHADOW ? cs_setup(ed) : T.mode == M_CROPFAR ? cz_setup(ed) : T.mode == M_CROPGUST ? cg_setup(ed) : T.mode == M_CROPSHOTS ? ch_setup(ed) : T.mode == M_CROPAWNS ? ca_setup(ed) : T.mode == M_CLODS ? cl_setup(ed) : T.mode == M_PUDDLES ? pu_setup(ed) : T.mode == M_LAY ? ly_setup(ed) : T.mode == M_CROPEDGE ? ce_setup(ed) : T.mode == M_REALISM ? rf_build(ed, false) : false;
    if (!ok) return false;
    if (T.mode != M_FARM && T.mode != M_CROPS && T.mode != M_CROPFIELDS && T.mode != M_BULK && T.mode != M_HARVEST && T.mode < M_PARTS) {
        ed->cam.pos[0] = -5200.0f, ed->cam.pos[1] = -900.0f, ed->cam.pos[2] = 500.0f;
        ed->cam.yaw = 25.0f, ed->cam.pitch = -18.0f;
    }
    ed->test_step = step;
    editor_play(ed, 0.0);
    return true;
}

bool farm_test_check(Editor* ed) {
    (void)ed;
    CHECK(T.done, "the test's time was not reached");
    if (!T.fail && T.mode == M_THREEPOINT) tp_check();
    if (!T.fail && T.mode == M_TRAILERS) tr_check();
    if (!T.fail && T.mode == M_FIELDS) fl_check();
    if (!T.fail && T.mode == M_TILLAGE) ti_check();
    if (!T.fail && T.mode == M_FARM) fm_check();
    if (!T.fail && T.mode == M_CROPS) cr_check();
    if (!T.fail && T.mode == M_SEASONS) se_check();
    if (!T.fail && T.mode == M_CROPFIELDS) cf_check();
    if (!T.fail && T.mode == M_BULK) bk_check();
    if (!T.fail && T.mode == M_HARVEST) hv_check();
    if (!T.fail && T.mode == M_PARTS) pa_check();
    if (!T.fail && T.mode == M_WEAR) we_check();
    if (!T.fail && T.mode == M_FUEL) fu_check();
    if (!T.fail && T.mode == M_WORKSHOP) wk_check();
    if (!T.fail && T.mode == M_CAB) cb_check();
    if (!T.fail && T.mode == M_ECONOMY) ec_check();
    if (!T.fail && T.mode == M_CONTRACTS) co_check();
    if (!T.fail && T.mode == M_LAND) la_check();
    if (!T.fail && T.mode == M_PLACEABLES) pl_check();
    if (!T.fail && T.mode == M_MACHINES) ma_check();
    if (!T.fail && T.mode == M_BALES) ba_check();
    if (!T.fail && T.mode == M_GEARBOX) gb_check();
    if (!T.fail && T.mode == M_DIRT) di_check();
    if (!T.fail && T.mode == M_LIVESTOCK) lv_check();
    if (!T.fail && T.mode == M_WORKERS) wo_check();
    if (!T.fail && T.mode == M_SUBSOILER) ss_check();
    if (!T.fail && T.mode == M_ROUGH) ro_check();
    if (!T.fail && T.mode == M_DEFORM) gd_check();
    if (!T.fail && T.mode == M_CROPSHADOW) cs_check();
    if (!T.fail && T.mode == M_CROPFAR) cz_check();
    if (!T.fail && T.mode == M_CROPGUST) cg_check();
    if (!T.fail && T.mode == M_CROPAWNS) ca_check();
    if (!T.fail && T.mode == M_CLODS) cl_check();
    if (!T.fail && T.mode == M_PUDDLES) pu_check();
    if (!T.fail && T.mode == M_LAY) ly_check();
    if (!T.fail && T.mode == M_CROPEDGE) ce_check();
    if (!T.fail && T.mode == M_REALISM) rf_check(ed);
    rf_restore(ed);
    remove_files();
    printf("[RealEngine] farm_test: %s\n", T.fail ? "failed" : "Farm plugin OK");
    return !T.fail;
}
