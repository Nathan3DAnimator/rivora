// (2026-11-26, Q24.7) --vlog-test (ctest vlog; notas-dev/ia.md "Visual Logger"): first the ring alone (vlog_selftest:
// it wraps, a log saved and opened again the same), then 20 agents of two teams Play with a tree that waits, picks a
// place near and walks there. The first second nothing is recorded (no entry, no time spent); then 2 s recorded: one
// entry per decision (each task the trees start = the AI's count of decisions in that time), the logging's time a frame
// under 0.05 ms; the log saved and opened again holds the same entries; the Gameplay Debugger's text names the agent's tree.
#include "ai_vlog_test.h"

#include <math.h>
#include <stdio.h>
#include <string.h>

#include "ai.h"
#include "ai_vlog.h"
#include "components.h"
#include "content.h"
#include "ecs.h"
#include "editor.h"
#include "platform.h"
#include "platform_files.h"

static struct {
    bool on, rec, stopped;
    float t;
    Entity first;
    uint32_t dec0, dec1, frames_rec, entries_off;
    double cost_off;
    int self_fails;
} T;

static BtNode* add(BehaviorTree* t, uint8_t kind, int parent, float x, const char* key, float value) {
    BtNode* n = ai_tree_add_node(t);
    if (!n) return NULL;
    n->kind = kind, n->parent = (int16_t)parent, n->x = x, n->y = 100.0f * (float)(parent + 1), n->value = value;
    if (key) snprintf(n->key, AI_NAME, "%s", key);
    return n;
}

bool ai_vlog_test_setup(Editor* ed) {
    memset(&T, 0, sizeof T);
    T.self_fails = vlog_selftest();
    char dir[1024];
    snprintf(dir, sizeof dir, "%s/VlogTest", content_root());
    re_remove_tree(dir);
    re_make_dirs(dir);
    BehaviorTree* t = ai_tree_create("/Content/VlogTest", "BT_VlogChase");
    if (!t) return false;
    add(t, BT_SEQUENCE, 0, 0, NULL, 0); // (a decision every few tenths: wait, a random place near, walk there)
    add(t, BT_WAIT, 1, -100, NULL, 0.2f);
    add(t, BT_FIND_RANDOM, 1, 0, "Destination", 250.0f);
    add(t, BT_MOVE_TO, 1, 100, "Destination", 60.0f);
    ai_tree_save(t);
    ecs_shutdown(&ed->world);
    ecs_init(&ed->world);
    ed->selected = ENTITY_NONE;
    World* w = &ed->world;
    Entity fl = ecs_create(w, COMP_BIT(COMP_TRANSFORM) | COMP_BIT(COMP_STATIC_MESH));
    CTransform* ft = ecs_get(w, fl, COMP_TRANSFORM);
    ft->scale[0] = ft->scale[1] = 40.0f, ft->scale[2] = 1.0f, ft->flags = MOBILITY_STATIC;
    ((CStaticMesh*)ecs_get(w, fl, COMP_STATIC_MESH))->mesh = SHAPE_PLANE;
    Entity sun = ecs_create(w, COMP_BIT(COMP_TRANSFORM) | COMP_BIT(COMP_LIGHT));
    ((CTransform*)ecs_get(w, sun, COMP_TRANSFORM))->rotation[0] = -50.0f;
    ((CLight*)ecs_get(w, sun, COMP_LIGHT))->type = LIGHT_DIRECTIONAL;
    for (int i = 0; i < 20; i++) {
        Entity e = ecs_create(w, COMP_BIT(COMP_NAME) | COMP_BIT(COMP_TRANSFORM) | COMP_BIT(COMP_STATIC_MESH) | COMP_BIT(COMP_AI_AGENT));
        snprintf(((CName*)ecs_get(w, e, COMP_NAME))->text, RE_NAME_MAX, "Vlog%d", i);
        CTransform* tt = ecs_get(w, e, COMP_TRANSFORM);
        tt->location[0] = (float)(i % 5) * 350.0f - 700.0f, tt->location[1] = (i < 10 ? -900.0f : 900.0f) + (float)(i / 5 % 2) * 200.0f, tt->location[2] = 90.0f;
        tt->rotation[1] = i < 10 ? 90.0f : -90.0f;
        tt->scale[0] = tt->scale[1] = tt->scale[2] = 0.5f, tt->flags = MOBILITY_MOVABLE;
        ((CStaticMesh*)ecs_get(w, e, COMP_STATIC_MESH))->mesh = SHAPE_CUBE;
        CAIAgent* c = ecs_get(w, e, COMP_AI_AGENT);
        ecs_component_defaults(COMP_AI_AGENT, c);
        c->mode = AI_MODE_TREE, c->asset = t->hash, c->team = i < 10 ? 1u : 2u, c->sight_radius = 2200.0f;
        if (!i) T.first = e;
    }
    ed->cam.pos[0] = 0.0f, ed->cam.pos[1] = -2600.0f, ed->cam.pos[2] = 1800.0f;
    ed->cam.yaw = 90.0f, ed->cam.pitch = -40.0f;
    vlog_set_recording(false);
    vlog_clear();
    editor_play(ed, 0.0);
    T.on = true;
    return true;
}

void ai_vlog_test_tick(Editor* ed, float dt) {
    if (!T.on || !ed->playing) return;
    T.t += dt;
    if (!T.rec && T.t >= 1.0f) { // the first second: nothing
        T.entries_off = vlog_count(), T.cost_off = vlog_cost_ms();
        vlog_set_recording(true);
        T.rec = true, T.dec0 = ai_stats()->decisions;
    }
    if (T.rec && !T.stopped) T.frames_rec++;
    if (T.rec && !T.stopped && T.t >= 3.0f) {
        T.dec1 = ai_stats()->decisions;
        vlog_set_recording(false);
        T.stopped = true;
    }
}

bool ai_vlog_test_check(Editor* ed) {
    if (!T.on) return true;
    T.on = false;
    bool ok = T.self_fails == 0;
    if (!T.stopped) T.dec1 = ai_stats()->decisions, vlog_set_recording(false), T.stopped = true;
    uint32_t n = vlog_count(), starts = 0, now_first = 0, per_cat[VLOG_CAT_COUNT] = { 0 };
    for (uint32_t i = 0; i < n; i++) {
        const VlogEntry* e = vlog_at(i);
        per_cat[e->cat % VLOG_CAT_COUNT]++;
        if (e->cat == VLOG_CAT_BT && e->kind == VLOG_TEXT && e->text[0] != ' ' && e->text[0] != '=') starts++; // ("<tree>: <task>": a task started)
        if (e->kind == VLOG_TEXT && !strncmp(e->text, "= now: ", 7) && e->frame == vlog_at(0)->frame) now_first++; // (turned on mid-Play)
    }
    double per_frame = T.frames_rec ? vlog_cost_ms() / T.frames_rec : 0.0;
    char dbg[1024];
    ai_debug_text(&ed->world, T.first, 0, dbg, sizeof dbg);
    char path[1100];
    snprintf(path, sizeof path, "%s/VlogTest/test.rvlog", content_root());
    VlogEntry first = n ? *vlog_at(0) : (VlogEntry){ 0 }, last = n ? *vlog_at(n - 1) : (VlogEntry){ 0 };
    bool saved = vlog_save(path, &ed->world), opened = saved && vlog_load(path);
    bool same = opened && vlog_count() == n && n && !memcmp(vlog_at(0), &first, sizeof first) && !memcmp(vlog_at(n - 1), &last, sizeof last);
    printf("[RealEngine] vlog: off: %u entries, %.4f ms; recorded %u frames: %u entries (tree %u, brain %u, perception %u, movement %u)\n", T.entries_off,
           T.cost_off, T.frames_rec, n, per_cat[0], per_cat[1], per_cat[2], per_cat[3]);
    printf("[RealEngine] vlog: %u tasks started in the log, %u decisions counted by the AI; logging %.4f ms a frame (20 agents); saved and opened: %s\n",
           starts, T.dec1 - T.dec0, per_frame, same ? "the same" : "DIFFERENT");
    printf("[RealEngine] vlog: Gameplay Debugger: %.*s\n", (int)strcspn(dbg, "\n"), dbg);
    if (T.entries_off || T.cost_off > 0.0) printf("[RealEngine] FAIL: vlog: something recorded while off\n"), ok = false;
    if (!n || starts != T.dec1 - T.dec0 || starts < 40) printf("[RealEngine] FAIL: vlog: %u entries for %u decisions\n", starts, T.dec1 - T.dec0), ok = false;
    if (per_frame >= 0.05) printf("[RealEngine] FAIL: vlog: %.4f ms a frame\n", per_frame), ok = false;
    if (!same) printf("[RealEngine] FAIL: vlog: the saved log\n"), ok = false;
    if (!strstr(dbg, "BT_VlogChase")) printf("[RealEngine] FAIL: vlog: the Gameplay Debugger's tree text\n"), ok = false;
    // (Lead, 2026-11-26) turned on 1 s into the Play: every agent's state in its first frame (it used to start only at the next Play)
    printf("[RealEngine] vlog: turned on in the Play: %u of 20 agents logged in its first frame\n", now_first);
    if (now_first != 20) printf("[RealEngine] FAIL: vlog: turned on mid-Play, %u agents in its first frame (20)\n", now_first), ok = false;
    vlog_clear();
    printf("[RealEngine] vlog: %s\n", ok ? "ok" : "FAILED");
    return ok;
}
