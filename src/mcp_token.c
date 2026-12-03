
#include "mcp_files.h"
#include "mcp_internal.h"

#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#ifdef _WIN32
#define WIN32_LEAN_AND_MEAN
#include <windows.h>
#include <bcrypt.h>
#include <shlobj.h>
#else
#include <errno.h>
#include <fcntl.h>
#include <sys/stat.h>
#include <sys/random.h>
#include <unistd.h>
#endif

static bool config_path(char* out, size_t cap) {
#ifdef _WIN32
    // APPDATA also supports the editor's isolated test profile.
    const wchar_t* roaming = _wgetenv(L"APPDATA");
    wchar_t* known = NULL;
    if (!roaming || !*roaming) {
        if (FAILED(SHGetKnownFolderPath(&FOLDERID_RoamingAppData, 0, NULL, &known))) return false;
        roaming = known;
    }
    wchar_t dir[MCP_PATH_MAX];
    int n = swprintf(dir, MCP_PATH_MAX, L"%ls\\Rivora", roaming);
    if (known) CoTaskMemFree(known);
    return n > 0 && WideCharToMultiByte(CP_UTF8, 0, dir, -1, out, (int)cap, NULL, NULL) > 0;
#else
    const char* home = getenv("HOME");
    int n = home && *home ? snprintf(out, cap, "%s/.config/realengine", home) : -1;
    return n >= 0 && (size_t)n < cap;
#endif
}

bool mcp_token_path(char* out, size_t cap) {
    char dir[MCP_PATH_MAX];
    if (!config_path(dir, sizeof dir)) return false;
    int n = snprintf(out, cap, "%s%s", dir,
#ifdef _WIN32
                     "\\mcp_token.txt"
#else
                     "/mcp_token.txt"
#endif
    );
    return n > 0 && (size_t)n < cap;
}

static bool system_random(unsigned char* bytes, size_t size) {
#ifdef _WIN32
    return BCryptGenRandom(NULL, bytes, (ULONG)size, BCRYPT_USE_SYSTEM_PREFERRED_RNG) == 0;
#else
    if (getrandom(bytes, size, 0) == (ssize_t)size) return true;
    int fd = open("/dev/urandom", O_RDONLY | O_CLOEXEC);
    if (fd < 0) return false;
    size_t used = 0;
    while (used < size) {
        ssize_t n = read(fd, bytes + used, size - used);
        if (n < 0 && errno == EINTR) continue;
        if (n <= 0) break;
        used += (size_t)n;
    }
    close(fd);
    return used == size;
#endif
}

static bool random_hex(char out[MCP_TOKEN_HEX + 1]) {
    static const char digits[] = "0123456789abcdef";
    unsigned char bytes[MCP_TOKEN_BYTES];
    if (!system_random(bytes, sizeof bytes)) return false;
    for (int i = 0; i < MCP_TOKEN_BYTES; ++i) {
        out[i * 2] = digits[bytes[i] >> 4];
        out[i * 2 + 1] = digits[bytes[i] & 15];
    }
    out[MCP_TOKEN_HEX] = 0;
    return true;
}

#ifdef _WIN32
static bool token_wide(const char* text, wchar_t out[MCP_PATH_MAX]) {
    return MultiByteToWideChar(CP_UTF8, MB_ERR_INVALID_CHARS, text, -1, out, MCP_PATH_MAX) > 0;
}
#endif

static bool token_read(const char* path, char out[MCP_TOKEN_HEX + 1], bool* missing) {
    char buf[MCP_TOKEN_HEX + 1];
#ifdef _WIN32
    wchar_t wide[MCP_PATH_MAX];
    if (!token_wide(path, wide)) return false;
    HANDLE h = CreateFileW(wide, GENERIC_READ, FILE_SHARE_READ | FILE_SHARE_DELETE, NULL, OPEN_EXISTING,
                           FILE_FLAG_OPEN_REPARSE_POINT, NULL);
    if (h == INVALID_HANDLE_VALUE) {
        DWORD err = GetLastError();
        *missing = err == ERROR_FILE_NOT_FOUND || err == ERROR_PATH_NOT_FOUND;
        return false;
    }
    BY_HANDLE_FILE_INFORMATION info;
    DWORD n = 0;
    bool read_ok = GetFileInformationByHandle(h, &info) &&
        !(info.dwFileAttributes & (FILE_ATTRIBUTE_REPARSE_POINT | FILE_ATTRIBUTE_DIRECTORY)) &&
        ReadFile(h, buf, sizeof buf, &n, NULL);
    CloseHandle(h);
#else
    int fd = open(path, O_RDONLY | O_CLOEXEC | O_NOFOLLOW | O_NONBLOCK);
    if (fd < 0) {
        *missing = errno == ENOENT;
        return false;
    }
    struct stat st;
    bool read_ok = !fstat(fd, &st) && S_ISREG(st.st_mode) && st.st_uid == geteuid() && !(st.st_mode & 077);
    ssize_t n = read_ok ? read(fd, buf, sizeof buf) : -1;
    close(fd);
    read_ok = read_ok && n >= 0;
#endif
    if (!read_ok) return false;
    *missing = true; // a malformed regular file may be replaced
    if (n != MCP_TOKEN_HEX) return false;
    for (size_t i = 0; i < MCP_TOKEN_HEX; ++i)
        if (!strchr("0123456789abcdef", buf[i]) || !buf[i]) return false;
    memcpy(out, buf, MCP_TOKEN_HEX);
    out[MCP_TOKEN_HEX] = 0;
    return true;
}

static bool token_save(const char* path, char out[MCP_TOKEN_HEX + 1], bool replace) {
    char suffix[MCP_TOKEN_HEX + 1], tmp[MCP_PATH_MAX], dir[MCP_PATH_MAX];
    if (!random_hex(out) || !random_hex(suffix) || !config_path(dir, sizeof dir)) return false;
    int n = snprintf(tmp, sizeof tmp, "%s.%.16s.tmp", path, suffix);
    if (n < 0 || n >= (int)sizeof tmp) return false;
#ifdef _WIN32
    wchar_t wd[MCP_PATH_MAX], wp[MCP_PATH_MAX], wt[MCP_PATH_MAX];
    if (!token_wide(dir, wd) || !token_wide(path, wp) || !token_wide(tmp, wt)) return false;
    CreateDirectoryW(wd, NULL);
    DWORD attrs = GetFileAttributesW(wd);
    if (attrs == INVALID_FILE_ATTRIBUTES || (attrs & FILE_ATTRIBUTE_REPARSE_POINT)) return false;
    HANDLE h = CreateFileW(wt, GENERIC_WRITE, 0, NULL, CREATE_NEW, FILE_ATTRIBUTE_NORMAL, NULL);
    if (h == INVALID_HANDLE_VALUE) return false;
    DWORD written = 0;
    bool ok = WriteFile(h, out, MCP_TOKEN_HEX, &written, NULL) && written == MCP_TOKEN_HEX && FlushFileBuffers(h);
    CloseHandle(h);
    ok = ok && MoveFileExW(wt, wp, replace ? MOVEFILE_REPLACE_EXISTING : 0);
    if (!ok) DeleteFileW(wt);
#else
    const char* home = getenv("HOME");
    char parent[MCP_PATH_MAX];
    int len = home ? snprintf(parent, sizeof parent, "%s/.config", home) : -1;
    if (len < 0 || len >= (int)sizeof parent) return false;
    mkdir(parent, 0700);
    mkdir(dir, 0700);
    int fd = open(tmp, O_WRONLY | O_CREAT | O_EXCL | O_CLOEXEC, 0600);
    if (fd < 0) return false;
    bool ok = write(fd, out, MCP_TOKEN_HEX) == MCP_TOKEN_HEX && !fsync(fd);
    if (close(fd)) ok = false;
    ok = ok && (replace ? !rename(tmp, path) : !link(tmp, path));
    unlink(tmp);
#endif
    return ok;
}

bool mcp_token_load(char out[MCP_TOKEN_HEX + 1], bool create) {
    char path[MCP_PATH_MAX];
    bool missing = false;
    if (!mcp_token_path(path, sizeof path)) return false;
    if (token_read(path, out, &missing)) return true;
    if (!create || !missing) return false;
    // Each editor publishes a complete token. If another instance won creation, use its token.
    if (token_save(path, out, false)) return true;
    missing = false;
    if (token_read(path, out, &missing)) return true;
    return missing && token_save(path, out, true);
}

// Internal disk operation. The editor only reaches it through the guarded server action.
bool mcp_token_replace_file(char out[MCP_TOKEN_HEX + 1]) {
    char path[MCP_PATH_MAX];
    return mcp_token_path(path, sizeof path) && token_save(path, out, true);
}

bool mcp_token_equal(const char* given, size_t given_len, const char expected[MCP_TOKEN_HEX + 1]) {
    unsigned char padded[MCP_TOKEN_HEX] = {0};
    if (given) memcpy(padded, given, given_len < sizeof padded ? given_len : sizeof padded);
    volatile unsigned difference = given_len != MCP_TOKEN_HEX;
    for (size_t i = 0; i < sizeof padded; ++i)
        difference |= padded[i] ^ (unsigned char)expected[i];
    return difference == 0;
}
