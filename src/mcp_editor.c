#include "mcp_editor.h"

#include <ctype.h>
#include <float.h>
#include <limits.h>
#include <math.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include "anim.h"
#include "async.h"
#include "blueprint.h"
#include "content.h"
#include "content_refs.h"
#include "editor.h"
#include "editor_docs.h"
#include "mcp_files.h"
#include "platform.h"
#include "platform_files.h"
#include "project.h"
#include "render.h"

#define COUNT(a) (sizeof(a) / sizeof((a)[0]))
#define ASSET_PATH 512
#define MAX_ITEMS 128
#define MAX_REFS 256

typedef struct McpEditorIo {
    McpFilesPolicy policy;
    unsigned refs, pending, failed;
    size_t next;
    bool track_import;
    bool item_ok;
    char item[MCP_PATH_MAX], message[512];
} McpEditorIo;

static bool check_path(const McpFilesPolicy* p, const char* in, bool write, char* abs, size_t cap,
                       char* shown, size_t scap, char* msg, size_t mcap) {
    return mcp_files_check(p, in, write ? MCP_ACCESS_WRITE : MCP_ACCESS_READ, abs, cap, shown, scap, msg, mcap) == MCP_PATH_OK;
}

static bool asset_path(const McpFilesPolicy* p, const char* in, bool write, bool folder, char* disk, char* vp,
                       char* msg, size_t cap) {
    if (!in || strlen(in) >= ASSET_PATH ||
        (strncmp(in, "/Content/", 9) && (!folder || strcmp(in, "/Content"))))
        return snprintf(msg, cap, "Use a virtual path under /Content."), false;
    if (!check_path(p, in, write, disk, MCP_PATH_MAX, vp, ASSET_PATH, msg, cap)) return false;
    if (strncmp(vp, "/Content/", 9) && (!folder || strcmp(vp, "/Content")))
        return snprintf(msg, cap, "The path must resolve inside Content."), false;
    return true;
}

static bool extension(const char* path, const char* expected) {
    const char* dot = strrchr(path, '.');
    return dot && !_stricmp(dot, expected);
}

static bool mcp_level_path(const char* path, bool write, char* disk, size_t cap, char* msg, size_t mcap) {
    McpFilesPolicy p;
    char shown[MCP_PATH_MAX];
    if (!mcp_files_snapshot(&p)) return snprintf(msg, mcap, "Cannot resolve the project roots."), false;
    if (!check_path(&p, path, write, disk, cap, shown, sizeof shown, msg, mcap)) return false;
    if (strncmp(shown, "/Content/", 9) || !extension(shown, ".rlevel"))
        return snprintf(msg, mcap, "Use a .rlevel path inside /Content."), false;
    return true;
}

static bool same_path(const char* a, const char* b) {
    for (; *a && *b; a++, b++) {
        unsigned char ca = (unsigned char)(*a == '\\' ? '/' : *a);
        unsigned char cb = (unsigned char)(*b == '\\' ? '/' : *b);
#ifdef _WIN32
        if (tolower(ca) != tolower(cb)) return false;
#else
        if (ca != cb) return false;
#endif
    }
    return *a == *b;
}

static bool io_guard(void* state, const char* path, bool write) {
    const McpEditorIo* io = state;
    char abs[MCP_PATH_MAX];
    // Importers use disk paths. Requiring the canonical spelling also prevents an
    // indirect dependency or output from following a link to another asset.
    return check_path(&io->policy, path, write, abs, sizeof abs, NULL, 0, NULL, 0) && same_path(path, abs);
}

static FILE* io_open(void* state, const char* path, const char* mode) {
    const McpEditorIo* io = state;
    return mcp_files_open_stream(&io->policy, path, mode);
}

static void io_release(void* state) {
    McpEditorIo* io = state;
    if (!--io->refs) free(io);
}

static McpEditorIo* io_new(McpCall* c) {
    McpEditorIo* io = calloc(1, sizeof *io);
    if (!io || !mcp_files_snapshot(&io->policy)) {
        free(io);
        mcp_fail(c, "Cannot resolve the project roots.");
        return NULL;
    }
    io->refs = 1;
    c->mod_state = io;
    c->mod_free = io_release;
    return io;
}

struct McpEditorIo* mcp_editor_import_retain(void) {
    void* user;
    if (re_path_guard_get(&user) != io_guard) return NULL;
    McpEditorIo* io = user;
    if (!io->track_import) return NULL;
    io->refs++;
    io->pending++;
    return io;
}

static _Thread_local bool importing_in_scope;

void mcp_editor_import_begin(McpEditorIo* io) {
    if (!io) return;
    void* user;
    importing_in_scope = re_path_guard_get(&user) == io_guard && user == io;
    if (!importing_in_scope) re_path_guard_set(io_guard, io_open, io);
}

void mcp_editor_import_end(McpEditorIo* io) {
    if (io && !importing_in_scope) re_path_guard_set(NULL, NULL, NULL);
    importing_in_scope = false;
}

void mcp_editor_import_done(McpEditorIo* io, bool ok) {
    if (!io) return;
    io->pending--;
    if (!ok) io->failed++;
    io_release(io);
}

static const char* arg_string(const JsonValue* value) {
    return value && value->type == JSON_STRING && strlen(value->str) == value->count ? value->str : NULL;
}

static bool result_error(McpCall* c, const char* msg) {
    mcp_fail(c, "%s", msg);
    return true;
}

static bool ack(McpCall* c, const char* key, const char* value) {
    jw_obj_begin(&c->body);
    jw_kbool(&c->body, "ok", true);
    if (key) jw_kstr(&c->body, key, value);
    jw_obj_end(&c->body);
    return true;
}

static bool existing_asset(const McpFilesPolicy* p, const char* in, bool write, char* disk, char* vp,
                           char* msg, size_t cap) {
    bool dir;
    if (!asset_path(p, in, write, false, disk, vp, msg, cap)) return false;
    if (!re_file_stat(disk, NULL, NULL, &dir) || dir || strrchr(vp, '/')[1] == '.')
        return snprintf(msg, cap, "Choose an existing asset file under /Content."), false;
    return true;
}

static bool import_one(McpCall* c, McpEditorIo* io, const char* input, char* out, char* msg, size_t cap) {
    if (!input) return snprintf(msg, cap, "Each source must be a path string."), false;
    const McpFilesPolicy* p = &io->policy;
    char src[MCP_PATH_MAX], disk[MCP_PATH_MAX], folder[ASSET_PATH], vp[ASSET_PATH], label[MCP_PATH_MAX];
    bool dir;
    if (!check_path(p, input, false, src, sizeof src, NULL, 0, msg, cap) ||
        !asset_path(p, arg_string(json_get(c->args, "folder")), true, true, disk, folder, msg, cap)) return false;
    if (!re_file_stat(src, NULL, NULL, &dir)) return snprintf(msg, cap, "Source does not exist."), false;
    bool place = json_get_bool(c->args, "place", false);
    bool overwrite = json_get_bool(c->args, "overwrite", false);
    if (!dir) {
        if (!content_import_destination(src, folder, vp, sizeof vp))
            return snprintf(msg, cap, "Invalid import destination."), false;
        if (!asset_path(p, vp, true, false, disk, label, msg, cap)) return false;
        if (overwrite && re_file_stat(disk, NULL, NULL, NULL) && !mcp_files_tree_allowed(p, disk, MCP_ACCESS_WRITE))
            return snprintf(msg, cap, "Destination has protected entries or links."), false;
        return content_import_to(src, folder, place, overwrite, out, ASSET_PATH, msg, cap);
    }

    const char* name = strrchr(src, '\\');
    if (!name) name = strrchr(src, '/');
    if (!name || snprintf(vp, sizeof vp, "%s/%s", folder, name + 1) >= (int)sizeof vp)
        return snprintf(msg, cap, "Folder path is too long."), false;
    if (!asset_path(p, vp, true, true, disk, out, msg, cap)) return false;
    if (!mcp_files_tree_allowed(p, src, MCP_ACCESS_READ))
        return snprintf(msg, cap, "Source folder has protected entries or links."), false;
    if (re_file_stat(disk, NULL, NULL, NULL) &&
        (!overwrite || !mcp_files_tree_allowed(p, disk, MCP_ACCESS_WRITE)))
        return snprintf(msg, cap, "Destination exists or contains protected entries."), false;
    bool ok = content_import_folder_checked(src, folder, place, overwrite);
    snprintf(msg, cap, "%s", ok ? "Folder imported." : "Could not import the folder.");
    return ok;
}

static bool reimport_one(McpEditorIo* io, const char* input, char* out, char* msg, size_t cap) {
    char src[MCP_PATH_MAX], disk[MCP_PATH_MAX], owner[ASSET_PATH], shown[ASSET_PATH];
    bool converted;
    if (!existing_asset(&io->policy, input, true, disk, out, msg, cap)) return false;
    if (!content_source_of(out, src, sizeof src, &converted, owner, sizeof owner)) {
        const SkelMesh* mesh = extension(out, ".rskm") ? anim_mesh_load(out) : NULL;
        if (!mesh || !mesh->source[0]) return snprintf(msg, cap, "No source recorded for this asset."), false;
        snprintf(src, sizeof src, "%s", mesh->source);
        snprintf(owner, sizeof owner, "%s", out);
        *strrchr(owner, '/') = 0;
        converted = true;
        if (!check_path(&io->policy, src, false, disk, sizeof disk, NULL, 0, msg, cap) ||
            !asset_path(&io->policy, owner, true, true, disk, shown, msg, cap) ||
            !mcp_files_tree_allowed(&io->policy, disk, MCP_ACCESS_WRITE)) return false;
        return content_run_importer(src, owner, msg, cap);
    }
    if (!check_path(&io->policy, src, false, disk, sizeof disk, NULL, 0, msg, cap) ||
        !asset_path(&io->policy, owner, true, converted, disk, shown, msg, cap)) return false;
    if (converted && !mcp_files_tree_allowed(&io->policy, disk, MCP_ACCESS_WRITE))
        return snprintf(msg, cap, "Import destination has protected entries or links."), false;
    bool ok = content_reimport_any(out, false);
    snprintf(msg, cap, "%s", ok ? "Reimported asset." : "Source is missing or the reimport failed.");
    return ok;
}

typedef struct ImportList {
    JsonWriter* writer;
    const char* dir;
    unsigned* count;
    int depth;
} ImportList;

static void import_list_entry(void* state, const ReDirEntry* entry) {
    const ImportList* list = state;
    char vp[ASSET_PATH];
    if (*list->count >= MAX_ITEMS || entry->name[0] == '.' ||
        snprintf(vp, sizeof vp, "%s/%s", list->dir, entry->name) >= (int)sizeof vp) return;
    if (entry->is_dir && list->depth < 16) {
        char disk[MCP_PATH_MAX];
        snprintf(disk, sizeof disk, "%s%s", content_root(), vp + 8);
        ImportList child = { list->writer, vp, list->count, list->depth + 1 };
        re_dir_walk(disk, import_list_entry, &child);
    } else if (!entry->is_dir) {
        jw_str(list->writer, vp);
        (*list->count)++;
    }
}

static void import_output(McpCall* c, McpEditorIo* io) {
    char disk[MCP_PATH_MAX];
    snprintf(disk, sizeof disk, "%s%s", content_root(), io->item + 8);
    jw_key(&c->body, "assets");
    jw_arr_begin(&c->body);
    re_path_guard_set(io_guard, io_open, io);
    bool dir;
    if (re_file_stat(disk, NULL, NULL, &dir)) {
        if (dir) {
            unsigned count = 0;
            ImportList list = { &c->body, io->item, &count, 0 };
            re_dir_walk(disk, import_list_entry, &list);
        } else jw_str(&c->body, io->item);
    }
    re_path_guard_set(NULL, NULL, NULL);
    jw_arr_end(&c->body);
}

static bool asset_import_run(McpCall* c, Editor* ed, double now) {
    (void)now;
    bool importing = !strcmp(c->name, "asset_import");
    const JsonValue* list = json_get(c->args, importing ? "sources" : "assets");
    size_t count = json_len(list);
    if (!c->stage) {
        if (ed->playing) return result_error(c, "Stop playing first.");
        if (!count || count > MAX_ITEMS) return result_error(c, "Supply 1 to 128 paths.");
        McpEditorIo* io = io_new(c);
        if (!io) return true;
        io->track_import = true;
        jw_obj_begin(&c->body);
        jw_key(&c->body, "results");
        jw_arr_begin(&c->body);
        c->stage = 1;
    }
    McpEditorIo* io = c->mod_state;
    if (io->pending) return false;
    if (c->stage == 2) {
        const char* input = arg_string(json_at(list, io->next));
        bool ok = io->item_ok && !io->failed;
        jw_obj_begin(&c->body);
        if (input) jw_kstr(&c->body, "input", input);
        jw_kbool(&c->body, "ok", ok);
        if (io->item[0]) jw_kstr(&c->body, "path", io->item);
        if (ok && importing) import_output(c, io);
        jw_kstr(&c->body, ok ? "message" : "error", io->failed ? "A background importer failed; see Import Report." : io->message);
        jw_obj_end(&c->body);
        if (!ok) c->is_error = true;
        io->next++;
        c->stage = 1;
    }
    if (io->next == count || mcp_call_abandoned(c)) {
        jw_arr_end(&c->body);
        jw_obj_end(&c->body);
        return true;
    }
    McpFilesPolicy current;
    if (ed->playing || !mcp_files_snapshot(&current) || !same_path(current.project, io->policy.project))
        return result_error(c, "The editor changed projects or started playing during import.");
    io->policy = current;
    io->failed = 0;
    io->item[0] = io->message[0] = 0;
    const char* input = arg_string(json_at(list, io->next));
    re_path_guard_set(io_guard, io_open, io);
    io->item_ok = importing ? import_one(c, io, input, io->item, io->message, sizeof io->message)
                            : reimport_one(io, input, io->item, io->message, sizeof io->message);
    re_path_guard_set(NULL, NULL, NULL);
    c->stage = 2;
    return false;
}

static const char* const make_names[CM_COUNT] = {
    [CM_IK_RIG] = "ik_rig", [CM_PHYSICS_ASSET] = "physics_asset", [CM_RAGDOLL] = "ragdoll",
    [CM_ANIM_BLUEPRINT] = "anim_blueprint", [CM_SKELETON] = "skeleton", [CM_BLUEPRINT] = "blueprint",
    [CM_PHYSICS_ACTOR] = "physics_actor", [CM_LODS] = "lods", [CM_CLOTH] = "cloth", [CM_VEHICLE] = "vehicle",
    [CM_SOFT_BODY] = "soft_body", [CM_MATERIAL_INSTANCE] = "material_instance", [CM_MATERIAL] = "material",
    [CM_LIGHT_FUNCTION] = "light_function", [CM_MONTAGE] = "montage", [CM_BLEND_SPACE] = "blend_space",
    [CM_IK_RETARGETER] = "ik_retargeter", [CM_POSE_ASSET] = "pose_asset",
};

static const char* const kind_names[ASSET_KIND_COUNT] = {
    [ASSET_FOLDER] = "folder", [ASSET_BASIC_SHAPE] = "basic_shape", [ASSET_RASSET] = "rasset",
    [ASSET_LEVEL] = "level", [ASSET_TEXTURE_SOURCE] = "texture_source", [ASSET_SOUND_SOURCE] = "sound_source",
    [ASSET_MESH_SOURCE] = "mesh_source", [ASSET_BLUEPRINT] = "blueprint", [ASSET_BP_STRUCT] = "struct",
    [ASSET_BP_ENUM] = "enum", [ASSET_BP_INTERFACE] = "interface", [ASSET_DATA_ASSET] = "data_asset",
    [ASSET_MATERIAL] = "material", [ASSET_MATERIAL_INSTANCE] = "material_instance",
    [ASSET_SKELETAL_MESH] = "skeletal_mesh", [ASSET_ANIMATION] = "animation", [ASSET_ANIM_MONTAGE] = "anim_montage",
    [ASSET_STATIC_MESH] = "static_mesh", [ASSET_BEHAVIOR_TREE] = "behavior_tree", [ASSET_BRAIN] = "brain",
    [ASSET_INPUT_ACTION] = "input_action", [ASSET_INPUT_CONTEXT] = "input_context",
    [ASSET_MACRO_LIB] = "macro_library", [ASSET_LEVEL_SEQUENCE] = "level_sequence",
    [ASSET_SOUND_WAVE] = "sound_wave", [ASSET_SOUND_CUE] = "sound_cue", [ASSET_SOUND_ATTENUATION] = "sound_attenuation",
    [ASSET_SOUND_CLASS] = "sound_class", [ASSET_SOUND_MIX] = "sound_mix", [ASSET_SOUND_CONCURRENCY] = "sound_concurrency",
    [ASSET_SUBMIX] = "submix", [ASSET_SCRIPT] = "script", [ASSET_PARTICLE_SYSTEM] = "particle_system",
    [ASSET_IK_RIG] = "ik_rig", [ASSET_PHYSICS_ASSET] = "physics_asset", [ASSET_VEHICLE] = "vehicle",
    [ASSET_DIALOGUE] = "dialogue", [ASSET_QUEST] = "quest", [ASSET_METASOUND] = "metasound",
    [ASSET_PHYS_MATERIAL] = "physical_material", [ASSET_CAMERA_SHAKE] = "camera_shake", [ASSET_PCG_GRAPH] = "pcg_graph",
    [ASSET_STATE_TREE] = "state_tree", [ASSET_EQS_QUERY] = "eqs_query", [ASSET_OTHER] = "other",
};

static int find_name(const char* key, const char* const* names, size_t n) {
    for (size_t i = 0; key && i < n; i++)
        if (names[i] && !strcmp(key, names[i])) return (int)i;
    return -1;
}

static bool create_list(McpCall* c) {
    jw_obj_begin(&c->body);
    jw_key(&c->body, "kinds");
    jw_arr_begin(&c->body);
    for (int i = 0; i < ASSET_KIND_COUNT; i++)
        if (content_new_extension((AssetKind)i)) jw_str(&c->body, kind_names[i]);
    jw_arr_end(&c->body);
    jw_key(&c->body, "makes");
    jw_arr_begin(&c->body);
    for (int i = 0; i < CM_COUNT; i++) jw_str(&c->body, make_names[i]);
    jw_arr_end(&c->body);
    jw_obj_end(&c->body);
    return true;
}

static bool asset_create_run(McpCall* c, Editor* ed, double now) {
    (void)now;
    if (json_get_bool(c->args, "list", false)) return create_list(c);
    if (ed->playing) return result_error(c, "Stop playing first.");
    McpEditorIo* io = io_new(c);
    if (!io) return true;
    char disk[MCP_PATH_MAX], vp[ASSET_PATH], dest[ASSET_PATH], out[ASSET_PATH], msg[512];
    const JsonValue* duplicate = json_get(c->args, "duplicate");
    const JsonValue* from = json_get(c->args, "from");
    const JsonValue* kind = json_get(c->args, "kind");
    const JsonValue* folder = json_get(c->args, "folder");
    if ((duplicate != NULL) + (from != NULL) + (kind != NULL) != 1)
        return result_error(c, "Choose one of kind, from or duplicate.");
    if (folder && !asset_path(&io->policy, arg_string(folder), true, true, disk, dest, msg, sizeof msg))
        return result_error(c, msg);
    bool ok;
    re_path_guard_set(io_guard, io_open, io);
    if (duplicate || from) {
        ok = existing_asset(&io->policy, arg_string(duplicate ? duplicate : from), false, disk, vp, msg, sizeof msg);
        if (ok && duplicate) {
            ok = content_duplicate(vp, out, sizeof out);
            snprintf(msg, sizeof msg, "Could not duplicate the asset.");
        } else if (ok) {
            int make = find_name(arg_string(json_get(c->args, "make")), make_names, COUNT(make_names));
            ok = make >= 0 && content_make(vp, make, folder ? dest : NULL, out, sizeof out, msg, sizeof msg);
            if (make < 0) snprintf(msg, sizeof msg, "Use asset_create with list:true to see valid makes.");
        }
    } else {
        int k = find_name(arg_string(kind), kind_names, COUNT(kind_names));
        const char* name = arg_string(json_get(c->args, "name"));
        ok = k >= 0 && name && content_new_asset((AssetKind)k, folder ? dest : "/Content", name, out, sizeof out, msg, sizeof msg);
        if (k < 0 || !name) snprintf(msg, sizeof msg, "Supply kind and name. Use list:true for supported kinds.");
    }
    re_path_guard_set(NULL, NULL, NULL);
    return ok ? ack(c, "path", out) : result_error(c, msg);
}



static bool references_ready(McpCall* c, double now) {
    if (refs_ready()) return true;
    refs_request();
    if (!c->stage) c->stage = 1, c->t_until = now + 8.0;
    return false;
}

static void write_refs(JsonWriter* w, const McpFilesPolicy* p, const char* key, const char** refs, int n) {
    jw_key(w, key);
    jw_arr_begin(w);
    for (int i = 0; i < n; i++) {
        char abs[MCP_PATH_MAX];
        if (check_path(p, refs[i], false, abs, sizeof abs, NULL, 0, NULL, 0)) jw_str(w, refs[i]);
    }
    jw_arr_end(w);
}

static bool asset_info_run(McpCall* c, Editor* ed, double now) {
    if (!references_ready(c, now))
        return now >= c->t_until ? result_error(c, "Reference index is busy. Try again shortly.") : false;
    McpEditorIo* io = io_new(c);
    if (!io) return true;
    char disk[MCP_PATH_MAX], vp[ASSET_PATH], msg[512], source[MCP_PATH_MAX], shown[MCP_PATH_MAX];
    uint64_t size;
    int64_t mtime;
    const JsonValue* asset = json_get(c->args, "asset");
    if (!existing_asset(&io->policy, arg_string(asset), false, disk, vp, msg, sizeof msg))
        return result_error(c, msg);
    if (!re_file_stat(disk, &size, &mtime, NULL)) return result_error(c, "Asset disappeared.");
    AssetKind kind = content_kind_of(vp);
    jw_obj_begin(&c->body);
    jw_kstr(&c->body, "path", vp);
    jw_kstr(&c->body, "kind", kind_names[kind]);
    jw_kint(&c->body, "size", (int64_t)size);
    jw_kint(&c->body, "mtime", mtime);
    jw_kbool(&c->body, "used_in_open_level", editor_level_uses_asset(vp));
    jw_kbool(&c->body, "unsaved", editor_docs_asset_unsaved(vp) || (ed->dirty && same_path(ed->level_path, disk)));
    re_path_guard_set(io_guard, io_open, io);
    bool has_source = content_source_of(vp, source, sizeof source, NULL, NULL, 0);
    re_path_guard_set(NULL, NULL, NULL);
    char src_disk[MCP_PATH_MAX];
    if (has_source && check_path(&io->policy, source, false, src_disk, sizeof src_disk, shown, sizeof shown, NULL, 0))
        jw_kstr(&c->body, "source", shown);
    else jw_kstr(&c->body, "source", "");
    if (has_source) jw_kbool(&c->body, "source_recorded", true);
    const char* refs[MAX_REFS];
    int n = refs_dependencies(vp, refs, MAX_REFS);
    write_refs(&c->body, &io->policy, "dependencies", refs, n);
    n = refs_referencers(vp, refs, MAX_REFS);
    write_refs(&c->body, &io->policy, "referencers", refs, n);
    jw_obj_end(&c->body);
    return true;
}

bool mcp_editor_can_open(Editor* ed, bool discard, char* msg, size_t cap) {
    if (ed->playing) return snprintf(msg, cap, "Stop playing first."), false;
    if (discard) return true;
    char names[1024];
    int n = editor_docs_unsaved(names, sizeof names);
    if (ed->dirty || n)
        return snprintf(msg, cap, "Unsaved changes. Save them or set discard_changes:true. %s%s",
                        ed->dirty ? "Level: unsaved. " : "", names), false;
    return true;
}

bool mcp_level_run(const JsonValue* args, Editor* ed, double now, char* msg, size_t cap) {
    const char* action = json_get_str(args, "action", "");
    const JsonValue* path_arg = json_get(args, "path");
    const char* path = arg_string(path_arg);
    bool save = !strcmp(action, "save"), create = !strcmp(action, "new");
    if (ed->playing) return snprintf(msg, cap, "Stop playing first."), false;
    if ((path_arg && (!path || strncmp(path, "/Content/", 9))) || (!path_arg && !save))
        return snprintf(msg, cap, "Specify a /Content/.../Name.rlevel path."), false;
    if (!path_arg) path = ed->level_path;
    if (!path[0]) return snprintf(msg, cap, "Use level save with a path first."), false;
    if (!save && !mcp_editor_can_open(ed, json_get_bool(args, "discard_changes", false), msg, cap)) return false;
    McpEditorIo io;
    char disk[MCP_PATH_MAX], shown[ASSET_PATH], dir[MCP_PATH_MAX];
    if (!mcp_files_snapshot(&io.policy)) return snprintf(msg, cap, "Cannot resolve the project roots."), false;
    if (!check_path(&io.policy, path, save || create, disk, sizeof disk, shown, sizeof shown, msg, cap)) return false;
    if (strncmp(shown, "/Content/", 9) || !extension(shown, ".rlevel") || strlen(disk) >= sizeof ed->level_path)
        return snprintf(msg, cap, "Use a .rlevel path inside /Content."), false;
    snprintf(dir, sizeof dir, "%s", disk);
    char* slash = strrchr(dir, '\\');
    if (!slash) slash = strrchr(dir, '/');
    *slash = 0;
    re_path_guard_set(io_guard, io_open, &io);
    bool ok;
    if (create) {
        char* name = strrchr(shown, '/');
        *name++ = 0;
        *strrchr(name, '.') = 0;
        char made[ASSET_PATH];
        ok = content_new_asset(ASSET_LEVEL, shown, name, made, sizeof made, msg, cap) && editor_open_level(ed, disk, now);
    } else if (save) ok = re_make_dirs(dir) && editor_save_level(ed, disk, now);
    else ok = editor_open_level(ed, disk, now);
    re_path_guard_set(NULL, NULL, NULL);
    if (!ok && (!create || !msg[0])) snprintf(msg, cap, "Could not %s the level.", action);
    return ok;
}

static bool asset_open_run(McpCall* c, Editor* ed, double now) {
    McpEditorIo* io = io_new(c);
    if (!io) return true;
    char disk[MCP_PATH_MAX], vp[ASSET_PATH], msg[1200];
    if (ed->playing) return result_error(c, "Stop playing first.");
    if (!existing_asset(&io->policy, arg_string(json_get(c->args, "asset")), false, disk, vp, msg, sizeof msg))
        return result_error(c, msg);
    bool level = extension(vp, ".rlevel");
    if (level && !mcp_editor_can_open(ed, json_get_bool(c->args, "discard_changes", false), msg, sizeof msg))
        return result_error(c, msg);
    re_path_guard_set(io_guard, io_open, io);
    bool ok = level ? editor_open_level(ed, disk, now) : content_try_open_asset(vp);
    re_path_guard_set(NULL, NULL, NULL);
    return ok ? ack(c, "path", vp) : result_error(c, "The asset could not be opened in an editor.");
}

typedef struct TrashAnswer {
    McpCall* call;
    const McpFilesPolicy* policy;
} TrashAnswer;

static bool trash_asset(void* state, const char* path) {
    const TrashAnswer* t = state;
    return mcp_files_trash_asset(t->call, t->policy, path);
}

static bool asset_change_run(McpCall* c, Editor* ed, double now) {
    if (ed->playing) return result_error(c, "Stop playing first.");
    bool move = !strcmp(c->name, "asset_move");
    const JsonValue* list = json_get(c->args, move ? "moves" : "assets");
    size_t count = json_len(list);
    bool force = json_get_bool(c->args, "force", false);
    if (!count || count > MAX_ITEMS) return result_error(c, "Supply 1 to 128 assets.");
    if (!references_ready(c, now))
        return now >= c->t_until ? result_error(c, "Reference index is busy. Try again shortly.") : false;
    McpEditorIo* io = io_new(c);
    if (!io) return true;
    jw_obj_begin(&c->body);
    jw_key(&c->body, "results");
    jw_arr_begin(&c->body);
    for (size_t i = 0; i < count; i++) {
        const JsonValue* entry = json_at(list, i);
        const char* from = arg_string(move ? json_get(entry, "from") : entry);
        const char* to = move ? arg_string(json_get(entry, "to")) : NULL;
        char disk[MCP_PATH_MAX], vp[ASSET_PATH], dest[ASSET_PATH], msg[512];
        jw_obj_begin(&c->body);
        if (from) jw_kstr(&c->body, "from", from);
        if (to) jw_kstr(&c->body, "to", to);
        bool ok = existing_asset(&io->policy, from, true, disk, vp, msg, sizeof msg);
        if (ok && (same_path(disk, ed->level_path) || editor_docs_asset_unsaved(vp))) {
            snprintf(msg, sizeof msg, "Close the current level or save this asset's pending edits first.");
            ok = false;
        }
        if (ok) {
            const char* refs[MAX_REFS];
            int n = refs_referencers(vp, refs, MAX_REFS);
            bool used = editor_level_uses_asset(vp);
            jw_kbool(&c->body, "used_in_open_level", used);
            write_refs(&c->body, &io->policy, "referencers", refs, n);
            if (move) {
                const char* ext = strrchr(vp, '.');
                ok = asset_path(&io->policy, to, true, false, disk, dest, msg, sizeof msg);
                if (ok && (!ext || !extension(dest, ext))) {
                    snprintf(msg, sizeof msg, "Keep the asset's original extension.");
                    ok = false;
                }
                if (ok) {
                    editor_docs_close_asset(ed, vp);
                    re_path_guard_set(io_guard, io_open, io);
                    ok = content_move_asset(vp, dest, msg, sizeof msg);
                    re_path_guard_set(NULL, NULL, NULL);
                    if (ok && (n || used)) jw_kstr(&c->body, "warning", "Blueprint classes follow where supported. Other references may need repair; no redirector is created.");
                }
            } else if ((n || used) && !force) {
                snprintf(msg, sizeof msg, "Asset is referenced. Repair the references or use force:true.");
                ok = false;
            } else {
                editor_docs_close_asset(ed, vp);
                jw_key(&c->body, "trash");
                jw_arr_begin(&c->body);
                TrashAnswer answer = { c, &io->policy };
                ok = content_delete_asset(vp, trash_asset, &answer, msg, sizeof msg);
                jw_arr_end(&c->body);
            }
        }
        jw_kbool(&c->body, "ok", ok);
        jw_kstr(&c->body, ok ? "message" : "error", msg);
        jw_obj_end(&c->body);
        if (!ok) c->is_error = true;
    }
    jw_arr_end(&c->body);
    jw_obj_end(&c->body);
    return true;
}

static bool save_current(Editor* ed, double now, char* msg, size_t cap) {
    if (ed->playing) return snprintf(msg, cap, "Stop playing first."), false;
    if (!ed->level_path[0]) return snprintf(msg, cap, "Use level save with a path first."), false;
    char disk[MCP_PATH_MAX];
    if (!mcp_level_path(ed->level_path, true, disk, sizeof disk, msg, cap)) return false;
    McpEditorIo io;
    if (!mcp_files_snapshot(&io.policy)) return snprintf(msg, cap, "Cannot resolve the project roots."), false;
    re_path_guard_set(io_guard, io_open, &io);
    bool ok = editor_save_all_checked(ed, now);
    re_path_guard_set(NULL, NULL, NULL);
    if (!ok) snprintf(msg, cap, "Some changes could not be saved.");
    return ok;
}

static bool save_all_run(McpCall* c, Editor* ed, double now) {
    char msg[512];
    return save_current(ed, now, msg, sizeof msg) ? ack(c, NULL, NULL) : result_error(c, msg);
}



enum { KEY_BOOL, KEY_INT, KEY_FLOAT, KEY_STRING, KEY_ARRAY, KEY_UINT };
#define KEY(k, t, field, low, high, lock) \
    { k, t, offsetof(ProjectSettings, field), sizeof(((ProjectSettings*)0)->field), low, high, lock }
#define PB(k, f) KEY(k, KEY_BOOL, f, 0, 0, false)
#define PS(k, f) KEY(k, KEY_STRING, f, 0, 0, false)
#define PL(k, f) KEY(k, KEY_STRING, f, 0, 0, true)
#define PI(k, f, a, b) KEY(k, KEY_INT, f, a, b, false)
#define PU(k, f, a, b) KEY(k, KEY_UINT, f, a, b, false)
#define PF(k, f, a, b) KEY(k, KEY_FLOAT, f, a, b, false)
#define PA(k, f, a, b) KEY(k, KEY_ARRAY, f, a, b, false)

static const McpProjectKey project_keys[] = {
    PS("name", name),
    PS("company", company),
    PS("version", version),
    PS("description", description),
    PS("editor_startup_map", editor_startup_map),
    PS("game_default_map", game_default_map),
    PS("game_mode", game_mode),
    PS("default_pawn", default_pawn),
    PS("player_controller", player_controller),
    PS("hud", hud),
    PS("game_state", game_state),
    PS("player_state", player_state),
    PS("game_instance", game_instance),
    PF("gravity_z", gravity_z, 0, 100000),
    PI("max_substeps", max_substeps, 1, 16),
    PI("solver_substeps", solver_substeps, 1, 8),
    PI("physics_rate", physics_rate, 30, 240),
    PI("key_forward", key_forward, -1, 348),
    PI("key_back", key_back, -1, 348),
    PI("key_left", key_left, -1, 348),
    PI("key_right", key_right, -1, 348),
    PI("key_jump", key_jump, -1, 348),
    PF("mouse_sensitivity", mouse_sensitivity, 0, 10),
    PB("invert_mouse_y", invert_mouse_y),
    PS("default_imc", default_imc),
    PI("game_scalability", game_scalability, 0, 4),
    PB("ray_tracing", ray_tracing),
    PI("audio_max_channels", audio_max_channels, 8, 256),
    PB("audio_binaural", audio_binaural),
    PF("audio_master_volume", audio_master_volume, 0, 1),
    PS("android_package", android_package),
    PL("android_keystore", android_keystore),
    PL("android_key_alias", android_key_alias),
    PL("android_key_pass_file", android_key_pass_file),
    PI("android_orientation", android_orientation, 0, 2),
    PI("android_version_code", android_version_code, 1, 2100000000),
    PB("android_touch_controls", android_touch_controls),
    PB("android_ar", android_ar),
    PB("android_ar_occlusion", android_ar_occlusion),
    PI("android_quality", android_quality, 0, 3),
    PI("android_target_fps", android_target_fps, 0, 120),
    PB("android_dynamic_res", android_dynamic_res),
    PF("android_content_scale", android_content_scale, 0, 2),
    PB("android_auto_version", android_auto_version),
    PS("android_icon_bg", android_icon_bg),
    PS("android_privacy_url", android_privacy_url),
    PB("pause_menu", pause_menu),
    PS("pause_menu_widget", pause_menu_widget),
    PS("pie_pause_key", pie_pause_key),
    PS("main_menu_map", main_menu_map),
    PS("save_game_class", save_game_class),
    PF("autosave_interval", autosave_interval, 0, 86400),
    PI("autosave_slots", autosave_slots, 1, 100),
    PB("autosave_on_level", autosave_on_level),
    PB("save_thumbnail", save_thumbnail),
    PI("render_mode", render_mode, 0, 1),
    PB("game_path_tracing", game_path_tracing),
    PB("static_lighting", static_lighting),
    PB("auto_exposure", auto_exposure),
    PI("upscaler", upscaler, 0, 3),
    PI("upscale_mode", upscale_mode, 0, 5),
    PI("render_style", render_style, 0, 3),
    PI("stylized_bands", stylized_bands, 2, 16),
    PF("stylized_softness", stylized_softness, 0, 1),
    PF("stylized_saturation", stylized_saturation, 0, 3),
    PA("stylized_shadow_tint", stylized_shadow_tint, 0, 1),
    PF("stylized_outline", stylized_outline, 0, 16),
    PA("stylized_outline_color", stylized_outline_color, 0, 1),
    PF("stylized_outline_depth", stylized_outline_depth, 0, 100),
    PI("stylized_anim_fps", stylized_anim_fps, 0, 120),
    PF("film_grain", film_grain, 0, 2),
    PI("image_denoise", image_denoise, 0, 2),
    PI("shadow_denoise", shadow_denoise, 0, 3),
    PF("video_distortion", video_distortion, 0, 4),
    PF("video_fringe", video_fringe, 0, 4),
    PF("video_halation", video_halation, 0, 4),
    PF("video_vignette", video_vignette, 0, 4),
    PB("vrs", vrs),
    PB("tsr_disocclusion", tsr_disocclusion),
    PB("den_history_fix", den_history_fix),
    PB("async_compute", async_compute),
    PB("dynamic_resolution", dyn_res),
    PI("dynamic_resolution_fps", dyn_res_fps, 1, 480),
    PI("dynamic_resolution_min", dyn_res_min, 0, 100),
    PF("exposure_compensation", exposure_compensation, -16, 16),
    PS("window_title", window_title),
    PI("resolution_w", resolution_w, 320, 16384),
    PI("resolution_h", resolution_h, 200, 16384),
    PB("fullscreen", fullscreen),
    PB("vsync", vsync),
    PB("mouse_capture", mouse_capture),
    PB("hdr_output", hdr_output),
    PF("hdr_paper", hdr_paper, 1, 10000),
    PF("hdr_peak", hdr_peak, 1, 10000),
    PS("package_dir", package_dir),
    PB("include_all_assets", include_all_assets),
    PS("game_name", game_name),
    PS("icon", icon),
    PS("copyright", copyright),
    PB("shipping", shipping),
    PI("pak_content_policy", pak_content_policy, 0, 2),
    PI("pak_mods_policy", pak_mods_policy, 0, 2),
    PL("pak_key_path", pak_key_path),
    PS("pak_trust0", pak_trust[0]),
    PS("pak_trust1", pak_trust[1]),
    PS("pak_trust2", pak_trust[2]),
    PS("pak_trust3", pak_trust[3]),
    PI("package_platform", package_platform, -1, 2),
    PS("splash", splash),
    PB("show_intro", show_intro),
    PB("online_steam", online_steam),
    PB("steam_cloud", steam_cloud),
    PU("steam_app_id", steam_app_id, 0, UINT32_MAX),
    PI("net_port", net_port, 0, 65535),
    PI("net_max_players", net_max_players, 2, 64),
    PI("net_tick_rate", net_tick_rate, 10, 120),
    PI("net_budget_kbps", net_budget_kbps, 0, 1000000),
    PF("net_interp_ms", net_interp_ms, 0, 5000),
    PF("net_relevancy_m", net_relevancy_m, 0, 100000),
    PF("emu_latency_ms", emu_latency_ms, 0, 5000),
    PF("emu_jitter_ms", emu_jitter_ms, 0, 5000),
    PF("emu_loss", emu_loss, 0, 100),
    PI("coop_budget_kb", coop_budget_kb, 0, 1000000),
    PI("coop_catchup_kb", coop_catchup_kb, 0, 1000000),
    PB("vr_start", vr.start_in_vr),
    PB("vr_pc", vr.pc),
    PB("vr_quest", vr.quest),
    PI("vr_refresh_hz", vr.refresh_hz, 0, 144),
    PI("vr_tracking", vr.tracking, 0, 1),
    PF("vr_seated_height", vr.seated_height, -FLT_MAX, FLT_MAX),
    PI("vr_locomotion", vr.locomotion, 0, 2),
    PI("vr_turn", vr.turn, 0, 2),
    PF("vr_snap_angle", vr.snap_angle, 0, 180),
    PF("vr_turn_speed", vr.turn_speed, -FLT_MAX, FLT_MAX),
    PF("vr_move_speed", vr.move_speed, -FLT_MAX, FLT_MAX),
    PF("vr_teleport_range", vr.teleport_range, -FLT_MAX, FLT_MAX),
    PF("vr_vignette", vr.vignette, 0, 1),
    PB("vr_hands", vr.hands),
    PB("vr_hand_tracking", vr.hand_tracking),
    PB("vr_laser", vr.laser),
    PB("vr_drag", vr.drag_locomotion),
    PB("vr_physical_hands", vr.physical_hands),
    PB("vr_hand_push", vr.hand_push),
    PB("vr_hand_objects", vr.hand_objects),
    PB("vr_held_collide", vr.held_collide),
    PB("vr_hide_body", vr.hide_body),
    PI("vr_head_collision", vr.head_collision, 0, 2),
    PS("vr_hand_mesh_l", vr.hand_mesh[0]),
    PS("vr_hand_mesh_r", vr.hand_mesh[1]),
    PF("vr_hand_mesh_scale", vr.hand_mesh_scale, -FLT_MAX, FLT_MAX),
    PA("vr_hand_mesh_rot", vr.hand_mesh_rot, -FLT_MAX, FLT_MAX),
    PI("vr_dominant_hand", vr.dominant_hand, 0, 1),
    PI("vr_move_direction", vr.move_direction, 0, 1),
    PF("vr_teleport_fade", vr.teleport_fade, -FLT_MAX, FLT_MAX),
    PB("vr_turn_fade", vr.turn_fade),
    PF("vr_grab_reach", vr.grab_reach, -FLT_MAX, FLT_MAX),
    PB("vr_distance_grab", vr.distance_grab),
    PF("vr_throw_scale", vr.throw_scale, -FLT_MAX, FLT_MAX),
    PF("vr_haptics", vr.haptics, -FLT_MAX, FLT_MAX),
    PF("vr_laser_length", vr.laser_length, -FLT_MAX, FLT_MAX),
    PF("vr_menu_distance", vr.menu_distance, -FLT_MAX, FLT_MAX),
    PF("vr_menu_width", vr.menu_width, -FLT_MAX, FLT_MAX),
    PI("vr_msaa", vr.msaa, 0, 8),
    PI("vr_headroom_fps", vr.headroom_fps, INT_MIN, INT_MAX),
    PB("vr_safety_net", vr.safety_net),
    PI("vr_mirror_mode", vr.mirror_mode, 0, 2),
    PF("vr_spectator_fov", vr.spectator_fov, 1, 179),
    PF("vr_spectator_smooth", vr.spectator_smooth, -FLT_MAX, FLT_MAX),
    PI("vr_grab_gesture", vr.grab_gesture, 0, 3),
    PI("vr_drag_gesture", vr.drag_gesture, 0, 3),
    PI("vr_quality", vr.quality, 0, 4),
    PI("vr_foveation", vr.foveation, 0, 3),
    PB("vr_foveation_dynamic", vr.foveation_dynamic),
    PB("vr_spacewarp", vr.spacewarp),
    PF("vr_render_scale", vr.render_scale, 0.5, 1.5),
    PB("mr_enabled", vr.mr_enabled),
    PB("mr_passthrough", vr.mr_passthrough),
    PI("mr_background", vr.mr_background, 0, 1),
    PF("mr_opacity", vr.mr_opacity, 0, 1),
    PI("mr_style", vr.mr_style, 0, 3),
    PF("mr_brightness", vr.mr_brightness, -100, 100),
    PF("mr_contrast", vr.mr_contrast, -FLT_MAX, FLT_MAX),
    PF("mr_saturation", vr.mr_saturation, -FLT_MAX, FLT_MAX),
    PA("mr_tint", vr.mr_tint, 0, 1),
    PA("mr_edge", vr.mr_edge, 0, 1),
    PF("mr_virtual_opacity", vr.mr_virtual_opacity, 0, 1),
    PB("mr_scene", vr.mr_scene),
    PB("mr_scene_actors", vr.mr_scene_actors),
    PB("mr_room_mesh", vr.mr_room_mesh),
    PB("mr_ask_scan", vr.mr_ask_scan),
    PB("mr_align", vr.mr_align),
    PI("mr_occlusion", vr.mr_occlusion, 0, 2),
    PF("mr_occlusion_soft", vr.mr_occlusion_soft, -FLT_MAX, FLT_MAX),
    PB("mr_hand_removal", vr.mr_hand_removal),
    PF("mr_shadows", vr.mr_shadows, 0, 1),
    PI("mr_light", vr.mr_light, 0, 1),
    PF("mr_ev100", vr.mr_ev100, -FLT_MAX, FLT_MAX),
    PB("mr_windows_real", vr.mr_windows_real),
    PB("mr_hide_floor", vr.mr_hide_floor),
    PB("mr_depth_flip", vr.mr_depth_flip),
    PB("mr_unpremultiplied", vr.mr_unpremultiplied),
    PB("coop_on_0", coop_on[0]), PF("coop_rate_0", coop_rate[0], 0, 240), PI("coop_prio_0", coop_prio[0], 0, 255),
    PB("coop_on_1", coop_on[1]), PF("coop_rate_1", coop_rate[1], 0, 240), PI("coop_prio_1", coop_prio[1], 0, 255),
    PB("coop_on_2", coop_on[2]), PF("coop_rate_2", coop_rate[2], 0, 240), PI("coop_prio_2", coop_prio[2], 0, 255),
    PB("coop_on_3", coop_on[3]), PF("coop_rate_3", coop_rate[3], 0, 240), PI("coop_prio_3", coop_prio[3], 0, 255),
    PB("coop_on_4", coop_on[4]), PF("coop_rate_4", coop_rate[4], 0, 240), PI("coop_prio_4", coop_prio[4], 0, 255),
};

_Static_assert(sizeof(((ProjectSettings*)0)->steam_app_id) == sizeof(uint32_t), "Steam id type");
_Static_assert(sizeof(((ProjectSettings*)0)->vr.mr_edge) == 4 * sizeof(float), "VR color type");
_Static_assert(sizeof(((ProjectSettings*)0)->coop_rate) == 5 * sizeof(float), "Co-op settings size");

const McpProjectKey* mcp_project_keys(int* count) {
    if (count) *count = (int)COUNT(project_keys);
    return project_keys;
}

static bool path_setting(const char* key) {
    return !strcmp(key, "editor_startup_map") || !strcmp(key, "game_default_map") || !strcmp(key, "main_menu_map") ||
           !strcmp(key, "splash") || !strcmp(key, "icon") || !strcmp(key, "vr_hand_mesh_l") || !strcmp(key, "vr_hand_mesh_r");
}

static bool number_in_range(const McpProjectKey* k, const JsonValue* value) {
    return value && value->type == JSON_NUMBER && isfinite(value->num) && value->num >= k->lo && value->num <= k->hi;
}

static bool set_key(const McpProjectKey* k, const JsonValue* value, const McpFilesPolicy* p, char* msg, size_t cap) {
    void* field = (char*)project() + k->offset;
    if (k->locked) return snprintf(msg, cap, "This key is managed by the user in Project Settings."), false;
    snprintf(msg, cap, "Invalid value for %s. Check its type, size and range with project get.", k->key);
    switch (k->type) {
    case KEY_BOOL:
        if (!value || (value->type != JSON_TRUE && value->type != JSON_FALSE)) return false;
        *(bool*)field = value->type == JSON_TRUE;
        break;
    case KEY_INT:
    case KEY_UINT:
        if (!number_in_range(k, value) || trunc(value->num) != value->num) return false;
        if (k->type == KEY_UINT) *(uint32_t*)field = (uint32_t)value->num;
        else *(int*)field = (int)value->num;
        break;
    case KEY_FLOAT:
        if (!number_in_range(k, value)) return false;
        *(float*)field = (float)value->num;
        break;
    case KEY_ARRAY: {
        size_t n = k->size / sizeof(float);
        if (json_len(value) != n) return false;
        for (size_t i = 0; i < n; i++) if (!number_in_range(k, json_at(value, i))) return false;
        for (size_t i = 0; i < n; i++) ((float*)field)[i] = (float)json_at(value, i)->num;
        break;
    }
    case KEY_STRING: {
        const char* str = arg_string(value);
        if (!str || strlen(str) >= k->size) return false;
        char disk[MCP_PATH_MAX], shown[ASSET_PATH];
        if (*str && path_setting(k->key)) {
            if (!asset_path(p, str, false, false, disk, shown, msg, cap) || strlen(shown) >= k->size) return false;
            if (strstr(k->key, "_map") && !extension(shown, ".rlevel"))
                return snprintf(msg, cap, "Maps must use a .rlevel path under /Content."), false;
            str = shown;
        } else if (*str && !strcmp(k->key, "package_dir")) {
            if (!check_path(p, str, true, disk, sizeof disk, NULL, 0, msg, cap) || strlen(disk) >= k->size) return false;
            str = disk;
        }
        strcpy(field, str);
        break;
    }
    }
    return true;
}

static void write_key(JsonWriter* w, const McpProjectKey* k, const McpFilesPolicy* policy) {
    static const char* const types[] = { "boolean", "integer", "number", "string", "array", "integer" };
    const void* field = (const char*)project() + k->offset;
    jw_obj_begin(w);
    jw_kstr(w, "key", k->key);
    jw_kstr(w, "type", types[k->type]);
    jw_kbool(w, "locked", k->locked);
    if (k->lo != k->hi) {
        jw_kfloat(w, "minimum", k->lo);
        jw_kfloat(w, "maximum", k->hi);
    }
    if (k->type == KEY_STRING) {
        const char* s = field;
        if (k->locked) s = *s ? "(set)" : "";
        else if (*s && (path_setting(k->key) || !strcmp(k->key, "package_dir"))) {
            char abs[MCP_PATH_MAX];
            if (!check_path(policy, s, false, abs, sizeof abs, NULL, 0, NULL, 0)) s = "";
        }
        jw_kstr(w, "value", s);
    } else if (k->type == KEY_ARRAY) jw_kfloats(w, "value", field, (int)(k->size / sizeof(float)));
    else if (k->type == KEY_BOOL) jw_kbool(w, "value", *(const bool*)field);
    else if (k->type == KEY_INT) jw_kint(w, "value", *(const int*)field);
    else if (k->type == KEY_UINT) jw_kint(w, "value", *(const uint32_t*)field);
    else jw_kfloat(w, "value", *(const float*)field);
    jw_obj_end(w);
}

static bool project_info(McpCall* c, Editor* ed) {
    char names[2048], root[MCP_PATH_MAX], level[MCP_PATH_MAX], msg[256];
    int n = editor_docs_unsaved(names, sizeof names);
    project_root(root, sizeof root);
    bool open = project_file()[0] != 0;
    bool in_scope = open && ed->level_path[0] &&
                    mcp_level_path(ed->level_path, false, level, sizeof level, msg, sizeof msg);
    jw_obj_begin(&c->body);
    jw_kbool(&c->body, "open", open);
    jw_kstr(&c->body, "name", open ? project()->name : "");
    jw_kstr(&c->body, "file", project_file());
    jw_kstr(&c->body, "root", open ? root : "");
    jw_kstr(&c->body, "content", open ? content_root() : "");
    jw_kstr(&c->body, "level", in_scope ? level : "");
    jw_kbool(&c->body, "unsaved", n || ed->dirty);
    jw_kbool(&c->body, "level_unsaved", ed->dirty);
    jw_kstr(&c->body, "unsaved_assets", names);
    jw_obj_end(&c->body);
    return true;
}

static bool save_project(const McpFilesPolicy* p, char* msg, size_t cap) {
    char disk[MCP_PATH_MAX];
    if (!check_path(p, project_file(), true, disk, sizeof disk, NULL, 0, msg, cap) || !same_path(disk, project_file()))
        return false;
    if (!project_save(NULL)) return snprintf(msg, cap, "Could not save the project file."), false;
    return true;
}

static bool recent_path(const McpFilesPolicy* p, const char* path, char* abs, size_t cap) {
    char (*recent)[600] = malloc(64 * sizeof *recent);
    if (!recent) return false;
    int n = project_recent(recent, 64);
    bool ok = false;
    for (int i = 0; i < n; i++) {
        if (!same_path(recent[i], path)) continue;
        char* slash = strrchr(recent[i], '\\');
        char* forward = strrchr(recent[i], '/');
        if (!slash || (forward && forward > slash)) slash = forward;
        if (slash) {
            *slash = 0;
            ok = mcp_files_check_under(p, recent[i], path, MCP_ACCESS_READ, abs, cap);
        }
        break;
    }
    free(recent);
    return ok;
}

static bool mcp_editor_project_safe(const McpFilesPolicy* policy, const char* target, char* msg, size_t cap) {
    char root[MCP_PATH_MAX], path[MCP_PATH_MAX], checked[MCP_PATH_MAX];
    snprintf(root, sizeof root, "%s", target);
    char* slash = strrchr(root, '\\');
    if (!slash) slash = strrchr(root, '/');
    if (!slash) return snprintf(msg, cap, "Invalid project directory."), false;
    *slash = 0;
    McpFilesPolicy scoped = *policy;
    scoped.full_access = true;
    // The editor initializes data under Content and Saved when opening a project.
    const char* const paths[] = { "Content", "Saved", "Plugins" };
    for (size_t i = 0; i < COUNT(paths); i++) {
        McpAccess access = i == 2 ? MCP_ACCESS_READ : MCP_ACCESS_WRITE;
        if (snprintf(path, sizeof path, "%s\\%s", root, paths[i]) >= (int)sizeof path ||
            !mcp_files_check_under(&scoped, root, path, access, checked, sizeof checked) || !same_path(path, checked))
            return snprintf(msg, cap, "Project needs writable Content and Saved directories within its root."), false;
        if (i != 1 && re_file_stat(checked, NULL, NULL, NULL) && !mcp_files_tree_allowed(&scoped, checked, MCP_ACCESS_READ))
            return snprintf(msg, cap, "Project contains protected entries or links."), false;
    }
    FILE* file = re_fopen(target, "rb");
    if (!file) return snprintf(msg, cap, "Cannot open the project file."), false;
    enum { PROJECT_LIMIT = 65536 };
    char* buf = malloc(PROJECT_LIMIT);
    size_t n = buf ? fread(buf, 1, PROJECT_LIMIT, file) : 0;
    fclose(file);
    JsonDoc doc;
    bool parsed = n && n < PROJECT_LIMIT && json_parse(buf, n, &doc, msg, cap);
    free(buf);
    if (!parsed) return snprintf(msg, cap, "Cannot read the project settings."), false;
    bool ok = doc.root.type == JSON_OBJECT;
    const char* const keys[] = { "editor_startup_map", "game_default_map", "main_menu_map", "splash", "icon" };
    for (size_t i = 0; ok && i < COUNT(keys); i++) {
        const char* value = json_get_str(&doc.root, keys[i], "");
        if (!*value) continue;
        ok = !strncmp(value, "/Content/", 9) &&
             snprintf(path, sizeof path, "%s%s", root, value) < (int)sizeof path &&
             mcp_files_check_under(&scoped, root, path, MCP_ACCESS_READ, checked, sizeof checked) && same_path(path, checked);
    }
    json_free(&doc);
    if (!ok) snprintf(msg, cap, "Project maps, splash and icon must stay inside the project's Content folder.");
    return ok;
}

static const char k_own_project[] =
    "Without Full disk access the project tool only opens or creates projects inside the current project. "
    "Ask the user to turn on Full disk access in Tools > AI Connection (MCP).";

static bool in_project(const McpFilesPolicy* p, const char* path) {
    char abs[MCP_PATH_MAX];
    return p->project[0] && mcp_files_check_under(p, p->project, path, MCP_ACCESS_READ, abs, sizeof abs);
}

static bool project_switch(McpCall* c, Editor* ed, double now, bool create, McpEditorIo* io) {
    const McpFilesPolicy* p = &io->policy;
    char target[MCP_PATH_MAX], msg[1200];
    bool discard = json_get_bool(c->args, "discard_changes", false);
    if (ed->pending_project[0] || editor_docs_prompt_up())
        return result_error(c, "The editor is already switching projects.");
    if (!mcp_editor_can_open(ed, discard, msg, sizeof msg)) return result_error(c, msg);
    if (create) {
        const JsonValue* requested_folder = json_get(c->args, "folder");
        const char* name = arg_string(json_get(c->args, "name"));
        int tpl = json_get_int(c->args, "template", PROJECT_TEMPLATE_BLANK);
        char def[MCP_PATH_MAX], folder[MCP_PATH_MAX], candidate[MCP_PATH_MAX], child[MCP_PATH_MAX];
        project_default_folder(def, sizeof def);
        const char* input = requested_folder ? arg_string(requested_folder) : def;
        if (!input || !name || !name[0] || strlen(name) > 20 || !isalpha((unsigned char)name[0]))
            return result_error(c, "Use a project name starting with a letter, up to 20 letters, digits or underscores.");
        for (const char* n = name; *n; n++)
            if (!isalnum((unsigned char)*n) && *n != '_') return result_error(c, "Invalid project name.");
        if (!check_path(p, input, true, folder, sizeof folder, NULL, 0, msg, sizeof msg) &&
            !(p->full_access && mcp_files_check_under(p, def, input, MCP_ACCESS_WRITE, folder, sizeof folder)))
            return result_error(c, p->full_access ? msg : k_own_project);
        if (snprintf(candidate, sizeof candidate, "%s\\%s", folder, name) >= (int)sizeof candidate ||
            snprintf(target, sizeof target, "%s\\%s.rproject", candidate, name) >= (int)sizeof ed->pending_project)
            return result_error(c, "Project file path is too long.");
        if (!check_path(p, candidate, true, child, sizeof child, NULL, 0, msg, sizeof msg) &&
            !(p->full_access && mcp_files_check_under(p, def, candidate, MCP_ACCESS_WRITE, child, sizeof child)))
            return result_error(c, p->full_access ? msg : k_own_project);
        if (!p->full_access && !in_project(p, child)) return result_error(c, k_own_project);
        if (!same_path(candidate, child) || re_file_stat(child, NULL, NULL, NULL))
            return result_error(c, "Choose a new project directory.");
        if (tpl < 0 || tpl >= PROJECT_TEMPLATE_COUNT || !project_create_confirmed(ed, folder, name, tpl))
            return result_error(c, "Could not create the project.");
    } else {
        const char* path = arg_string(json_get(c->args, "path"));
        if (!path || !extension(path, ".rproject")) return result_error(c, "Specify a .rproject path.");
        if (!check_path(p, path, false, target, sizeof target, NULL, 0, msg, sizeof msg) &&
            !(p->full_access && recent_path(p, path, target, sizeof target))) return result_error(c, msg);
        if (!p->full_access && !in_project(p, target)) return result_error(c, k_own_project);
        if (!extension(target, ".rproject") || strlen(target) >= sizeof ed->pending_project ||
            !re_file_stat(target, NULL, NULL, NULL)) return result_error(c, "Project file is missing or its path is too long.");
        if (!mcp_editor_project_safe(p, target, msg, sizeof msg)) return result_error(c, msg);
        if (same_path(project_file(), target)) return project_info(c, ed);
        // (mcp_editor_can_open already refused unsaved work without discard_changes; editor_open_project_later is the
        // UI's road, which refuses while the AI's injected input is still in flight)
        editor_open_project_confirmed(ed, target, -1);
    }
    if (discard) editor_docs_discard();
    snprintf(io->item, sizeof io->item, "%s", target);
    c->stage = 1;
    c->t_until = now + 30.0;
    return false;
}

static bool project_run(McpCall* c, Editor* ed, double now) {
    const char* action = json_get_str(c->args, "action", "");
    if (c->stage) {
        McpEditorIo* io = c->mod_state;
        if (ed->pending_project[0] && now < c->t_until) return false;
        return same_path(project_file(), io->item) ? project_info(c, ed) : result_error(c, "The project could not be opened.");
    }
    if (!strcmp(action, "info")) return project_info(c, ed);
    McpEditorIo* io = io_new(c);
    if (!io) return true;
    if (!strcmp(action, "create") || !strcmp(action, "open")) return project_switch(c, ed, now, !strcmp(action, "create"), io);
    if (!project_file()[0]) return result_error(c, "Open a project first.");
    const char* key = arg_string(json_get(c->args, "key"));
    const McpProjectKey* found = NULL;
    for (size_t i = 0; key && i < COUNT(project_keys); i++)
        if (!strcmp(key, project_keys[i].key)) found = &project_keys[i];
    if (!strcmp(action, "get")) {
        if (found) write_key(&c->body, found, &io->policy);
        else if (key) return result_error(c, "Unknown project key. Use project get without a key to list the available settings.");
        else {
            jw_obj_begin(&c->body);
            jw_key(&c->body, "settings");
            jw_arr_begin(&c->body);
            for (size_t i = 0; i < COUNT(project_keys); i++) write_key(&c->body, &project_keys[i], &io->policy);
            jw_arr_end(&c->body);
            jw_obj_end(&c->body);
        }
        return true;
    }
    if (ed->playing) return result_error(c, "Stop playing first.");
    char msg[512];
    ProjectSettings before = *project();
    if (!strcmp(action, "set")) {
        if (!found) return result_error(c, "Supply a valid project key.");
        if (!set_key(found, json_get(c->args, "value"), &io->policy, msg, sizeof msg)) return result_error(c, msg);
    }
    re_path_guard_set(io_guard, io_open, io);
    bool ok = save_project(&io->policy, msg, sizeof msg);
    re_path_guard_set(NULL, NULL, NULL);
    if (!ok) {
        *project() = before;
        return result_error(c, msg);
    }
    if (found && !strncmp(found->key, "audio_", 6)) project_apply_audio();
    if (found) write_key(&c->body, found, &io->policy);
    else ack(c, NULL, NULL);
    return true;
}



static struct {
    uint32_t task;
    char folder[MCP_PATH_MAX], status[160], log_tail[1024];
    int state;
    float progress;
} package_state;

static bool android_package_name(const char* s) {
    if (!*s) return true;
    bool dot = false, initial = true;
    for (; *s; s++) {
        unsigned char c = (unsigned char)*s;
        if (c == '.') {
            if (initial) return false;
            dot = initial = true;
        } else {
            if (!(initial ? isalpha(c) : isalnum(c) || c == '_')) return false;
            initial = false;
        }
    }
    return dot && !initial;
}

static bool android_version_name(const char* s) {
    for (; *s; s++)
        if (!isalnum((unsigned char)*s) && !strchr(".-_+", *s)) return false;
    return true;
}

static bool package_child(const McpFilesPolicy* p, const char* folder, const char* name, const char* suffix,
                          char* out, size_t cap) {
    char path[MCP_PATH_MAX];
    return snprintf(path, sizeof path, "%s\\%s%s", folder, name, suffix) < (int)sizeof path &&
           check_path(p, path, true, out, cap, NULL, 0, NULL, 0) && same_path(path, out) &&
           !re_file_stat(out, NULL, NULL, NULL);
}

static bool package_status(McpCall* c, double now) {
    AsyncView views[64];
    int n = async_snapshot(views, (int)COUNT(views), now);
    const AsyncView* view = NULL;
    for (int i = 0; package_state.task && i < n; i++)
        if (views[i].id == package_state.task) view = &views[i];
    bool running = package_state.task && async_running(package_state.task);
    jw_obj_begin(&c->body);
    jw_kbool(&c->body, "running", running);
    jw_kstr(&c->body, "folder", package_state.folder);
    if (view) {
        package_state.state = view->state;
        package_state.progress = view->progress;
        if (view->status[0] && strcmp(view->status, package_state.status)) {
            snprintf(package_state.status, sizeof package_state.status, "%s", view->status);
            size_t used = strlen(package_state.log_tail);
            size_t add = strlen(view->status) + 1;
            if (used + add >= sizeof package_state.log_tail) {
                char* first = strchr(package_state.log_tail + add, '\n');
                if (first) memmove(package_state.log_tail, first + 1, strlen(first + 1) + 1);
                else package_state.log_tail[0] = 0;
                used = strlen(package_state.log_tail);
            }
            snprintf(package_state.log_tail + used, sizeof package_state.log_tail - used, "%s\n", view->status);
        }
    }
    jw_kfloat(&c->body, "progress", package_state.task ? package_state.progress : -1);
    jw_kstr(&c->body, "log_tail", package_state.log_tail);
    if (package_state.task) jw_kint(&c->body, "state", package_state.state);
    jw_obj_end(&c->body);
    return true;
}

static bool package_run(McpCall* c, Editor* ed, double now) {
    if (!strcmp(json_get_str(c->args, "action", ""), "status")) return package_status(c, now);
    if (ed->playing) return result_error(c, "Stop playing first.");
    if (async_running(editor_package_task())) return result_error(c, "Packaging is already running. Use package status.");
    McpEditorIo* io = io_new(c);
    if (!io) return true;
    const McpFilesPolicy* p = &io->policy;
    const ProjectSettings* ps = project();
    const char* target = json_get_str(c->args, "target", "windows");
    bool android = strcmp(target, "windows") != 0;
    const JsonValue* out = json_get(c->args, "out");
    char folder[MCP_PATH_MAX], game[MCP_PATH_MAX], aux[MCP_PATH_MAX], msg[512], disk[MCP_PATH_MAX];
    if (!out) {
        if (!check_path(p, "/Project/Build/Package", true, folder, sizeof folder, NULL, 0, msg, sizeof msg))
            return result_error(c, msg);
    } else {
        const char* path = arg_string(out);
        if (!path || !check_path(p, path, true, folder, sizeof folder, NULL, 0, msg, sizeof msg))
            return result_error(c, path ? msg : "Choose a valid output folder.");
    }
    if (android && (!ps->android_keystore[0] || !ps->android_key_pass_file[0] ||
                    !re_file_stat(ps->android_keystore, NULL, NULL, NULL) ||
                    !re_file_stat(ps->android_key_pass_file, NULL, NULL, NULL)))
        return result_error(c, "Set an existing Android keystore and password file in Project Settings first.");
    if (android && (!android_package_name(ps->android_package) || !android_version_name(ps->version) ||
                    strpbrk(ps->android_icon_bg, "\"\r\n") || strpbrk(ps->android_key_alias, "\"\r\n") ||
                    strpbrk(ps->android_keystore, "\"\r\n") || strpbrk(ps->android_key_pass_file, "\"\r\n")))
        return result_error(c, "Check the Android package name, version, icon color and signing settings.");
    if (!ed->level_path[0]) return result_error(c, "Use level save with a path before packaging.");
    if (!mcp_level_path(ed->level_path, true, disk, sizeof disk, msg, sizeof msg)) return result_error(c, msg);
    char candidate[MCP_PATH_MAX];
    if (!check_path(p, folder, true, disk, sizeof disk, candidate, sizeof candidate, msg, sizeof msg))
        return result_error(c, msg);
    if (!strncmp(candidate, "/Content", 8) && (!candidate[8] || candidate[8] == '/'))
        return result_error(c, "Choose a package folder outside Content.");
    if (!mcp_files_tree_allowed(p, p->content, MCP_ACCESS_READ))
        return result_error(c, "Content contains protected entries or links.");
    char name[128];
    editor_package_name(ed, name);
    if (!package_child(p, folder, name, "", game, sizeof game))
        return result_error(c, "Choose an output folder with no existing game directory.");
    const char* const inputs[] = { ps->icon, ps->splash, ps->game_default_map };
    for (size_t i = 0; i < COUNT(inputs); i++)
        if (inputs[i][0] && !check_path(p, inputs[i], false, disk, sizeof disk, NULL, 0, msg, sizeof msg))
            return result_error(c, msg);
    if (!check_path(p, "/Project/Mods", false, disk, sizeof disk, NULL, 0, msg, sizeof msg) ||
        (re_file_stat(disk, NULL, NULL, NULL) && !mcp_files_tree_allowed(p, disk, MCP_ACCESS_READ)))
        return result_error(c, "Mods contains protected entries or links.");
    if (android && (!package_child(p, folder, name, !strcmp(target, "quest") ? "_Quest.apk" : ".apk", aux, sizeof aux) ||
                    !package_child(p, folder, name, "_android.log", aux, sizeof aux)))
        return result_error(c, "Choose an output folder with no existing APK or Android log.");
    re_path_guard_set(io_guard, io_open, io);
    bool ok = !android ? editor_package_game_async(ed, folder, false, now)
                       : !strcmp(target, "quest") ? editor_package_quest(ed, folder, false, true, now)
                                                  : editor_package_android(ed, folder, false, true, now);
    re_path_guard_set(NULL, NULL, NULL);
    if (!ok) return result_error(c, "Packaging could not start. Check the editor log.");
    memset(&package_state, 0, sizeof package_state);
    package_state.task = editor_package_task();
    package_state.progress = -1;
    snprintf(package_state.folder, sizeof package_state.folder, "%s", folder);
    return package_status(c, now);
}

static bool command_save(Editor* ed, const JsonValue* args, double now, char* msg, size_t cap) {
    (void)args;
    return save_current(ed, now, msg, cap);
}

#define COMMAND_SIMPLE(name, body) \
    static bool command_##name(Editor* ed, const JsonValue* args, double now, char* msg, size_t cap) { \
        (void)ed; (void)args; (void)now; (void)msg; (void)cap; body; return true; \
    }

COMMAND_SIMPLE(undo, editor_undo(ed, now))
COMMAND_SIMPLE(redo, editor_redo(ed, now))
COMMAND_SIMPLE(select_all, editor_select_all(ed))
COMMAND_SIMPLE(deselect_all, editor_select_none(ed))
COMMAND_SIMPLE(duplicate_selection, editor_duplicate_selected(ed, now))
COMMAND_SIMPLE(refresh_content, content_mark_dirty())

static bool command_focus(Editor* ed, const JsonValue* args, double now, char* msg, size_t cap) {
    (void)args; (void)now;
    if (!ed->selected) return snprintf(msg, cap, "Select an actor first."), false;
    viewport_focus(ed, ed->selected);
    return true;
}

static bool command_browse(Editor* ed, const JsonValue* args, double now, char* msg, size_t cap) {
    (void)ed; (void)now;
    McpFilesPolicy p;
    char disk[MCP_PATH_MAX], vp[ASSET_PATH];
    if (!mcp_files_snapshot(&p)) return snprintf(msg, cap, "Cannot resolve the project roots."), false;
    if (!existing_asset(&p, arg_string(json_get(args, "asset")), false, disk, vp, msg, cap)) return false;
    content_browse_to(vp);
    return true;
}

static bool command_compile(Editor* ed, const JsonValue* args, double now, char* msg, size_t cap) {
    (void)ed; (void)args; (void)now;
    int failed = 0;
    for (uint32_t i = 0; i < bp_asset_count(); i++) {
        BpAsset* bp = bp_asset_at(i);
        if (bp && bp->kind == BPA_CLASS && !bp_compile(bp)) failed++;
    }
    snprintf(msg, cap, "%d Blueprint(s) failed to compile.", failed);
    return failed == 0;
}

static bool command_lighting(Editor* ed, const JsonValue* args, double now, char* msg, size_t cap) {
    (void)args;
    if (!editor_build_lighting_preview(ed, now)) return snprintf(msg, cap, "Lighting is unavailable or a bake is running."), false;
    return true;
}

static bool command_view(Editor* ed, const JsonValue* args, double now, char* msg, size_t cap) {
    (void)now;
    const char* mode = arg_string(json_get(args, "mode"));
    for (int i = 0; mode && i < VIEW_MODE_COUNT; i++) {
        if (mcp_ieq_loose(mode, g_view_mode_names[i])) {
            ed->view_mode = i;
            return true;
        }
    }
    return snprintf(msg, cap, "Use a viewport mode such as lit, unlit or wireframe."), false;
}

static bool command_scalability(Editor* ed, const JsonValue* args, double now, char* msg, size_t cap) {
    int level = json_get_int(args, "level", -1);
    if (level < 0 || level > 4) return snprintf(msg, cap, "Use a scalability level from 0 to 4."), false;
    editor_set_scalability(ed, level, now);
    return true;
}

static bool command_window(Editor* ed, const JsonValue* args, bool open, char* msg, size_t cap) {
    const char* name = arg_string(json_get(args, "window"));
    const char* const names[] = { "content_browser", "outliner", "details", "output_log", "project_settings", "stats" };
    bool* flags[] = { &ed->drawer_open, &ed->show_outliner, &ed->show_details, &ed->show_log, &ed->show_project_settings, &ed->show_stats };
    int index = find_name(name, names, COUNT(names));
    if (index < 0) return snprintf(msg, cap, "Use content_browser, outliner, details, output_log, project_settings or stats."), false;
    *flags[index] = open;
    return true;
}

static bool command_open_window(Editor* ed, const JsonValue* args, double now, char* msg, size_t cap) {
    (void)now;
    return command_window(ed, args, true, msg, cap);
}

static bool command_close_window(Editor* ed, const JsonValue* args, double now, char* msg, size_t cap) {
    (void)now;
    return command_window(ed, args, false, msg, cap);
}

#define S "\"type\":\"string\""
#define B "\"type\":\"boolean\""
#define I "\"type\":\"integer\""
#define FIELD(key, type) "\"" key "\":{" type "}"
#define OBJ(fields) "{\"type\":\"object\",\"properties\":{" fields "}"
#define NEED(key) ",\"required\":[\"" key "\"]}"
#define END "}"
#define ARRAY_STR "\"type\":\"array\",\"items\":{\"type\":\"string\"},\"minItems\":1,\"maxItems\":128"
#define EMPTY OBJ("") END
#define WINDOW_ARGS OBJ(FIELD("window", S ",\"enum\":[\"content_browser\",\"outliner\",\"details\",\"output_log\",\"project_settings\",\"stats\"]")) NEED("window")
static const McpEditorCommand commands[] = {
    { "save_all", EMPTY, "Save the level and changed assets.", command_save },
    { "undo", EMPTY, "Undo the last level edit.", command_undo },
    { "redo", EMPTY, "Redo the last level edit.", command_redo },
    { "focus_selection", EMPTY, "Focus the viewport on the selected actor.", command_focus },
    { "select_all", EMPTY, "Select the level's actors.", command_select_all },
    { "deselect_all", EMPTY, "Clear the actor selection.", command_deselect_all },
    { "duplicate_selection", EMPTY, "Duplicate the selected actors.", command_duplicate_selection },
    { "open_window", WINDOW_ARGS, "Open a supported editor panel.", command_open_window },
    { "close_window", WINDOW_ARGS, "Close a supported editor panel.", command_close_window },
    { "browse_to", OBJ(FIELD("asset", S)) NEED("asset"), "Select an asset in the Content Browser.", command_browse },
    { "refresh_content", EMPTY, "Refresh the Content Browser and reference index.", command_refresh_content },
    { "compile_blueprints", EMPTY, "Compile the loaded Blueprint classes.", command_compile },
    { "build_lighting", EMPTY, "Start the preview lighting bake.", command_lighting },
    { "set_view_mode", OBJ(FIELD("mode", S)) NEED("mode"), "Set the viewport mode.", command_view },
    { "set_scalability", OBJ(FIELD("level", I ",\"minimum\":0,\"maximum\":4")) NEED("level"),
      "Set the editor quality level from 0 (Low) to 4 (Cinematic).", command_scalability },
};

const McpEditorCommand* mcp_editor_commands(int* count) {
    if (count) *count = (int)COUNT(commands);
    return commands;
}

static bool command_run(McpCall* c, Editor* ed, double now) {
    if (json_get_bool(c->args, "list", false)) {
        jw_obj_begin(&c->body);
        jw_key(&c->body, "commands");
        jw_arr_begin(&c->body);
        for (size_t i = 0; i < COUNT(commands); i++) {
            jw_obj_begin(&c->body);
            jw_kstr(&c->body, "name", commands[i].name);
            jw_kstr(&c->body, "description", commands[i].desc);
            jw_key(&c->body, "args");
            jw_raw(&c->body, commands[i].args_schema);
            jw_obj_end(&c->body);
        }
        jw_arr_end(&c->body);
        jw_obj_end(&c->body);
        return true;
    }
    if (ed->playing) return result_error(c, "Stop playing first.");
    const char* name = arg_string(json_get(c->args, "command"));
    const JsonValue* args = json_get(c->args, "args");
    for (size_t i = 0; name && i < COUNT(commands); i++) {
        if (strcmp(name, commands[i].name)) continue;
        char msg[512];
        if (!mcp_validate_args(commands[i].args_schema, args, msg, sizeof msg)) return result_error(c, msg);
        if (!commands[i].fn(ed, args, now, msg, sizeof msg)) return result_error(c, msg);
        return ack(c, "command", name);
    }
    return result_error(c, "Use editor_command with list:true to see allowed commands.");
}

#define PROJECT MCP_TOOL_NEEDS_PROJECT
#define WRITE (MCP_TOOL_NEEDS_PROJECT | MCP_TOOL_WRITES_DISK)
#define MULTI (WRITE | MCP_TOOL_KEEPS_BODY)
#define INFO_ACTION FIELD("action", S ",\"enum\":[\"info\",\"get\",\"set\",\"save\",\"create\",\"open\"]")
#define PACKAGE_ACTION FIELD("action", S ",\"enum\":[\"start\",\"status\"]")
static const McpTool tools[] = {
    { "asset_import", "Import assets", "Import local models, images, sounds or folders through the Content Browser's importers.",
      OBJ(FIELD("sources", ARRAY_STR) "," FIELD("folder", S) "," FIELD("place", B) "," FIELD("overwrite", B))
      ",\"required\":[\"sources\",\"folder\"]}", false, true, MULTI, asset_import_run,
      "[{\"sources\":[\"/Project/Incoming/Rock.obj\"],\"folder\":\"/Content/Props\"}]",
      "Sources and destinations must pass file_access. Existing destinations require overwrite:true.", "asset_reimport,asset_info,file_access", NULL },
    { "asset_reimport", "Reimport assets", "Reimport assets from their recorded source without showing a dialog.",
      OBJ(FIELD("assets", ARRAY_STR)) NEED("assets"), false, true, MULTI, asset_import_run,
      "[{\"assets\":[\"/Content/Props/Rock.png\"]}]",
      "Use asset_info to check the source. If it is missing, use asset_import.", "asset_import,asset_info", NULL },
    { "asset_create", "Create an asset", "Create an empty asset, make one from a source asset, or duplicate an asset.",
      OBJ(FIELD("list", B) "," FIELD("kind", S) "," FIELD("folder", S) "," FIELD("name", S) "," FIELD("from", S) ","
          FIELD("make", S) "," FIELD("duplicate", S)) END, false, false, WRITE, asset_create_run,
      "[{\"list\":true},{\"kind\":\"material\",\"folder\":\"/Content/Props\",\"name\":\"M_Rock\"}]",
      "Use list:true for kinds and makes. Use a new name for an empty asset.", "asset_info,asset_open", NULL },
    { "asset_move", "Move or rename assets", "Move assets with their sidecars and report references that may need repair.",
      OBJ(FIELD("moves", "\"type\":\"array\",\"items\":" OBJ(FIELD("from", S) "," FIELD("to", S))
          ",\"required\":[\"from\",\"to\"]},\"minItems\":1,\"maxItems\":128")) NEED("moves"),
      false, true, WRITE, asset_change_run, "[{\"moves\":[{\"from\":\"/Content/A.rmat\",\"to\":\"/Content/B.rmat\"}]}]",
      "Use an unused destination under Content and keep the file extension.", "asset_info,asset_delete", NULL },
    { "asset_delete", "Delete assets", "Move assets and sidecars to MCP trash, refusing referenced assets unless forced.",
      OBJ(FIELD("assets", ARRAY_STR) "," FIELD("force", B)) NEED("assets"), false, true, WRITE, asset_change_run,
      "[{\"assets\":[\"/Content/Unused.rmat\"]}]", "Inspect the referencers before using force:true.", "asset_info,trash", NULL },
    { "asset_open", "Open an asset editor", "Open an asset in its editor or open a level.",
      OBJ(FIELD("asset", S) "," FIELD("discard_changes", B)) NEED("asset"), false, false, PROJECT, asset_open_run,
      "[{\"asset\":\"/Content/Props/M_Rock.rmat\"}]",
      "Save pending level changes before opening another level.", "asset_info,level,save_all", NULL },
    { "asset_info", "Inspect an asset", "Read asset metadata, its source, dependencies and referencers.",
      OBJ(FIELD("asset", S)) NEED("asset"), true, false, PROJECT, asset_info_run,
      "[{\"asset\":\"/Content/Props/M_Rock.rmat\"}]", NULL, "asset_open,asset_move", NULL },
    { "save_all", "Save all", "Save the current level and changed assets without prompting.",
      EMPTY, false, false, WRITE, save_all_run, "[{}]", "Use level save with a path for an untitled level.", "level,project", NULL },
    { "project", "Project and settings", "Read or save project settings, create a project, or open another project.",
      OBJ(INFO_ACTION "," FIELD("key", S) ",\"value\":{}," FIELD("folder", S) "," FIELD("name", S) ","
          FIELD("template", I ",\"minimum\":0,\"maximum\":9") "," FIELD("path", S) "," FIELD("discard_changes", B)) NEED("action"),
      false, true, MCP_TOOL_WRITES_DISK, project_run, "[{\"action\":\"info\"},{\"action\":\"get\",\"key\":\"name\"}]",
      "Project get lists settings and ranges. Signing keys are locked. Save changes before switching projects. Without Full disk access, create and open stay inside the current project.", "file_access,save_all,level", NULL },
    { "package", "Package a game", "Start an asynchronous Windows, Android or Quest package and poll its progress.",
      OBJ(PACKAGE_ACTION "," FIELD("target", S ",\"enum\":[\"windows\",\"android\",\"quest\"]") "," FIELD("out", S)) NEED("action"),
      false, false, WRITE, package_run, "[{\"action\":\"status\"},{\"action\":\"start\",\"target\":\"windows\"}]",
      "Save the level and choose an unused output. Android and Quest need signing configured by the user.", "project,save_all,file_access", NULL },
    { "editor_command", "Run an editor command", "Run a supported editor command. Use list:true for the command names and schemas.",
      OBJ(FIELD("list", B) "," FIELD("command", S) "," FIELD("args", "\"type\":\"object\"")) END,
      false, false, MCP_TOOL_WRITES_DISK, command_run, "[{\"list\":true},{\"command\":\"refresh_content\"}]",
      "Use a command from the list and pass its arguments in args.", "asset_open,save_all", NULL },
};

static void editor_reset(void) { memset(&package_state, 0, sizeof package_state); }

const McpModule g_mcp_module_editor = {
    "editor", tools, (int)COUNT(tools),
    "## Assets, levels and projects\n"
    "- Use asset_create {list:true} for available asset kinds and source-based makes. Use asset_import for models, images and sounds.\n"
    "- Use asset_info before asset_move or asset_delete to see references. Restore deleted files with trash restore and the returned IDs.\n"
    "- Use asset_open for asset editors. Use level for opening, creating or saving levels, and save_all to save pending changes.\n"
    "- Use project info/get/set for settings. Opening another project requires saving changes or explicitly discarding them.\n"
    "- Use package start for an asynchronous build and package status to check it. Use editor_command {list:true} for supported editor actions.\n",
    editor_reset,
};

