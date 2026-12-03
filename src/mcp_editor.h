// (2026-12-02, Contrato B2) The MCP's assets, project, level, packaging and editor commands (mcp_editor.c, module
// "editor" in g_mcp_modules; mcp_module.h). Everything runs on the main thread inside mcp_server_frame, through the
// editor's own functions (the same as the menus), so the editor's state, undo, the Content Browser and the open asset
// editors stay right. Paths: assets are "/Content/..." vpaths; disk paths (import sources, package output, a new
// project's folder) are checked with mcp_files_check (mcp_files.h) — the AI gets no more disk through these tools than
// through the file tools.
//
// THE TOOLS (name: arguments -> answer). None is batchable (they write files: not undone by undo).
//   asset_import    {sources: [disk paths], folder: "/Content/X", place=false, overwrite=false}
//                   each source READ-checked; files go through content_import_to (models by their importer, images and
//                   sounds copied), folders through content_import_folder(now=true). No Import Options window (now=true).
//                   -> the assets made, per source: ok / why not.
//   asset_reimport  {assets: [vpaths]}  content_reimport_any(vpath, ask=false). No source: says so (no dialog).
//   asset_create    {kind, folder, name}  a new empty asset (content_new_asset)
//                   or {from: vpath, make: "material_instance"|"blueprint"|...}  content_make (the right click's Create)
//                   or {duplicate: vpath}  content_duplicate.  -> its vpath; `list:true` answers the kinds and makes.
//   asset_move      {moves: [{from, to}]}  rename = a new name in the same folder; content_move_asset (Blueprints follow:
//                   bp_renamed). Before moving: refs_referencers(from); the answer lists who referenced it and warns
//                   which kinds don't follow (the same limit as the Content Browser: no redirectors).
//   asset_delete    {assets: [vpaths], force=false}  referenced assets refused unless force; content_delete_asset puts
//                   them in the MCP trash (mcp_files.h section 6): `trash restore` brings them back. Open editors of it
//                   are closed first; actors using it keep a missing reference (as the Content Browser's delete).
//   asset_open      {asset}  content_open_asset (its editor or a level). content_defer_open is bypassed (no rename step).
//   asset_info      {asset}  kind, size, mtime, source (content_source_of), dependencies and referencers (refs_*),
//                   unsaved (open in an editor with changes).
//   save_all        {}  editor_save_all (the level and every changed asset). Never a dialog: an untitled level is
//                   refused with "level save with a path".
//   project         {action: "info"|"get"|"set"|"save"|"create"|"open", key, value, folder, name, template, path,
//                   discard_changes=false}
//                   info: name, file, root, content, the level, unsaved; get/set: ProjectSettings fields by the
//                   .rproject's own key names (mcp_project_keys); set validates the type and range, writes the field,
//                   then project_save(NULL). Keys never settable: MCP_PROJECT_KEYS_LOCKED (key files: their value
//                   answers "(set)"/"" only). create: project_create in a WRITE-checked folder (the default projects
//                   folder of the Project Browser counts as writable for this action only). open: a .rproject from
//                   project_recent() or a READ-checked path; unsaved changes refused unless discard_changes; opened with
//                   editor_open_project_later and the call answers after the open (multi-frame), then
//                   mcp_modules_reset().
//   package         {action: "start"|"status", target: "windows"|"android"|"quest", out}  out WRITE-checked (default
//                   <project>\Build\Package); editor_package_game_async / editor_package_android(async) /
//                   editor_package_quest(async). start answers at once; status polls (running, progress, log tail, the
//                   output folder). android/quest only when the project already has its keystore: the MCP never makes
//                   or reads keys (editor_android_upload_key is not reachable).
//   editor_command  {command, args}  or {list:true}: one of MCP_EDITOR_COMMANDS (below). Anything else in a menu: the
//                   UI tools (mcp_uictl.h: ui_menu ["File", "..."]).
//   The existing `level` tool (mcp_tools.c) keeps save/open; this module adds no level tool (B2 may add action "new"
//   to its enum, with editor's Add > Level).
//
// SAFETY RULES
//   - No tool here opens a native dialog: every path argument is required where the editor would ask (path "" refused).
//   - Never reachable from here: quit/restart, auto-update, publish/upload (stores, Steam, rpak publish), send report,
//     Git, open URL, language, the MCP prefs, full access, the token, editor_android_upload_key.
//   - Unsaved work is never dropped silently: open level/project refuse unless discard_changes (the answer lists what
//     is unsaved).
//   - Long work (import of a big model, package) never blocks the frame: the editor's own async paths, the call polls.
//
// THREADS / MEMORY: main thread only. Module state (a package job's handle, an open waiting for the project) lives in
// McpCall.mod_state (malloc'd by the tool, freed by mod_free when the server frees the call). Nothing per frame without
// calls.
#pragma once
#include <stdbool.h>
#include <stddef.h>

#include "mcp_module.h"

// The editor's commands an AI may run by name (editor_command). Ownership: static const in mcp_editor.c.
// fn: main thread; args may be NULL; msg: what it did or why not (shown to the AI). Each entry maps to an existing
// editor function (editor.h, content.h, content_refs.h); a command whose function doesn't exist yet is left out of the
// table, not stubbed.
struct Editor;
typedef bool (*McpEditorCommandFn)(struct Editor* ed, const JsonValue* args, double now, char* msg, size_t cap);
typedef struct McpEditorCommand {
    const char* name;     // snake_case: "save_all", "undo", "redo", "focus_selection", "select_all", "deselect_all",
                          // "duplicate_selection", "open_window" {window}, "close_window" {window},
                          // "browse_to" {asset} (content_browse_to), "refresh_content" (content_mark_dirty),
                          // "compile_blueprints", "build_lighting", "set_view_mode" {mode}, "set_scalability" {level}
    const char* args_schema; // JSON Schema of args ("{}" none), checked like a tool's
    const char* desc;     // one line for list:true / tool_help
    McpEditorCommandFn fn;
} McpEditorCommand;

// Settable / readable project keys (the .rproject's names). Ownership: static const in mcp_editor.c.
// offset/type describe the ProjectSettings field; locked = MCP_PROJECT_KEYS_LOCKED.
typedef struct McpProjectKey {
    const char* key;
    int type;            // 0 bool, 1 int, 2 float, 3 string (char[] of `size`), 4 float[n]
    size_t offset, size; // offsetof / sizeof in ProjectSettings (the table is checked by _Static_assert in mcp_editor.c)
    double lo, hi;       // the valid range for numbers (lo == hi: any)
    bool locked;
} McpProjectKey;

// Never set by the MCP; read answers "(set)" or "" (their files are on the deny list too, mcp_files.h section 4)
#define MCP_PROJECT_KEYS_LOCKED "pak_key_path,android_keystore,android_key_alias,android_key_pass_file"

const McpEditorCommand* mcp_editor_commands(int* count);
const McpProjectKey* mcp_project_keys(int* count);

struct McpEditorIo;
struct McpEditorIo* mcp_editor_import_retain(void);
void mcp_editor_import_begin(struct McpEditorIo* io);
void mcp_editor_import_end(struct McpEditorIo* io);
void mcp_editor_import_done(struct McpEditorIo* io, bool ok);

bool mcp_level_run(const JsonValue* args, struct Editor* ed, double now, char* msg, size_t cap);
bool mcp_editor_can_open(struct Editor* ed, bool discard, char* msg, size_t cap);
extern const McpModule g_mcp_module_editor;
