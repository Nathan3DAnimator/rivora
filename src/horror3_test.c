// (2026-11-26, lote 3 terror) --horror3-test <mode> (notas-dev/plugins-genero.md, notas-dev/animacao.md):
//   shapeshift (N9): the Mannequin walking becomes the dog (another skeleton: the live retarget made), the swap within a
//     few frames, its parts the dog's in the given material, it starts at the old height and grows to its own over the
//     blend, it goes on moving (the Mannequin's walk retargeted); Copy Form takes another actor's mesh, its parts'
//     materials and its voice; back to the Mannequin at once. The swap's and the blend's ms;
//   shifter (T7): disguised as the model (its mesh), looked at close for Reveal Seconds it shows its true form, chases
//     (closer), and loses the player far away;
//   servo (T14): the pose changes only at the servo steps (about Steps a second, some stalls), the eyes lit with the player
//     near; powered off, smooth again and dark;
//   puzzle (T11): a lock (a wrong code, then the digits), a fuse box (three fuses), levers (a wrong order resets them),
//     two piece sockets and a keyed door, each opening its door;
//   chase (T13): the chaser held near Ideal Gap by its elastic speed, the door slammed behind the player holds it, the
//     player escapes at the end; standing still, it is caught.
#include "horror3_test.h"

#include <math.h>
#include <stdio.h>
#include <string.h>

#include "anim.h"
#include "blueprint.h"
#include "components.h"
#include "content.h"
#include "ecs.h"
#include "editor.h"
#include "gameplay_tags.h"
#include "interaction.h"
#include "inventory.h"
#include "material.h"
#include "platform.h"
#include "platform_files.h"
#include "plugin_api.h"
#include "plugins.h"
#include "retarget.h"
#include "spline.h"
#include "ui_widget.h"

enum { H_SHIFT = 1, H_SHIFTER, H_SERVO, H_PUZZLE, H_CHASE };
static const char* const k_mode[] = { "", "shapeshift", "shifter", "servo", "puzzle", "chase" };

static struct {
    int mode, phase, frame;
    bool fail, done, ok[24];
    double t0, ms;
    uint32_t frames;
    Entity player, a[12];
    float f[24], last[3];
    uint32_t u[16], pal_ver;
    double gt, gt0, dt_wall, worst_blend, last_now; // (2026-11-26) the game's clock (the dt the world is given: at most 0.1 s), the
                                          // blend's start on it, the last frame's wall time, the blend's slowest frame
} T;

#define CHECK(c, ...) do { if (!(c)) { printf("[RealEngine] FAIL: horror3_test %s: ", k_mode[T.mode]); printf(__VA_ARGS__); printf("\n"); T.fail = true; } } while (0)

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
static Entity skel(World* w, const char* name, const char* mesh, const char* clip, float x, float y, float yaw) {
    Entity e = actor(w, COMP_BIT(COMP_SKELETAL_MESH), name, x, y, 0.0f);
    ((CTransform*)ecs_get(w, e, COMP_TRANSFORM))->rotation[1] = yaw;
    CSkeletalMesh* sk = ecs_get(w, e, COMP_SKELETAL_MESH);
    const SkelMesh* m = anim_mesh_name(mesh);
    const AnimSeq* a = clip ? anim_seq_name(clip) : NULL;
    CHECK(m, "no Skeletal Mesh %s", mesh);
    sk->mesh = m ? m->hash : 0, sk->anim = a ? a->hash : 0, sk->play_rate = 1.0f, sk->loop = 1;
    return e;
}
static Entity device(World* w, const char* name, int kind, float x, float y) {
    Entity e = actor(w, COMP_BIT(COMP_DEVICE) | COMP_BIT(COMP_INTERACTABLE) | COMP_BIT(COMP_STATIC_MESH), name, x, y, 100.0f);
    interaction_setup_device(w, e, kind);
    return e;
}
static const float* loc(World* w, Entity e) {
    static const float z[3];
    const CTransform* t = ecs_alive(w, e) ? ecs_get(w, e, COMP_TRANSFORM) : NULL;
    return t ? t->location : z;
}
static float dist2d(const float a[3], const float b[3]) { return sqrtf((a[0] - b[0]) * (a[0] - b[0]) + (a[1] - b[1]) * (a[1] - b[1])); }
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
static RePluginValue vs(const char* s) {
    RePluginValue v;
    memset(&v, 0, sizeof v);
    plugin_value_string(&v, s);
    return v;
}
static bool call(const char* fn, const RePluginValue* in, uint32_t nin, RePluginValue* out, uint32_t nout) {
    int f = plugin_fn_find(fn);
    CHECK(f >= 0, "the plugin's node %s is missing", fn);
    if (out && nout) memset(out, 0, sizeof(RePluginValue) * nout);
    return f >= 0 && plugin_fn_call_v(f, in, nin, out, nout);
}
static uint32_t mesh_of(World* w, Entity a) {
    Entity e = anim_mesh_entity(w, a);
    const CSkeletalMesh* c = e ? ecs_get(w, e, COMP_SKELETAL_MESH) : NULL;
    return c ? c->mesh : 0u;
}
static uint32_t hash_of(const char* mesh) {
    const SkelMesh* m = anim_mesh_name(mesh);
    return m ? m->hash : 0u;
}
// the pose moved since the last look: its skins' palette's version, else its first part's place under the actor
static bool pose_moved(World* w, Entity a) {
    Entity e = anim_mesh_entity(w, a);
    uint32_t n = 0, ver = 0;
    bool moved = false;
    if (e && anim_skin_palette(e, &n, &ver) && n) moved = ver != T.pal_ver, T.pal_ver = ver;
    Entity ps[4];
    if (anim_mesh_parts(w, a, ps, 4)) {
        const float* p = loc(w, ps[0]);
        moved |= fabsf(p[0] - T.last[0]) + fabsf(p[1] - T.last[1]) + fabsf(p[2] - T.last[2]) > 1e-3f;
        memcpy(T.last, p, 12);
    }
    return moved;
}
static const CStaticMesh* first_part_mesh(World* w, Entity a) {
    Entity ps[2];
    return anim_mesh_parts(w, a, ps, 1) ? ecs_get(w, ps[0], COMP_STATIC_MESH) : NULL;
}
static uint32_t battery_like(const char* name) { // an Item Definition made for the test (a run before may have made it)
    BpAsset* it = bp_find_name(BPA_DATA, name);
    if (!it) it = bp_create(BPA_DATA, "/Content/HorrorTest", name, "Item Definition");
    if (!it) return 0;
    int k = bp_var_index(it, "Max Stack");
    if (k >= 0) it->vars[k].def.v[0] = 10.0f;
    bp_save(it);
    inv_items_refresh();
    const ItemDef* d = inv_item_by_name(name);
    return d ? d->hash : 0u;
}

static void world_base(Editor* ed) {
    World* w = &ed->world;
    ecs_shutdown(w);
    ecs_init(w);
    ed->selected = ENTITY_NONE;
    Entity f = box(w, "Floor", 0, 0, -50, 1.0f);
    CTransform* ft = ecs_get(w, f, COMP_TRANSFORM);
    ft->scale[0] = ft->scale[1] = 80.0f, ft->flags = MOBILITY_STATIC;
    Entity s = actor(w, COMP_BIT(COMP_LIGHT), "Sun", 0, 0, 2000);
    CLight* sl = ecs_get(w, s, COMP_LIGHT);
    sl->type = LIGHT_DIRECTIONAL, sl->intensity = 3000.0f, sl->cast_shadows = 1, sl->color[0] = sl->color[1] = sl->color[2] = 1.0f;
    CTransform* st = ecs_get(w, s, COMP_TRANSFORM);
    st->rotation[0] = -50.0f, st->rotation[1] = 30.0f, st->flags = MOBILITY_STATIC;
    Entity k = actor(w, COMP_BIT(COMP_LIGHT), "Sky", 0, 0, 1900);
    CLight* kl = ecs_get(w, k, COMP_LIGHT);
    kl->type = LIGHT_SKY, kl->intensity = 1.0f, kl->color[0] = kl->color[1] = kl->color[2] = 1.0f;
    T.player = actor(w, COMP_BIT(COMP_CHARACTER) | COMP_BIT(COMP_INVENTORY), "Player", 0, 0, 100);
    CCharacter* c = ecs_get(w, T.player, COMP_CHARACTER);
    c->max_walk_speed = 400.0f, c->jump_z_velocity = 420.0f, c->gravity_scale = 1.0f, c->radius = 34.0f, c->half_height = 88.0f;
    c->auto_possess = 1, c->camera_distance = 0.0f;
    ed->cam.pos[0] = -300.0f, ed->cam.pos[1] = 0.0f, ed->cam.pos[2] = 200.0f, ed->cam.yaw = 0.0f, ed->cam.pitch = -5.0f;
}
static void walk(World* w, float x) {
    CCharacter* c = ecs_alive(w, T.player) ? ecs_get(w, T.player, COMP_CHARACTER) : NULL;
    if (c) c->input[0] = x, c->input[1] = 0.0f;
}
static void teleport(World* w, Entity e, float x, float y) {
    CTransform* t = ecs_get(w, e, COMP_TRANSFORM);
    if (t) t->location[0] = x, t->location[1] = y, ecs_touch(w, e);
}

// --- shapeshift (N9) ---
static bool shift_setup(World* w) {
    if (!anim_mesh_name("SK_Dog")) anim_make_pack(ANIM_PACK_QUADRUPED);
    char p[1200];
    snprintf(p, sizeof p, "%s/Materials/Examples/M_Screen.rmat", content_root());
    Material* m = mat_load(p);
    CHECK(m && anim_mesh_name("SK_Dog") && anim_mesh_name("SK_Mannequin_Female"), "the dog, the female Mannequin or M_Screen is missing");
    if (T.fail) return false;
    T.u[15] = m->hash;
    T.a[0] = skel(w, "Shifter", "SK_Mannequin", "MM_Walk", 400, 0, 180);
    T.a[1] = skel(w, "Model", "SK_Mannequin_Female", "MM_Run", 400, 300, 180);
    return !T.fail;
}
static void shift_step(World* w, double el) {
    Entity A = T.a[0];
    float st = anim_shapeshift_state(w, A);
    switch (T.phase) {
    case 0:
        if (el < 0.6) break;
        anim_voice_set(T.a[1], "", 0.7f); // (no sound in the test's content: the pitch is what's copied)
        T.ok[0] = anim_shapeshift_named(w, A, "SK_Dog", "M_Screen", 0.8f, true);
        T.f[0] = (float)el, T.u[0] = (uint32_t)T.frame, T.phase = 1, T.gt0 = T.gt, T.worst_blend = 0.0;
        break;
    case 1: // the swap: within a few frames
        if (mesh_of(w, A) == hash_of("SK_Dog")) {
            T.u[1] = (uint32_t)T.frame - T.u[0];
            const CTransform* t = ecs_get(w, anim_mesh_entity(w, A), COMP_TRANSFORM);
            T.f[1] = t ? t->scale[0] : 0.0f; // (the old height over the new)
            const CStaticMesh* sm = first_part_mesh(w, A);
            T.ok[1] = sm && sm->material == T.u[15];
            T.ok[2] = retarget_find("SK_Mannequin", "SK_Dog") != NULL;
            T.f[2] = st, T.phase = 2;
        } else if (T.frame - (int)T.u[0] > 30)
            T.phase = 9;
        break;
    case 2: // the blend: its progress up to 1, the size back to 1
        T.ok[3] = T.ok[3] || st > 0.3f;
        T.worst_blend = fmax(T.worst_blend, T.dt_wall);
        if (st < 0.0f) {
            // (2026-11-26, regression) on the game's clock, the blend's own: a slow frame (its dt cut to 0.1 s) made the
            // wall clock say 1.68 s for a 0.8 s blend once
            T.f[3] = (float)(T.gt - T.gt0);
            const CTransform* t = ecs_get(w, anim_mesh_entity(w, A), COMP_TRANSFORM);
            T.f[4] = t ? t->scale[0] : 0.0f;
            T.phase = 3, T.f[5] = (float)el, T.u[2] = 0, T.u[3] = 0;
            pose_moved(w, A);
        } else if (el - T.f[0] > 4.0)
            T.phase = 9;
        break;
    case 3: // still moving as the dog (the Mannequin's walk retargeted)
        T.u[2] += pose_moved(w, A), T.u[3]++;
        if (el - T.f[5] > 0.6) {
            T.ok[4] = anim_shapeshift_copy(w, A, T.a[1], 0.3f);
            T.phase = 4, T.f[5] = (float)el;
        }
        break;
    case 4: // Copy Form: the model's mesh, its parts' materials, its voice
        if (st < 0.0f && el - T.f[5] > 0.1) {
            T.ok[5] = mesh_of(w, A) == hash_of("SK_Mannequin_Female");
            const CStaticMesh *x = first_part_mesh(w, A), *y = first_part_mesh(w, T.a[1]);
            T.ok[6] = x && y && x->material == y->material;
            float pitch = 0.0f;
            T.ok[7] = anim_voice_get(A, NULL, &pitch) && fabsf(pitch - 0.7f) < 1e-4f;
            T.ok[8] = anim_shapeshift_named(w, A, "SK_Mannequin", "", 0.0f, false); // back, at once
            T.phase = 5, T.f[5] = (float)el;
        } else if (el - T.f[5] > 3.0)
            T.phase = 9;
        break;
    case 5:
        if (st < 0.0f && el - T.f[5] > 0.1) {
            T.ok[9] = mesh_of(w, A) == hash_of("SK_Mannequin");
            const CTransform* t = ecs_get(w, anim_mesh_entity(w, A), COMP_TRANSFORM);
            T.f[6] = t ? t->scale[0] : 0.0f;
            T.done = true;
        } else if (el - T.f[5] > 3.0)
            T.phase = 9;
        break;
    default: T.done = true; break;
    }
}
static void shift_check(void) {
    const AnimShiftStats* s = anim_shapeshift_stats();
    double per_swap = s->swaps ? s->swap_ms / s->swaps : 0.0, per_frame = s->frames ? s->ms / s->frames : 0.0;
    printf("[RealEngine] horror3_test shapeshift: to the dog in %u frames (scale %.2f at the swap, live retarget %d, material %d), blend %.2f s, scale after %.2f;"
           " moving %u of %u frames; Copy Form mesh %d materials %d voice %d; back %d (scale %.2f); swap %.3f ms (%u), %.4f ms a frame shifting (%u); the blend's slowest frame %.1f ms\n",
           T.u[1], T.f[1], T.ok[2], T.ok[1], T.f[3], T.f[4], T.u[2], T.u[3], T.ok[5], T.ok[6], T.ok[7], T.ok[9], T.f[6], per_swap, s->swaps, per_frame, s->frames,
           T.worst_blend * 1000.0);
    CHECK(T.phase != 9, "a stage never finished (phase %d)", T.phase);
    CHECK(T.ok[0] && T.u[1] >= 1 && T.u[1] <= 6, "Shapeshift: started %d, swapped after %u frames", T.ok[0], T.u[1]);
    CHECK(T.ok[2], "no live retargeter from the Mannequin to the dog");
    CHECK(T.ok[1], "the dog's parts did not take the given material");
    CHECK(T.f[1] > 1.05f || T.f[1] < 0.95f, "Morph Size: it did not start at the old height (scale %.2f)", T.f[1]);
    CHECK(T.ok[3] && T.f[3] > 0.7f && T.f[3] < 1.2f && fabsf(T.f[4] - 1.0f) < 1e-3f, "the blend: progress seen %d, %.2f s (0.8), scale after %.3f", T.ok[3], T.f[3], T.f[4]);
    CHECK(T.u[2] * 2 > T.u[3], "as the dog it stopped moving (%u of %u frames)", T.u[2], T.u[3]);
    CHECK(T.ok[4] && T.ok[5] && T.ok[6] && T.ok[7], "Copy Form: started %d, mesh %d, materials %d, voice %d", T.ok[4], T.ok[5], T.ok[6], T.ok[7]);
    CHECK(T.ok[8] && T.ok[9] && fabsf(T.f[6] - 1.0f) < 1e-3f, "back to the Mannequin: %d %d, scale %.3f", T.ok[8], T.ok[9], T.f[6]);
    CHECK(per_swap < 2.0 && per_frame < 0.05, "the shapeshift costs %.3f ms a swap (2), %.4f ms a frame (0.05)", per_swap, per_frame);
}

// --- shifter (T7) ---
static bool shifter_setup(World* w) {
    if (!anim_mesh_name("SK_Dog")) anim_make_pack(ANIM_PACK_QUADRUPED);
    T.a[0] = skel(w, "Stalker", "SK_Mannequin", "MM_Walk", 280, 0, 180);
    T.a[1] = skel(w, "Model", "SK_Mannequin_Female", "MM_Run", 600, 600, 180);
    bool ok = pcomp(w, T.a[0], "Shapeshifter");
    pset_s(w, T.a[0], "Shapeshifter", "True Form", "SK_Dog"), pset_a(w, T.a[0], "Shapeshifter", "Disguise", T.a[1]);
    pset(w, T.a[0], "Shapeshifter", "Reveal Seconds", 1.0f), pset(w, T.a[0], "Shapeshifter", "Blend", 0.4f);
    pset(w, T.a[0], "Shapeshifter", "Chase Speed", 300.0f), pset(w, T.a[0], "Shapeshifter", "Lose Range", 2000.0f);
    return ok;
}
static void shifter_step(World* w, double el) {
    Entity S = T.a[0];
    int st = (int)pget(w, S, "Shapeshifter", "State");
    if (T.phase == 0 && el > 0.5) { // disguised at the start
        T.ok[0] = mesh_of(w, S) == hash_of("SK_Mannequin_Female") && st == 0;
        T.phase = 1, T.f[0] = (float)el;
    } else if (T.phase == 1) { // the player looks at it from 280 cm: revealed after ~1 s
        if (st >= 1) T.f[1] = (float)el, T.phase = 2; // (watched since the play began: the player faces it)
        else if (el - T.f[0] > 5.0) T.phase = 9;
    } else if (T.phase == 2) {
        if (st == 2) {
            T.ok[1] = mesh_of(w, S) == hash_of("SK_Dog");
            T.f[2] = dist2d(loc(w, S), loc(w, T.player)), T.f[3] = (float)el, T.phase = 3;
        } else if (el - T.f[0] > 6.0)
            T.phase = 9;
    } else if (T.phase == 3 && el - T.f[3] > 0.5) { // closer
        T.f[4] = dist2d(loc(w, S), loc(w, T.player));
        teleport(w, T.player, -2600.0f, 0.0f); // far away: lost
        T.phase = 4, T.f[3] = (float)el;
    } else if (T.phase == 4) {
        if (st == 3) {
            T.f[5] = (float)el - T.f[3];
            RePluginValue in[3] = { va(S), va(T.a[1]), vf(0.0f) }, out[3];
            call("Disguise As", in, 3, out, 1);
            T.ok[2] = out[0].v[0] != 0.0f;
            T.phase = 5, T.f[3] = (float)el;
        } else if (el - T.f[3] > 3.0)
            T.phase = 9;
    } else if (T.phase == 5 && el - T.f[3] > 0.3) {
        RePluginValue in[1] = { va(S) }, out[3];
        call("Get Shapeshifter State", in, 1, out, 3);
        T.ok[3] = (int)out[0].v[0] == 0 && mesh_of(w, S) == hash_of("SK_Mannequin_Female");
        T.u[0] = (uint32_t)out[2].v[0];
        T.done = true;
    } else if (T.phase == 9)
        T.done = true;
}
static void shifter_check(void) {
    printf("[RealEngine] horror3_test shifter: disguised %d, revealed %.2f s into the play (watched from the start) as the dog %d, chase %.0f -> %.0f cm, lost after %.2f s, disguised again %d, reveals %u\n",
           T.ok[0], T.f[1], T.ok[1], T.f[2], T.f[4], T.f[5], T.ok[3], T.u[0]);
    CHECK(T.phase != 9, "a stage never finished (phase %d)", T.phase);
    CHECK(T.ok[0], "not disguised as the model at the start");
    CHECK(T.f[1] > 0.9f && T.f[1] < 2.0f && T.ok[1], "revealed %.2f s into the play (Reveal Seconds 1), its true form %d", T.f[1], T.ok[1]);
    CHECK(T.f[4] < T.f[2] - 60.0f, "it did not chase (%.0f -> %.0f cm)", T.f[2], T.f[4]);
    CHECK(T.f[5] < 0.5f && T.ok[2] && T.ok[3] && T.u[0] == 1, "lost after %.2f s, Disguise As %d, disguised %d, reveals %u", T.f[5], T.ok[2], T.ok[3], T.u[0]);
}

// --- servo (T14) ---
static bool servo_setup(World* w) {
    T.a[0] = skel(w, "Rig", "SK_Mannequin", "MM_Walk", 300, 0, 180);
    const SkelMesh* m = anim_mesh_name("SK_Mannequin");
    bool ok = pcomp(w, T.a[0], "Servo Rig");
    pset(w, T.a[0], "Servo Rig", "Steps", 8.0f), pset(w, T.a[0], "Servo Rig", "Stall", 0.25f);
    pset_s(w, T.a[0], "Servo Rig", "Eye Part", m && m->nparts ? "head" : "Skin"); // (parts by bone, or its skins)
    return ok;
}
static float eye_emission(World* w) {
    Entity ps[64];
    uint32_t n = anim_mesh_parts(w, T.a[0], ps, 64);
    float mx = 0.0f;
    for (uint32_t i = 0; i < n; i++) {
        const CStaticMesh* sm = ecs_get(w, ps[i], COMP_STATIC_MESH);
        if (sm) mx = fmaxf(mx, sm->emissive[0]);
    }
    return mx;
}
static void servo_step(World* w, double el) {
    bool moved = pose_moved(w, T.a[0]);
    if (T.phase == 0 && el > 1.0) T.phase = 1, T.f[0] = (float)el, T.u[0] = T.u[1] = 0;
    else if (T.phase == 1) { // 3 s powered: changes only at the steps
        T.u[0] += moved, T.u[1]++;
        if (el - T.f[0] > 3.0) {
            RePluginValue in[2] = { va(T.a[0]) }, out[4];
            call("Get Rig State", in, 1, out, 4);
            T.ok[0] = out[0].v[0] != 0.0f && out[1].v[0] != 0.0f;
            T.u[2] = (uint32_t)out[2].v[0], T.u[3] = (uint32_t)out[3].v[0];
            T.f[1] = eye_emission(w);
            in[1] = vf(0.0f);
            call("Power Rig", in, 2, out, 0);
            T.phase = 2, T.f[0] = (float)el, T.u[4] = T.u[5] = 0;
        }
    } else if (T.phase == 2 && el - T.f[0] > 0.5) { // off: smooth (every pose), dark
        T.u[4] += moved, T.u[5]++;
        if (el - T.f[0] > 1.5) T.f[2] = eye_emission(w), T.done = true;
    }
}
static void servo_check(void) {
    printf("[RealEngine] horror3_test servo: powered, the pose changed %u of %u frames (rig steps %u, stalls %u), eyes %.1f; off: %u of %u frames, eyes %.2f\n",
           T.u[0], T.u[1], T.u[2], T.u[3], T.f[1], T.u[4], T.u[5], T.f[2]);
    CHECK(T.u[0] >= 12 && T.u[0] <= 26 && T.u[1] > 3 * T.u[0], "the pose was not in servo steps (%u changes in %u frames over 3 s; 8 a second)", T.u[0], T.u[1]);
    CHECK(T.u[3] >= 1, "no joint caught (stalls %u)", T.u[3]);
    CHECK(T.ok[0] && T.f[1] > 1.0f, "the eyes did not light up near the player (lit %d, %.1f)", T.ok[0], T.f[1]);
    CHECK(T.u[4] * 10 > T.u[5] * 8 && T.f[2] < 0.5f, "powered off it is not smooth and dark (%u of %u frames, eyes %.2f)", T.u[4], T.u[5], T.f[2]);
}

// --- puzzle (T11) ---
static bool puzzle_setup(World* w) {
    char dir[1100];
    snprintf(dir, sizeof dir, "%s/HorrorTest", ui_content_root());
    re_make_dirs(dir);
    T.u[0] = battery_like("DA_TestFuse"), T.u[1] = battery_like("DA_TestKey");
    CHECK(T.u[0] && T.u[1], "the fuse and key items were not made");
    for (int i = 0; i < 5; i++) T.a[i] = device(w, "Door", DEV_DOOR, 200.0f + 200.0f * (float)i, 400.0f);
    T.a[5] = actor(w, 0, "Lock", 200, 200, 100);
    T.a[6] = actor(w, 0, "Fuses", 400, 200, 100);
    T.a[7] = actor(w, 0, "Levers", 600, 200, 100);
    for (int i = 0; i < 3; i++) T.a[8 + i] = device(w, "Lever", DEV_LEVER, 600.0f + 60.0f * (float)i, 100.0f);
    bool ok = pcomp(w, T.a[5], "Combination Lock") && pcomp(w, T.a[6], "Fuse Box") && pcomp(w, T.a[7], "Lever Sequence");
    pset_s(w, T.a[5], "Combination Lock", "Code", "4271"), pset_a(w, T.a[5], "Combination Lock", "Target", T.a[0]);
    pset_s(w, T.a[6], "Fuse Box", "Fuse Item", "DA_TestFuse"), pset_a(w, T.a[6], "Fuse Box", "Target", T.a[1]);
    pset_s(w, T.a[7], "Lever Sequence", "Order", "2,1,3"), pset_a(w, T.a[7], "Lever Sequence", "Target", T.a[2]);
    for (int i = 0; i < 3; i++) ok &= pcomp(w, T.a[8 + i], "Puzzle Lever"), pset(w, T.a[8 + i], "Puzzle Lever", "Index", (float)(i + 1)), pset_a(w, T.a[8 + i], "Puzzle Lever", "Sequence", T.a[7]);
    // two sockets of a group, their pieces lying near; a locked door (itself)
    T.a[11] = actor(w, 0, "Socket A", 800, 0, 100);
    Entity s2 = actor(w, 0, "Socket B", 900, 0, 100);
    ok &= pcomp(w, T.a[11], "Piece Socket") && pcomp(w, s2, "Piece Socket");
    pset_s(w, T.a[11], "Piece Socket", "Piece Tag", "Piece.Gear"), pset_s(w, s2, "Piece Socket", "Piece Tag", "Piece.Gear");
    pset_a(w, T.a[11], "Piece Socket", "Target", T.a[3]);
    for (int i = 0; i < 2; i++) {
        Entity pc = box(w, "Gear", 800.0f + 100.0f * (float)i, 300.0f, 100.0f, 0.2f);
        gt_add(w, pc, "Piece.Gear");
        T.u[4 + i] = pc;
    }
    ok &= pcomp(w, T.a[4], "Locked Door");
    pset_s(w, T.a[4], "Locked Door", "Key Item", "DA_TestKey"), pset(w, T.a[4], "Locked Door", "Consume", 1.0f);
    return ok && !T.fail;
}
static bool open_(World* w, int i) { return interaction_device_active(w, T.a[i]); }
static void puzzle_step(World* w, double el) {
    RePluginValue in[2], out[2];
    if (T.frame == 3) inv_add(w, T.player, T.u[0], 3);
    if (el < 0.5) return;
    switch (T.phase) {
    case 0: // the lock: a wrong code, then its digits
        in[0] = va(T.a[5]), in[1] = vs("1111");
        call("Try Code", in, 2, out, 1);
        T.ok[0] = out[0].v[0] == 0.0f && pget(w, T.a[5], "Combination Lock", "Attempts") == 1.0f && !open_(w, 0);
        for (int d = 0; d < 4; d++) {
            in[1] = vf((float)("4271"[d] - '0'));
            call("Enter Digit", in, 2, out, 1);
        }
        T.ok[1] = out[0].v[0] != 0.0f && open_(w, 0);
        // the fuses: three in, the fourth refused
        in[0] = va(T.a[6]);
        T.ok[2] = true;
        for (int k = 0; k < 3; k++) {
            call("Insert Fuse", in, 1, out, 1);
            T.ok[2] &= out[0].v[0] != 0.0f && (k == 2 || !open_(w, 1)); // (open only at the third)
        }
        T.ok[3] = open_(w, 1);
        call("Insert Fuse", in, 1, out, 1);
        T.ok[4] = out[0].v[0] == 0.0f;
        interaction_device_set(w, T.a[8], true, T.player); // (a wrong first lever)
        T.phase = 1, T.f[9] = (float)el;
        break;
    case 1: case 2: case 3: case 4: // (a quarter second between the pulls: the plugin's tick sees each)
        if (el - T.f[9] < 0.25) break;
        T.f[9] = (float)el;
        if (T.phase == 1) T.u[6] = (uint32_t)pget(w, T.a[7], "Lever Sequence", "Mistakes"), T.ok[5] = !interaction_device_active(w, T.a[8]);
        { static const int order[4] = { 9, 8, 10, -1 };
          if (order[T.phase - 1] >= 0) interaction_device_set(w, T.a[order[T.phase - 1]], true, T.player); }
        T.phase++;
        break;
    case 5: // the levers' door; the pieces set near their sockets
        if (el - T.f[9] < 0.25) break;
        T.ok[6] = open_(w, 2);
        teleport(w, (Entity)T.u[4], 815.0f, 10.0f);
        T.phase = 6;
        break;
    case 6:
        T.ok[7] = pget(w, T.a[11], "Piece Socket", "Filled") == 1.0f && !open_(w, 3) && fabsf(loc(w, (Entity)T.u[4])[0] - 800.0f) < 0.5f;
        teleport(w, (Entity)T.u[5], 890.0f, -20.0f);
        T.phase = 7;
        break;
    case 7: // both: the door; the keyed door without the key, then with it
        T.ok[8] = open_(w, 3);
        in[0] = va(T.a[4]);
        call("Unlock With Key", in, 1, out, 1);
        T.ok[9] = out[0].v[0] == 0.0f && !open_(w, 4);
        inv_add(w, T.player, T.u[1], 1);
        call("Unlock With Key", in, 1, out, 1);
        T.ok[10] = out[0].v[0] != 0.0f && open_(w, 4) && inv_count(w, T.player, T.u[1]) == 0;
        T.done = true;
        break;
    default: break;
    }
}
static void puzzle_check(void) {
    printf("[RealEngine] horror3_test puzzle: lock wrong %d right %d; fuses %d open %d fourth refused %d; levers wrong reset %d (mistakes %u) solved %d; pieces %d %d; key without %d with %d\n",
           T.ok[0], T.ok[1], T.ok[2], T.ok[3], T.ok[4], T.ok[5], T.u[6], T.ok[6], T.ok[7], T.ok[8], T.ok[9], T.ok[10]);
    CHECK(T.ok[0] && T.ok[1], "the combination lock (wrong %d, right %d)", T.ok[0], T.ok[1]);
    CHECK(T.ok[2] && T.ok[3] && T.ok[4], "the fuse box (inserted %d, open %d, fourth refused %d)", T.ok[2], T.ok[3], T.ok[4]);
    CHECK(T.ok[5] && T.u[6] == 1 && T.ok[6], "the levers (reset %d, mistakes %u, solved %d)", T.ok[5], T.u[6], T.ok[6]);
    CHECK(T.ok[7] && T.ok[8], "the pieces (first snapped %d, both open %d)", T.ok[7], T.ok[8]);
    CHECK(T.ok[9] && T.ok[10], "the keyed door (refused without %d, opened with %d)", T.ok[9], T.ok[10]);
}

// --- chase (T13) ---
static bool chase_setup(World* w) {
    T.a[0] = actor(w, COMP_BIT(COMP_RAIL), "Route", 0, 0, 0);
    CRail* r = ecs_get(w, T.a[0], COMP_RAIL);
    spline_component_defaults(r, SPLINE_KIND_SPLINE);
    r->npoints = 4;
    for (int i = 0; i < 4; i++) r->points[i][0] = 800.0f * (float)i, r->points[i][1] = r->points[i][2] = 0.0f;
    teleport(w, T.player, 600.0f, 0.0f);
    T.a[1] = box(w, "Chaser", 0, 0, 100, 1.0f);
    T.a[2] = device(w, "Chase Door", DEV_DOOR, 1400.0f, 160.0f);
    bool ok = pcomp(w, T.a[1], "Chase") && pcomp(w, T.a[2], "Chase Door");
    pset_a(w, T.a[1], "Chase", "Route", T.a[0]);
    pset(w, T.a[1], "Chase", "Start Gap", 700.0f), pset(w, T.a[1], "Chase", "Base Speed", 380.0f);
    pset(w, T.a[2], "Chase Door", "Breach Seconds", 1.0f);
    return ok;
}
static void chase_step(World* w, double el) {
    RePluginValue in[1] = { va(T.a[1]) }, out[4];
    call("Get Chase State", in, 1, out, 4);
    int st = (int)out[0].v[0];
    float gap = out[1].v[0], prog = out[2].v[0];
    if (T.phase == 0) {
        walk(w, 0.0f);
        if (el > 0.5) {
            call("Start Chase", in, 1, out, 1);
            T.ok[0] = out[0].v[0] != 0.0f, T.phase = 1, T.f[0] = (float)el, T.f[1] = 1e9f, T.f[2] = 0.0f;
        }
    } else if (T.phase == 1) { // running: the gap held, the door slammed behind, escaped at the end
        walk(w, 1.0f);
        if (el - T.f[0] > 1.2 && pget(w, T.a[2], "Chase Door", "Slammed") == 0.0f) T.f[1] = fminf(T.f[1], gap), T.f[2] = fmaxf(T.f[2], gap);
        if (pget(w, T.a[2], "Chase Door", "Slammed") == 1.0f && T.f[3] == 0.0f) T.f[3] = prog, T.ok[1] = !interaction_device_active(w, T.a[2]);
        float cx = loc(w, T.a[1])[0];
        if (fabsf(cx - 1320.0f) < 2.0f) T.f[4] += 1.0f / 60.0f, T.u[0]++; // (held at the door: frames)
        if (st == 3) T.f[5] = prog, T.phase = 2, T.f[0] = (float)el;
        else if (st == 2 || el - T.f[0] > 14.0) T.phase = 9, T.u[1] = (uint32_t)st;
    } else if (T.phase == 2) { // again, standing still: caught
        walk(w, 0.0f);
        teleport(w, T.player, 1000.0f, 0.0f);
        call("Start Chase", in, 1, out, 1);
        T.phase = 3, T.f[0] = (float)el;
    } else if (T.phase == 3) {
        walk(w, 0.0f);
        if (st == 2) T.f[6] = (float)el - T.f[0], T.done = true;
        else if (el - T.f[0] > 8.0) T.phase = 9;
    } else
        T.done = true;
}
static void chase_check(void) {
    printf("[RealEngine] horror3_test chase: started %d, gap %.0f..%.0f cm (ideal 500), the door slammed at %.0f cm (shut %d), the chaser held %u frames there,"
           " escaped at %.0f cm; standing still caught after %.2f s\n",
           T.ok[0], T.f[1], T.f[2], T.f[3], T.ok[1], T.u[0], T.f[5], T.f[6]);
    CHECK(T.phase != 9, "the chase did not end as it should (phase %d, state %u)", T.phase, T.u[1]);
    CHECK(T.ok[0], "Start Chase did not start");
    CHECK(T.f[1] > 200.0f && T.f[2] < 800.0f, "the elastic speed did not hold the gap (%.0f..%.0f cm)", T.f[1], T.f[2]);
    CHECK(T.f[3] > 1540.0f && T.f[3] < 1700.0f && T.ok[1], "the door slammed at %.0f cm (1550), shut %d", T.f[3], T.ok[1]);
    CHECK(T.u[0] >= 20, "the slammed door did not hold the chaser (%u frames)", T.u[0]);
    CHECK(T.f[5] > 2200.0f, "the player did not escape at the end (%.0f cm)", T.f[5]);
    CHECK(T.f[6] > 0.5f && T.f[6] < 6.0f, "standing still the player was not caught (%.2f s)", T.f[6]);
}

static void step(Editor* ed, double dt) {
    World* w = &ed->world;
    T.frame++;
    double now = re_time_seconds();
    if (T.frame == 1) T.t0 = now;
    if (T.frame == 3) plugins_tick_stats(NULL, NULL, true);
    double el = now - T.t0;
    T.gt += dt, T.dt_wall = T.frame > 1 ? now - T.last_now : 0.0, T.last_now = now; // (2026-11-26)
    if (T.done || T.frame < 3) return;
    switch (T.mode) {
    case H_SHIFT: shift_step(w, el); break;
    case H_SHIFTER: shifter_step(w, el); break;
    case H_SERVO: servo_step(w, el); break;
    case H_PUZZLE: puzzle_step(w, el); break;
    case H_CHASE: chase_step(w, el); break;
    default: break;
    }
    if (T.done) plugins_tick_stats(&T.ms, &T.frames, false);
}

bool horror3_test_setup(Editor* ed, const char* mode) {
    memset(&T, 0, sizeof T);
    for (int i = 1; i <= H_CHASE; i++)
        if (!strcmp(mode, k_mode[i])) T.mode = i;
    if (!T.mode) {
        printf("[RealEngine] FAIL: horror3_test: no such mode %s\n", mode);
        return false;
    }
    world_base(ed);
    World* w = &ed->world;
    bool ok = T.mode == H_SHIFT ? shift_setup(w) : T.mode == H_SHIFTER ? shifter_setup(w) : T.mode == H_SERVO ? servo_setup(w) : T.mode == H_PUZZLE ? puzzle_setup(w) : chase_setup(w);
    if (!ok || T.fail) return false;
    ed->test_step = step;
    editor_play(ed, 0.0);
    return true;
}

bool horror3_test_check(Editor* ed) {
    (void)ed;
    CHECK(T.done, "the test's time was not reached");
    if (!T.fail) switch (T.mode) {
        case H_SHIFT: shift_check(); break;
        case H_SHIFTER: shifter_check(); break;
        case H_SERVO: servo_check(); break;
        case H_PUZZLE: puzzle_check(); break;
        case H_CHASE: chase_check(); break;
        default: break;
        }
    double per = T.frames ? T.ms / T.frames : 0.0;
    printf("[RealEngine] horror3_test %s: the plugins' ticks %.4f ms a frame (%u frames)\n", k_mode[T.mode], per, T.frames);
    CHECK(per < 0.1, "the plugins' ticks cost %.4f ms a frame (budget 0.1)", per);
    printf("[RealEngine] horror3_test %s: %s\n", k_mode[T.mode], T.fail ? "failed" : "OK");
    return !T.fail;
}
