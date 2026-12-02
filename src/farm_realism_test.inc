// (N31) farm_realism, the realism plan's proof scene (included by farm_test.c last; notas-dev/landscape.md "Cena
// farm_realism"). Late afternoon on the farm tests' flat landscape, made only of what the engine has:
//   * a plowed, wet strip with two wheel ruts and water standing in the furrows (a Rain actor with no falling drops that
//     wets no soil: N16-N18);
//   * a ripe wheat field with its ragged edge (N29) to the headland and the plowed strip;
//   * a harvester (FarmHarvester's VH_Harvester, FarmDust's Work Dust) cutting a lane, its straw in a windrow (N21, N22);
//   * the dirty, worn tractor of machine_wear (N23, wear_test.c).
// --scene farm_realism: the scene playing, the camera held on the general view (budget_farm: --budget at Epic, 1440p).
// --scene farm_realism_still: the same with nothing driven and the crops' clock pinned (farm_realism_flicker).
// --farm-test realism: its four pictures (farm_realism_{general,low,tractor,harvester}.png, into REALENGINE_FARM_SHOTS)
// and a check that each thing is really there. The viewport is made 2560 x 1440 (the editor's panels hidden, the window
// resized around it): the budget is measured at those pixels.
// Plugins: FarmHarvester, FarmBulkCargo, FarmDust (REALENGINE_PLUGINS_ENABLE).
#include "particles.h"
#include "project.h"
#include "wear_test.h"

#define RF_W 2560
#define RF_H 1440
#define RF_LANE_Y 1150.0f   // the harvester's lane's middle
#define RF_SOIL_Y (-900.0f) // the plowed strip's middle
#define RF_TRACTOR_X 60.0f
#define RF_TRACTOR_Y 90.0f
static const float RF_GENERAL[5] = { -1450.0f, -420.0f, 470.0f, 23.0f, -15.0f }; // x, y, z, yaw, pitch
static const float RF_LOW[5] = { -750.0f, -1050.0f, 95.0f, 19.0f, -4.0f };
static const float RF_NEAR[5] = { 520.0f, -390.0f, 250.0f, 133.0f, -13.0f }; // (on the sun's side: the dirt and the wear lit)

static struct {
    bool on, still, test, rows_ok;
    int phase, tick, shown[3];
    double t, ready_at;      // ready_at: since when no pipeline was being made (0: some still is)
    bool ready;
    float cam[5], hv_x0, dust_max;
    uint32_t straw0, straw1, cut0, cut1, cells, tiles_near, tiles_edge, sprites, view_w, view_h;
    bool panels[5];
    PuMeasure water;
} RF;

static void rf_count(uint32_t* cut, uint32_t* straw) {
    const float mn[2] = { -1500.0f, RF_LANE_Y - 320.0f }, mx[2] = { 6500.0f, RF_LANE_Y + 320.0f };
    uint32_t total = 0;
    *cut = ground_field_count_stages(mn, mx, GF_STAGE_HARVESTED, GF_STAGE_HARVESTED, &total);
    ground_field_count_lay(mn, mx, straw, &total), RF.cells = total;
}
static void rf_brush(int op, float x, float y, float width, float length, float strength, float value) {
    GroundBrush b = { op, { x, y }, { 1.0f, 0.0f }, width, length, strength, value };
    ground_field_brush(&b);
}

static float pget_farm(World* w, Entity e, const char* comp, const char* field) {
    RePluginValue v;
    memset(&v, 0, sizeof v);
    return plugin_comp_get(w, e, comp, field, &v) ? v.v[0] : -1.0f;
}

// the scene on world_make's landscape (the tractor's meshes already made: wear_test_tractor_assets, before the world)
static bool rf_build(Editor* ed, bool still) {
    World* w = &ed->world;
    memset(&RF, 0, sizeof RF);
    memset(&PU, 0, sizeof PU);
    RF.on = true, RF.still = still;
    // the sky of late afternoon: the Sunset preset's air and clouds, the sun a little higher, from ahead and to a side
    editor_sky_preset(ed, 2, 0.0);
    Entity sun = sun_of(w);
    CTransform* st = sun ? ecs_get(w, sun, COMP_TRANSFORM) : NULL;
    CLight* sl = sun ? ecs_get(w, sun, COMP_LIGHT) : NULL;
    CHECK(st && sl, "no sun");
    if (!st || !sl) return false;
    st->rotation[0] = -13.0f, st->rotation[1] = 138.0f;
    sl->color[0] = 1.0f, sl->color[1] = 0.88f, sl->color[2] = 0.72f;
    // the plowed strip, wet, two ruts along it
    rf_brush(GF_OP_PLOW, 1700.0f, RF_SOIL_Y, 1600.0f, 5200.0f, 1.0f, 25.0f);
    rf_brush(GF_OP_WET, 1700.0f, RF_SOIL_Y, 1600.0f, 5200.0f, 0.8f, 0.0f);
    rf_brush(GF_OP_RUT, 1700.0f, -520.0f, 60.0f, 5200.0f, 0.7f, 10.0f);
    rf_brush(GF_OP_RUT, 1700.0f, -710.0f, 60.0f, 5200.0f, 0.7f, 10.0f);
    // the ripe wheat field, 80 x 40 m
    rf_brush(GF_OP_PLOW, 2500.0f, 2500.0f, 4000.0f, 8000.0f, 1.0f, 25.0f);
    rf_brush(GF_OP_SEED, 2500.0f, 2500.0f, 4000.0f, 8000.0f, 1.0f, 0.0f);
    rf_brush(GF_OP_SET_STAGE, 2500.0f, 2500.0f, 4000.0f, 8000.0f, 1.0f, (float)GF_STAGE_RIPE);
    // the lane already cut behind the harvester, its straw in a windrow
    rf_brush(GF_OP_SET_STAGE, -560.0f, RF_LANE_Y, 600.0f, 1880.0f, 1.0f, (float)GF_STAGE_HARVESTED);
    rf_brush(GF_OP_WINDROW, -760.0f, RF_LANE_Y, 200.0f, 1480.0f, 1.0f, 0.0f);
    // water standing in the furrows: no drop falls, nothing else is soaked (the harvester's soil stays dry: its dust)
    Entity rain = actor(w, COMP_BIT(COMP_RAIN), "Rain", 0, 0, 500);
    CRain* r = rain ? ecs_get(w, rain, COMP_RAIN) : NULL;
    CHECK(r, "no Rain actor");
    if (!r) return false;
    r->intensity = 5.0f, r->water_gain = 1.0f, r->start_water = 4.0f, r->infiltration = 0.0f, r->evaporation = 0.0f;
    r->drops = 0.0f, r->splashes = 0.0f, r->ripples = 0.0f, r->streaks = 0.0f, r->surface_splashes = 0.0f, r->wall_drops = 0.0f;
    r->mist = 0.0f, r->thunder = 0.0f, r->lightning = 0.0f, r->lens_water = 0.0f, r->gusts = 0.0f, r->sound_volume = 0.0f;
    r->puddles = 1.0f, r->wetness = 0.35f, r->flow = 1.0f, r->soil_wetting = 0;
    // the dirty tractor on the headland, turned to show its side and front
    const float at[3] = { RF_TRACTOR_X, RF_TRACTOR_Y, 0.0f };
    CHECK(wear_test_tractor_spawn(w, at, 208.0f), "the machine_wear tractor");
    // the harvester at the lane's end of the cut
    T.hv = spawn(w, "/Content/Plugins/FarmHarvester/VH_Harvester.rvehicle", 0.0f, RF_LANE_Y, 0.0f, "Harvester");
    int ci = plugin_comp_find("Harvester");
    CHECK(T.hv && ci >= 0 && plugin_comp_add(w, T.hv, ci), "the harvester and its Harvester (the plugin FarmHarvester)");
    if (!T.hv || ci < 0) return false;
    RePluginValue v;
    memset(&v, 0, sizeof v);
    v.v[0] = 1.0f, plugin_comp_set(w, T.hv, "Harvester", "Straw Output", &v);
    ci = plugin_comp_find("Work Dust");
    CHECK(ci >= 0, "the plugin FarmDust is not enabled (no Work Dust component)");
    if (!still && ci >= 0) {
        CHECK(plugin_comp_add(w, T.hv, ci), "its Work Dust");
        v.v[0] = 5.0f, plugin_comp_set(w, T.hv, "Work Dust", "Full Speed", &v);
        v.v[0] = 420.0f, plugin_comp_set(w, T.hv, "Work Dust", "Back", &v);
    }
    // the still scene: the crops' sway and gusts pinned, the exposure held (the flicker left is the picture's own)
    crops_set_clock(still ? 3.0 : -1.0);
    if (still) ed->auto_exposure = false, ed->exposure_ev100 = 13.0f;
    project()->dyn_res = false; // (a fixed render share: the budget at the preset's own pixels)
    memcpy(RF.cam, RF_GENERAL, sizeof RF.cam);
    ed->cam.pos[0] = RF.cam[0], ed->cam.pos[1] = RF.cam[1], ed->cam.pos[2] = RF.cam[2], ed->cam.yaw = RF.cam[3], ed->cam.pitch = RF.cam[4];
    ed->cam.fov_deg = 75.0f;
    RF.panels[0] = ed->show_outliner, RF.panels[1] = ed->show_details, RF.panels[2] = ed->drawer_open, RF.panels[3] = ed->content_docked, RF.panels[4] = *levels_show_flag();
    ed->show_outliner = ed->show_details = ed->drawer_open = ed->content_docked = false;
    *levels_show_flag() = false;
    ed->game_view = true, ed->selected = ENTITY_NONE;
    rf_count(&RF.cut0, &RF.straw0);
    return !T.fail;
}

// the viewport brought to 2560 x 1440: the window grown or shrunk by what it misses (what the toolbar and bars take)
static void rf_fit(Editor* ed) {
    int vw = (int)(ed->render_view.w + 0.5f), vh = (int)(ed->render_view.h + 0.5f);
    RF.view_w = (uint32_t)(vw > 0 ? vw : 0), RF.view_h = (uint32_t)(vh > 0 ? vh : 0);
    if (RF.tick++ % 8 || vw < 64 || vh < 64 || (vw == RF_W && vh == RF_H)) return;
    int ww = 0, wh = 0;
    glfwGetWindowSize(ed->window, &ww, &wh);
    glfwSetWindowSize(ed->window, ww + RF_W - vw, wh + RF_H - vh);
}

// each frame: the view held, the viewport fitted, the harvester at its work
static void rf_run(Editor* ed, double el) {
    World* w = &ed->world;
    ed->show_outliner = ed->show_details = ed->drawer_open = *levels_show_flag() = false; // (the dock's layout asks for them back)
    rf_fit(ed);
    memcpy(vg_cam, RF.cam, sizeof vg_cam);
    if (ed->view_mode == VIEW_LIT) vg_hold_cam(ed);
    if (RF.shown[0] < 3) RF.shown[0]++, wear_test_tractor_dirt(); // (again: a Play's begin clears the dirt)
    // ready: no pipeline being made for 6 s (a cold cache makes the RE_EXT set, with the soil's, the rain's and the wear's
    // shading, in the background: until it is in the ground draws plain), the water, the GI and the exposure settled
    if (render_pipelines_pending()) RF.ready_at = 0.0;
    else if (RF.ready_at <= 0.0) RF.ready_at = el;
    if (!RF.ready && RF.ready_at > 0.0 && el - RF.ready_at > 6.0) RF.ready = true, printf("[RealEngine] farm_realism: ready after %.1f s of play\n", el); // (once)
    const CTransform* t = T.hv ? ecs_get(w, T.hv, COMP_TRANSFORM) : NULL;
    if (!t) return;
    // the harvester waits at its place until the scene is drawn whole (its dust and windrow in the pictures and the measure)
    bool go = !RF.still && RF.ready && t->location[0] < 5600.0f;
    if (go && !RF.shown[1]) {
        RF.shown[1] = 1, RF.hv_x0 = t->location[0];
        vehicle_set_engine(w, T.hv, true);
        hv_call2("Lower Header", T.hv, 1.0f);
    }
    VehControls c = { go ? 0.42f : 0.0f, go ? 0.0f : 1.0f, 0, 0, 0, 0, 0, 0 };
    vehicle_set_controls(w, T.hv, &c);
    if (!RF.still) {
        float d = pget_farm(w, T.hv, "Work Dust", "Dust");
        if (d > RF.dust_max) RF.dust_max = d;
    }
}

static void rf_shot(Editor* ed, const char* name) {
    const char* dir = getenv("REALENGINE_FARM_SHOTS");
    char p[1200];
    if (dir && dir[0]) re_make_dirs(dir);
    snprintf(p, sizeof p, "%s%sfarm_realism_%s.png", dir && dir[0] ? dir : "", dir && dir[0] ? "/" : "", name);
    vkctx_request_shot(ed->vk, p);
    printf("[RealEngine] farm_test realism: %s (viewport %u x %u, harvester dust %.2f, %u sprites)\n", p, RF.view_w, RF.view_h, RF.dust_max, particles_stats()->sprites);
}

static void rf_view(const float c[5]) { memcpy(RF.cam, c, sizeof RF.cam); }

static void rf_behind(Editor* ed) { // (behind the harvester, a little to its stubble's side: the dust and the windrow)
    const CTransform* t = ecs_get(&ed->world, T.hv, COMP_TRANSFORM);
    if (!t) return;
    const float c[5] = { t->location[0] - 1750.0f, RF_LANE_Y - 520.0f, 430.0f, 17.0f, -14.0f };
    rf_view(c);
}

// --farm-test realism: the pictures one after another, then what must be there
static void rf_step(Editor* ed, double el) {
    switch (T.vphase) {
    case 0: // the general view: the scene ready, then the harvester at work for 8 s
        if (!RF.ready) break;
        T.vphase = 10, T.vt = el;
        break;
    case 10:
        if (el - T.vt < 8.0) break;
        RF.tiles_near = crops_stats()->tiles_near, RF.tiles_edge = crops_stats()->tiles_edge;
        RF.sprites = particles_stats()->sprites;
        rf_shot(ed, "general"), T.vphase = 1, T.vt = el;
        break;
    case 1:
        if (el - T.vt < 0.7) break;
        rf_view(RF_LOW), T.vphase = 2, T.vt = el;
        break;
    case 2:
        if (el - T.vt < 3.0) break;
        rf_shot(ed, "low"), T.vphase = 3, T.vt = el;
        break;
    case 3:
        if (el - T.vt < 0.7) break;
        rf_view(RF_NEAR), T.vphase = 4, T.vt = el;
        break;
    case 4:
        if (el - T.vt < 3.0) break;
        rf_shot(ed, "tractor"), T.vphase = 5, T.vt = el;
        break;
    case 5:
        if (el - T.vt < 0.7) break;
        T.vphase = 6, T.vt = el;
        break;
    case 6:
        rf_behind(ed);
        if (el - T.vt < 4.0) break;
        if (particles_stats()->sprites > RF.sprites) RF.sprites = particles_stats()->sprites;
        rf_shot(ed, "harvester"), T.vphase = 7, T.vt = el;
        break;
    case 7:
        rf_behind(ed);
        if (el - T.vt < 0.7) break;
        rf_count(&RF.cut1, &RF.straw1);
        PU.t = el, PU.asked = false, T.vphase = 8;
        break;
    case 8: // the open water over the plowed strip (the water's own picture, from above)
        if (!pu_water(ed, el, RF_SOIL_Y, false, &RF.water, 2.5)) break;
        T.vphase = 9, T.done = true;
        break;
    default: break;
    }
}

static void rf_check(Editor* ed) {
    const CTransform* t = T.hv ? ecs_get(&ed->world, T.hv, COMP_TRANSFORM) : NULL;
    GroundSample g;
    bool soil = t && ground_field_sample(t->location[0] - 450.0f, RF_LANE_Y, &g);
    float went = t ? t->location[0] - RF.hv_x0 : 0.0f;
    printf("[RealEngine] farm_test realism: viewport %u x %u; %u near crop tiles, %u with the field's edge; the harvester went %.1f m: cut cells %u -> %u, with straw %u -> %u; "
           "its dust %.2f (soil moisture %.2f, %u sprites); water over %.1f%% of the plowed strip (low places %.1f%%, high %.1f%%); %u dirty actors\n",
           RF.view_w, RF.view_h, RF.tiles_near, RF.tiles_edge, went * 0.01f, RF.cut0, RF.cut1, RF.straw0, RF.straw1, RF.dust_max, soil ? g.moisture : -1.0f, RF.sprites,
           RF.water.all_share * 100.0f, RF.water.low_share * 100.0f, RF.water.high_share * 100.0f, dirt_count());
    CHECK(RF.view_w == RF_W && RF.view_h == RF_H, "the viewport is %u x %u, not %d x %d", RF.view_w, RF.view_h, RF_W, RF_H);
    CHECK(RF.tiles_near > 0 && RF.tiles_edge > 0, "the wheat and its edge are not in the view (%u tiles, %u with the edge)", RF.tiles_near, RF.tiles_edge);
    CHECK(went > 500.0f, "the harvester did not drive (%.0f cm)", went);
    CHECK(RF.cut1 > RF.cut0 + 500 && RF.straw1 > RF.straw0 + 100, "it cut no wheat or left no windrow (cut %u -> %u, straw %u -> %u)", RF.cut0, RF.cut1, RF.straw0, RF.straw1);
    CHECK(RF.dust_max > 0.4f && RF.sprites > 50, "no dust behind the harvester (%.2f, %u sprites)", RF.dust_max, RF.sprites);
    CHECK(RF.water.all_share > 0.01f && RF.water.low_share > RF.water.high_share, "no puddles in the furrows (%.1f%% under water; low %.1f%%, high %.1f%%)",
          RF.water.all_share * 100.0f, RF.water.low_share * 100.0f, RF.water.high_share * 100.0f);
    CHECK(dirt_count() >= 4, "the tractor is not dirty (%u)", dirt_count());
}

static void rf_restore(Editor* ed) { // (the editor's panels back before anything of it is saved; the tractor's files gone)
    if (!RF.on) return;
    ed->show_outliner = RF.panels[0], ed->show_details = RF.panels[1], ed->drawer_open = RF.panels[2], ed->content_docked = RF.panels[3], *levels_show_flag() = RF.panels[4];
    crops_set_clock(-1.0);
    wear_test_tractor_drop();
    RF.on = false;
}

bool farm_realism_scene(Editor* ed, bool still) {
    memset(&T, 0, sizeof T);
    T.mode = M_REALISM_SCENE;
    if (!wear_test_tractor_assets(ed) || !world_make(ed) || !rf_build(ed, still)) {
        printf("[RealEngine] FAIL: farm_realism: the scene was not made\n");
        return false;
    }
    ed->test_step = step;
    editor_play(ed, 0.0);
    return true;
}

bool farm_realism_scene_ready(void) { return RF.ready; }

bool farm_realism_scene_check(Editor* ed) {
    bool ok = !T.fail && RF.view_w == RF_W && RF.view_h == RF_H;
    printf("[RealEngine] farm_realism: viewport %u x %u (the render at %.0f%%), harvester dust %.2f\n", RF.view_w, RF.view_h, ed->gi.tsr_scale * 100.0f, RF.dust_max);
    if (RF.view_w != RF_W || RF.view_h != RF_H) printf("[RealEngine] FAIL: farm_realism: the viewport is %u x %u, not %d x %d\n", RF.view_w, RF.view_h, RF_W, RF_H);
    if (!RF.ready) printf("[RealEngine] FAIL: farm_realism: the scene never finished making its pipelines\n"), ok = false;
    if (!RF.still && RF.dust_max <= 0.4f) printf("[RealEngine] FAIL: farm_realism: the harvester raised no dust (%.2f)\n", RF.dust_max), ok = false;
    rf_restore(ed);
    remove_files();
    return ok;
}
