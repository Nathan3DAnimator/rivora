// (2026-12-02, Contrato B "MCP completo", B1..B3) How a module adds MCP tools without growing mcp_tools.c.
// A module (mcp_files.c, mcp_editor.c, mcp_uictl.c, later ones) owns a const table of McpTool and the functions that run
// them. mcp_modules.c lists the modules (a fixed array, no registration at run time: no init order, nothing to free).
// Everything the server does with a tool walks the 22+5 built-in ones (k_tools, mcp_tools.c) and then the modules':
//   tools/list, the schema check before a call (check_call_args), tool_help (one line each / the full help), search
//   (a "tools" kind: name or description contains the query), batch (only MCP_TOOL_BATCHABLE), get_started and
//   rivora://guide (each module's guide_md appended), "next" (the tool's next text when it has one), the run.
//
// CONTRACT FOR THE IMPLEMENTER (mcp_tools.c / mcp_guide.inc / mcp_server.c):
//  1. ToolDef in mcp_tools.c becomes `typedef McpTool ToolDef;` (the first 6 fields are the same, in the same order, so
//     the k_tools initializers stay as they are; the new fields are zero for the built-in ones).
//  2. tool_def / tool_schema / batchable / t_tool_help / t_search / mcp_tools_list_json use mcp_tool_find() and
//     mcp_tool_at() (built-in first, then each module in g_mcp_modules order). A module tool with the same name as a
//     built-in one is a bug: mcp_module_selftest() reports it (the "mcp" test calls it).
//  3. The schema cache (tool_schema, today static docs[64]) grows to MCP_MAX_TOOLS, indexed by mcp_tool_index().
//     Owner: mcp_tools.c (static JsonDoc, parsed on first use on the main thread, kept until the process ends).
//  4. run_tool: after the built-in names, `const McpTool* t = mcp_tool_find(n); if (t && t->run) return t->run(c, ed, now);`
//     The body is reset (jw_free + jw_init) before the first run unless MCP_TOOL_KEEPS_BODY (like screenshot/play).
//  5. The static helpers listed below stop being static (renamed with the mcp_ prefix; the old names may stay as
//     macros inside mcp_tools.c so its diff is small). Their behavior doesn't change.
//  6. McpCall gets mod_state / mod_free (mcp_internal.h): mcp_server.c calls mod_free(mod_state) on the main thread
//     right before it frees the call (finished or abandoned), never earlier.
//
// Cost: no change to the frame without calls (the module tables are const data; nothing runs per frame for them).
// Threads: every function here is the main thread's (inside mcp_server_frame), except mcp_tools_list_json's walk,
// which only reads const tables and may run on a connection thread.
#pragma once
#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>

#include "io_json.h"
#include "mcp_internal.h"

struct Editor;

#define MCP_MAX_TOOLS 160    // built-in + every module's (the schema cache's size)
#define MCP_MAX_MODULES 8

// A tool's run: false = not done yet (called again next frame with the same McpCall; use c->stage / c->frames /
// c->t_start / c->mod_state); true = done (the answer is c->body, c->is_error, c->image_b64).
// Rules: at most ~2 ms per call of run (the server runs ~6 ms of calls per frame); longer work goes to a job
// (async.h) and run polls it. No malloc when the call doesn't need it; nothing kept between calls except in the
// module's own static state (owned by the module, reset by McpModule.reset).
// Abandoned calls (the client gave up): run keeps being called until it returns true (it may end early when
// mcp_call_abandoned(c)); jobs it started must be finished or joined before it returns true.
typedef bool (*McpToolFn)(McpCall* c, struct Editor* ed, double now);

enum McpToolFlags {
    MCP_TOOL_BATCHABLE = 1u << 0,   // may be a step of `batch` (only tools that change the level and are undone by its undo step)
    MCP_TOOL_KEEPS_BODY = 1u << 1,  // run() resets c->body itself (multi-frame tools that write a part per stage)
    MCP_TOOL_NEEDS_PROJECT = 1u << 2, // refused with "open a project first" when no .rproject is open (checked by the server)
    MCP_TOOL_WRITES_DISK = 1u << 3, // writes files (never batchable; tool_help says "not undone by undo: the trash keeps the old file")
    MCP_TOOL_UI_INPUT = 1u << 4,    // injects mouse/keyboard (mcp_uictl.h); refused while playing in a separate window
};

// Ownership: static const data in the module's .c (never freed). The first 6 fields MUST stay in this order: they are
// the old ToolDef's (mcp_tools.c initializes k_tools positionally).
typedef struct McpTool {
    const char* name;       // snake_case, unique across built-in and modules
    const char* title;
    const char* desc;       // first sentence = tool_help's one line; say what it costs when it is slow
    const char* schema;     // JSON Schema of the arguments (checked before run: keys, types, enums, required)
    bool read_only, destructive; // MCP annotations
    uint32_t flags;         // McpToolFlags
    McpToolFn run;          // NULL only for the built-in ones (mcp_tools.c dispatches them by name)
    const char* examples;   // tool_help: a JSON array of argument objects that work as they are
    const char* errors;     // tool_help: common errors and their fix (one line)
    const char* related;    // tool_help: other tools, comma separated
    const char* next;       // "next" after a successful call (NULL: none)
} McpTool;

// Ownership: static const in the module's .c. reset: main thread; called when the server stops and when a project
// opens (the module drops its caches and any state tied to the old project); NULL when it keeps nothing.
typedef struct McpModule {
    const char* name;       // "files", "editor", "ui"
    const McpTool* tools;
    int count;
    const char* guide_md;   // a Markdown section added to get_started and rivora://guide ("## Files" ...); NULL: none
    void (*reset)(void);
} McpModule;

// mcp_modules.c: the list (NULL-terminated). Adding a module = one line there and its .c in CMake.
extern const McpModule* const g_mcp_modules[];

// --- lookups (mcp_module.c; built-in first, then the modules) ---
int mcp_tool_count(void);                     // built-in + modules (<= MCP_MAX_TOOLS)
const McpTool* mcp_tool_at(int index);        // NULL past the end
const McpTool* mcp_tool_find(const char* name); // NULL: no such tool
int mcp_tool_index(const char* name);         // -1: no such tool
// The built-in table (mcp_tools.c gives it to mcp_module.c; called once at startup before the server starts)
void mcp_module_set_builtin(const McpTool* tools, int count);
void mcp_modules_reset(void);                 // every module's reset (mcp_server_stop, editor_open_project)
// --mcp-test: duplicated names, schemas that don't parse, examples that fail their own schema, MCP_TOOL_BATCHABLE on a
// MCP_TOOL_WRITES_DISK tool; the number of problems (0 = fine), each printed to stderr
int mcp_module_selftest(void);

// --- helpers for the modules (were static in mcp_tools.c; same behavior) ---
// The call failed: c->body replaced by {"error": msg}, c->is_error set. Say what to do next in the message.
void mcp_fail(McpCall* c, const char* fmt, ...);
bool mcp_validate_args(const char* schema, const JsonValue* args, char* err, size_t cap);
float mcp_r1(float v);                         // rounded to a tenth (answers)
double mcp_dq(double v, double q);             // rounded to 1/q, in double (jw_kfloat)
void mcp_kvec(JsonWriter* w, const char* key, const float v[3]); // a rounded [x,y,z]
bool mcp_get_vec3(const JsonValue* o, const char* key, float out[3]);
bool mcp_ieq_loose(const char* a, const char* b); // case, spaces, "_" and "-" ignored
bool mcp_icontains(const char* hay, const char* needle);
// Paging block every list answer ends with: {"total":N,"offset":o,"returned":r,"next_offset":o+r} (next_offset only
// when more remain)
void mcp_page(JsonWriter* w, int total, int offset, int returned);
// The client gave up on this call (read under the server's lock). Main thread.
bool mcp_call_abandoned(const McpCall* c);
// Base64 of bytes into a malloc'd NUL-terminated string (the caller frees; c->image_b64 is freed by the server)
char* mcp_base64(const void* data, size_t n);
