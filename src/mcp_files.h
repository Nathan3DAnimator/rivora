// (2026-12-02, Contrato B1) The MCP's file access (mcp_files.c, mcp_token.c) and the HTTP token.
// The user's choice: the open project = read and write; the engine's folder = read only; the rest of the disk only with
// "Full disk access" (off by default; only the user turns it on, in Tools > AI Connection (MCP)). The AI never reads or
// writes the token nor editor.ini. Deleting moves to a trash the AI can list and restore.
//
// =====================================================================================================================
// 1. PATHS THE AI GIVES
//   "/Content/..."  the project's Content (content_root())       "/Project/..." the project's folder (project_root())
//   "/Engine/..."   the engine's install folder (re_exe_dir), read only
//   "C:\..." / "C:/..." an absolute path (resolved, then checked like the others; outside the roots only with full access)
//   "Content/x"     relative = to the project's folder
//   Answers always give the shortest form ("/Content/x" when it is inside).
//   No project open (Project Browser): no project root; project_root() falls back to the exe folder, which must NOT
//   become writable: mcp_files_snapshot() leaves `project` empty when project_file() is "".
//
// 2. CANONICAL PATH (mcp_files_resolve; Windows first, Linux in brackets). Every step refuses with a reason:
//   a. Lexical, on the UTF-8 text: empty, longer than MCP_PATH_MAX, a NUL or a control char (< 0x20), invalid UTF-8;
//      "\\?\", "\\.\", "\??\" prefixes; UNC ("\\server\share", "//server") — always refused, even with full access;
//      a ':' anywhere but "X:" at the start (ADS: "a.txt:s", "a::$DATA"); a component that is "..", or ends in '.' or ' '
//      (Windows drops them: "editor.ini." == "editor.ini"); a DOS device name as a component, with or without an
//      extension (CON PRN AUX NUL COM0-9 LPT0-9 CONIN$ CONOUT$, any case); '~' followed by a digit in a component that
//      doesn't exist yet (an 8.3 short name). "." components are dropped; '/' becomes '\'.
//   b. The roots are canonicalized the same way once per snapshot (a project inside a junction still works).
//   c. The deepest existing ancestor is opened (CreateFileW, FILE_READ_ATTRIBUTES, share all, FILE_FLAG_BACKUP_SEMANTICS,
//      reparse points FOLLOWED) and GetFinalPathNameByHandleW(FILE_NAME_NORMALIZED | VOLUME_NAME_DOS) gives its real
//      path: junctions, symlinks, mount points and 8.3 names come out resolved. The missing tail is appended (each part
//      checked by step a). [Linux: realpath() of the ancestor.]
//   d. Inside a root = case-insensitive ordinal prefix (CompareStringOrdinal, ignore case) AND a separator right after
//      ("C:\Proj" is not inside "C:\Project2"). [Linux: case-sensitive.] A network drive letter (GetDriveTypeW ==
//      DRIVE_REMOTE) counts as UNC: refused.
//   e. The deny list (section 4) on the final path, ALWAYS (full access or not).
//   f. TOCTOU: the operation opens the handle itself and checks GetFinalPathNameByHandleW of THAT handle again (and its
//      file id, section 4) before reading or writing a byte. [Linux: open with O_NOFOLLOW on the last part, then
//      readlink("/proc/self/fd/N").] A path that changed between the check and the open is refused.
//   The tools never create links, never follow a reparse point while walking (list/search/copy/delete of a folder:
//   FILE_ATTRIBUTE_REPARSE_POINT entries are listed as "link" and skipped; a folder's delete moves the link, not
//   its target).
//
// 3. ACCESS
//   project root          read + write (except the deny list and the trash, which is read only to the tools)
//   engine folder         read only, ALWAYS (even with full access: the AI can't change the engine or rivora_mcp.exe)
//   anything else         full access off: refused ("outside the project: the user can turn on Full disk access in
//                         Tools > AI Connection (MCP)"); on: read + write except the deny list
//   Full access lasts the session only (not written to editor.ini: MCP_FULL_ACCESS_PERSIST 0); it turns off when the
//   user turns the MCP off or the editor closes.
//
// 4. DENY LIST (read AND write, always; listed entries are hidden; the error says "protected file")
//   - the per-user config folder re_config_dir() (%APPDATA%\Rivora: editor.ini, the token, projects.txt, the
//     link's pairing), the folder of the old name beside it (%APPDATA%\RealEngine: an older install's preferences
//     and keys) and the cache folder re_cache_dir() — whole folders;
//   - the token file and editor.ini also by FILE ID (FILE_ID_INFO: volume serial + 128-bit id, taken at the snapshot):
//     a hard link to them elsewhere is refused too;
//   - any component ".git" (its config can hold credentials, its hooks run code), ".ssh", ".gnupg", ".aws", ".azure",
//     ".tlender-release" (the release signing key), ".claude", ".codex"; files ".env*", ".git-credentials", ".netrc",
//     ".npmrc", ".pypirc", "id_rsa*", "id_ed25519*", "id_ecdsa*";
//   - key files by extension: .keystore .jks .pem .key .p12 .pfx .snk .ppk .kdbx;
//   - the files the project names as keys: ProjectSettings.pak_key_path, android_keystore, android_key_pass_file;
//   - WRITE only (read allowed): native code and things the OS or the engine runs — extensions .exe .dll .sys .scr
//     .com .msi .msix .appx .bat .cmd .ps1 .psm1 .vbs .vbe .js .jse .wsf .wsh .hta .lnk .url .reg .so .dylib; the
//     folder <project>/Plugins (plugins.c loads DLLs from it when the project opens); with full access also the
//     Windows folder, Program Files (x86 too) and both Startup folders (FOLDERID_Startup, FOLDERID_CommonStartup).
//     A rename / copy / move whose DESTINATION hits a write-denied name is refused ("a.txt" -> "a.dll").
//   Engine scripts (.py .real .rvs .cs .c) are NOT denied: they compile to the engine's bytecode, not native code.
//
// 5. SCRIPTS AND CONSOLE AS AN ESCAPE (the rule)
//   - run_script / write_script / Blueprints run in the engine's VM: no node opens arbitrary files, runs a process or
//     reaches the network (checked 2026-12-02: no HTTP/URL/process node; Execute Console Command and the console tool
//     only read/set cvars, cvars.c has no file sink). This must stay true: a NEW node that takes a path or a name that
//     becomes a path calls g_script_path_guard (below) before touching the disk; the "mcp" test fails if a node from
//     a fixed list of disk sinks (Save Game to Slot, Delete Game in Slot, Save/Load Built Lighting, Auto Save, the
//     Load Stream / Preload Level paths) writes outside <project>/Saved with a name holding '/', '\', ':' or "..".
//   - No node, cvar, console command, project setting, editor_command (mcp_editor.h) or ini key reaches
//     mcp_files_set_full_access, the token or the MCP prefs. Only mcp_ui.c calls them.
//   - Scripts can't call the file tools; the file tools can't run scripts.
//
// 6. TRASH (recoverable)
//   delete, and the old content of an overwritten / edited / moved-over file, go to
//   <project>/Saved/McpTrash/<yyyymmdd-hhmmss>-<seq>/<path relative to the project> + a line in
//   <project>/Saved/McpTrash/index.jsonl {"id","original","when","bytes","what":"delete|overwrite|edit|move"}.
//   Same volume: a rename (MoveFileExW, no copy). Restore puts it back (refused when the original path exists, unless
//   overwrite: the file there goes to the trash first). The AI lists and restores; only the user empties it (the MCP
//   window) and it trims itself when a call adds to it: entries older than 30 days, then the oldest while over
//   MCP_TRASH_MAX_BYTES. Files bigger than MCP_TRASH_BACKUP_MAX are not kept on overwrite (the answer says so).
//   Outside the project (full access): delete goes to the system Recycle Bin (re_trash_path) and the answer says the AI
//   can't restore it.
//
// 7. LIMITS (per call; the answer always says total size and the next offset when cut)
//   read text: MCP_READ_TEXT_MAX bytes or MCP_READ_LINES_MAX lines from offset (bytes) or line; base64: MCP_READ_B64_MAX
//   raw bytes per call (chunks by offset); write/edit: MCP_WRITE_MAX bytes (append mode for bigger files); list:
//   MCP_LIST_MAX entries per page, depth <= MCP_LIST_DEPTH_MAX; search: MCP_SEARCH_FILES_MAX files, MCP_SEARCH_BYTES_MAX
//   bytes scanned, MCP_SEARCH_HITS_MAX hits, files > MCP_SEARCH_FILE_MAX and binaries (a NUL in the first 8 KB) skipped;
//   copy/delete of a folder: MCP_TREE_FILES_MAX files, MCP_TREE_BYTES_MAX bytes. edit: the old text must be found exactly
//   once (or all:true), the file valid UTF-8 without NUL. Every read answers "hash" (64-bit FNV-1a of the whole file, hex);
//   write/edit take an optional expect_hash and refuse when the file changed since (the user edited it meanwhile).
//   Writes are atomic: "<name>.mcp-<pid>-<seq>.tmp" in the same folder, then MoveFileExW(REPLACE_EXISTING) (no
//   write-through: the GOTCHA from the link's commit). After a write under /Content: content_mark_dirty().
//
// 8. THREADS
//   mcp_files_snapshot() reads project()/content_root(): main thread. The McpFilesPolicy it fills is a value: jobs get a
//   COPY (no globals read on workers). mcp_files_resolve / mcp_files_check: any thread with a policy. Anything that may
//   pass ~2 ms (search, read > 1 MiB, copy/delete/restore of a folder, trash trim) runs as one job (async.h) and the
//   tool's run polls it; small reads/writes run inline. No allocation in a frame without MCP calls.
// =====================================================================================================================
#pragma once
#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>

#define MCP_PATH_MAX 1024                  // UTF-8 bytes of a path the AI gives, and of a resolved one
#define MCP_FULL_ACCESS_PERSIST 0          // 0: full access is never written to editor.ini (session only)
#define MCP_READ_TEXT_MAX (1u << 20)       // 1 MiB of text per read
#define MCP_READ_LINES_MAX 4000
#define MCP_READ_B64_MAX (4u << 20)        // 4 MiB raw (~5.3 MiB of base64) per read
#define MCP_WRITE_MAX (8u << 20)           // 8 MiB per write/edit call
#define MCP_LIST_MAX 1000                  // entries per page (default 200)
#define MCP_LIST_DEPTH_MAX 8
#define MCP_SEARCH_FILES_MAX 20000
#define MCP_SEARCH_BYTES_MAX (256ull << 20)
#define MCP_SEARCH_FILE_MAX (16u << 20)
#define MCP_SEARCH_HITS_MAX 200
#define MCP_TREE_FILES_MAX 100000
#define MCP_TREE_BYTES_MAX (4ull << 30)
#define MCP_TRASH_MAX_BYTES (2ull << 30)
#define MCP_TRASH_BACKUP_MAX (64u << 20)

typedef enum McpAccess { MCP_ACCESS_READ = 1, MCP_ACCESS_WRITE = 2 } McpAccess;

typedef enum McpPathVerdict {
    MCP_PATH_OK = 0,
    MCP_PATH_BAD_SYNTAX,     // step a (the reason names the part)
    MCP_PATH_UNC,            // network paths, device namespaces, network drives
    MCP_PATH_PROTECTED,      // the deny list
    MCP_PATH_READ_ONLY,      // the engine's folder, the trash, a write-denied name
    MCP_PATH_OUTSIDE,        // outside the roots without full access
    MCP_PATH_NO_PROJECT,     // a /Content or /Project path with no project open
    MCP_PATH_CHANGED,        // the handle's final path differs from the check (TOCTOU) or the file id is protected
    MCP_PATH_IO,             // the ancestor can't be opened
} McpPathVerdict;

typedef struct { uint64_t volume; uint8_t id[16]; } McpFileId; // FILE_ID_INFO [Linux: st_dev, st_ino]

// Ownership: a plain value (no pointers, nothing to free). Made on the main thread by mcp_files_snapshot(); copied
// into each job. Stale after a project opens or full access changes: take a new one per call.
typedef struct McpFilesPolicy {
    char project[MCP_PATH_MAX];  // canonical, "" when no project is open
    char content[MCP_PATH_MAX];  // canonical content_root()
    char engine[MCP_PATH_MAX];   // canonical re_exe_dir()
    char trash[MCP_PATH_MAX];    // <project>\Saved\McpTrash ("" without a project)
    char config[MCP_PATH_MAX];   // re_config_dir() (denied)
    char cache[MCP_PATH_MAX];    // re_cache_dir() (denied)
    char key_files[3][MCP_PATH_MAX]; // the project's pak_key_path, android_keystore, android_key_pass_file ("" none)
    McpFileId protected_ids[2];  // the token, editor.ini (zero when missing)
    bool full_access;
} McpFilesPolicy;

// The current policy (main thread). False only when a root can't be canonicalized (the error says which).
bool mcp_files_snapshot(McpFilesPolicy* out);

// A path the AI gave, resolved and checked for `access`: out_abs = the canonical disk path (UTF-8), out_short = the form
// the answers use ("/Content/a.png" or the absolute path). why: a sentence for the AI (what was wrong, what to do).
// Any thread. Doesn't create anything.
McpPathVerdict mcp_files_check(const McpFilesPolicy* p, const char* ai_path, McpAccess access, char* out_abs,
                               size_t abs_cap, char* out_short, size_t short_cap, char* why, size_t why_cap);
// The TOCTOU check of step f on an open handle (HANDLE on Windows, an fd elsewhere, as intptr_t): its final path still
// equals `abs` and its file id is not protected. Any thread.
bool mcp_files_handle_ok(const McpFilesPolicy* p, intptr_t handle, const char* abs);

// Full disk access. Only mcp_ui.c calls set, from the user's own click (it returns false and changes nothing while
// mcp_uictl_tainted(): input the MCP injected is in flight). Main thread. Turning the MCP off turns it off.
bool mcp_files_full_access(void);
bool mcp_files_set_full_access(bool on);

// The editor's own UI reached by the MCP's input (main thread). True while injected input is in flight
// (mcp_uictl_tainted) and full access is off: the UI refuses to open or create a project.
bool mcp_files_ui_restricted(void);
// editor_play (Play and Simulate): a play that comes from the MCP (a call being run, or injected input) without full
// access runs with the script disk guard (g_script_path_guard, below) on; editor_stop turns it off.
void mcp_files_play_guard(void);

struct McpCall;
#include <stdio.h>
FILE* mcp_files_open_stream(const McpFilesPolicy* p, const char* path, const char* mode);
bool mcp_files_trash_asset(struct McpCall* c, const McpFilesPolicy* p, const char* path);
bool mcp_files_tree_allowed(const McpFilesPolicy* p, const char* path, McpAccess access);
bool mcp_files_check_under(const McpFilesPolicy* p, const char* root, const char* path, McpAccess access,
                           char* out, size_t cap);

// The trash's size and count (the MCP window shows them) and the user's "Empty" (main thread; the delete runs on a
// job: true = started).
void mcp_files_trash_stats(uint64_t* bytes, int* entries);
bool mcp_files_trash_empty(void);

// A script node that takes a path (or a name that becomes one) asks before touching the disk; NULL in the game and
// whenever no MCP call is running. Defined in bp_vm.c (so the game links without the MCP); mcp_files.c sets it while
// run_script / play from the MCP runs and clears it after. true = allowed.
extern bool (*g_script_path_guard)(const char* abs_path, bool write);

// The tools (mcp_files.c; module "files" in g_mcp_modules). Names and the main arguments:
//   file_access   {}                                         roots, full access on/off, the limits (read only)
//   list_files    {path, depth=1, glob, limit=200, offset}   name, kind (file/folder/link), size, mtime; paged
//   read_file     {path, offset, length | line, lines, encoding: "text"|"base64"}  + total size, hash, next offset
//   write_file    {path, content, encoding, mode: "create"|"overwrite"|"append", expect_hash, make_folders=true}
//   edit_file     {path, old, new, all=false, expect_hash}  exact text replacement; the old file to the trash
//   search_files  {path, query, regex=false, case=false, glob, names_only=false, limit}  hits: path, line, text
//   make_folder   {path}
//   copy_path     {from, to, overwrite=false}               files or folders (links skipped, listed)
//   move_path     {from, to, overwrite=false}               rename too; the file at `to` to the trash when overwrite
//   delete_path   {paths: [...]}                            to the trash; the ids to restore
//   trash         {action: "list"|"restore", id, overwrite=false, limit, offset}
// Every one: MCP_TOOL_WRITES_DISK when it writes, never batchable; under /Content, assets are files here (the asset
// tools of mcp_editor.h keep the references; the guide says to prefer them for assets).
// (Forward-declared so rivora_mcp.exe can include this header for the token without the editor's headers.)
struct McpModule;
extern const struct McpModule g_mcp_module_files;

// ---------------------------------------------------------------------------------------------------------------------
// THE TOKEN (mcp_token.c: only platform calls, linked into rivora AND rivora_mcp.exe, no editor code)
//  - 32 bytes from the system's RNG (BCryptGenRandom with BCRYPT_USE_SYSTEM_PREFERRED_RNG [Linux: getrandom, else
//    /dev/urandom]); never rand(), the time or the pid. Written as 64 lowercase hex chars.
//  - Kept per user in <re_config_dir()>/mcp_token.txt (%APPDATA%\Rivora: the user's own ACL) [Linux: mode 0600,
//    created with O_EXCL then renamed]. mcp_token.c finds that folder by itself (SHGetKnownFolderPath(FOLDERID_RoamingAppData)
//    [Linux: ~/.config] + "Rivora" [Linux: "realengine"]), the same as re_config_dir(); the test checks both agree.
//  - Made the first time the server starts; kept across sessions; the MCP window's "New token" (the user's click,
//    disabled while tainted) makes another (the clients' setup must be copied again; the window says so).
//  - HTTP (mcp_server.c, conn_thread): after the Host/Origin check (403) and BEFORE anything else, every request
//    (POST, GET, DELETE, OPTIONS, any path) needs "Authorization: Bearer <token>"; missing or wrong = 401 with
//    "WWW-Authenticate: Bearer realm=\"rivora\"" and a text body saying where the token is (not the token). The compare
//    is mcp_token_equal (constant time). The token is never logged, never in an answer, never in get_log.
//  - rivora_mcp.exe reads the file itself (mcp_token_load) before each POST and adds the header; when it launches the
//    editor it reads it again after the port answers (the editor may have just made it). No token in its command line.
//  - The MCP window's client setup: HTTP clients get {"headers": {"Authorization": "Bearer <token>"}}; stdio clients
//    point at rivora_mcp.exe (no token in their config).
//  - mcp_handle_message (the test's direct path) has no transport, so no token: the test checks the token over HTTP.
// ---------------------------------------------------------------------------------------------------------------------
#define MCP_TOKEN_BYTES 32
#define MCP_TOKEN_HEX (MCP_TOKEN_BYTES * 2)

// The token file's path (UTF-8). False: no config folder.
bool mcp_token_path(char* out, size_t cap);
// The token into out (MCP_TOKEN_HEX + 1 bytes, NUL-terminated). create: made (and written) when missing or malformed.
// False: none and not made. Any thread; the editor calls it on the main thread at server start and keeps a copy
// (static char[65] in mcp_server.c, read by the connection threads only after the server's start published it).
bool mcp_token_load(char out[MCP_TOKEN_HEX + 1], bool create);
// Constant time: compares MCP_TOKEN_HEX bytes whatever the input's length (a shorter / longer one is false after the
// same work); no early exit, no strcmp/memcmp.
bool mcp_token_equal(const char* given, size_t given_len, const char expected[MCP_TOKEN_HEX + 1]);
