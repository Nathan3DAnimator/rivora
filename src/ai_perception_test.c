// (2026-11-26, Q24.4) --perception-test [N] (ctest perception, perception_scale; notas-dev/ia.md "Percepção completa"):
//   N = 0 (the behavior): an AI (team 1, a Blueprint with Event On Target Perception Updated / Forgotten counting into
//   variables) facing +x, Max Age 1 s for every sense; around it a Crate (a Stimuli Source with no team: neutral), a
//   Friend (team 1), an Enemy (team 2) in its cone and a Hidden source behind it. At 0.6 s it must see the Crate, the
//   Friend and the Enemy and not Hidden, its target the Enemy (a friend or a neutral never); at 1.0 s the Crate leaves:
//   sight lost, forgotten about 1 s later; at 1.2 s Hidden makes a noise (heard), at 1.4 s hits it (damage), both
//   forgotten about 1 s later; the Blueprint got the events.
//   N > 0 (the cost): N agents of two teams and 50 Stimuli Sources on a field: the looks' ms a frame (ai_stats).
#include "ai_perception_test.h"

#include <math.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include "ai.h"
#include "bp_internal.h"
#include "components.h"
#include "content.h"
#include "ecs.h"
#include "editor.h"
#include "gameplay_tags.h"
#include "platform.h"
#include "platform_files.h"

static struct {
    bool on, fail;
    int n;
    float t;
    Entity agent, crate, friend_, enemy, hidden;
    bool at06, moved, noised, hit;
    float lost_at, crate_forgot, hidden_forgot; // s (< 0: not yet)
    bool saw[4];          // at 0.6 s: crate, friend, enemy, hidden
    Entity target06;
    double sense_ms, ai_ms;
    uint32_t frames, perceived_max;
} T;

static int pin(BpGraph* g, uint32_t id, int out, const char* name) {
    BpNode* n = bp_node(g, id);
    for (int i = 0; n && i < n->npins; i++)
        if (n->pins[i].out == out && !strcmp(n->pins[i].name, name)) return i;
    printf("[RealEngine] FAIL: perception: node %u has no %s pin \"%s\"\n", id, out ? "output" : "input", name);
    T.fail = true;
    return 0;
}
static void link(BpGraph* g, uint32_t a, const char* ap, uint32_t b, const char* bpn) {
    if (!bp_link(g, a, (uint8_t)pin(g, a, 1, ap), b, (uint8_t)pin(g, b, 0, bpn))) printf("[RealEngine] FAIL: perception: link %s -> %s\n", ap, bpn), T.fail = true;
}
static uint32_t node(BpAsset* a, BpGraph* g, uint16_t kind, float x, const char* text) {
    BpNode* n = bp_add_node(a, g, kind, fmodf(x, 6.0f) * 300.0f, floorf(x / 6.0f) * 190.0f, text, NULL);
    if (!n) T.fail = true;
    return n ? n->id : 0;
}
static void var(BpAsset* a, const char* name, uint8_t type) {
    BpVar* v = &a->vars[a->nvars++];
    memset(v, 0, sizeof *v);
    snprintf(v->name, BP_NAME, "%s", name);
    v->type = type;
}
static void count_on(BpAsset* a, BpGraph* g, uint32_t ev, float x, const char* name) { // name += 1 on ev
    uint32_t get = node(a, g, BPK_VAR_GET, x, name), add = node(a, g, BPK_IADD, x + 1, NULL), set = node(a, g, BPK_VAR_SET, x + 2, name);
    link(g, get, name, add, "A");
    BpNode* an = bp_node(g, add);
    if (an) an->pins[pin(g, add, 0, "B")].lit = (BpValue){ { 1, 0, 0, 0 } };
    link(g, add, "", set, name), link(g, ev, "", set, "");
}
static BpAsset* make_agent_class(void) {
    char dir[1024];
    snprintf(dir, sizeof dir, "%s/PerceptionTest", content_root());
    re_remove_tree(dir);
    re_make_dirs(dir);
    BpAsset* a = bp_create(BPA_CLASS, "/Content/PerceptionTest", "BP_PercAgent", "Actor");
    if (!a) return NULL;
    var(a, "Updates", BPT_INT), var(a, "Forgets", BPT_INT);
    BpGraph* g = &a->graphs[0];
    while (g->nnodes) bp_remove_node(g, g->nodes[0].id);
    uint32_t up = node(a, g, BPK_EVENT_AI_PERCEPTION_UPDATED, 0, NULL), fo = node(a, g, BPK_EVENT_AI_PERCEPTION_FORGOTTEN, 6, NULL);
    count_on(a, g, up, 1, "Updates");
    count_on(a, g, fo, 7, "Forgets");
    if (T.fail || !bp_save(a) || !bp_compile(a)) {
        printf("[RealEngine] FAIL: perception: BP_PercAgent didn't compile: %s\n", a->error);
        return NULL;
    }
    return a;
}
static Entity actor(World* w, const char* name, float x, float y, float yaw, uint32_t team, bool ai) {
    Entity e = ecs_create(w, COMP_BIT(COMP_NAME) | COMP_BIT(COMP_TRANSFORM) | COMP_BIT(COMP_STATIC_MESH) | (ai ? COMP_BIT(COMP_AI_AGENT) : 0));
    if (!e) return e;
    snprintf(((CName*)ecs_get(w, e, COMP_NAME))->text, RE_NAME_MAX, "%s", name);
    CTransform* t = ecs_get(w, e, COMP_TRANSFORM);
    t->location[0] = x, t->location[1] = y, t->location[2] = 90.0f, t->rotation[1] = yaw;
    t->scale[0] = t->scale[1] = t->scale[2] = 0.5f, t->flags = MOBILITY_MOVABLE;
    ((CStaticMesh*)ecs_get(w, e, COMP_STATIC_MESH))->mesh = SHAPE_CUBE;
    if (ai) {
        CAIAgent* c = ecs_get(w, e, COMP_AI_AGENT);
        ecs_component_defaults(COMP_AI_AGENT, c);
        c->mode = AI_MODE_NONE, c->team = team, c->share_radius = 0.0f, c->reaction = 0.0f;
    }
    return e;
}

bool ai_perception_test_setup(Editor* ed, int n) {
    memset(&T, 0, sizeof T);
    T.n = n, T.lost_at = T.crate_forgot = T.hidden_forgot = -1.0f;
    ecs_shutdown(&ed->world);
    ecs_init(&ed->world);
    ed->selected = ENTITY_NONE;
    World* w = &ed->world;
    Entity fl = ecs_create(w, COMP_BIT(COMP_TRANSFORM) | COMP_BIT(COMP_STATIC_MESH));
    CTransform* ft = ecs_get(w, fl, COMP_TRANSFORM);
    ft->scale[0] = ft->scale[1] = 80.0f, ft->scale[2] = 1.0f, ft->flags = MOBILITY_STATIC;
    ((CStaticMesh*)ecs_get(w, fl, COMP_STATIC_MESH))->mesh = SHAPE_PLANE;
    Entity sun = ecs_create(w, COMP_BIT(COMP_TRANSFORM) | COMP_BIT(COMP_LIGHT));
    ((CTransform*)ecs_get(w, sun, COMP_TRANSFORM))->rotation[0] = -50.0f;
    ((CLight*)ecs_get(w, sun, COMP_LIGHT))->type = LIGHT_DIRECTIONAL;
    if (n > 0) { // the cost: n agents of two teams in a grid, 50 sources among them
        int side = (int)ceilf(sqrtf((float)n));
        for (int i = 0; i < n; i++) {
            char nm[32];
            snprintf(nm, sizeof nm, "Agent%d", i);
            Entity e = actor(w, nm, (float)(i % side) * 300.0f, (float)(i / side) * 300.0f, (float)(i * 37 % 360), 1u + (uint32_t)(i & 1), true);
            CAIAgent* c = e ? ecs_get(w, e, COMP_AI_AGENT) : NULL;
            if (c) c->sight_radius = 2500.0f, c->detect = AI_DETECT_ENEMIES | AI_DETECT_NEUTRALS | AI_DETECT_FRIENDLIES;
        }
        for (int i = 0; i < 50; i++) {
            char nm[32];
            snprintf(nm, sizeof nm, "Source%d", i);
            Entity e = actor(w, nm, 150.0f + (float)(i % 7) * 400.0f, 150.0f + (float)(i / 7) * 400.0f, 0.0f, 0, false);
            if (e) gt_add(w, e, AI_STIMULI_SIGHT);
        }
    } else {
        BpAsset* cls = make_agent_class();
        if (!cls) return false;
        T.agent = bp_spawn(w, cls, (float[3]){ 0, 0, 90 }, (float[3]){ 0, 0, 0 });
        if (!T.agent || !ecs_add(w, T.agent, COMP_AI_AGENT)) {
            printf("[RealEngine] FAIL: perception: the agent\n");
            return false;
        }
        CAIAgent* c = ecs_get(w, T.agent, COMP_AI_AGENT);
        ecs_component_defaults(COMP_AI_AGENT, c);
        c->mode = AI_MODE_NONE, c->team = 1, c->sight_radius = 2000.0f, c->sight_angle = 120.0f, c->reaction = 0.0f, c->share_radius = 0.0f;
        c->lose_sight_time = 1.0f, c->max_age[AI_SENSE_HEARING] = 1.0f, c->max_age[AI_SENSE_DAMAGE] = 1.0f;
        c->detect = AI_DETECT_ENEMIES | AI_DETECT_NEUTRALS | AI_DETECT_FRIENDLIES;
        T.crate = actor(w, "Crate", 800.0f, 0.0f, 0.0f, 0, false);
        T.friend_ = actor(w, "Friend", 600.0f, 250.0f, 180.0f, 1, true);
        T.enemy = actor(w, "Enemy", 1000.0f, -250.0f, 180.0f, 2, true);
        T.hidden = actor(w, "Hidden", -800.0f, 0.0f, 0.0f, 0, false);
        gt_add(w, T.crate, AI_STIMULI_SIGHT), gt_add(w, T.hidden, AI_STIMULI_SIGHT);
        // the others see nothing (their own events would not matter, but keep the count readable)
        ((CAIAgent*)ecs_get(w, T.friend_, COMP_AI_AGENT))->sight_radius = 1.0f;
        ((CAIAgent*)ecs_get(w, T.enemy, COMP_AI_AGENT))->sight_radius = 1.0f;
    }
    ed->cam.pos[0] = 0.0f, ed->cam.pos[1] = -1800.0f, ed->cam.pos[2] = 1400.0f;
    ed->cam.yaw = 90.0f, ed->cam.pitch = -40.0f;
    editor_play(ed, 0.0);
    T.on = true;
    return true;
}

static bool perceives(World* w, Entity e, int sense) {
    AiPerceived p[AI_MAX_PERCEIVED];
    uint32_t n = ai_perceived(w, T.agent, sense, p, AI_MAX_PERCEIVED);
    for (uint32_t i = 0; i < n; i++)
        if (p[i].actor == e) return true;
    return false;
}

void ai_perception_test_tick(Editor* ed, float dt) {
    if (!T.on || !ed->playing) return;
    World* w = &ed->world;
    T.t += dt;
    T.sense_ms += ai_stats()->sense_ms, T.ai_ms += ai_stats()->ms, T.frames++;
    if (ai_stats()->perceived > T.perceived_max) T.perceived_max = ai_stats()->perceived;
    if (T.n > 0) return;
    if (!T.at06 && T.t >= 0.6f) {
        T.at06 = true;
        Entity seen[4] = { T.crate, T.friend_, T.enemy, T.hidden };
        for (int k = 0; k < 4; k++) T.saw[k] = perceives(w, seen[k], AI_SENSE_SIGHT);
        float v[4] = { 0 };
        if (ai_bb_get(w, T.agent, "TargetActor", v)) memcpy(&T.target06, &v[0], 4);
    }
    if (!T.moved && T.t >= 1.0f) { // the Crate leaves the sight radius
        T.moved = true;
        CTransform* ct = ecs_get(w, T.crate, COMP_TRANSFORM);
        if (ct) ct->location[0] = 6000.0f, ecs_touch(w, T.crate);
    }
    if (T.moved && T.lost_at < 0.0f && !perceives(w, T.crate, AI_SENSE_SIGHT)) T.lost_at = T.t;
    if (T.moved && T.crate_forgot < 0.0f && !perceives(w, T.crate, -1)) T.crate_forgot = T.t;
    if (!T.noised && T.t >= 1.2f) {
        T.noised = true;
        const CTransform* ht = ecs_get(w, T.hidden, COMP_TRANSFORM);
        ai_report_noise(w, ht->location, 1.0f, T.hidden);
    }
    if (!T.hit && T.t >= 1.4f) T.hit = true, ai_report_damage(w, T.agent, T.hidden, 5.0f);
    if (T.hit && T.t > 1.6f && T.hidden_forgot < 0.0f && !perceives(w, T.hidden, -1)) T.hidden_forgot = T.t;
}

static float ivar(World* w, Entity e, const char* name) {
    BpValue v;
    return bp_instance_var(w, e, name, &v) ? v.v[0] : -1.0f;
}

bool ai_perception_test_check(Editor* ed) {
    if (!T.on) return true;
    T.on = false;
    World* w = &ed->world;
    bool ok = !T.fail;
    double sense = T.frames ? T.sense_ms / T.frames : 0.0, all = T.frames ? T.ai_ms / T.frames : 0.0;
    if (T.n > 0) {
        printf("[RealEngine] perception: %d agents x 50 Stimuli Sources: looks %.4f ms a frame (the AI %.4f ms), %u perceived at most, %u frames\n", T.n, sense,
               all, T.perceived_max, T.frames);
        if (sense > 0.1) printf("[RealEngine] FAIL: perception: the looks take %.3f ms a frame (> 0.1)\n", sense), ok = false;
        if (T.perceived_max < (uint32_t)T.n) printf("[RealEngine] FAIL: perception: only %u perceived\n", T.perceived_max), ok = false;
        printf("[RealEngine] perception: %s\n", ok ? "ok" : "FAILED");
        return ok;
    }
    float upd = ivar(w, T.agent, "Updates"), fgt = ivar(w, T.agent, "Forgets");
    float crate_delay = T.crate_forgot >= 0.0f ? T.crate_forgot - 1.0f : -1.0f; // (its age counts from the last time it was seen: the move at 1.0 s)
    float hidden_delay = T.hidden_forgot >= 0.0f ? T.hidden_forgot - 1.4f : -1.0f;
    printf("[RealEngine] perception: at 0.6 s sees Crate %d, Friend %d, Enemy %d, Hidden %d; target %s\n", T.saw[0], T.saw[1], T.saw[2], T.saw[3],
           T.target06 == T.enemy ? "Enemy" : T.target06 == T.friend_ ? "Friend" : T.target06 == T.crate ? "Crate" : T.target06 ? "?" : "none");
    printf("[RealEngine] perception: the Crate out of sight at %.2f s (moved at 1.00), forgotten %.2f s after it left (Max Age 1); Hidden heard and hit, forgotten %.2f s after the hit\n",
           T.lost_at, crate_delay, hidden_delay);
    printf("[RealEngine] perception: the Blueprint's events: %.0f updated, %.0f forgotten (all agents: %u, %u); looks %.4f ms a frame\n", upd, fgt,
           ai_stats()->perception_updated, ai_stats()->perception_forgotten, sense);
    if (!T.saw[0] || !T.saw[1] || !T.saw[2] || T.saw[3]) printf("[RealEngine] FAIL: perception: what it sees\n"), ok = false;
    if (T.target06 != T.enemy) printf("[RealEngine] FAIL: perception: its target isn't the Enemy\n"), ok = false;
    if (T.lost_at < 1.0f || T.lost_at > 1.4f) printf("[RealEngine] FAIL: perception: sight lost at %.2f s\n", T.lost_at), ok = false;
    if (crate_delay < 0.8f || crate_delay > 1.4f) printf("[RealEngine] FAIL: perception: the Crate forgotten after %.2f s (Max Age 1)\n", crate_delay), ok = false;
    if (hidden_delay < 0.85f || hidden_delay > 1.4f) printf("[RealEngine] FAIL: perception: Hidden forgotten %.2f s after the hit\n", hidden_delay), ok = false;
    if (upd < 6.0f || fgt < 2.0f) printf("[RealEngine] FAIL: perception: the Blueprint got %.0f / %.0f events\n", upd, fgt), ok = false;
    printf("[RealEngine] perception: %s\n", ok ? "ok" : "FAILED");
    return ok;
}
