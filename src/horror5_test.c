// (2026-11-26, lotes 5-6 terror) --horror5-test <mode> (notas-dev/plugins-genero.md): the terror plugins T18, T19, T23,
// T26, T27:
//   survival (T18): a 2x3 shotgun and two herbs fill a 3x3 bag; a 2x2 rifle doesn't fit (On Bag Full); the herbs
//     combine into a mix; ammo spent, then too little; the mix stored in a box and taken back;
//   saveroom (T19): inside a safe room the AI doesn't see the player, the tension eased; the save point refuses without
//     the ribbon, saves with it (spent); outside the room the AI sees it;
//   arcade (T23): five right presses score, a wrong one and a timeout cost lives, the last wrong one ends the game with
//     its high score; a new coin starts over;
//   coop (T26): the hunter picks the player alone and nearest, downs it (tagged, the hunter turns to the other), the
//     teammate revives it in Revive Seconds; its voice's volume by the distance (far, near);
//   weakspots (T27): a headshot triples, the body takes it as is, a shot on the thigh takes the leg off (the creature
//     crawls at half speed).
// Each prints the plugins' tick CPU ms a frame.
#include "horror5_test.h"

#include <math.h>
#include <stdio.h>
#include <string.h>

#include "ai.h"
#include "anim.h"
#include "blueprint.h"
#include "components.h"
#include "ecs.h"
#include "editor.h"
#include "gameplay_tags.h"
#include "health.h"
#include "inventory.h"
#include "platform.h"
#include "platform_files.h"
#include "plugin_api.h"
#include "plugins.h"
#include "terror.h"
#include "ui_widget.h"
#include "voice.h"

enum { H_SURVIVAL = 1, H_SAVEROOM, H_ARCADE, H_COOP, H_WEAKSPOTS };
static const char* const k_mode[] = { "", "survival", "saveroom", "arcade", "coop", "weakspots" };

static struct {
    int mode, phase, frame;
    bool fail, done, ok[24];
    double t0, ms;
    uint32_t frames;
    Entity player, a[8];
    float f[24];
    uint32_t u[16];
} T;

#define CHECK(c, ...) do { if (!(c)) { printf("[RealEngine] FAIL: horror5_test %s: ", k_mode[T.mode]); printf(__VA_ARGS__); printf("\n"); T.fail = true; } } while (0)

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
static Entity character(World* w, const char* name, float x, float y, float yaw, bool mesh, bool ai, float health) {
    Entity e = actor(w, COMP_BIT(COMP_CHARACTER) | (mesh ? COMP_BIT(COMP_SKELETAL_MESH) : 0) | (ai ? COMP_BIT(COMP_AI_AGENT) : 0) | (health > 0.0f ? COMP_BIT(COMP_HEALTH) : 0), name, x, y, 92.0f);
    ((CTransform*)ecs_get(w, e, COMP_TRANSFORM))->rotation[1] = yaw;
    CCharacter* c = ecs_get(w, e, COMP_CHARACTER);
    c->max_walk_speed = 400.0f, c->jump_z_velocity = 420.0f, c->gravity_scale = 1.0f, c->radius = 34.0f, c->half_height = 88.0f;
    if (mesh) {
        CSkeletalMesh* sk = ecs_get(w, e, COMP_SKELETAL_MESH);
        const SkelMesh* m = anim_mesh_name("SK_Mannequin");
        const AnimSeq* a = anim_seq_name("MM_Idle");
        sk->mesh = m ? m->hash : 0, sk->anim = a ? a->hash : 0, sk->play_rate = 1.0f, sk->loop = 1;
    }
    if (ai) {
        CAIAgent* a = ecs_get(w, e, COMP_AI_AGENT);
        a->mode = AI_MODE_NONE, a->team = 1, a->sight_radius = 2000.0f, a->sight_angle = 120.0f;
    }
    if (health > 0.0f) {
        CHealth* h = ecs_get(w, e, COMP_HEALTH);
        h->max_health = h->health = health, h->death = HEALTH_DEATH_EVENT;
    }
    return e;
}
static const float* loc(World* w, Entity e) {
    static const float z[3];
    const CTransform* t = ecs_alive(w, e) ? ecs_get(w, e, COMP_TRANSFORM) : NULL;
    return t ? t->location : z;
}
static float d2(const float a[3], const float b[3]) { return sqrtf((a[0] - b[0]) * (a[0] - b[0]) + (a[1] - b[1]) * (a[1] - b[1])); }
static void place(World* w, Entity e, float x, float y) {
    CTransform* t = ecs_get(w, e, COMP_TRANSFORM);
    if (t) t->location[0] = x, t->location[1] = y, ecs_touch(w, e);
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
static uint32_t item(const char* name) { // an Item Definition made for the test (a run before may have made it)
    char dir[1100];
    snprintf(dir, sizeof dir, "%s/HorrorTest", ui_content_root());
    re_make_dirs(dir);
    BpAsset* it = bp_find_name(BPA_DATA, name);
    if (!it) it = bp_create(BPA_DATA, "/Content/HorrorTest", name, "Item Definition");
    if (!it) return 0;
    int k = bp_var_index(it, "Max Stack");
    if (k >= 0) it->vars[k].def.v[0] = 20.0f;
    bp_save(it);
    inv_items_refresh();
    const ItemDef* d = inv_item_by_name(name);
    return d ? d->hash : 0u;
}
static int count_of(World* w, Entity e, const char* name) {
    const ItemDef* d = inv_item_by_name(name);
    return d ? inv_count(w, e, d->hash) : 0;
}
static bool agent_sees(Entity pawn) {
    AiDebug d[16];
    uint32_t n = ai_debug(d, 16);
    for (uint32_t i = 0; i < n; i++)
        if (d[i].pawn == pawn) return d[i].sees;
    return false;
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
    ((CTransform*)ecs_get(w, s, COMP_TRANSFORM))->rotation[0] = -50.0f;
    Entity k = actor(w, COMP_BIT(COMP_LIGHT), "Sky", 0, 0, 1900);
    CLight* kl = ecs_get(w, k, COMP_LIGHT);
    kl->type = LIGHT_SKY, kl->intensity = 1.0f, kl->color[0] = kl->color[1] = kl->color[2] = 1.0f;
    T.player = actor(w, COMP_BIT(COMP_CHARACTER) | COMP_BIT(COMP_INVENTORY), "Player", 0, 0, 100);
    CCharacter* c = ecs_get(w, T.player, COMP_CHARACTER);
    c->max_walk_speed = 400.0f, c->jump_z_velocity = 420.0f, c->gravity_scale = 1.0f, c->radius = 34.0f, c->half_height = 88.0f;
    c->auto_possess = 1, c->camera_distance = 0.0f;
    ed->cam.pos[0] = -300.0f, ed->cam.pos[1] = 0.0f, ed->cam.pos[2] = 200.0f, ed->cam.yaw = 0.0f, ed->cam.pitch = -5.0f;
}

// --- survival (T18) ---
static bool survival_setup(World* w) {
    const char* names[] = { "DA_TestShotgun", "DA_TestRifle", "DA_TestHerbG", "DA_TestHerbR", "DA_TestHerbMix", "DA_TestAmmo" };
    for (int i = 0; i < 6; i++) CHECK(item(names[i]), "the item %s was not made", names[i]);
    Entity r = actor(w, 0, "Rules", 0, 0, 0), s1 = actor(w, 0, "Size Shotgun", 0, 0, 0), s2 = actor(w, 0, "Size Rifle", 0, 0, 0), rc = actor(w, 0, "Recipe", 0, 0, 0);
    T.a[0] = actor(w, 0, "Box", 200, 0, 0);
    bool ok = pcomp(w, T.player, "Survival Bag") && pcomp(w, r, "Survival Rules") && pcomp(w, s1, "Item Size") && pcomp(w, s2, "Item Size") && pcomp(w, rc, "Item Recipe") && pcomp(w, T.a[0], "Item Box");
    pset(w, T.player, "Survival Bag", "Columns", 3.0f), pset(w, T.player, "Survival Bag", "Rows", 3.0f);
    pset_s(w, r, "Survival Rules", "Ammo Item", "DA_TestAmmo");
    pset_s(w, s1, "Item Size", "Item", "DA_TestShotgun"), pset(w, s1, "Item Size", "Width", 2.0f), pset(w, s1, "Item Size", "Height", 3.0f);
    pset_s(w, s2, "Item Size", "Item", "DA_TestRifle"), pset(w, s2, "Item Size", "Width", 2.0f), pset(w, s2, "Item Size", "Height", 2.0f);
    pset_s(w, rc, "Item Recipe", "A", "DA_TestHerbG"), pset_s(w, rc, "Item Recipe", "B", "DA_TestHerbR"), pset_s(w, rc, "Item Recipe", "Result", "DA_TestHerbMix");
    return ok && !T.fail;
}
static int pick(const char* name, int n) {
    RePluginValue in[2] = { vs(name), vf((float)n) }, out[1];
    call("Pick Up Item", in, 2, out, 1);
    return (int)out[0].v[0];
}
static void survival_step(World* w, double el) {
    RePluginValue in[2], out[3];
    if (el < 0.5 || T.phase) return;
    T.u[0] = (uint32_t)pick("DA_TestShotgun", 1), T.u[1] = (uint32_t)pick("DA_TestHerbG", 1), T.u[2] = (uint32_t)pick("DA_TestHerbR", 1);
    in[0] = vs("DA_TestRifle"), call("Can Carry", in, 1, out, 1), T.ok[0] = out[0].v[0] == 0.0f;
    T.u[3] = (uint32_t)pick("DA_TestRifle", 1);
    call("Get Bag State", NULL, 0, out, 3), T.u[4] = (uint32_t)out[0].v[0], T.u[5] = (uint32_t)out[1].v[0];
    in[0] = vs("DA_TestHerbG"), in[1] = vs("DA_TestHerbR"), call("Combine Items", in, 2, out, 2);
    T.ok[1] = out[0].v[0] != 0.0f && !strcmp(re_value_string(&out[1]), "DA_TestHerbMix");
    T.ok[2] = count_of(w, T.player, "DA_TestHerbG") == 0 && count_of(w, T.player, "DA_TestHerbR") == 0 && count_of(w, T.player, "DA_TestHerbMix") == 1;
    T.u[6] = (uint32_t)pick("DA_TestAmmo", 5);
    in[0] = vf(3.0f), call("Use Ammo", in, 1, out, 2), T.ok[3] = out[0].v[0] != 0.0f && (int)out[1].v[0] == 2;
    call("Use Ammo", in, 1, out, 2), T.ok[4] = out[0].v[0] == 0.0f && (int)out[1].v[0] == 2;
    in[0] = vs("DA_TestHerbMix"), in[1] = vf(1.0f), call("Store In Box", in, 2, out, 1), T.ok[5] = (int)out[0].v[0] == 1 && count_of(w, T.player, "DA_TestHerbMix") == 0;
    call("Take From Box", in, 2, out, 1), T.ok[6] = (int)out[0].v[0] == 1 && count_of(w, T.player, "DA_TestHerbMix") == 1;
    call("Take From Box", in, 2, out, 1), T.ok[7] = (int)out[0].v[0] == 0; // (the box empty now)
    T.phase = 1, T.done = true;
}
static void survival_check(void) {
    printf("[RealEngine] horror5_test survival: picked %u %u %u, the rifle refused %d (%u went in), bag %u used %u free; combined %d (%d); ammo 5 -3 %d, -3 refused %d; box in %d, out %d, empty %d\n",
           T.u[0], T.u[1], T.u[2], T.ok[0], T.u[3], T.u[4], T.u[5], T.ok[1], T.ok[2], T.ok[3], T.ok[4], T.ok[5], T.ok[6], T.ok[7]);
    CHECK(T.u[0] == 1 && T.u[1] == 1 && T.u[2] == 1 && T.u[4] == 8 && T.u[5] == 1, "the bag: %u %u %u picked, %u cells used (8), %u free (1)", T.u[0], T.u[1], T.u[2], T.u[4], T.u[5]);
    CHECK(T.ok[0] && T.u[3] == 0, "the 2x2 rifle fit a bag with one cell free (%d, %u)", T.ok[0], T.u[3]);
    CHECK(T.ok[1] && T.ok[2], "Combine Items: %d, the herbs into the mix %d", T.ok[1], T.ok[2]);
    CHECK(T.u[6] == 5 && T.ok[3] && T.ok[4], "Use Ammo: picked %u, spent %d, refused %d", T.u[6], T.ok[3], T.ok[4]);
    CHECK(T.ok[5] && T.ok[6] && T.ok[7], "the item box: in %d, out %d, empty after %d", T.ok[5], T.ok[6], T.ok[7]);
}

// --- saveroom (T19) ---
static bool saveroom_setup(World* w) {
    CHECK(item("DA_TestRibbon"), "the ribbon item was not made");
    T.a[0] = actor(w, 0, "Safe Room", 0, 0, 0);
    T.a[1] = box(w, "Typewriter", 100, 60, 40, 0.3f);
    T.a[2] = character(w, "Watcher", 900, 0, 180.0f, false, true, 0.0f);
    bool ok = pcomp(w, T.a[0], "Save Room") && pcomp(w, T.a[1], "Save Point");
    pset(w, T.a[0], "Save Room", "Radius", 300.0f);
    pset_s(w, T.a[1], "Save Point", "Save Item", "DA_TestRibbon"), pset_s(w, T.a[1], "Save Point", "Slot", "HorrorTestSave");
    return ok && !T.fail;
}
static void saveroom_step(World* w, double el) {
    RePluginValue in[1], out[2];
    bool sees = agent_sees(T.a[2]);
    if (T.phase == 0 && el > 2.0) {
        call("Is Safe", NULL, 0, out, 2);
        T.ok[0] = out[0].v[0] != 0.0f && re_value_actor(&out[1]) == T.a[0] && gt_has(w, T.player, "Player.Safe", true);
        T.ok[1] = !sees, T.f[0] = terror_tension_target();
        in[0] = va(T.a[1]);
        call("Save At Point", in, 1, out, 1), T.ok[2] = out[0].v[0] == 0.0f;
        const ItemDef* d = inv_item_by_name("DA_TestRibbon");
        if (d) inv_add(w, T.player, d->hash, 1);
        call("Save At Point", in, 1, out, 1), T.ok[3] = out[0].v[0] != 0.0f;
        T.ok[4] = count_of(w, T.player, "DA_TestRibbon") == 0 && pget(w, T.a[1], "Save Point", "Saves") == 1.0f;
        place(w, T.player, 600.0f, 0.0f); // out of the room, 300 cm from the watcher
        T.phase = 1, T.f[9] = (float)el;
    } else if (T.phase == 1 && el - T.f[9] > 1.5) {
        T.ok[5] = sees && !gt_has(w, T.player, "Player.Safe", true);
        T.done = true;
    }
}
static void saveroom_check(void) {
    printf("[RealEngine] horror5_test saveroom: safe %d, unseen %d (tension to %.2f); save without the ribbon refused %d, with it %d (spent, counted %d); outside seen %d\n",
           T.ok[0], T.ok[1], T.f[0], T.ok[2], T.ok[3], T.ok[4], T.ok[5]);
    CHECK(T.ok[0] && T.ok[1] && T.f[0] < 0.01f, "the safe room: safe %d, unseen %d, tension %.2f", T.ok[0], T.ok[1], T.f[0]);
    CHECK(T.ok[2] && T.ok[3] && T.ok[4], "the save point: refused %d, saved %d, the ribbon spent %d", T.ok[2], T.ok[3], T.ok[4]);
    CHECK(T.ok[5], "out of the safe room the watcher did not see the player");
}

// --- arcade (T23) ---
static bool arcade_setup(World* w) {
    T.a[0] = box(w, "Arcade", 200, 0, 90, 0.8f);
    return pcomp(w, T.a[0], "Arcade Machine");
}
static void arcade_step(World* w, double el) {
    (void)w;
    RePluginValue in[2] = { va(T.a[0]) }, out[4];
    call("Get Arcade State", in, 1, out, 4);
    bool on = out[0].v[0] != 0.0f;
    int score = (int)out[1].v[0], lives = (int)out[2].v[0], prompt = (int)out[3].v[0];
    switch (T.phase) {
    case 0:
        if (el < 0.5) break;
        call("Insert Coin", in, 1, out, 1), T.ok[0] = out[0].v[0] != 0.0f;
        T.phase = 1;
        break;
    case 1: // five right presses
        in[1] = vf((float)prompt), call("Arcade Input", in, 2, NULL, 0);
        if (++T.u[0] == 5) T.phase = 2;
        break;
    case 2: // a wrong one
        T.u[1] = (uint32_t)score;
        in[1] = vf((float)((prompt + 1) % 3)), call("Arcade Input", in, 2, NULL, 0);
        T.phase = 3, T.f[9] = (float)el;
        break;
    case 3: // the time runs out
        if (T.u[2] == 0) T.u[2] = (uint32_t)lives + 100u; // (after the wrong one)
        if (lives < (int)T.u[2] - 100) T.f[0] = (float)el - T.f[9], T.u[3] = (uint32_t)lives, T.phase = 4;
        else if (el - T.f[9] > 4.0) T.phase = 9;
        break;
    case 4: // the last life lost: over
        in[1] = vf((float)((prompt + 2) % 3)), call("Arcade Input", in, 2, NULL, 0);
        T.phase = 5;
        break;
    case 5:
        T.ok[1] = !on && lives == 0 && pget(w, T.a[0], "Arcade Machine", "High Score") == 5.0f;
        call("Insert Coin", in, 1, out, 1), T.ok[2] = out[0].v[0] != 0.0f;
        call("Get Arcade State", in, 1, out, 4), T.ok[3] = out[0].v[0] != 0.0f && (int)out[1].v[0] == 0 && (int)out[2].v[0] == 3;
        T.done = true;
        break;
    default: T.done = true; break;
    }
}
static void arcade_check(void) {
    printf("[RealEngine] horror5_test arcade: started %d, %u right presses scored %u, a wrong one and the time out (%.2f s) left %u life; game over with high score 5 %d; again %d (reset %d)\n",
           T.ok[0], T.u[0], T.u[1], T.f[0], T.u[3], T.ok[1], T.ok[2], T.ok[3]);
    CHECK(T.phase != 9, "the time never ran out");
    CHECK(T.ok[0] && T.u[1] == 5, "Insert Coin %d, scored %u (5)", T.ok[0], T.u[1]);
    CHECK(T.u[3] == 1 && T.f[0] > 0.8f && T.f[0] < 1.4f, "a wrong press and the time out (%.2f s: the window 1.5 x 0.95^5) left %u lives (1)", T.f[0], T.u[3]);
    CHECK(T.ok[1] && T.ok[2] && T.ok[3], "the game over (high score kept) %d, a new coin %d, reset %d", T.ok[1], T.ok[2], T.ok[3]);
}

// --- coop (T26) ---
static bool coop_setup(World* w) {
    CHealth* h = (ecs_add(w, T.player, COMP_HEALTH), ecs_get(w, T.player, COMP_HEALTH));
    if (h) h->max_health = h->health = 100.0f, h->death = HEALTH_DEATH_EVENT;
    T.a[0] = character(w, "Teammate", 1200, 800, 0.0f, false, false, 100.0f);
    T.a[1] = box(w, "Hunter", 1700, 300, 90, 0.5f);
    bool ok = pcomp(w, T.player, "Co-op Player") && pcomp(w, T.a[0], "Co-op Player") && pcomp(w, T.a[1], "Hunter");
    pset(w, T.a[0], "Co-op Player", "Talker", 0.0f);
    pset(w, T.a[1], "Hunter", "Speed", 800.0f), pset(w, T.a[1], "Hunter", "Contact Damage", 250.0f), pset(w, T.a[1], "Hunter", "Retarget Seconds", 0.5f);
    return ok;
}
static void coop_step(World* w, double el) {
    RePluginValue in[3], out[4];
    if (el < 0.3) return;
    if (T.f[10] == 0.0f) T.f[10] = voice_talker_volume(0) > 0.0f ? voice_talker_volume(0) : -1.0f; // (far: by the distance)
    switch (T.phase) {
    case 0: // the first prey: the teammate (nearer, alone)
        in[0] = va(T.a[1]), call("Get Hunter Target", in, 1, out, 2);
        if (re_value_actor(&out[0])) T.ok[0] = re_value_actor(&out[0]) == T.a[0], T.phase = 1, T.f[9] = (float)el;
        break;
    case 1: // downed
        in[0] = va(T.a[0]), call("Get Co-op State", in, 1, out, 4);
        if (out[0].v[0] != 0.0f) {
            T.f[0] = (float)el - T.f[9], T.ok[1] = gt_has(w, T.a[0], "Player.Downed", true);
            T.phase = 2, T.f[9] = (float)el;
        } else if (el - T.f[9] > 6.0)
            T.phase = 9;
        break;
    case 2: // the hunter turns to the player; the player then comes to revive (the hunter held)
        in[0] = va(T.a[1]), call("Get Hunter Target", in, 1, out, 2);
        if (re_value_actor(&out[0]) == T.player || el - T.f[9] > 1.5) {
            T.ok[2] = re_value_actor(&out[0]) == T.player;
            pset(w, T.a[1], "Hunter", "Speed", 0.0f), pset(w, T.a[1], "Hunter", "Contact Damage", 0.0f);
            const float* tp = loc(w, T.a[0]);
            place(w, T.player, tp[0] - 80.0f, tp[1]);
            T.phase = 3, T.f[9] = (float)el;
        }
        break;
    case 3: // held: up after Revive Seconds
        in[0] = va(T.player), in[1] = va(T.a[0]), in[2] = vf(1.0f), call("Revive", in, 3, out, 1);
        in[0] = va(T.a[0]), call("Get Co-op State", in, 1, out, 4);
        if (out[0].v[0] == 0.0f) {
            T.f[1] = (float)el - T.f[9], T.f[2] = out[2].v[0], T.u[0] = (uint32_t)out[3].v[0];
            T.ok[3] = !gt_has(w, T.a[0], "Player.Downed", true);
            T.phase = 4, T.f[9] = (float)el;
        } else if (el - T.f[9] > 6.0)
            T.phase = 9;
        break;
    case 4:
        if (el - T.f[9] > 0.2) T.f[11] = voice_talker_volume(0), T.f[3] = d2(loc(w, T.player), loc(w, T.a[0])), T.done = true;
        break;
    default: T.done = true; break;
    }
}
static void coop_check(void) {
    printf("[RealEngine] horror5_test coop: the hunter took the teammate %d, downed after %.2f s (tagged %d), then went for the player %d; revived after %.2f s with %.0f health (%u, untagged %d);"
           " its voice %.2f far, %.2f at %.0f cm\n", T.ok[0], T.f[0], T.ok[1], T.ok[2], T.f[1], T.f[2], T.u[0], T.ok[3], T.f[10], T.f[11], T.f[3]);
    CHECK(T.phase != 9, "a stage never finished");
    CHECK(T.ok[0], "the hunter did not go for the nearer player alone");
    CHECK(T.ok[1] && T.ok[2], "the teammate downed (tagged %d), the hunter's next prey the player %d", T.ok[1], T.ok[2]);
    CHECK(T.f[1] > 2.8f && T.f[1] < 3.6f && fabsf(T.f[2] - 30.0f) < 0.5f && T.u[0] == 1 && T.ok[3], "the revive: %.2f s (3), %.0f health (30), revives %u", T.f[1], T.f[2], T.u[0]);
    CHECK(T.f[10] > 0.15f && T.f[10] < 0.45f && T.f[11] > 0.9f, "the proximity voice: %.2f far (about 0.28), %.2f near", T.f[10], T.f[11]);
}

// --- weakspots (T27) ---
static bool weak_setup(World* w) {
    T.a[0] = character(w, "Creature", 400, 0, 180.0f, true, false, 1000.0f);
    return pcomp(w, T.a[0], "Weak Spots");
}
static void weak_step(World* w, double el) {
    RePluginValue in[4], out[3];
    if (el < 1.0 || T.phase) return;
    in[0] = va(T.a[0]), in[1] = vs("head"), in[2] = vf(10.0f), in[3] = va(T.player);
    call("Hit Part", in, 4, out, 1), T.f[0] = out[0].v[0];
    in[1] = vs(""), call("Hit Part", in, 4, out, 1), T.f[1] = out[0].v[0];
    float rows[3][4];
    if (anim_socket_world(w, T.a[0], "thigh_l", rows)) {
        in[1].v[0] = rows[0][3] + 3.0f, in[1].v[1] = rows[1][3], in[1].v[2] = rows[2][3]; // (a shot landing on the left thigh)
        in[2] = vf(50.0f);
        call("Hit At", in, 4, out, 2), T.f[2] = out[0].v[0], T.ok[0] = !strcmp(re_value_string(&out[1]), "thigh_l");
    }
    in[0] = va(T.a[0]), call("Get Weak Spots State", in, 1, out, 3);
    T.u[0] = (uint32_t)out[0].v[0], T.u[1] = (uint32_t)out[1].v[0], T.ok[1] = out[2].v[0] != 0.0f;
    const CCharacter* c = ecs_get(w, T.a[0], COMP_CHARACTER);
    T.f[3] = c ? c->max_walk_speed : 0.0f, T.f[4] = health_get(w, T.a[0]);
    T.done = true;
}
static void weak_check(void) {
    printf("[RealEngine] horror5_test weakspots: head 10 -> %.0f, body 10 -> %.0f, the thigh hit %d: 50 -> %.0f, limbs lost %u (head hits %u), crawling %d at %.0f cm/s, health %.0f\n",
           T.f[0], T.f[1], T.ok[0], T.f[2], T.u[1], T.u[0], T.ok[1], T.f[3], T.f[4]);
    CHECK(fabsf(T.f[0] - 30.0f) < 0.1f && fabsf(T.f[1] - 10.0f) < 0.1f, "the multipliers: head %.1f (30), body %.1f (10)", T.f[0], T.f[1]);
    CHECK(T.ok[0] && fabsf(T.f[2] - 30.0f) < 0.1f, "Hit At on the thigh: part %d, %.1f (30)", T.ok[0], T.f[2]);
    CHECK(T.u[1] == 1 && T.u[0] == 1 && T.ok[1] && fabsf(T.f[3] - 200.0f) < 0.5f, "the leg off: lost %u, crawling %d at %.0f (200)", T.u[1], T.ok[1], T.f[3]);
    CHECK(fabsf(T.f[4] - 930.0f) < 0.5f, "health %.1f (1000 - 70)", T.f[4]);
}

static void step(Editor* ed, double dt) {
    (void)dt;
    World* w = &ed->world;
    T.frame++;
    double now = re_time_seconds();
    if (T.frame == 1) T.t0 = now;
    if (T.frame == 3) plugins_tick_stats(NULL, NULL, true);
    double el = now - T.t0;
    if (T.done || T.frame < 3) return;
    switch (T.mode) {
    case H_SURVIVAL: survival_step(w, el); break;
    case H_SAVEROOM: saveroom_step(w, el); break;
    case H_ARCADE: arcade_step(w, el); break;
    case H_COOP: coop_step(w, el); break;
    case H_WEAKSPOTS: weak_step(w, el); break;
    default: break;
    }
    if (T.done) plugins_tick_stats(&T.ms, &T.frames, false);
}

bool horror5_test_setup(Editor* ed, const char* mode) {
    memset(&T, 0, sizeof T);
    for (int i = 1; i <= H_WEAKSPOTS; i++)
        if (!strcmp(mode, k_mode[i])) T.mode = i;
    if (!T.mode) {
        printf("[RealEngine] FAIL: horror5_test: no such mode %s\n", mode);
        return false;
    }
    world_base(ed);
    World* w = &ed->world;
    bool ok = T.mode == H_SURVIVAL ? survival_setup(w) : T.mode == H_SAVEROOM ? saveroom_setup(w) : T.mode == H_ARCADE ? arcade_setup(w) : T.mode == H_COOP ? coop_setup(w) : weak_setup(w);
    if (!ok || T.fail) return false;
    ed->test_step = step;
    editor_play(ed, 0.0);
    return true;
}

bool horror5_test_check(Editor* ed) {
    (void)ed;
    CHECK(T.done, "the test's time was not reached");
    if (!T.fail) switch (T.mode) {
        case H_SURVIVAL: survival_check(); break;
        case H_SAVEROOM: saveroom_check(); break;
        case H_ARCADE: arcade_check(); break;
        case H_COOP: coop_check(); break;
        case H_WEAKSPOTS: weak_check(); break;
        default: break;
        }
    double per = T.frames ? T.ms / T.frames : 0.0;
    printf("[RealEngine] horror5_test %s: the plugins' ticks %.4f ms a frame (%u frames)\n", k_mode[T.mode], per, T.frames);
    CHECK(per < 0.1, "the plugins' ticks cost %.4f ms a frame (budget 0.1)", per);
    printf("[RealEngine] horror5_test %s: %s\n", k_mode[T.mode], T.fail ? "failed" : "OK");
    return !T.fail;
}
