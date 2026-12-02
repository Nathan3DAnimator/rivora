// (2026-11-26, N3) The tire on the soil (--vehicle-soil-test, the suite's vehicle_soil; notas-dev/veiculos.md "Pneu e
// solo"): three cars of the Car template on a flat 120 m landscape, full throttle for 6 s:
//   A on untouched loam (firm), half throttle: shallow sinkage, little slip;
//   B on a lane of soaked, plowed clay (mud), half throttle: deeper sinkage, more slip, slower, the soil's rolling resistance; its
//     wheels leave ruts in the Ground Field (lower, compacted) deeper than A's;
//   C on the same mud with a wall at its bumper, full throttle: its drive wheels spin in place and dig (deeper than B's rut).
// Then the cost: the vehicles' simulation per frame (3 cars on the soil).
#include "vehicle_soil_test.h"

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

#define LAND_NAME "VehicleSoilTestLand"

static struct {
    bool fail, measured;
    int frame;
    double t0, ms_sum;
    int ms_n;
    Entity car[3];
    float start_x[3];
    VehInfo info[3];
    float dist[3];
    float sink_max[3], slip_sum[3];
    int slip_n[3];
} T;

#define CHECK(c, ...) do { if (!(c)) { printf("[RealEngine] FAIL: vehicle_soil: " __VA_ARGS__); printf("\n"); T.fail = true; } } while (0)

static Entity actor(World* w, uint64_t extra, const char* name, float x, float y, float z) {
    Entity e = ecs_create(w, COMP_BIT(COMP_NAME) | COMP_BIT(COMP_TRANSFORM) | extra);
    if (!e) return e;
    snprintf(((CName*)ecs_get(w, e, COMP_NAME))->text, RE_NAME_MAX, "%s", name);
    CTransform* t = ecs_get(w, e, COMP_TRANSFORM);
    t->location[0] = x, t->location[1] = y, t->location[2] = z, t->flags = MOBILITY_STATIC;
    t->scale[0] = t->scale[1] = t->scale[2] = 1.0f;
    return e;
}

static void mud_lane(float y0, float y1) {
    GroundBrush b = { GF_OP_SET_TYPE, { 0.0f, (y0 + y1) * 0.5f }, { 1.0f, 0.0f }, y1 - y0, 11000.0f, 1.0f, (float)GF_SOIL_CLAY };
    ground_field_brush(&b);
    b.op = GF_OP_PLOW, b.value = 25.0f;
    ground_field_brush(&b);
    b.op = GF_OP_WET, b.strength = 1.0f;
    ground_field_brush(&b);
}

// the deepest rut in a lane's stretch x0..x1, and the most packed of its rut cells (deeper than 0.3 cm: a spun cell is
// churned loose, a rolled one packed)
static void rut_at(float x0, float x1, float y0, float y1, float* depth, float* comp) {
    *depth = 0.0f, *comp = 0.0f;
    for (float x = x0; x <= x1; x += 10.0f)
        for (float y = y0; y <= y1; y += 5.0f) {
            GroundSample s;
            if (!ground_field_sample(x, y, &s)) continue;
            if (-s.height_cm > *depth) *depth = -s.height_cm;
            if (-s.height_cm > 0.3f && s.compaction > *comp) *comp = s.compaction;
        }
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
    if (T.frame == 2) T.t0 = re_time_seconds();
    double el = T.t0 > 0.0 ? re_time_seconds() - T.t0 : 0.0;
    for (int i = 0; i < 3; i++) {
        VehControls c = { 0 };
        c.throttle = el < 6.0 ? (i == 2 ? 1.0f : 0.45f) : 0.0f, c.brake = el < 6.0 ? 0.0f : 1.0f;
        vehicle_set_controls(w, T.car[i], &c);
        VehInfo vi;
        if (el > 1.0 && el < 6.0 && vehicle_info(w, T.car[i], &vi)) {
            T.sink_max[i] = fmaxf(T.sink_max[i], vi.sink_cm);
            T.slip_sum[i] += vi.drive_slip, T.slip_n[i]++;
        }
    }
    if (el > 1.0 && el < 6.0) T.ms_sum += vehicle_stats()->ms, T.ms_n++;
    if (el >= 6.0 && !T.measured) {
        T.measured = true;
        for (int i = 0; i < 3; i++) {
            vehicle_info(w, T.car[i], &T.info[i]);
            T.dist[i] = (T.info[i].pos[0] - T.start_x[i]) * 0.01f;
        }
    }
}

bool vehicle_soil_test_setup(Editor* ed) {
    memset(&T, 0, sizeof T);
    remove_files();
    World* w = &ed->world;
    ecs_shutdown(w);
    ecs_init(w);
    ed->selected = ENTITY_NONE;
    Entity land = actor(w, COMP_BIT(COMP_LANDSCAPE), "Landscape", 0, 0, 0);
    CLandscape* lc = ecs_get(w, land, COMP_LANDSCAPE);
    snprintf(lc->name, sizeof lc->name, LAND_NAME);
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
    CHECK(ground_field_stats()->fields == 1, "the landscape's Ground Field");
    if (T.fail) return false;
    mud_lane(300.0f, 900.0f);   // B
    mud_lane(1500.0f, 2100.0f); // C
    VehicleAsset* a = veh_temp("VH_SoilTestCar", VT_CAR);
    CHECK(a != NULL, "the Car template");
    if (T.fail) return false;
    const float ys[3] = { -600.0f, 600.0f, 1800.0f };
    for (int i = 0; i < 3; i++) {
        char nm[24];
        snprintf(nm, sizeof nm, "Car_%c", 'A' + i);
        T.start_x[i] = -4000.0f;
        T.car[i] = vehicle_spawn(w, a->hash, (float[3]){ T.start_x[i], ys[i], veh_rest_height(a) + 5.0f }, 0.0f, nm);
        CHECK(T.car[i] != ENTITY_NONE, "the car %s", nm);
    }
    // C's wall at its bumper
    Entity wall = editor_spawn_shape(ed, SHAPE_CUBE, (float[3]){ T.start_x[2] + a->extent[0] + 45.0f, ys[2], 80.0f }, 0.0);
    CTransform* wt = ecs_get(w, wall, COMP_TRANSFORM);
    if (wt) wt->scale[0] = 0.4f, wt->scale[1] = 4.0f, wt->scale[2] = 1.6f, wt->flags = MOBILITY_STATIC;
    ed->cam.pos[0] = -4800.0f, ed->cam.pos[1] = -1500.0f, ed->cam.pos[2] = 600.0f;
    ed->cam.yaw = 35.0f, ed->cam.pitch = -18.0f;
    ed->test_step = step;
    editor_play(ed, 0.0);
    for (int i = 0; i < 3; i++) vehicle_set_engine(w, T.car[i], true);
    return !T.fail;
}

bool vehicle_soil_test_check(Editor* ed) {
    (void)ed;
    CHECK(T.measured, "the 6 s of driving were not reached");
    if (T.fail) return false;
    float slip[3];
    for (int i = 0; i < 3; i++) slip[i] = T.slip_n[i] ? T.slip_sum[i] / (float)T.slip_n[i] : 0.0f;
    float ra, ca, rb, cb, rc, cc;
    rut_at(T.start_x[0] + 500.0f, T.start_x[0] + 800.0f, -900.0f, -300.0f, &ra, &ca);
    rut_at(T.start_x[1] - 300.0f, T.start_x[1] + T.dist[1] * 100.0f + 300.0f, 300.0f, 900.0f, &rb, &cb); // (where it went)
    rut_at(T.start_x[2] - 300.0f, T.start_x[2] + 300.0f, 1500.0f, 2100.0f, &rc, &cc);
    printf("[RealEngine] vehicle_soil: A firm loam: %.1f m in 6 s, sinkage %.1f cm, slip %.2f, rut %.1f cm (compaction %.2f), resistance %.0f N\n",
           T.dist[0], T.sink_max[0], slip[0], ra, ca, T.info[0].soil_resistance_n);
    printf("[RealEngine] vehicle_soil: B soaked plowed clay: %.1f m, sinkage %.1f cm, slip %.2f, rut %.1f cm (compaction %.2f), resistance %.0f N\n",
           T.dist[1], T.sink_max[1], slip[1], rb, cb, T.info[1].soil_resistance_n);
    printf("[RealEngine] vehicle_soil: C against the wall in the mud: %.1f m, slip %.2f, dug %.1f cm under its wheels\n", T.dist[2], slip[2], rc);
    double ms = T.ms_n ? T.ms_sum / T.ms_n : 0.0;
    printf("[RealEngine] vehicle_soil: the vehicles' simulation %.3f ms a frame (3 cars, %d substeps each, the soil read and stamped)\n", ms, 4);
    CHECK(T.info[0].wheels_on_soil > 0 && T.info[1].wheels_on_soil > 0, "the wheels on the soil (A %u, B %u)", T.info[0].wheels_on_soil, T.info[1].wheels_on_soil);
    CHECK(T.sink_max[1] > 2.0f * T.sink_max[0] && T.sink_max[1] > 3.0f, "the mud sinks the wheels deeper (A %.1f cm, B %.1f cm)", T.sink_max[0], T.sink_max[1]);
    CHECK(slip[1] > slip[0] + 0.05f, "the mud makes the wheels slip (A %.2f, B %.2f)", slip[0], slip[1]);
    CHECK(T.dist[0] > 20.0f && T.dist[1] < 0.8f * T.dist[0], "the mud slows it (A %.1f m, B %.1f m)", T.dist[0], T.dist[1]);
    CHECK(rb > 2.0f && rb > ra + 1.0f && cb > 0.5f, "the ruts (A %.1f cm, B %.1f cm compaction %.2f)", ra, rb, cb);
    CHECK(T.dist[2] < 2.0f && rc > rb + 3.0f, "C spinning in place digs (moved %.1f m, dug %.1f cm, B's rut %.1f cm)", T.dist[2], rc, rb);
    CHECK(ms < 0.5, "the vehicles' cost %.3f ms", ms);
    remove_files();
    printf("[RealEngine] vehicle_soil: %s\n", T.fail ? "failed" : "Tire and soil OK");
    return !T.fail;
}
