// Tools > AI Connection (MCP) (mcp.h, notas-dev/mcp.md): the server's switch and port, what it is doing, and each
// client's setup ready to copy (Claude Code's command, Claude Desktop's JSON with the stdio bridge, a URL client's).
#ifdef _WIN32
#define WIN32_LEAN_AND_MEAN
#include <windows.h>
#else
#include <unistd.h>
#endif

#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#define CIMGUI_DEFINE_ENUMS_AND_STRUCTS
#include <cimgui.h>

#include "editor.h"
#include "i18n.h"
#include "mcp.h"
#include "mcp_files.h"
#include "mcp_uictl.h"
#include "ui_tips.h"
#include "theme.h"

static struct {
    bool show;
    bool enabled;
    int port;
    bool token_error;
} U = { false, false, MCP_DEFAULT_PORT, false };

bool* mcp_ui_show_flag(void) { return &U.show; }
bool mcp_pref_enabled(void) { return U.enabled; }

void mcp_write_prefs(FILE* f) { fprintf(f, "mcp_enabled=%d\nmcp_port=%d\n", U.enabled ? 1 : 0, U.port); }

bool mcp_read_pref(const char* key, const char* value) {
    if (!strcmp(key, "mcp_enabled")) return U.enabled = atoi(value) != 0, true;
    if (!strcmp(key, "mcp_port")) {
        int p = atoi(value);
        U.port = p >= 1024 && p <= 65535 ? p : MCP_DEFAULT_PORT;
        return true;
    }
    return false;
}

void mcp_apply_prefs(bool force_on, int port_override) {
    if (port_override >= 1024 && port_override <= 65535) U.port = port_override;
    if (force_on || U.enabled) mcp_server_start(U.port);
}

void mcp_pref_set(bool enabled, int port) {
    if (mcp_uictl_tainted()) return;
    U.enabled = enabled;
    if (port >= 1024 && port <= 65535) U.port = port;
    if (enabled) mcp_server_start(U.port);
    else mcp_server_stop();
    editor_prefs_changed();
}

// A block of text to copy: shown wrapped, a Copy button beside its title
static bool copy_block(const char* title, const char* id, const char* preview) {
    igSeparatorText(title);
    igPushID_Str(id);
    igPushStyleColor_U32(ImGuiCol_ChildBg, TH(TK_N3));
    float h = igGetTextLineHeightWithSpacing() * (float)(1 + (strlen(preview) / 70)) + 12.0f;
    igBeginChild_Str("code", (ImVec2){ -1.0f, h }, ImGuiChildFlags_Borders, 0);
    igPushTextWrapPos(0.0f);
    igTextUnformatted(preview, NULL);
    igPopTextWrapPos();
    igEndChild();
    igPopStyleColor(1);
    bool copy = igButton(TR("Copy"), (ImVec2){ 0, 0 });
    ui_item_tip(TR("Copy this setup to the clipboard."));
    igPopID();
    return copy;
}

void mcp_ui_draw(struct Editor* ed) {
    (void)ed;
    if (!U.show) return;
    igSetNextWindowSize((ImVec2){ igGetFontSize() * 36.0f, igGetFontSize() * 34.0f }, ImGuiCond_FirstUseEver);
    char title[96];
    snprintf(title, sizeof title, "%s###mcp_window", TR("AI Connection (MCP)"));
    bool open = U.show;
    bool draw = igBegin(title, &open, 0);
    mcp_uictl_protect_current_window();
    bool tainted = mcp_uictl_tainted();
    if (!tainted) U.show = open;
    if (!draw) {
        igEnd();
        return;
    }
    igTextWrapped("%s", TR("Let a local MCP client work in this editor. It can use dedicated tools or interact with menus, panels and fields through the editor interface."));
    igSpacing();
    igBeginDisabled(tainted);
    bool on = mcp_server_running() || U.enabled;
    if (igCheckbox(TR("Enable MCP Server"), &on)) mcp_pref_set(on, U.port);
    ui_item_tip(TR("Accept authenticated MCP connections on this computer."));
    int port = U.port;
    igSetNextItemWidth(igGetFontSize() * 8.0f);
    if (igInputInt(TR("Port"), &port, 0, 0, ImGuiInputTextFlags_EnterReturnsTrue) && port >= 1024 && port <= 65535) mcp_pref_set(U.enabled, port);
    ui_item_tip(TR("Local HTTP port used by MCP clients. Press Enter to apply."));
    igEndDisabled();
    char url[96];
    snprintf(url, sizeof url, "http://127.0.0.1:%d/mcp", U.port);
    if (mcp_server_running()) {
        igTextColored(THV(TK_GREEN), "%s %s", TR("Running at"), url);
        const char* cl = mcp_server_client();
        if (cl[0]) igTextDisabled(TR("Last client: %s, %u calls answered"), cl, mcp_server_calls());
        else igTextDisabled("%s", TR("No client connected yet."));
    } else if (mcp_server_error()[0]) igTextColored(THV(TK_ERROR), "%s", mcp_server_error());
    else igTextDisabled("%s", TR("Off."));

    igBeginDisabled(tainted || !mcp_server_running());
    bool full = mcp_files_full_access();
    if (igCheckbox(TR("Full disk access"), &full)) {
        if (full) igOpenPopup_Str("###mcp_protected_full_access", 0);
        else mcp_files_set_full_access(false);
    }
    ui_item_tip(TR("Let MCP tools reach files outside the project for this session. Protected paths and executable files remain restricted."));
    if (igButton(TR("New token"), (ImVec2){ 0, 0 })) U.token_error = !mcp_server_new_token();
    ui_item_tip(TR("Replace the HTTP authentication token. Copy the HTTP client setup again after replacing it."));
    igEndDisabled();
    char confirm[128];
    snprintf(confirm, sizeof confirm, "%s###mcp_protected_full_access", TR("Full disk access"));
    if (igBeginPopupModal(confirm, NULL, ImGuiWindowFlags_AlwaysAutoResize)) {
        mcp_uictl_protect_current_window();
        igTextWrapped("%s", TR("Allow MCP file tools to access files outside this project until the server stops? Protected paths remain restricted."));
        igBeginDisabled(tainted);
        if (igButton(TR("Allow full disk access"), (ImVec2){ 0, 0 }) && mcp_files_set_full_access(true)) igCloseCurrentPopup();
        ui_item_tip(TR("Allow MCP file tools to reach outside the project for this session."));
        igSameLine(0, -1);
        if (igButton(TR("Cancel"), (ImVec2){ 0, 0 })) igCloseCurrentPopup();
        ui_item_tip(TR("Keep full disk access off."));
        igEndDisabled();
        igEndPopup();
    }
    if (U.token_error) igTextWrapped("%s", TR("Could not replace the MCP token."));
    uint64_t bytes;
    int entries;
    mcp_files_trash_stats(&bytes, &entries);
    igTextDisabled(TR("Project trash: %d entries (%.1f MiB)"), entries, (double)bytes / (1024.0 * 1024.0));
    igSameLine(0.0f, -1.0f);
    igBeginDisabled(tainted || !entries);
    if (igButton(TR("Empty trash"), (ImVec2){ 0, 0 })) igOpenPopup_Str("mcp_empty_trash", 0);
    ui_item_tip(TR("Permanently remove the recoverable files in this project’s MCP trash."));
    igEndDisabled();
    if (igBeginPopup("mcp_empty_trash", 0)) {
        mcp_uictl_protect_current_window();
        igTextWrapped("%s", TR("Permanently remove the recoverable files in this project’s MCP trash."));
        igBeginDisabled(tainted);
        if (igButton(TR("Empty trash"), (ImVec2){ 0, 0 })) {
            if (mcp_files_trash_empty()) igCloseCurrentPopup();
        }
        ui_item_tip(TR("Permanently remove the recoverable files in this project’s MCP trash."));
        igEndDisabled();
        igEndPopup();
    }

    char text[8700], token[MCP_TOKEN_HEX + 1] = "";
    igBeginDisabled(tainted);
    if (mcp_server_running() && copy_block(TR("Claude Code (terminal)"), "cc", TR("Copy the command with the HTTP token.")) &&
        mcp_server_copy_token(token)) {
        snprintf(text, sizeof text, "claude mcp add --transport http rivora %s --header \"Authorization: Bearer %s\"", url, token);
        igSetClipboardText(text);
    }
#ifdef _WIN32
    wchar_t wexe[MAX_PATH];
    char exe[MAX_PATH * 3] = "", esc[MAX_PATH * 6] = "";
    GetModuleFileNameW(NULL, wexe, MAX_PATH);
    WideCharToMultiByte(CP_UTF8, 0, wexe, -1, exe, (int)sizeof exe, NULL, NULL);
    char* sl = strrchr(exe, '\\');
    if (sl) snprintf(sl + 1, sizeof exe - (size_t)(sl + 1 - exe), "rivora_mcp.exe");
#else // ((lote 3) Linux: /proc/self/exe; rivora_mcp beside it)
    char exe[4096] = "", esc[8192] = "";
    ssize_t xl = readlink("/proc/self/exe", exe, sizeof exe - 1);
    exe[xl > 0 ? xl : 0] = 0;
    char* sl = strrchr(exe, '/');
    if (sl) snprintf(sl + 1, sizeof exe - (size_t)(sl + 1 - exe), "rivora_mcp");
#endif
    for (size_t i = 0, o = 0; exe[i] && o + 2 < sizeof esc; i++) { // (JSON: each \ doubled)
        if (exe[i] == '\\') esc[o++] = '\\';
        esc[o++] = exe[i], esc[o] = 0;
    }
    if (U.port == MCP_DEFAULT_PORT)
        snprintf(text, sizeof text, "{\n  \"mcpServers\": {\n    \"rivora\": {\n      \"command\": \"%s\"\n    }\n  }\n}", esc);
    else
        snprintf(text, sizeof text, "{\n  \"mcpServers\": {\n    \"rivora\": {\n      \"command\": \"%s\",\n      \"args\": [\"--port\", \"%d\"]\n    }\n  }\n}", esc, U.port);
    if (copy_block(TR("Claude Desktop (claude_desktop_config.json)"), "cd", text)) igSetClipboardText(text);
    igTextDisabled("%s", TR("rivora_mcp.exe opens the editor when it isn't running and turns the server on."));
    if (mcp_server_running() && copy_block(TR("Cursor, VS Code and other clients (URL)"), "url", TR("Copy the JSON configuration with the HTTP token.")) &&
        mcp_server_copy_token(token)) {
        snprintf(text, sizeof text, "{\n  \"mcpServers\": {\n    \"rivora\": {\n      \"url\": \"%s\",\n      \"headers\": {\"Authorization\": \"Bearer %s\"}\n    }\n  }\n}", url, token);
        igSetClipboardText(text);
    }
    igEndDisabled();
    igSpacing();
    igTextWrapped("%s", TR("Ask the AI to call get_started first. Use project trash to restore eligible file changes."));
    igEnd();
}
