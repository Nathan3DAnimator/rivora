// (2026-12-02, LINK Rivora <-> Tlender, stage R5) The link's window and the toolbar's "Connect to the Tlender" (tlink.h
// PART 2, notas-dev/link-tlender.md section 12): the state, the pairing's 6 digits, per model what is the same and what
// differs, single items or whole groups sent either way, conflicts, progress, what will not go, the dev's choices (kept in
// editor.ini). The link itself is tlink_net.c / tlink.c; here only tlink.h's public calls and the editor's side of
// TlinkHost (reload what the link wrote, unsaved edits, placing a first send). PC (Windows) only: elsewhere nothing shows.
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#define CIMGUI_DEFINE_ENUMS_AND_STRUCTS
#include <cimgui.h>
#include <GLFW/glfw3.h>

#include "anim.h"
#include "anim_editor.h"
#include "content.h"
#include "editor.h"
#include "editor_docs.h"
#include "i18n.h"
#include "material.h"
#include "platform.h"
#include "project.h"
#include "render.h"
#include "theme.h"
#include "tlink_core.h"
#include "tlink_ui.h"
#include "ui_icons.h"
#include "ui_tips.h"

#define SEL_MAX 64u    // one request (one batch) at most
#define LOG_MAX 8
#define FILTER_COUNT 6 // all, same, different, one side only, conflicts, incompatible

typedef struct RowKey {
    uint8_t model[16];
    uint64_t item_id;
    uint32_t kind;
    char name[TLINK_NAME_MAX];
    char asset[512];
} RowKey;

static struct {
    bool show, settings_open, focus, set_loaded, inited;
    Editor* ed;
    TlinkSettings set;
    char content[TLINK_PATH_MAX], project_name[64], pairs[TLINK_PATH_MAX], pairs_override[TLINK_PATH_MAX];
    int port_override_p1; // port + 1 (0: no override)
    int filter, model;
    RowKey sel[SEL_MAX];
    uint32_t nsel;
    RowKey conflict;
    bool conflict_want, conflict_up;
    TlinkResolve conflict_answer; // (the test's)
    bool conflict_answered;
    char last_message[256];
    char log[LOG_MAX][256];
    int nlog;
    char unsaved[4096]; // the editors' unsaved documents (names), read once a frame at most
    int unsaved_frame;
    char root_edit[128];
    // The window minimized (no frame drawn): what the link wrote and a first send's placing, kept for the next frame
    char (*later)[512];
    uint32_t nlater, clater;
    char later_place[TLINK_PATH_MAX];
} U;

// ---------------------------------------------------------------------------------------------------------------------
// The texts
// ---------------------------------------------------------------------------------------------------------------------
static const char* const KIND_NAME[TLINK_KIND_COUNT] = { N_("None"), N_("Mesh"), N_("UVs"), N_("Material"), N_("Texture"), N_("Skeleton"), N_("Animation") };
static const char* const KIND_GROUP[TLINK_KIND_COUNT] = { N_("None"), N_("Meshes"), N_("UV Maps"), N_("Materials"), N_("Textures"), N_("Skeletons"), N_("Animations") };
static const char* const STATE_NAME[TLINK_STATE_COUNT] = { N_("Same"), N_("Tlender is newer"), N_("Rivora is newer"), N_("Conflict"),
                                                           N_("Only in the Tlender"), N_("Only in the Rivora"), N_("Incompatible"), N_("Calculating...") };
static const char* const REASON_NAME[] = {
    "", N_("The mesh changed: send the Mesh first"), N_("Fewer than half of its bones exist on the other side"), N_("This kind is switched off in the link's settings"),
    N_("Too big for the other side"), N_("Its name cannot become a file name"), N_("Read only on the other side"), N_("Locked: always keeps the Rivora's"),
    N_("The Tlender does not take this"), N_("Superseded") };
static const char* const STAGE_NAME[TLINK_STAGE_COUNT] = { N_("Receiving"), N_("Validating"), N_("Converting"), N_("Backing up"), N_("Writing"), N_("Applied") };
static const char* const ERR_NAME[TLINK_ERR_COUNT] = {
    "", N_("Invalid message from the other side"), N_("The versions of the two programs cannot link"), N_("Pairing refused"), N_("Too many tries: wait a minute"),
    N_("Too big for the other side"), N_("Invalid name"), N_("A path would leave the model's folder"), N_("Damaged or unexpected data"), N_("The data arrived damaged"),
    N_("This kind is switched off in the link's settings"), N_("Incompatible"), N_("Both sides changed it: choose which one stays"), N_("The transfer queue is full"),
    N_("Cancelled"), N_("Disk error, or a file held by another program"), N_("Not enough memory"), N_("That item is not there"), N_("The file was closed in the Tlender"),
    N_("Timed out"), N_("Internal error") };
static const char* const RESOLVE_NAME[] = { N_("Ask Me"), N_("Keep Mine"), N_("Use the Tlender's"), N_("Keep Both"), N_("Always Keep Mine") };
// The module's own messages (English in tlink_net.c / tlink.c): translated here, where they are shown
static const char* const MESSAGES[] = {
    N_("The link is down"), N_("The list changed: try again"), N_("Both sides changed it: choose which one stays"), N_("That item cannot go that way"),
    N_("Nothing to resolve there"), N_("The transfer queue is full"), N_("Check that the Tlender shows the same number"), N_("Waiting for the file"), N_("Connected"),
    N_("The file was closed in the Tlender"), N_("Connection closed"), N_("Connection lost"), N_("Pairing refused"), N_("Too many tries: wait a minute"),
    N_("The network could not start"), N_("The link thread could not start"), N_("the queue is full: ask again"), N_("an item could not be sent"),
    N_("saved in the Rivora meanwhile: nothing replaced"), N_("the files could not be replaced"), N_("the mesh changed: send the Mesh first"),
    N_("no mesh received yet: send the Mesh first"), N_("send the Mesh first: this lives in the mesh's asset"),
    N_("the editor has unsaved changes of that asset"), N_("a folder looks like this model: answer \"same model?\" in the Rivora first") };

static const char* message_text(const char* m) {
    static char port[200];
    if (!strncmp(m, "The port ", 9)) {
        snprintf(port, sizeof port, TR("The port %u is in use by another program"), (unsigned)tlink_settings()->port);
        return port;
    }
    for (size_t i = 0; i < sizeof MESSAGES / sizeof MESSAGES[0]; i++)
        if (!strcmp(m, MESSAGES[i])) return TR(MESSAGES[i]);
    return m; // (a detail: English, short)
}

static const char* state_text(uint32_t s) {
    switch (s) {
    case TLINK_LISTENING: return TR("Waiting for the Tlender");
    case TLINK_PAIRING: return TR("Pairing: compare the numbers");
    case TLINK_CONNECTED: return TR("Connected");
    case TLINK_TRANSFERRING: return TR("Transferring");
    case TLINK_CLOSED: return TR("The Tlender disconnected");
    case TLINK_FAILED: return TR("The link could not start");
    default: return TR("The link is off");
    }
}
static int state_token(uint32_t s) {
    return s == TLINK_CONNECTED ? TK_OK : s == TLINK_TRANSFERRING ? TK_INFO : s == TLINK_LISTENING || s == TLINK_PAIRING ? TK_WARN
           : s == TLINK_FAILED ? TK_ERROR : TK_TEXT_DIM;
}
static int row_token(uint32_t s) {
    return s == TLINK_SAME ? TK_OK : s == TLINK_CONFLICT ? TK_ERROR : s == TLINK_INCOMPATIBLE ? TK_ORANGE : s == TLINK_PENDING ? TK_TEXT_DIM
           : s == TLINK_RV_NEWER || s == TLINK_ONLY_RV ? TK_INFO : TK_WARN;
}

// ---------------------------------------------------------------------------------------------------------------------
// The dev's choices (editor.ini)
// ---------------------------------------------------------------------------------------------------------------------
static void settings_ready(void) {
    if (U.set_loaded) return;
    tlink_settings_default(&U.set);
    U.set_loaded = true;
}

void tlink_write_prefs(FILE* f) {
    settings_ready();
    const TlinkSettings* s = &U.set;
    fprintf(f, "tlink_accept_in=%u\ntlink_offer_out=%u\ntlink_auto_in=%u\ntlink_auto_out=%u\ntlink_conflict=%u\ntlink_backups=%u\ntlink_port=%u\n",
            s->accept_in, s->offer_out, s->auto_in, s->auto_out, s->conflict, s->backups, s->port);
    fprintf(f, "tlink_max_mb=%llu\ntlink_wait=%d\ntlink_place_first=%d\ntlink_keep_notifies=%d\ntlink_keep_sockets=%d\ntlink_root=%s\n",
            (unsigned long long)(s->max_blob >> 20), s->wait_at_start, s->place_first, s->keep_notifies, s->keep_sockets, s->root);
    fprintf(f, "tlink_rules=%u\n", s->rule_count);
    for (uint32_t i = 0; i < s->rule_count && i < TLINK_MAX_RULES; i++) fprintf(f, "tlink_rule=%s\t%s\n", s->rules[i].from, s->rules[i].to);
}

static bool root_ok(const char* r) { return !strncmp(r, "/Content", 8) && (!r[8] || r[8] == '/') && !strstr(r, "..") && !strchr(r, '\\') && r[strlen(r) - 1] != '/'; }
static uint32_t clamp_u(const char* v, uint32_t lo, uint32_t hi) {
    long long x = atoll(v);
    return x < (long long)lo ? lo : x > (long long)hi ? hi : (uint32_t)x;
}

bool tlink_read_pref(const char* key, const char* value) {
    if (strncmp(key, "tlink_", 6)) return false;
    settings_ready();
    TlinkSettings* s = &U.set;
    const char* k = key + 6;
    if (!strcmp(k, "accept_in")) s->accept_in = clamp_u(value, 0, 0x7fffffff) & TLINK_KINDS_ALL;
    else if (!strcmp(k, "offer_out")) s->offer_out = clamp_u(value, 0, 0x7fffffff) & TLINK_KINDS_ALL;
    else if (!strcmp(k, "auto_in")) s->auto_in = clamp_u(value, 0, 0x7fffffff) & TLINK_KINDS_ALL;
    else if (!strcmp(k, "auto_out")) s->auto_out = clamp_u(value, 0, 0x7fffffff) & TLINK_KINDS_ALL;
    else if (!strcmp(k, "conflict")) s->conflict = clamp_u(value, 0, TLINK_RESOLVE_LOCK);
    else if (!strcmp(k, "backups")) s->backups = clamp_u(value, 0, 100);
    else if (!strcmp(k, "port")) s->port = clamp_u(value, 1024, 65535);
    else if (!strcmp(k, "max_mb")) s->max_blob = (uint64_t)clamp_u(value, 1, (uint32_t)(TLINK_MAX_BLOB_HARD >> 20)) << 20;
    else if (!strcmp(k, "wait")) s->wait_at_start = atoi(value) != 0;
    else if (!strcmp(k, "place_first")) s->place_first = atoi(value) != 0;
    else if (!strcmp(k, "keep_notifies")) s->keep_notifies = atoi(value) != 0;
    else if (!strcmp(k, "keep_sockets")) s->keep_sockets = atoi(value) != 0;
    else if (!strcmp(k, "root")) {
        if (strlen(value) < sizeof s->root && value[0] && root_ok(value)) snprintf(s->root, sizeof s->root, "%s", value);
    } else if (!strcmp(k, "rules")) s->rule_count = 0;
    else if (!strcmp(k, "rule")) {
        const char* tab = strchr(value, '\t');
        if (tab && s->rule_count < TLINK_MAX_RULES) {
            TlinkNameRule* r = &s->rules[s->rule_count++];
            snprintf(r->from, sizeof r->from, "%.*s", (int)(tab - value), value);
            snprintf(r->to, sizeof r->to, "%s", tab + 1);
        }
    }
    return true;
}

// ---------------------------------------------------------------------------------------------------------------------
// The editor's side of the link (TlinkHost): main thread, inside tlink_frame
// ---------------------------------------------------------------------------------------------------------------------
static bool ends(const char* s, const char* ext) {
    size_t n = strlen(s), e = strlen(ext);
    return n > e && !_stricmp(s + n - e, ext);
}

// The model folder of an asset: "/Content/Tlender/Tiger/Mesh/Body.rskm" -> "/Content/Tlender/Tiger"
static void model_folder(const char* vpath, char* out, size_t cap) {
    snprintf(out, cap, "%s", vpath);
    for (int i = 0; i < 2; i++) {
        char* sl = strrchr(out, '/');
        if (sl && sl > out) *sl = 0;
    }
}

// A Skeletal Mesh edited and not saved (the mesh's own flag: sockets, parts, bind pose)
static bool mesh_unsaved(const SkelMesh* m) { return m && m->dirty; }

// The loaded Skeletal Meshes under a model's folder read again (a Static Mesh of it changed): never one with unsaved
// edits (its own file did not change)
static void reload_folder_meshes(const char* folder) {
    size_t fl = strlen(folder);
    for (uint32_t i = 0; i < anim_mesh_count(); i++) {
        SkelMesh* m = anim_mesh_at(i);
        char v[700];
        if (mesh_unsaved(m) || !anim_mesh_vpath(m, v, sizeof v) || _strnicmp(v, folder, fl) || (v[fl] != '/' && v[fl])) continue;
        anim_mesh_reload(v);
    }
}

// The link's files replaced (committed). A replaced asset with unsaved edits only gets here when the person chose the
// Tlender's version (tlink.c refuses the commit otherwise): the loaded copy takes the file's
static void reload_assets(Editor* ed, const char (*vpaths)[512], uint32_t n) {
    bool meshes = false;
    anim_rescan(); // (new files: found on the next lookup)
    for (uint32_t i = 0; i < n; i++) {
        const char* v = vpaths[i];
        char disk[TLINK_PATH_MAX];
        if (!tlink_disk_of(U.content, v, disk, sizeof disk)) continue;
        if (ends(v, ".rmat")) {
            if (!mat_reload_file(disk)) mat_load(disk);
        } else if (ends(v, ".rskm")) {
            anim_mesh_reload(v);
            meshes = true;
        } else if (ends(v, ".rmesh")) {
            char folder[512];
            model_folder(v, folder, sizeof folder);
            reload_folder_meshes(folder);
            meshes = true;
        } else if (ends(v, ".ranim")) {
            if (anim_seq_reload(v, true) == ANIM_RELOAD_OK) anim_editor_seq_reloaded(anim_seq_load(v));
        } else // a texture: its pixels in memory dropped, the materials that read it baked again (their files are not
            mat_source_reload(v); // read: a material edited and not saved keeps its edits)
    }
    if (meshes) render_meshes_reload_async(ed->vk); // (waits for the frames in flight itself before it frees)
    content_mark_dirty();
}

// Minimized: tlink_frame runs from the main loop with no frame around it, nothing of the renderer or of ImGui
static bool window_hidden(const Editor* ed) {
    if (!ed || !ed->window) return false;
    int w = 0, h = 0;
    glfwGetFramebufferSize(ed->window, &w, &h);
    return w == 0 || h == 0 || glfwGetWindowAttrib(ed->window, GLFW_ICONIFIED);
}

// Kept for the next frame (once each; an allocation here is outside any frame). False: no memory
static bool reload_later(const char* vpath) {
    for (uint32_t i = 0; i < U.nlater; i++)
        if (!strcmp(U.later[i], vpath)) return true;
    if (U.nlater == U.clater) {
        uint32_t cap = U.clater ? U.clater * 2 : 32;
        char(*a)[512] = realloc(U.later, sizeof *a * cap);
        if (!a) return false;
        U.later = a, U.clater = cap;
    }
    snprintf(U.later[U.nlater++], sizeof U.later[0], "%s", vpath);
    return true;
}

static void on_assets_changed(void* user, const char (*vpaths)[512], uint32_t n) {
    if (!window_hidden(user)) {
        reload_assets(user, vpaths, n);
        return;
    }
    for (uint32_t i = 0; i < n; i++)
        if (!reload_later(vpaths[i])) reload_assets(user, vpaths + i, 1); // (no memory to keep it: read now)
}

// Unsaved edits of an open editor, by the asset's name (the editors report names): the link never overwrites it silently
static bool on_asset_dirty(void* user, const char* vpath) {
    (void)user;
    // the loaded copy's own flag too: an editor that moved on to another asset still holds these edits
    if (ends(vpath, ".ranim") && anim_seq_unsaved(vpath)) return true;
    if (ends(vpath, ".rskm"))
        for (uint32_t i = 0; i < anim_mesh_count(); i++) {
            char v[700];
            if (mesh_unsaved(anim_mesh_at(i)) && anim_mesh_vpath(anim_mesh_at(i), v, sizeof v) && !_stricmp(v, vpath)) return true;
        }
    int frame = igGetFrameCount();
    if (U.unsaved_frame != frame) {
        U.unsaved_frame = frame;
        U.unsaved[0] = 0;
        editor_docs_unsaved(U.unsaved, sizeof U.unsaved);
    }
    if (!U.unsaved[0]) return false;
    const char* base = strrchr(vpath, '/');
    base = base ? base + 1 : vpath;
    const char* dot = strrchr(base, '.');
    size_t n = dot ? (size_t)(dot - base) : strlen(base);
    for (const char* line = U.unsaved; *line;) {
        const char* end = strchr(line, '\n');
        size_t l = end ? (size_t)(end - line) : strlen(line);
        if (l == n && !_strnicmp(line, base, n)) return true;
        line += l + (end ? 1 : 0);
    }
    return false;
}

static bool place_model(Editor* ed, const char* main_vpath, char* msg, size_t cap) {
    if (ed->playing) return snprintf(msg, cap, "%s", TR("Playing: drag the model into the level after Stop.")), false;
    bool skel = ends(main_vpath, ".rskm");
    if (!skel && !ends(main_vpath, ".rmesh")) return snprintf(msg, cap, "%s", TR("Nothing to place: drag the model from the Content Browser.")), false;
    SkelMesh* sk = skel ? anim_mesh_load(main_vpath) : NULL;
    if (skel && !sk) return snprintf(msg, cap, "%s", TR("The model could not be read: drag it from the Content Browser.")), false;
    editor_undo_push(ed);
    World* w = &ed->world;
    Entity e = ecs_create(w, COMP_BIT(COMP_NAME) | COMP_BIT(COMP_TRANSFORM) | COMP_BIT(skel ? COMP_SKELETAL_MESH : COMP_STATIC_MESH));
    if (e == ENTITY_NONE) return snprintf(msg, cap, "%s", TR("Not enough memory")), false;
    const char* base = strrchr(main_vpath, '/');
    char name[RE_NAME_MAX], unique[RE_NAME_MAX];
    snprintf(name, sizeof name, "%s", base ? base + 1 : main_vpath);
    char* dot = strrchr(name, '.');
    if (dot) *dot = 0;
    editor_unique_name(ed, name, unique, sizeof unique);
    snprintf(((CName*)ecs_get(w, e, COMP_NAME))->text, RE_NAME_MAX, "%s", unique);
    CTransform* t = ecs_get(w, e, COMP_TRANSFORM);
    t->scale[0] = t->scale[1] = t->scale[2] = 1.0f, t->flags = MOBILITY_MOVABLE;
    if (skel) ((CSkeletalMesh*)ecs_get(w, e, COMP_SKELETAL_MESH))->mesh = sk->hash;
    else {
        CStaticMesh* sm = ecs_get(w, e, COMP_STATIC_MESH);
        sm->mesh = render_mesh_id_of(main_vpath);
        sm->base_color[0] = sm->base_color[1] = sm->base_color[2] = 0.7f, sm->roughness = 0.5f, sm->cast_shadow = 1;
        sm->material = content_mesh_material(main_vpath);
    }
    editor_select(ed, e, SEL_REPLACE);
    return true;
}

static bool on_place_model(void* user, const char* main_vpath, char* msg, size_t cap) {
    if (!window_hidden(user)) return place_model(user, main_vpath, msg, cap);
    snprintf(U.later_place, sizeof U.later_place, "%s", main_vpath); // (after its files are read: the next frame)
    if (cap) msg[0] = 0;
    return true;
}

// The first frame after the window came back: what arrived meanwhile read, then placed
static void apply_later(Editor* ed) {
    if (U.nlater) {
        reload_assets(ed, (const char(*)[512])U.later, U.nlater);
        U.nlater = 0;
    }
    if (U.later_place[0]) {
        char msg[256] = "";
        if (!place_model(ed, U.later_place, msg, sizeof msg)) editor_status(ed, re_time_seconds(), "%s", msg);
        U.later_place[0] = 0;
    }
}

static void on_show_window(void* user) {
    (void)user;
    U.show = U.focus = true;
}

// ---------------------------------------------------------------------------------------------------------------------
// Life
// ---------------------------------------------------------------------------------------------------------------------
void tlink_ui_test_override(const char* pairs_disk, int port) {
    snprintf(U.pairs_override, sizeof U.pairs_override, "%s", pairs_disk ? pairs_disk : "");
    U.port_override_p1 = port >= 0 ? port + 1 : 0;
}

static TlinkSettings effective(void) {
    settings_ready();
    TlinkSettings s = U.set;
    if (U.port_override_p1) s.port = (uint32_t)(U.port_override_p1 - 1);
    if (g_editor_prefs_readonly) s.wait_at_start = false; // (an automated run never listens by itself)
    return s;
}

static bool link_ready(Editor* ed) {
    U.ed = ed;
    if (U.inited) return true;
    if (!project_file()[0]) return false;
    snprintf(U.content, sizeof U.content, "%s", content_root());
    snprintf(U.project_name, sizeof U.project_name, "%s", project()->name);
    U.pairs[0] = 0;
    if (U.pairs_override[0]) snprintf(U.pairs, sizeof U.pairs, "%s", U.pairs_override);
    else if (g_editor_prefs_readonly) snprintf(U.pairs, sizeof U.pairs, "%s/.tlink_test_pairs.bin", U.content); // (never the user's)
    TlinkHost h;
    memset(&h, 0, sizeof h);
    h.user = ed, h.content_disk = U.content, h.project_name = U.project_name, h.pairs_disk = U.pairs[0] ? U.pairs : NULL;
    h.assets_changed = on_assets_changed, h.asset_dirty = on_asset_dirty, h.place_model = on_place_model, h.show_window = on_show_window;
    TlinkSettings s = effective();
    U.inited = tlink_init(&h, &s);
    return U.inited;
}

void tlink_ui_close(void) {
    if (U.inited) tlink_shutdown();
    U.inited = false;
    free(U.later);
    U.later = NULL, U.nlater = U.clater = 0, U.later_place[0] = 0; // (another project, or closing: nothing to read)
    U.nsel = 0, U.model = 0, U.conflict_want = U.conflict_up = false;
}

bool tlink_ui_connect(Editor* ed) {
    if (!link_ready(ed)) return false;
    uint32_t s = tlink_status()->state;
    if (s == TLINK_OFF || s == TLINK_FAILED) return tlink_listen(true);
    return true;
}

static void settings_changed(void) {
    if (U.inited) {
        TlinkSettings s = effective();
        tlink_settings_set(&s);
    }
    editor_prefs_changed();
}

bool* tlink_ui_show_flag(void) { return &U.show; }
void tlink_ui_open_settings(bool open) { U.settings_open = open; }

// ---------------------------------------------------------------------------------------------------------------------
// Rows and the selection
// ---------------------------------------------------------------------------------------------------------------------
static void key_of(const TlinkView* v, uint32_t row, RowKey* k) {
    const TlinkViewRow* r = &v->rows[row];
    memset(k, 0, sizeof *k);
    memcpy(k->model, v->models[r->model].uuid, 16);
    k->item_id = r->item_id, k->kind = r->kind;
    snprintf(k->name, sizeof k->name, "%s", r->name);
    snprintf(k->asset, sizeof k->asset, "%s", r->asset);
}
static bool key_is(const TlinkView* v, uint32_t row, const RowKey* k) {
    const TlinkViewRow* r = &v->rows[row];
    if (r->kind != k->kind || memcmp(v->models[r->model].uuid, k->model, 16)) return false;
    if (r->item_id && k->item_id) return r->item_id == k->item_id;
    return !strcmp(r->name, k->name) && (r->name[0] || !strcmp(r->asset, k->asset));
}
static int key_row(const TlinkView* v, const RowKey* k) {
    for (uint32_t i = 0; i < v->row_count; i++)
        if (key_is(v, i, k)) return (int)i;
    return -1;
}
static int sel_find(const TlinkView* v, uint32_t row) {
    for (uint32_t i = 0; i < U.nsel; i++)
        if (key_is(v, row, &U.sel[i])) return (int)i;
    return -1;
}
static bool mesh_as_new(const TlinkViewRow* r) {
    return r->kind == TLINK_KIND_MESH && r->state == TLINK_INCOMPATIBLE && r->reason == TLINK_REASON_NOT_SUPPORTED && r->asset[0];
}
static bool can_receive(const TlinkViewRow* r) { return r->state == TLINK_TL_NEWER || r->state == TLINK_ONLY_TL; }
static bool can_send(const TlinkViewRow* r) { return r->state == TLINK_RV_NEWER || r->state == TLINK_ONLY_RV || mesh_as_new(r); }

void tlink_ui_select_row(uint32_t row, bool on) {
    const TlinkView* v = tlink_view();
    if (row >= v->row_count) return;
    int at = sel_find(v, row);
    if (on && at < 0 && U.nsel < SEL_MAX) key_of(v, row, &U.sel[U.nsel++]);
    else if (!on && at >= 0) U.sel[at] = U.sel[--U.nsel];
}

static uint32_t selected_rows(const TlinkView* v, int dir, uint32_t out[SEL_MAX]) {
    uint32_t n = 0;
    for (uint32_t i = 0; i < v->row_count && n < SEL_MAX; i++)
        if ((dir == TLINK_DIR_RECEIVE ? can_receive(&v->rows[i]) : can_send(&v->rows[i])) && sel_find(v, i) >= 0) out[n++] = i;
    return n;
}

void tlink_ui_request_selected(int dir) {
    const TlinkView* v = tlink_view();
    uint32_t rows[SEL_MAX], n = selected_rows(v, dir, rows);
    if (!n || !tlink_request(dir, rows, n, v->generation)) return;
    for (uint32_t i = 0; i < n; i++) tlink_ui_select_row(rows[i], false);
}

void tlink_ui_open_conflict(uint32_t row) {
    const TlinkView* v = tlink_view();
    if (row >= v->row_count) return;
    key_of(v, row, &U.conflict);
    U.conflict_want = true, U.show = true;
}
void tlink_ui_resolve_open(TlinkResolve choice) { U.conflict_answer = choice, U.conflict_answered = true; }

static bool filter_takes(int f, const TlinkViewRow* r) {
    uint32_t s = r->state;
    switch (f) {
    case 1: return s == TLINK_SAME;
    case 2: return s == TLINK_TL_NEWER || s == TLINK_RV_NEWER || s == TLINK_CONFLICT;
    case 3: return s == TLINK_ONLY_TL || s == TLINK_ONLY_RV;
    case 4: return s == TLINK_CONFLICT;
    case 5: return s == TLINK_INCOMPATIBLE;
    default: return true;
    }
}

static void item_name(const TlinkViewRow* r, char* out, size_t cap) {
    if (r->name[0]) {
        snprintf(out, cap, "%s", r->name);
        return;
    }
    const char* base = strrchr(r->asset, '/');
    snprintf(out, cap, "%s", base ? base + 1 : r->asset);
    char* dot = strrchr(out, '.');
    if (dot) *dot = 0;
}

static void tlender_detail(const TlinkViewRow* r, char* out, size_t cap) {
    const uint32_t* d = r->detail;
    if (r->state == TLINK_ONLY_RV) {
        snprintf(out, cap, "-");
        return;
    }
    switch (r->kind) {
    case TLINK_KIND_MESH:
        if (d[0]) snprintf(out, cap, TR("%u vertices, %u triangles"), d[0], d[1]);
        else snprintf(out, cap, "%s", TR("present"));
        break;
    case TLINK_KIND_UV:
        if (d[0]) snprintf(out, cap, TR("%u vertices"), d[0]);
        else snprintf(out, cap, "%s", TR("present"));
        break;
    case TLINK_KIND_MATERIAL:
        if (d[0]) snprintf(out, cap, TR("%u textures"), d[0]);
        else snprintf(out, cap, "%s", TR("present"));
        break;
    case TLINK_KIND_TEXTURE:
        if (d[0]) snprintf(out, cap, "%u x %u", d[0], d[1]);
        else snprintf(out, cap, "%s", TR("present"));
        break;
    case TLINK_KIND_SKELETON:
        if (d[0]) snprintf(out, cap, TR("%u bones"), d[0]);
        else snprintf(out, cap, "%s", TR("present"));
        break;
    case TLINK_KIND_ANIMATION:
        if (d[0]) snprintf(out, cap, TR("%u frames at %.0f fps"), d[0], (double)d[1] / 1000.0);
        else snprintf(out, cap, "%s", TR("present"));
        break;
    default: snprintf(out, cap, "-"); break;
    }
}

// ---------------------------------------------------------------------------------------------------------------------
// The toolbar
// ---------------------------------------------------------------------------------------------------------------------
void tlink_toolbar_button(Editor* ed) {
#ifdef _WIN32
    uint32_t s = U.inited ? tlink_status()->state : TLINK_OFF;
    const char* label = TR("Connect to the Tlender");
    float h = igGetFrameHeight();
    float need = h * 1.6f + igCalcTextSize(label, NULL, true, -1.0f).x;
    bool room = igGetCursorPosX() + need < igGetWindowWidth() * 0.5f - h * 3.6f; // (before the centered Play group)
    char tip[512];
    snprintf(tip, sizeof tip, "%s\n%s %s", TR("The live link with the Tlender open on this computer: what is the same and what differs, and single items sent either way."),
             TR("State:"), state_text(s));
    if (ui_icon_button("tb_tlink", ICON_LINK, room ? label : NULL, TH(state_token(s)), s == TLINK_CONNECTED || s == TLINK_TRANSFERRING, tip)) {
        U.show = U.focus = true;
        if (!tlink_ui_connect(ed) && !U.inited) editor_status(ed, re_time_seconds(), "%s", TR("Open a project first."));
    }
#else
    (void)ed;
#endif
}

// ---------------------------------------------------------------------------------------------------------------------
// The dev's choices
// ---------------------------------------------------------------------------------------------------------------------
static bool kind_box(const char* id, uint32_t* mask, uint32_t kind, bool allowed, const char* tip) {
    igPushID_Str(id);
    igPushID_Int((int)kind);
    bool on = (*mask & TLINK_KIND_BIT(kind)) != 0 && allowed;
    igBeginDisabled(!allowed);
    bool ch = igCheckbox("##k", &on); // tips: none (own ui_item_tip)
    igEndDisabled();
    ui_item_tip(allowed ? tip : TR("The Tlender does not take this"));
    if (ch) *mask = on ? *mask | TLINK_KIND_BIT(kind) : *mask & ~(uint32_t)TLINK_KIND_BIT(kind);
    igPopID();
    igPopID();
    return ch;
}

void tlink_ui_settings_page(Editor* ed) {
    (void)ed;
    settings_ready();
    TlinkSettings* s = &U.set;
    float fs = igGetFontSize();
    bool ch = false;
    igSeparatorText(TR("What Goes Through the Link"));
    igPushStyleVar_Float(ImGuiStyleVar_FrameBorderSize, 1.0f);
    if (igBeginTable("tlink_kinds", 5, ImGuiTableFlags_RowBg | ImGuiTableFlags_BordersInnerV | ImGuiTableFlags_SizingFixedFit, (ImVec2){ 0, 0 }, 0)) {
        igTableSetupColumn(TR("Kind"), 0, 0, 0);
        igTableSetupColumn(TR("Accept"), 0, 0, 0);
        igTableSetupColumn(TR("Offer"), 0, 0, 0);
        igTableSetupColumn(TR("Receive by Itself"), 0, 0, 0);
        igTableSetupColumn(TR("Send by Itself"), 0, 0, 0);
        igTableHeadersRow();
        for (uint32_t k = TLINK_KIND_MESH; k < TLINK_KIND_COUNT; k++) {
            igTableNextRow(0, 0);
            igTableNextColumn();
            igTextUnformatted(TR(KIND_NAME[k]), NULL);
            igTableNextColumn();
            ch |= kind_box("in", &s->accept_in, k, true, TR("The Rivora accepts this kind from the Tlender."));
            igTableNextColumn();
            ch |= kind_box("out", &s->offer_out, k, k != TLINK_KIND_SKELETON, TR("The Rivora may send this kind to the Tlender."));
            igTableNextColumn();
            ch |= kind_box("ain", &s->auto_in, k, true, TR("Received by itself when only the Tlender changed it. Never on a conflict."));
            igTableNextColumn();
            ch |= kind_box("aout", &s->auto_out, k, k != TLINK_KIND_SKELETON && k != TLINK_KIND_MESH,
                           TR("Sent by itself when only the Rivora changed it. Never on a conflict."));
        }
        igEndTable();
    }
    igPopStyleVar(1);
    igSeparatorText(TR("Conflicts and Safety"));
    const char* names[5];
    for (int i = 0; i < 5; i++) names[i] = TR(RESOLVE_NAME[i]);
    int c = (int)s->conflict;
    igSetNextItemWidth(fs * 15.0f);
    if (igCombo_Str_arr(TR("When Both Sides Changed It"), &c, names, 5, -1)) s->conflict = (uint32_t)c, ch = true; // tips: none (own ui_item_tip)
    ui_item_tip(TR("What to do with an item changed on both sides since the last sync. Ask Me: nothing is written until you choose."));
    int b = (int)s->backups;
    igSetNextItemWidth(fs * 15.0f);
    if (igSliderInt(TR("Backups per Model"), &b, 0, 50, "%d", 0)) s->backups = (uint32_t)b, ch = true; // tips: none (own ui_item_tip)
    ui_item_tip(TR("How many dated copies of the replaced files each model keeps in its .tlink/backup folder (0: none)."));
    int mb = (int)(s->max_blob >> 20);
    igSetNextItemWidth(fs * 15.0f);
    if (igDragInt(TR("Largest Item (MB)"), &mb, 4.0f, 1, (int)(TLINK_MAX_BLOB_HARD >> 20), "%d MB", 0)) s->max_blob = (uint64_t)(mb < 1 ? 1 : mb) << 20, ch = true; // tips: none (own ui_item_tip)
    ui_item_tip(TR("The largest single item the Rivora accepts from the Tlender."));
    ch |= igCheckbox(TR("Keep My Notifies and Curves"), &s->keep_notifies); // tips: none (own ui_item_tip)
    ui_item_tip(TR("An animation updated by the link keeps the notifies, curves and sync markers made in the Rivora."));
    ch |= igCheckbox(TR("Keep My Sockets and Material Slots"), &s->keep_sockets); // tips: none (own ui_item_tip)
    ui_item_tip(TR("A mesh updated by the link keeps the sockets and the materials per slot made in the Rivora."));
    igSeparatorText(TR("Connection and Folders"));
    ch |= igCheckbox(TR("Wait for the Tlender When the Editor Opens"), &s->wait_at_start); // tips: none (own ui_item_tip)
    ui_item_tip(TR("Off: the Rivora only listens after Connect to the Tlender. It only ever listens on this computer (127.0.0.1)."));
    int port = (int)s->port;
    igSetNextItemWidth(fs * 15.0f);
    if (igInputInt(TR("Link Port"), &port, 0, 0, ImGuiInputTextFlags_EnterReturnsTrue) && port >= 1024 && port <= 65535) s->port = (uint32_t)port, ch = true; // tips: none (own ui_item_tip)
    ui_item_tip(TR("The port on 127.0.0.1 (default 47871). The Tlender must use the same one. Enter applies."));
    if (!U.root_edit[0]) snprintf(U.root_edit, sizeof U.root_edit, "%s", s->root);
    igSetNextItemWidth(fs * 20.0f);
    igInputText(TR("Folder for Linked Models"), U.root_edit, sizeof U.root_edit, 0, NULL, NULL); // tips: none (own ui_item_tip)
    ui_item_tip(TR("Where each linked model gets its folder (Mesh, Materials, Textures, Animations, Rig). Starts with /Content."));
    if (igIsItemDeactivatedAfterEdit()) {
        if (root_ok(U.root_edit)) snprintf(s->root, sizeof s->root, "%s", U.root_edit), ch = true;
        U.root_edit[0] = 0;
    }
    ch |= igCheckbox(TR("Place the Model in the Level on the First Send"), &s->place_first); // tips: none (own ui_item_tip)
    ui_item_tip(TR("The first time a model arrives, its mesh is also placed in the open level."));
    igSeparatorText(TR("Name Mapping"));
    igTextWrapped("%s", TR("A text of the Tlender's names replaced before matching and before naming files (for example mixamorig: or DEF-)."));
    for (uint32_t i = 0; i < s->rule_count; i++) {
        igPushID_Int((int)i);
        TlinkNameRule* r = &s->rules[i];
        igSetNextItemWidth(fs * 10.0f);
        igInputTextWithHint("##from", TR("in the Tlender"), r->from, sizeof r->from, 0, NULL, NULL); // tips: none (own ui_item_tip)
        ui_item_tip(TR("The text to replace in the Tlender's name."));
        ch |= igIsItemDeactivatedAfterEdit();
        igSameLine(0, -1);
        igSetNextItemWidth(fs * 10.0f);
        igInputTextWithHint("##to", TR("in the Rivora"), r->to, sizeof r->to, 0, NULL, NULL); // tips: none (own ui_item_tip)
        ui_item_tip(TR("What it becomes in the Rivora (empty: removed)."));
        ch |= igIsItemDeactivatedAfterEdit();
        igSameLine(0, -1);
        if (ui_icon_button("tlink_rule_x", ICON_CROSS, NULL, TH(TK_TEXT), false, TR("Takes this name rule out."))) {
            memmove(r, r + 1, sizeof *r * (s->rule_count - i - 1));
            s->rule_count--, ch = true;
            igPopID();
            break;
        }
        igPopID();
    }
    igBeginDisabled(s->rule_count >= TLINK_MAX_RULES);
    if (igButton(TR("Add Name Rule"), (ImVec2){ 0, 0 })) memset(&s->rules[s->rule_count++], 0, sizeof s->rules[0]), ch = true; // tips: none (own ui_item_tip)
    ui_item_tip(TR("Adds a line: the text in the Tlender and what it becomes in the Rivora."));
    igEndDisabled();
    igSeparator();
    igBeginDisabled(!U.inited);
    if (igButton(TR("Forget Pairings"), (ImVec2){ 0, 0 })) tlink_forget_pairings(); // tips: none (own ui_item_tip)
    ui_item_tip(TR("Erases the kept pair keys: the next connection compares the 6 digits again."));
    igEndDisabled();
    if (ch) settings_changed();
}

// ---------------------------------------------------------------------------------------------------------------------
// The window
// ---------------------------------------------------------------------------------------------------------------------
static void draw_header(Editor* ed, const TlinkStatus* st, uint32_t state) {
    igTextColored(THV(state_token(state)), "%s", state_text(state));
    if ((state == TLINK_CONNECTED || state == TLINK_TRANSFERRING) && st->file_name[0]) {
        igSameLine(0, -1);
        igText("%s  (%s %s)", st->file_name, st->peer_name, st->peer_version);
    }
    igTextDisabled(TR("Rivora project: %s"), project_file()[0] ? project()->name : "-");
    if (state == TLINK_OFF || state == TLINK_FAILED) {
        igBeginDisabled(!project_file()[0]);
        if (igButton(TR("Connect to the Tlender"), (ImVec2){ 0, 0 })) tlink_ui_connect(ed); // tips: none (own ui_item_tip)
        ui_item_tip(TR("The Rivora starts waiting on this computer; then use Connect to the Rivora in the Tlender."));
        igEndDisabled();
    } else {
        if (state == TLINK_CONNECTED || state == TLINK_TRANSFERRING) {
            if (igButton(TR("Disconnect"), (ImVec2){ 0, 0 })) tlink_disconnect(); // tips: none (own ui_item_tip)
            ui_item_tip(TR("Ends this connection; the Rivora keeps waiting for the Tlender."));
            igSameLine(0, -1);
        }
        if (igButton(TR("Turn the Link Off"), (ImVec2){ 0, 0 })) tlink_listen(false); // tips: none (own ui_item_tip)
        ui_item_tip(TR("Stops listening: no port stays open."));
    }
    igSameLine(0, -1);
    if (igButton(U.settings_open ? TR("Back to the List") : TR("Link Settings"), (ImVec2){ 0, 0 })) U.settings_open = !U.settings_open; // tips: none (own ui_item_tip)
    ui_item_tip(TR("What goes through the link, automatic updates, conflicts, backups, port, folders and name mapping."));
    if (st->message[0] && state != TLINK_PAIRING) {
        igPushTextWrapPos(0.0f);
        igTextUnformatted(message_text(st->message), NULL);
        igPopTextWrapPos();
    }
    if (st->last_error && st->last_error < TLINK_ERR_COUNT && (state == TLINK_FAILED || state == TLINK_CLOSED || state == TLINK_CONNECTED))
        igTextColored(THV(TK_ERROR), "%s %s", TR("Last error:"), TR(ERR_NAME[st->last_error]));
    igSeparator();
}

static void draw_pairing(const TlinkStatus* st) {
    float fs = igGetFontSize();
    igSpacing();
    igTextWrapped("%s", TR("Check that the Tlender shows the same number"));
    igSpacing();
    igPushFont(NULL, fs * 3.2f);
    float w = igCalcTextSize(st->sas, NULL, false, -1.0f).x, avail = igGetContentRegionAvail().x;
    if (avail > w) igSetCursorPosX(igGetCursorPosX() + (avail - w) * 0.5f);
    igTextUnformatted(st->sas, NULL);
    igPopFont();
    igSpacing();
    ImVec2 b = { fs * 12.0f, fs * 2.2f };
    igBeginDisabled(st->pair_confirmed_here);
    igPushStyleColor_U32(ImGuiCol_Button, THA(TK_OK, 150));
    if (igButton(TR("They Match"), b)) tlink_pair_answer(true); // tips: none (own ui_item_tip)
    igPopStyleColor(1);
    ui_item_tip(TR("The Tlender shows exactly this number: confirm on this side."));
    igSameLine(0, -1);
    if (igButton(TR("They Differ"), b)) tlink_pair_answer(false); // tips: none (own ui_item_tip)
    ui_item_tip(TR("The numbers are not the same: the connection is refused and nothing is kept."));
    igEndDisabled();
    double left = st->pair_expires - re_time_seconds();
    igText(TR("Time left: %d s"), left > 0 ? (int)(left + 0.5) : 0);
    igTextDisabled("%s: %s", TR("This side"), st->pair_confirmed_here ? TR("confirmed") : TR("waiting"));
    igTextDisabled("%s: %s", TR("The Tlender"), st->pair_confirmed_peer ? TR("confirmed") : TR("waiting"));
    if (st->pair_confirmed_here && !st->pair_confirmed_peer) igTextUnformatted(TR("Waiting for the other side to confirm"), NULL);
}

static void draw_models(const TlinkView* v) {
    for (uint32_t m = 0; m < v->model_count; m++) {
        const TlinkViewModel* md = &v->models[m];
        igPushID_Int((int)m);
        if (igSelectable_Bool(md->name[0] ? md->name : "?", U.model == (int)m, 0, (ImVec2){ 0, 0 })) U.model = (int)m; // tips: none (own ui_item_tip)
        ui_item_tip(TR("Shows this model's items."));
        igPushTextWrapPos(0.0f);
        switch (md->verdict) {
        case TLINK_MODEL_NEW: igTextColored(THV(TK_WARN), "%s", TR("First send")); igTextDisabled(TR("Will go to %s"), md->folder); break;
        case TLINK_MODEL_KNOWN: igTextColored(THV(TK_OK), "%s", TR("The Rivora already has it")); igTextDisabled(TR("Already in %s"), md->folder); break;
        case TLINK_MODEL_ADOPT_ASK: igTextColored(THV(TK_WARN), "%s", TR("Same model? Adopt the folder")); igTextDisabled("%s", md->folder); break;
        default: igTextDisabled("%s", TR("Ignored")); break;
        }
        if (md->bone_count) igTextDisabled(TR("%u bones"), md->bone_count);
        igPopTextWrapPos();
        if (md->verdict == TLINK_MODEL_ADOPT_ASK) {
            if (igSmallButton(TR("Adopt the Folder"))) tlink_adopt(m, v->generation, true); // tips: none (own ui_item_tip)
            ui_item_tip(TR("It is the same model: its folder is linked and the items are compared."));
            if (igSmallButton(TR("Make a New Folder"))) tlink_adopt(m, v->generation, false); // tips: none (own ui_item_tip)
            ui_item_tip(TR("It is another model: it gets a folder of its own."));
        }
        if (md->verdict != TLINK_MODEL_IGNORED) {
            if (igSmallButton(TR("Ignore This Model"))) tlink_ignore(m, v->generation); // tips: none (own ui_item_tip)
            ui_item_tip(TR("Not linked until the file is opened again."));
        }
        igSeparator();
        igPopID();
    }
    if (!v->model_count) igTextWrapped("%s", TR("Waiting for the file's list from the Tlender..."));
}

static void row_actions(const TlinkView* v, uint32_t i) {
    const TlinkViewRow* r = &v->rows[i];
    uint32_t one = i;
    if (can_receive(r)) {
        if (igSmallButton(TR("Receive"))) tlink_request(TLINK_DIR_RECEIVE, &one, 1, v->generation); // tips: none (own ui_item_tip)
        ui_item_tip(TR("Brings this item from the Tlender (the replaced file goes to the backup)."));
    } else if (r->state == TLINK_CONFLICT) {
        if (igSmallButton(TR("Resolve..."))) tlink_ui_open_conflict(i); // tips: none (own ui_item_tip)
        ui_item_tip(TR("Both sides changed it: choose which one stays."));
    } else if (mesh_as_new(r)) {
        if (igSmallButton(TR("Send as New"))) tlink_request(TLINK_DIR_SEND, &one, 1, v->generation); // tips: none (own ui_item_tip)
        ui_item_tip(TR("The Tlender gets a NEW object with the Rivora's mesh; the one it has is not touched."));
    } else if (can_send(r)) {
        bool nw = r->kind == TLINK_KIND_MESH;
        if (igSmallButton(nw ? TR("Send as New") : TR("Send"))) tlink_request(TLINK_DIR_SEND, &one, 1, v->generation); // tips: none (own ui_item_tip)
        ui_item_tip(nw ? TR("The Tlender gets a NEW object with the Rivora's mesh; the one it has is not touched.")
                       : r->kind == TLINK_KIND_ANIMATION ? TR("The Tlender gets it as a new action ending in _rivora; its own is not replaced.")
                                                         : TR("Sends the Rivora's version to the Tlender."));
    } else if (r->state == TLINK_INCOMPATIBLE && r->reason == TLINK_REASON_LOCKED) {
        if (igSmallButton(TR("Unlock"))) tlink_unlock(i, v->generation); // tips: none (own ui_item_tip)
        ui_item_tip(TR("Takes back Always Keep Mine: the item is compared again."));
    }
}

static void draw_rows(const TlinkView* v, uint32_t m) {
    const TlinkViewModel* md = &v->models[m];
    static const char* const FILTERS[FILTER_COUNT] = { N_("All"), N_("Equal"), N_("Different"), N_("One Side Only"), N_("Conflicts"), N_("Not Compatible") };
    uint32_t end = md->first_row + md->row_count;
    if (end > v->row_count) return;
    for (int f = 0; f < FILTER_COUNT; f++) {
        uint32_t n = 0;
        for (uint32_t i = md->first_row; i < end; i++) n += filter_takes(f, &v->rows[i]);
        char label[96];
        snprintf(label, sizeof label, "%s (%u)###filter%d", TR(FILTERS[f]), n, f);
        float w = igCalcTextSize(label, NULL, true, -1.0f).x + igGetStyle()->FramePadding.x * 2.0f;
        if (f) {
            igSameLine(0, 4);
            if (w > igGetContentRegionAvail().x) igNewLine();
        }
        bool on = U.filter == f;
        if (on) igPushStyleColor_Vec4(ImGuiCol_Button, THVA(TK_ACCENT, 0.75f));
        if (igButton(label, (ImVec2){ 0, 0 })) U.filter = f; // tips: none (own ui_item_tip)
        if (on) igPopStyleColor(1);
        ui_item_tip(TR("Shows only the items in this situation."));
    }
    igPushStyleVar_Float(ImGuiStyleVar_FrameBorderSize, 1.0f); // (the boxes seen on the dark rows)
    if (!igBeginTable("tlink_rows", 6, ImGuiTableFlags_RowBg | ImGuiTableFlags_BordersInnerV | ImGuiTableFlags_Resizable | ImGuiTableFlags_ScrollY,
                      (ImVec2){ 0, 0 }, 0)) {
        igPopStyleVar(1);
        return;
    }
    float fs = igGetFontSize();
    igTableSetupScrollFreeze(0, 1);
    igTableSetupColumn("##sel", ImGuiTableColumnFlags_WidthFixed, igGetFrameHeight(), 0);
    igTableSetupColumn(TR("Item"), ImGuiTableColumnFlags_WidthStretch, 1.1f, 0);
    igTableSetupColumn("Tlender", ImGuiTableColumnFlags_WidthStretch, 1.1f, 0); // i18n: none (the program's name)
    igTableSetupColumn("Rivora", ImGuiTableColumnFlags_WidthStretch, 1.2f, 0); // i18n: none (the program's name)
    igTableSetupColumn(TR("Situation"), ImGuiTableColumnFlags_WidthStretch, 1.3f, 0);
    igTableSetupColumn(TR("Action"), ImGuiTableColumnFlags_WidthFixed, fs * 8.5f, 0);
    igTableHeadersRow();
    for (uint32_t k = TLINK_KIND_MESH; k < TLINK_KIND_COUNT; k++) {
        uint32_t total = 0, able = 0, chosen = 0;
        for (uint32_t i = md->first_row; i < end; i++) {
            const TlinkViewRow* r = &v->rows[i];
            if (r->kind != k || !filter_takes(U.filter, r)) continue;
            total++;
            if (can_receive(r) || can_send(r)) able++, chosen += sel_find(v, i) >= 0;
        }
        if (!total) continue;
        igPushID_Int((int)k);
        igTableNextRow(0, 0);
        igTableSetBgColor(ImGuiTableBgTarget_RowBg0, TH(TK_BG_RAISED), -1);
        igTableNextColumn();
        bool all = able && chosen == able;
        igBeginDisabled(!able);
        if (igCheckbox("##group", &all)) // tips: none (own ui_item_tip)
            for (uint32_t i = md->first_row; i < end; i++)
                if (v->rows[i].kind == k && filter_takes(U.filter, &v->rows[i]) && (can_receive(&v->rows[i]) || can_send(&v->rows[i]))) tlink_ui_select_row(i, all);
        ui_item_tip(TR("Selects every item of this group that can go one way or the other (a whole set of animations)."));
        igEndDisabled();
        igTableNextColumn();
        igText("%s (%u)", TR(KIND_GROUP[k]), total);
        for (uint32_t i = md->first_row; i < end; i++) {
            const TlinkViewRow* r = &v->rows[i];
            if (r->kind != k || !filter_takes(U.filter, r)) continue;
            igPushID_Int((int)i);
            igTableNextRow(0, 0);
            igTableNextColumn();
            bool on = sel_find(v, i) >= 0;
            igBeginDisabled(!can_receive(r) && !can_send(r));
            if (igCheckbox("##row", &on)) tlink_ui_select_row(i, on); // tips: none (own ui_item_tip)
            ui_item_tip(TR("Marks the item for Receive Selected or Send Selected."));
            igEndDisabled();
            char text[TLINK_NAME_MAX];
            item_name(r, text, sizeof text);
            igTableNextColumn();
            igTextUnformatted(text, NULL);
            tlender_detail(r, text, sizeof text);
            igTableNextColumn();
            igTextWrapped("%s", text);
            igTableNextColumn();
            if (r->asset[0] && r->state != TLINK_ONLY_TL) {
                size_t fl = strlen(md->folder);
                const char* a = !strncmp(r->asset, md->folder, fl) && r->asset[fl] == '/' ? r->asset + fl + 1 : r->asset;
                igTextWrapped("%s", a);
                if (igIsItemHovered(0)) igSetTooltip("%s", r->asset);
            } else igTextDisabled("-");
            igTableNextColumn();
            igPushTextWrapPos(0.0f);
            if (r->reason == TLINK_REASON_SUPERSEDED) igTextDisabled("%s", TR("Superseded"));
            else igTextColored(THV(row_token(r->state)), "%s", r->state < TLINK_STATE_COUNT ? TR(STATE_NAME[r->state]) : "?");
            if (r->reason && r->reason < TLINK_REASON_SUPERSEDED) igTextDisabled("%s", TR(REASON_NAME[r->reason]));
            igPopTextWrapPos();
            igTableNextColumn();
            row_actions(v, i);
            igPopID();
        }
        igPopID();
    }
    igEndTable();
    igPopStyleVar(1);
}

static void draw_footer(const TlinkView* v, const TlinkStatus* st) {
    uint32_t rows[SEL_MAX];
    uint32_t nin = selected_rows(v, TLINK_DIR_RECEIVE, rows), nout = selected_rows(v, TLINK_DIR_SEND, rows);
    uint32_t tl = 0, rv = 0;
    for (uint32_t i = 0; i < v->row_count; i++) tl += v->rows[i].state == TLINK_TL_NEWER, rv += v->rows[i].state == TLINK_RV_NEWER;
    char label[128];
    igBeginDisabled(!nin);
    snprintf(label, sizeof label, TR("Receive Selected (%u)"), nin);
    strcat(label, "###recv_sel");
    if (igButton(label, (ImVec2){ 0, 0 })) tlink_ui_request_selected(TLINK_DIR_RECEIVE); // tips: none (own ui_item_tip)
    ui_item_tip(TR("Brings the marked items from the Tlender, as one batch."));
    igEndDisabled();
    igSameLine(0, -1);
    igBeginDisabled(!nout);
    snprintf(label, sizeof label, TR("Send Selected (%u)"), nout);
    strcat(label, "###send_sel");
    if (igButton(label, (ImVec2){ 0, 0 })) tlink_ui_request_selected(TLINK_DIR_SEND); // tips: none (own ui_item_tip)
    ui_item_tip(TR("Sends the marked items to the Tlender: one undo step there."));
    igEndDisabled();
    igSameLine(0, -1);
    igBeginDisabled(!tl);
    if (igButton(TR("Receive Everything That Changed"), (ImVec2){ 0, 0 })) tlink_request_all_changed(TLINK_DIR_RECEIVE); // tips: none (own ui_item_tip)
    ui_item_tip(TR("Every item only the Tlender changed. Conflicts and new items are left for you to choose."));
    igEndDisabled();
    igBeginDisabled(!rv);
    if (igButton(TR("Send Everything That Changed"), (ImVec2){ 0, 0 })) tlink_request_all_changed(TLINK_DIR_SEND); // tips: none (own ui_item_tip)
    ui_item_tip(TR("Every item only the Rivora changed. Conflicts and new items are left for you to choose."));
    igEndDisabled();
    igSameLine(0, -1);
    igTextDisabled(TR("%u items, %u different, %u conflicts"), st->items, st->differing, st->conflicts);
    if (st->transfer || st->queued) {
        float f = st->transfer_total ? (float)((double)st->transfer_done / (double)st->transfer_total) : 0.0f;
        char line[400];
        snprintf(line, sizeof line, "%s %s %.1f / %.1f MB", st->transfer_stage < TLINK_STAGE_COUNT ? TR(STAGE_NAME[st->transfer_stage]) : "", st->transfer_name,
                 (double)st->transfer_done / 1048576.0, (double)st->transfer_total / 1048576.0);
        igProgressBar(f, (ImVec2){ -igGetFontSize() * 7.0f, 0 }, line);
        igSameLine(0, -1);
        if (igButton(TR("Cancel Transfers"), (ImVec2){ 0, 0 })) tlink_cancel(0); // tips: none (own ui_item_tip)
        ui_item_tip(TR("Cancels every transfer; partial files are removed and nothing half written stays."));
        if (st->queued) igTextDisabled(TR("%u waiting"), st->queued);
    }
}

static void draw_reports(const TlinkView* v) {
    uint32_t n = 0;
    for (uint32_t i = 0; i < v->row_count; i++) n += v->rows[i].state == TLINK_INCOMPATIBLE;
    char label[128];
    snprintf(label, sizeof label, TR("What Will Not Go (%u)"), n);
    strcat(label, "###wont");
    bool open = igCollapsingHeader_TreeNodeFlags(label, 0); // tips: none (own ui_item_tip)
    ui_item_tip(TR("The items that cannot go as they are, why, and the limits of what the Tlender takes."));
    if (open) {
        for (uint32_t i = 0; i < v->row_count; i++) {
            const TlinkViewRow* r = &v->rows[i];
            if (r->state != TLINK_INCOMPATIBLE) continue;
            char name[TLINK_NAME_MAX];
            item_name(r, name, sizeof name);
            igBullet();
            igTextWrapped("%s %s: %s", TR(KIND_NAME[r->kind < TLINK_KIND_COUNT ? r->kind : 0]), name,
                          r->reason <= TLINK_REASON_SUPERSEDED ? TR(REASON_NAME[r->reason]) : "");
        }
        igTextWrapped("%s", TR("Never sent to the Tlender: skeletons (send the Mesh), notifies and morph curves of animations, sockets and rigid parts. A mesh only goes as a new object."));
    }
    snprintf(label, sizeof label, TR("Messages (%d)"), U.nlog);
    strcat(label, "###msgs");
    open = igCollapsingHeader_TreeNodeFlags(label, 0); // tips: none (own ui_item_tip)
    ui_item_tip(TR("The link's last messages and errors, the newest first."));
    if (open)
        for (int i = U.nlog - 1; i >= 0; i--) igTextWrapped("%s", message_text(U.log[i]));
}

static void draw_conflict(const TlinkView* v) {
    char title[96];
    snprintf(title, sizeof title, "%s###tlink_conflict", TR("Resolve the Conflict"));
    if (U.conflict_want) {
        U.conflict_want = false, U.conflict_up = true;
        igOpenPopup_Str("###tlink_conflict", 0);
    }
    if (!U.conflict_up) return;
    float fs = igGetFontSize();
    ImGuiViewport* vp = igGetMainViewport();
    igSetNextWindowPos((ImVec2){ vp->WorkPos.x + vp->WorkSize.x * 0.5f, vp->WorkPos.y + vp->WorkSize.y * 0.5f }, ImGuiCond_Appearing, (ImVec2){ 0.5f, 0.5f });
    igSetNextWindowSize((ImVec2){ fs * 34.0f, 0 }, ImGuiCond_Appearing);
    if (!igBeginPopupModal(title, NULL, ImGuiWindowFlags_NoSavedSettings)) {
        U.conflict_up = false;
        return;
    }
    int row = key_row(v, &U.conflict);
    bool close = row < 0 || v->rows[row].state != TLINK_CONFLICT;
    if (row >= 0) {
        const TlinkViewRow* r = &v->rows[row];
        igText("%s: %s", TR(KIND_NAME[r->kind < TLINK_KIND_COUNT ? r->kind : 0]), r->name);
        igTextDisabled("%s", r->asset);
        igTextWrapped("%s", TR("Both sides changed it since the last sync. Nothing is written until you choose."));
        igSeparator();
        static const char* const WHY[] = {
            N_("Leaves it as a conflict: nothing changes now."), N_("The Rivora's stays; the Tlender's change counts as seen (you can send yours)."),
            N_("The Tlender's replaces the Rivora's; yours is copied to the backup first."), N_("The Tlender's is written beside, ending in _tlender: nothing is replaced."),
            N_("The Rivora's stays and the item is locked: later changes of the Tlender are refused until you unlock it.") };
        static const char* const BUTTON[] = { N_("Decide Later"), N_("Keep Mine"), N_("Use the Tlender's"), N_("Keep Both"), N_("Always Keep Mine") };
        static const int ORDER[] = { TLINK_RESOLVE_KEEP_MINE, TLINK_RESOLVE_TAKE_THEIRS, TLINK_RESOLVE_KEEP_BOTH, TLINK_RESOLVE_LOCK, TLINK_RESOLVE_ASK };
        for (int i = 0; i < 5; i++) {
            int c = ORDER[i];
            if (igButton(TR(BUTTON[c]), (ImVec2){ fs * 13.0f, 0 }) || (U.conflict_answered && U.conflict_answer == (TlinkResolve)c)) { // tips: none (own ui_item_tip)
                if (c != TLINK_RESOLVE_ASK) tlink_resolve((uint32_t)row, v->generation, (TlinkResolve)c);
                close = true, U.conflict_answered = false;
            }
            ui_item_tip(TR(WHY[c]));
            igSameLine(0, -1);
            igPushTextWrapPos(0.0f);
            igTextDisabled("%s", TR(WHY[c]));
            igPopTextWrapPos();
        }
    }
    if (close) igCloseCurrentPopup(), U.conflict_up = false;
    igEndPopup();
}

static void keep_log(const TlinkStatus* st) {
    if (!st->message[0] || !strncmp(st->message, U.last_message, sizeof U.last_message)) return;
    snprintf(U.last_message, sizeof U.last_message, "%s", st->message);
    if (U.nlog == LOG_MAX) memmove(U.log[0], U.log[1], sizeof U.log[0] * (LOG_MAX - 1)), U.nlog--;
    snprintf(U.log[U.nlog++], sizeof U.log[0], "%s", st->message);
}

void tlink_ui_draw(Editor* ed) {
#ifndef _WIN32
    (void)ed;
#else
    U.ed = ed;
    if (U.inited && strcmp(U.content, content_root())) tlink_ui_close(); // (another project: its Content)
    settings_ready();
    if (U.inited) apply_later(ed);
    if (!U.inited && U.set.wait_at_start && !g_editor_prefs_readonly && project_file()[0]) link_ready(ed);
    if (U.inited) keep_log(tlink_status());
    if (!U.show) return;
    float fs = igGetFontSize();
    ImGuiViewport* vp = igGetMainViewport();
    igSetNextWindowPos((ImVec2){ vp->WorkPos.x + vp->WorkSize.x * 0.5f, vp->WorkPos.y + vp->WorkSize.y * 0.5f }, ImGuiCond_FirstUseEver, (ImVec2){ 0.5f, 0.5f });
    float ww = fs * 70.0f, wh = fs * 52.0f;
    if (ww > vp->WorkSize.x * 0.92f) ww = vp->WorkSize.x * 0.92f;
    if (wh > vp->WorkSize.y * 0.88f) wh = vp->WorkSize.y * 0.88f;
    igSetNextWindowSize((ImVec2){ ww, wh }, ImGuiCond_FirstUseEver);
    if (U.focus) igSetNextWindowFocus(), U.focus = false;
    char title[96];
    snprintf(title, sizeof title, "%s###tlink_window", TR("Tlender Link"));
    if (!igBegin(title, &U.show, 0)) {
        igEnd();
        return;
    }
    static const TlinkStatus off;
    const TlinkStatus* st = U.inited ? tlink_status() : &off;
    uint32_t state = st->state;
    draw_header(ed, st, state);
    if (U.settings_open) {
        igBeginChild_Str("tlink_settings", (ImVec2){ 0, 0 }, 0, 0);
        tlink_ui_settings_page(ed);
        igEndChild();
    } else if (state == TLINK_PAIRING) draw_pairing(st);
    else if (state == TLINK_CONNECTED || state == TLINK_TRANSFERRING) {
        const TlinkView* v = tlink_view();
        if (U.model >= (int)v->model_count) U.model = 0;
        float foot = igGetFrameHeightWithSpacing() * (st->transfer || st->queued ? 5.4f : 4.2f);
        float h = igGetContentRegionAvail().y - foot;
        if (h < fs * 8.0f) h = fs * 8.0f;
        igBeginChild_Str("tlink_models", (ImVec2){ fs * 16.0f, h }, ImGuiChildFlags_Borders, 0);
        draw_models(v);
        igEndChild();
        igSameLine(0, -1);
        igBeginChild_Str("tlink_items", (ImVec2){ 0, h }, 0, 0);
        if (v->model_count) draw_rows(v, (uint32_t)U.model);
        igEndChild();
        draw_footer(v, st);
        draw_reports(v);
        draw_conflict(v);
    } else {
        igTextWrapped("%s", state == TLINK_LISTENING || state == TLINK_CLOSED
                                ? TR("Waiting. In the Tlender, with the file open, use File > Connect to the Rivora.")
                                : TR("The link shows, for the file open in the Tlender, what is the same and what differs (mesh, UVs, materials, textures, skeleton, each animation) and sends single items either way."));
    }
    igEnd();
#endif
}
