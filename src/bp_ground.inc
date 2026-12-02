// (2026-11-26, N2) Included at the end of bp_vm.c: the Ground Field's nodes (ground_field.h): Apply Ground Brush (the
// farm tools' work on the soil), Get Ground State (a point's soil), Get Ground Stage Coverage (how much of a field is
// plowed, seeded, ripe).
#include "ground_field.h"
#include "scene_capture.h" // (N7)
#include "calendar.h" // (N13)

static const char* const g_soil_names[GF_SOIL_COUNT] = { "Loam", "Clay", "Sand", "Peat", "Gravel" };
static const char* const g_stage_names[GF_STAGE_COUNT] = { "Raw", "Plowed", "Harrowed", "Seeded", "Sprouted", "Growing", "Ripe", "Harvested", "Mulched", "Weedy" };

static bool ground_native(Inst* in, uint32_t kind, const BpValue* A, const BpValue* B, const BpValue* C, BpValue* D) {
    const BpValue* np = V.np;
    switch (kind) {
    case BPK_APPLY_GROUND_BRUSH: { // Operation, Location, Direction, Width, Length, Strength, Value -> Return Value
        uint32_t n = 0;
        if (!V.editor_cs) {
            GroundBrush b = { (int)A->v[0], { B->v[0], B->v[1] }, { C->v[0], C->v[1] }, np[0].v[0], np[1].v[0], np[2].v[0], np[3].v[0] };
            n = ground_field_brush(&b);
        }
        memset(&D[0], 0, sizeof D[0]), D[0].v[0] = (float)n;
        return true;
    }
    case BPK_GET_GROUND_STATE: { // Location -> Valid, Height Offset, Compaction, Moisture, Fertility, Soil Type, Stage, Furrow Direction
        GroundSample s;
        bool ok = ground_field_sample(A->v[0], A->v[1], &s);
        memset(D, 0, sizeof *D * 8);
        D[0].v[0] = ok ? 1.0f : 0.0f, D[1].v[0] = s.height_cm, D[2].v[0] = s.compaction, D[3].v[0] = s.moisture, D[4].v[0] = s.fertility;
        set_str(&D[5], g_soil_names[s.type < GF_SOIL_COUNT ? s.type : 0]);
        set_str(&D[6], g_stage_names[s.stage < GF_STAGE_COUNT ? s.stage : 0]);
        D[7].v[0] = s.furrow_dir * 57.2957795f;
        return true;
    }
    case BPK_GET_GROUND_COVERAGE: { // Min, Max, Stage -> Return Value (share), Cell Count
        float mn[2] = { fminf(A->v[0], B->v[0]), fminf(A->v[1], B->v[1]) }, mx[2] = { fmaxf(A->v[0], B->v[0]), fmaxf(A->v[1], B->v[1]) };
        uint32_t total = 0, at = ground_field_count_stage(mn, mx, C->v[0] > 0.0f ? (uint32_t)C->v[0] : 0u, &total);
        memset(D, 0, sizeof *D * 2);
        D[0].v[0] = total ? (float)at / (float)total : 0.0f, D[1].v[0] = (float)total;
        return true;
    }
    case BPK_VEH_SOIL: { // (N3) Target (none: self) -> Wheels on Soil, Sinkage, Slip, Soil Resistance
        VehInfo vi;
        bool ok = vehicle_info(V.w, ent_of(A) ? ent_of(A) : in->e, &vi);
        memset(D, 0, sizeof *D * 4);
        if (ok) D[0].v[0] = (float)vi.wheels_on_soil, D[1].v[0] = vi.sink_cm, D[2].v[0] = vi.drive_slip, D[3].v[0] = vi.soil_resistance_n;
        return true;
    }
    // (N4) hitches: Target (none: self)
    case BPK_VEH_COUPLE: {
        bool ok = !V.editor_cs && vehicle_couple(V.w, ent_of(A) ? ent_of(A) : in->e, ent_of(B), C->v[0] != 0.0f);
        memset(&D[0], 0, sizeof D[0]), D[0].v[0] = ok ? 1.0f : 0.0f;
        return true;
    }
    case BPK_VEH_UNCOUPLE:
        if (!V.editor_cs) vehicle_uncouple(V.w, ent_of(A) ? ent_of(A) : in->e);
        return true;
    case BPK_VEH_HITCH_LIFT:
        if (!V.editor_cs) vehicle_set_hitch_lift(V.w, ent_of(A) ? ent_of(A) : in->e, B->v[0]);
        return true;
    case BPK_VEH_PTO:
        if (!V.editor_cs) vehicle_set_pto(V.w, ent_of(A) ? ent_of(A) : in->e, B->v[0] != 0.0f);
        return true;
    case BPK_VEH_HITCH_STATE: { // -> Towed By, Lift, Hitch Force, Draft, Tool Depth, PTO On, PTO Power
        VehInfo vi;
        bool ok = vehicle_info(V.w, ent_of(A) ? ent_of(A) : in->e, &vi);
        memset(D, 0, sizeof *D * 7);
        if (ok) {
            set_ent(&D[0], (Entity)vi.towed_by);
            D[1].v[0] = vi.hitch_lift, D[2].v[0] = vi.hitch_force_n, D[3].v[0] = vi.draft_n, D[4].v[0] = vi.tool_depth_cm;
            D[5].v[0] = vi.pto_on ? 1.0f : 0.0f, D[6].v[0] = vi.pto_kw;
        }
        return true;
    }
    // (N7) Scene Capture
    case BPK_SCREEN_SET_CAMERA: {
        bool ok = !V.editor_cs && scene_capture_show(V.w, ent_of(A) ? ent_of(A) : in->e, ent_of(B));
        memset(&D[0], 0, sizeof D[0]), D[0].v[0] = ok ? 1.0f : 0.0f;
        return true;
    }
    case BPK_SCREEN_SET_STATIC:
        if (!V.editor_cs) scene_capture_static(V.w, ent_of(A) ? ent_of(A) : in->e, B->v[0]);
        return true;
    case BPK_GET_COMPONENT_WIDGET: {
        Entity e = scene_capture_widget(ent_of(A) ? ent_of(A) : in->e);
        set_ent(&D[0], e);
        return true;
    }
    case BPK_GET_CALENDAR: { // (N13)
        const CalendarState* c = calendar_state();
        for (int k = 0; k < 5; k++) memset(&D[k], 0, sizeof D[k]);
        D[0].v[0] = (float)c->day, D[1].v[0] = (float)c->season, D[2].v[0] = (float)c->year, D[3].v[0] = c->temperature, D[4].v[0] = c->daylight_hours;
        return true;
    }
    case BPK_SET_CALENDAR:
        if (!V.editor_cs) {
            calendar_set(A->v[0] > 0.0f ? (uint32_t)A->v[0] : 0u, B->v[0] > 0.0f ? (uint32_t)B->v[0] : 0u, C->v[0]);
            calendar_set_drive_sun(np[0].v[0] != 0.0f);
        }
        return true;
    case BPK_SKIP_TIME:
        if (!V.editor_cs) calendar_skip(A->v[0]), ground_field_rain_skip(A->v[0] * 3600.0f); // (the soil dries while asleep)
        return true;
    case BPK_CAMERA_SET_CAPTURE:
        if (!V.editor_cs) scene_capture_set_camera(V.w, ent_of(A) ? ent_of(A) : in->e, B->v[0] > 0.0f ? (uint32_t)B->v[0] : 0u, C->v[0]);
        return true;
    default: return false;
    }
}
