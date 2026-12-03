// --mcp-test (ctest mcp; mcp.h, notas-dev/mcp.md): the MCP server tested as a client uses it. A thread talks HTTP to
// the editor's server (a port of its own) while the editor runs its frames: the handshake, the tools' list, every kind
// of tool (state, spawn in a batch with a wrong type, modify, get, find, scripts that run and that fail, the API, the
// console, the camera and a picture, delete and undo, Play for a second), a web page's Origin refused, and the stdio
// bridge (rivora_mcp.exe) through pipes. The time of a call there and back is measured. Prints "mcp: ok".
#ifdef _WIN32 // ((lote 3) the test's pipes and processes: Windows' (Linux: the stub at the end)
#define WIN32_LEAN_AND_MEAN
#include <winsock2.h>
#include <ws2tcpip.h>
#include <windows.h>
#include <wincrypt.h>
#include <winioctl.h>

#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include "blueprint.h"
#include "content.h"
#include "editor.h"
#include "io_json.h"
#include "mcp.h"
#include "mcp_internal.h"
#include "mcp_files.h"
#include "mcp_module.h"
#include "mcp_uictl.h"
#include "editor_docs.h"
#include "plugins.h"
#include "platform_files.h"
#include "platform.h"
#include "project.h"
#include "online.h"
#include "runtime_lighting.h"
#include "save_progress.h"
#include "level.h"
#include "level_preload.h"

static char g_test_token[MCP_TOKEN_HEX + 1];
static volatile LONG g_origin_probe; // the client asks the editor's thread for test_ai_origin
static wchar_t g_test_profile[MAX_PATH];

bool mcp_test_isolate_profile(void) {
    wchar_t cwd[MAX_PATH];
    DWORD n = GetCurrentDirectoryW(MAX_PATH, cwd);
    if (!n || n >= MAX_PATH) return false;
    int written = swprintf(g_test_profile, MAX_PATH, L"%ls\\mcp-test-profile-%lu-%llu", cwd,
                          GetCurrentProcessId(), GetTickCount64());
    if (written <= 0 || !CreateDirectoryW(g_test_profile, NULL)) return false;
    wchar_t cache[MAX_PATH];
    if (swprintf(cache, MAX_PATH, L"%ls\\mcp-test-cache", cwd) <= 0 ||
        (!CreateDirectoryW(cache, NULL) && GetLastError() != ERROR_ALREADY_EXISTS)) return false;
    return !_wputenv_s(L"APPDATA", g_test_profile) && !_wputenv_s(L"LOCALAPPDATA", cache);
}

static struct {
    HANDLE thread;
    volatile LONG done;
    bool failed;
    int frames;
    double t_start;
} T;

static void bad(const char* what, const char* got) {
    printf("[RealEngine] FAIL: mcp: %s%s%.400s\n", what, got ? " | got: " : "", got ? got : "");
    T.failed = true;
}

// One HTTP request to the server: the status and the body (malloc'd)
static char* http_auth(const char* method, const char* body, const char* extra_headers, const char* token, int* status) {
    *status = 0;
    SOCKET s = socket(AF_INET, SOCK_STREAM, IPPROTO_TCP);
    struct sockaddr_in a = { 0 };
    a.sin_family = AF_INET, a.sin_port = htons((u_short)mcp_server_port()), a.sin_addr.s_addr = htonl(INADDR_LOOPBACK);
    if (s == INVALID_SOCKET || connect(s, (struct sockaddr*)&a, sizeof a)) {
        if (s != INVALID_SOCKET) closesocket(s);
        return NULL;
    }
    size_t bl = body ? strlen(body) : 0;
    char head[600], auth[128] = "";
    if (token) snprintf(auth, sizeof auth, "Authorization: Bearer %s\r\n", token);
    int hn = snprintf(head, sizeof head, "%s /mcp HTTP/1.1\r\nHost: 127.0.0.1:%d\r\nContent-Type: application/json\r\nAccept: application/json, text/event-stream\r\n"
                      "Content-Length: %zu\r\nConnection: close\r\n%s%s\r\n", method, mcp_server_port(), bl, auth, extra_headers ? extra_headers : "");
    send(s, head, hn, 0);
    if (bl) send(s, body, (int)bl, 0);
    size_t cap = 1 << 20, n = 0;
    char* buf = malloc(cap + 1);
    int k;
    while (buf && (k = recv(s, buf + n, (int)(cap - n), 0)) > 0) {
        n += (size_t)k;
        if (n == cap) {
            char* nb = realloc(buf, cap * 2 + 1);
            if (!nb) break;
            buf = nb, cap *= 2;
        }
    }
    closesocket(s);
    if (!buf) return NULL;
    buf[n] = 0;
    *status = n > 12 ? atoi(buf + 9) : 0;
    if (*status == 401 && !strstr(buf, "WWW-Authenticate: Bearer realm=\"rivora\"\r\n"))
        bad("401 is missing the bearer challenge", NULL);
    char* b = strstr(buf, "\r\n\r\n");
    char* out = _strdup(b ? b + 4 : "");
    free(buf);
    return out;
}

static char* http(const char* method, const char* body, const char* extra_headers, int* status) {
    return http_auth(method, body, extra_headers, g_test_token, status);
}

static int g_id = 1;
static bool save_ui_png(const char* b64) {
    DWORD bytes = 0;
    if (!CryptStringToBinaryA(b64, 0, CRYPT_STRING_BASE64, NULL, &bytes, NULL, NULL) || bytes < 24) return false;
    uint8_t* png = malloc(bytes);
    if (!png) return false;
    bool ok = CryptStringToBinaryA(b64, 0, CRYPT_STRING_BASE64, png, &bytes, NULL, NULL) != 0 &&
              !memcmp(png, "\211PNG\r\n\032\n", 8) && !memcmp(png + 12, "IHDR", 4);
    FILE* f = ok ? re_fopen("mcp-ui-test.png", "wb") : NULL;
    ok = f && fwrite(png, 1, bytes, f) == bytes;
    if (f) ok = fclose(f) == 0 && ok;
    free(png);
    return ok;
}

// A tools/call: the result's text (the tool's JSON, malloc'd); is_error and has_image set
static char* call(const char* tool, const char* args, bool* is_error, bool* has_image) {
    char* msg = malloc(strlen(args) + 256);
    sprintf(msg, "{\"jsonrpc\":\"2.0\",\"id\":%d,\"method\":\"tools/call\",\"params\":{\"name\":\"%s\",\"arguments\":%s}}", g_id++, tool, args);
    int st = 0;
    char* r = http("POST", msg, NULL, &st);
    free(msg);
    *is_error = true;
    if (has_image) *has_image = false;
    if (!r || st != 200) {
        char what[120];
        snprintf(what, sizeof what, "%s: HTTP %d", tool, st);
        bad(what, r);
        free(r);
        return _strdup("");
    }
    JsonDoc d;
    char err[120];
    char* text = NULL;
    if (json_parse(r, strlen(r), &d, err, sizeof err)) {
        const JsonValue* res = json_get(&d.root, "result");
        *is_error = json_get_bool(res, "isError", true);
        const JsonValue* content = json_get(res, "content");
        for (size_t i = 0; i < json_len(content); i++) {
            const JsonValue* c = json_at(content, i);
            if (!strcmp(json_get_str(c, "type", ""), "text") && !text) text = _strdup(json_get_str(c, "text", ""));
            if (has_image && !strcmp(json_get_str(c, "type", ""), "image")) {
                const char* b64 = json_get_str(c, "data", "");
                *has_image = strlen(b64) > 100 && (strcmp(tool, "ui_screenshot") || save_ui_png(b64));
            }
        }
        if (!res) bad(tool, r);
        json_free(&d);
    } else bad("an answer isn't JSON", r);
    free(r);
    return text ? text : _strdup("");
}

static bool has(const char* s, const char* part) { return s && strstr(s, part) != NULL; }

// The bridge: rivora_mcp.exe beside the editor, two lines in, two lines out
static void test_bridge(void) {
    wchar_t exe[MAX_PATH], cmd[MAX_PATH + 64];
    GetModuleFileNameW(NULL, exe, MAX_PATH);
    wchar_t* sl = wcsrchr(exe, L'\\');
    if (!sl) return;
    wcscpy_s(sl + 1, MAX_PATH - (size_t)(sl + 1 - exe), L"rivora_mcp.exe");
    swprintf(cmd, sizeof cmd / sizeof cmd[0], L"\"%ls\" --port %d --no-launch", exe, mcp_server_port());
    SECURITY_ATTRIBUTES sa = { sizeof sa, NULL, TRUE };
    HANDLE in_r, in_w, out_r, out_w;
    CreatePipe(&in_r, &in_w, &sa, 0), CreatePipe(&out_r, &out_w, &sa, 0);
    SetHandleInformation(in_w, HANDLE_FLAG_INHERIT, 0), SetHandleInformation(out_r, HANDLE_FLAG_INHERIT, 0);
    STARTUPINFOW si = { sizeof si };
    si.dwFlags = STARTF_USESTDHANDLES, si.hStdInput = in_r, si.hStdOutput = out_w, si.hStdError = GetStdHandle(STD_ERROR_HANDLE);
    PROCESS_INFORMATION pi;
    if (!CreateProcessW(exe, cmd, NULL, NULL, TRUE, CREATE_NO_WINDOW, NULL, NULL, &si, &pi)) {
        bad("rivora_mcp.exe didn't start (not built beside the editor?)", NULL);
        return;
    }
    CloseHandle(in_r), CloseHandle(out_w);
    const char* lines = "{\"jsonrpc\":\"2.0\",\"id\":1,\"method\":\"initialize\",\"params\":{\"protocolVersion\":\"2025-06-18\",\"capabilities\":{},\"clientInfo\":{\"name\":\"bridge-test\",\"version\":\"1\"}}}\n"
                        "{\"jsonrpc\":\"2.0\",\"method\":\"notifications/initialized\"}\n"
                        "{\"jsonrpc\":\"2.0\",\"id\":2,\"method\":\"tools/list\"}\n";
    DWORD wr;
    WriteFile(in_w, lines, (DWORD)strlen(lines), &wr, NULL);
    CloseHandle(in_w); // (EOF: the bridge ends after answering)
    char buf[1 << 16];
    size_t n = 0;
    DWORD rd;
    while (n < sizeof buf - 1 && ReadFile(out_r, buf + n, (DWORD)(sizeof buf - 1 - n), &rd, NULL) && rd) n += rd;
    buf[n] = 0;
    WaitForSingleObject(pi.hProcess, 10000);
    CloseHandle(pi.hProcess), CloseHandle(pi.hThread), CloseHandle(out_r);
    int nl = 0;
    for (size_t i = 0; i < n; i++) nl += buf[i] == '\n';
    bool ok = nl == 2 && has(buf, "\"rivora-engine\"") && has(buf, "\"spawn_actors\"");
    printf("[RealEngine] mcp: the stdio bridge answered %d lines (%zu bytes): %s\n", nl, n, ok ? "initialize + tools/list" : "WRONG");
    if (!ok) bad("the bridge's answers", buf);
}

// (2026-11-24) The guide: the checks, recipe, batch, inspect_level, tool_help, search, "next"; and the measure of a task
// done before (the 22 tools) and now (one call)
static int actors_now(void) {
    bool e;
    char* t = call("get_editor_state", "{}", &e, NULL);
    const char* p = t ? strstr(t, "\"actors\":") : NULL;
    int n = p ? atoi(p + 9) : -1;
    free(t);
    return n;
}
static size_t g_bytes; // (the answers' size in a measure)
static char* callm(const char* tool, const char* args, bool* e) {
    char* t = call(tool, args, e, NULL);
    g_bytes += t ? strlen(t) : 0;
    return t;
}
static bool write_bmp(const char* path, uint8_t r, uint8_t g, uint8_t b) { // a 4 x 4 picture
    FILE* f = fopen(path, "wb");
    if (!f) return false;
    uint8_t h[54] = { 'B', 'M' };
    uint32_t size = 54 + 4 * 4 * 3;
    memcpy(h + 2, &size, 4), h[10] = 54, h[14] = 40, h[18] = 4, h[22] = 4, h[26] = 1, h[28] = 24;
    fwrite(h, 1, 54, f);
    for (int i = 0; i < 16; i++) fputc(b, f), fputc(g, f), fputc(r, f);
    fclose(f);
    return true;
}

static int jnum(const char* t, const char* key) {
    char k[64];
    snprintf(k, sizeof k, "\"%s\":", key);
    const char* p = t ? strstr(t, k) : NULL;
    return p ? atoi(p + strlen(k)) : -1;
}
// (2026-11-24, the tester's block of item 6) a recipe's dry run: its plan whole (no step left empty: playable_character's
// spawn had no actor while its class wasn't made, an error), no error, nothing kept (the actors, no_file not written);
// the actors it says the call would leave (actors_would_be), checked against the real call by recipe_real
static int recipe_dry(const char* label, const char* args, const char* no_file) {
    bool e;
    char dry[600];
    snprintf(dry, sizeof dry, "%.*s,\"dry_run\":true}", (int)strlen(args) - 1, args);
    int base = actors_now();
    char p[1300] = "";
    if (no_file) snprintf(p, sizeof p, "%s%s", content_root(), no_file + 8);
    bool had = no_file && GetFileAttributesA(p) != INVALID_FILE_ATTRIBUTES; // (made by an earlier step: not this dry run's)
    char* t = call("recipe", dry, &e, NULL);
    printf("[RealEngine] mcp: recipe %s dry_run -> %.300s\n", label, t);
    if (e || !has(t, "\"plan\"") || has(t, "\"actors\":[]") || has(t, "\"failed\":true") || jnum(t, "actors_would_be") < 0 || actors_now() != base ||
        (no_file && !had && GetFileAttributesA(p) != INVALID_FILE_ATTRIBUTES)) {
        char what[160];
        snprintf(what, sizeof what, "recipe %s dry_run (the whole plan, no error, nothing kept)", label);
        bad(what, t);
    }
    int would = jnum(t, "actors_would_be");
    free(t);
    return would;
}
// the real call's answer t: its actors_after what the level has after (the Mannequin's parts counted), and what the
// dry run said it would be
static void recipe_real(const char* label, const char* t, int would) {
    int after = jnum(t, "actors_after"), now = actors_now();
    printf("[RealEngine] mcp: recipe %s: actors_after %d, the level %d, the dry run said %d\n", label, after, now, would);
    if (after != now || would != now) {
        char what[160];
        snprintf(what, sizeof what, "recipe %s: actors_after %d, the level then %d, its dry run %d (all three the same)", label, after, now, would);
        bad(what, NULL);
    }
}

static void test_guide(void) {
    bool e;
    char* t;
    // the checks: a wrong key answers the right one, nothing runs
    int n0 = actors_now();
    t = call("spawn_actors", "{\"actors\":[{\"type\":\"Cube\",\"position\":[0,0,0]}]}", &e, NULL);
    printf("[RealEngine] mcp: a wrong key -> %.240s\n", t);
    if (!e || !has(t, "did you mean 'location'") || actors_now() != n0) bad("the check of spawn_actors' keys", t);
    free(t);
    t = call("play", "{\"action\":\"jump\"}", &e, NULL);
    if (!e || !has(t, "one of: start, stop, simulate, status")) bad("the check of an enum", t);
    free(t);
    t = call("tool_help", "{\"tool\":\"spawn_actors\"}", &e, NULL);
    if (e || !has(t, "\"examples\"") || !has(t, "\"schema\"")) bad("tool_help spawn_actors", t);
    free(t);
    t = call("tool_help", "{}", &e, NULL);
    if (e || !has(t, "\"recipe\"") || !has(t, "\"batch\"")) bad("tool_help (every tool)", t);
    free(t);

    // the measure: a test level with the 22 tools (what an AI did: the guide, the types, one spawn of everything, the
    // camera) and with recipe (one call)
    int base = actors_now();
    g_bytes = 0;
    double t0 = re_time_seconds();
    free(callm("get_started", "{}", &e));
    free(callm("list_actor_types", "{}", &e));
    t = callm("spawn_actors", "{\"actors\":[{\"type\":\"Plane\",\"name\":\"OldGround\",\"scale\":[40,40,1]},{\"type\":\"Player Start\",\"location\":[0,0,100]},"
                              "{\"type\":\"Clear Day\"},{\"type\":\"Cube\",\"location\":[1200,0,50]},{\"type\":\"Cube\",\"location\":[-1200,0,50]},"
                              "{\"type\":\"Cube\",\"location\":[0,1200,50]},{\"type\":\"Cube\",\"location\":[0,-1200,50]}]}", &e);
    if (e) bad("the test level with the old tools", t);
    free(t);
    free(callm("set_camera", "{\"location\":[-2200,-2200,1400],\"look_at\":[0,0,0]}", &e));
    double before_ms = (re_time_seconds() - t0) * 1000.0;
    size_t before_bytes = g_bytes;
    if (actors_now() <= base) bad("the old way placed nothing", NULL);
    base = actors_now(); // (the old way's actors stay: a spawn of types takes an undo step per actor)
    int would = recipe_dry("test_level", "{\"recipe\":\"test_level\",\"params\":{\"size_m\":40,\"obstacles\":6,\"lighting\":\"day\"}}", NULL);
    g_bytes = 0;
    t0 = re_time_seconds();
    t = callm("recipe", "{\"recipe\":\"test_level\",\"params\":{\"size_m\":40,\"obstacles\":6,\"lighting\":\"day\"}}", &e);
    double after_ms = (re_time_seconds() - t0) * 1000.0;
    printf("[RealEngine] mcp: recipe test_level -> %.300s\n", t);
    int made = actors_now() - base;
    if (e || !has(t, "\"results\"") || !has(t, "\"next\"") || made < 8) bad("recipe test_level (ground, start, sky, 6 obstacles)", t);
    recipe_real("test_level", t, would);
    free(t);
    printf("[RealEngine] mcp: measure: a test level: before 4 calls %.1f ms (%zu bytes read), after 1 call %.1f ms (%zu bytes), %d actors\n",
           before_ms, before_bytes, after_ms, g_bytes, made);
    free(call("undo", "{}", &e, NULL)); // (one undo step for the whole recipe)
    if (actors_now() != base) bad("one undo takes the whole recipe back", NULL);

    // dry run: the plan, nothing kept
    t = call("recipe", "{\"recipe\":\"lighting\",\"params\":{\"style\":\"night\"},\"dry_run\":true}", &e, NULL);
    if (e || !has(t, "dry_run") || !has(t, "\"plan\"") || actors_now() != base) bad("recipe lighting dry_run", t);
    free(t);
    t = call("recipe", "{\"recipe\":\"lighting\",\"params\":{\"style\":\"noon\"}}", &e, NULL);
    if (!e || !has(t, "day, morning, sunset")) bad("recipe lighting with a wrong style", t);
    free(t);

    // batch: atomic rolls back, a good one is one undo step
    t = call("batch", "{\"steps\":[{\"tool\":\"spawn_actors\",\"args\":{\"actors\":[{\"type\":\"Cube\",\"name\":\"BatchA\"}]}},"
                      "{\"tool\":\"modify_actors\",\"args\":{\"actors\":[{\"actor\":\"Ghost\",\"offset\":[0,0,1]}]}}]}", &e, NULL);
    printf("[RealEngine] mcp: batch with a failing step -> %.240s\n", t);
    if (!e || !has(t, "rolled_back") || actors_now() != base) bad("an atomic batch rolled back", t);
    free(t);
    t = call("batch", "{\"steps\":[{\"tool\":\"level\",\"args\":{\"action\":\"save\"}}]}", &e, NULL);
    if (!e || !has(t, "can't be in a batch")) bad("a batch refuses level", t);
    free(t);
    t = call("batch", "{\"steps\":[{\"tool\":\"spawn_actors\",\"args\":{\"actors\":[{\"type\":\"Cube\",\"name\":\"BatchB\"},{\"type\":\"Sphere\",\"name\":\"BatchC\"}]}},"
                      "{\"tool\":\"modify_actors\",\"args\":{\"actors\":[{\"actor\":\"BatchB\",\"offset\":[0,0,300],\"components\":[\"Rotating Movement\"]}]}},"
                      "{\"tool\":\"get_actor\",\"args\":{\"actor\":\"BatchB\",\"properties\":false}}]}", &e, NULL);
    if (e || actors_now() != base + 2 || !has(t, "Rotating Movement") || !has(t, "one undo step")) bad("a batch of three steps", t);
    free(t);
    free(call("undo", "{}", &e, NULL));
    if (actors_now() != base) bad("one undo takes the batch back", NULL);


    // a material from texture maps found by their names
    char dir[1200], p[1300];
    snprintf(dir, sizeof dir, "%s/MCPTex", content_root());
    CreateDirectoryA(dir, NULL);
    snprintf(p, sizeof p, "%s/T_Brick_BaseColor.bmp", dir), write_bmp(p, 160, 70, 50);
    snprintf(p, sizeof p, "%s/T_Brick_Normal.bmp", dir), write_bmp(p, 128, 128, 255);
    snprintf(p, sizeof p, "%s/T_Brick_Roughness.bmp", dir), write_bmp(p, 200, 200, 200);
    free(call("spawn_actors", "{\"actors\":[{\"type\":\"Cube\",\"name\":\"Wall\"}]}", &e, NULL));
    would = recipe_dry("pbr_material", "{\"recipe\":\"pbr_material\",\"params\":{\"name\":\"Brick\",\"folder\":\"/Content/MCPTex\",\"apply_to\":[\"Wall\"]}}",
                       "/Content/MCPTex/M_Brick.rmat");
    t = call("recipe", "{\"recipe\":\"pbr_material\",\"params\":{\"name\":\"Brick\",\"folder\":\"/Content/MCPTex\",\"apply_to\":[\"Wall\"]}}", &e, NULL);
    printf("[RealEngine] mcp: recipe pbr_material -> %.300s\n", t);
    snprintf(p, sizeof p, "%s/MCPTex/M_Brick.rmat", content_root());
    if (e || !has(t, "M_Brick.rmat") || !has(t, "normal:") || !has(t, "roughness:") || GetFileAttributesA(p) == INVALID_FILE_ATTRIBUTES) bad("recipe pbr_material", t);
    recipe_real("pbr_material", t, would);
    free(t);
    t = call("get_actor", "{\"actor\":\"Wall\",\"properties\":false}", &e, NULL);
    if (!has(t, "M_Brick")) bad("the material applied to Wall", t);
    free(t);

    // a playable character and the HUD
    // (its class not made yet: the dry run's case the tester found; the Default Pawn an undo leaves, said in "next")
    would = recipe_dry("playable_character", "{\"recipe\":\"playable_character\",\"params\":{\"name\":\"BP_McpHero\",\"view\":\"first\"}}",
                       "/Content/FirstPerson/BP_McpHero.rbp");
    if (!strcmp(project()->default_pawn, "BP_McpHero")) bad("recipe playable_character dry_run set the Default Pawn", NULL);
    t = call("recipe", "{\"recipe\":\"playable_character\",\"params\":{\"name\":\"BP_McpHero\",\"view\":\"first\"}}", &e, NULL);
    printf("[RealEngine] mcp: recipe playable_character -> %.240s\n", t);
    if (e || !has(t, "BP_McpHero.rbp")) bad("recipe playable_character", t);
    if (!has(t, "undo takes back the actors, not the Default Pawn")) bad("recipe playable_character: next says an undo leaves the Default Pawn", t);
    recipe_real("playable_character", t, would);
    free(t);
    would = recipe_dry("hud", "{\"recipe\":\"hud\"}", "/Content/UI/WBP_GameHUD.rbp");
    t = call("recipe", "{\"recipe\":\"hud\"}", &e, NULL);
    if (e || !has(t, "GameHUD")) bad("recipe hud", t);
    recipe_real("hud", t, would);
    free(t);

    // inspect_level against the old diagnosis (the state, the actors, the log)
    g_bytes = 0;
    t0 = re_time_seconds();
    free(callm("get_editor_state", "{}", &e));
    { // (2026-11-25) the open project by its name (MCPTEST: --new-project), and said open
        char* st = call("get_editor_state", "{}", &e, NULL);
        if (e || !has(st, "\"project\":\"MCPTEST\"") || !has(st, "\"project_open\":true")) bad("get_editor_state names the open project", st);
        free(st);
    }
    free(callm("find_actors", "{\"limit\":200}", &e));
    free(callm("get_log", "{}", &e));
    double diag_before = (re_time_seconds() - t0) * 1000.0;
    size_t diag_bytes = g_bytes;
    g_bytes = 0;
    t0 = re_time_seconds();
    t = callm("inspect_level", "{}", &e);
    double diag_after = (re_time_seconds() - t0) * 1000.0;
    printf("[RealEngine] mcp: inspect_level -> %.300s\n", t);
    if (e || !has(t, "\"issues\"") || !has(t, "\"next_steps\"") || !has(t, "BP_McpHero")) bad("inspect_level", t);
    free(t);
    printf("[RealEngine] mcp: measure: what is wrong: before 3 calls %.1f ms (%zu bytes, the AI works it out), after 1 call %.1f ms (%zu bytes, each issue with its fix)\n",
           diag_before, diag_bytes, diag_after, g_bytes);

    // search over everything
    t = call("search", "{\"query\":\"light\"}", &e, NULL);
    if (e || !has(t, "Point Light") || !has(t, "\"functions\"") || !has(t, "\"docs\"")) bad("search light", t);
    free(t);
    t = call("search", "{\"query\":\"component\"}", &e, NULL);
    if (e || !has(t, "HUD Layout")) bad("search component (the components)", t);
    free(t);
    // (2026-11-25, the tester's gap) the Procedural World: found by search, placed by its group's name (Terrain) and as a
    // Facility with its properties, edited, its kind in get_actor. Last, and checked by the actors' names: a Procedural
    // World grows actors of its own (thousands in the tester's run), the counts above would count them
    t = call("search", "{\"query\":\"Procedural World\"}", &e, NULL);
    if (e || !has(t, "Procedural World: Facility")) bad("search finds the Procedural World's kinds", t);
    free(t);
    t = call("spawn_actors", "{\"actors\":[{\"type\":\"Procedural World\",\"name\":\"PW_Terrain\"},"
                             "{\"type\":\"Procedural World: Facility\",\"name\":\"PW_Facility\",\"properties\":{\"Rooms\":12,\"Seed\":7}}]}", &e, NULL);
    printf("[RealEngine] mcp: spawn_actors Procedural World -> %.200s\n", t);
    if (e || !has(t, "PW_Terrain") || !has(t, "PW_Facility")) bad("spawn_actors places the Procedural World (Terrain and Facility)", t);
    free(t);
    free(call("modify_actors", "{\"actors\":[{\"actor\":\"PW_Facility\",\"properties\":{\"Room Size\":900}}]}", &e, NULL));
    if (e) bad("modify_actors edits the Procedural World", NULL);
    t = call("get_actor", "{\"actor\":\"PW_Facility\"}", &e, NULL);
    if (e || !has(t, "\"procedural_mode\":\"Facility\"") || !has(t, "Rooms\":12") || !has(t, "Room Size\":900") || !has(t, "Seed\":7"))
        bad("get_actor shows the Facility's kind and the properties set", t);
    free(t);
    t = call("get_actor", "{\"actor\":\"PW_Terrain\",\"properties\":false}", &e, NULL);
    if (e || !has(t, "\"procedural_mode\":\"Terrain\"")) bad("the group's name places its first kind (Terrain)", t);
    free(t);
    free(call("undo", "{}", &e, NULL)), free(call("undo", "{}", &e, NULL)); // (the edit, then the placing)
    t = call("get_actor", "{\"actor\":\"PW_Facility\",\"properties\":false}", &e, NULL);
    if (!e) bad("two undos take the Procedural Worlds back", t);
    free(t);
    // (2026-11-25, the tester) select_actors checks its entries: {"id": n} objects taken, a wrong one named in errors
    t = call("select_actors", "{\"actors\":[{\"id\":999999},\"NoSuchActor\"]}", &e, NULL);
    if (!e || !has(t, "no actor '999999'") || !has(t, "no actor 'NoSuchActor'")) bad("select_actors names the actors it can't find", t);
    free(t);
}


static void file_case(const char* tool, const char* args, bool reject, const char* expect) {
    bool error;
    char* reply = call(tool, args, &error, NULL);
    if (error != reject || (expect && !has(reply, expect))) {
        char what[240];
        snprintf(what, sizeof what, "%s %.180s", tool, args);
        bad(what, reply);
    }
    free(reply);
}

static bool make_junction(const wchar_t* path, const wchar_t* target) {
    struct {
        DWORD tag;
        WORD length, reserved, sub_offset, sub_length, print_offset, print_length;
        wchar_t names[MAX_PATH * 2 + 8];
    } data = {0};
    int n = swprintf(data.names, MAX_PATH + 4, L"\\??\\%ls", target);
    if (n <= 0 || !CreateDirectoryW(path, NULL)) return false;
    data.tag = IO_REPARSE_TAG_MOUNT_POINT;
    data.sub_length = (WORD)(n * sizeof(wchar_t));
    data.print_offset = data.sub_length + sizeof(wchar_t);
    wchar_t* print = data.names + n + 1;
    wcscpy_s(print, MAX_PATH, target);
    data.print_length = (WORD)(wcslen(print) * sizeof(wchar_t));
    data.length = (WORD)(8 + data.print_offset + data.print_length + sizeof(wchar_t));
    HANDLE h = CreateFileW(path, GENERIC_WRITE, 0, NULL, OPEN_EXISTING,
                           FILE_FLAG_OPEN_REPARSE_POINT | FILE_FLAG_BACKUP_SEMANTICS, NULL);
    DWORD ignored;
    bool ok = h != INVALID_HANDLE_VALUE && DeviceIoControl(h, FSCTL_SET_REPARSE_POINT, &data, data.length + 8,
                                                           NULL, 0, &ignored, NULL);
    if (h != INVALID_HANDLE_VALUE) CloseHandle(h);
    if (!ok) RemoveDirectoryW(path);
    return ok;
}

static void test_files(void) {
    char root[MCP_PATH_MAX], folder[128], junction[MCP_PATH_MAX];
    project_root(root, sizeof root);
    snprintf(folder, sizeof folder, "Saved/McpTest-%lu-%llu", GetCurrentProcessId(), GetTickCount64());
    snprintf(junction, sizeof junction, "%s/%s/Outside", root, folder);
    file_case("file_access", "{}", false, "\"full_access\":false");
    char args[2048];
    snprintf(args, sizeof args, "{\"path\":\"%s\"}", folder);
    file_case("make_folder", args, false, "McpTest-");
    wchar_t junc[MAX_PATH], outside[MAX_PATH];
    bool junction_ok = MultiByteToWideChar(CP_UTF8, 0, junction, -1, junc, MAX_PATH) &&
                       swprintf(outside, MAX_PATH, L"%ls\\outside", g_test_profile) > 0 &&
                       CreateDirectoryW(outside, NULL) && make_junction(junc, outside);
    if (!junction_ok) bad("could not create the test junction", NULL);
    else {
        snprintf(args, sizeof args, "{\"path\":\"%s/Outside/test.txt\"}", folder);
        file_case("read_file", args, true, "Outside the project");
        RemoveDirectoryW(junc);
    }
    char external[MCP_PATH_MAX] = "";
    if (!WideCharToMultiByte(CP_UTF8, 0, g_test_profile, -1, external, sizeof external, NULL, NULL)) bad("isolated profile path", NULL);
    else {
        JsonWriter json;
        jw_init(&json); jw_obj_begin(&json); jw_kstr(&json, "path", external); jw_obj_end(&json);
        file_case("list_files", json.buf, true, "Outside the project");
        jw_free(&json);
    }
    if (external[0]) { // the per-user folder of the engine's old name is protected like today's
        char old[MCP_PATH_MAX + 32];
        snprintf(old, sizeof old, "%s\\RealEngine\\editor.txt", external);
        JsonWriter json;
        jw_init(&json); jw_obj_begin(&json); jw_kstr(&json, "path", old); jw_obj_end(&json);
        file_case("read_file", json.buf, true, "Protected");
        jw_free(&json);
    }
    const char* rejected[] = { "/Project/../outside.txt", "/Project/EDITOR~1.INI", "/Project/a.txt:s",
                               "\\\\srv\\x", "/Project/CON", "/Project/editor.ini.", "/Project/editor.ini" };
    for (size_t i = 0; i < sizeof rejected / sizeof rejected[0]; ++i) {
        JsonWriter json;
        jw_init(&json); jw_obj_begin(&json); jw_kstr(&json, "path", rejected[i]); jw_obj_end(&json);
        file_case("read_file", json.buf, true, i == 3 ? "Network" : i == 6 ? "Protected" : "Invalid path");
        jw_free(&json);
    }
    snprintf(args, sizeof args, "{\"path\":\"%s/rejected.dll\",\"content\":\"test\"}", folder);
    file_case("write_file", args, true, "Read-only");
    snprintf(args, sizeof args, "{\"path\":\"%s/a.txt\",\"content\":\"hello\\nworld\\n\"}", folder);
    file_case("write_file", args, false, "\"bytes\":12");
    snprintf(args, sizeof args, "{\"path\":\"%s/a.txt\",\"line\":1,\"lines\":1}", folder);
    file_case("read_file", args, false, "\"next_line\":2");
    snprintf(args, sizeof args, "{\"path\":\"%s/a.txt\",\"encoding\":\"base64\",\"length\":5}", folder);
    file_case("read_file", args, false, "aGVsbG8=");
    snprintf(args, sizeof args, "{\"path\":\"%s/a.txt\",\"old\":\"world\",\"new\":\"Rivora\"}", folder);
    file_case("edit_file", args, false, "backup_id");
    snprintf(args, sizeof args, "{\"path\":\"%s\",\"query\":\"Riv.ra\",\"regex\":true}", folder);
    file_case("search_files", args, false, "\"text\":\"Rivora\"");
    snprintf(args, sizeof args, "{\"path\":\"%s\",\"glob\":\"*.txt\"}", folder);
    file_case("list_files", args, false, "\"name\":\"a.txt\"");
    snprintf(args, sizeof args, "{\"from\":\"%s/a.txt\",\"to\":\"%s/b.txt\"}", folder, folder);
    file_case("copy_path", args, false, "b.txt");
    snprintf(args, sizeof args, "{\"from\":\"%s/b.txt\",\"to\":\"%s/c.txt\"}", folder, folder);
    file_case("move_path", args, false, "c.txt");
    snprintf(args, sizeof args, "{\"paths\":[\"%s/c.txt\"]}", folder);
    bool error;
    char* reply = call("delete_path", args, &error, NULL);
    JsonDoc json = {0};
    bool parsed = json_parse(reply, strlen(reply), &json, NULL, 0);
    const char* id = parsed ? json_get_str(json_at(json_get(&json.root, "results"), 0), "id", "") : "";
    if (error || !*id) bad("delete moves the file to trash", reply);
    file_case("trash", "{\"action\":\"list\"}", false, *id ? id : "entries");
    if (*id) {
        snprintf(args, sizeof args, "{\"action\":\"restore\",\"id\":\"%s\"}", id);
        file_case("trash", args, false, "c.txt");
        snprintf(args, sizeof args, "{\"path\":\"%s/c.txt\"}", folder);
        file_case("read_file", args, false, "Rivora");
    }
    json_free(&json);
    free(reply);
    file_case("read_file", "{\"path\":123}", true, "tool_help");
    file_case("tool_help", "{\"tool\":\"read_file\"}", false, "examples");
    file_case("search", "{\"query\":\"read_file\"}", false, "\"tools\":[\"read_file\"]");
    file_case("batch", "{\"steps\":[{\"tool\":\"read_file\",\"args\":{\"path\":\"/Project\"}}]}", true, "can't be in a batch");
}

static void test_editor_tools(void) {
    char root[64], args[4000];
    snprintf(root, sizeof root, "McpB%lx%lx", (unsigned long)GetCurrentProcessId(), (unsigned long)GetTickCount());
#define CASE(tool, error, match, fmt, ...) \
    do { snprintf(args, sizeof args, fmt, __VA_ARGS__); file_case(tool, args, error, match); } while (0)
    file_case("asset_create", "{\"list\":true}", false, "material_instance");
    file_case("tool_help", "{\"tool\":\"asset_import\"}", false, "overwrite");
    CASE("write_file", false, "bytes", "{\"path\":\"/Project/%s/Texture.png\",\"content\":\"source\"}", root);
    CASE("asset_import", false, "Texture.png", "{\"sources\":[\"/Project/%s/Texture.png\"],\"folder\":\"/Content/%s\"}", root, root);
    CASE("asset_import", true, "Destination exists", "{\"sources\":[\"/Project/%s/Texture.png\"],\"folder\":\"/Content/%s\"}", root, root);
    CASE("asset_reimport", false, "Reimported", "{\"assets\":[\"/Content/%s/Texture.png\"]}", root);
    CASE("asset_import", false, "Folder imported", "{\"sources\":[\"/Project/%s\"],\"folder\":\"/Content/%s/Folders\"}", root, root);
    CASE("write_file", false, "bytes", "{\"path\":\"/Project/%s/Shape.obj\",\"content\":\"o Shape\\nv 0 0 0\\nv 1 0 0\\nv 0 1 0\\nf 1 2 3\\n\"}", root);
    CASE("asset_import", false, ".rmesh", "{\"sources\":[\"/Project/%s/Shape.obj\"],\"folder\":\"/Content/%s\"}", root, root);
    CASE("asset_create", false, "McpMat.rmat", "{\"kind\":\"material\",\"folder\":\"/Content/%s\",\"name\":\"McpMat\"}", root);
    CASE("asset_info", false, "\"kind\":\"material\"", "{\"asset\":\"/Content/%s/McpMat.rmat\"}", root);
    CASE("asset_create", false, "Copy.rmat", "{\"duplicate\":\"/Content/%s/McpMat.rmat\"}", root);
    CASE("asset_create", false, ".rmi", "{\"from\":\"/Content/%s/McpMat.rmat\",\"make\":\"material_instance\"}", root);
    CASE("asset_move", false, "Asset moved", "{\"moves\":[{\"from\":\"/Content/%s/Texture.png\",\"to\":\"/Content/%s/Renamed.png\"}]}", root, root);
    CASE("asset_info", false, "/Texture.png", "{\"asset\":\"/Content/%s/Renamed.png\"}", root);
    CASE("asset_open", false, "McpMat_Copy.rmat", "{\"asset\":\"/Content/%s/McpMat_Copy.rmat\"}", root);
    CASE("asset_delete", false, "\"id\":", "{\"assets\":[\"/Content/%s/McpMat_Copy.rmat\"]}", root);
    CASE("asset_delete", true, "referenced", "{\"assets\":[\"/Content/%s/McpMat.rmat\"]}", root);
    CASE("asset_create", false, "McpLiveRef.rbp", "{\"kind\":\"blueprint\",\"folder\":\"/Content/%s\",\"name\":\"McpLiveRef\"}", root);
    CASE("spawn_actors", false, "LiveRef", "{\"actors\":[{\"asset\":\"/Content/%s/McpLiveRef.rbp\",\"name\":\"LiveRef\"}]}", root);
    CASE("asset_delete", true, "\"used_in_open_level\":true", "{\"assets\":[\"/Content/%s/McpLiveRef.rbp\"]}", root);
    file_case("editor_command", "{\"list\":true}", false, "refresh_content");
    file_case("editor_command", "{\"command\":\"refresh_content\"}", false, "refresh_content");
    file_case("editor_command", "{\"command\":\"set_view_mode\",\"args\":{\"mode\":\"lit\"}}", false, "set_view_mode");
    file_case("editor_command", "{\"command\":\"set_view_mode\",\"args\":{\"surprise\":\"lit\"}}", true, "unknown argument");
    file_case("editor_command", "{\"command\":\"quit\"}", true, "allowed commands");
    file_case("save_all", "{}", false, "\"ok\":true");
    CASE("level", false, "\"ok\":true", "{\"action\":\"new\",\"path\":\"/Content/%s/McpMap.rlevel\"}", root);
    file_case("level", "{\"action\":\"save\"}", false, "\"ok\":true");
    CASE("level", false, "\"ok\":true", "{\"action\":\"open\",\"path\":\"/Content/%s/McpMap.rlevel\"}", root);
    file_case("project", "{\"action\":\"info\"}", false, "\"open\":true");
    file_case("project", "{\"action\":\"get\",\"key\":\"pak_key_path\"}", false, "\"locked\":true");
    file_case("project", "{\"action\":\"set\",\"key\":\"android_keystore\",\"value\":\"blocked.jks\"}", true, "managed by the user");
    file_case("project", "{\"action\":\"set\",\"key\":\"resolution_w\",\"value\":-2}", true, "Invalid value");
    file_case("project", "{\"action\":\"set\",\"key\":\"description\",\"value\":\"B2 MCP test\"}", false, "B2 MCP test");
    file_case("project", "{\"action\":\"get\",\"key\":\"description\"}", false, "B2 MCP test");
    file_case("project", "{\"action\":\"save\"}", false, "\"ok\":true");
    file_case("package", "{\"action\":\"status\"}", false, "\"running\":false");
    file_case("package", "{\"action\":\"start\",\"target\":\"android\"}", true, "existing Android keystore");
    char external[MCP_PATH_MAX];
    if (WideCharToMultiByte(CP_UTF8, 0, g_test_profile, -1, external, sizeof external, NULL, NULL)) {
        char path[MCP_PATH_MAX + 32];
        snprintf(path, sizeof path, "%s\\outside.png", external);
        JsonWriter json;
        jw_init(&json);
        jw_obj_begin(&json);
        jw_kstr(&json, "folder", "/Content");
        jw_key(&json, "sources");
        jw_arr_begin(&json);
        jw_str(&json, path);
        jw_arr_end(&json);
        jw_obj_end(&json);
        file_case("asset_import", json.buf, true, "Outside the project");
        jw_free(&json);
        jw_init(&json);
        jw_obj_begin(&json);
        jw_kstr(&json, "action", "start");
        jw_kstr(&json, "out", external);
        jw_obj_end(&json);
        file_case("package", json.buf, true, "Outside the project");
        jw_free(&json);
        snprintf(path, sizeof path, "%s\\outside.rproject", external);
        jw_init(&json);
        jw_obj_begin(&json);
        jw_kstr(&json, "action", "open");
        jw_kstr(&json, "path", path);
        jw_obj_end(&json);
        file_case("project", json.buf, true, "Outside the project");
        jw_free(&json);
    } else bad("editor tool outside path", NULL);
    file_case("spawn_actors", "{\"actors\":[{\"type\":\"Cube\",\"name\":\"Unsaved\"}]}", false, "Unsaved");
    CASE("level", true, "Unsaved changes", "{\"action\":\"open\",\"path\":\"/Content/%s/McpMap.rlevel\"}", root);
    CASE("project", true, "Unsaved changes", "{\"action\":\"create\",\"folder\":\"/Project/Saved\",\"name\":\"%s\"}", root);
    CASE("project", false, root, "{\"action\":\"create\",\"folder\":\"/Project/Saved\",\"name\":\"%s\",\"discard_changes\":true}", root);
    char engine[MCP_PATH_MAX], game[MCP_PATH_MAX];
    if (re_exe_dir(engine, sizeof engine) &&
        snprintf(game, sizeof game, "%s/rivora_game.exe", engine) < (int)sizeof game &&
        re_file_stat(game, NULL, NULL, NULL)) {
        file_case("package", "{\"action\":\"start\",\"target\":\"windows\"}", false, "progress");
        bool running = true;
        double deadline = re_time_seconds() + 15.0;
        while (running && re_time_seconds() < deadline) {
            bool error;
            char* reply = call("package", "{\"action\":\"status\"}", &error, NULL);
            running = !error && has(reply, "\"running\":true");
            if (error) bad("package status", reply);
            free(reply);
            if (running) Sleep(50);
        }
        if (running) bad("Windows package did not finish", NULL);
        file_case("list_files", "{\"path\":\"/Project/Build/Package/Blank\",\"glob\":\"*.exe\"}", false, "Blank.exe");
    }
    CASE("write_file", false, "bytes",
         "{\"path\":\"/Project/Alternate/%s.rproject\",\"content\":\"{\\\"name\\\":\\\"McpAlternate\\\"}\"}", root);
    CASE("project", false, "McpAlternate", "{\"action\":\"open\",\"path\":\"/Project/Alternate/%s.rproject\"}", root);
    file_case("save_all", "{}", true, "level save with a path");
    // without Full disk access: only inside the current project (template 999: nothing made if the refusal regressed)
    file_case("project", "{\"action\":\"open\",\"path\":\"/Engine/McpOther.rproject\",\"discard_changes\":true}", true,
              "inside the current project");
    file_case("project", "{\"action\":\"create\",\"name\":\"McpOutside\",\"template\":999,\"discard_changes\":true}", true,
              "inside the current project");
#undef CASE
}

static void test_ui(void) {
    bool e, img;
    // Project Settings' key binding reads GLFW state, so an ImGui-only injection cannot pass this check.
    file_case("ui_menu", "{\"path\":[\"Edit\",\"Project Settings...\"]}", false, "\"opened\":[\"");
    file_case("ui_click", "{\"label\":\"Input\",\"window\":\"Project Settings\"}", false, "\"done\":true");
    file_case("ui_click", "{\"label\":\"W\",\"window\":\"Project Settings\"}", false, "\"done\":true");
    file_case("ui_key", "{\"keys\":\"P\"}", false, "\"done\":true");
    char* t = call("project", "{\"action\":\"get\",\"key\":\"key_forward\"}", &e, NULL);
    if (e || jnum(t, "value") != 80) bad("GLFW key binding did not receive P", t);
    free(t);
    file_case("ui_click", "{\"label\":\"Description\",\"window\":\"Project Settings\"}", false, "\"done\":true");
    file_case("ui_type", "{\"label\":\"Company Name\",\"window\":\"Project Settings\",\"text\":\"MCP UI ação\",\"clear\":true,\"enter\":true}",
              false, "\"done\":true");
    file_case("project", "{\"action\":\"get\",\"key\":\"company\"}", false, "MCP UI ação");
    t = call("ui_windows", "{}", &e, NULL);
    if (e || !(has(t, "Project Settings") || has(t, "Configurações do Projeto") || has(t, "Configuración del proyecto")))
        bad("Project Settings in ui_windows", t);
    free(t);
    file_case("ui_window", "{\"window\":\"Project Settings\",\"action\":\"close\"}", false, "\"done\":true");
    file_case("project", "{\"action\":\"set\",\"key\":\"key_forward\",\"value\":87}", false, "key_forward");
    file_case("project", "{\"action\":\"set\",\"key\":\"company\",\"value\":\"\"}", false, "company");
    file_case("ui_key", "{\"keys\":\"ctrl+p\"}", false, "###open_asset");
    file_case("ui_key", "{\"keys\":\"escape\"}", false, "###open_asset");
    file_case("ui_menu", "{\"path\":[\"File\",\"Open Level...\"]}", true, "native file dialog was cancelled");

    file_case("ui_find", "{\"label\":\"Tools\"}", false, "\"index\":0");
    t = call("ui_screenshot", "{\"max_width\":320,\"items\":true}", &e, &img);
    if (e || !img || jnum(t, "width") != 320 || jnum(t, "window_width") < 320 || !has(t, "\"items\":[{"))
        bad("whole-window PNG and pixel metadata", t);
    free(t);
    file_case("ui_menu", "{\"path\":[\"Tools\",\"AI Connection (MCP)\"]}", false, "mcp_window");
    file_case("ui_windows", "{}", false, "\"protected\":true");
    file_case("ui_click", "{\"label\":\"Full disk access\",\"window\":\"mcp_window\"}", true, "only the user changes it");
    file_case("ui_click", "{\"label\":\"New token\",\"window\":\"mcp_window\"}", true, "only the user changes it");
    t = call("ui_find", "{\"label\":\"Full disk access\",\"window\":\"mcp_window\"}", &e, NULL);
    const char* r = strstr(t, "\"rect\":[");
    float x0, y0, x1, y1;
    if (e || !r || sscanf(r + 8, "%f,%f,%f,%f", &x0, &y0, &x1, &y1) != 4) bad("protected rectangle", t);
    else {
        char args[256];
        snprintf(args, sizeof args, "{\"at\":[%.2f,%.2f]}", (x0 + x1) * 0.5f, (y0 + y1) * 0.5f);
        file_case("ui_click", args, true, "only the user changes it");
        snprintf(args, sizeof args, "{\"from\":[2,2],\"to\":[%.2f,%.2f]}", (x0 + x1) * 0.5f, (y0 + y1) * 0.5f);
        file_case("ui_drag", args, true, "only the user changes it");
    }
    free(t);
    file_case("ui_type", "{\"text\":\"47862\",\"enter\":true}", true, "only the user changes it");
    file_case("ui_key", "{\"keys\":[\"tab\",\"space\"]}", true, "only the user changes it");
    file_case("ui_key", "{\"keys\":\"ctrl+tab\"}", true, "only the user changes it");
    file_case("ui_window", "{\"window\":\"Outliner\",\"action\":\"focus\"}", false, "re_outliner");
    file_case("ui_key", "{\"keys\":[\"ctrl+tab\",\"space\"]}", true, "only the user changes it");
    file_case("file_access", "{}", false, "\"full_access\":false");
    file_case("ui_window", "{\"window\":\"Outliner\",\"action\":\"focus\"}", false, "re_outliner");
    InterlockedExchange(&g_origin_probe, 1); // (right after the injected input: still in flight)
    for (int i = 0; i < 1500 && g_origin_probe; i++) Sleep(10);
    if (g_origin_probe) bad("the injected input probe did not run", NULL);
    printf("[RealEngine] mcp: window picture, menu, UTF-8 text, GLFW key and protected input checked\n");
}

static DWORD WINAPI client(LPVOID arg) {
    (void)arg;
    int st;
    bool e, img;
    static const char ping[] = "{\"jsonrpc\":\"2.0\",\"id\":1,\"method\":\"ping\"}";
    char wrong[MCP_TOKEN_HEX + 1];
    memcpy(wrong, g_test_token, sizeof wrong);
    wrong[0] = wrong[0] == '0' ? '1' : '0';
    const char* methods[] = { "POST", "GET", "DELETE", "OPTIONS" };
    for (size_t i = 0; i < sizeof methods / sizeof methods[0]; ++i) {
        const char* body = i ? NULL : ping;
        char* rejected = http_auth(methods[i], body, NULL, NULL, &st);
        if (st != 401 || has(rejected, g_test_token)) bad("missing token must be refused", NULL);
        free(rejected);
        rejected = http_auth(methods[i], body, NULL, wrong, &st);
        if (st != 401 || has(rejected, g_test_token)) bad("wrong token must be refused", NULL);
        free(rejected);
    }
    char* accepted = http("POST", ping, NULL, &st);
    if (st != 200) bad("correct token must be accepted", accepted);
    free(accepted);
    // the handshake
    char* r = http("POST", "{\"jsonrpc\":\"2.0\",\"id\":0,\"method\":\"initialize\",\"params\":{\"protocolVersion\":\"2025-06-18\",\"capabilities\":{},\"clientInfo\":{\"name\":\"mcp-test\",\"version\":\"1\"}}}", NULL, &st);
    if (st != 200 || !has(r, "\"2025-06-18\"") || !has(r, "\"rivora-engine\"") || !has(r, "get_started")) bad("initialize", r);
    free(r);
    r = http("POST", "{\"jsonrpc\":\"2.0\",\"method\":\"notifications/initialized\"}", NULL, &st);
    if (st != 202) bad("a notification isn't 202", r);
    free(r);
    r = http("POST", "{\"jsonrpc\":\"2.0\",\"id\":1,\"method\":\"tools/list\"}", NULL, &st);
    int ntools = 0;
    for (const char* p = r; p && (p = strstr(p, "\"inputSchema\"")); p++) ntools++;
    printf("[RealEngine] mcp: initialize ok, %d tools listed\n", ntools);
    if (ntools != 59 || !has(r, "\"read_file\"") || !has(r, "\"asset_import\"") || !has(r, "\"ui_screenshot\""))
        bad("tools/list (base, files, editor and UI)", r);
    free(r);
    r = http("POST", "{\"jsonrpc\":\"2.0\",\"id\":2,\"method\":\"prompts/list\"}", NULL, &st);
    if (!has(r, "build_scene") || !has(r, "make_playable")) bad("prompts/list", r);
    free(r);
    r = http("POST", "{\"jsonrpc\":\"2.0\",\"id\":3,\"method\":\"resources/read\",\"params\":{\"uri\":\"rivora://guide\"}}", NULL, &st);
    if (!has(r, "Conventions") || !has(r, "recipe")) bad("resources/read rivora://guide", r);
    free(r);
    r = http("POST", "{\"jsonrpc\":\"2.0\",\"id\":5,\"method\":\"resources/read\",\"params\":{\"uri\":\"rivora://recipes\"}}", NULL, &st);
    if (!has(r, "test_level") || !has(r, "pbr_material")) bad("resources/read rivora://recipes", r);
    free(r);
    r = http("POST", "{\"jsonrpc\":\"2.0\",\"id\":6,\"method\":\"resources/read\",\"params\":{\"uri\":\"rivora://state\"}}", NULL, &st);
    if (!has(r, "Issues")) bad("resources/read rivora://state", r);
    free(r);
    // a web page's request (DNS rebinding) refused
    r = http("POST", "{\"jsonrpc\":\"2.0\",\"id\":4,\"method\":\"ping\"}", "Origin: http://evil.example\r\n", &st);
    if (st != 403) bad("a foreign Origin wasn't refused", r);
    free(r);
    r = http("POST", ping, "Origin: http://[::1].evil.example\r\n", &st);
    if (st != 403) bad("a host that only starts with [::1] wasn't refused", r);
    free(r);
    r = http("POST", ping, "Origin: http://[::1]:3000\r\n", &st);
    if (st != 200) bad("the IPv6 loopback origin must be accepted", r);
    free(r);
    r = http("GET", NULL, NULL, &st);
    if (st != 405) bad("GET /mcp isn't 405", r);
    free(r);

    // the tools
    char* t = call("get_started", "{}", &e, NULL);
    if (e || !has(t, "\"guide\"") || !has(t, "\"state\"")) bad("get_started", t);
    free(t);
    t = call("spawn_actors", "{\"actors\":[{\"type\":\"Cube\",\"name\":\"MCP_Cube\",\"location\":[100,200,50],\"scale\":[2,2,2]},"
                             "{\"type\":\"point light\",\"name\":\"MCP_Light\",\"location\":[0,0,300],\"properties\":{\"Intensity\":1234}},"
                             "{\"type\":\"Nope\"}]}", &e, NULL);
    printf("[RealEngine] mcp: spawn_actors -> %.300s\n", t);
    if (e || !has(t, "MCP_Cube") || !has(t, "MCP_Light") || !has(t, "no type 'Nope'")) bad("spawn_actors", t);
    free(t);
    t = call("modify_actors", "{\"actors\":[{\"actor\":\"MCP_Cube\",\"offset\":[0,0,100]},{\"actor\":\"MCP_Light\",\"properties\":{\"Light Color\":[1,0.5,0.25]}},{\"actor\":\"Ghost\"}]}", &e, NULL);
    if (e || !has(t, "\"modified\":2") || !has(t, "no actor 'Ghost'")) bad("modify_actors", t);
    free(t);
    t = call("get_actor", "{\"actor\":\"MCP_Light\",\"filter\":\"Intensity\"}", &e, NULL);
    printf("[RealEngine] mcp: get_actor -> %.300s\n", t);
    if (e || !has(t, "1234")) bad("get_actor (Intensity 1234)", t);
    free(t);
    t = call("get_actor", "{\"actor\":\"MCP_Cube\",\"properties\":false}", &e, NULL);
    if (e || !has(t, "[100,200,150]")) bad("get_actor (the cube moved up 100)", t);
    free(t);
    t = call("find_actors", "{\"query\":\"MCP_\"}", &e, NULL);
    if (e || !has(t, "\"total\":2")) bad("find_actors", t);
    free(t);
    t = call("run_script", "{\"code\":\"for i in range(3):\\n    print(f\\\"n={i}\\\")\"}", &e, NULL);
    printf("[RealEngine] mcp: run_script (python) -> %.300s\n", t);
    if (e || !has(t, "n=2")) bad("run_script printed", t);
    free(t);
    t = call("run_script", "{\"language\":\"real\",\"code\":\"var x = = 1\"}", &e, NULL);
    printf("[RealEngine] mcp: run_script (an error) -> %.300s\n", t);
    if (!e || !has(t, "\"line\":1")) bad("run_script's error on line 1", t);
    free(t);
    t = call("api_reference", "{\"query\":\"actor location\",\"limit\":3}", &e, NULL);
    if (e || !has(t, "signature")) bad("api_reference", t);
    free(t);
    t = call("console", "{\"command\":\"r.ScreenPercentage\"}", &e, NULL);
    if (e || !has(t, "\"ok\":true")) bad("console", t);
    free(t);
    t = call("set_camera", "{\"location\":[-600,0,400],\"look_at\":[0,0,100]}", &e, NULL);
    if (e) bad("set_camera", t);
    free(t);
    t = call("screenshot", "{\"max_width\":320}", &e, &img);
    printf("[RealEngine] mcp: screenshot -> %.200s, a picture: %d\n", t, img);
    if (e || !img || !has(t, "\"width\":320")) bad("screenshot", t);
    free(t);
    t = call("delete_actors", "{\"actors\":[\"MCP_Cube\"]}", &e, NULL);
    if (e || !has(t, "\"deleted\":1")) bad("delete_actors", t);
    free(t);
    t = call("undo", "{}", &e, NULL);
    free(t);
    t = call("find_actors", "{\"query\":\"MCP_Cube\"}", &e, NULL);
    if (!has(t, "\"total\":1")) bad("undo brought the cube back", t);
    free(t);
    t = call("play", "{\"action\":\"start\",\"seconds\":1}", &e, NULL);
    printf("[RealEngine] mcp: play 1 s -> %.200s\n", t);
    if (e || !has(t, "stopped")) bad("play for a second", t);
    free(t);
    test_ui();
    test_guide();
    test_files();
    test_editor_tools();
    t = call("no_such_tool", "{}", &e, NULL);
    if (!e) bad("an unknown tool isn't an error", t);
    free(t);
    // the time of a call there and back (find_actors: the HTTP, the queue, a frame at most, the answer)
    double t0 = re_time_seconds();
    for (int i = 0; i < 20; i++) free(call("get_editor_state", "{}", &e, NULL));
    double ms = (re_time_seconds() - t0) * 1000.0 / 20.0;
    printf("[RealEngine] mcp: a call there and back takes %.2f ms (20 get_editor_state)\n", ms);
    test_bridge();
    InterlockedExchange(&T.done, 1);
    return 0;
}

static void test_script_disk_sinks(Editor* ed) {
    static const char* const names[] = { "../escape", "folder/escape", "folder\\escape", "escape:stream", "slot..name" };
    char path[MCP_PATH_MAX], outside[MCP_PATH_MAX];
    if (!WideCharToMultiByte(CP_UTF8, 0, g_test_profile, -1, outside, sizeof outside, NULL, NULL)) {
        bad("isolated script path", NULL);
        return;
    }
    snprintf(path, sizeof path, "%s/script-escape", outside);
    _putenv_s("REALENGINE_SAVE_DIR", path);
    if (!mcp_files_script_guard_begin()) bad("script disk policy snapshot", NULL);
    Entity player = bp_player(&ed->world);
    for (size_t i = 0; i < sizeof names / sizeof names[0]; ++i) {
        const char* name = names[i];
        int state = 0;
        if (bp_script_disk_name_ok(name)) bad("unsafe disk sink name accepted", name);
        if (online_save(&ed->world, player, name)) bad("Save Game to Slot accepted an unsafe name", name);
        if (online_save_delete(name)) bad("Delete Game in Slot accepted an unsafe name", name);
        if (rtl_save(name)) bad("Save Built Lighting accepted an unsafe name", name);
        if (rtl_load(name)) bad("Load Built Lighting accepted an unsafe name", name);
        if (level_preload(name, 1.0f)) bad("Preload Level accepted an unsafe name", name);
        uint32_t request = level_stream_request(name, true, true);
        level_stream_progress(request, &state);
        if (state != 2) bad("Load Stream Level accepted an unsafe name", NULL);
    }
    if (!progress_auto_save(&ed->world)) bad("Auto Save should use the project Saved folder", NULL);
    progress_wait_writes();
    if (re_file_stat(path, NULL, NULL, NULL)) bad("Auto Save wrote outside the project", NULL);
    mcp_files_script_guard_end();
    _putenv_s("REALENGINE_SAVE_DIR", "");
}

// The editor's thread while the AI's injected input is in flight, full access off
static void test_ai_origin(Editor* ed) {
    double now = re_time_seconds();
    if (!mcp_uictl_tainted()) bad("the probe ran without injected input in flight", NULL);
    editor_open_project_later(ed, "C:\\McpRefused\\McpRefused.rproject", -1);
    if (ed->pending_project[0] || editor_docs_prompt_up()) bad("the UI opened a project from injected input", NULL);
    ed->pending_project[0] = 0;
    char root[MCP_PATH_MAX], path[MCP_PATH_MAX + 64], err[300] = "";
    project_root(root, sizeof root);
    snprintf(path, sizeof path, "%s/Saved/McpRefused", root);
    if (project_create(ed, path, "Refused", PROJECT_TEMPLATE_BLANK) || re_file_stat(path, NULL, NULL, NULL))
        bad("the UI created a project from injected input", NULL);
    snprintf(path, sizeof path, "%s/Plugins/McpRefused/plugin.json", root);
    if (plugin_create(root, "McpRefused", err, sizeof err) || re_file_stat(path, NULL, NULL, NULL))
        bad("New Plugin accepted injected input", err);
    editor_play(ed, now);
    if (!ed->playing || !g_script_path_guard) bad("Play from injected input runs without the script disk guard", NULL);
    editor_stop(ed, now);
    if (g_script_path_guard) bad("Stop left the script disk guard on", NULL);
    editor_simulate(ed, now);
    if (!ed->playing || !g_script_path_guard) bad("Simulate from injected input runs without the script disk guard", NULL);
    editor_stop(ed, now);
    if (g_script_path_guard) bad("Stop of Simulate left the script disk guard on", NULL);
    snprintf(path, sizeof path, "%s/../Saved/PIE/VR_Preview.rlevel", content_root());
    editor_vr_preview(ed, now);
    if (re_file_stat(path, NULL, NULL, NULL)) bad("VR Preview accepted injected input", NULL);
    editor_pie_set_players(2);
    editor_play_multi(ed, now);
    if (ed->playing || editor_pie_clients()) bad("Play with several players accepted injected input", NULL);
    editor_stop(ed, now);
    editor_pie_set_players(1);
}

// The user's own road (no MCP call, no injected input): no guard on Play; the Android packager refuses texts that
// would change its command line, before writing anything
static void test_user_play_and_package(Editor* ed) {
    double now = re_time_seconds();
    editor_play(ed, now);
    if (!ed->playing || g_script_path_guard) bad("the user's Play got the MCP's script disk guard", NULL);
    editor_stop(ed, now);
    char out[MCP_PATH_MAX], path[MCP_PATH_MAX];
    if (!WideCharToMultiByte(CP_UTF8, 0, g_test_profile, -1, path, sizeof path, NULL, NULL) ||
        snprintf(out, sizeof out, "%s\\package-refused", path) >= (int)sizeof out) {
        bad("isolated package path", NULL);
        return;
    }
    ProjectSettings keep = *project();
    snprintf(project()->version, sizeof project()->version, "1\" -Install");
    if (editor_package_android(ed, out, false, true, now)) bad("Android packaging took a version with a quote", NULL);
    *project() = keep;
    snprintf(project()->android_package, sizeof project()->android_package, "com.a.b -Install");
    if (editor_package_android(ed, out, false, true, now)) bad("Android packaging took a package name with a space", NULL);
    *project() = keep;
    if (re_file_stat(out, NULL, NULL, NULL)) bad("a refused Android package wrote files", NULL);
}

bool mcp_test_frame(Editor* ed, bool* ok) {
    T.frames++;
    if (T.frames > 30 && InterlockedCompareExchange(&g_origin_probe, 2, 1) == 1) {
        test_ai_origin(ed);
        InterlockedExchange(&g_origin_probe, 0);
    }
    if (T.frames == 30) {
        char path[MCP_PATH_MAX], config[MCP_PATH_MAX], expected[MCP_PATH_MAX + 32];
        int problems = mcp_module_selftest();
        printf("[RealEngine] mcp: mcp_module_selftest = %d\n", problems);
        if (problems) bad("mcp_module_selftest", NULL);
        bool isolated = g_test_profile[0] && re_config_dir(config, sizeof config);
        if (isolated) snprintf(expected, sizeof expected, "%s\\mcp_token.txt", config);
        if (!isolated || !mcp_token_path(path, sizeof path) || strcmp(expected, path) || !mcp_token_load(g_test_token, false)) {
            bad("isolated test token path must match the editor directory", NULL);
            *ok = false;
            return true;
        }
        if (!mcp_server_running()) {
            bad("the server didn't start", mcp_server_error());
            *ok = false;
            return true;
        }
        test_script_disk_sinks(ed);
        test_user_play_and_package(ed);
        T.thread = CreateThread(NULL, 0, client, NULL, 0, NULL);
        T.t_start = re_time_seconds();
    }
    if (T.frames > 30 && T.done) {
        WaitForSingleObject(T.thread, 5000);
        *ok = !T.failed;
        printf("[RealEngine] mcp: %s\n", T.failed ? "FAILED" : "ok");
        return true;
    }
    if (T.frames > 30 && re_time_seconds() - T.t_start > 240.0) {
        bad("timed out", NULL);
        *ok = false;
        return true;
    }
    return false;
}
#else
#include <stdbool.h>
#include <stdio.h>
#include "mcp.h"
bool mcp_test_isolate_profile(void) { return false; }
bool mcp_test_frame(struct Editor* ed, bool* ok) {
    (void)ed;
    printf("[RealEngine] mcp: the test (its pipes to the bridge) runs on Windows only\n");
    *ok = false;
    return true;
}
#endif
