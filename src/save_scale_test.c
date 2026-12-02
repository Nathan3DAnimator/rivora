// (2026-11-26, N12) The save at scale (--save-scale-test, ctest save_scale with REALENGINE_PLUGINS_ENABLE=PluginV2Example):
//   1. arrays and actor references: a script's @savegame Array<int> (100 numbers), Array<string> and an Actor variable
//      saved with Save Game to Slot, changed, read back the same (the actor found again by its Saveable key);
//   2. a plugin's chunk: PluginV2Example's EXV2 goes with the save and comes back;
//   3. deltas: a 4 MB field with 1% of it changed saved as its delta, applied over the base: the same bytes;
//   4. the scale: a progress save of 2000 Saveables (its time on the game thread, the file's size);
//   5. an older file: a Save Game to Slot of plain variables made a version 2 file (its header's version and checksum, as
//      the engine before N12 wrote it) and opened by this one.
#include <math.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include "blueprint.h"
#include "components.h"
#include "content.h"
#include "ecs.h"
#include "editor.h"
#include "platform.h"
#include "platform_files.h"
#include "plugins.h"
#include "save_progress.h"
#include "script.h"

#define SCALE 2000

static struct {
    Entity probe;
    bool fail, done_obj, saved_prog;
    char before[512], after_change[512], after[512];
    double save_ms, delta_ms, apply_ms;
    uint32_t delta_bytes, prog_bytes;
    int pulses_saved, pulses_after;
    int frames;
    Entity friend_saved, friend_changed, friend_after;
    Entity plain;
    bool v2_made, v2_info, v2_loaded;
    char plain_after[64];
} T;

#define CHECK(c, ...) do { if (!(c)) { printf("[RealEngine] FAIL: save_scale: " __VA_ARGS__); printf("\n"); T.fail = true; } } while (0)

static const char* const g_src =
    "class SaveProbe extends Actor\n"
    "    @savegame\n"
    "    var numbers: int[]\n"
    "    @savegame\n"
    "    var names: string[]\n"
    "    @savegame\n"
    "    var friend: Actor\n"
    "    @savegame\n"
    "    var score = 0\n"
    "    var summary = \"\"\n"
    "\n"
    "    event BeginPlay()\n"
    "        numbers.Add(3)\n"
    "        numbers.Add(4)\n"
    "        numbers.Add(5)\n"
    "        for i in 0..100\n"
    "            numbers.Add(i * 7)\n"
    "        names.Add(\"Ana\")\n"
    "        names.Add(\"Bia\")\n"
    "        names.Add(\"Caio\")\n"
    "        friend = self\n"
    "        score = 42\n"
    "\n"
    "    event Mutate()\n"
    "        numbers.Clear()\n"
    "        names.Clear()\n"
    "        friend = null\n"
    "        score = -1\n"
    "\n"
    "    event Summarize()\n"
    "        var sum = 0\n"
    "        for x in numbers\n"
    "            sum = sum + x\n"
    "        var who = \"none\"\n"
    "        if friend == self\n"
    "            who = \"self\"\n"
    "        summary = \"{len(numbers)} {sum} {len(names)} {names[len(names) - 1]} {who} {score}\"\n";

static void summary(World* w, char* out, size_t cap) {
    out[0] = 0;
    bp_call_event_args(w, T.probe, "Summarize", NULL, 0);
    bp_instance_var_text(w, T.probe, "summary", out, cap);
}
static Entity friend_of(World* w) {
    BpValue v;
    Entity e = 0;
    if (bp_instance_var(w, T.probe, "friend", &v)) memcpy(&e, &v.v[0], sizeof e);
    return e;
}
// (5) a slot's file made a version 2 one: its version field 2 and its checksum again (FNV-1a 64, bytes 24..31 as zeros)
static uint64_t fnv64(const uint8_t* d, size_t n, uint64_t h) {
    for (size_t i = 0; i < n; i++) h = (h ^ d[i]) * 0x100000001B3ull;
    return h;
}
static bool make_v2(const char* slot) {
    progress_wait_writes(); // (the slot's file written by the writer thread first)
    char path[1200];
    progress_slot_path(slot, path, sizeof path);
    FILE* f = re_fopen(path, "rb");
    if (!f) return false;
    static uint8_t d[1u << 20];
    size_t n = fread(d, 1, sizeof d, f);
    fclose(f);
    if (n < 256) return false;
    uint32_t v2 = 2;
    memcpy(d + 8, &v2, 4);
    uint8_t zero[8] = { 0 };
    uint64_t h = fnv64(d, 24, 0xCBF29CE484222325ull);
    h = fnv64(zero, 8, h);
    h = fnv64(d + 32, n - 32, h);
    memcpy(d + 24, &h, 8);
    f = re_fopen(path, "wb");
    if (!f) return false;
    bool ok = fwrite(d, 1, n, f) == n;
    fclose(f);
    return ok;
}
static int pulses(void) {
    RePluginValue o[2];
    plugin_fn_call_v(plugin_fn_find("Pulses Heard"), NULL, 0, o, 2);
    return (int)o[1].v[0];
}

static void step(Editor* ed, double dt) {
    (void)dt;
    World* w = &ed->world;
    T.frames++;
    if (!T.done_obj && ed->play_time > 1.2) { // 1-2: Save Game to Slot, changed, read back
        T.done_obj = true;
        summary(w, T.before, sizeof T.before);
        T.friend_saved = friend_of(w);
        T.pulses_saved = pulses();
        CHECK(progress_save_object(w, T.probe, "ScaleProbe"), "Save Game to Slot");
        bp_call_event_args(w, T.probe, "Mutate", NULL, 0);
        BpValue none;
        memset(&none, 0, sizeof none);
        bp_set_instance_var(w, T.probe, "friend", &none, 1); // (the reference cleared: the load must find the actor again)
        summary(w, T.after_change, sizeof T.after_change);
        T.friend_changed = friend_of(w);
        for (uint32_t i = 0; i < plugin_chunk_count(); i++) { // (the plugin's state zeroed: the load must bring it back)
            uint8_t zero[8] = { 0 };
            if (!strcmp(plugin_chunk_at(i)->tag, "EXV2")) plugin_chunk_at(i)->read(zero, 8, plugin_chunk_at(i)->user);
        }
        CHECK(pulses() == 0, "the plugin's state not zeroed");
        CHECK(progress_load_object(w, T.probe, "ScaleProbe"), "Load Game from Slot");
        summary(w, T.after, sizeof T.after);
        T.friend_after = friend_of(w);
        T.pulses_after = pulses();
        // 5: an older file: plain variables saved, the file made version 2, the values changed, opened by this engine
        if (T.plain) {
            CHECK(progress_save_object(w, T.plain, "PlainV2"), "Save Game to Slot (plain)");
            T.v2_made = make_v2("PlainV2");
            BpValue v;
            memset(&v, 0, sizeof v), v.v[0] = 1.0f;
            bp_set_instance_var(w, T.plain, "coins", &v, 1);
            bp_set_instance_text(w, T.plain, "label", "changed");
            SaveSlotInfo si;
            T.v2_info = progress_slot_info("PlainV2", &si) && si.version == 2;
            T.v2_loaded = progress_load_object(w, T.plain, "PlainV2");
            char coins[32] = "", label[32] = "";
            bp_instance_var_text(w, T.plain, "coins", coins, sizeof coins);
            bp_instance_var_text(w, T.plain, "label", label, sizeof label);
            snprintf(T.plain_after, sizeof T.plain_after, "%s %s", coins, label);
        }
        // 4: the progress save of the 2000 Saveables (the file written on the next frame, with its picture)
        double t0 = re_time_seconds();
        CHECK(progress_save(w, "ScaleTest", "Scale", 0), "Save Progress");
        T.save_ms = (re_time_seconds() - t0) * 1000.0;
        T.saved_prog = true;
    }
}

bool save_scale_test_setup(Editor* ed) {
    memset(&T, 0, sizeof T);
    char dir[1200];
    snprintf(dir, sizeof dir, "%s/SaveScaleTest", content_root());
    re_remove_tree(dir), re_make_dirs(dir);
    snprintf(dir, sizeof dir, "%s/SaveScaleTest/SaveProbe.real", content_root());
    FILE* f = re_fopen(dir, "wb");
    if (f) fputs(g_src, f), fclose(f);
    ScriptFile* sf = script_load("/Content/SaveScaleTest/SaveProbe.real");
    CHECK(sf && sf->ok && sf->cls, "the probe's script didn't compile");
    for (uint32_t i = 0; sf && !sf->ok && i < sf->ndiags; i++) printf("[RealEngine]   (%d:%d) %s\n", sf->diags[i].line, sf->diags[i].col, sf->diags[i].text);
    if (T.fail) return false;
    snprintf(dir, sizeof dir, "%s/SaveScaleTest/PlainProbe.real", content_root()); // (5) plain variables only: the version 2 format
    f = re_fopen(dir, "wb");
    if (f) fputs("class PlainProbe extends Actor\n    @savegame\n    var coins = 7\n    @savegame\n    var label = \"Gold\"\n", f), fclose(f);
    ScriptFile* pf = script_load("/Content/SaveScaleTest/PlainProbe.real");
    CHECK(pf && pf->ok && pf->cls, "the plain probe's script didn't compile");
    // 3. deltas: 4 MB, 1% of it changed in 400 places
    uint32_t n = 4u << 20;
    uint8_t *base = malloc(n), *cur = malloc(n), *back = malloc(n), *dl = malloc(n);
    if (base && cur && back && dl) {
        for (uint32_t i = 0; i < n; i++) base[i] = (uint8_t)(i * 2654435761u >> 24);
        memcpy(cur, base, n);
        for (int k = 0; k < 400; k++) memset(cur + (size_t)k * (n / 400) + 1000, 0x5A, n / 100 / 400);
        double t0 = re_time_seconds();
        T.delta_bytes = progress_delta_write(base, cur, n, dl, n);
        T.delta_ms = (re_time_seconds() - t0) * 1000.0;
        memcpy(back, base, n);
        t0 = re_time_seconds();
        bool ok = progress_delta_apply(back, n, dl, T.delta_bytes);
        T.apply_ms = (re_time_seconds() - t0) * 1000.0;
        CHECK(ok && !memcmp(back, cur, n), "the delta applied over the base isn't the changed field");
        CHECK(T.delta_bytes > 0 && T.delta_bytes < n / 20, "the delta is %u bytes of %u (5%% at most)", T.delta_bytes, n);
    }
    free(base), free(cur), free(back), free(dl);
    // the level: the probe (Saveable, the script) and 2000 Saveable crates
    World* w = &ed->world;
    ecs_shutdown(w);
    ecs_init(w);
    ed->selected = ENTITY_NONE;
    T.probe = ecs_create(w, COMP_BIT(COMP_NAME) | COMP_BIT(COMP_TRANSFORM) | COMP_BIT(COMP_BLUEPRINT) | COMP_BIT(COMP_SAVEABLE));
    snprintf(((CName*)ecs_get(w, T.probe, COMP_NAME))->text, RE_NAME_MAX, "Probe");
    CTransform* pt = ecs_get(w, T.probe, COMP_TRANSFORM);
    pt->scale[0] = pt->scale[1] = pt->scale[2] = 1.0f, pt->flags = MOBILITY_MOVABLE;
    ((CBlueprint*)ecs_get(w, T.probe, COMP_BLUEPRINT))->asset_hash = sf->cls->hash;
    ((CSaveable*)ecs_get(w, T.probe, COMP_SAVEABLE))->id = progress_new_id();
    if (pf && pf->cls) {
        T.plain = ecs_create(w, COMP_BIT(COMP_NAME) | COMP_BIT(COMP_TRANSFORM) | COMP_BIT(COMP_BLUEPRINT));
        snprintf(((CName*)ecs_get(w, T.plain, COMP_NAME))->text, RE_NAME_MAX, "PlainProbe");
        CTransform* lt = ecs_get(w, T.plain, COMP_TRANSFORM);
        lt->scale[0] = lt->scale[1] = lt->scale[2] = 1.0f;
        ((CBlueprint*)ecs_get(w, T.plain, COMP_BLUEPRINT))->asset_hash = pf->cls->hash;
    }
    for (int k = 0; k < SCALE; k++) {
        Entity e = ecs_create(w, COMP_BIT(COMP_NAME) | COMP_BIT(COMP_TRANSFORM) | COMP_BIT(COMP_STATIC_MESH) | COMP_BIT(COMP_SAVEABLE));
        snprintf(((CName*)ecs_get(w, e, COMP_NAME))->text, RE_NAME_MAX, "Crate_%04d", k);
        CTransform* t = ecs_get(w, e, COMP_TRANSFORM);
        t->location[0] = (float)(k % 50) * 120.0f, t->location[1] = (float)(k / 50) * 120.0f + 500.0f, t->location[2] = 50.0f;
        t->scale[0] = t->scale[1] = t->scale[2] = 0.5f, t->flags = MOBILITY_MOVABLE;
        ((CStaticMesh*)ecs_get(w, e, COMP_STATIC_MESH))->mesh = SHAPE_CUBE;
        ((CSaveable*)ecs_get(w, e, COMP_SAVEABLE))->id = progress_new_id();
    }
    ed->test_step = step;
    editor_play(ed, 0.0);
    return true;
}

bool save_scale_test_check(Editor* ed) {
    (void)ed;
    SaveSlotInfo si;
    if (progress_slot_info("ScaleTest", &si)) T.prog_bytes = si.bytes;
    printf("[RealEngine] save_scale: the probe \"%s\", changed \"%s\", read back \"%s\"; the plugin's pulses saved %d, read back %d\n", T.before, T.after_change,
           T.after, T.pulses_saved, T.pulses_after);
    printf("[RealEngine] save_scale: a 4 MB field with 1%% changed: its delta %u bytes in %.3f ms, applied in %.3f ms\n", T.delta_bytes, T.delta_ms, T.apply_ms);
    printf("[RealEngine] save_scale: Save Progress of %d Saveables: %.3f ms on the game thread, %u KB\n", SCALE + 1, T.save_ms, T.prog_bytes / 1024);
    CHECK(T.done_obj, "the save never ran");
    CHECK(T.before[0] && !strcmp(T.before, T.after), "the arrays and the actor reference after the load (\"%s\" != \"%s\")", T.after, T.before);
    CHECK(strcmp(T.before, T.after_change), "Mutate changed nothing");
    CHECK(strstr(T.before, "103 ") == T.before, "the array saved doesn't hold its 103 numbers (\"%s\")", T.before);
    CHECK(T.friend_saved == T.probe && T.friend_changed == 0 && T.friend_after == T.probe, "the actor reference (saved %u, changed %u, read back %u; the probe %u)",
          T.friend_saved, T.friend_changed, T.friend_after, T.probe);
    CHECK(T.pulses_after == T.pulses_saved, "the plugin's chunk (pulses %d after, %d saved)", T.pulses_after, T.pulses_saved);
    CHECK(T.saved_prog && T.prog_bytes > 0, "the progress save's file");
    printf("[RealEngine] save_scale: a version 2 file (made %d, read as version 2 %d): opened %d, the values \"%s\"\n", T.v2_made, T.v2_info, T.v2_loaded,
           T.plain_after);
    CHECK(T.v2_made && T.v2_info && T.v2_loaded && !strcmp(T.plain_after, "7 Gold"), "the version 2 save opened by version 3 (\"%s\")", T.plain_after);
    CHECK(T.save_ms < 20.0, "Save Progress of %d Saveables took %.2f ms (20 at most)", SCALE + 1, T.save_ms);
    printf("[RealEngine] save_scale: %s\n", T.fail ? "failed" : "save at scale OK");
    editor_stop(ed, 0.0);
    return !T.fail;
}
