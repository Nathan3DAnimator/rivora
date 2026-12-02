// (2026-11-26, N4) Hitches (--vehicle-hitch-test, the suite's vehicle_hitch; notas-dev/veiculos.md "Engates"), on a flat
// 200 m landscape:
//   1. a car towing a two-wheel trailer on a ball, turning: the hitch's gap stays under 5 cm, the trailer follows round;
//   2. two tractors with a three-point plow (three moldboard bottoms, 120 cm), lowered after a second: on untouched loam
//      it rides at its depth, the soil's draft holds the tractor back and the Ground Field is plowed behind it; in soaked
//      clay the draft is heavier and the grip weaker: the tractor slips and sinks more, goes less far. Then raised: the
//      tools leave the ground;
//   3. the PTO: two tractors at half throttle with a mower on the PTO (60 kW: the hitch's most), one with the PTO on: it goes less far;
//   4. the cost: the vehicles' simulation per frame.
#include "vehicle_hitch_test.h"

#include <math.h>
#include <stdio.h>
#include <string.h>

#include "components.h"
#include "content.h"
#include "ecs.h"
#include "editor.h"
#include "ground_field.h"
#include "landscape.h"
#include "platform.h"
#include "vehicle.h"

#define LAND_NAME "VehicleHitchTestLand"
enum { CAR, TRAILER, TRA_A, PLOW_A, TRA_B, PLOW_B, TRA_C, MOW_C, TRA_D, MOW_D, NV };

static struct {
    bool fail, measured, raised_done, coupled;
    double t0, ms_sum;
    int frame, ms_n;
    Entity v[NV];
    float start[NV][3];
    VehInfo at9[NV];
    float gap_max, trailer_yaw0, slip_sum[NV], sink_max[NV];
    int slip_n[NV];
    float depth_raised, lift_raised;
    float pto_x[2]; // (C and D at 4.5 s: their 3 s of pulling away, where the PTO's power counts)
} T;

#define CHECK(c, ...) do { if (!(c)) { printf("[RealEngine] FAIL: vehicle_hitch: " __VA_ARGS__); printf("\n"); T.fail = true; } } while (0)

static Entity actor(World* w, uint64_t extra, const char* name, float x, float y, float z) {
    Entity e = ecs_create(w, COMP_BIT(COMP_NAME) | COMP_BIT(COMP_TRANSFORM) | extra);
    if (!e) return e;
    snprintf(((CName*)ecs_get(w, e, COMP_NAME))->text, RE_NAME_MAX, "%s", name);
    CTransform* t = ecs_get(w, e, COMP_TRANSFORM);
    t->location[0] = x, t->location[1] = y, t->location[2] = z, t->flags = MOBILITY_STATIC;
    t->scale[0] = t->scale[1] = t->scale[2] = 1.0f;
    return e;
}

static VehPart* wheel(VehicleAsset* a, const char* n, float x, float y, float z, float r, float wd, float steer, float drive, float spring, float damp) {
    VehPart* p = veh_add_part(a, VP_WHEEL, n, n, x, y, z);
    if (!p) return NULL;
    p->axis[0] = 0, p->axis[1] = 1, p->axis[2] = 0;
    p->p[0] = r, p->p[1] = wd, p->p[2] = spring, p->p[3] = damp, p->p[4] = 20, p->p[5] = steer, p->p[6] = drive;
    return p;
}
// a tractor: big driven rear wheels, steering fronts, a slow strong engine; its three-point (lowered: 30 cm above the
// ground) and PTO
static VehicleAsset* tractor(const char* name) {
    VehicleAsset* a = veh_temp(name, VT_TRUCK);
    if (!a) return NULL;
    a->nparts = 0, a->kind = VK_TRUCK, a->mass = 4500, a->drag = 1.2f;
    a->extent[0] = 200, a->extent[1] = 95, a->extent[2] = 70, a->com[0] = 0, a->com[1] = 0, a->com[2] = -10;
    static const float g[4] = { 6.5f, 4.5f, 3.2f, 2.3f };
    memcpy(a->gears, g, sizeof g), a->ngears = 4, a->reverse = 6.0f, a->max_speed = 0;
    for (int s = -1; s <= 1; s += 2) {
        VehPart* r = wheel(a, s < 0 ? "Wheel_RL" : "Wheel_RR", -110, 100.0f * s, -20, 80, 50, 0, 0.5f, 900, 90);
        VehPart* f = wheel(a, s < 0 ? "Wheel_FL" : "Wheel_FR", 150, 85.0f * s, -40, 50, 30, 35, 0, 700, 70);
        if (r) r->p[7] = 6000;
        if (f) f->p[7] = 3000;
    }
    VehPart* e = veh_add_part(a, VP_ENGINE, "Engine", NULL, 0, 0, 0);
    if (e) e->p[0] = 1100, e->p[1] = 1400, e->p[2] = 2300, e->p[3] = 800;
    VehPart* gb = veh_add_part(a, VP_GEARBOX, "Gearbox", NULL, 0, 0, 0);
    if (gb) gb->p[0] = 8.0f, gb->p[1] = 1, gb->p[2] = 2000, gb->p[3] = 1000;
    VehPart* d = veh_add_part(a, VP_DIFFERENTIAL, "Differential", NULL, 0, 0, 0);
    if (d) d->p[0] = 1;
    VehPart* hp = veh_add_part(a, VP_HITCH, "ThreePoint", "ThreePoint", -230, 0, 0);
    if (hp) hp->p[0] = VH_THREE_POINT, hp->p[1] = 70, hp->p[2] = 35, hp->p[3] = 540, hp->p[4] = 60, hp->pos[2] = 30.0f - veh_rest_height(a);
    return a;
}
// a three-bottom plow on the three-point (its tips 60 cm below its hitch), or a PTO mower (no draft)
static VehicleAsset* implement(const char* name, bool mower) {
    VehicleAsset* a = veh_temp(name, VT_TRUCK);
    if (!a) return NULL;
    a->nparts = 0, a->kind = VK_TRUCK, a->mass = mower ? 500 : 700, a->drag = 0.2f, a->ngears = 0;
    a->extent[0] = 70, a->extent[1] = 90, a->extent[2] = 20, a->com[0] = a->com[1] = a->com[2] = 0;
    VehPart* hh = veh_add_part(a, VP_HITCH, "Hitch", NULL, 80, 0, 0);
    if (hh) hh->p[0] = VH_THREE_POINT; // (it hangs on the tractor's lift)
    for (int k = 0; k < 3; k++) {
        char n[16];
        snprintf(n, sizeof n, "Bottom_%d", k);
        VehPart* t = veh_add_part(a, VP_TOOL, n, n, -40, -40.0f + 40.0f * k, -60); // (the bottoms side by side: 120 cm turned)
        if (!t) continue;
        t->p[0] = mower ? VTOOL_SPRAYER : VTOOL_MOLDBOARD, t->p[1] = 40, t->p[2] = 25, t->p[3] = mower ? -1 : GF_OP_PLOW, t->p[4] = mower ? 30 : 0; // (the mower: 90 kW asked, the hitch gives 60)
    }
    return a;
}
// a two-wheel trailer on a ball (its hitch level with the car's)
static VehicleAsset* trailer(const VehicleAsset* car, float car_hitch_z) {
    VehicleAsset* a = veh_temp("VH_HitchTestTrailer", VT_TRUCK);
    if (!a) return NULL;
    a->nparts = 0, a->kind = VK_TRUCK, a->mass = 1200, a->drag = 0.6f, a->ngears = 0;
    a->extent[0] = 200, a->extent[1] = 100, a->extent[2] = 50, a->com[0] = a->com[1] = a->com[2] = 0;
    for (int s = -1; s <= 1; s += 2) wheel(a, s < 0 ? "Wheel_L" : "Wheel_R", -40, 100.0f * s, -40, 40, 25, 0, 0, 500, 50);
    VehPart* h = veh_add_part(a, VP_HITCH, "Tongue", "Tongue", 260, 0, 0);
    if (h) h->pos[2] = veh_rest_height(car) + car_hitch_z - veh_rest_height(a);
    return a;
}

static void soak_clay(float y0, float y1) {
    GroundBrush b = { GF_OP_SET_TYPE, { 0.0f, (y0 + y1) * 0.5f }, { 1.0f, 0.0f }, y1 - y0, 19000.0f, 1.0f, (float)GF_SOIL_CLAY };
    ground_field_brush(&b);
    b.op = GF_OP_WET, b.strength = 1.0f;
    ground_field_brush(&b);
}

static void remove_files(void) {
    const char* ext[] = { ".rland", ".rlw", ".rgf" };
    char p[1200];
    for (int k = 0; k < 3; k++) snprintf(p, sizeof p, "%s/Landscapes/%s%s", content_root(), LAND_NAME, ext[k]), remove(p);
    for (int i = 0; i < 4; i++) snprintf(p, sizeof p, "%s/Landscapes/%s_%d.rmesh", content_root(), LAND_NAME, i), remove(p);
}

static void step(Editor* ed, double dt) {
    (void)dt;
    World* w = &ed->world;
    T.frame++;
    if (T.frame == 2) {
        T.t0 = re_time_seconds();
        T.coupled = vehicle_couple(w, T.v[TRAILER], T.v[CAR], true) && vehicle_couple(w, T.v[PLOW_A], T.v[TRA_A], true) &&
                    vehicle_couple(w, T.v[PLOW_B], T.v[TRA_B], true) && vehicle_couple(w, T.v[MOW_C], T.v[TRA_C], true) &&
                    vehicle_couple(w, T.v[MOW_D], T.v[TRA_D], true);
        for (int i = 0; i < NV; i++) vehicle_set_engine(w, T.v[i], true);
        vehicle_set_pto(w, T.v[TRA_C], true);
    }
    if (T.t0 <= 0.0) return;
    double el = re_time_seconds() - T.t0;
    if (el > 1.0 && el < 9.0) vehicle_set_hitch_lift(w, T.v[TRA_A], 0.0f), vehicle_set_hitch_lift(w, T.v[TRA_B], 0.0f);
    const int drivers[5] = { CAR, TRA_A, TRA_B, TRA_C, TRA_D };
    for (int k = 0; k < 5; k++) {
        VehControls c = { 0 };
        bool go = el > 1.5 && el < 9.0;
        // (C and D at half throttle: the engine's power, not the tires' grip, sets their pace, so the PTO's share shows)
        c.throttle = go ? (k == 0 ? 0.6f : k >= 3 ? 0.5f : 0.8f) : 0.0f, c.brake = go ? 0.0f : 1.0f;
        if (k == 0 && el > 4.0) c.steer = 0.6f;
        vehicle_set_controls(w, T.v[drivers[k]], &c);
    }
    VehInfo vi;
    if (el > 1.0 && vehicle_info(w, T.v[TRAILER], &vi) && vi.hitch_gap_cm > T.gap_max) T.gap_max = vi.hitch_gap_cm;
    if (el > 3.0 && el < 9.0) {
        for (int i = 0; i < NV; i++)
            if (vehicle_info(w, T.v[i], &vi)) T.slip_sum[i] += vi.drive_slip, T.slip_n[i]++, T.sink_max[i] = fmaxf(T.sink_max[i], vi.sink_cm);
        T.ms_sum += vehicle_stats()->ms, T.ms_n++;
    }
    if (el >= 4.5 && T.pto_x[0] == 0.0f && vehicle_info(w, T.v[TRA_C], &vi)) {
        T.pto_x[0] = vi.pos[0] - T.start[TRA_C][0];
        if (vehicle_info(w, T.v[TRA_D], &vi)) T.pto_x[1] = vi.pos[0] - T.start[TRA_D][0];
    }
    if (el >= 9.0 && !T.measured) {
        T.measured = true;
        for (int i = 0; i < NV; i++) vehicle_info(w, T.v[i], &T.at9[i]);
        vehicle_set_hitch_lift(w, T.v[TRA_A], 1.0f), vehicle_set_hitch_lift(w, T.v[TRA_B], 1.0f); // (A's checked: B dug itself in)
    }
    if (el >= 12.0 && !T.raised_done && vehicle_info(w, T.v[PLOW_A], &vi)) T.raised_done = true, T.depth_raised = vi.tool_depth_cm, T.lift_raised = vi.hitch_lift;
}

bool vehicle_hitch_test_setup(Editor* ed) {
    memset(&T, 0, sizeof T);
    remove_files();
    World* w = &ed->world;
    ecs_shutdown(w);
    ecs_init(w);
    ed->selected = ENTITY_NONE;
    Entity land = actor(w, COMP_BIT(COMP_LANDSCAPE), "Landscape", 0, 0, 0);
    CLandscape* lc = ecs_get(w, land, COMP_LANDSCAPE);
    snprintf(lc->name, sizeof lc->name, LAND_NAME);
    lc->size = 20000.0f, lc->res = 128, lc->chunks = 2, lc->height = 0.0f, lc->roughness = 0.0f, lc->seed = 7;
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
    CHECK(ground_field_stats()->fields == 1, "the landscape's Ground Field");
    soak_clay(-400.0f, 400.0f); // (B's lane)
    VehicleAsset* car = veh_temp("VH_HitchTestCar", VT_CAR);
    VehPart* ch = car ? veh_add_part(car, VP_HITCH, "Ball", "Ball", -235, 0, -20) : NULL;
    if (ch) ch->p[0] = VH_BALL;
    VehicleAsset* tr = car ? trailer(car, -20.0f) : NULL;
    VehicleAsset *ta = tractor("VH_HitchTestTractor"), *plow = implement("VH_HitchTestPlow", false), *mow = implement("VH_HitchTestMower", true);
    CHECK(car && ch && tr && ta && plow && mow, "the test's vehicles");
    if (T.fail) return false;
    const struct { int i; VehicleAsset* a; float x, y; const char* n; } spawn[NV] = {
        { CAR, car, -6000, 4000, "Car" }, { TRAILER, tr, -6600, 4000, "Trailer" },
        { TRA_A, ta, -6000, -2000, "Tractor_A" }, { PLOW_A, plow, -6400, -2000, "Plow_A" },
        { TRA_B, ta, -6000, 0, "Tractor_B" }, { PLOW_B, plow, -6400, 0, "Plow_B" },
        { TRA_C, ta, -6000, 7000, "Tractor_C" }, { MOW_C, mow, -6400, 7000, "Mower_C" },
        { TRA_D, ta, -6000, 9000, "Tractor_D" }, { MOW_D, mow, -6400, 9000, "Mower_D" },
    };
    for (int i = 0; i < NV; i++) {
        T.start[spawn[i].i][0] = spawn[i].x, T.start[spawn[i].i][1] = spawn[i].y;
        T.v[spawn[i].i] = vehicle_spawn(w, spawn[i].a->hash, (float[3]){ spawn[i].x, spawn[i].y, veh_rest_height(spawn[i].a) + 30.0f }, 0.0f, spawn[i].n);
        CHECK(T.v[spawn[i].i] != ENTITY_NONE, "the vehicle %s", spawn[i].n);
    }
    ed->cam.pos[0] = -7400.0f, ed->cam.pos[1] = -1200.0f, ed->cam.pos[2] = 700.0f;
    ed->cam.yaw = 20.0f, ed->cam.pitch = -18.0f;
    ed->test_step = step;
    editor_play(ed, 0.0);
    return !T.fail;
}

bool vehicle_hitch_test_check(Editor* ed) {
    (void)ed;
    CHECK(T.coupled, "the couplings");
    CHECK(T.measured, "the 9 s were not reached");
    if (T.fail) return false;
    float dist[NV], slip[NV];
    for (int i = 0; i < NV; i++) {
        dist[i] = hypotf(T.at9[i].pos[0] - T.start[i][0], T.at9[i].pos[1] - T.start[i][1]) * 0.01f;
        slip[i] = T.slip_n[i] ? T.slip_sum[i] / (float)T.slip_n[i] : 0.0f;
    }
    // the plowed strip behind A (from its start to where its plow was at 9 s)
    float px = T.at9[PLOW_A].pos[0];
    uint32_t total = 0, plowed = ground_field_count_stage((float[2]){ T.start[PLOW_A][0] + 100.0f, -2050.0f }, (float[2]){ px - 100.0f, -1950.0f }, GF_STAGE_PLOWED, &total);
    float cover = total ? (float)plowed / (float)total : 0.0f;
    printf("[RealEngine] vehicle_hitch: trailer on a ball: %.1f m, turned %.0f deg, the hitch's gap %.2f cm at most, force %.0f N\n", dist[TRAILER],
           T.at9[TRAILER].yaw_deg, T.gap_max, T.at9[TRAILER].hitch_force_n);
    printf("[RealEngine] vehicle_hitch: plow in loam: %.1f m, depth %.1f cm, draft %.0f N, slip %.2f, sinkage %.1f cm; plowed %.0f%% of its strip\n", dist[TRA_A],
           T.at9[PLOW_A].tool_depth_cm, T.at9[PLOW_A].draft_n, slip[TRA_A], T.sink_max[TRA_A], cover * 100.0f);
    printf("[RealEngine] vehicle_hitch: plow in soaked clay: %.1f m, depth %.1f cm, draft %.0f N, slip %.2f, sinkage %.1f cm; A's raised: depth %.1f cm (lift %.2f)\n",
           dist[TRA_B], T.at9[PLOW_B].tool_depth_cm, T.at9[PLOW_B].draft_n, slip[TRA_B], T.sink_max[TRA_B], T.depth_raised, T.lift_raised);
    printf("[RealEngine] vehicle_hitch: PTO on (%.0f kW): %.1f m in 3 s pulling away (%.1f m in 7.5 s); off: %.1f m (%.1f m)\n", T.at9[TRA_C].pto_kw,
           T.pto_x[0] * 0.01f, dist[TRA_C], T.pto_x[1] * 0.01f, dist[TRA_D]);
    double ms = T.ms_n ? T.ms_sum / T.ms_n : 0.0;
    printf("[RealEngine] vehicle_hitch: the vehicles' simulation %.3f ms a frame (10 vehicles, 5 hitches)\n", ms);
    CHECK(T.gap_max < 5.0f && dist[TRAILER] > 15.0f && fabsf(T.at9[TRAILER].yaw_deg) > 20.0f, "the trailer (gap %.2f cm, %.1f m, yaw %.0f)", T.gap_max, dist[TRAILER], T.at9[TRAILER].yaw_deg);
    CHECK(T.at9[PLOW_A].tool_depth_cm > 15.0f && T.at9[PLOW_A].draft_n > 3000.0f && cover > 0.6f && dist[TRA_A] > 8.0f,
          "the plow in loam (depth %.1f, draft %.0f, plowed %.2f, %.1f m)", T.at9[PLOW_A].tool_depth_cm, T.at9[PLOW_A].draft_n, cover, dist[TRA_A]);
    CHECK(slip[TRA_B] > slip[TRA_A] + 0.05f && T.sink_max[TRA_B] > T.sink_max[TRA_A] && dist[TRA_B] < 0.8f * dist[TRA_A],
          "the plow in soaked clay slips and sinks the tractor (slip %.2f / %.2f, sinkage %.1f / %.1f, %.1f / %.1f m)", slip[TRA_B], slip[TRA_A],
          T.sink_max[TRA_B], T.sink_max[TRA_A], dist[TRA_B], dist[TRA_A]);
    CHECK(T.raised_done && T.depth_raised < 0.5f && T.lift_raised > 0.9f, "raised: the tools out of the ground (depth %.1f, lift %.2f)", T.depth_raised, T.lift_raised);
    CHECK(T.at9[TRA_C].pto_on && T.at9[TRA_C].pto_kw > 30.0f && dist[TRA_C] < 0.9f * dist[TRA_D], "the PTO's load (%.0f kW: %.1f m against %.1f m)",
          T.at9[TRA_C].pto_kw, dist[TRA_C], dist[TRA_D]);
    CHECK(ms < 0.5, "the vehicles' cost %.3f ms", ms);
    remove_files();
    printf("[RealEngine] vehicle_hitch: %s\n", T.fail ? "failed" : "Hitches OK");
    return !T.fail;
}
