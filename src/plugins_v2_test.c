// (2026-11-26, N1) The plugin API v2 (--plugins-v2-test, ctest plugins_v2 with REALENGINE_PLUGINS_ENABLE=PluginV2Example):
//   1. the example plugin loaded with the API v2 (an engine v1 plugin, ExamplePlugin, still loads in the test plugins);
//   2. string and actor pins: Greet("Ana") from C and from a Real script, Actor Label(self), Distance Between;
//   3. its Content: /Content/Plugins/PluginV2Example/Notes.txt read through the Content folder;
//   4. its component: Example Spinner on an actor, a field changed, the level saved and opened again with it; while
//      playing the plugin's tick turns it (Turned grows by Speed a second);
//   5. its event: On Example Pulse heard by a Blueprint on the spinner (it calls the plugin's Note Pulse);
//   6. its save chunk: written, the state changed, read back;
//   7. the cost: a string node's call, and the plugin's tick with 500 spinners.
#include <math.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include "blueprint.h"
#include "bp_internal.h"
#include "components.h"
#include "content.h"
#include "ecs.h"
#include "editor.h"
#include "level.h"
#include "platform.h"
#include "platform_files.h"
#include "plugins.h"
#include "script.h"

static struct {
    Entity spinner, other;
    bool fail;
    double call_us, tick_ms;
    float turned0;
} T;

#define CHECK(c, ...) do { if (!(c)) { printf("[RealEngine] FAIL: plugins_v2: " __VA_ARGS__); printf("\n"); T.fail = true; } } while (0)

static const char* const g_src =
    "class V2User extends Actor\n"
    "    var greeting = \"\"\n"
    "    var label = \"\"\n"
    "\n"
    "    event BeginPlay()\n"
    "        greeting = Greet(\"Ana\")\n"
    "        label = ActorLabel(self)\n";

static int pin(BpGraph* g, uint32_t id, int out, const char* name) {
    BpNode* n = bp_node(g, id);
    for (int i = 0; n && i < n->npins; i++)
        if (n->pins[i].out == out && !strcmp(n->pins[i].name, name)) return i;
    CHECK(0, "node %u has no pin %s", id, name);
    return 0;
}

static Entity cube(World* w, const char* name, float x) {
    Entity e = ecs_create(w, COMP_BIT(COMP_NAME) | COMP_BIT(COMP_TRANSFORM) | COMP_BIT(COMP_STATIC_MESH));
    snprintf(((CName*)ecs_get(w, e, COMP_NAME))->text, RE_NAME_MAX, "%s", name);
    CTransform* t = ecs_get(w, e, COMP_TRANSFORM);
    t->location[0] = x, t->location[2] = 50.0f, t->scale[0] = t->scale[1] = t->scale[2] = 1.0f, t->flags = MOBILITY_MOVABLE;
    ((CStaticMesh*)ecs_get(w, e, COMP_STATIC_MESH))->mesh = SHAPE_CUBE;
    return e;
}
static CBpOverride* field(World* w, Entity actor, const char* comp, const char* name) {
    int ci = plugin_comp_find(comp);
    uint32_t e = plugin_comp_of(w, actor, ci);
    CBlueprint* b = e ? ecs_get(w, e, COMP_BLUEPRINT) : NULL;
    int fi = plugin_comp_field(plugin_comp_at((uint32_t)ci), name);
    return b && fi >= 0 ? &b->ov[fi] : NULL;
}

bool plugins_v2_test_setup(Editor* ed) {
    memset(&T, 0, sizeof T);
    const PluginInfo* p = NULL;
    for (uint32_t i = 0; i < plugin_count(); i++)
        if (!strcmp(plugin_at(i)->name, "PluginV2Example")) p = plugin_at(i);
    CHECK(p && p->loaded, "PluginV2Example not loaded (%s)", p ? p->error : "not found");
    if (T.fail) return false;
    // 2. string and actor pins from C
    int gi = plugin_fn_find("Greet");
    RePluginValue in[2], out[2];
    memset(in, 0, sizeof in);
    const char* ana = "Ana";
    memcpy(in[0].v, &ana, sizeof ana);
    bool ok = plugin_fn_call_v(gi, in, 1, out, 1);
    CHECK(ok && !strcmp(re_value_string(&out[0]), "Hello, Ana!"), "Greet(Ana) = \"%s\"", ok ? re_value_string(&out[0]) : "(no call)");
    double t0 = re_time_seconds();
    for (int k = 0; k < 100000; k++) plugin_fn_call_v(gi, in, 1, out, 1);
    T.call_us = (re_time_seconds() - t0) * 1e6 / 100000.0;
    // 3. its Content through the Content folder
    char path[1200];
    snprintf(path, sizeof path, "%s/Plugins/PluginV2Example/Notes.txt", content_root());
    FILE* f = re_fopen(path, "rb");
    CHECK(f != NULL, "its Content isn't at /Content/Plugins/PluginV2Example (%s)", path);
    if (f) fclose(f);
    CHECK(!strcmp(plugin_content_vpath("PluginV2Example"), "/Content/Plugins/PluginV2Example"), "content path \"%s\"", plugin_content_vpath("PluginV2Example"));
    // 4. the component on an actor, a field changed, the level saved and opened again
    World* w = &ed->world;
    ecs_shutdown(w);
    ecs_init(w);
    ed->selected = ENTITY_NONE;
    T.spinner = cube(w, "Spinner", 0.0f), T.other = cube(w, "Other", 300.0f);
    int ci = plugin_comp_find("Example Spinner");
    CHECK(ci >= 0 && plugin_comp_add(w, T.spinner, ci), "Example Spinner not added");
    CBpOverride* sp = field(w, T.spinner, "Example Spinner", "Speed");
    CBpOverride* tg = field(w, T.spinner, "Example Spinner", "Target");
    CHECK(sp && sp->v[0] == 90.0f, "Speed's default");
    if (sp) sp->v[0] = 180.0f;
    if (tg) memcpy(&tg->v[0], &T.other, sizeof T.other);
    char lvl[1200];
    snprintf(lvl, sizeof lvl, "%s/PluginV2Test", content_root());
    re_remove_tree(lvl), re_make_dirs(lvl);
    snprintf(lvl, sizeof lvl, "%s/PluginV2Test/V2.rlevel", content_root());
    size_t bytes = 0;
    LevelCamera cam;
    memset(&cam, 0, sizeof cam);
    CHECK(level_save(w, &cam, lvl, &bytes), "level_save");
    ecs_shutdown(w), ecs_init(w);
    CHECK(level_load(w, lvl, &cam), "level_load");
    T.spinner = T.other = 0;
    for (uint32_t ai = 0; ai < w->archetype_count; ai++) { // (the actors by name again)
        const EcsArchetype* a = &w->archetypes[ai];
        if (!(a->mask & COMP_BIT(COMP_NAME)) || (a->mask & COMP_BIT(COMP_ATTACH))) continue;
        const CName* nm = ecs_arch_column(a, COMP_NAME);
        for (uint32_t i = 0; i < a->count; i++) {
            if (!strcmp(nm[i].text, "Spinner")) T.spinner = ecs_arch_entities(a)[i];
            if (!strcmp(nm[i].text, "Other")) T.other = ecs_arch_entities(a)[i];
        }
    }
    sp = field(w, T.spinner, "Example Spinner", "Speed");
    CBpOverride* lb = field(w, T.spinner, "Example Spinner", "Label");
    tg = field(w, T.spinner, "Example Spinner", "Target");
    Entity tge = 0;
    if (tg) memcpy(&tge, &tg->v[0], sizeof tge);
    CHECK(sp && sp->v[0] == 180.0f && lb && !strcmp(lb->text, "Spinner") && tge == T.other, "the component after the level's save and load (Speed %.0f, Label %s, Target %s)",
          sp ? sp->v[0] : -1.0f, lb ? lb->text : "-", tge == T.other ? "kept" : "lost");
    // Ctrl+D as the window does it: the actor picked as an Outliner row picks it (SEL_REPLACE), then the shortcut's and
    // Edit > Duplicate's own function; the copy has the component with the same fields
    editor_select(ed, T.spinner, SEL_REPLACE);
    editor_duplicate_selected(ed, 0.0);
    Entity dup = ed->nsel == 1 && ed->sel[0] != T.spinner ? ed->sel[0] : ENTITY_NONE;
    CBpOverride* dsp = dup ? field(w, dup, "Example Spinner", "Speed") : NULL;
    CHECK(dup && dsp && dsp->v[0] == 180.0f, "Ctrl+D: the copy's Example Spinner (Speed %.0f)", dsp ? dsp->v[0] : -1.0f);
    // a plugin component's entity is never selected (it is a part of its actor)
    uint32_t pc_e = plugin_comp_of(w, T.spinner, ci);
    editor_select_none(ed);
    editor_select(ed, pc_e, SEL_ADD);
    CHECK(pc_e && ed->nsel == 0, "the component's entity was selected (%u selected)", ed->nsel);
    // Ctrl+C / Ctrl+V: the pasted actor has the component with the same fields
    editor_select_none(ed);
    editor_select(ed, T.spinner, SEL_ADD);
    editor_copy_selected(ed, 0.0);
    editor_paste(ed, 0.0);
    Entity pasted = ed->nsel ? ed->sel[0] : ENTITY_NONE;
    CBpOverride* psp = pasted && pasted != T.spinner ? field(w, pasted, "Example Spinner", "Speed") : NULL;
    CHECK(psp && psp->v[0] == 180.0f, "Ctrl+C / Ctrl+V: the pasted actor's Example Spinner (Speed %.0f)", psp ? psp->v[0] : -1.0f);
    editor_select_none(ed);
    // Undo / Redo: a component added to an actor, then a field changed
    editor_undo_push(ed);
    CHECK(plugin_comp_add(w, T.other, ci) != 0, "the component on Other");
    editor_undo(ed, 0.0);
    bool undone = !plugin_comp_of(w, T.other, ci);
    editor_redo(ed, 0.0);
    bool redone = plugin_comp_of(w, T.other, ci) != 0;
    sp = field(w, T.spinner, "Example Spinner", "Speed");
    editor_undo_push(ed);
    if (sp) sp->v[0] = 360.0f;
    editor_undo(ed, 0.0);
    sp = field(w, T.spinner, "Example Spinner", "Speed");
    bool field_undone = sp && sp->v[0] == 180.0f;
    CHECK(undone && redone && field_undone, "Undo / Redo of a plugin component (added: undone %d, redone %d; a field: undone %d)", undone, redone, field_undone);
    if (redone) ecs_destroy(w, plugin_comp_of(w, T.other, ci)); // (Other without it, as before)
    printf("[RealEngine] plugins_v2: Ctrl+D copied the component (Speed %.0f), Ctrl+C / Ctrl+V too (Speed %.0f); Undo / Redo: added %s / %s, a field %s\n",
           dsp ? dsp->v[0] : -1.0f, psp ? psp->v[0] : -1.0f,
           undone ? "undone" : "KEPT", redone ? "redone" : "LOST", field_undone ? "undone" : "KEPT");
    // the script with string and actor pins, and a Blueprint that hears the plugin's event, both on the spinner
    char dir[1200];
    snprintf(dir, sizeof dir, "%s/PluginV2Test/V2User.real", content_root());
    f = re_fopen(dir, "wb");
    if (f) fputs(g_src, f), fclose(f);
    ScriptFile* sf = script_load("/Content/PluginV2Test/V2User.real");
    CHECK(sf && sf->ok && sf->cls, "the script calling Greet / ActorLabel didn't compile");
    for (uint32_t i = 0; sf && !sf->ok && i < sf->ndiags; i++) printf("[RealEngine]   (%d:%d) %s\n", sf->diags[i].line, sf->diags[i].col, sf->diags[i].text);
    BpAsset* bp = bp_create(BPA_CLASS, "/Content/PluginV2Test", "BP_PulseListener", "Actor");
    if (bp) {
        BpGraph* g = &bp->graphs[0];
        while (g->nnodes) bp_remove_node(g, g->nodes[0].id);
        BpNode* ev = bp_add_node(bp, g, BPK_EVENT_PLUGIN, 0, 0, "On Example Pulse", NULL);
        BpNode* np = bp_add_node(bp, g, BPK_PLUGIN_CALL, 300, 0, "Note Pulse", NULL);
        if (ev && np && !bp_link(g, ev->id, (uint8_t)pin(g, ev->id, 1, ""), np->id, (uint8_t)pin(g, np->id, 0, ""))) CHECK(0, "the event's link");
        CHECK(ev && np && bp_save(bp) && bp_compile(bp), "BP_PulseListener didn't compile: %s", bp->error);
    }
    Entity listener = cube(w, "Listener", 600.0f);
    if (bp && ecs_add(w, listener, COMP_BLUEPRINT)) ((CBlueprint*)ecs_get(w, listener, COMP_BLUEPRINT))->asset_hash = bp->hash;
    (void)listener;
    // the pulses go to each spinner's Blueprints: the listener's BP on the spinner itself
    if (bp && ecs_add(w, T.spinner, COMP_BLUEPRINT)) ((CBlueprint*)ecs_get(w, T.spinner, COMP_BLUEPRINT))->asset_hash = bp->hash;
    if (sf && sf->cls && ecs_add(w, T.other, COMP_BLUEPRINT)) ((CBlueprint*)ecs_get(w, T.other, COMP_BLUEPRINT))->asset_hash = sf->cls->hash;
    // 7. the tick's cost with 500 spinners (measured in the editor's level: playing is what turns them)
    for (int k = 0; k < 500; k++) {
        char nm[32];
        snprintf(nm, sizeof nm, "Spin_%03d", k);
        Entity e = cube(w, nm, 1000.0f + (float)(k % 25) * 150.0f);
        plugin_comp_add(w, e, ci);
    }
    ed->test_step = NULL;
    editor_play(ed, 0.0);
    return !T.fail;
}

// (--plugins-v2-reopen-test, ctest plugins_v2_reopen after plugins_v2) the editor with no project reads its Blueprints
// before the plugins: BP_PulseListener (made by plugins_v2, saved in the Content) must have kept its plugin nodes'
// pins and its link (bp_plugins_changed read it again once the plugins were in)
bool plugins_v2_reopen_check(Editor* ed) {
    (void)ed;
    BpAsset* a = bp_load("/Content/PluginV2Test/BP_PulseListener.rbp");
    const BpGraph* g = a ? &a->graphs[0] : NULL;
    int ev_pins = -1, call_pins = -1;
    for (uint32_t i = 0; g && i < g->nnodes; i++) {
        if (g->nodes[i].kind == BPK_EVENT_PLUGIN) ev_pins = g->nodes[i].npins;
        if (g->nodes[i].kind == BPK_PLUGIN_CALL) call_pins = g->nodes[i].npins;
    }
    bool ok = a && ev_pins == 3 && call_pins == 2 && g->nlinks == 1 && bp_compile(a);
    printf("[RealEngine] plugins_v2: BP_PulseListener read at the start (no project, before the plugins): event pins %d, action pins %d, %u link(s): %s\n",
           ev_pins, call_pins, g ? g->nlinks : 0, ok ? "plugin nodes reopened OK" : "FAIL");
    char dir[1200];
    snprintf(dir, sizeof dir, "%s/PluginV2Test", content_root());
    re_remove_tree(dir); // (its Blueprint uses the plugin's nodes: gone before the tests where the plugin is off)
    return ok;
}

bool plugins_v2_test_check(Editor* ed) {
    World* w = &ed->world;
    // the Outliner's count: the actors, not the plugin components' entities (nor folders, nor other components)
    uint32_t actors = 0, comps = 0;
    for (uint32_t i = 1; i < w->slot_count; i++) {
        Entity e = ecs_entity_at(w, i);
        if (e == ENTITY_NONE) continue;
        const CAttach* at = ecs_get(w, e, COMP_ATTACH);
        if (at) comps += at->kind == ATTACH_PLUGIN_COMP;
        else if (!ecs_get(w, e, COMP_OUTLINER_FOLDER)) actors++;
    }
    uint32_t shown = editor_outliner_actor_count();
    CHECK(comps > 0 && shown == actors, "the Outliner's count %u (actors %u, plugin component entities %u, alive %u)", shown, actors, comps, w->alive);
    printf("[RealEngine] plugins_v2: the Outliner shows %u actors (%u plugin component entities left out of %u)\n", shown, comps, w->alive);
    // 4. the tick turned it (Speed 180: Turned grows 180 a second)
    CBpOverride* tu = field(w, T.spinner, "Example Spinner", "Turned");
    float turned = tu ? tu->v[0] : 0.0f;
    // the tick's cost now, 501 spinners
    double t0 = re_time_seconds();
    for (int k = 0; k < 20; k++) plugins_tick(0.0f, true);
    T.tick_ms = (re_time_seconds() - t0) * 1000.0 / 20.0;
    // 5. the event heard (Pulses Heard: heard, fired)
    RePluginValue out[2];
    plugin_fn_call_v(plugin_fn_find("Pulses Heard"), NULL, 0, out, 2);
    int heard = (int)out[0].v[0], fired = (int)out[1].v[0];
    // 2. the script's string and actor pins
    char greeting[96] = "", label[96] = "";
    bp_instance_var_text(w, T.other, "greeting", greeting, sizeof greeting);
    bp_instance_var_text(w, T.other, "label", label, sizeof label);
    // 6. the save chunk: written, the state changed, read back
    const PluginChunk* ch = NULL;
    for (uint32_t i = 0; i < plugin_chunk_count(); i++)
        if (!strcmp(plugin_chunk_at(i)->tag, "EXV2")) ch = plugin_chunk_at(i);
    uint8_t buf[64];
    uint32_t n = ch ? ch->write(buf, sizeof buf, ch->user) : 0;
    uint8_t zero[8] = { 0 };
    if (ch) ch->read(zero, 8, ch->user);
    plugin_fn_call_v(plugin_fn_find("Pulses Heard"), NULL, 0, out, 2);
    int after_zero = (int)out[1].v[0];
    if (ch) ch->read(buf, n, ch->user);
    plugin_fn_call_v(plugin_fn_find("Pulses Heard"), NULL, 0, out, 2);
    int restored = (int)out[1].v[0];
    printf("[RealEngine] plugins_v2: Greet from the script \"%s\", Actor Label \"%s\"; the spinner turned %.0f deg; pulses fired %d, heard %d; the save chunk %u bytes "
           "(zeroed %d, read back %d)\n",
           greeting, label, turned, fired, heard, n, after_zero, restored);
    printf("[RealEngine] plugins_v2: a string node's call %.3f us; the plugin's tick with 501 spinners %.3f ms\n", T.call_us, T.tick_ms);
    CHECK(!strcmp(greeting, "Hello, Ana!") && !strcmp(label, "Other"), "the script's string / actor pins");
    CHECK(turned > 300.0f, "the spinner turned %.0f (the tick read and wrote its fields)", turned);
    CHECK(heard >= 3 && fired >= 3, "On Example Pulse heard %d of %d", heard, fired);
    CHECK(ch && n == 8 && after_zero == 0 && restored == fired, "the save chunk");
    CHECK(T.call_us < 1.0, "a string node's call %.3f us (1 at most)", T.call_us);
    CHECK(T.tick_ms < 0.5, "the tick with 501 spinners %.3f ms (0.5 at most)", T.tick_ms);
    char sp_path[1200];
    snprintf(sp_path, sizeof sp_path, "%s/PluginV2Test/V2User.real", content_root());
    remove(sp_path); // (the script calls the plugin's nodes: the other tests, the plugin off, compile every script)
    printf("[RealEngine] plugins_v2: %s\n", T.fail ? "failed" : "plugin API v2 OK");
    editor_stop(ed, 0.0);
    return !T.fail;
}
