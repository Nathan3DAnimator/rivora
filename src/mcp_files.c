
#include "mcp_files.h"
#include "mcp_internal.h"
#include "mcp_module.h"
#include "mcp_uictl.h"

#include "async.h"
#include "content.h"
#include "platform.h"
#include "platform_files.h"
#include "project.h"

#include <ctype.h>
#include <limits.h>
#include <math.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <time.h>

#ifdef _WIN32
#define WIN32_LEAN_AND_MEAN
#define COBJMACROS
#include <windows.h>
#include <shellapi.h>
#include <shlobj.h>
#include <shlwapi.h>
#include <wincrypt.h>
#include <fcntl.h>
#include <io.h>

#define COUNT(a) (sizeof(a) / sizeof((a)[0]))
#define PATH_CAP MCP_PATH_MAX
typedef char Path[PATH_CAP];
typedef wchar_t WidePath[PATH_CAP + 8];

static bool g_full_access;
static bool g_emptying;
static int g_file_jobs;
static uint64_t g_trash_bytes;
static int g_trash_entries;
static McpFilesPolicy g_script_policy;
static volatile LONG g_sequence;

static bool to_wide(const char* src, wchar_t* out, int cap) {
    return MultiByteToWideChar(CP_UTF8, MB_ERR_INVALID_CHARS, src, -1, out, cap) > 0;
}

static bool to_utf8(const wchar_t* src, char* out, int cap) {
    return WideCharToMultiByte(CP_UTF8, WC_ERR_INVALID_CHARS, src, -1, out, cap, NULL, NULL) > 0;
}

static bool disk_path(const char* abs, WidePath out) {
    memcpy(out, L"\\\\?\\", 4 * sizeof(wchar_t));
    return to_wide(abs, out + 4, PATH_CAP);
}

static bool path_copy(char* out, size_t cap, const char* in) {
    size_t n = strlen(in);
    if (n >= cap) return false;
    memcpy(out, in, n + 1);
    return true;
}

static bool path_join(Path out, const char* dir, const char* name) {
    size_t n = strlen(dir);
    int len = snprintf(out, PATH_CAP, "%s%s%s", dir, n && dir[n - 1] == '\\' ? "" : "\\", name);
    return len >= 0 && len < PATH_CAP;
}

static bool parent_path(Path out, const char* path) {
    if (!path_copy(out, PATH_CAP, path)) return false;
    char* slash = strrchr(out, '\\');
    if (!slash || slash - out < 2 || !slash[1]) return false;
    slash[slash - out == 2 ? 1 : 0] = 0;
    return true;
}

static bool ordinal(const char* a, size_t n, const char* b) {
    Path prefix;
    WidePath wa, wb;
    if (n >= sizeof prefix) return false;
    memcpy(prefix, a, n);
    prefix[n] = 0;
    return to_wide(prefix, wa, (int)COUNT(wa)) && to_wide(b, wb, (int)COUNT(wb)) &&
           CompareStringOrdinal(wa, -1, wb, -1, TRUE) == CSTR_EQUAL;
}

static bool equals(const char* a, const char* b) { return ordinal(a, strlen(a), b); }

static bool inside(const char* path, const char* root) {
    size_t n = strlen(root);
    return n && strlen(path) >= n && (!path[n] || path[n] == '\\' || root[n - 1] == '\\') && ordinal(path, n, root);
}

static bool has_name(const char* name, const char* const* list, size_t count) {
    for (size_t i = 0; i < count; ++i)
        if (!_stricmp(name, list[i])) return true;
    return false;
}

static bool device_name(const char* part) {
    static const char* const devices[] = { "CON", "PRN", "AUX", "NUL", "CONIN$", "CONOUT$" };
    size_t n = strcspn(part, ".");
    while (n && part[n - 1] == ' ') --n;
    char stem[16] = {0};
    if (n >= sizeof stem) return false;
    memcpy(stem, part, n);
    if (has_name(stem, devices, COUNT(devices))) return true;
    if (_strnicmp(stem, "COM", 3) && _strnicmp(stem, "LPT", 3)) return false;
    return (n == 4 && stem[3] >= '0' && stem[3] <= '9') ||
           !strcmp(stem + 3, "\xc2\xb9") || !strcmp(stem + 3, "\xc2\xb2") || !strcmp(stem + 3, "\xc2\xb3");
}

static bool absolute_path(const char* path) {
    return ((path[0] >= 'a' && path[0] <= 'z') || (path[0] >= 'A' && path[0] <= 'Z')) &&
           path[1] == ':' && path[2] == '\\';
}

static McpPathVerdict lexical(const char* path, Path out) {
    WidePath wide;
    Path raw;
    if (!path || !*path || !path_copy(raw, sizeof raw, path) || !to_wide(path, wide, (int)COUNT(wide)))
        return MCP_PATH_BAD_SYNTAX;
    for (char* p = raw; *p; ++p) {
        if ((unsigned char)*p < 32 || strchr("<>\"|?*", *p)) return MCP_PATH_BAD_SYNTAX;
        if (*p == '/') *p = '\\';
    }
    if (raw[0] == '\\' && raw[1] == '\\') return MCP_PATH_UNC;
    if (raw[0] == '\\' && raw[1] == '?') return MCP_PATH_UNC;
    bool abs = absolute_path(raw);
    size_t used = abs ? 3 : raw[0] == '\\' ? 1 : 0;
    memcpy(out, raw, used);
    char* next = raw + used;
    while (*next) {
        char* part = next;
        next += strcspn(next, "\\");
        if (*next) *next++ = 0;
        if (!*part || !strcmp(part, ".")) continue;
        size_t n = strlen(part);
        if (strchr(part, ':') || part[n - 1] == '.' || part[n - 1] == ' ' || device_name(part))
            return MCP_PATH_BAD_SYNTAX;
        if (used && out[used - 1] != '\\') out[used++] = '\\';
        memcpy(out + used, part, n);
        used += n;
    }
    out[used] = 0;
    return MCP_PATH_OK;
}

static DWORD attributes(const char* path) {
    WidePath w;
    return disk_path(path, w) ? GetFileAttributesW(w) : INVALID_FILE_ATTRIBUTES;
}

static bool local_drive(const char* path) {
    if (!absolute_path(path)) return false;
    wchar_t root[] = { (wchar_t)path[0], L':', L'\\', 0 };
    UINT type = GetDriveTypeW(root);
    return type != DRIVE_REMOTE && type != DRIVE_UNKNOWN && type != DRIVE_NO_ROOT_DIR;
}

static bool final_path(HANDLE h, Path path) {
    WidePath wide;
    DWORD n = GetFinalPathNameByHandleW(h, wide, (DWORD)COUNT(wide), FILE_NAME_NORMALIZED | VOLUME_NAME_DOS);
    return n > 4 && n < COUNT(wide) && !wcsncmp(wide, L"\\\\?\\", 4) &&
           to_utf8(wide + 4, path, PATH_CAP) && local_drive(path);
}

static bool file_id(HANDLE h, McpFileId* id) {
    FILE_ID_INFO fi;
    if (!GetFileInformationByHandleEx(h, FileIdInfo, &fi, sizeof fi)) return false;
    id->volume = fi.VolumeSerialNumber;
    memcpy(id->id, fi.FileId.Identifier, sizeof id->id);
    return true;
}

static bool id_protected(const McpFilesPolicy* p, HANDLE h) {
    McpFileId id;
    if (!file_id(h, &id)) return true;
    for (size_t i = 0; i < COUNT(p->protected_ids); ++i)
        if (p->protected_ids[i].volume == id.volume && !memcmp(p->protected_ids[i].id, id.id, sizeof id.id)) return true;
    return false;
}

static HANDLE open_disk(const char* path, DWORD access, DWORD sharing, DWORD mode, DWORD flags) {
    WidePath wide;
    if (!disk_path(path, wide)) return INVALID_HANDLE_VALUE;
    return CreateFileW(wide, access, sharing, NULL, mode, flags, NULL);
}

static bool missing_error(DWORD err) {
    return err == ERROR_FILE_NOT_FOUND || err == ERROR_PATH_NOT_FOUND;
}

static McpPathVerdict canonical(const char* abs, Path out) {
    if (!local_drive(abs)) return MCP_PATH_UNC;
    Path current;
    if (!path_copy(current, sizeof current, abs)) return MCP_PATH_BAD_SYNTAX;
    for (;;) {
        HANDLE h = open_disk(current, FILE_READ_ATTRIBUTES, FILE_SHARE_READ | FILE_SHARE_WRITE | FILE_SHARE_DELETE,
                             OPEN_EXISTING, FILE_FLAG_BACKUP_SEMANTICS);
        if (h != INVALID_HANDLE_VALUE) {
            bool ok = final_path(h, out);
            CloseHandle(h);
            if (!ok) return MCP_PATH_UNC;
            const char* tail = abs + strlen(current);
            if (*tail == '\\') ++tail;
            if (!*tail) return MCP_PATH_OK;
            for (const char* p = tail; *p; ++p)
                if (*p == '~' && isdigit((unsigned char)p[1])) return MCP_PATH_BAD_SYNTAX;
            Path joined;
            if (!path_join(joined, out, tail)) return MCP_PATH_BAD_SYNTAX;
            strcpy(out, joined);
            return MCP_PATH_OK;
        }
        if (!missing_error(GetLastError())) return MCP_PATH_IO;
        // A dangling reparse point is never treated as a missing component.
        if (attributes(current) != INVALID_FILE_ATTRIBUTES) return MCP_PATH_CHANGED;
        Path parent;
        if (!parent_path(parent, current)) return MCP_PATH_IO;
        strcpy(current, parent);
    }
}

static bool root_path(const char* raw, Path out) {
    WidePath wide, abs;
    Path utf8, path;
    if (!raw || !*raw || !to_wide(raw, wide, (int)COUNT(wide))) return false;
    DWORD n = GetFullPathNameW(wide, (DWORD)COUNT(abs), abs, NULL);
    return n > 0 && n < COUNT(abs) && to_utf8(abs, utf8, PATH_CAP) &&
           lexical(utf8, path) == MCP_PATH_OK && canonical(path, out) == MCP_PATH_OK;
}

static bool known_root(const KNOWNFOLDERID* id, Path out) {
    wchar_t* wide = NULL;
    if (FAILED(SHGetKnownFolderPath(id, KF_FLAG_DONT_VERIFY, NULL, &wide))) return false;
    Path raw;
    bool ok = to_utf8(wide, raw, PATH_CAP) && root_path(raw, out);
    CoTaskMemFree(wide);
    return ok;
}

static void take_id(const char* path, McpFileId* out) {
    HANDLE h = open_disk(path, FILE_READ_ATTRIBUTES, FILE_SHARE_READ | FILE_SHARE_WRITE | FILE_SHARE_DELETE,
                         OPEN_EXISTING, FILE_FLAG_BACKUP_SEMANTICS);
    if (h == INVALID_HANDLE_VALUE) return;
    file_id(h, out);
    CloseHandle(h);
}

bool mcp_files_snapshot(McpFilesPolicy* out) {
    memset(out, 0, sizeof *out);
    Path raw, path;
    if (!re_exe_dir(raw, sizeof raw) || !root_path(raw, out->engine) ||
        !re_config_dir(raw, sizeof raw) || !root_path(raw, out->config) ||
        !re_cache_dir(raw, sizeof raw) || !root_path(raw, out->cache)) return false;
    if (mcp_token_path(raw, sizeof raw) && root_path(raw, path)) take_id(path, &out->protected_ids[0]);
    if (path_join(path, out->config, "editor.ini")) take_id(path, &out->protected_ids[1]);
    out->full_access = g_full_access;
    if (!project_file()[0]) return true;
    project_root(raw, sizeof raw);
    if (!root_path(raw, out->project) || !root_path(content_root(), out->content) ||
        !path_join(out->trash, out->project, "Saved\\McpTrash")) return false;

    const ProjectSettings* settings = project();
    const char* keys[] = { settings->pak_key_path, settings->android_keystore, settings->android_key_pass_file };
    for (size_t i = 0; i < COUNT(keys); ++i) {
        if (!*keys[i]) continue;
        if (lexical(keys[i], path) != MCP_PATH_OK) return false;
        if (absolute_path(path)) strcpy(raw, path);
        else if (!path_join(raw, out->project, path)) return false;
        if (canonical(raw, out->key_files[i]) != MCP_PATH_OK) return false;
    }
    return true;
}

static bool protected_name(const char* part) {
    static const char* const names[] = { ".git", ".ssh", ".gnupg", ".aws", ".azure", ".tlender-release",
        ".claude", ".codex", ".git-credentials", ".netrc", ".npmrc", ".pypirc", "editor.ini", "mcp_token.txt" };
    static const char* const keys[] = { ".keystore", ".jks", ".pem", ".key", ".p12", ".pfx", ".snk", ".ppk", ".kdbx" };
    const char* ext = strrchr(part, '.');
    return has_name(part, names, COUNT(names)) || (ext && has_name(ext, keys, COUNT(keys))) ||
           !_strnicmp(part, ".env", 4) || !_strnicmp(part, "id_rsa", 6) ||
           !_strnicmp(part, "id_ed25519", 10) || !_strnicmp(part, "id_ecdsa", 8);
}

static bool write_denied(const char* part) {
    static const char* const extensions[] = { ".exe", ".dll", ".sys", ".scr", ".com", ".msi", ".msix",
        ".appx", ".bat", ".cmd", ".ps1", ".psm1", ".vbs", ".vbe", ".js", ".jse", ".wsf", ".wsh",
        ".hta", ".lnk", ".url", ".reg", ".so", ".dylib" };
    const char* ext = strrchr(part, '.');
    return ext && has_name(ext, extensions, COUNT(extensions));
}

static INIT_ONCE g_system_roots_once = INIT_ONCE_STATIC_INIT;
static Path g_system_roots[5];

static BOOL CALLBACK init_system_roots(PINIT_ONCE once, PVOID param, PVOID* context) {
    (void)once; (void)param; (void)context;
    static const KNOWNFOLDERID* const folders[] = {
        &FOLDERID_Windows, &FOLDERID_ProgramFiles, &FOLDERID_ProgramFilesX86, &FOLDERID_Startup, &FOLDERID_CommonStartup
    };
    for (size_t i = 0; i < COUNT(folders); ++i) known_root(folders[i], g_system_roots[i]);
    return TRUE;
}

static bool system_path(const char* path, bool ancestor) {
    InitOnceExecuteOnce(&g_system_roots_once, init_system_roots, NULL, NULL);
    for (size_t i = 0; i < COUNT(g_system_roots); ++i)
        if (ancestor ? inside(g_system_roots[i], path) : inside(path, g_system_roots[i])) return true;
    return false;
}

// The per-user folder of the engine's old name (Real Engine), beside the config folder: an older install's
// preferences, token and Android debug key stay there.
static bool old_config(const McpFilesPolicy* p, Path out) {
    Path parent;
    return parent_path(parent, p->config) && path_join(out, parent, "RealEngine");
}

static McpPathVerdict deny(const McpFilesPolicy* p, const char* path, McpAccess access) {
    Path old;
    if (inside(path, p->config) || inside(path, p->cache) || (old_config(p, old) && inside(path, old)))
        return MCP_PATH_PROTECTED;
    for (size_t i = 0; i < COUNT(p->key_files); ++i)
        if (*p->key_files[i] && equals(path, p->key_files[i])) return MCP_PATH_PROTECTED;
    bool read_only = false;
    for (const char* start = path + 3; *start;) {
        Path part;
        size_t n = strcspn(start, "\\");
        memcpy(part, start, n);
        part[n] = 0;
        if (protected_name(part)) return MCP_PATH_PROTECTED;
        if (access == MCP_ACCESS_WRITE && write_denied(part)) read_only = true;
        start += n + (start[n] != 0);
    }
    if (access == MCP_ACCESS_READ) return MCP_PATH_OK;
    Path plugins;
    if (read_only || inside(path, p->engine) || inside(path, p->trash) ||
        (*p->project && path_join(plugins, p->project, "Plugins") && inside(path, plugins))) return MCP_PATH_READ_ONLY;
    if (p->full_access && system_path(path, false)) return MCP_PATH_READ_ONLY;
    return MCP_PATH_OK;
}

static void short_path(const McpFilesPolicy* p, const char* abs, char* out, size_t cap) {
    const char* root = NULL;
    const char* alias = "";
    if (inside(abs, p->content)) root = p->content, alias = "/Content";
    else if (inside(abs, p->project)) root = p->project, alias = "/Project";
    else if (inside(abs, p->engine)) root = p->engine, alias = "/Engine";
    const char* tail = root ? abs + strlen(root) : abs;
    snprintf(out, cap, "%s%s%s", alias, root && *tail && *tail != '\\' ? "/" : "", tail);
    if (root) for (; *out; ++out) if (*out == '\\') *out = '/';
}

static McpPathVerdict path_verdict(const McpFilesPolicy* p, const char* input, McpAccess access, Path out) {
    Path path, absolute;
    McpPathVerdict v = lexical(input, path);
    if (v != MCP_PATH_OK) return v;
    if (absolute_path(path)) strcpy(absolute, path);
    else {
        const char* root = p->project;
        const char* tail = path;
        if (*tail == '\\') {
            static const char* const aliases[] = { "\\Content", "\\Project", "\\Engine" };
            const char* roots[] = { p->content, p->project, p->engine };
            root = NULL;
            for (size_t i = 0; i < COUNT(aliases); ++i) {
                size_t n = strlen(aliases[i]);
                if (!_strnicmp(path, aliases[i], n) && (!path[n] || path[n] == '\\')) {
                    root = roots[i];
                    tail = path + n + (path[n] != 0);
                    break;
                }
            }
            if (!root) return MCP_PATH_BAD_SYNTAX;
        }
        if (!*root) return MCP_PATH_NO_PROJECT;
        if (*tail) {
            if (!path_join(absolute, root, tail)) return MCP_PATH_BAD_SYNTAX;
        } else strcpy(absolute, root);
    }
    if ((v = deny(p, absolute, access)) != MCP_PATH_OK) return v;
    if ((v = canonical(absolute, out)) != MCP_PATH_OK) return v;
    if (lexical(out, path) != MCP_PATH_OK || strcmp(path, out)) return MCP_PATH_BAD_SYNTAX;
    if ((v = deny(p, out, access)) != MCP_PATH_OK) return v;
    if (!p->full_access && !inside(out, p->project) && !inside(out, p->engine)) return MCP_PATH_OUTSIDE;
    HANDLE h = open_disk(out, FILE_READ_ATTRIBUTES, FILE_SHARE_READ | FILE_SHARE_WRITE | FILE_SHARE_DELETE,
                         OPEN_EXISTING, FILE_FLAG_BACKUP_SEMANTICS);
    if (h != INVALID_HANDLE_VALUE) {
        bool ok = mcp_files_handle_ok(p, (intptr_t)h, out);
        CloseHandle(h);
        if (!ok) return MCP_PATH_CHANGED;
    } else if (!missing_error(GetLastError())) return MCP_PATH_IO;
    return MCP_PATH_OK;
}

McpPathVerdict mcp_files_check(const McpFilesPolicy* p, const char* ai_path, McpAccess access, char* out_abs,
                               size_t abs_cap, char* out_short, size_t short_cap, char* why, size_t why_cap) {
    static const char* const reasons[] = {
        "", "Invalid path component (check UTF-8, parent traversal, device names, ADS and trailing dots/spaces).",
        "Network, device and non-local paths are not allowed.", "Protected file.",
        "Read-only path.", "Outside the project. The user can enable Full disk access in Tools > AI Connection (MCP).",
        "Open a project first.", "The path changed or its file identity is protected.", "Cannot open the path or its ancestor."
    };
    Path resolved;
    McpPathVerdict v = path_verdict(p, ai_path, access, resolved);
    if (v == MCP_PATH_OK && !path_copy(out_abs, abs_cap, resolved)) v = MCP_PATH_BAD_SYNTAX;
    if (v == MCP_PATH_OK && out_short && short_cap) short_path(p, resolved, out_short, short_cap);
    if (why && why_cap) snprintf(why, why_cap, "%s", reasons[v]);
    return v;
}

bool mcp_files_handle_ok(const McpFilesPolicy* p, intptr_t handle, const char* abs) {
    Path final;
    HANDLE h = (HANDLE)handle;
    return final_path(h, final) && equals(final, abs) && !id_protected(p, h);
}

bool mcp_files_full_access(void) { return g_full_access; }
bool mcp_files_set_full_access(bool on) {
    if (mcp_uictl_tainted()) return false;
    g_full_access = on;
    return true;
}
void mcp_files_server_stopped(void) { g_full_access = false; }
bool mcp_files_ui_restricted(void) { return !g_full_access && mcp_uictl_tainted(); }

// Keep every ancestor open without FILE_SHARE_DELETE. Operations on a verified path cannot be
// redirected by renaming a directory or swapping in a junction between the check and the operation.
typedef struct PathLock { HANDLE dirs[PATH_CAP / 2]; size_t count; } PathLock;

static void unlock_path(PathLock* lock) {
    while (lock->count) CloseHandle(lock->dirs[--lock->count]);
}

static HANDLE open_checked(const McpFilesPolicy* p, const char* path, DWORD access, DWORD share, DWORD mode) {
    HANDLE h = open_disk(path, access, share, mode, FILE_FLAG_BACKUP_SEMANTICS | FILE_FLAG_OPEN_REPARSE_POINT);
    if (h == INVALID_HANDLE_VALUE) return h;
    BY_HANDLE_FILE_INFORMATION info;
    if (GetFileInformationByHandle(h, &info) && !(info.dwFileAttributes & FILE_ATTRIBUTE_REPARSE_POINT) &&
        mcp_files_handle_ok(p, (intptr_t)h, path)) return h;
    CloseHandle(h);
    SetLastError(ERROR_ACCESS_DENIED);
    return INVALID_HANDLE_VALUE;
}

static bool lock_dirs(const McpFilesPolicy* p, const char* dir, bool create, PathLock* lock) {
    if (!local_drive(dir)) return false;
    Path part;
    strcpy(part, dir);
    size_t len = strlen(part);
    for (size_t n = 3; n <= len; ++n) {
        if (n != 3 && n != len && part[n] != '\\') continue;
        char saved = part[n];
        part[n] = 0;
        HANDLE h = open_checked(p, part, FILE_READ_ATTRIBUTES, FILE_SHARE_READ | FILE_SHARE_WRITE, OPEN_EXISTING);
        if (h == INVALID_HANDLE_VALUE && create && missing_error(GetLastError())) {
            WidePath wide;
            if (disk_path(part, wide) && (CreateDirectoryW(wide, NULL) || GetLastError() == ERROR_ALREADY_EXISTS))
                h = open_checked(p, part, FILE_READ_ATTRIBUTES, FILE_SHARE_READ | FILE_SHARE_WRITE, OPEN_EXISTING);
        }
        if (h == INVALID_HANDLE_VALUE) return false;
        BY_HANDLE_FILE_INFORMATION info;
        if (!GetFileInformationByHandle(h, &info) || !(info.dwFileAttributes & FILE_ATTRIBUTE_DIRECTORY)) {
            CloseHandle(h);
            return false;
        }
        lock->dirs[lock->count++] = h;
        part[n] = saved;
    }
    return true;
}

static bool lock_parent(const McpFilesPolicy* p, const char* path, bool create, PathLock* lock) {
    Path dir;
    return parent_path(dir, path) && lock_dirs(p, dir, create, lock);
}

FILE* mcp_files_open_stream(const McpFilesPolicy* p, const char* path, const char* mode) {
    bool read = mode[0] == 'r' || strchr(mode, '+');
    bool write = mode[0] != 'r' || strchr(mode, '+');
    Path abs, given;
    if (lexical(path, given) != MCP_PATH_OK ||
        path_verdict(p, path, write ? MCP_ACCESS_WRITE : MCP_ACCESS_READ, abs) != MCP_PATH_OK || !equals(abs, given)) return NULL;
    PathLock lock = {0};
    if (!lock_parent(p, abs, false, &lock)) return NULL;
    bool append = mode[0] == 'a';
    bool truncate = mode[0] == 'w';
    bool exclusive = strchr(mode, 'x') != NULL;
    DWORD disposition = exclusive ? CREATE_NEW : (truncate || append) ? OPEN_ALWAYS : OPEN_EXISTING;
    HANDLE h = open_checked(p, abs, FILE_READ_ATTRIBUTES | (read ? GENERIC_READ : 0) | (write ? GENERIC_WRITE : 0),
                            FILE_SHARE_READ, disposition);
    bool ok = h != INVALID_HANDLE_VALUE;
    if (ok && truncate && !exclusive) ok = SetEndOfFile(h) != 0;
    unlock_path(&lock);
    if (!ok) {
        if (h != INVALID_HANDLE_VALUE) CloseHandle(h);
        return NULL;
    }
    int flags = (read && write ? _O_RDWR : write ? _O_WRONLY : _O_RDONLY) |
                (strchr(mode, 'b') ? _O_BINARY : _O_TEXT) | (append ? _O_APPEND : 0);
    int fd = _open_osfhandle((intptr_t)h, flags);
    if (fd < 0) {
        CloseHandle(h);
        return NULL;
    }
    FILE* f = _fdopen(fd, exclusive ? "wb" : mode);
    if (!f) _close(fd);
    return f;
}

static bool rename_handle(HANDLE h, const char* to, bool overwrite) {
    WidePath wide;
    if (!disk_path(to, wide)) return false;
    size_t len = wcslen(wide) * sizeof(wchar_t);
    union {
        FILE_RENAME_INFO info;
        unsigned char buf[sizeof(FILE_RENAME_INFO) + sizeof(WidePath)];
    } rename = {0};
    rename.info.ReplaceIfExists = overwrite;
    rename.info.FileNameLength = (DWORD)len;
    memcpy(rename.info.FileName, wide, len);
    return SetFileInformationByHandle(h, FileRenameInfo, &rename, (DWORD)(sizeof(FILE_RENAME_INFO) + len)) != 0;
}

static void remove_handle(HANDLE h) {
    FILE_DISPOSITION_INFO info = { TRUE };
    SetFileInformationByHandle(h, FileDispositionInfo, &info, sizeof info);
}

static uint64_t file_size(HANDLE h) {
    LARGE_INTEGER size;
    return GetFileSizeEx(h, &size) && size.QuadPart >= 0 ? (uint64_t)size.QuadPart : UINT64_MAX;
}

static bool seek_file(HANDLE h, uint64_t offset) {
    LARGE_INTEGER pos;
    pos.QuadPart = (LONGLONG)offset;
    return SetFilePointerEx(h, pos, NULL, FILE_BEGIN) != 0;
}

static bool write_bytes(HANDLE h, const void* bytes, size_t size) {
    DWORD n;
    return size <= UINT32_MAX && WriteFile(h, bytes, (DWORD)size, &n, NULL) && n == size;
}

static bool file_hash(HANDLE h, char out[17]) {
    unsigned char buf[65536];
    uint64_t hash = UINT64_C(14695981039346656037);
    DWORD n;
    if (!seek_file(h, 0)) return false;
    do {
        if (!ReadFile(h, buf, sizeof buf, &n, NULL)) return false;
        for (DWORD i = 0; i < n; ++i) hash = (hash ^ buf[i]) * UINT64_C(1099511628211);
    } while (n);
    snprintf(out, 17, "%016llx", (unsigned long long)hash);
    return seek_file(h, 0);
}

static bool copy_bytes(HANDLE from, HANDLE to) {
    unsigned char buf[65536];
    DWORD n;
    do {
        if (!ReadFile(from, buf, sizeof buf, &n, NULL) || (n && !write_bytes(to, buf, n))) return false;
    } while (n);
    return true;
}

static bool text_valid(const char* text, size_t len) {
    return !memchr(text, 0, len) && (!len || (len <= INT_MAX &&
        MultiByteToWideChar(CP_UTF8, MB_ERR_INVALID_CHARS, text, (int)len, NULL, 0)));
}

static const char* text_arg(McpCall* c, const char* key, const char* fallback) {
    const JsonValue* arg = json_get(c->args, key);
    if (!arg) return fallback;
    return arg->type == JSON_STRING && strlen(arg->str) == arg->count ? arg->str : NULL;
}

static bool resolve(McpCall* c, const McpFilesPolicy* p, const char* arg, McpAccess access, Path out) {
    char why[256];
    if (mcp_files_check(p, arg, access, out, PATH_CAP, NULL, 0, why, sizeof why) == MCP_PATH_OK) return true;
    mcp_fail(c, "%s", why);
    return false;
}

static void answer_path(JsonWriter* w, const McpFilesPolicy* p, const char* key, const char* abs) {
    Path display;
    short_path(p, abs, display, sizeof display);
    jw_kstr(w, key, display);
}


typedef struct Walk Walk;
typedef bool (*Visit)(Walk* walk, const char* path, const WIN32_FIND_DATAW* data, bool link);

struct Walk {
    const McpFilesPolicy* policy;
    Visit visit;
    void* user;
    McpAccess access;
    unsigned max_depth;
    uint64_t bytes;
    unsigned count;
    bool strict, links;
};

static uint64_t find_size(const WIN32_FIND_DATAW* fd) {
    return ((uint64_t)fd->nFileSizeHigh << 32) | fd->nFileSizeLow;
}

static bool walk_dir(Walk* w, const char* path, unsigned depth) {
    Path mask;
    WidePath wide;
    if (!path_join(mask, path, "*") || !disk_path(mask, wide)) return false;
    WIN32_FIND_DATAW fd;
    HANDLE find = FindFirstFileW(wide, &fd);
    if (find == INVALID_HANDLE_VALUE) return GetLastError() == ERROR_FILE_NOT_FOUND;
    bool ok = true;
    do {
        if (!wcscmp(fd.cFileName, L".") || !wcscmp(fd.cFileName, L"..")) continue;
        Path name, child, normalized;
        bool folder = (fd.dwFileAttributes & FILE_ATTRIBUTE_DIRECTORY) != 0;
        bool link = (fd.dwFileAttributes & FILE_ATTRIBUTE_REPARSE_POINT) != 0;
        if (!to_utf8(fd.cFileName, name, PATH_CAP) || !path_join(child, path, name) ||
            lexical(child, normalized) != MCP_PATH_OK || strcmp(child, normalized) ||
            deny(w->policy, child, w->access) != MCP_PATH_OK) {
            if (w->strict) ok = false;
            continue;
        }
        if (++w->count > MCP_TREE_FILES_MAX || (w->strict && (w->bytes += find_size(&fd)) > MCP_TREE_BYTES_MAX)) {
            ok = false;
            break;
        }
        HANDLE h = INVALID_HANDLE_VALUE;
        if (!link) {
            h = open_checked(w->policy, child, FILE_READ_ATTRIBUTES, FILE_SHARE_READ | FILE_SHARE_WRITE, OPEN_EXISTING);
            if (h == INVALID_HANDLE_VALUE) {
                if (w->strict) ok = false;
                continue;
            }
        } else w->links = true;
        if (w->visit) ok = w->visit(w, child, &fd, link);
        if (ok && folder && !link) {
            if (depth < w->max_depth) ok = walk_dir(w, child, depth + 1);
            else if (w->strict) ok = false;
        }
        if (h != INVALID_HANDLE_VALUE) CloseHandle(h);
    } while (ok && FindNextFileW(find, &fd));
    if (ok && GetLastError() != ERROR_NO_MORE_FILES) ok = false;
    FindClose(find);
    return ok;
}

static bool glob_matches(const wchar_t* name, const char* glob) {
    if (!glob || !*glob) return true;
    WidePath pattern;
    return to_wide(glob, pattern, (int)COUNT(pattern)) && PathMatchSpecW(name, pattern);
}

static int bounded(const JsonValue* args, const char* key, int def, int minimum, int maximum) {
    double n = json_get_num(args, key, def);
    if (n < minimum) return minimum;
    if (n > maximum) return maximum;
    return (int)n;
}

static uint64_t position_arg(const JsonValue* args, const char* key, uint64_t def) {
    double n = json_get_num(args, key, (double)def);
    if (n < 0) return 0;
    if (n >= 9007199254740991.0) return UINT64_C(9007199254740991);
    return (uint64_t)n;
}

static void access_tool(McpCall* c, const McpFilesPolicy* p) {
    JsonWriter* w = &c->body;
    jw_obj_begin(w);
    jw_kbool(w, "full_access", p->full_access);
    jw_kstr(w, "project", p->project);
    jw_kstr(w, "content", p->content);
    jw_kstr(w, "engine_read_only", p->engine);
    jw_key(w, "limits");
    jw_obj_begin(w);
    jw_kint(w, "read_text_bytes", MCP_READ_TEXT_MAX);
    jw_kint(w, "read_lines", MCP_READ_LINES_MAX);
    jw_kint(w, "read_base64_bytes", MCP_READ_B64_MAX);
    jw_kint(w, "write_bytes", MCP_WRITE_MAX);
    jw_kint(w, "list_entries", MCP_LIST_MAX);
    jw_kint(w, "list_depth", MCP_LIST_DEPTH_MAX);
    jw_kint(w, "search_files", MCP_SEARCH_FILES_MAX);
    jw_kint(w, "search_bytes", MCP_SEARCH_BYTES_MAX);
    jw_kint(w, "search_file_bytes", MCP_SEARCH_FILE_MAX);
    jw_kint(w, "search_hits", MCP_SEARCH_HITS_MAX);
    jw_kint(w, "tree_files", MCP_TREE_FILES_MAX);
    jw_kint(w, "tree_bytes", MCP_TREE_BYTES_MAX);
    jw_kint(w, "trash_bytes", MCP_TRASH_MAX_BYTES);
    jw_kint(w, "trash_backup_bytes", MCP_TRASH_BACKUP_MAX);
    jw_obj_end(w);
    jw_obj_end(w);
}

typedef struct Listing {
    JsonWriter* writer;
    const char* glob;
    int offset, limit, total, returned;
} Listing;

static bool list_visit(Walk* walk, const char* path, const WIN32_FIND_DATAW* fd, bool link) {
    Listing* l = walk->user;
    if (!glob_matches(fd->cFileName, l->glob)) return true;
    if (l->total++ < l->offset || l->returned >= l->limit) return true;
    JsonWriter* w = l->writer;
    ++l->returned;
    jw_obj_begin(w);
    answer_path(w, walk->policy, "path", path);
    const char* name = strrchr(path, '\\');
    jw_kstr(w, "name", name ? name + 1 : path);
    jw_kstr(w, "kind", link ? "link" : (fd->dwFileAttributes & FILE_ATTRIBUTE_DIRECTORY) ? "folder" : "file");
    jw_kint(w, "size", find_size(fd));
    uint64_t ticks = ((uint64_t)fd->ftLastWriteTime.dwHighDateTime << 32) | fd->ftLastWriteTime.dwLowDateTime;
    jw_kint(w, "mtime", (long long)(ticks / 10000000) - INT64_C(11644473600));
    jw_obj_end(w);
    return true;
}

static void list_tool(McpCall* c, const McpFilesPolicy* p) {
    Path path;
    if (!resolve(c, p, text_arg(c, "path", "/Project"), MCP_ACCESS_READ, path)) return;
    PathLock lock = {0};
    bool opened = lock_dirs(p, path, false, &lock);
    Listing list = { &c->body, json_get_str(c->args, "glob", ""),
        bounded(c->args, "offset", 0, 0, INT_MAX), bounded(c->args, "limit", 200, 1, MCP_LIST_MAX) };
    Walk walk = { p, list_visit, &list, MCP_ACCESS_READ, (unsigned)bounded(c->args, "depth", 1, 1, MCP_LIST_DEPTH_MAX) };
    jw_obj_begin(&c->body);
    answer_path(&c->body, p, "path", path);
    jw_key(&c->body, "entries");
    jw_arr_begin(&c->body);
    bool ok = opened && walk_dir(&walk, path, 1);
    jw_arr_end(&c->body);
    mcp_page(&c->body, list.total, list.offset, list.returned);
    if (!ok) jw_kbool(&c->body, "truncated", true);
    jw_obj_end(&c->body);
    unlock_path(&lock);
    if (!opened) mcp_fail(c, "Can't list this directory.");
}

typedef struct ReadSlice {
    uint64_t offset, next, first_line, next_line;
    DWORD received;
} ReadSlice;

static bool read_slice(HANDLE h, char* data, DWORD cap, uint64_t total, const JsonValue* args, bool text, ReadSlice* slice) {
    slice->offset = position_arg(args, "offset", 0);
    if (slice->offset > total) slice->offset = total;
    bool by_line = text && (json_get(args, "line") || json_get(args, "lines"));
    unsigned lines = text ? (unsigned)bounded(args, "lines", MCP_READ_LINES_MAX, 1, MCP_READ_LINES_MAX) : UINT_MAX;
    if (by_line) {
        slice->first_line = position_arg(args, "line", 1);
        if (!slice->first_line) slice->first_line = 1;
        uint64_t line = 1;
        slice->offset = 0;
        char buf[65536];
        DWORD got;
        while (line < slice->first_line) {
            if (!ReadFile(h, buf, sizeof buf, &got, NULL)) return false;
            if (!got) break;
            for (DWORD i = 0; i < got; ++i) {
                ++slice->offset;
                if (buf[i] == '\n' && ++line == slice->first_line) break;
            }
        }
    }
    if (!seek_file(h, slice->offset) || !ReadFile(h, data, cap, &slice->received, NULL)) return false;
    if (text) {
        unsigned found = 0;
        for (DWORD i = 0; i < slice->received; ++i) {
            if (data[i] != '\n' || ++found < lines) continue;
            slice->received = i + 1;
            break;
        }
        slice->next_line = slice->first_line + found;
        // A byte limit may land in the middle of a multibyte character.
        if (slice->offset + slice->received < total && !text_valid(data, slice->received)) {
            DWORD n = slice->received;
            for (unsigned i = 0; i < 3 && n; ++i)
                if (text_valid(data, --n)) { slice->received = n; break; }
        }
    }
    slice->next = slice->offset + slice->received;
    data[slice->received] = 0;
    return true;
}

static void read_tool(McpCall* c, const McpFilesPolicy* p) {
    Path path;
    if (!resolve(c, p, text_arg(c, "path", NULL), MCP_ACCESS_READ, path)) return;
    HANDLE h = open_checked(p, path, GENERIC_READ, FILE_SHARE_READ, OPEN_EXISTING);
    bool text = !strcmp(json_get_str(c->args, "encoding", "text"), "text");
    int max = text ? MCP_READ_TEXT_MAX : MCP_READ_B64_MAX;
    DWORD cap = (DWORD)bounded(c->args, "length", max, 1, max);
    char* data = malloc((size_t)cap + 1);
    uint64_t size = h == INVALID_HANDLE_VALUE ? UINT64_MAX : file_size(h);
    char hash[17];
    ReadSlice slice = {0};
    bool ok = data && size != UINT64_MAX && file_hash(h, hash) && read_slice(h, data, cap, size, c->args, text, &slice);
    if (h != INVALID_HANDLE_VALUE) CloseHandle(h);
    if (!ok) mcp_fail(c, "Can't read this file.");
    else if (text && !text_valid(data, slice.received)) mcp_fail(c, "This range is not UTF-8 text. Use base64 or a text boundary.");
    else {
        char* encoded = text ? data : mcp_base64(data, slice.received);
        if (!encoded) mcp_fail(c, "Out of memory encoding the file.");
        else {
            JsonWriter* w = &c->body;
            jw_obj_begin(w);
            answer_path(w, p, "path", path);
            jw_kstr(w, "encoding", text ? "text" : "base64");
            jw_kstr(w, "content", encoded);
            jw_kstr(w, "hash", hash);
            jw_kint(w, "total_size", size);
            jw_kint(w, "offset", slice.offset);
            if (slice.first_line) jw_kint(w, "line", slice.first_line);
            if (slice.next < size) {
                jw_kint(w, "next_offset", slice.next);
                if (slice.first_line && slice.received && data[slice.received - 1] == '\n')
                    jw_kint(w, "next_line", slice.next_line);
            }
            jw_obj_end(w);
        }
        if (!text) free(encoded);
    }
    free(data);
}


static bool remove_tree(const McpFilesPolicy* p, const char* path) {
    HANDLE h = open_disk(path, DELETE | FILE_READ_ATTRIBUTES, FILE_SHARE_READ | FILE_SHARE_WRITE,
                         OPEN_EXISTING, FILE_FLAG_OPEN_REPARSE_POINT | FILE_FLAG_BACKUP_SEMANTICS);
    if (h == INVALID_HANDLE_VALUE) return missing_error(GetLastError());
    // A final reparse point is removed as a link, never traversed.
    BY_HANDLE_FILE_INFORMATION info;
    bool ok = GetFileInformationByHandle(h, &info) && mcp_files_handle_ok(p, (intptr_t)h, path);
    if (ok && (info.dwFileAttributes & FILE_ATTRIBUTE_DIRECTORY) && !(info.dwFileAttributes & FILE_ATTRIBUTE_REPARSE_POINT)) {
        Path mask;
        WidePath wide;
        ok = path_join(mask, path, "*") && disk_path(mask, wide);
        WIN32_FIND_DATAW fd;
        HANDLE find = ok ? FindFirstFileW(wide, &fd) : INVALID_HANDLE_VALUE;
        if (find == INVALID_HANDLE_VALUE) ok = ok && GetLastError() == ERROR_FILE_NOT_FOUND;
        else {
            do {
                if (!wcscmp(fd.cFileName, L".") || !wcscmp(fd.cFileName, L"..")) continue;
                Path name, child;
                ok = to_utf8(fd.cFileName, name, PATH_CAP) && path_join(child, path, name) && remove_tree(p, child);
            } while (ok && FindNextFileW(find, &fd));
            if (ok && GetLastError() != ERROR_NO_MORE_FILES) ok = false;
            FindClose(find);
        }
    }
    FILE_DISPOSITION_INFO remove = { TRUE };
    if (ok) ok = SetFileInformationByHandle(h, FileDispositionInfo, &remove, sizeof remove) != 0;
    CloseHandle(h);
    return ok;
}

static bool temp_file(const McpFilesPolicy* p, const char* path, Path temp, HANDLE* h) {
    int n = snprintf(temp, PATH_CAP, "%s.mcp-%lu-%lu.tmp", path, GetCurrentProcessId(), InterlockedIncrement(&g_sequence));
    if (n < 0 || n >= PATH_CAP) return false;
    *h = open_checked(p, temp, GENERIC_WRITE | DELETE, FILE_SHARE_READ, CREATE_NEW);
    return *h != INVALID_HANDLE_VALUE;
}

typedef struct TrashRecord {
    char id[48], what[16];
    Path original;
    uint64_t bytes;
    time_t when;
} TrashRecord;

static void write_record(JsonWriter* w, const TrashRecord* r) {
    jw_obj_begin(w);
    jw_kstr(w, "id", r->id);
    jw_kstr(w, "original", r->original);
    jw_kint(w, "when", r->when);
    jw_kint(w, "bytes", r->bytes);
    jw_kstr(w, "what", r->what);
    jw_obj_end(w);
}

static bool trash_id_valid(const char* id) {
    if (!id || strlen(id) < 17 || strlen(id) >= sizeof(((TrashRecord*)0)->id)) return false;
    for (size_t i = 0; id[i]; ++i)
        if (i == 8 || i == 15 ? id[i] != '-' : !isdigit((unsigned char)id[i])) return false;
    return true;
}

static bool trash_paths(const McpFilesPolicy* p, const TrashRecord* r, Path dir, Path info, Path payload) {
    Path files, normalized;
    if (!trash_id_valid(r->id) || lexical(r->original, normalized) != MCP_PATH_OK || strcmp(r->original, normalized) ||
        !inside(r->original, p->project) || equals(r->original, p->project) || !*p->trash) return false;
    const char* rel = r->original + strlen(p->project);
    if (*rel == '\\') ++rel;
    return path_join(dir, p->trash, r->id) && path_join(info, dir, "record.json") &&
           path_join(files, dir, "files") && path_join(payload, files, rel);
}

static bool load_record(const McpFilesPolicy* p, const char* id, TrashRecord* out) {
    Path dir, info;
    if (!trash_id_valid(id) || !path_join(dir, p->trash, id) || !path_join(info, dir, "record.json")) return false;
    PathLock lock = {0};
    HANDLE h = INVALID_HANDLE_VALUE;
    if (lock_dirs(p, dir, false, &lock)) h = open_checked(p, info, GENERIC_READ, FILE_SHARE_READ, OPEN_EXISTING);
    char data[PATH_CAP * 3];
    DWORD n;
    bool ok = h != INVALID_HANDLE_VALUE && ReadFile(h, data, sizeof data, &n, NULL) && n < sizeof data;
    if (h != INVALID_HANDLE_VALUE) CloseHandle(h);
    unlock_path(&lock);
    if (!ok) return false;
    JsonDoc doc = {0};
    ok = json_parse(data, n, &doc, NULL, 0);
    if (ok) {
        const JsonValue* root = &doc.root;
        const JsonValue* original = json_get(root, "original");
        ok = !strcmp(json_get_str(root, "id", ""), id) && original && original->type == JSON_STRING &&
             strlen(original->str) == original->count && path_copy(out->original, sizeof out->original, original->str) &&
             path_copy(out->what, sizeof out->what, json_get_str(root, "what", ""));
        if (ok) {
            strcpy(out->id, id);
            out->bytes = position_arg(root, "bytes", 0);
            out->when = (time_t)position_arg(root, "when", 0);
        }
    }
    json_free(&doc);
    return ok;
}

static bool trash_put(const McpFilesPolicy* p, HANDLE h, const char* path, uint64_t size, const char* what, TrashRecord* r) {
    if (!inside(path, p->project) || equals(path, p->project) || !*p->trash) return false;
    r->when = time(NULL);
    r->bytes = size;
    strcpy(r->original, path);
    snprintf(r->what, sizeof r->what, "%s", what);
    struct tm t;
    if (localtime_s(&t, &r->when)) return false;
    char stamp[24];
    if (!strftime(stamp, sizeof stamp, "%Y%m%d-%H%M%S", &t)) return false;
    Path dir, info, payload;
    PathLock lock = {0}, entry = {0};
    HANDLE metadata = INVALID_HANDLE_VALUE;
    bool fresh = false;
    snprintf(r->id, sizeof r->id, "%s-%010lu%010lu", stamp, InterlockedIncrement(&g_sequence), GetCurrentProcessId());
    bool ok = trash_paths(p, r, dir, info, payload) && lock_dirs(p, p->trash, true, &lock);
    if (ok) {
        WidePath wide;
        ok = disk_path(dir, wide) && CreateDirectoryW(wide, NULL);
        fresh = ok;
    }
    if (ok) ok = lock_parent(p, payload, true, &entry);
    if (ok) metadata = open_checked(p, info, GENERIC_WRITE | DELETE, 0, CREATE_NEW);
    if (metadata != INVALID_HANDLE_VALUE) {
        JsonWriter w;
        jw_init(&w);
        write_record(&w, r);
        ok = !w.fail && write_bytes(metadata, w.buf, w.len);
        jw_free(&w);
        if (!ok) remove_handle(metadata);
        CloseHandle(metadata);
        if (ok) ok = rename_handle(h, payload, false);
    } else ok = false;
    unlock_path(&entry);
    if (!ok && fresh) remove_tree(p, dir);
    unlock_path(&lock);
    return ok;
}

typedef struct TrashIndex {
    TrashRecord* records;
    size_t count, capacity;
    uint64_t bytes;
} TrashIndex;

static int compare_records(const void* a, const void* b) {
    const TrashRecord* x = a;
    const TrashRecord* y = b;
    if (x->when != y->when) return x->when < y->when ? -1 : 1;
    return strcmp(x->id, y->id);
}

static bool scan_trash(const McpFilesPolicy* p, TrashIndex* index) {
    if (!*p->trash) return true;
    if (attributes(p->trash) == INVALID_FILE_ATTRIBUTES) return missing_error(GetLastError());
    PathLock lock = {0};
    Path mask;
    WidePath wide;
    bool ok = lock_dirs(p, p->trash, false, &lock) && path_join(mask, p->trash, "*") && disk_path(mask, wide);
    WIN32_FIND_DATAW fd;
    HANDLE find = ok ? FindFirstFileW(wide, &fd) : INVALID_HANDLE_VALUE;
    if (find == INVALID_HANDLE_VALUE) ok = ok && GetLastError() == ERROR_FILE_NOT_FOUND;
    else {
        do {
            if (!(fd.dwFileAttributes & FILE_ATTRIBUTE_DIRECTORY) || (fd.dwFileAttributes & FILE_ATTRIBUTE_REPARSE_POINT)) continue;
            char id[48];
            TrashRecord r;
            Path dir, info, payload;
            if (!to_utf8(fd.cFileName, id, sizeof id) || !load_record(p, id, &r) ||
                !trash_paths(p, &r, dir, info, payload) || attributes(payload) == INVALID_FILE_ATTRIBUTES) continue;
            if (index->count == index->capacity) {
                size_t next = index->capacity ? index->capacity * 2 : 16;
                TrashRecord* records = realloc(index->records, next * sizeof *records);
                if (!records) { ok = false; break; }
                index->records = records;
                index->capacity = next;
            }
            index->records[index->count++] = r;
            index->bytes += r.bytes;
        } while (FindNextFileW(find, &fd));
        if (GetLastError() != ERROR_NO_MORE_FILES) ok = false;
        FindClose(find);
    }
    unlock_path(&lock);
    if (ok && index->count > 1) qsort(index->records, index->count, sizeof *index->records, compare_records);
    return ok;
}

static bool trash_refresh(const McpFilesPolicy* p, TrashIndex* index, bool trim, bool empty, const char* preserve) {
    if (!scan_trash(p, index)) return false;
    if (!*p->trash || attributes(p->trash) == INVALID_FILE_ATTRIBUTES) return true;
    PathLock lock = {0};
    bool ok = lock_dirs(p, p->trash, false, &lock);
    if (!ok) { unlock_path(&lock); return false; }
    size_t count = 0;
    time_t expiration = time(NULL) - 30 * 24 * 60 * 60;
    for (size_t i = 0; i < index->count; ++i) {
        TrashRecord* r = &index->records[i];
        bool expired = trim && (r->when < expiration || index->bytes > MCP_TRASH_MAX_BYTES);
        if ((empty || expired) && (!preserve || strcmp(r->id, preserve))) {
            Path dir;
            if (path_join(dir, p->trash, r->id) && remove_tree(p, dir)) {
                index->bytes -= r->bytes;
                continue;
            }
            ok = false;
        }
        index->records[count++] = *r;
    }
    index->count = count;
    Path path, temp;
    HANDLE h = INVALID_HANDLE_VALUE;
    if (path_join(path, p->trash, "index.jsonl") && temp_file(p, path, temp, &h)) {
        bool written = true;
        for (size_t i = 0; written && i < count; ++i) {
            JsonWriter w;
            jw_init(&w);
            write_record(&w, &index->records[i]);
            written = !w.fail && write_bytes(h, w.buf, w.len) && write_bytes(h, "\n", 1);
            jw_free(&w);
        }
        if (!written || !rename_handle(h, path, true)) {
            remove_handle(h);
            ok = false;
        }
        CloseHandle(h);
    } else ok = false;
    unlock_path(&lock);
    return ok;
}

static bool tree_check(const McpFilesPolicy* p, const char* path, McpAccess access, uint64_t* bytes, bool* links) {
    PathLock lock = {0};
    Walk w = { .policy = p, .access = access, .max_depth = 64, .strict = true };
    bool ok = lock_dirs(p, path, false, &lock) && walk_dir(&w, path, 1);
    unlock_path(&lock);
    *bytes = w.bytes;
    *links = w.links;
    return ok;
}

static bool can_change_tree(const McpFilesPolicy* p, const char* path) {
    Path old;
    if (old_config(p, old) && inside(old, path)) return false;
    if (inside(p->project, path) || inside(p->engine, path) || inside(p->config, path) ||
        inside(p->cache, path) || inside(p->trash, path)) return false;
    for (size_t i = 0; i < COUNT(p->key_files); ++i)
        if (inside(p->key_files[i], path)) return false;
    if (p->full_access && system_path(path, true)) return false;
    return true;
}

static HANDLE open_existing_for_change(const McpFilesPolicy* p, const char* path, bool* missing) {
    HANDLE h = open_checked(p, path, GENERIC_READ | DELETE, FILE_SHARE_READ, OPEN_EXISTING);
    *missing = h == INVALID_HANDLE_VALUE && missing_error(GetLastError());
    return h;
}

static bool put_file(McpCall* c, const McpFilesPolicy* p, const char* path, HANDLE input,
                     const char* data, size_t size, const char* mode, const char* expected,
                     bool folders, const char* what) {
    PathLock lock = {0};
    bool ok = lock_parent(p, path, folders, &lock);
    Path temp;
    HANDLE h = INVALID_HANDLE_VALUE, old = INVALID_HANDLE_VALUE;
    bool missing = false, saved = false;
    const char* error = "Can't open the verified destination directory or file.";
    TrashRecord backup;
    if (ok) {
        old = open_existing_for_change(p, path, &missing);
        ok = missing || old != INVALID_HANDLE_VALUE;
    }
    uint64_t old_size = missing || !ok ? 0 : file_size(old);
    if (ok && old_size == UINT64_MAX) ok = false;
    if (ok && ((!missing && !strcmp(mode, "create")) || (missing && !strcmp(what, "edit")))) {
        ok = false;
        error = missing ? "The file to edit is missing." : "The destination exists. Choose overwrite or append.";
    }
    if (ok && expected) {
        char hash[17];
        if (missing || !file_hash(old, hash) || _stricmp(hash, expected)) {
            ok = false;
            error = "expect_hash did not match. Read the file again.";
        }
    }
    if (ok) {
        error = "Couldn't prepare the new file.";
        ok = temp_file(p, path, temp, &h);
        if (ok && !missing && !strcmp(mode, "append")) ok = copy_bytes(old, h);
        if (ok) ok = input != INVALID_HANDLE_VALUE ? copy_bytes(input, h) : write_bytes(h, data, size);
    }
    if (ok && !missing && inside(path, p->project) && old_size <= MCP_TRASH_BACKUP_MAX) {
        error = "Couldn't back up the original. The file was preserved.";
        ok = saved = trash_put(p, old, path, old_size, what, &backup);
    }
    if (old != INVALID_HANDLE_VALUE && !saved) { CloseHandle(old); old = INVALID_HANDLE_VALUE; }
    if (ok) {
        error = "Couldn't put the new file in place.";
        ok = rename_handle(h, path, !missing && !saved);
        if (!ok && saved && !rename_handle(old, path, false))
            error = "Couldn't put the new file in place; the original is recoverable in trash.";
    }
    if (old != INVALID_HANDLE_VALUE) CloseHandle(old);
    if (h != INVALID_HANDLE_VALUE) {
        if (!ok) remove_handle(h);
        CloseHandle(h);
    }
    unlock_path(&lock);
    if (!ok) {
        mcp_fail(c, "%s", error);
        return false;
    }
    JsonWriter* w = &c->body;
    jw_obj_begin(w);
    answer_path(w, p, "path", path);
    jw_kint(w, "bytes", size);
    if (saved) jw_kstr(w, "backup_id", backup.id);
    else if (!missing) jw_kstr(w, "backup", "No backup outside the project or over the backup size limit.");
    jw_obj_end(w);
    return true;
}

static void write_tool(McpCall* c, const McpFilesPolicy* p) {
    Path path;
    if (!resolve(c, p, text_arg(c, "path", NULL), MCP_ACCESS_WRITE, path)) return;
    const JsonValue* value = json_get(c->args, "content");
    const char* data = json_str(value, "");
    size_t size = value ? value->count : 0;
    const char* encoding = json_get_str(c->args, "encoding", "text");
    char* decoded = NULL;
    if (!strcmp(encoding, "base64")) {
        DWORD n = 0;
        if (size > 4u * ((MCP_WRITE_MAX + 2u) / 3u) ||
            (size && (!text_arg(c, "content", "") || !CryptStringToBinaryA(data, (DWORD)size, CRYPT_STRING_BASE64 | CRYPT_STRING_STRICT,
                NULL, &n, NULL, NULL) || n > MCP_WRITE_MAX))) {
            mcp_fail(c, "Invalid base64 or content exceeds the write limit.");
            return;
        }
        if (n) {
            decoded = malloc(n);
            if (!decoded || !CryptStringToBinaryA(data, (DWORD)size, CRYPT_STRING_BASE64 | CRYPT_STRING_STRICT,
                (BYTE*)decoded, &n, NULL, NULL)) {
                free(decoded);
                mcp_fail(c, "Can't decode base64.");
                return;
            }
            data = decoded;
        }
        size = n;
    } else if (size > MCP_WRITE_MAX || !text_valid(data, size)) {
        mcp_fail(c, "Content must be valid UTF-8 text within the write limit.");
        return;
    }
    const char* expected = text_arg(c, "expect_hash", NULL);
    if (json_get(c->args, "expect_hash") && !expected) mcp_fail(c, "Invalid expect_hash.");
    else put_file(c, p, path, INVALID_HANDLE_VALUE, data, size, json_get_str(c->args, "mode", "create"),
                  expected, json_get_bool(c->args, "make_folders", true), "overwrite");
    free(decoded);
}

static void edit_tool(McpCall* c, const McpFilesPolicy* p) {
    Path path;
    if (!resolve(c, p, text_arg(c, "path", NULL), MCP_ACCESS_WRITE, path)) return;
    const char* old = text_arg(c, "old", NULL);
    const char* new_text = text_arg(c, "new", NULL);
    if (!old || !new_text || !*old || !text_valid(old, strlen(old)) || !text_valid(new_text, strlen(new_text))) {
        mcp_fail(c, "Use non-empty UTF-8 old text and UTF-8 replacement text.");
        return;
    }
    HANDLE h = open_checked(p, path, GENERIC_READ, FILE_SHARE_READ, OPEN_EXISTING);
    uint64_t size = h == INVALID_HANDLE_VALUE ? UINT64_MAX : file_size(h);
    char hash[17], *data = NULL;
    DWORD n = 0;
    if (size <= MCP_WRITE_MAX) data = malloc((size_t)size + 1);
    bool ok = data && file_hash(h, hash) && ReadFile(h, data, (DWORD)size, &n, NULL) && n == size && text_valid(data, n);
    if (h != INVALID_HANDLE_VALUE) CloseHandle(h);
    const char* expected = text_arg(c, "expect_hash", hash);
    if (!ok || !expected || _stricmp(expected, hash)) {
        free(data);
        mcp_fail(c, "Can't edit the file. Check UTF-8, size and expect_hash.");
        return;
    }
    data[n] = 0;
    size_t old_len = strlen(old), new_len = strlen(new_text), count = 0;
    for (const char* match = strstr(data, old); match; match = strstr(match + old_len, old)) ++count;
    if (!count || (count != 1 && !json_get_bool(c->args, "all", false))) {
        free(data);
        mcp_fail(c, "Expected exactly one match, or set all=true for multiple matches (found %zu).", count);
        return;
    }
    uint64_t result_size = n - (uint64_t)count * old_len + (uint64_t)count * new_len;
    char* result = result_size <= MCP_WRITE_MAX ? malloc((size_t)result_size + 1) : NULL;
    if (!result) {
        free(data);
        mcp_fail(c, "The replacement exceeds the write limit or available memory.");
        return;
    }
    char* out = result;
    const char* src = data;
    for (const char* match = strstr(src, old); match; match = strstr(src, old)) {
        size_t prefix = (size_t)(match - src);
        memcpy(out, src, prefix);
        out += prefix;
        memcpy(out, new_text, new_len);
        out += new_len;
        src = match + old_len;
    }
    strcpy(out, src);
    put_file(c, p, path, INVALID_HANDLE_VALUE, result, (size_t)result_size, "overwrite", hash, false, "edit");
    free(result);
    free(data);
}


extern void* mcp_regex_compile(const char* pattern, bool exact_case);
extern int mcp_regex_matches(const void* regex, const char* text, size_t length);
extern void mcp_regex_free(void* regex);

typedef struct Search {
    JsonWriter* writer;
    const char* query;
    const char* glob;
    void* regex;
    double deadline;
    uint64_t bytes;
    unsigned files;
    int limit, hits;
    bool exact_case, names, cut, regex_error;
} Search;

static bool search_hit(Walk* walk, const char* path, unsigned line, char* text) {
    Search* s = walk->user;
    if (s->regex && re_time_seconds() > s->deadline) {
        s->cut = true;
        return false;
    }
    int match = s->regex ? mcp_regex_matches(s->regex, text, strlen(text)) :
                s->exact_case ? strstr(text, s->query) != NULL : mcp_icontains(text, s->query);
    if (match < 0) {
        s->regex_error = true;
        return false;
    }
    if (!match) return true;
    if (s->hits == s->limit) {
        s->cut = true;
        return false;
    }
    ++s->hits;
    size_t n = strlen(text);
    if (n > 512) {
        n = 512;
        while (((unsigned char)text[n] & 0xc0) == 0x80) --n;
    }
    char saved = text[n];
    text[n] = 0;
    jw_obj_begin(s->writer);
    answer_path(s->writer, walk->policy, "path", path);
    if (line) jw_kint(s->writer, "line", line);
    jw_kstr(s->writer, "text", text);
    jw_obj_end(s->writer);
    text[n] = saved;
    return true;
}

static bool search_file(Walk* walk, const char* path) {
    Search* s = walk->user;
    HANDLE h = open_checked(walk->policy, path, GENERIC_READ, FILE_SHARE_READ, OPEN_EXISTING);
    if (h == INVALID_HANDLE_VALUE) return true;
    uint64_t size = file_size(h);
    if (size > MCP_SEARCH_FILE_MAX) { CloseHandle(h); return true; }
    if (s->bytes + size > MCP_SEARCH_BYTES_MAX) {
        CloseHandle(h);
        s->cut = true;
        return false;
    }
    char* data = malloc((size_t)size + 1);
    DWORD n = 0;
    bool read = data && ReadFile(h, data, (DWORD)size, &n, NULL);
    CloseHandle(h);
    if (!read) { free(data); return true; }
    s->bytes += n;
    if (!text_valid(data, n)) { free(data); return true; }
    data[n] = 0;
    bool ok = true;
    unsigned line = 1;
    for (char* start = data; *start && ok; ++line) {
        char* stop = strchr(start, '\n');
        if (stop) *stop = 0;
        size_t len = strlen(start);
        if (len && start[len - 1] == '\r') start[len - 1] = 0;
        ok = search_hit(walk, path, line, start);
        if (!stop) break;
        start = stop + 1;
    }
    free(data);
    return ok;
}

static bool search_visit(Walk* walk, const char* path, const WIN32_FIND_DATAW* fd, bool link) {
    Search* s = walk->user;
    if (link || (!s->names && (fd->dwFileAttributes & FILE_ATTRIBUTE_DIRECTORY))) return true;
    if (s->files >= MCP_SEARCH_FILES_MAX) {
        s->cut = true;
        return false;
    }
    ++s->files;
    if (!glob_matches(fd->cFileName, s->glob)) return true;
    if (!s->names) return search_file(walk, path);
    Path name;
    return !to_utf8(fd->cFileName, name, PATH_CAP) || search_hit(walk, path, 0, name);
}

static void search_tool(McpCall* c, const McpFilesPolicy* p) {
    Path path;
    if (!resolve(c, p, text_arg(c, "path", "/Project"), MCP_ACCESS_READ, path)) return;
    const char* query = text_arg(c, "query", NULL);
    Search s = { .writer = &c->body, .query = query, .glob = json_get_str(c->args, "glob", ""),
                 .limit = bounded(c->args, "limit", MCP_SEARCH_HITS_MAX, 1, MCP_SEARCH_HITS_MAX),
                 .names = json_get_bool(c->args, "names_only", false), .exact_case = json_get_bool(c->args, "case", false) };
    if (!query || !*query || strlen(query) >= PATH_CAP) {
        mcp_fail(c, "Give a non-empty query under 1024 UTF-8 bytes.");
        return;
    }
    if (json_get_bool(c->args, "regex", false)) {
        s.regex = mcp_regex_compile(query, s.exact_case);
        if (!s.regex) {
            mcp_fail(c, "Invalid or overly complex regular expression.");
            return;
        }
        s.deadline = re_time_seconds() + 3.0;
    }
    PathLock lock = {0};
    DWORD attrs = attributes(path);
    bool folder = attrs != INVALID_FILE_ATTRIBUTES && (attrs & FILE_ATTRIBUTE_DIRECTORY);
    bool opened = attrs != INVALID_FILE_ATTRIBUTES && (folder ? lock_dirs(p, path, false, &lock) : lock_parent(p, path, false, &lock));
    Walk walk = { .policy = p, .visit = search_visit, .user = &s, .access = MCP_ACCESS_READ, .max_depth = 64 };
    jw_obj_begin(&c->body);
    jw_key(&c->body, "hits");
    jw_arr_begin(&c->body);
    bool ok = opened;
    if (ok && folder) ok = walk_dir(&walk, path, 1);
    else if (ok) {
        WidePath wide;
        WIN32_FIND_DATAW fd;
        HANDLE find = disk_path(path, wide) ? FindFirstFileW(wide, &fd) : INVALID_HANDLE_VALUE;
        ok = find != INVALID_HANDLE_VALUE;
        if (ok) {
            ok = search_visit(&walk, path, &fd, (fd.dwFileAttributes & FILE_ATTRIBUTE_REPARSE_POINT) != 0);
            FindClose(find);
        }
    }
    jw_arr_end(&c->body);
    jw_kint(&c->body, "files", s.files);
    jw_kint(&c->body, "bytes_scanned", s.bytes);
    jw_kint(&c->body, "returned", s.hits);
    jw_kbool(&c->body, "truncated", s.cut || !ok);
    jw_obj_end(&c->body);
    unlock_path(&lock);
    mcp_regex_free(s.regex);
    if (!opened) mcp_fail(c, "Can't open the search path.");
    if (s.regex_error) mcp_fail(c, "Regular expression exceeded the matcher complexity limit. Try a simpler pattern.");
}

static void folder_tool(McpCall* c, const McpFilesPolicy* p) {
    Path path;
    if (!resolve(c, p, text_arg(c, "path", NULL), MCP_ACCESS_WRITE, path)) return;
    PathLock lock = {0};
    bool ok = lock_dirs(p, path, true, &lock);
    unlock_path(&lock);
    if (!ok) { mcp_fail(c, "Can't create this directory."); return; }
    jw_obj_begin(&c->body);
    answer_path(&c->body, p, "path", path);
    jw_obj_end(&c->body);
}

typedef struct TreeCopy {
    const char* source;
    const char* stage;
    const char* destination;
    JsonWriter skipped;
} TreeCopy;

static bool copy_tree_visit(Walk* walk, const char* src, const WIN32_FIND_DATAW* fd, bool link) {
    TreeCopy* copy = walk->user;
    if (link) {
        Path shown;
        short_path(walk->policy, src, shown, PATH_CAP);
        jw_str(&copy->skipped, shown);
        return !copy->skipped.fail;
    }
    const char* rel = src + strlen(copy->source);
    while (*rel == '\\') ++rel;
    Path dst, stage;
    if (!path_join(dst, copy->destination, rel) || deny(walk->policy, dst, MCP_ACCESS_WRITE) != MCP_PATH_OK ||
        !path_join(stage, copy->stage, rel)) return false;
    PathLock lock = {0};
    if (!lock_parent(walk->policy, stage, false, &lock)) { unlock_path(&lock); return false; }
    if (fd->dwFileAttributes & FILE_ATTRIBUTE_DIRECTORY) {
        WidePath wide;
        bool ok = disk_path(stage, wide) && CreateDirectoryW(wide, NULL);
        unlock_path(&lock);
        return ok;
    }
    HANDLE in = open_checked(walk->policy, src, GENERIC_READ, FILE_SHARE_READ, OPEN_EXISTING);
    if (in == INVALID_HANDLE_VALUE) { unlock_path(&lock); return false; }
    uint64_t size = file_size(in);
    walk->bytes -= find_size(fd);
    bool within_limit = size <= MCP_TREE_BYTES_MAX - walk->bytes;
    if (within_limit) walk->bytes += size;
    HANDLE out = within_limit ? open_checked(walk->policy, stage, GENERIC_WRITE, FILE_SHARE_READ, CREATE_NEW) : INVALID_HANDLE_VALUE;
    bool ok = out != INVALID_HANDLE_VALUE && copy_bytes(in, out);
    CloseHandle(in);
    if (out != INVALID_HANDLE_VALUE) CloseHandle(out);
    unlock_path(&lock);
    return ok;
}

static bool copy_tree(McpCall* c, const McpFilesPolicy* p, const char* from, const char* to) {
    Path stage;
    int len = snprintf(stage, sizeof stage, "%s.mcp-%lu-%lu.tmp", to, GetCurrentProcessId(), InterlockedIncrement(&g_sequence));
    if (len < 0 || len >= (int)sizeof stage) return false;
    PathLock source = {0}, destination = {0};
    WidePath wide;
    bool created = lock_dirs(p, from, false, &source) && lock_parent(p, to, false, &destination) &&
                   disk_path(stage, wide) && CreateDirectoryW(wide, NULL);
    HANDLE root = created ? open_checked(p, stage, DELETE | FILE_READ_ATTRIBUTES, FILE_SHARE_READ | FILE_SHARE_WRITE, OPEN_EXISTING)
                          : INVALID_HANDLE_VALUE;
    TreeCopy copy = { .source = from, .stage = stage, .destination = to };
    jw_init(&copy.skipped);
    jw_arr_begin(&copy.skipped);
    Walk walk = { .policy = p, .visit = copy_tree_visit, .user = &copy, .access = MCP_ACCESS_READ, .max_depth = 64, .strict = true };
    bool ok = root != INVALID_HANDLE_VALUE && walk_dir(&walk, from, 1) && rename_handle(root, to, false);
    jw_arr_end(&copy.skipped);
    if (root != INVALID_HANDLE_VALUE) CloseHandle(root);
    if (created && !ok) remove_tree(p, stage);
    unlock_path(&source);
    unlock_path(&destination);
    if (ok) {
        jw_obj_begin(&c->body);
        answer_path(&c->body, p, "from", from);
        answer_path(&c->body, p, "to", to);
        jw_kint(&c->body, "bytes", walk.bytes);
        jw_key(&c->body, "skipped_links");
        jw_raw(&c->body, copy.skipped.buf);
        jw_obj_end(&c->body);
    }
    jw_free(&copy.skipped);
    return ok;
}

static bool move_item(McpCall* c, const McpFilesPolicy* p, const char* from, const char* to,
                      const char* what, bool allow_replace, bool restore) {
    PathLock src = {0}, dst = {0};
    DWORD attrs = attributes(from);
    bool folder = attrs != INVALID_FILE_ATTRIBUTES && (attrs & FILE_ATTRIBUTE_DIRECTORY);
    bool ok = attrs != INVALID_FILE_ATTRIBUTES && lock_parent(p, from, false, &src) && lock_parent(p, to, restore, &dst);
    HANDLE in = INVALID_HANDLE_VALUE, old = INVALID_HANDLE_VALUE;
    const char* error = "Couldn't open the verified source or destination.";
    TrashRecord backup;
    bool missing = false, saved = false;
    if (ok) {
        in = open_checked(p, from, DELETE | FILE_READ_ATTRIBUTES, FILE_SHARE_READ | FILE_SHARE_WRITE, OPEN_EXISTING);
        old = open_existing_for_change(p, to, &missing);
        ok = in != INVALID_HANDLE_VALUE && (missing || old != INVALID_HANDLE_VALUE);
    }
    if (ok && !missing) {
        uint64_t bytes = file_size(old);
        if (!allow_replace || folder || bytes == UINT64_MAX) {
            ok = false;
            error = "The destination exists. Overwrite applies to files only.";
        } else if (restore && bytes > MCP_TRASH_MAX_BYTES) {
            ok = false;
            error = "The existing file is too large to back up for a restore.";
        } else if (inside(to, p->project) && (bytes <= MCP_TRASH_BACKUP_MAX || restore)) {
            error = "Couldn't back up the destination. Both paths were preserved.";
            ok = saved = trash_put(p, old, to, bytes, what, &backup);
        }
    }
    if (old != INVALID_HANDLE_VALUE && !saved) { CloseHandle(old); old = INVALID_HANDLE_VALUE; }
    if (ok) {
        error = "Couldn't move the path. Moves require the same volume and an available destination.";
        ok = rename_handle(in, to, !missing && !saved);
        if (!ok && saved && !rename_handle(old, to, false))
            error = "Couldn't move the path; the destination's previous file is recoverable in trash.";
    }
    if (in != INVALID_HANDLE_VALUE) CloseHandle(in);
    if (old != INVALID_HANDLE_VALUE) CloseHandle(old);
    unlock_path(&dst);
    unlock_path(&src);
    if (!ok) {
        mcp_fail(c, "%s", error);
        return false;
    }
    jw_obj_begin(&c->body);
    if (!restore) answer_path(&c->body, p, "from", from);
    answer_path(&c->body, p, "path", to);
    if (saved) jw_kstr(&c->body, "backup_id", backup.id);
    else if (!missing) jw_kstr(&c->body, "backup", "No backup outside the project or over the backup size limit.");
    jw_obj_end(&c->body);
    return true;
}

typedef struct ValidateDest { const char* from; const char* to; bool links_ok; } ValidateDest;

static bool validate_destination(Walk* walk, const char* from, const WIN32_FIND_DATAW* fd, bool link) {
    (void)fd;
    const ValidateDest* v = walk->user;
    if (link && !v->links_ok) return false;
    const char* rel = from + strlen(v->from);
    while (*rel == '\\') ++rel;
    Path to;
    return path_join(to, v->to, rel) && deny(walk->policy, to, MCP_ACCESS_WRITE) == MCP_PATH_OK;
}

static bool check_destination_tree(const McpFilesPolicy* p, const char* from, const char* to, bool restoring) {
    PathLock lock = {0};
    ValidateDest v = { from, to, restoring };
    Walk w = { .policy = p, .visit = validate_destination, .user = &v, .access = restoring ? MCP_ACCESS_READ : MCP_ACCESS_WRITE,
               .max_depth = 64, .strict = true };
    bool ok = lock_dirs(p, from, false, &lock) && walk_dir(&w, from, 1);
    unlock_path(&lock);
    return ok;
}

static void transfer_tool(McpCall* c, const McpFilesPolicy* p, bool move) {
    Path from, to;
    if (!resolve(c, p, text_arg(c, "from", NULL), move ? MCP_ACCESS_WRITE : MCP_ACCESS_READ, from) ||
        !resolve(c, p, text_arg(c, "to", NULL), MCP_ACCESS_WRITE, to)) return;
    if (inside(to, from) || inside(from, to)) {
        mcp_fail(c, "Choose distinct paths; a source and destination cannot contain one another.");
        return;
    }
    DWORD attrs = attributes(from);
    if (attrs == INVALID_FILE_ATTRIBUTES) { mcp_fail(c, "The source does not exist."); return; }
    bool folder = (attrs & FILE_ATTRIBUTE_DIRECTORY) != 0;
    bool overwrite = json_get_bool(c->args, "overwrite", false);
    if (move) {
        if (folder && (!can_change_tree(p, from) || !check_destination_tree(p, from, to, false))) {
            mcp_fail(c, "The directory exceeds the tree limits or contains links or protected paths.");
            return;
        }
        move_item(c, p, from, to, "move", overwrite, false);
    } else if (folder) {
        if (!copy_tree(c, p, from, to))
            mcp_fail(c, "Can't copy this directory. Check the tree limits, access policy and that the destination is new.");
    } else {
        HANDLE in = open_checked(p, from, GENERIC_READ, FILE_SHARE_READ, OPEN_EXISTING);
        if (in == INVALID_HANDLE_VALUE) { mcp_fail(c, "Can't open the verified source file."); return; }
        uint64_t size = file_size(in);
        if (size <= MCP_TREE_BYTES_MAX) put_file(c, p, to, in, NULL, (size_t)size, overwrite ? "overwrite" : "create", NULL, false, "overwrite");
        else mcp_fail(c, "The file exceeds the copy limit.");
        CloseHandle(in);
    }
}

static bool recycle_item(const char* path) {
    WidePath wide;
    if (!to_wide(path, wide, (int)COUNT(wide))) return false;
    HRESULT apartment = CoInitializeEx(NULL, COINIT_APARTMENTTHREADED);
    if (FAILED(apartment) && apartment != RPC_E_CHANGED_MODE) return false;
    IFileOperation* op = NULL;
    IShellItem* item = NULL;
    BOOL aborted = TRUE;
    bool ok = SUCCEEDED(CoCreateInstance(&CLSID_FileOperation, NULL, CLSCTX_INPROC_SERVER, &IID_IFileOperation, (void**)&op)) &&
              SUCCEEDED(IFileOperation_SetOperationFlags(op, FOFX_RECYCLEONDELETE | FOF_ALLOWUNDO | FOF_SILENT |
                                                       FOF_NOERRORUI | FOF_NOCONFIRMATION)) &&
              SUCCEEDED(SHCreateItemFromParsingName(wide, NULL, &IID_IShellItem, (void**)&item)) &&
              SUCCEEDED(IFileOperation_DeleteItem(op, item, NULL)) && SUCCEEDED(IFileOperation_PerformOperations(op)) &&
              SUCCEEDED(IFileOperation_GetAnyOperationsAborted(op, &aborted)) && !aborted;
    if (item) IShellItem_Release(item);
    if (op) IFileOperation_Release(op);
    if (SUCCEEDED(apartment)) CoUninitialize();
    return ok && attributes(path) == INVALID_FILE_ATTRIBUTES && missing_error(GetLastError());
}

static bool delete_one(McpCall* c, const McpFilesPolicy* p, const char* value) {
    Path path;
    char why[256];
    McpPathVerdict verdict = mcp_files_check(p, value, MCP_ACCESS_WRITE, path, PATH_CAP, NULL, 0, why, sizeof why);
    PathLock lock = {0};
    HANDLE h = INVALID_HANDLE_VALUE;
    bool ok = false;
    bool recycled = false;
    TrashRecord backup;
    if (verdict == MCP_PATH_OK) {
        DWORD attrs = attributes(path);
        bool folder = attrs != INVALID_FILE_ATTRIBUTES && (attrs & FILE_ATTRIBUTE_DIRECTORY);
        uint64_t bytes = 0;
        bool links = false;
        ok = attrs != INVALID_FILE_ATTRIBUTES && (!folder ||
            (can_change_tree(p, path) && tree_check(p, path, MCP_ACCESS_WRITE, &bytes, &links))) &&
            lock_parent(p, path, false, &lock);
        if (ok) {
            h = open_checked(p, path, DELETE | (folder ? FILE_READ_ATTRIBUTES : GENERIC_READ),
                             FILE_SHARE_READ | (folder ? FILE_SHARE_WRITE : 0), OPEN_EXISTING);
            ok = h != INVALID_HANDLE_VALUE;
        }
        if (ok && !folder) bytes = file_size(h), ok = bytes != UINT64_MAX;
        if (ok && inside(path, p->project))
            ok = bytes <= MCP_TRASH_MAX_BYTES && trash_put(p, h, path, bytes, "delete", &backup);
        else if (ok) {
            // The shell identifies its input by path. Pin the verified parent and check the
            // identity immediately before handing it off to the Recycle Bin.
            CloseHandle(h);
            h = INVALID_HANDLE_VALUE;
            ok = recycled = recycle_item(path);
        }
        if (!ok) snprintf(why, sizeof why, "Couldn't delete safely. Check tree limits, protected descendants and trash availability.");
    }
    if (h != INVALID_HANDLE_VALUE) CloseHandle(h);
    unlock_path(&lock);
    jw_obj_begin(&c->body);
    if (verdict == MCP_PATH_OK) answer_path(&c->body, p, "path", path);
    else if (value) jw_kstr(&c->body, "path", value);
    if (!ok) jw_kstr(&c->body, "error", why);
    else if (recycled) jw_kstr(&c->body, "note", "Sent to the system Recycle Bin. The MCP cannot restore it.");
    else jw_kstr(&c->body, "id", backup.id);
    jw_obj_end(&c->body);
    return ok;
}

bool mcp_files_trash_asset(McpCall* c, const McpFilesPolicy* p, const char* path) {
    return delete_one(c, p, path);
}

bool mcp_files_tree_allowed(const McpFilesPolicy* p, const char* path, McpAccess access) {
    DWORD attr = attributes(path);
    uint64_t bytes;
    bool links;
    return (attr != INVALID_FILE_ATTRIBUTES && !(attr & FILE_ATTRIBUTE_REPARSE_POINT) &&
            (!(attr & FILE_ATTRIBUTE_DIRECTORY) || (tree_check(p, path, access, &bytes, &links) && !links)));
}

bool mcp_files_check_under(const McpFilesPolicy* p, const char* root, const char* path, McpAccess access,
                           char* out, size_t cap) {
    Path abs_root, expected, abs, lexical_path;
    if (lexical(root, expected) != MCP_PATH_OK || !absolute_path(expected) ||
        canonical(expected, abs_root) != MCP_PATH_OK ||
        lexical(path, lexical_path) != MCP_PATH_OK || !inside(lexical_path, expected)) return false;
    McpFilesPolicy scoped = *p;
    scoped.full_access = true;
    return path_verdict(&scoped, lexical_path, access, abs) == MCP_PATH_OK &&
           inside(abs, abs_root) && path_copy(out, cap, abs);
}

static void delete_tool(McpCall* c, const McpFilesPolicy* p) {
    const JsonValue* paths = json_get(c->args, "paths");
    size_t count = json_len(paths);
    if (!count || count > MCP_LIST_MAX) { mcp_fail(c, "Supply 1 to 1000 paths."); return; }
    for (size_t i = 0; i < count; ++i) {
        const JsonValue* val = json_at(paths, i);
        if (!val || val->type != JSON_STRING || strlen(val->str) != val->count) {
            mcp_fail(c, "Every path must be a string without NUL characters.");
            return;
        }
    }
    size_t done = 0;
    jw_obj_begin(&c->body);
    jw_key(&c->body, "results");
    jw_arr_begin(&c->body);
    for (size_t i = 0; i < count; ++i) done += delete_one(c, p, json_at(paths, i)->str);
    jw_arr_end(&c->body);
    jw_kint(&c->body, "deleted", done);
    jw_obj_end(&c->body);
    c->is_error = done != count;
}

static void trash_tool(McpCall* c, const McpFilesPolicy* p) {
    if (!strcmp(json_get_str(c->args, "action", "list"), "list")) {
        TrashIndex index = {0};
        if (!scan_trash(p, &index)) mcp_fail(c, "Can't read the project trash.");
        else {
            int offset = bounded(c->args, "offset", 0, 0, INT_MAX);
            int limit = bounded(c->args, "limit", 200, 1, MCP_LIST_MAX);
            int returned = 0;
            jw_obj_begin(&c->body);
            jw_key(&c->body, "entries");
            jw_arr_begin(&c->body);
            for (size_t i = (size_t)offset; i < index.count && returned < limit; ++i, ++returned) {
                TrashRecord r = index.records[index.count - 1 - i];
                Path display;
                short_path(p, r.original, display, sizeof display);
                strcpy(r.original, display);
                write_record(&c->body, &r);
            }
            jw_arr_end(&c->body);
            jw_kint(&c->body, "bytes", index.bytes);
            mcp_page(&c->body, (int)index.count, offset, returned);
            jw_obj_end(&c->body);
        }
        free(index.records);
        return;
    }
    const char* id = text_arg(c, "id", NULL);
    TrashRecord r;
    Path dir, info, payload, to;
    if (!load_record(p, id, &r) || !trash_paths(p, &r, dir, info, payload)) {
        mcp_fail(c, "Unknown trash id. List the trash first.");
        return;
    }
    if (!resolve(c, p, r.original, MCP_ACCESS_WRITE, to)) return;
    if (!equals(to, r.original)) { mcp_fail(c, "The original path now points somewhere else."); return; }
    DWORD attrs = attributes(payload);
    if (attrs != INVALID_FILE_ATTRIBUTES && (attrs & FILE_ATTRIBUTE_DIRECTORY) &&
        !check_destination_tree(p, payload, to, true)) {
        mcp_fail(c, "Restoring this directory would exceed the limits or touch a protected path.");
        return;
    }
    if (move_item(c, p, payload, to, "overwrite", json_get_bool(c->args, "overwrite", false), true)) {
        PathLock lock = {0};
        if (lock_dirs(p, p->trash, false, &lock)) remove_tree(p, dir);
        unlock_path(&lock);
    }
}


typedef struct FilesJob {
    McpFilesPolicy policy;
    McpCall* call;
    uint64_t trash_bytes;
    int trash_entries;
    bool done, dirty, stats_ready, empty;
} FilesJob;

static void files_work(AsyncTask* task, void* arg) {
    (void)task;
    FilesJob* job = arg;
    McpCall* c = job->call;
    const McpFilesPolicy* p = &job->policy;
    const McpTool* tool = c ? mcp_tool_find(c->name) : NULL;
    bool write = tool && (tool->flags & MCP_TOOL_WRITES_DISK);
    bool list_trash = c && !strcmp(c->name, "trash") && !strcmp(json_get_str(c->args, "action", "list"), "list");
    if (c) {
        if (!strcmp(c->name, "list_files")) list_tool(c, p);
        else if (!strcmp(c->name, "read_file")) read_tool(c, p);
        else if (!strcmp(c->name, "write_file")) write_tool(c, p);
        else if (!strcmp(c->name, "edit_file")) edit_tool(c, p);
        else if (!strcmp(c->name, "search_files")) search_tool(c, p);
        else if (!strcmp(c->name, "make_folder")) folder_tool(c, p);
        else if (!strcmp(c->name, "copy_path")) transfer_tool(c, p, false);
        else if (!strcmp(c->name, "move_path")) transfer_tool(c, p, true);
        else if (!strcmp(c->name, "delete_path")) delete_tool(c, p);
        else if (!strcmp(c->name, "trash")) trash_tool(c, p);
    }
    job->dirty = write && !list_trash;
    if (job->dirty || job->empty || !c) {
        TrashIndex index = {0};
        bool trim = c && strcmp(c->name, "make_folder");
        job->stats_ready = job->dirty || job->empty ? trash_refresh(p, &index, trim, job->empty, NULL) : scan_trash(p, &index);
        job->trash_bytes = index.bytes;
        job->trash_entries = (int)index.count;
        free(index.records);
    }
}

static void files_done(AsyncTask* task, void* arg, bool ok) {
    (void)task;
    FilesJob* job = arg;
    if (job->stats_ready) {
        Path root;
        project_root(root, sizeof root);
        Path current;
        if (project_file()[0] && root_path(root, current) && equals(current, job->policy.project)) {
            g_trash_bytes = job->trash_bytes;
            g_trash_entries = job->trash_entries;
        }
    }
    if (job->dirty) content_mark_dirty();
    if (!job->call) {
        g_emptying = false;
        free(job);
        return;
    }
    --g_file_jobs;
    if (!ok) mcp_fail(job->call, "The file job stopped before completion.");
    job->done = true;
}

static bool file_run(McpCall* c, struct Editor* ed, double now) {
    (void)ed;
    (void)now;
    if (c->mod_state) return ((FilesJob*)c->mod_state)->done;
    if (g_emptying) { mcp_fail(c, "The trash is being emptied. Try again in a moment."); return true; }
    McpFilesPolicy p;
    if (!mcp_files_snapshot(&p)) { mcp_fail(c, "Can't resolve the editor, project or configuration roots."); return true; }
    if (!strcmp(c->name, "file_access")) { access_tool(c, &p); return true; }
    FilesJob* job = calloc(1, sizeof *job);
    if (!job) { mcp_fail(c, "Out of memory starting the file job."); return true; }
    job->policy = p;
    job->call = c;
    c->mod_state = job;
    c->mod_free = free;
    c->stage = 1;
    ++g_file_jobs;
    // Even small replies can touch a slow drive or hash a large file.
    if (async_ready()) async_run("MCP files", files_work, files_done, job, ASYNC_HIDDEN);
    else { files_work(NULL, job); files_done(NULL, job, true); }
    return job->done;
}

void mcp_files_trash_stats(uint64_t* bytes, int* entries) {
    if (bytes) *bytes = g_trash_bytes;
    if (entries) *entries = g_trash_entries;
}

bool mcp_files_trash_empty(void) {
    if (g_emptying || g_file_jobs || mcp_uictl_tainted()) return false;
    FilesJob* job = calloc(1, sizeof *job);
    if (!job) return false;
    if (!mcp_files_snapshot(&job->policy) || !*job->policy.trash) { free(job); return false; }
    job->empty = g_emptying = true;
    if (async_ready()) async_run("MCP trash", files_work, files_done, job, ASYNC_HIDDEN);
    else { files_work(NULL, job); files_done(NULL, job, true); }
    return true;
}

static void files_reset(void) {
    g_trash_bytes = 0;
    g_trash_entries = 0;
    if (!async_ready() || !project_file()[0]) return;
    FilesJob* job = calloc(1, sizeof *job);
    if (!job) return;
    if (!mcp_files_snapshot(&job->policy)) { free(job); return; }
    async_run("MCP trash", files_work, files_done, job, ASYNC_HIDDEN);
}

static bool script_deny(const char* path, bool write) { (void)path; (void)write; return false; }

static bool script_guard(const char* path, bool write) {
    Path lexical_path, checked, saved;
    if (!path || lexical(path, lexical_path) != MCP_PATH_OK || !absolute_path(lexical_path) ||
        path_verdict(&g_script_policy, path, write ? MCP_ACCESS_WRITE : MCP_ACCESS_READ, checked) != MCP_PATH_OK ||
        !equals(lexical_path, checked)) return false;
    return !write || (*g_script_policy.project && path_join(saved, g_script_policy.project, "Saved") && inside(checked, saved));
}

bool mcp_files_script_guard_begin(void) {
    bool ok = mcp_files_snapshot(&g_script_policy);
    g_script_path_guard = ok ? script_guard : script_deny;
    return ok;
}

void mcp_files_script_guard_end(void) { g_script_path_guard = NULL; }

void mcp_files_play_guard(void) {
    if (!g_full_access && (mcp_server_in_call() || mcp_uictl_tainted())) mcp_files_script_guard_begin();
}

bool mcp_files_script_write(McpCall* c, const char* path, const char* code) {
    if (g_emptying) { mcp_fail(c, "The trash is being emptied. Try again in a moment."); return false; }
    McpFilesPolicy p;
    Path abs;
    if (!mcp_files_snapshot(&p)) { mcp_fail(c, "Can't resolve the project roots."); return false; }
    if (!resolve(c, &p, path, MCP_ACCESS_WRITE, abs)) return false;
    size_t size = strlen(code);
    if (size > MCP_WRITE_MAX || !text_valid(code, size)) {
        mcp_fail(c, "Script code must be UTF-8 and within the write limit.");
        return false;
    }
    if (!put_file(c, &p, abs, INVALID_HANDLE_VALUE, code, size, "overwrite", NULL, true, "overwrite")) return false;
    TrashIndex index = {0};
    if (trash_refresh(&p, &index, true, false, NULL)) {
        g_trash_bytes = index.bytes;
        g_trash_entries = (int)index.count;
    }
    free(index.records);
    jw_free(&c->body);
    jw_init(&c->body);
    return true;
}

#else

// File tools require the platform's checked path and recoverable trash implementation.
bool mcp_files_snapshot(McpFilesPolicy* out) { memset(out, 0, sizeof *out); return false; }
McpPathVerdict mcp_files_check(const McpFilesPolicy* p, const char* path, McpAccess access, char* abs, size_t abs_cap,
                               char* short_path, size_t short_cap, char* why, size_t why_cap) {
    (void)p; (void)path; (void)access; (void)abs; (void)abs_cap; (void)short_path; (void)short_cap;
    if (why && why_cap) snprintf(why, why_cap, "Checked file operations are unavailable on this platform.");
    return MCP_PATH_IO;
}
bool mcp_files_handle_ok(const McpFilesPolicy* p, intptr_t handle, const char* abs) {
    (void)p; (void)handle; (void)abs;
    return false;
}
bool mcp_files_full_access(void) { return false; }
bool mcp_files_set_full_access(bool on) { (void)on; return false; }
void mcp_files_server_stopped(void) {}
FILE* mcp_files_open_stream(const McpFilesPolicy* p, const char* path, const char* mode) {
    (void)p; (void)path; (void)mode;
    return NULL;
}
bool mcp_files_trash_asset(McpCall* c, const McpFilesPolicy* p, const char* path) {
    (void)c; (void)p; (void)path;
    return false;
}
bool mcp_files_tree_allowed(const McpFilesPolicy* p, const char* path, McpAccess access) {
    (void)p; (void)path; (void)access;
    return false;
}
bool mcp_files_check_under(const McpFilesPolicy* p, const char* root, const char* path, McpAccess access,
                           char* out, size_t cap) {
    (void)p; (void)root; (void)path; (void)access; (void)out; (void)cap;
    return false;
}
void mcp_files_trash_stats(uint64_t* bytes, int* entries) {
    if (bytes) *bytes = 0;
    if (entries) *entries = 0;
}
bool mcp_files_trash_empty(void) { return false; }
static bool script_deny(const char* path, bool write) { (void)path; (void)write; return false; }
bool mcp_files_script_guard_begin(void) { g_script_path_guard = script_deny; return false; }
void mcp_files_script_guard_end(void) { g_script_path_guard = NULL; }
bool mcp_files_ui_restricted(void) { return mcp_uictl_tainted(); }
void mcp_files_play_guard(void) {
    if (mcp_server_in_call() || mcp_uictl_tainted()) mcp_files_script_guard_begin();
}
bool mcp_files_script_write(McpCall* c, const char* path, const char* code) {
    (void)path; (void)code;
    mcp_fail(c, "Checked file operations are unavailable on this platform.");
    return false;
}
static void files_reset(void) {}
static bool file_run(McpCall* c, struct Editor* ed, double now) {
    (void)ed; (void)now;
    mcp_fail(c, "Checked file operations are unavailable on this platform.");
    return true;
}
#endif

#define S "\"type\":\"string\""
#define N "\"type\":\"integer\",\"minimum\":0"
#define B "\"type\":\"boolean\""
#define FIELD(key, type) "\"" key "\":{" type "}"
#define PATH FIELD("path", S)
#define OBJ(properties) "{\"type\":\"object\",\"properties\":{" properties "}"
#define END "}"
#define NEED1(a) ",\"required\":[\"" a "\"]}"
#define NEED2(a, b) ",\"required\":[\"" a "\",\"" b "\"]}"
#define NEED3(a, b, c) ",\"required\":[\"" a "\",\"" b "\",\"" c "\"]}"
#define ENC FIELD("encoding", S ",\"enum\":[\"text\",\"base64\"]")
#define PAGE FIELD("offset", N) "," FIELD("limit", N)
#define OVERWRITE FIELD("overwrite", B)
#define TRANSFER OBJ(FIELD("from", S) "," FIELD("to", S) "," OVERWRITE) NEED2("from", "to")
#define WRITE MCP_TOOL_WRITES_DISK
#define PROJECT MCP_TOOL_NEEDS_PROJECT

static const McpTool k_files[] = {
    { "file_access", "File access", "Show file access roots and per-call limits.",
      OBJ("") END, true, false, 0, file_run, "[{}]", NULL, "list_files", "Use list_files to browse a root." },
    { "list_files", "List files", "List a directory by page. Recursive walks list links and skip their targets.",
      OBJ(PATH "," FIELD("depth", N) "," FIELD("glob", S) "," PAGE) END,
      true, false, 0, file_run, "[{\"path\":\"/Content\",\"depth\":1}]", "Check the path and root with file_access.",
      "file_access, read_file, search_files", "Read a result with read_file or continue at next_offset." },
    { "read_file", "Read file", "Read a section as UTF-8 text or base64 and hash the whole file on a worker.",
      OBJ(PATH "," FIELD("offset", N) "," FIELD("length", N) "," FIELD("line", N) "," FIELD("lines", N) "," ENC) NEED1("path"),
      true, false, 0, file_run, "[{\"path\":\"/Project/Saved/notes.txt\",\"line\":1,\"lines\":10}]",
      "Use base64 for binary data.", "list_files, write_file, edit_file", "Use next_offset to continue or expect_hash when editing." },
    { "write_file", "Write file", "Create, replace or append to a file atomically. Eligible originals go to trash.",
      OBJ(PATH "," FIELD("content", S) "," ENC "," FIELD("mode", S ",\"enum\":[\"create\",\"overwrite\",\"append\"]") ","
          FIELD("expect_hash", S) "," FIELD("make_folders", B)) NEED2("path", "content"),
      false, true, WRITE, file_run, "[{\"path\":\"/Project/Saved/notes.txt\",\"content\":\"Hello\\n\"}]",
      "Read again if expect_hash conflicts. Choose overwrite or append for an existing path.", "read_file, edit_file, trash", NULL },
    { "edit_file", "Edit file", "Replace exact UTF-8 text atomically, saving the original when eligible.",
      OBJ(PATH "," FIELD("old", S) "," FIELD("new", S) "," FIELD("all", B) "," FIELD("expect_hash", S)) NEED3("path", "old", "new"),
      false, true, WRITE, file_run, "[{\"path\":\"/Project/Saved/notes.txt\",\"old\":\"Hello\",\"new\":\"Hi\"}]",
      "Supply exactly one match or set all=true.", "read_file, write_file, trash", NULL },
    { "search_files", "Search files", "Search file text or names, with an optional regular expression. Runs on a worker.",
      OBJ(PATH "," FIELD("query", S) "," FIELD("regex", B) "," FIELD("case", B) "," FIELD("glob", S) ","
          FIELD("names_only", B) "," FIELD("limit", N)) NEED1("query"),
      true, false, 0, file_run, "[{\"path\":\"/Project/Saved\",\"query\":\"Hello\",\"glob\":\"*.txt\"}]",
      "Narrow the search path or glob if truncated.", "list_files, read_file", NULL },
    { "make_folder", "Make folder", "Create a directory and missing parents.",
      OBJ(PATH) NEED1("path"), false, false, WRITE, file_run, "[{\"path\":\"/Project/Saved/Notes\"}]",
      NULL, "list_files, write_file", NULL },
    { "copy_path", "Copy path", "Copy a file or directory on a worker. Directory copies skip links.",
      TRANSFER, false, true, WRITE, file_run, "[{\"from\":\"/Project/Saved/notes.txt\",\"to\":\"/Project/Saved/copy.txt\"}]",
      "Use a new directory destination or set overwrite for a file.", "move_path, list_files", NULL },
    { "move_path", "Move path", "Rename or move a file or directory on the same volume. Eligible overwritten files go to trash.",
      TRANSFER, false, true, WRITE, file_run, "[{\"from\":\"/Project/Saved/copy.txt\",\"to\":\"/Project/Saved/moved.txt\"}]",
      "Use a new directory destination or set overwrite for a file.", "copy_path, delete_path, trash", NULL },
    { "delete_path", "Delete paths", "Send project paths to its trash and external paths to the system Recycle Bin.",
      OBJ(FIELD("paths", "\"type\":\"array\",\"items\":{" S "}")) NEED1("paths"),
      false, true, WRITE, file_run, "[{\"paths\":[\"/Project/Saved/moved.txt\"]}]",
      "Protected descendants prevent deleting a directory.", "list_files, trash", "Use trash with the returned id to restore a project item." },
    { "trash", "Project trash", "List or restore recoverable project files.",
      OBJ(FIELD("action", S ",\"enum\":[\"list\",\"restore\"]") "," FIELD("id", S) "," OVERWRITE "," PAGE) END,
      false, true, WRITE | PROJECT, file_run, "[{\"action\":\"list\"}]",
      "List for an id. Restore requires a free destination or overwrite=true for a file.", "delete_path, write_file", NULL },
};

const McpModule g_mcp_module_files = {
    "files", k_files, (int)(sizeof k_files / sizeof k_files[0]),
    "\n## Files\n"
    "Use file_access to see the roots. /Content and /Project allow project file changes. /Engine is read-only. "
    "The user can grant session-only full disk access from the MCP window. Use read_file before edit_file and include its hash. "
    "Use trash to list or restore eligible backups and deletions. Prefer asset tools for changes that need to preserve references.\n",
    files_reset
};
