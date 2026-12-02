// (2026-11-26, lote 4 terror) --horror4-test <mode> (notas-dev/plugins-genero.md): the terror plugins T10, T12, T16,
// T17, T20, T22, T25 and the engine's parts they use (the AI's sight rules, the view's lean, the doors held ajar,
// the lights' level):
//   sanity (T10): in the dark with a creature in view it drops, the tension rises, hallucinations come; a light and no
//     creature: it comes back; Restore Sanity;
//   grab (T12): a crate pulled to the hands and thrown; a plug carried into a socket powers its door; a swing point
//     flings the player up and ahead;
//   mask (T16): an AI agent sees the player; masked, not from 900 cm, but from 300 cm; unmasked and tagged Player.Hidden
//     (the hiding spots: lote 2), not at all;
//   lore (T17): a note and a tape taken walking by, the diary page by node; the journal's counts and entries in order;
//   crawler (T20): along a route up a wall, across the ceiling (upside down), through a vent (hidden), freezing now
//     and then, looping;
//   peek (T22): the view leans 35 cm aside and rolls 12 degrees, back upright; a door held ajar, shut again;
//   lighting (T25): a zone's lights out (the one outside it stays), the red emergency light, back as they were; a
//     motion light on while the player walks under it, off after.
// Each prints the plugins' tick CPU ms a frame.
#include "horror4_test.h"

#include <math.h>
#include <stdio.h>
#include <string.h>

#include "ai.h"
#include "blueprint.h"
#include "components.h"
#include "ecs.h"
#include "editor.h"
#include "gameplay_tags.h"
#include "interaction.h"
#include "platform.h"
#include "plugin_api.h"
#include "plugins.h"
#include "spline.h"
#include "terror.h"

enum { H_SANITY = 1, H_GRAB, H_MASK, H_LORE, H_CRAWLER, H_PEEK, H_LIGHTING };
static const char* const k_mode[] = { "", "sanity", "grab", "mask", "lore", "crawler", "peek", "lighting" };

static struct {
    int mode, phase, frame;
    bool fail, done, ok[24];
    double played, ms; // played: the game's own seconds (the steps' dt, clamped as the simulation's)
    uint32_t frames;
    Entity player, a[12];
    float f[24], eye[3];
    uint32_t u[16];
} T;

#define CHECK(c, ...) do { if (!(c)) { printf("[RealEngine] FAIL: horror4_test %s: ", k_mode[T.mode]); printf(__VA_ARGS__); printf("\n"); T.fail = true; } } while (0)

static Entity actor(World* w, uint64_t extra, const char* name, float x, float y, float z) {
    Entity e = ecs_create(w, COMP_BIT(COMP_NAME) | COMP_BIT(COMP_TRANSFORM) | extra);
    if (!e) return e;
    snprintf(((CName*)ecs_get(w, e, COMP_NAME))->text, RE_NAME_MAX, "%s", name);
    CTransform* t = ecs_get(w, e, COMP_TRANSFORM);
    t->location[0] = x, t->location[1] = y, t->location[2] = z, t->flags = MOBILITY_MOVABLE;
    t->scale[0] = t->scale[1] = t->scale[2] = 1.0f;
    return e;
}
static Entity box(World* w, const char* name, float x, float y, float z, float s) {
    Entity e = actor(w, COMP_BIT(COMP_STATIC_MESH), name, x, y, z);
    CTransform* t = ecs_get(w, e, COMP_TRANSFORM);
    t->scale[0] = t->scale[1] = t->scale[2] = s;
    CStaticMesh* m = ecs_get(w, e, COMP_STATIC_MESH);
    m->mesh = SHAPE_CUBE, m->uv_scale = 1.0f, m->roughness = 0.6f, m->cast_shadow = 1;
    m->base_color[0] = m->base_color[1] = m->base_color[2] = 0.5f;
    return e;
}
static Entity light(World* w, const char* name, float x, float y, float z, float cd) {
    Entity e = actor(w, COMP_BIT(COMP_LIGHT), name, x, y, z);
    CLight* l = ecs_get(w, e, COMP_LIGHT);
    l->type = LIGHT_POINT, l->intensity = cd, l->attenuation_radius = 1000.0f, l->source_radius = 5.0f;
    l->color[0] = l->color[1] = l->color[2] = 1.0f;
    return e;
}
static Entity door(World* w, const char* name, float x, float y) {
    Entity e = actor(w, COMP_BIT(COMP_DEVICE) | COMP_BIT(COMP_INTERACTABLE) | COMP_BIT(COMP_STATIC_MESH), name, x, y, 100.0f);
    interaction_setup_device(w, e, DEV_DOOR);
    return e;
}
static const float* loc(World* w, Entity e) {
    static const float z[3];
    const CTransform* t = ecs_alive(w, e) ? ecs_get(w, e, COMP_TRANSFORM) : NULL;
    return t ? t->location : z;
}
static float dist(const float a[3], const float b[3]) {
    float d[3] = { a[0] - b[0], a[1] - b[1], a[2] - b[2] };
    return sqrtf(d[0] * d[0] + d[1] * d[1] + d[2] * d[2]);
}
static void place(World* w, Entity e, float x, float y, float z) {
    CTransform* t = ecs_get(w, e, COMP_TRANSFORM);
    if (t) t->location[0] = x, t->location[1] = y, t->location[2] = z, ecs_touch(w, e);
}
static bool pcomp(World* w, Entity e, const char* comp) {
    int ci = plugin_comp_find(comp);
    CHECK(ci >= 0, "the plugin is not enabled (no %s component)", comp);
    return e && ci >= 0 && plugin_comp_add(w, e, ci) != 0;
}
static void pset(World* w, Entity e, const char* comp, const char* field, float x) {
    RePluginValue v;
    memset(&v, 0, sizeof v);
    v.v[0] = x;
    plugin_comp_set(w, e, comp, field, &v);
}
static void pset_s(World* w, Entity e, const char* comp, const char* field, const char* s) {
    RePluginValue v;
    memset(&v, 0, sizeof v);
    plugin_value_string(&v, s);
    plugin_comp_set(w, e, comp, field, &v);
}
static void pset_a(World* w, Entity e, const char* comp, const char* field, Entity a) {
    RePluginValue v;
    memset(&v, 0, sizeof v);
    re_value_set_actor(&v, a);
    plugin_comp_set(w, e, comp, field, &v);
}
static float pget(World* w, Entity e, const char* comp, const char* field) {
    RePluginValue v;
    memset(&v, 0, sizeof v);
    return plugin_comp_get(w, e, comp, field, &v) ? v.v[0] : -1.0f;
}
static RePluginValue va(Entity e) {
    RePluginValue v;
    memset(&v, 0, sizeof v);
    re_value_set_actor(&v, e);
    return v;
}
static RePluginValue vf(float x) {
    RePluginValue v;
    memset(&v, 0, sizeof v);
    v.v[0] = x;
    return v;
}
static bool call(const char* fn, const RePluginValue* in, uint32_t nin, RePluginValue* out, uint32_t nout) {
    int f = plugin_fn_find(fn);
    CHECK(f >= 0, "the plugin's node %s is missing", fn);
    if (out && nout) memset(out, 0, sizeof(RePluginValue) * nout);
    return f >= 0 && plugin_fn_call_v(f, in, nin, out, nout);
}
static void walk(World* w, float x) {
    CCharacter* c = ecs_alive(w, T.player) ? ecs_get(w, T.player, COMP_CHARACTER) : NULL;
    if (c) c->input[0] = x, c->input[1] = 0.0f;
}
static bool view(World* w, float pos[3], float* yaw, float* roll) {
    float pitch = 0.0f, r = 0.0f, y = 0.0f;
    bool ok = bp_player_camera_ex(w, pos, &y, &pitch, &r, NULL);
    if (yaw) *yaw = y;
    if (roll) *roll = r;
    return ok;
}

static void world_base(Editor* ed) {
    World* w = &ed->world;
    ecs_shutdown(w);
    ecs_init(w);
    ed->selected = ENTITY_NONE;
    Entity f = box(w, "Floor", 0, 0, -50, 1.0f);
    CTransform* ft = ecs_get(w, f, COMP_TRANSFORM);
    ft->scale[0] = ft->scale[1] = 80.0f, ft->flags = MOBILITY_STATIC;
    Entity k = actor(w, COMP_BIT(COMP_LIGHT), "Sky", 0, 0, 1900);
    CLight* kl = ecs_get(w, k, COMP_LIGHT);
    kl->type = LIGHT_SKY, kl->intensity = 0.05f, kl->color[0] = kl->color[1] = kl->color[2] = 1.0f; // (a dark night: no sun)
    T.player = actor(w, COMP_BIT(COMP_CHARACTER), "Player", 0, 0, 100);
    CCharacter* c = ecs_get(w, T.player, COMP_CHARACTER);
    c->max_walk_speed = 300.0f, c->jump_z_velocity = 420.0f, c->gravity_scale = 1.0f, c->radius = 34.0f, c->half_height = 88.0f;
    c->auto_possess = 1, c->camera_distance = 0.0f;
    ed->cam.pos[0] = -300.0f, ed->cam.pos[1] = 0.0f, ed->cam.pos[2] = 200.0f, ed->cam.yaw = 0.0f, ed->cam.pitch = -5.0f;
}

// --- sanity (T10) ---
static bool sanity_setup(World* w) {
    T.a[0] = box(w, "Creature", 600, 0, 60, 1.0f);
    gt_add(w, T.a[0], "Creature");
    bool ok = pcomp(w, T.player, "Sanity");
    pset(w, T.player, "Sanity", "Dark Drain", 10.0f), pset(w, T.player, "Sanity", "Hallucinate Below", 80.0f), pset(w, T.player, "Sanity", "Recover", 10.0f);
    return ok;
}
static void sanity_step(World* w, double el) {
    RePluginValue out[4];
    if (T.phase == 0 && el > 2.5) { // the dark, the creature in view: 16 a second
        call("Get Sanity", NULL, 0, out, 4);
        T.f[0] = out[0].v[0], T.ok[0] = out[1].v[0] != 0.0f, T.ok[1] = out[2].v[0] != 0.0f;
        T.f[1] = terror_tension_target();
        T.phase = 1;
    } else if (T.phase == 1 && el > 3.6) { // a hallucination by now; then a light, the creature gone
        T.u[0] = (uint32_t)pget(w, T.player, "Sanity", "Episodes");
        float p[3];
        view(w, p, NULL, NULL);
        T.a[1] = light(w, "Lamp", p[0] + 80.0f, p[1], p[2] + 40.0f, 400.0f);
        place(w, T.a[0], -2000.0f, 0.0f, 60.0f);
        call("Get Sanity", NULL, 0, out, 4);
        T.f[2] = out[0].v[0], T.f[9] = (float)el;
        T.phase = 2;
    } else if (T.phase == 2 && el - T.f[9] > 1.5) {
        call("Get Sanity", NULL, 0, out, 4);
        T.f[3] = out[0].v[0], T.ok[2] = out[1].v[0] == 0.0f && out[2].v[0] == 0.0f, T.f[4] = out[3].v[0];
        RePluginValue in = vf(5.0f);
        call("Restore Sanity", &in, 1, NULL, 0);
        call("Get Sanity", NULL, 0, out, 4);
        T.f[5] = out[0].v[0];
        T.done = true;
    }
}
static void sanity_check(void) {
    printf("[RealEngine] horror4_test sanity: dark %d, sees the creature %d, sanity %.1f after 2.5 s (tension to %.2f), %u hallucinations; lit (%.0f lux): %.1f -> %.1f in 1.5 s, restored to %.1f\n",
           T.ok[0], T.ok[1], T.f[0], T.f[1], T.u[0], T.f[4], T.f[2], T.f[3], T.f[5]);
    CHECK(T.ok[0] && T.ok[1], "the dark %d / the creature in view %d not felt", T.ok[0], T.ok[1]);
    CHECK(T.f[0] > 50.0f && T.f[0] < 70.0f, "sanity %.1f after 2.5 s (16 a second: about 60)", T.f[0]);
    CHECK(T.f[1] > 0.3f, "the tension did not follow (%.2f)", T.f[1]);
    CHECK(T.u[0] >= 1, "no hallucination under 80");
    CHECK(T.ok[2] && T.f[4] > 5.0f && T.f[3] > T.f[2] + 10.0f, "in the light it did not come back (%.0f lux, %.1f -> %.1f)", T.f[4], T.f[2], T.f[3]);
    CHECK(fabsf(T.f[5] - T.f[3] - 5.0f) < 0.6f, "Restore Sanity: %.1f -> %.1f (+5)", T.f[3], T.f[5]);
}

// --- grab (T12) ---
static bool grab_setup(World* w) {
    T.a[0] = box(w, "Crate", 400, 0, 160, 0.3f);
    gt_add(w, T.a[0], "Grabbable");
    T.a[1] = box(w, "Plug", 2000, 0, 160, 0.1f);
    T.a[2] = actor(w, 0, "Socket", 2000, 2000, 160);
    T.a[3] = door(w, "Door", 800, 600);
    T.a[4] = box(w, "Hook", 2000, -2000, 260, 0.2f);
    bool ok = pcomp(w, T.player, "Grab Tool") && pcomp(w, T.a[1], "Cable Plug") && pcomp(w, T.a[2], "Power Socket");
    pset_a(w, T.a[2], "Power Socket", "Target", T.a[3]);
    return ok;
}
static void grab_step(World* w, double el) {
    RePluginValue in[1], out[3];
    float p[3], yaw;
    view(w, p, &yaw, NULL);
    switch (T.phase) {
    case 0: // the crate at the eye's height, 400 ahead
        if (el < 0.5) break;
        place(w, T.a[0], p[0] + 400.0f, p[1], p[2]);
        T.phase = 1, T.f[9] = (float)el;
        break;
    case 1:
        if (el - T.f[9] < 0.2) break;
        call("Grab", NULL, 0, out, 2);
        T.ok[0] = out[0].v[0] != 0.0f && re_value_actor(&out[1]) == T.a[0];
        T.phase = 2, T.f[9] = (float)el;
        break;
    case 2: // pulled to the hands
        if (el - T.f[9] < 0.8) break;
        T.f[0] = dist(loc(w, T.a[0]), p);
        in[0] = vf(500.0f);
        call("Release", in, 1, NULL, 0);
        call("Get Grab State", NULL, 0, out, 3);
        T.ok[1] = re_value_actor(&out[0]) == 0;
        // the plug ahead, its socket beside the hands' place
        place(w, T.a[0], -3000.0f, 0.0f, 100.0f);
        place(w, T.a[1], p[0] + 350.0f, p[1], p[2]);
        place(w, T.a[2], p[0] + 120.0f, p[1] - 45.0f, p[2] - 20.0f);
        T.phase = 3, T.f[9] = (float)el;
        break;
    case 3:
        if (el - T.f[9] < 0.2) break;
        call("Grab", NULL, 0, out, 2);
        T.ok[2] = re_value_actor(&out[1]) == T.a[1];
        T.phase = 4, T.f[9] = (float)el;
        break;
    case 4: // plugged in: the door powered
        if (pget(w, T.a[2], "Power Socket", "Powered") == 1.0f) {
            T.ok[3] = interaction_device_active(w, T.a[3]) && dist(loc(w, T.a[1]), loc(w, T.a[2])) < 1.0f;
            T.f[1] = (float)el - T.f[9];
            place(w, T.a[4], p[0] + 500.0f, p[1], p[2] + 100.0f); // the swing point, up ahead
            T.phase = 5, T.f[9] = (float)el;
        } else if (el - T.f[9] > 3.0)
            T.phase = 9;
        break;
    case 5:
        if (el - T.f[9] < 0.2) break;
        gt_add(w, T.a[4], "SwingPoint");
        T.f[2] = loc(w, T.player)[0], T.f[3] = loc(w, T.player)[2];
        call("Grab", NULL, 0, out, 2);
        T.ok[4] = re_value_actor(&out[1]) == T.a[4];
        T.phase = 6, T.f[9] = (float)el, T.f[4] = T.f[3];
        break;
    case 6: // flung: up and ahead
        T.f[4] = fmaxf(T.f[4], loc(w, T.player)[2]);
        if (el - T.f[9] > 0.6) T.f[5] = loc(w, T.player)[0], T.done = true;
        break;
    default: T.done = true; break;
    }
}
static void grab_check(void) {
    printf("[RealEngine] horror4_test grab: the crate grabbed %d, %.0f cm from the eye held, released %d; the plug grabbed %d, plugged in after %.2f s, the door on %d;"
           " the swing %d: up %.0f cm, ahead %.0f cm\n", T.ok[0], T.f[0], T.ok[1], T.ok[2], T.f[1], T.ok[3], T.ok[4], T.f[4] - T.f[3], T.f[5] - T.f[2]);
    CHECK(T.phase != 9, "the plug never reached its socket");
    CHECK(T.ok[0] && T.f[0] > 90.0f && T.f[0] < 150.0f && T.ok[1], "the crate: grabbed %d, held %.0f cm from the eye (120), released %d", T.ok[0], T.f[0], T.ok[1]);
    CHECK(T.ok[2] && T.ok[3], "the plug: grabbed %d, the socket powering the door %d", T.ok[2], T.ok[3]);
    CHECK(T.ok[4] && T.f[4] - T.f[3] > 30.0f && T.f[5] - T.f[2] > 100.0f, "the swing: picked %d, up %.0f cm, ahead %.0f cm", T.ok[4], T.f[4] - T.f[3], T.f[5] - T.f[2]);
}

// --- mask (T16) ---
static bool agent_sees(Entity pawn) {
    AiDebug d[16];
    uint32_t n = ai_debug(d, 16);
    for (uint32_t i = 0; i < n; i++)
        if (d[i].pawn == pawn) return d[i].sees;
    return false;
}
static bool mask_setup(World* w) {
    T.a[0] = actor(w, COMP_BIT(COMP_CHARACTER) | COMP_BIT(COMP_AI_AGENT), "Watcher", 900, 0, 92);
    ((CTransform*)ecs_get(w, T.a[0], COMP_TRANSFORM))->rotation[1] = 180.0f;
    CCharacter* c = ecs_get(w, T.a[0], COMP_CHARACTER);
    c->max_walk_speed = 300.0f, c->gravity_scale = 1.0f, c->radius = 34.0f, c->half_height = 88.0f;
    CAIAgent* a = ecs_get(w, T.a[0], COMP_AI_AGENT);
    a->mode = AI_MODE_NONE, a->team = 1, a->sight_radius = 2000.0f, a->sight_angle = 120.0f;
    return pcomp(w, T.player, "Mask");
}
static void mask_step(World* w, double el) {
    RePluginValue in[1], out[2];
    bool sees = agent_sees(T.a[0]);
    switch (T.phase) {
    case 0:
        if (el > 1.5) T.ok[0] = sees, T.phase = 1, in[0] = vf(1.0f), call("Wear Mask", in, 1, NULL, 0), T.f[9] = (float)el;
        break;
    case 1: // masked: not from 900 cm
        if (el - T.f[9] > 1.5) {
            T.ok[1] = !sees, T.ok[2] = gt_has(w, T.player, "Player.Disguised", true);
            call("Is Masked", NULL, 0, out, 2);
            T.ok[3] = out[0].v[0] != 0.0f && out[1].v[0] != 0.0f;
            place(w, T.player, 600.0f, 0.0f, loc(w, T.player)[2]); // 300 cm from it
            T.phase = 2, T.f[9] = (float)el;
        }
        break;
    case 2: // close: it sees through
        if (el - T.f[9] > 1.5) {
            T.ok[4] = sees;
            in[0] = vf(0.0f), call("Wear Mask", in, 1, NULL, 0);
            place(w, T.player, 0.0f, 0.0f, loc(w, T.player)[2]);
            gt_add(w, T.player, "Player.Hidden"); // (lote 2's hiding spots: never seen)
            T.phase = 3, T.f[9] = (float)el;
        }
        break;
    case 3:
        if (el - T.f[9] > 1.5) T.ok[5] = !sees && !gt_has(w, T.player, "Player.Disguised", true), T.u[0] = (uint32_t)pget(w, T.player, "Mask", "Uses"), T.done = true;
        break;
    default: break;
    }
}
static void mask_check(void) {
    printf("[RealEngine] horror4_test mask: seen bare from 900 cm %d; masked: unseen %d (tagged %d, effective %d), seen from 300 cm %d; hidden (Player.Hidden) unseen %d; uses %u\n",
           T.ok[0], T.ok[1], T.ok[2], T.ok[3], T.ok[4], T.ok[5], T.u[0]);
    CHECK(T.ok[0], "the agent never saw the bare player from 900 cm");
    CHECK(T.ok[1] && T.ok[2] && T.ok[3], "masked it still saw the player from 900 cm (unseen %d, tag %d, effective %d)", T.ok[1], T.ok[2], T.ok[3]);
    CHECK(T.ok[4], "masked, from 300 cm it did not see through");
    CHECK(T.ok[5] && T.u[0] == 1, "tagged Player.Hidden the agent saw the player (unseen %d), uses %u", T.ok[5], T.u[0]);
}

// --- lore (T17) ---
static bool lore_setup(World* w) {
    const char* titles[3] = { "First", "Second", "Third" };
    bool ok = true;
    for (int i = 0; i < 3; i++) {
        T.a[i] = box(w, titles[i], 200.0f + 200.0f * (float)i, 0.0f, 100.0f, 0.1f);
        ok &= pcomp(w, T.a[i], "Lore Item");
        pset_s(w, T.a[i], "Lore Item", "Title", titles[i]), pset_s(w, T.a[i], "Lore Item", "Text", "Words.");
        pset(w, T.a[i], "Lore Item", "Kind", (float)i);
    }
    pset(w, T.a[2], "Lore Item", "Pickup Range", 0.0f); // (the diary: by node only)
    return ok;
}
static void lore_step(World* w, double el) {
    RePluginValue in[1], out[4];
    walk(w, el > 0.3 && el < 3.0 ? 1.0f : 0.0f);
    if (T.phase == 0 && el > 3.3) {
        call("Get Lore Count", NULL, 0, out, 4);
        T.u[0] = (uint32_t)out[0].v[0];
        T.ok[0] = (((CTransform*)ecs_get(w, T.a[0], COMP_TRANSFORM))->flags & TRANSFORM_HIDDEN_GAME) != 0;
        in[0] = va(T.a[2]);
        call("Collect Lore", in, 1, out, 1);
        T.ok[1] = out[0].v[0] != 0.0f;
        call("Collect Lore", in, 1, out, 1);
        T.ok[2] = out[0].v[0] == 0.0f;
        call("Get Lore Count", NULL, 0, out, 4);
        T.u[1] = (uint32_t)out[0].v[0], T.u[2] = (uint32_t)out[1].v[0], T.u[3] = (uint32_t)out[2].v[0], T.u[4] = (uint32_t)out[3].v[0];
        bool order = true;
        for (int i = 0; i < 3; i++) {
            RePluginValue ix = vf((float)i);
            call("Get Lore Entry", &ix, 1, out, 4);
            order &= re_value_actor(&out[3]) == T.a[i] && (int)out[2].v[0] == i;
            if (i == 0) T.ok[4] = !strcmp(re_value_string(&out[0]), "First");
        }
        T.ok[3] = order;
        T.done = true;
    }
}
static void lore_check(void) {
    printf("[RealEngine] horror4_test lore: %u taken walking (hidden %d), the diary by node %d (twice refused %d); journal %u: %u notes, %u tapes, %u diary; in order %d, title %d\n",
           T.u[0], T.ok[0], T.ok[1], T.ok[2], T.u[1], T.u[2], T.u[3], T.u[4], T.ok[3], T.ok[4]);
    CHECK(T.u[0] == 2 && T.ok[0], "walking by it took %u (2: the note and the tape), hidden %d", T.u[0], T.ok[0]);
    CHECK(T.ok[1] && T.ok[2], "Collect Lore: the diary %d, a second time refused %d", T.ok[1], T.ok[2]);
    CHECK(T.u[1] == 3 && T.u[2] == 1 && T.u[3] == 1 && T.u[4] == 1, "the counts %u (%u %u %u)", T.u[1], T.u[2], T.u[3], T.u[4]);
    CHECK(T.ok[3] && T.ok[4], "the journal's entries not in the order found (%d) or the title (%d)", T.ok[3], T.ok[4]);
}

// --- crawler (T20) ---
static bool crawler_setup(World* w) {
    T.a[0] = actor(w, COMP_BIT(COMP_RAIL), "Route", 0, 0, 0);
    CRail* r = ecs_get(w, T.a[0], COMP_RAIL);
    spline_component_defaults(r, SPLINE_KIND_SPLINE);
    static const float pts[6][3] = { { 300, 300, 0 }, { 700, 300, 0 }, { 800, 300, 150 }, { 800, 300, 300 }, { 1300, 300, 300 }, { 1700, 300, 300 } };
    r->npoints = 6, memcpy(r->points, pts, sizeof pts);
    for (int i = 0; i < 6; i++) r->ptype[i] = 2; // (Linear: the corners kept)
    T.a[1] = box(w, "Crawler", 300, 300, 0, 0.4f);
    bool ok = pcomp(w, T.a[1], "Wall Crawler");
    pset_a(w, T.a[1], "Wall Crawler", "Route", T.a[0]), pset(w, T.a[1], "Wall Crawler", "Speed", 400.0f), pset(w, T.a[1], "Wall Crawler", "Twitch", 0.6f);
    // along it: the floor 0-400, the wall 400-~580, the ceiling to ~1080 (upside down), a vent ~1080-1480
    pset(w, T.a[1], "Wall Crawler", "Ceiling From", 750.0f), pset(w, T.a[1], "Wall Crawler", "Ceiling To", 1050.0f);
    pset(w, T.a[1], "Wall Crawler", "Vent From", 1150.0f), pset(w, T.a[1], "Wall Crawler", "Vent To", 1450.0f);
    return ok;
}
static void crawler_step(World* w, double el) {
    RePluginValue in[1] = { va(T.a[1]) }, out[4];
    call("Get Crawler State", in, 1, out, 4);
    float s = out[0].v[0];
    const CTransform* t = ecs_get(w, T.a[1], COMP_TRANSFORM);
    bool hidden = t && (t->flags & TRANSFORM_HIDDEN_GAME);
    if (s > 600.0f && s < 710.0f) T.f[0] = fmaxf(T.f[0], t->rotation[0]); // (up the wall: its vertical stretch, 580-730)
    if (s > 800.0f && s < 1000.0f) T.ok[0] = T.ok[0] || (fabsf(t->rotation[2] - 180.0f) < 1.0f && out[2].v[0] != 0.0f && t->location[2] > 290.0f);
    if (s > 1200.0f && s < 1400.0f) T.ok[1] = T.ok[1] || (hidden && out[1].v[0] != 0.0f);
    if (s < 300.0f) T.ok[2] = T.ok[2] || !hidden;
    if (T.frame > 4 && fabsf(s - T.f[1]) < 1e-3f) T.u[0]++; // (frozen)
    if (s + 100.0f < T.f[1]) T.u[1]++; // (looped)
    T.f[1] = s, T.u[2]++;
    if (el > 7.5) T.u[3] = (uint32_t)out[3].v[0], T.done = true;
}
static void crawler_check(void) {
    printf("[RealEngine] horror4_test crawler: pitch up the wall %.0f deg, upside down on the ceiling %d, hidden in the vent %d, shown again %d; frozen %u of %u frames, looped %u, vent entries %u\n",
           T.f[0], T.ok[0], T.ok[1], T.ok[2], T.u[0], T.u[2], T.u[1], T.u[3]);
    CHECK(T.f[0] > 60.0f, "it did not climb the wall (pitch %.0f)", T.f[0]);
    CHECK(T.ok[0], "not upside down on the ceiling");
    CHECK(T.ok[1] && T.ok[2], "the vent: hidden inside %d, shown after %d", T.ok[1], T.ok[2]);
    CHECK(T.u[0] > 5 && T.u[0] * 3 < T.u[2], "its gait did not freeze now and then (%u of %u frames)", T.u[0], T.u[2]);
    CHECK(T.u[1] >= 1 && T.u[3] >= 1, "it did not loop (%u) or enter the vent (%u)", T.u[1], T.u[3]);
}

// --- peek (T22) ---
static bool peek_setup(World* w) {
    T.a[0] = door(w, "Door", 300, 200);
    return pcomp(w, T.player, "Lean") && pcomp(w, T.a[0], "Peek Door") && (pset(w, T.a[0], "Peek Door", "Peek Amount", 0.2f), true);
}
static void peek_step(World* w, double el) {
    RePluginValue in[2], out[1];
    float p[3], yaw, roll;
    view(w, p, &yaw, &roll);
    switch (T.phase) {
    case 0:
        if (el < 0.8) break;
        memcpy(T.eye, p, 12), T.f[0] = yaw;
        in[0] = vf(1.0f), call("Set Lean", in, 1, NULL, 0);
        T.phase = 1, T.f[9] = (float)el;
        break;
    case 1: // leaned right: aside, a little down, rolled
        if (el - T.f[9] < 1.0) break;
        { float y = T.f[0] * 0.01745329f, d[3] = { p[0] - T.eye[0], p[1] - T.eye[1], p[2] - T.eye[2] };
          T.f[1] = d[0] * sinf(y) - d[1] * cosf(y), T.f[2] = d[2], T.f[3] = roll; }
        in[0] = vf(0.0f), call("Set Lean", in, 1, NULL, 0);
        T.phase = 2, T.f[9] = (float)el;
        break;
    case 2: // upright again; the door ajar
        if (el - T.f[9] < 1.0) break;
        T.f[4] = dist(p, T.eye), T.f[5] = roll;
        in[0] = va(T.a[0]), in[1] = vf(1.0f);
        call("Peek Door", in, 2, out, 1);
        T.ok[0] = out[0].v[0] != 0.0f;
        T.phase = 3, T.f[9] = (float)el;
        break;
    case 3:
        if (el - T.f[9] < 1.5) break;
        in[0] = va(T.a[0]), call("Get Door Peek", in, 1, out, 1), T.f[6] = out[0].v[0];
        T.ok[1] = !interaction_device_active(w, T.a[0]);
        in[1] = vf(0.0f), call("Peek Door", in, 2, out, 1);
        T.phase = 4, T.f[9] = (float)el;
        break;
    case 4:
        if (el - T.f[9] < 1.5) break;
        in[0] = va(T.a[0]), call("Get Door Peek", in, 1, out, 1), T.f[7] = out[0].v[0];
        T.done = true;
        break;
    default: break;
    }
}
static void peek_check(void) {
    printf("[RealEngine] horror4_test peek: leaned %.1f cm aside, %.1f cm down, rolled %.1f deg; upright again %.2f cm, %.2f deg; the door ajar %.3f (closed %d), shut %.3f\n",
           T.f[1], -T.f[2], T.f[3], T.f[4], T.f[5], T.f[6], T.ok[1], T.f[7]);
    CHECK(fabsf(T.f[1] - 35.0f) < 2.0f && T.f[2] < -2.0f && fabsf(T.f[3] - 12.0f) < 1.0f, "the lean: %.1f cm aside (35), %.1f up, roll %.1f (12)", T.f[1], T.f[2], T.f[3]);
    CHECK(T.f[4] < 1.0f && fabsf(T.f[5]) < 0.2f, "not upright again (%.2f cm, %.2f deg)", T.f[4], T.f[5]);
    CHECK(T.ok[0] && fabsf(T.f[6] - 0.2f) < 0.01f && T.ok[1] && T.f[7] < 0.01f, "the door ajar: %d, %.3f (0.2), closed %d, shut %.3f", T.ok[0], T.f[6], T.ok[1], T.f[7]);
}

// --- lighting (T25) ---
static float light_in(World* w, Entity e) {
    const CLight* l = ecs_get(w, e, COMP_LIGHT);
    return l ? l->intensity : -1.0f;
}
static float light_g(World* w, Entity e) {
    const CLight* l = ecs_get(w, e, COMP_LIGHT);
    return l ? l->color[1] : -1.0f;
}
static bool lighting_setup(World* w) {
    T.a[0] = actor(w, 0, "Zone", 600, 0, 0);
    for (int i = 0; i < 3; i++) T.a[1 + i] = light(w, "Zone Light", 400.0f + 200.0f * (float)i, 150.0f, 250.0f, 300.0f);
    T.a[4] = light(w, "Outside Light", 3000, 0, 250, 300.0f);
    T.a[5] = light(w, "Motion Light", 900, -300, 250, 500.0f);
    bool ok = pcomp(w, T.a[0], "Light Zone") && pcomp(w, T.a[5], "Motion Light");
    pset(w, T.a[0], "Light Zone", "Radius", 600.0f), pset(w, T.a[5], "Motion Light", "On Seconds", 1.0f), pset(w, T.a[5], "Motion Light", "Radius", 500.0f);
    return ok;
}
static void lighting_step(World* w, double el) {
    RePluginValue in[2], out[3];
    switch (T.phase) {
    case 0:
        if (el < 0.5) break;
        T.f[0] = light_in(w, T.a[5]); // (the motion light: off with nothing moving)
        in[0] = va(T.a[0]), in[1] = vf(1.0f);
        call("Set Zone Blackout", in, 2, NULL, 0);
        T.phase = 1, T.f[9] = (float)el;
        break;
    case 1: // out (the one outside lit)
        if (el - T.f[9] < 0.25) T.f[1] = fmaxf(T.f[1], light_in(w, T.a[1])), T.f[2] = T.f[2] == 0.0f ? 1e9f : T.f[2], T.f[2] = fminf(T.f[2], light_in(w, T.a[1]));
        if (el - T.f[9] < 0.8) break;
        T.f[3] = light_in(w, T.a[1]) + light_in(w, T.a[2]) + light_in(w, T.a[3]), T.f[4] = light_in(w, T.a[4]);
        in[0] = va(T.a[0]), call("Get Zone State", in, 1, out, 3), T.u[0] = (uint32_t)out[2].v[0];
        in[1] = vf(0.0f), call("Set Zone Blackout", in, 2, NULL, 0);
        in[1] = vf(1.0f), call("Set Zone Emergency", in, 2, NULL, 0);
        T.phase = 2, T.f[9] = (float)el;
        break;
    case 2: // the red emergency light
        if (el - T.f[9] < 0.5) break;
        T.f[5] = light_in(w, T.a[2]), T.f[6] = light_g(w, T.a[2]);
        in[0] = va(T.a[0]), in[1] = vf(0.0f), call("Set Zone Emergency", in, 2, NULL, 0);
        T.phase = 3, T.f[9] = (float)el;
        break;
    case 3: // back as they were; then the player walks under the motion light
        if (el - T.f[9] < 0.3) break;
        T.f[7] = light_in(w, T.a[2]), T.f[8] = light_g(w, T.a[2]);
        T.phase = 4, T.f[9] = (float)el;
        break;
    case 4:
        walk(w, 1.0f);
        if (light_in(w, T.a[5]) > 0.0f && T.f[10] == 0.0f) T.f[10] = (float)el - T.f[9], T.f[11] = loc(w, T.player)[0];
        if (el - T.f[9] > 4.0) T.phase = 5, T.f[9] = (float)el;
        break;
    case 5: // stopped: off after On Seconds
        walk(w, 0.0f);
        if (el - T.f[9] > 2.0) T.f[12] = light_in(w, T.a[5]), T.u[1] = (uint32_t)pget(w, T.a[5], "Motion Light", "Times"), T.done = true;
        break;
    default: break;
    }
}
static void lighting_check(void) {
    printf("[RealEngine] horror4_test lighting: motion light off at the start %.0f; blackout: flicker %.0f..%.0f, then %.1f in the zone (%u lights), outside %.0f;"
           " emergency %.1f cd green %.2f; back %.1f cd green %.2f; the motion light on at x %.0f after %.2f s, off %.0f after stopping, times %u\n",
           T.f[0], T.f[2], T.f[1], T.f[3], T.u[0], T.f[4], T.f[5], T.f[6], T.f[7], T.f[8], T.f[11], T.f[10], T.f[12], T.u[1]);
    CHECK(T.f[0] == 0.0f, "the motion light was on with nothing moving (%.0f)", T.f[0]);
    CHECK(T.f[2] < 100.0f && T.f[3] == 0.0f && T.u[0] == 4 && T.f[4] == 300.0f, "the blackout: flicker low %.0f, zone %.1f (0), its lights %u (4: the motion one too), outside %.0f (300)", T.f[2], T.f[3], T.u[0], T.f[4]);
    CHECK(T.f[5] > 20.0f && T.f[5] < 70.0f && T.f[6] < 0.2f, "the emergency light: %.1f cd (about 45), green %.2f (red)", T.f[5], T.f[6]);
    CHECK(fabsf(T.f[7] - 300.0f) < 0.5f && T.f[8] == 1.0f, "not back as it was (%.1f cd, green %.2f)", T.f[7], T.f[8]);
    CHECK(T.f[10] > 0.0f && T.f[11] > 350.0f && T.f[12] == 0.0f && T.u[1] >= 1, "the motion light: on at x %.0f after %.2f s, off after %.0f, times %u", T.f[11], T.f[10], T.f[12], T.u[1]);
}

static void step(Editor* ed, double dt) {
    World* w = &ed->world;
    T.frame++;
    // peek: a long start made on purpose (the 868 ms one that failed it), before the first step: the times below must hold
    if (T.frame == 1 && T.mode == H_PEEK) re_sleep_seconds(0.9);
    if (T.frame == 3) plugins_tick_stats(NULL, NULL, true);
    // the game's time, not the wall's: after a long start the pawn had one frame to settle (peek: its eye 2.2 cm high)
    if (T.frame > 1) T.played += dt;
    double el = T.played;
    if (T.done || T.frame < 3) return;
    switch (T.mode) {
    case H_SANITY: sanity_step(w, el); break;
    case H_GRAB: grab_step(w, el); break;
    case H_MASK: mask_step(w, el); break;
    case H_LORE: lore_step(w, el); break;
    case H_CRAWLER: crawler_step(w, el); break;
    case H_PEEK: peek_step(w, el); break;
    case H_LIGHTING: lighting_step(w, el); break;
    default: break;
    }
    if (T.done) plugins_tick_stats(&T.ms, &T.frames, false);
}

bool horror4_test_setup(Editor* ed, const char* mode) {
    memset(&T, 0, sizeof T);
    for (int i = 1; i <= H_LIGHTING; i++)
        if (!strcmp(mode, k_mode[i])) T.mode = i;
    if (!T.mode) {
        printf("[RealEngine] FAIL: horror4_test: no such mode %s\n", mode);
        return false;
    }
    world_base(ed);
    World* w = &ed->world;
    bool ok = T.mode == H_SANITY ? sanity_setup(w) : T.mode == H_GRAB ? grab_setup(w) : T.mode == H_MASK ? mask_setup(w) : T.mode == H_LORE ? lore_setup(w)
            : T.mode == H_CRAWLER ? crawler_setup(w) : T.mode == H_PEEK ? peek_setup(w) : lighting_setup(w);
    if (!ok || T.fail) return false;
    ed->test_step = step;
    editor_play(ed, 0.0);
    return true;
}

bool horror4_test_check(Editor* ed) {
    (void)ed;
    CHECK(T.done, "the test's time was not reached");
    if (!T.fail) switch (T.mode) {
        case H_SANITY: sanity_check(); break;
        case H_GRAB: grab_check(); break;
        case H_MASK: mask_check(); break;
        case H_LORE: lore_check(); break;
        case H_CRAWLER: crawler_check(); break;
        case H_PEEK: peek_check(); break;
        case H_LIGHTING: lighting_check(); break;
        default: break;
        }
    double per = T.frames ? T.ms / T.frames : 0.0;
    printf("[RealEngine] horror4_test %s: the plugins' ticks %.4f ms a frame (%u frames)\n", k_mode[T.mode], per, T.frames);
    CHECK(per < 0.1, "the plugins' ticks cost %.4f ms a frame (budget 0.1)", per);
    printf("[RealEngine] horror4_test %s: %s\n", k_mode[T.mode], T.fail ? "failed" : "OK");
    return !T.fail;
}
