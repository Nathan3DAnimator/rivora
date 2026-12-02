// (2026-11-26, lote 2 terror) The terror plugins' tests, lote 2 (--horror-test <mode>; notas-dev/plugins-genero.md):
//   hide (T6): into a locker (tagged Player.Hidden, moved there), breath held to 0 (a gasp), breathing noises, out again;
//   jumpscare (T8): the view held on the creature's face, none during it or the cooldown, the random one the other creature;
//   flashlight (T9): on, the creature in the beam tagged Creature.Lit, it follows the view, flickers low, dies at 0, a
//     battery from the inventory refills it;
//   scare (T15): walked into: a vase falls, a lamp goes out, each once, the tension up; Fire / Reset by node;
//   noise (T21): footsteps by the distance walked, louder on the metal floor; a thrown lure lands once;
//   dread (T24): the layers crossfade with the tension, the heartbeat above 0.5 (none below), one stinger (its cooldown);
//   tablet (T28): raised in front of the view showing Cam 1, Next / Previous (wrapping), the camera rendered while up and
//     not once lowered (hidden).
// Each prints the plugins' tick CPU time a frame (plugins_tick_stats).
#include "horror2_test.h"

#include <math.h>
#include <stdio.h>
#include <string.h>

#include "blueprint.h"
#include "components.h"
#include "content.h"
#include "ecs.h"
#include "editor.h"
#include "gameplay_tags.h"
#include "inventory.h"
#include "material.h"
#include "platform.h"
#include "platform_files.h"
#include "plugin_api.h"
#include "plugins.h"
#include "scene_capture.h"
#include "terror.h"
#include "ui_widget.h"

enum { H_HIDE = 1, H_JUMP, H_FLASH, H_SCARE, H_NOISE, H_DREAD, H_TABLET };
static const char* const k_mode[] = { "", "hide", "jumpscare", "flashlight", "scare", "noise", "dread", "tablet" };

static struct {
    int mode, phase, frame;
    bool fail, done, ok[16];
    double t0, ms;
    uint32_t frames;
    Entity player, a[6];
    float f[16];
    uint32_t u[8];
} T;

#define CHECK(c, ...) do { if (!(c)) { printf("[RealEngine] FAIL: horror_test %s: ", k_mode[T.mode]); printf(__VA_ARGS__); printf("\n"); T.fail = true; } } while (0)

static Entity actor(World* w, uint64_t extra, const char* name, float x, float y, float z) {
    Entity e = ecs_create(w, COMP_BIT(COMP_NAME) | COMP_BIT(COMP_TRANSFORM) | extra);
    if (!e) return e;
    snprintf(((CName*)ecs_get(w, e, COMP_NAME))->text, RE_NAME_MAX, "%s", name);
    CTransform* t = ecs_get(w, e, COMP_TRANSFORM);
    t->location[0] = x, t->location[1] = y, t->location[2] = z, t->flags = MOBILITY_MOVABLE;
    t->scale[0] = t->scale[1] = t->scale[2] = 1.0f;
    return e;
}
static Entity box(World* w, const char* name, int shape, float x, float y, float z, float s, float r, float g, float b, uint32_t mat) {
    Entity e = actor(w, COMP_BIT(COMP_STATIC_MESH), name, x, y, z);
    if (!e) return e;
    CTransform* t = ecs_get(w, e, COMP_TRANSFORM);
    t->scale[0] = t->scale[1] = t->scale[2] = s;
    CStaticMesh* m = ecs_get(w, e, COMP_STATIC_MESH);
    m->mesh = (uint32_t)shape, m->material = mat, m->uv_scale = 1.0f, m->roughness = 0.6f, m->cast_shadow = 1;
    m->base_color[0] = r, m->base_color[1] = g, m->base_color[2] = b;
    return e;
}
static Entity light(World* w, const char* name, int type, float x, float y, float z, float in) {
    Entity e = actor(w, COMP_BIT(COMP_LIGHT), name, x, y, z);
    CLight* l = ecs_get(w, e, COMP_LIGHT);
    l->type = type, l->intensity = in, l->attenuation_radius = 1200.0f, l->source_radius = 4.0f, l->inner_cone = 15.0f, l->outer_cone = 25.0f;
    l->color[0] = l->color[1] = l->color[2] = 1.0f;
    return e;
}
static float light_in(World* w, Entity e) {
    const CLight* l = ecs_alive(w, e) ? ecs_get(w, e, COMP_LIGHT) : NULL;
    return l ? l->intensity : -1.0f;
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
// a plugin node, its outputs zeroed first
static bool call(const char* fn, const RePluginValue* in, uint32_t nin, RePluginValue* out, uint32_t nout) {
    int f = plugin_fn_find(fn);
    CHECK(f >= 0, "the plugin's node %s is missing", fn);
    if (out && nout) memset(out, 0, sizeof(RePluginValue) * nout);
    return f >= 0 && plugin_fn_call_v(f, in, nin, out, nout);
}

static void world_base(Editor* ed) {
    World* w = &ed->world;
    ecs_shutdown(w);
    ecs_init(w);
    ed->selected = ENTITY_NONE;
    Entity f = box(w, "Floor", SHAPE_CUBE, 0, 0, -50, 1.0f, 0.4f, 0.4f, 0.4f, 0);
    CTransform* ft = ecs_get(w, f, COMP_TRANSFORM);
    ft->scale[0] = ft->scale[1] = 60.0f, ft->flags = MOBILITY_STATIC;
    Entity s = light(w, "Sun", LIGHT_DIRECTIONAL, 0, 0, 2000, 3000.0f);
    CTransform* st = ecs_get(w, s, COMP_TRANSFORM);
    st->rotation[0] = -50.0f, st->rotation[1] = 30.0f, st->flags = MOBILITY_STATIC;
    ((CLight*)ecs_get(w, s, COMP_LIGHT))->cast_shadows = 1;
    Entity k = light(w, "Sky", LIGHT_SKY, 0, 0, 1900, 1.0f);
    ((CTransform*)ecs_get(w, k, COMP_TRANSFORM))->flags = MOBILITY_STATIC;
    // the player: a first-person Character looking down +X
    T.player = actor(w, COMP_BIT(COMP_CHARACTER), "Player", 0, 0, 100);
    CCharacter* c = ecs_get(w, T.player, COMP_CHARACTER);
    c->max_walk_speed = 300.0f, c->jump_z_velocity = 420.0f, c->gravity_scale = 1.0f, c->radius = 34.0f, c->half_height = 88.0f;
    c->auto_possess = 1, c->camera_distance = 0.0f;
    ed->cam.pos[0] = -200.0f, ed->cam.pos[1] = 0.0f, ed->cam.pos[2] = 170.0f, ed->cam.yaw = 0.0f, ed->cam.pitch = 0.0f;
}
static void walk(World* w, float x) {
    CCharacter* c = ecs_alive(w, T.player) ? ecs_get(w, T.player, COMP_CHARACTER) : NULL;
    if (c) c->input[0] = x, c->input[1] = 0.0f;
}

// --- hide (T6) ---
static bool hide_setup(World* w) {
    T.a[0] = box(w, "Locker", SHAPE_CUBE, 300, 200, 100, 1.0f, 0.3f, 0.32f, 0.35f, 0);
    bool ok = pcomp(w, T.a[0], "Hiding Spot") && pcomp(w, T.player, "Breath");
    pset(w, T.player, "Breath", "Drain", 50.0f), pset(w, T.player, "Breath", "Breath Interval", 0.4f);
    return ok;
}
static void hide_step(World* w, double el) {
    RePluginValue in[1], out[4];
    if (T.phase == 0 && el > 0.5) { // into the locker
        in[0] = va(T.a[0]);
        call("Enter Hiding Spot", in, 1, out, 1);
        T.ok[0] = out[0].v[0] != 0.0f;
        T.ok[1] = gt_has(w, T.player, "Player.Hidden", true);
        T.f[0] = dist(loc(w, T.player), loc(w, T.a[0]));
        call("Enter Hiding Spot", in, 1, out, 1);
        T.ok[2] = out[0].v[0] == 0.0f; // (hidden already)
        T.phase = 1;
    } else if (T.phase == 1 && el > 1.5) { // the breath held
        in[0] = vf(1.0f);
        call("Hold Breath", in, 1, out, 0);
        T.u[0] = (uint32_t)pget(w, T.player, "Breath", "Noises");
        T.phase = 2, T.f[1] = (float)el;
    } else if (T.phase == 2) {
        call("Get Breath", NULL, 0, out, 4);
        if (pget(w, T.player, "Breath", "Gasps") >= 1.0f) { // out of breath: a gasp (2 s at 50 a second)
            T.f[2] = (float)el - T.f[1];
            T.u[1] = (uint32_t)pget(w, T.player, "Breath", "Noises") - T.u[0]; // (none while held)
            in[0] = vf(0.0f);
            call("Hold Breath", in, 1, out, 0);
            T.phase = 3, T.f[3] = (float)el;
        } else if (el - T.f[1] > 5.0)
            T.phase = 3, T.f[2] = 99.0f;
        else
            T.ok[3] = out[1].v[0] != 0.0f && out[2].v[0] != 0.0f && re_value_actor(&out[3]) == T.a[0];
    } else if (T.phase == 3 && el - T.f[3] > 1.5) { // breathing again: noises; out
        T.u[2] = (uint32_t)pget(w, T.player, "Breath", "Noises");
        call("Get Breath", NULL, 0, out, 4);
        T.f[4] = out[0].v[0];
        call("Exit Hiding Spot", NULL, 0, out, 1);
        T.ok[4] = out[0].v[0] != 0.0f;
        T.ok[5] = !gt_has(w, T.player, "Player.Hidden", true);
        T.f[5] = dist(loc(w, T.player), (const float[3]){ 0, 0, 100 });
        T.done = true;
    }
}
static void hide_check(void) {
    printf("[RealEngine] horror_test hide: in the locker %.0f cm from it, gasp after %.2f s held (noises while held %u, after %u), breath %.0f, out %.0f cm from the start\n",
           T.f[0], T.f[2], T.u[1], T.u[2], T.f[4], T.f[5]);
    CHECK(T.ok[0] && T.ok[1] && T.f[0] < 60.0f, "Enter Hiding Spot: entered %d, tagged %d, %.0f cm from the locker", T.ok[0], T.ok[1], T.f[0]);
    CHECK(T.ok[2], "a second Enter Hiding Spot while hidden entered again");
    CHECK(T.ok[3], "Get Breath did not say held, hidden, in the locker");
    CHECK(T.f[2] > 1.6f && T.f[2] < 2.6f && T.u[1] == 0, "the gasp came after %.2f s held (2 s), %u breathing noises while held", T.f[2], T.u[1]);
    CHECK(T.u[2] > T.u[0], "no breathing noises while hidden (%u -> %u)", T.u[0], T.u[2]);
    CHECK(T.f[4] > 0.0f, "the breath did not recover (%.1f)", T.f[4]);
    CHECK(T.ok[4] && T.ok[5] && T.f[5] < 60.0f, "Exit Hiding Spot: left %d, untagged %d, %.0f cm from where it stood", T.ok[4], T.ok[5], T.f[5]);
}

// --- jumpscare (T8) ---
static bool jump_setup(World* w) {
    T.a[0] = box(w, "Creature A", SHAPE_CYLINDER, 700, 300, 100, 1.0f, 0.2f, 0.1f, 0.1f, 0);
    T.a[1] = box(w, "Creature B", SHAPE_CYLINDER, 700, -300, 100, 1.0f, 0.1f, 0.2f, 0.1f, 0);
    T.a[2] = actor(w, 0, "Jumpscare Director", 0, 0, 0);
    bool ok = pcomp(w, T.a[0], "Jumpscare") && pcomp(w, T.a[1], "Jumpscare") && pcomp(w, T.a[2], "Jumpscare Director");
    for (int i = 0; i < 2; i++) pset(w, T.a[i], "Jumpscare", "Duration", 1.0f);
    pset(w, T.a[2], "Jumpscare Director", "Cooldown", 1.5f);
    return ok;
}
static void jump_step(World* w, double el) {
    RePluginValue in[1], out[2];
    float p[3], yaw = 0, pitch = 0;
    if (T.phase == 0 && el > 0.5) {
        in[0] = va(T.a[0]);
        call("Play Jumpscare", in, 1, out, 1);
        T.ok[0] = out[0].v[0] != 0.0f;
        call("Play Jumpscare", in, 1, out, 1);
        T.ok[1] = out[0].v[0] == 0.0f; // (one at a time)
        T.phase = 1, T.f[0] = (float)el;
    } else if (T.phase == 1 && el - T.f[0] > 0.3) { // the view on A's face
        T.ok[2] = bp_view_locked();
        if (bp_player_camera_ex(w, p, &yaw, &pitch, NULL, NULL)) {
            T.f[1] = dist(p, loc(w, T.a[0]));
            float dx = loc(w, T.a[0])[0] - p[0], dy = loc(w, T.a[0])[1] - p[1];
            float to = atan2f(dy, dx) * 57.29578f, d = fmodf(fabsf(to - yaw) + 360.0f, 360.0f);
            T.f[2] = d > 180.0f ? 360.0f - d : d; // (looking at it)
        }
        T.f[3] = terror_tension_target();
        T.phase = 2;
    } else if (T.phase == 2 && el - T.f[0] > 1.4) { // over, the cooldown
        T.ok[3] = !bp_view_locked();
        in[0] = va(T.a[1]);
        call("Can Jumpscare", in, 1, out, 2);
        T.ok[4] = out[0].v[0] == 0.0f && out[1].v[0] > 0.2f;
        T.f[4] = out[1].v[0];
        call("Play Jumpscare", in, 1, out, 1);
        T.ok[5] = out[0].v[0] == 0.0f;
        T.phase = 3;
    } else if (T.phase == 3 && el - T.f[0] > 2.8) { // ready: the random one is B (never A twice)
        call("Play Random Jumpscare", NULL, 0, out, 2);
        T.ok[6] = out[0].v[0] != 0.0f && re_value_actor(&out[1]) == T.a[1];
        T.phase = 4;
    } else if (T.phase == 4 && el - T.f[0] > 4.2) {
        T.u[0] = (uint32_t)pget(w, T.a[0], "Jumpscare", "Times"), T.u[1] = (uint32_t)pget(w, T.a[1], "Jumpscare", "Times");
        T.done = true;
    }
}
static void jump_check(void) {
    printf("[RealEngine] horror_test jumpscare: the view %.0f cm from the creature, %.1f deg off its face, tension to %.2f; cooldown left %.2f s; times %u %u\n",
           T.f[1], T.f[2], T.f[3], T.f[4], T.u[0], T.u[1]);
    CHECK(T.ok[0] && T.ok[1], "Play Jumpscare: played %d, a second during it refused %d", T.ok[0], T.ok[1]);
    CHECK(T.ok[2] && T.f[1] > 40.0f && T.f[1] < 200.0f && T.f[2] < 15.0f, "the view was not held on the creature (locked %d, %.0f cm, %.1f deg)", T.ok[2], T.f[1], T.f[2]);
    CHECK(T.f[3] > 0.9f, "the jumpscare did not raise the tension (%.2f)", T.f[3]);
    CHECK(T.ok[3], "the view stayed locked after Duration");
    CHECK(T.ok[4] && T.ok[5], "the cooldown did not hold the next one (Can %d, played %d)", T.ok[4], !T.ok[5]);
    CHECK(T.ok[6] && T.u[0] == 1 && T.u[1] == 1, "Play Random Jumpscare did not pick the other creature (%d; times %u %u)", T.ok[6], T.u[0], T.u[1]);
}

// --- flashlight (T9) ---
static bool flash_setup(World* w) {
    char dir[1100];
    snprintf(dir, sizeof dir, "%s/HorrorTest", ui_content_root());
    re_make_dirs(dir);
    BpAsset* it = bp_find_name(BPA_DATA, "DA_TestBattery"); // (a run before made it)
    if (!it) it = bp_create(BPA_DATA, "/Content/HorrorTest", "DA_TestBattery", "Item Definition");
    CHECK(it, "could not create the battery item");
    if (!it) return false;
    int k = bp_var_index(it, "Max Stack");
    if (k >= 0) it->vars[k].def.v[0] = 5.0f;
    bp_save(it);
    inv_items_refresh();
    const ItemDef* d = inv_item_by_name("DA_TestBattery");
    CHECK(d, "the battery item was not found");
    if (!d) return false;
    ecs_add(w, T.player, COMP_INVENTORY);
    T.u[7] = d->hash;
    T.a[0] = light(w, "Flashlight", LIGHT_SPOT, 0, 0, 160, 2000.0f);
    T.a[1] = box(w, "Creature", SHAPE_CYLINDER, 450, 0, 120, 1.0f, 0.2f, 0.1f, 0.1f, 0);
    gt_add(w, T.a[1], "Creature");
    bool ok = pcomp(w, T.a[0], "Flashlight");
    pset(w, T.a[0], "Flashlight", "Drain", 20.0f), pset(w, T.a[0], "Flashlight", "Flicker Below", 40.0f);
    pset_s(w, T.a[0], "Flashlight", "Battery Item", "DA_TestBattery");
    return ok;
}
static void flash_step(World* w, double el) {
    RePluginValue in[2], out[3];
    in[0] = va(0); // (none: the first flashlight)
    if (T.frame == 3) inv_add(w, T.player, T.u[7], 1);
    if (T.phase == 0 && el > 0.5) {
        call("Toggle Flashlight", in, 1, out, 1);
        T.ok[0] = out[0].v[0] != 0.0f;
        T.phase = 1, T.f[0] = (float)el;
    } else if (T.phase == 1 && el - T.f[0] > 0.6) { // lit: the creature in the beam, the light in the hand
        T.ok[1] = gt_has(w, T.a[1], "Creature.Lit", true) && pget(w, T.a[0], "Flashlight", "Creatures Lit") >= 1.0f;
        T.f[1] = light_in(w, T.a[0]);
        float p[3], yaw, pitch;
        if (bp_player_camera_ex(w, p, &yaw, &pitch, NULL, NULL)) T.f[2] = dist(p, loc(w, T.a[0]));
        T.f[3] = 1e9f, T.f[4] = 0.0f;
        T.phase = 2;
    } else if (T.phase == 2) { // emptying: the flicker under 40 %, dark at 0
        float b = pget(w, T.a[0], "Flashlight", "Battery"), in_ = light_in(w, T.a[0]);
        if (b > 0.0f && b < 30.0f) T.f[3] = fminf(T.f[3], in_), T.f[4] = fmaxf(T.f[4], in_);
        if (pget(w, T.a[0], "Flashlight", "On") == 0.0f) {
            T.f[5] = (float)el - T.f[0], T.f[6] = in_;
            call("Get Battery", in, 1, out, 3);
            T.f[7] = out[0].v[0], T.u[0] = (uint32_t)out[2].v[0];
            call("Toggle Flashlight", in, 1, out, 1);
            T.ok[2] = out[0].v[0] == 0.0f; // (not on empty)
            call("Reload Battery", in, 1, out, 1);
            T.ok[3] = out[0].v[0] != 0.0f;
            call("Get Battery", in, 1, out, 3);
            T.f[8] = out[0].v[0], T.u[1] = (uint32_t)out[2].v[0];
            call("Reload Battery", in, 1, out, 1);
            T.ok[4] = out[0].v[0] == 0.0f; // (full, and none left)
            call("Toggle Flashlight", in, 1, out, 1);
            T.ok[5] = out[0].v[0] != 0.0f;
            T.phase = 3, T.f[9] = (float)el;
        } else if (el - T.f[0] > 9.0)
            T.phase = 3, T.f[5] = 99.0f;
    } else if (T.phase == 3 && el - T.f[9] > 0.3) {
        T.f[10] = light_in(w, T.a[0]);
        T.done = true;
    }
}
static void flash_check(void) {
    printf("[RealEngine] horror_test flashlight: on at %.0f cd, %.0f cm from the eye; flicker %.0f..%.0f cd under 30%%; dark after %.2f s (%.0f cd, battery %.1f, %u batteries);"
           " reloaded to %.0f%% (%u left), on again at %.0f cd\n",
           T.f[1], T.f[2], T.f[3], T.f[4], T.f[5], T.f[6], T.f[7], T.u[0], T.f[8], T.u[1], T.f[10]);
    CHECK(T.ok[0] && T.f[1] > 1000.0f, "Toggle Flashlight did not turn it on (%d, %.0f cd)", T.ok[0], T.f[1]);
    CHECK(T.f[2] < 60.0f, "the flashlight did not follow the view (%.0f cm from the eye)", T.f[2]);
    CHECK(T.ok[1], "the creature in the beam was not tagged Creature.Lit");
    CHECK(T.f[3] < T.f[4] * 0.6f, "it did not flicker when low (%.0f..%.0f cd)", T.f[3], T.f[4]);
    CHECK(T.f[5] > 4.0f && T.f[5] < 6.5f && T.f[6] == 0.0f && T.f[7] == 0.0f, "it did not die at 0 after 5 s (%.2f s, %.0f cd, %.1f%%)", T.f[5], T.f[6], T.f[7]);
    CHECK(T.u[0] == 1 && T.ok[2], "batteries carried %u (1); on with an empty battery %d", T.u[0], !T.ok[2]);
    CHECK(T.ok[3] && T.f[8] > 99.0f && T.u[1] == 0 && T.ok[4], "Reload Battery: %d, %.0f%%, %u left, a second one refused %d", T.ok[3], T.f[8], T.u[1], T.ok[4]);
    CHECK(T.ok[5] && T.f[10] > 1000.0f, "not on again after the reload (%.0f cd)", T.f[10]);
}

// --- scare (T15) ---
static bool scare_setup(World* w) {
    T.a[0] = actor(w, 0, "Scare Drop", 400, 0, 100);
    T.a[1] = box(w, "Vase", SHAPE_CUBE, 450, 150, 260, 0.3f, 0.6f, 0.5f, 0.3f, 0);
    T.a[2] = actor(w, 0, "Scare Light", 800, 0, 100);
    T.a[3] = light(w, "Lamp", LIGHT_POINT, 850, 100, 250, 600.0f);
    bool ok = pcomp(w, T.a[0], "Scare Trigger") && pcomp(w, T.a[2], "Scare Trigger");
    pset(w, T.a[0], "Scare Trigger", "Action", 0.0f), pset_a(w, T.a[0], "Scare Trigger", "Target", T.a[1]);
    pset(w, T.a[2], "Scare Trigger", "Action", 1.0f), pset_a(w, T.a[2], "Scare Trigger", "Target", T.a[3]);
    pset(w, T.a[0], "Scare Trigger", "Radius", 150.0f), pset(w, T.a[2], "Scare Trigger", "Radius", 150.0f);
    pset(w, T.a[0], "Scare Trigger", "Tension", 0.3f), pset(w, T.a[2], "Scare Trigger", "Tension", 0.3f);
    return ok;
}
static void scare_step(World* w, double el) {
    RePluginValue in[1];
    walk(w, el > 0.5 && loc(w, T.player)[0] < 950.0f ? 1.0f : 0.0f);
    if (T.phase == 0) {
        T.f[0] = loc(w, T.a[1])[2];
        if (pget(w, T.a[0], "Scare Trigger", "Fired") >= 1.0f) T.f[1] = loc(w, T.player)[0], T.f[2] = terror_tension_target(), T.phase = 1;
        if (el > 8.0) T.phase = 9;
    } else if (T.phase == 1 && pget(w, T.a[2], "Scare Trigger", "Fired") >= 1.0f) {
        T.f[3] = loc(w, T.player)[0], T.f[4] = terror_tension_target(), T.f[5] = (float)el;
        T.phase = 2;
    } else if (T.phase == 2 && el - T.f[5] > 0.25) { // mid-flicker: on or dim, not out
        T.f[6] = light_in(w, T.a[3]);
        T.phase = 3;
    } else if (T.phase == 3 && el - T.f[5] > 1.5 && loc(w, T.player)[0] >= 940.0f) { // out; the vase on the floor; each once
        T.f[7] = light_in(w, T.a[3]), T.f[8] = loc(w, T.a[1])[2];
        T.u[0] = (uint32_t)pget(w, T.a[0], "Scare Trigger", "Fired"), T.u[1] = (uint32_t)pget(w, T.a[2], "Scare Trigger", "Fired");
        in[0] = va(T.a[0]);
        call("Fire Scare Trigger", in, 1, NULL, 0);
        T.u[2] = (uint32_t)pget(w, T.a[0], "Scare Trigger", "Fired");
        call("Reset Scare Trigger", in, 1, NULL, 0);
        T.u[3] = (uint32_t)pget(w, T.a[0], "Scare Trigger", "Fired");
        T.done = true;
    } else if (T.phase == 9)
        T.done = true;
}
static void scare_check(void) {
    printf("[RealEngine] horror_test scare: the drop at x %.0f (tension %.2f), the light at x %.0f (tension %.2f); lamp %.0f cd mid-flicker, %.0f cd after;"
           " vase z %.0f -> %.0f; fired %u %u, by node %u, reset %u\n",
           T.f[1], T.f[2], T.f[3], T.f[4], T.f[6], T.f[7], T.f[0], T.f[8], T.u[0], T.u[1], T.u[2], T.u[3]);
    CHECK(T.phase != 9, "the triggers did not go off as the player walked through");
    CHECK(T.f[1] > 220.0f && T.f[1] < 300.0f && T.f[3] > 620.0f && T.f[3] < 700.0f, "the triggers fired out of their radius (x %.0f, %.0f)", T.f[1], T.f[3]);
    CHECK(T.f[2] >= 0.29f && T.f[4] >= 0.59f, "the tension did not rise by each (%.2f, %.2f)", T.f[2], T.f[4]);
    CHECK(T.f[6] > 0.0f && T.f[7] == 0.0f, "the lamp did not flicker then go out (%.0f, %.0f cd)", T.f[6], T.f[7]);
    CHECK(T.f[8] < T.f[0] - 100.0f, "the vase did not fall (z %.0f -> %.0f)", T.f[0], T.f[8]);
    CHECK(T.u[0] == 1 && T.u[1] == 1, "the triggers went off %u and %u times (once each)", T.u[0], T.u[1]);
    CHECK(T.u[2] == 2 && T.u[3] == 0, "Fire / Reset Scare Trigger: %u, %u", T.u[2], T.u[3]);
}

// --- noise (T21) ---
static bool noise_setup(World* w) {
    T.a[0] = actor(w, 0, "Metal Floor", 700, 0, 0);
    T.a[1] = box(w, "Bottle", SHAPE_CYLINDER, -100, 200, 40, 0.2f, 0.1f, 0.4f, 0.1f, 0);
    bool ok = pcomp(w, T.player, "Noise Maker") && pcomp(w, T.a[0], "Surface Zone") && pcomp(w, T.a[1], "Lure");
    pset(w, T.player, "Noise Maker", "Step Length", 100.0f);
    pset(w, T.a[0], "Surface Zone", "Radius", 250.0f), pset(w, T.a[0], "Surface Zone", "Loudness", 1.5f);
    return ok;
}
static void noise_step(World* w, double el) {
    RePluginValue in[3], out[3];
    walk(w, el > 0.5 && el < 4.5 ? 1.0f : 0.0f);
    call("Get Player Noise", NULL, 0, out, 3);
    float x = loc(w, T.player)[0];
    if (x > 550.0f && x < 850.0f && out[0].v[0] > 0.0f) T.f[0] = fmaxf(T.f[0], out[0].v[0]), T.f[1] = fmaxf(T.f[1], out[2].v[0]); // (on the metal)
    if (x > 100.0f && x < 400.0f && out[0].v[0] > 0.0f) T.f[2] = fmaxf(T.f[2], out[0].v[0]);                               // (before it)
    if (T.phase == 0 && el > 1.0) {
        in[0] = va(T.a[1]), in[1] = vf(0.0f), in[1].v[1] = 1.0f, in[2] = vf(500.0f);
        call("Throw Lure", in, 3, out, 1);
        T.ok[0] = out[0].v[0] != 0.0f;
        T.f[3] = loc(w, T.a[1])[1];
        in[0] = va(T.a[0]); // (not a lure)
        call("Throw Lure", in, 3, out, 1);
        T.ok[1] = out[0].v[0] == 0.0f;
        T.phase = 1;
    } else if (T.phase == 1 && el > 6.0) {
        T.u[0] = (uint32_t)pget(w, T.player, "Noise Maker", "Steps");
        T.f[4] = x;
        T.u[1] = (uint32_t)pget(w, T.a[1], "Lure", "Landings");
        T.f[5] = loc(w, T.a[1])[1];
        T.done = true;
    }
}
static void noise_check(void) {
    printf("[RealEngine] horror_test noise: %u steps over %.0f cm, loudness %.2f on the floor, %.2f on the metal (x%.1f); the lure thrown %.0f -> %.0f cm, landed %u\n",
           T.u[0], T.f[4], T.f[2], T.f[0], T.f[1], T.f[3], T.f[5], T.u[1]);
    CHECK(T.f[4] > 700.0f, "the player did not walk (x %.0f)", T.f[4]);
    CHECK(T.u[0] + 1 >= (uint32_t)(T.f[4] / 100.0f) && T.u[0] <= (uint32_t)(T.f[4] / 100.0f) + 1, "%u steps over %.0f cm (one each 100 cm)", T.u[0], T.f[4]);
    CHECK(fabsf(T.f[2] - 0.2f) < 0.01f && fabsf(T.f[0] - 0.3f) < 0.01f && fabsf(T.f[1] - 1.5f) < 0.01f, "the steps' loudness: %.2f on the floor (0.2), %.2f on the metal (0.3)", T.f[2], T.f[0]);
    CHECK(T.ok[0] && T.ok[1], "Throw Lure: thrown %d, a non-lure refused %d", T.ok[0], T.ok[1]);
    CHECK(T.f[5] > T.f[3] + 50.0f && T.u[1] == 1, "the lure did not fly and land once (y %.0f -> %.0f, %u landings)", T.f[3], T.f[5], T.u[1]);
}

// --- dread (T24) ---
static bool dread_setup(World* w) {
    T.a[0] = actor(w, 0, "Dread", 0, 0, 0);
    return pcomp(w, T.a[0], "Dread Soundscape");
}
static void dread_step(World* w, double el) {
    RePluginValue in[2], out[4];
    if (T.phase == 0 && el > 0.3) {
        in[0] = vf(0.0f), in[1] = vf(0.0f);
        call("Set Dread", in, 2, out, 0);
        T.phase = 1;
    } else if (T.phase == 1 && el > 2.5) { // calm: Calm loud, no heartbeat
        call("Get Dread Layers", NULL, 0, out, 4);
        T.f[0] = out[0].v[0], T.f[1] = out[3].v[0];
        T.u[0] = (uint32_t)pget(w, T.a[0], "Dread Soundscape", "Heartbeats");
        in[0] = vf(1.0f), in[1] = vf(0.5f);
        call("Set Dread", in, 2, out, 0);
        T.phase = 2, T.f[2] = (float)el;
    } else if (T.phase == 2 && el - T.f[2] > 4.0) { // terror: Terror loud, beats ~3 a second, one stinger
        call("Get Dread Layers", NULL, 0, out, 4);
        T.f[3] = out[0].v[0], T.f[4] = out[3].v[0];
        T.u[1] = (uint32_t)pget(w, T.a[0], "Dread Soundscape", "Heartbeats");
        T.u[2] = (uint32_t)pget(w, T.a[0], "Dread Soundscape", "Stingers");
        in[0] = vf(0.2f), in[1] = vf(0.0f);
        call("Set Dread", in, 2, out, 0);
        T.phase = 3, T.f[2] = (float)el;
    } else if (T.phase == 3 && el - T.f[2] > 1.0) { // down and up again: no heartbeat below, no stinger (its cooldown)
        T.u[3] = (uint32_t)pget(w, T.a[0], "Dread Soundscape", "Heartbeats");
        in[0] = vf(1.0f), in[1] = vf(0.0f);
        call("Set Dread", in, 2, out, 0);
        T.phase = 4, T.f[2] = (float)el;
    } else if (T.phase == 4 && el - T.f[2] > 0.5) {
        T.u[4] = (uint32_t)pget(w, T.a[0], "Dread Soundscape", "Stingers");
        T.u[5] = (uint32_t)pget(w, T.a[0], "Dread Soundscape", "Heartbeats");
        T.done = true;
    }
}
static void dread_check(void) {
    printf("[RealEngine] horror_test dread: calm layers %.2f / terror %.2f, %u beats; at the top %.2f / %.2f, %u beats, %u stinger; below 0.5 %u beats; again at the top %u stinger\n",
           T.f[0], T.f[1], T.u[0], T.f[3], T.f[4], T.u[1] - T.u[0], T.u[2], T.u[3] - T.u[1], T.u[4]);
    CHECK(T.f[0] > 0.9f && T.f[1] < 0.05f && T.u[0] == 0, "calm: Calm %.2f, Terror %.2f, %u beats", T.f[0], T.f[1], T.u[0]);
    CHECK(T.f[3] < 0.05f && T.f[4] > 0.9f, "at the top: Calm %.2f, Terror %.2f", T.f[3], T.f[4]);
    CHECK(T.u[1] - T.u[0] >= 8 && T.u[1] - T.u[0] <= 13, "the heartbeat at the top: %u beats in 4 s (2-3 a second as it rose)", T.u[1] - T.u[0]);
    CHECK(T.u[2] == 1, "%u stingers crossing 0.8 (1)", T.u[2]);
    CHECK(T.u[3] - T.u[1] <= 1, "%u beats below 0.5", T.u[3] - T.u[1]);
    CHECK(T.u[4] == 1 && T.u[5] > T.u[3], "crossing again inside the cooldown: %u stingers (1), beats %u -> %u", T.u[4], T.u[3], T.u[5]);
}

// --- tablet (T28) ---
static bool tablet_setup(World* w) {
    char p[1200];
    snprintf(p, sizeof p, "%s/Materials/Examples/M_Screen.rmat", content_root());
    Material* m = mat_load(p);
    CHECK(m, "Examples/M_Screen.rmat could not be read");
    if (!m) return false;
    T.a[0] = box(w, "Tablet", SHAPE_CUBE, 300, 0, -300, 1.0f, 1, 1, 1, m->hash); // (out of sight until raised)
    CTransform* t = ecs_get(w, T.a[0], COMP_TRANSFORM);
    t->scale[0] = 0.02f, t->scale[1] = 0.3f, t->scale[2] = 0.2f, t->flags |= TRANSFORM_HIDDEN_GAME;
    const char* names[3] = { "Cam 2", "Cam 1", "Cam 3" }; // (out of order: the tablet sorts by name)
    for (int i = 0; i < 3; i++) {
        Entity c = actor(w, COMP_BIT(COMP_CAMERA), names[i], 800.0f, -400.0f + 400.0f * (float)i, 250.0f);
        ((CCamera*)ecs_get(w, c, COMP_CAMERA))->fov_deg = 80.0f;
        gt_add(w, c, "Security.Camera");
        T.a[1 + (names[i][4] - '1')] = c;
    }
    box(w, "Ball", SHAPE_SPHERE, 1300, 0, 60, 1.0f, 0.8f, 0.05f, 0.03f, 0);
    return pcomp(w, T.a[0], "Monitor Tablet");
}
static uint32_t renders(World* w, Entity cam) {
    int s = scene_capture_slot(w, cam);
    return s >= 0 ? scene_capture_stats()->renders[s] : 0u;
}
static void tablet_step(World* w, double el) {
    RePluginValue in[2], out[4];
    in[0] = va(0);
    if (T.phase == 0) { // (the screen's material compiles in the background: a screen once it can be)
        if (scene_capture_show(w, T.a[0], T.a[1])) scene_capture_show(w, T.a[0], 0), T.phase = 1, T.f[0] = (float)el;
        else if (el > 8.0) T.phase = 9, T.done = true;
    } else if (T.phase == 1 && el - T.f[0] > 0.3) {
        in[1] = vf(1.0f);
        call("Raise Tablet", in, 2, out, 0);
        call("Get Tablet State", in, 1, out, 4);
        T.ok[0] = out[0].v[0] != 0.0f && (int)out[1].v[0] == 0 && (int)out[2].v[0] == 3 && re_value_actor(&out[3]) == T.a[1];
        T.ok[1] = !(((CTransform*)ecs_get(w, T.a[0], COMP_TRANSFORM))->flags & TRANSFORM_HIDDEN_GAME);
        T.phase = 2, T.f[0] = (float)el;
    } else if (T.phase == 2 && el - T.f[0] > 2.0) { // held in front of the eyes; Cam 1 rendered
        float p[3], yaw, pitch;
        if (bp_player_camera_ex(w, p, &yaw, &pitch, NULL, NULL)) T.f[1] = dist(p, loc(w, T.a[0]));
        T.u[0] = renders(w, T.a[1]);
        call("Next Tablet Camera", in, 1, out, 0);
        call("Get Tablet State", in, 1, out, 4);
        T.ok[2] = (int)out[1].v[0] == 1 && re_value_actor(&out[3]) == T.a[2];
        call("Previous Tablet Camera", in, 1, out, 0);
        call("Previous Tablet Camera", in, 1, out, 0);
        call("Get Tablet State", in, 1, out, 4);
        T.ok[3] = (int)out[1].v[0] == 2 && re_value_actor(&out[3]) == T.a[3];
        in[1] = vf(0.0f);
        RePluginValue o3[3];
        call("Get Tablet Camera", in, 2, o3, 3);
        T.ok[4] = re_value_actor(&o3[0]) == T.a[1] && !strcmp(re_value_string(&o3[2]), "Cam 1") && dist(o3[1].v, loc(w, T.a[1])) < 1.0f;
        T.phase = 3, T.f[0] = (float)el;
    } else if (T.phase == 3 && el - T.f[0] > 1.0) { // Cam 3 shown; lowered
        T.u[1] = renders(w, T.a[3]);
        in[1] = vf(0.0f);
        call("Raise Tablet", in, 2, out, 0);
        T.ok[5] = (((CTransform*)ecs_get(w, T.a[0], COMP_TRANSFORM))->flags & TRANSFORM_HIDDEN_GAME) != 0;
        T.phase = 4, T.f[0] = (float)el;
    } else if (T.phase == 4 && el - T.f[0] > 0.3) {
        T.u[2] = renders(w, T.a[3]) + renders(w, T.a[1]);
        T.phase = 5, T.f[0] = (float)el;
    } else if (T.phase == 5 && el - T.f[0] > 1.5) {
        T.u[3] = renders(w, T.a[3]) + renders(w, T.a[1]);
        T.done = true;
    }
}
static void tablet_check(void) {
    printf("[RealEngine] horror_test tablet: up %d, %.0f cm from the eye; Cam 1 %u pictures in 2 s, Cam 3 %u in 1 s; lowered: %u -> %u\n",
           T.ok[0], T.f[1], T.u[0], T.u[1], T.u[2], T.u[3]);
    CHECK(T.phase != 9, "the tablet's screen material never became a screen");
    CHECK(T.ok[0] && T.ok[1], "Raise Tablet: up on Cam 1 of 3 %d, shown %d", T.ok[0], T.ok[1]);
    CHECK(T.f[1] > 30.0f && T.f[1] < 60.0f, "the tablet was not held in front of the eyes (%.0f cm)", T.f[1]);
    CHECK(T.u[0] >= 15, "Cam 1 was not rendered on the raised tablet (%u pictures)", T.u[0]);
    CHECK(T.ok[2] && T.ok[3], "Next / Previous Tablet Camera: next %d, back past the first %d", T.ok[2], T.ok[3]);
    CHECK(T.ok[4], "Get Tablet Camera 0 is not Cam 1 (its actor, place, name)");
    CHECK(T.u[1] >= 6, "Cam 3 was not rendered once switched to (%u)", T.u[1]);
    CHECK(T.ok[5] && T.u[3] <= T.u[2] + 1, "lowered, the tablet still shows (hidden %d, pictures %u -> %u)", T.ok[5], T.u[2], T.u[3]);
}

static void step(Editor* ed, double dt) {
    (void)dt;
    World* w = &ed->world;
    T.frame++;
    double now = re_time_seconds();
    if (T.frame == 1) T.t0 = now;
    if (T.frame == 3) plugins_tick_stats(NULL, NULL, true); // (the ticks timed from here)
    double el = now - T.t0;
    if (T.done || T.frame < 3) return;
    switch (T.mode) {
    case H_HIDE: hide_step(w, el); break;
    case H_JUMP: jump_step(w, el); break;
    case H_FLASH: flash_step(w, el); break;
    case H_SCARE: scare_step(w, el); break;
    case H_NOISE: noise_step(w, el); break;
    case H_DREAD: dread_step(w, el); break;
    case H_TABLET: tablet_step(w, el); break;
    default: break;
    }
    if (T.done) plugins_tick_stats(&T.ms, &T.frames, false);
}

bool horror2_test_setup(Editor* ed, const char* mode) {
    memset(&T, 0, sizeof T);
    for (int i = 1; i <= H_TABLET; i++)
        if (!strcmp(mode, k_mode[i])) T.mode = i;
    if (!T.mode) {
        printf("[RealEngine] FAIL: horror_test: no such mode %s\n", mode);
        return false;
    }
    world_base(ed);
    World* w = &ed->world;
    bool ok = T.mode == H_HIDE ? hide_setup(w) : T.mode == H_JUMP ? jump_setup(w) : T.mode == H_FLASH ? flash_setup(w) : T.mode == H_SCARE ? scare_setup(w)
            : T.mode == H_NOISE ? noise_setup(w) : T.mode == H_DREAD ? dread_setup(w) : tablet_setup(w);
    if (!ok || T.fail) return false;
    ed->test_step = step;
    editor_play(ed, 0.0);
    return true;
}

bool horror2_test_check(Editor* ed) {
    (void)ed;
    CHECK(T.done, "the test's time was not reached");
    if (!T.fail) switch (T.mode) {
        case H_HIDE: hide_check(); break;
        case H_JUMP: jump_check(); break;
        case H_FLASH: flash_check(); break;
        case H_SCARE: scare_check(); break;
        case H_NOISE: noise_check(); break;
        case H_DREAD: dread_check(); break;
        case H_TABLET: tablet_check(); break;
        default: break;
        }
    double per = T.frames ? T.ms / T.frames : 0.0;
    printf("[RealEngine] horror_test %s: the plugins' ticks %.4f ms a frame (%u frames)\n", k_mode[T.mode], per, T.frames);
    CHECK(per < 0.1, "the plugins' ticks cost %.4f ms a frame (budget 0.1)", per);
    printf("[RealEngine] horror_test %s: %s\n", k_mode[T.mode], T.fail ? "failed" : "OK");
    return !T.fail;
}
