// Edit > Plugins (B14c), as Unreal's Plugins browser: a search, every plugin found (the project's and the engine's) with
// its check box, version, author, description, where it is and its state, the nodes it adds; New Plugin... makes a
// plugin's folder from the template (a C file with one node, plugin.json, build.bat for Visual Studio's compiler).
#define CIMGUI_DEFINE_ENUMS_AND_STRUCTS
#include <cimgui.h>
#include <ctype.h>
#include <stdio.h>
#include <string.h>

#include "i18n.h"
#include "mcp_uictl.h"
#include "theme.h"
#include "platform.h"
#include "platform_files.h"
#include "plugins.h"
#include "blueprint.h"
#include "project.h"
#include "ui_icons.h"
#include "ui_tips.h"

static bool contains_ci(const char* hay, const char* needle) {
    if (!needle[0]) return true;
    for (; *hay; hay++) {
        size_t k = 0;
        while (needle[k] && hay[k] && tolower((unsigned char)hay[k]) == tolower((unsigned char)needle[k])) k++;
        if (!needle[k]) return true;
    }
    return false;
}

static bool write_text(const char* path, const char* text) {
    FILE* f = re_fopen(path, "wb");
    if (!f) return false;
    bool ok = fputs(text, f) >= 0;
    return fclose(f) == 0 && ok;
}

bool plugin_create(const char* project_dir, const char* name, char* err, size_t cap) { return plugin_create_ex(project_dir, name, false, err, cap); }

// (2026-11-25, item 13) cpp: the source in C++ (Source/<Name>.cpp over plugin_api.hpp, built with /std:c++17)
bool plugin_create_ex(const char* project_dir, const char* name, bool cpp, char* err, size_t cap) {
    // a plugin is native code with a build script: only the user makes one
    if (mcp_uictl_tainted()) return snprintf(err, cap, "%s", TR("New Plugin is yours alone: input from the AI Connection is refused.")), false;
    size_t n = strlen(name);
    bool valid = n >= 2 && n <= 40 && isalpha((unsigned char)name[0]);
    for (size_t i = 0; i < n && valid; i++) valid = isalnum((unsigned char)name[i]) || name[i] == '_';
    if (!valid) return snprintf(err, cap, "%s", TR("A plugin's name: letters, digits and _, starting with a letter (2 to 40)")), false;
    char dir[900], src[1000], path[1100];
    snprintf(dir, sizeof dir, "%s/Plugins/%s", project_dir, name);
    snprintf(path, sizeof path, "%s/plugin.json", dir);
    FILE* probe = re_fopen(path, "rb");
    if (probe) return fclose(probe), snprintf(err, cap, "%s", TR("A plugin of that name already exists")), false;
    snprintf(src, sizeof src, "%s/Source", dir);
    if (!re_make_dirs(src)) return snprintf(err, cap, "%s %s", TR("Couldn't make the folder"), src), false;
    char text[4096];
    snprintf(text, sizeof text,
             "{\n  \"FileVersion\": 1,\n  \"FriendlyName\": \"%s\",\n  \"VersionName\": \"1.0\",\n  \"Description\": \"\",\n"
             "  \"Category\": \"Other\",\n  \"Icon\": \"PLUGIN\",\n  \"CreatedBy\": \"\",\n  \"EnabledByDefault\": true,\n  \"Module\": \"%s\"\n}\n", name, name);
    if (!write_text(path, text)) return snprintf(err, cap, "%s %s", TR("Couldn't write"), path), false;
    snprintf(path, sizeof path, "%s/%s.%s", src, name, cpp ? "cpp" : "c");
    if (cpp)
        snprintf(text, sizeof text,
                 "// %s: a Rivora Engine plugin in C++ (plugin_api.hpp). build.bat makes %s.dll next to plugin.json; the editor loads\n"
                 "// it at its next start (Edit > Plugins). Each api.node is a node (Plugins category) and a script function.\n"
                 "#include \"plugin_api.hpp\"\n\n"
                 "// A pure node: Remap (Value from In Min..In Max to Out Min..Out Max)\n"
                 "static void remap(const RePluginValue* in, RePluginValue* out, void*) {\n"
                 "    const float v = in[0].v[0], a = in[1].v[0], b = in[2].v[0], c = in[3].v[0], d = in[4].v[0];\n"
                 "    out[0].v[0] = b != a ? c + (v - a) / (b - a) * (d - c) : c;\n"
                 "}\n\n"
                 "static int start(rivora::Api& api) {\n"
                 "    api.node(\"%s Remap\", \"Math\", \"Value from one range to another.\",\n"
                 "             \"i:float:Value,i:float:In Min,i:float:In Max,i:float:Out Min,i:float:Out Max,o:float:Return Value\", true, remap);\n"
                 "    api.log(\"loaded\");\n"
                 "    return 0;\n"
                 "}\n\n"
                 "RE_PLUGIN_ENTRY(start)\n",
                 name, name, name);
    else
    snprintf(text, sizeof text,
             "// %s: a Rivora Engine plugin (plugin_api.h). build.bat makes %s.dll next to plugin.json; the editor loads it at\n"
             "// its next start (Edit > Plugins). Each add_function is a Blueprint node (Plugins category) and a script function.\n"
             "#include \"plugin_api.h\"\n\n"
             "static const RePluginApi* g_api;\n\n"
             "// A pure node: Remap (Value from In Min..In Max to Out Min..Out Max)\n"
             "static void remap(const RePluginValue* in, RePluginValue* out, void* user) {\n"
             "    (void)user;\n"
             "    float v = in[0].v[0], a = in[1].v[0], b = in[2].v[0], c = in[3].v[0], d = in[4].v[0];\n"
             "    out[0].v[0] = b != a ? c + (v - a) / (b - a) * (d - c) : c;\n"
             "}\n\n"
             "RE_PLUGIN_EXPORT int re_plugin_init(const RePluginApi* api) {\n"
             "    g_api = api;\n"
             "    api->add_function(api->plugin, \"%s Remap\", \"Math\", \"Value from one range to another.\",\n"
             "                      \"i:float:Value,i:float:In Min,i:float:In Max,i:float:Out Min,i:float:Out Max,o:float:Return Value\", true, remap, 0);\n"
             "    api->log(api->plugin, \"loaded\");\n"
             "    return 0;\n"
             "}\n\n"
             "RE_PLUGIN_EXPORT void re_plugin_shutdown(void) {}\n",
             name, name, name);
    if (!write_text(path, text)) return snprintf(err, cap, "%s %s", TR("Couldn't write"), path), false;
    // the API's header next to the source (the plugin builds on its own)
    char exe[800], hdr[900], dst[1100];
    if (re_exe_dir(exe, sizeof exe)) {
        snprintf(hdr, sizeof hdr, "%s/SDK/plugin_api.h", exe);
        snprintf(dst, sizeof dst, "%s/plugin_api.h", src);
        if (!re_copy_file(hdr, dst)) return snprintf(err, cap, "%s %s", TR("Couldn't copy"), hdr), false;
        snprintf(hdr, sizeof hdr, "%s/SDK/plugin_api.hpp", exe);
        snprintf(dst, sizeof dst, "%s/plugin_api.hpp", src);
        if (cpp && !re_copy_file(hdr, dst)) return snprintf(err, cap, "%s %s", TR("Couldn't copy"), hdr), false;
    }
    snprintf(path, sizeof path, "%s/build.bat", dir);
    char cl[400];
    if (cpp) snprintf(cl, sizeof cl, "cl /nologo /O2 /LD /std:c++17 /EHsc /W3 Source\\%s.cpp /Fe:%s.dll /Fo:Source\\ /link /NOLOGO", name, name);
    else snprintf(cl, sizeof cl, "cl /nologo /O2 /LD /std:c11 /W3 Source\\%s.c /Fe:%s.dll /Fo:Source\\ /link /NOLOGO", name, name);
    snprintf(text, sizeof text,
             "@echo off\r\n"
             "rem Builds %s.dll with Visual Studio's C compiler (2019 or newer, the \"Desktop development with C++\" workload).\r\n"
             "setlocal\r\n"
             "cd /d \"%%~dp0\"\r\n"
             "where cl >nul 2>nul\r\n"
             "if not errorlevel 1 goto build\r\n"
             "pushd \"%%ProgramFiles(x86)%%\\Microsoft Visual Studio\\Installer\"\r\n"
             "for /f \"usebackq delims=\" %%%%i in (`.\\vswhere.exe -latest -products * -property installationPath`) do set \"VSDIR=%%%%i\"\r\n"
             "popd\r\n"
             "if not defined VSDIR (echo Visual Studio with C++ wasn't found. & exit /b 1)\r\n"
             "call \"%%VSDIR%%\\VC\\Auxiliary\\Build\\vcvars64.bat\" >nul 2>nul\r\n"
             ":build\r\n"
             "%s\r\n"
             "if errorlevel 1 exit /b 1\r\n"
             "del /q %s.exp %s.lib >nul 2>nul\r\n"
             "echo %s.dll built. Restart the editor to load it.\r\n",
             name, cl, name, name, name);
    if (!write_text(path, text)) return snprintf(err, cap, "%s %s", TR("Couldn't write"), path), false;
    return true;
}

// (2026-11-25, item 18) The categories as Unreal's Plugins browser shows them (the side bar): each its icon and color; a
// plugin.json's Category matched by name (case and spaces ignored), anything else under Other
typedef struct PlugCat { const char* name; UiIcon icon; int token; } PlugCat;
static const PlugCat g_cats[] = {
    { "Artist", ICON_BRUSH, TK_ORANGE },        { "Level Design", ICON_LANDSCAPE, TK_GREEN }, { "Animation", ICON_ANIMATION, TK_PINK },
    { "Gameplay", ICON_GAMEPAD, TK_CYAN },      { "Productivity", ICON_CHECK, TK_BLUE_L },   { "Rendering", ICON_VM_LIT, TK_AMBER },
    { "Audio", ICON_SOUND, TK_VIOLET },         { "AI", ICON_BRAIN, TK_TEAL },               { "UI", ICON_WIDGET, TK_BLUE },
    { "Online", ICON_NETWORK, TK_LIME },        { "Other", ICON_PLUGIN, TK_ACCENT },
};
#define NCATS ((int)(sizeof g_cats / sizeof g_cats[0]))

static bool same_word(const char* a, const char* b) {
    for (;; a++, b++) {
        while (*a == ' ' || *a == '&' || *a == '/') a++;
        while (*b == ' ' || *b == '&' || *b == '/') b++;
        if (tolower((unsigned char)*a) != tolower((unsigned char)*b)) return false;
        if (!*a) return true;
    }
}
static int cat_of(const PluginInfo* p) {
    for (int c = 0; c < NCATS - 1; c++)
        if (same_word(p->category, g_cats[c].name) || (c == 5 && (contains_ci(p->category, "render") || contains_ci(p->category, "debug"))) ||
            (c == 0 && contains_ci(p->category, "art")))
            return c;
    return NCATS - 1;
}
// plugin.json's Icon: one of the engine's icons by its name ("BRUSH", "camera"); none or unknown: the plug-in piece (the
// category shows on its own badge: never instead of the plugin's)
UiIcon plugin_icon(const PluginInfo* p) {
    if (p->icon[0])
        for (int k = 0; k < ICON_COUNT; k++) {
            const char* n = ui_icon_name((UiIcon)k);
            size_t j = 0;
            while (n[j] && p->icon[j] && tolower((unsigned char)n[j]) == tolower((unsigned char)p->icon[j])) j++;
            if (!n[j] && !p->icon[j]) return (UiIcon)k;
        }
    return ICON_PLUGIN;
}
static uint32_t plugin_tint(const PluginInfo* p) { return TH(g_cats[cat_of(p)].token); }
UiIcon plugin_category_icon(const PluginInfo* p) { return g_cats[cat_of(p)].icon; }
// The category's badge at the lower left of a plugin's icon tile (x0, y1: the tile's corner, sz: the tile's side): its
// icon in the category's color on a disc of the panel's color, ringed in it (it reads on any icon under it)
static void cat_badge(ImDrawList* dl, const PluginInfo* p, float x0, float y1, float sz) {
    float r = sz * 0.21f, cx = x0 + r * 0.55f, cy = y1 - r * 0.55f;
    int tk = g_cats[cat_of(p)].token;
    ImDrawList_AddCircleFilled(dl, (ImVec2){ cx, cy }, r + 1.5f, TH(TK_BG_DEEP), 0);
    ImDrawList_AddCircleFilled(dl, (ImVec2){ cx, cy }, r, THA(tk, 60), 0);
    ImDrawList_AddCircle(dl, (ImVec2){ cx, cy }, r, TH(tk), 0, 1.2f);
    float is = r * 1.3f;
    ui_icon(dl, g_cats[cat_of(p)].icon, cx - is * 0.5f, cy - is * 0.5f, is, TH(tk));
}
// The icon's tooltip: the plugin's icon large with its badge, its name, its category
static void icon_tooltip(const PluginInfo* p) {
    igBeginTooltip();
    float sz = 64.0f;
    ImVec2 o = igGetCursorScreenPos();
    ImDrawList* dl = igGetWindowDrawList();
    ImDrawList_AddRectFilled(dl, o, (ImVec2){ o.x + sz, o.y + sz }, THA(g_cats[cat_of(p)].token, 46), 10.0f, 0);
    ui_icon(dl, plugin_icon(p), o.x + 8.0f, o.y + 8.0f, sz - 16.0f, plugin_tint(p));
    cat_badge(dl, p, o.x, o.y + sz, sz);
    igDummy((ImVec2){ sz, sz });
    igSameLine(0, 10.0f);
    igBeginGroup();
    igTextColored(THV(TK_TEXT_STRONG), "%s", TR(p->friendly));
    ImVec2 c = igGetCursorScreenPos();
    float ls = igGetTextLineHeight();
    ui_icon(igGetWindowDrawList(), g_cats[cat_of(p)].icon, c.x, c.y, ls, plugin_tint(p));
    igSetCursorScreenPos((ImVec2){ c.x + ls + 4.0f, c.y });
    igTextColored(THV(TK_TEXT_DIM), "%s %s", TR("Category:"), TR(g_cats[cat_of(p)].name));
    igEndGroup();
    igEndTooltip();
}

enum { PV_ALL = -3, PV_BUILTIN = -2, PV_PROJECT = -1 }; // the side bar's first rows (then a category's index)

// (2026-11-26) a text folded for the search: lower case, the accents of Portuguese and Spanish dropped (UTF-8 á ã ç é ñ...
// as a c e n), so "ruido" finds "Ruído" and "TERROR" finds "Terror"
static void search_fold(const char* s, char* out, size_t cap) {
    static const char* const from[] = { "á", "à", "â", "ã", "ä", "Á", "À", "Â", "Ã", "Ä", "é", "è", "ê", "ë", "É", "È", "Ê", "Ë", "í", "ì", "î", "ï", "Í", "Ì",
                                        "Î", "Ï", "ó", "ò", "ô", "õ", "ö", "Ó", "Ò", "Ô", "Õ", "Ö", "ú", "ù", "û", "ü", "Ú", "Ù", "Û", "Ü", "ç", "Ç", "ñ", "Ñ" };
    static const char to[] = "aaaaaaaaaaeeeeeeeeiiiiiiiioooooooooouuuuuuuuccnn";
    size_t n = 0;
    while (*s && n + 1 < cap) {
        bool done = false;
        if ((unsigned char)*s >= 0x80)
            for (size_t k = 0; k < sizeof from / sizeof from[0]; k++)
                if (!strncmp(s, from[k], strlen(from[k]))) {
                    out[n++] = to[k], s += strlen(from[k]), done = true;
                    break;
                }
        if (!done) out[n++] = (char)tolower((unsigned char)*s), s++;
    }
    out[n] = 0;
}
static bool search_has(const char* text, const char* folded_needle) {
    char t[1024];
    search_fold(text, t, sizeof t);
    return strstr(t, folded_needle) != NULL;
}
// (2026-11-26) the search: the plugin's name, its friendly name, description and category, in English and as shown (TR)
static bool plugin_matches(const PluginInfo* p, const char* search) {
    if (!search[0]) return true;
    char q[128];
    search_fold(search, q, sizeof q);
    const char* cat = g_cats[cat_of(p)].name;
    return search_has(p->friendly, q) || search_has(TR(p->friendly), q) || search_has(p->description, q) || search_has(TR(p->description), q) ||
           search_has(p->category, q) || search_has(TR(p->category), q) || search_has(cat, q) || search_has(TR(cat), q) || search_has(p->name, q);
}

static bool plugin_shown(const PluginInfo* p, int view, const char* search) {
    if (p->unloaded) return false; // (2026-11-25) a closed project's
    if (view == PV_BUILTIN && !p->builtin) return false;
    if (view == PV_PROJECT && !p->project) return false;
    if (view >= 0 && cat_of(p) != view) return false;
    return plugin_matches(p, search);
}

static bool side_row(const char* id, UiIcon icon, uint32_t col, const char* label, uint32_t count, bool sel) {
    ImVec2 p0 = igGetCursorScreenPos();
    float w = igGetContentRegionAvail().x, h = igGetFrameHeight() + 4.0f;
    bool hit = igSelectable_Bool(id, sel, 0, (ImVec2){ w, h });
    ui_tip_item(icon, label, TR("Shows the plugins of this group."), NULL);
    ImDrawList* dl = igGetWindowDrawList();
    float isz = h - 8.0f;
    ui_icon(dl, icon, p0.x + 4.0f, p0.y + 4.0f, isz, col);
    char n[16];
    snprintf(n, sizeof n, "%u", count);
    ImVec2 ts = igCalcTextSize(n, NULL, false, -1);
    float ty = p0.y + (h - igGetTextLineHeight()) * 0.5f;
    ImDrawList_AddText_Vec2(dl, (ImVec2){ p0.x + isz + 12.0f, ty }, TH(sel ? TK_TEXT_STRONG : TK_TEXT), label, NULL);
    ImDrawList_AddRectFilled(dl, (ImVec2){ p0.x + w - ts.x - 14.0f, ty - 1.0f }, (ImVec2){ p0.x + w - 4.0f, ty + ts.y + 1.0f }, TH(TK_BG_CONTROL), 8.0f, 0);
    ImDrawList_AddText_Vec2(dl, (ImVec2){ p0.x + w - ts.x - 9.0f, ty }, TH(TK_TEXT_DIM), n, NULL);
    return hit;
}

static void plugin_card(uint32_t i, float w) {
    const PluginInfo* p = plugin_at(i);
    igPushID_Int((int)i);
    float pad = 10.0f, isz = 44.0f, line = igGetTextLineHeightWithSpacing();
    float h = pad * 2.0f + line * 5.6f;
    ImVec2 p0 = igGetCursorScreenPos();
    ImDrawList* dl = igGetWindowDrawList();
    bool hover = igIsMouseHoveringRect(p0, (ImVec2){ p0.x + w, p0.y + h }, true);
    uint32_t tint = plugin_tint(p);
    ImDrawList_AddRectFilled(dl, p0, (ImVec2){ p0.x + w, p0.y + h }, TH(hover ? TK_BG_HOVER : TK_BG_RAISED), 6.0f, 0);
    ImDrawList_AddRect(dl, p0, (ImVec2){ p0.x + w, p0.y + h }, p->enabled ? THA(g_cats[cat_of(p)].token, 170) : TH(TK_BORDER), 6.0f, 1.0f, 0);
    // the icon in its family's color, on a rounded tile
    ImVec2 ip = { p0.x + pad, p0.y + pad };
    ImDrawList_AddRectFilled(dl, ip, (ImVec2){ ip.x + isz, ip.y + isz }, THA(g_cats[cat_of(p)].token, 46), 8.0f, 0);
    ui_icon(dl, plugin_icon(p), ip.x + 6.0f, ip.y + 6.0f, isz - 12.0f, p->enabled ? tint : TH(TK_TEXT_DIM));
    cat_badge(dl, p, ip.x, ip.y + isz, isz); // (its category: the small badge at the lower left)
    if (igIsMouseHoveringRect(ip, (ImVec2){ ip.x + isz, ip.y + isz }, true) && igIsWindowHovered(0)) icon_tooltip(p);
    float tx = ip.x + isz + pad;
    igSetCursorScreenPos((ImVec2){ tx, p0.y + pad - 2.0f });
    igTextColored(THV(TK_TEXT_STRONG), "%s", TR(p->friendly));
    igSetCursorScreenPos((ImVec2){ tx, p0.y + pad + line - 2.0f });
    igTextColored(THV(TK_TEXT_DIM), "%s %s%s%s", TR("Version"), p->version, p->author[0] ? "  |  " : "", p->author);
    // Enabled at the top right
    char en_label[64];
    snprintf(en_label, sizeof en_label, "%s##en", TR("Enabled"));
    ImVec2 ls = igCalcTextSize(TR("Enabled"), NULL, false, -1);
    igSetCursorScreenPos((ImVec2){ p0.x + w - ls.x - igGetFrameHeight() - pad - 6.0f, p0.y + pad - 2.0f });
    bool en = p->enabled;
    if (igCheckbox(en_label, &en)) plugin_set_enabled(i, en);
    // the description, wrapped in the card
    igSetCursorScreenPos((ImVec2){ tx, p0.y + pad + line * 2.0f });
    float desc_bottom = p0.y + h - pad - line - 2.0f; // (whole lines only: the state's row stays clear)
    igPushClipRect((ImVec2){ tx, p0.y + pad + line * 2.0f }, (ImVec2){ p0.x + w - pad, desc_bottom }, true);
    igPushTextWrapPos(igGetCursorPosX() + (p0.x + w - tx - pad));
    igPushStyleColor_Vec4(ImGuiCol_Text, THV(TK_TEXT));
    if (p->description[0]) igTextWrapped("%s", TR(p->description));
    igPopStyleColor(1);
    igPopTextWrapPos();
    igPopClipRect();
    // the state at the bottom: where it is from, what it adds, restart / error
    igSetCursorScreenPos((ImVec2){ p0.x + pad, p0.y + h - pad - igGetTextLineHeight() });
    const char* where = p->builtin ? TR("Built-in") : p->project ? TR("Project") : TR("Engine");
    igTextColored(THV(TK_TEXT_DIM), "%s  |  %s", where, TR(g_cats[cat_of(p)].name));
    igSameLine(0, 14.0f);
    if (p->faulted || (p->error[0] && !p->loaded)) {
        igTextColored(THV(TK_ERROR), "%s: %s", TR("Not working"), p->error);
        if (igIsItemHovered(0)) igSetTooltip("%s", p->error);
    } else if (!p->builtin && p->enabled != p->enabled_at_start)
        igTextColored(THV(TK_WARN), "%s", TR("Restart needed"));
    else if (p->builtin && !strcmp(p->name, PLUGIN_GAMEPLAY)) {
        uint32_t nodes = 0;
        for (uint32_t k = 0; k < bp_node_kind_count(); k++) nodes += bp_kind_gameplay(k);
        if (p->enabled) igTextColored(THV(TK_OK), TR("On: %u nodes and 13 components"), nodes);
        else igTextDisabled("%s", TR("Off: its nodes, components, actors and assets are hidden"));
    } else if (p->builtin)
        igTextColored(p->enabled ? THV(TK_OK) : THV(TK_TEXT_DISABLED), "%s", p->enabled ? TR("On (Tools > Plugins)") : TR("Off"));
    else if (p->loaded)
        igTextColored(THV(TK_OK), TR("Loaded: %u nodes, %u ticks, %u menu items (%.1f ms)"), p->nfuncs, p->nticks, p->nmenus, p->load_ms);
    else
        igTextDisabled("%s", p->enabled_at_start ? TR("Not loaded") : TR("Disabled"));
    if (p->nfuncs && igIsItemHovered(0)) { // (the nodes it adds)
        igBeginTooltip();
        for (uint32_t k = 0; k < plugin_fn_count(); k++) {
            const PluginFn* f = plugin_fn_at(k);
            if (f->plugin == i) igBulletText("%s  (%s)  %s", f->name, f->pure ? TR("pure") : TR("callable"), f->pins);
        }
        igEndTooltip();
    }
    igSetCursorScreenPos(p0);
    igDummy((ImVec2){ w, h });
    igPopID();
}

// (2026-11-26) --plugin-icons-test (the test plugin_icons): every built-in plugin (the editor kit, the Gameplay Framework)
// and every Farm*, Horror* and example plugin has its own icon, by its Icon's name (none falls back), never its
// category's (that is its badge's), and an icon is shared only within a family (Farm*, Horror*, the examples, the
// kit's category). Prints each problem; true: none
static void icon_family(const PluginInfo* p, char* out, size_t cap) {
    if (!strncmp(p->name, "Farm", 4)) snprintf(out, cap, "Farm");
    else if (!strncmp(p->name, "Horror", 6)) snprintf(out, cap, "Horror");
    else if (strstr(p->name, "Example")) snprintf(out, cap, "Example");
    else snprintf(out, cap, "kit:%s", g_cats[cat_of(p)].name);
}
static bool icon_named_exact(const PluginInfo* p) {
    for (int k = 0; k < ICON_COUNT; k++)
        if (p->icon[0] && !_stricmp(ui_icon_name((UiIcon)k), p->icon)) return true;
    return false;
}
bool plugins_icons_check(void) {
    uint32_t n = plugin_count(), checked = 0, bad = 0;
    for (uint32_t i = 0; i < n; i++) {
        const PluginInfo* p = plugin_at(i);
        bool ours = p->builtin || !strncmp(p->name, "Farm", 4) || !strncmp(p->name, "Horror", 6) || strstr(p->name, "Example");
        if (!ours) continue;
        checked++;
        if (!icon_named_exact(p)) printf("[RealEngine] FAIL: plugin_icons: %s has no icon of its own (Icon \"%s\")\n", p->name, p->icon), bad++;
        else if (plugin_icon(p) == g_cats[cat_of(p)].icon) printf("[RealEngine] FAIL: plugin_icons: %s shows its category's icon (%s)\n", p->name, p->icon), bad++;
        char fa[64], fb[64];
        icon_family(p, fa, sizeof fa);
        for (uint32_t j = i + 1; j < n; j++) {
            const PluginInfo* q = plugin_at(j);
            if (!(q->builtin || !strncmp(q->name, "Farm", 4) || !strncmp(q->name, "Horror", 6) || strstr(q->name, "Example")) || plugin_icon(q) != plugin_icon(p)) continue;
            icon_family(q, fb, sizeof fb);
            if (strcmp(fa, fb)) printf("[RealEngine] FAIL: plugin_icons: %s and %s share the icon %s (families %s, %s)\n", p->name, q->name, p->icon, fa, fb), bad++;
        }
    }
    printf("[RealEngine] plugin_icons: %u plugins checked, %u problems%s\n", checked, bad, checked < 60 ? " (FAIL: fewer than 60: the plugins not found)" : "");
    return !bad && checked >= 60;
}

void plugins_window(bool* open) {
    if (!*open) return;
    igSetNextWindowSize((ImVec2){ 1080, 680 }, ImGuiCond_FirstUseEver);
    if (!igBegin(TR("Plugins"), open, 0)) {
        igEnd();
        return;
    }
    static char search[64], newname[48], msg[300];
    static bool msg_err;
    static int view = PV_ALL;
    // the top bar: the search, New Plugin, Open Folder; the restart's warning
    igSetNextItemWidth(320);
    igInputTextWithHint("##psearch", TR("Search plugins"), search, sizeof search, 0, NULL, NULL);
    igSameLine(0, -1);
    if (ui_icon_button("newp", ICON_PLUS, TR("New Plugin..."), TH(TK_ACCENT), false, NULL)) {
        if (mcp_uictl_tainted()) snprintf(msg, sizeof msg, "%s", TR("New Plugin is yours alone: input from the AI Connection is refused.")), msg_err = true;
        else igOpenPopup_Str("newplugin", 0);
    }
    igSameLine(0, -1);
    if (ui_icon_button("openp", ICON_OPEN, TR("Open Folder"), TH(TK_TEXT), false, NULL)) {
        char pr[800], dir[900];
        project_root(pr, sizeof pr);
        snprintf(dir, sizeof dir, "%s/Plugins", pr);
        re_make_dirs(dir);
        re_show_in_explorer(dir);
    }
    if (igBeginPopup("newplugin", 0)) {
        igTextUnformatted(TR("A plugin's folder in <project>/Plugins: plugin.json, Source/<Name>.c with one node, build.bat."), NULL);
        igSetNextItemWidth(220);
        igInputTextWithHint("##pname", TR("Name (letters, digits, _)"), newname, sizeof newname, 0, NULL, NULL);
        static bool cpp;
        igSameLine(0, -1);
        igCheckbox(TR("C++"), &cpp);
        igSameLine(0, -1);
        if (igButton(TR("Create"), (ImVec2){ 0, 0 })) {
            char pr[800], err[300] = "";
            project_root(pr, sizeof pr);
            if (plugin_create_ex(pr, newname, cpp, err, sizeof err))
                snprintf(msg, sizeof msg, TR("Created %s/Plugins/%s: run its build.bat, then restart the editor."), pr, newname), msg_err = false;
            else snprintf(msg, sizeof msg, "%s", err), msg_err = true;
            igCloseCurrentPopup();
        }
        igEndPopup();
    }
    bool restart = false;
    for (uint32_t i = 0; i < plugin_count(); i++) restart |= !plugin_at(i)->builtin && plugin_at(i)->enabled != plugin_at(i)->enabled_at_start;
    if (restart) {
        igSameLine(0, 16.0f);
        igTextColored(THV(TK_WARN), "%s", TR("Restart the editor for the plugins' changes to take effect."));
    }
    if (msg[0]) igTextColored(msg_err ? THV(TK_ERROR) : THV(TK_OK), "%s", msg);
    // the side bar: All, Built-in, Project, then every category with plugins, each with its count
    uint32_t n_all = 0, n_builtin = 0, n_project = 0, n_cat[NCATS] = { 0 };
    for (uint32_t i = 0; i < plugin_count(); i++) {
        const PluginInfo* p = plugin_at(i);
        if (p->unloaded) continue;
        n_all++, n_builtin += p->builtin, n_project += p->project, n_cat[cat_of(p)]++;
    }
    if (igBeginChild_Str("pcats", (ImVec2){ 210, 0 }, ImGuiChildFlags_Borders, 0)) {
        if (side_row("##all", ICON_PLUGIN, TH(TK_ACCENT), TR("All Plugins"), n_all, view == PV_ALL)) view = PV_ALL;
        if (side_row("##bi", ICON_PROJECT, TH(TK_ACCENT2), TR("Built-in"), n_builtin, view == PV_BUILTIN)) view = PV_BUILTIN;
        if (side_row("##pr", ICON_FOLDER, TH(TK_TEXT), TR("Project"), n_project, view == PV_PROJECT)) view = PV_PROJECT;
        igSeparatorText(TR("Categories"));
        for (int c = 0; c < NCATS; c++) {
            if (!n_cat[c]) continue;
            igPushID_Int(c);
            if (side_row("##cat", g_cats[c].icon, TH(g_cats[c].token), TR(g_cats[c].name), n_cat[c], view == c)) view = c;
            igPopID();
        }
    }
    igEndChild();
    igSameLine(0, -1);
    // the cards, two or three in a row by the width
    if (igBeginChild_Str("plist", (ImVec2){ 0, 0 }, 0, 0)) {
        if (!plugin_count()) igTextWrapped("%s", TR("No plugins found. A plugin is a folder with plugin.json and its DLL in <project>/Plugins or next to the engine (Plugins). New Plugin... makes one."));
        float avail = igGetContentRegionAvail().x, gap = 10.0f;
        int cols = avail > 1100.0f ? 3 : avail > 640.0f ? 2 : 1;
        float cw = (avail - gap * (float)(cols - 1)) / (float)cols;
        int col = 0;
        uint32_t shown = 0;
        for (uint32_t i = 0; i < plugin_count(); i++) {
            if (!plugin_shown(plugin_at(i), view, search)) continue;
            if (col) igSameLine(0, gap);
            plugin_card(i, cw);
            col = (col + 1) % cols;
            shown++;
            if (!col) igDummy((ImVec2){ 1, gap * 0.4f });
        }
        if (plugin_count() && !shown) igTextDisabled("%s", TR("No plugin matches the search."));
    }
    igEndChild();
    igEnd();
}

// (2026-11-26, N1) The plugins' components in the Details (plugins_v2.inc): each one the actor has, its fields edited
// in place (a float, an int, a bool, a vector, a color, a string, an actor by name); the Add menu's entries
#include "components.h"
#include "ecs.h"

static bool field_row(World* w, const PluginComp* c, const PluginCompField* f, CBpOverride* o) {
    bool ch = false;
    igPushID_Str(f->name);
    bool straw = !strcmp(c->name, "Harvester") && !strcmp(f->name, "Straw Output");
    igTextUnformatted(straw ? TR("Straw Output") : f->name, NULL); // (the field's name: the plugin's own words)
    if (f->tip[0]) ui_item_tip(TR(f->tip)); // (C4) the plugin's tooltip for the field (component_tip)
    igSameLine(igGetFontSize() * 9.0f, 0);
    igSetNextItemWidth(-1);
    switch (f->type) {
    case PLUGIN_PT_INT: {
        int v = (int)o->v[0];
        if (igDragInt("##v", &v, 0.2f, 0, 0, "%d", 0)) o->v[0] = (float)v, ch = true; // tips: none (a plugin component's field: its plugin's tooltip above)
        break;
    }
    case PLUGIN_PT_BOOL: {
        bool b = o->v[0] != 0.0f;
        if (straw) {
            bool open = igBeginCombo("##v", b ? TR("Windrow") : TR("Chop"), 0);
            ui_item_tip(TR("Windrow leaves straw for the baler. Chop shreds the straw behind the combine."));
            if (open) {
                if (igSelectable_Bool(TR("Windrow"), b, 0, (ImVec2){ 0, 0 }) && !b) o->v[0] = 1.0f, ch = true;
                if (igSelectable_Bool(TR("Chop"), !b, 0, (ImVec2){ 0, 0 }) && b) o->v[0] = 0.0f, ch = true;
                igEndCombo();
            }
            break;
        }
        if (igCheckbox("##v", &b)) o->v[0] = b ? 1.0f : 0.0f, ch = true; // tips: none (a plugin component's field)
        break;
    }
    case PLUGIN_PT_VECTOR: case PLUGIN_PT_ROTATOR: ch |= igDragFloat3("##v", o->v, 0.5f, 0, 0, "%.2f", 0); break; // tips: none (a plugin component's field)
    case PLUGIN_PT_COLOR: ch |= igColorEdit4("##v", o->v, 0); break; // tips: none (a plugin component's field)
    case PLUGIN_PT_STRING: case PLUGIN_PT_NAME: ch |= igInputText("##v", o->text, sizeof o->text, 0, NULL, NULL); break; // tips: none (a plugin component's field)
    case PLUGIN_PT_ACTOR: {
        Entity cur;
        memcpy(&cur, &o->v[0], sizeof cur);
        const CName* cn = cur && ecs_alive(w, cur) ? ecs_get(w, cur, COMP_NAME) : NULL;
        if (igBeginCombo("##v", cn ? cn->text : TR("None"), 0)) { // tips: none (a plugin component's actor field)
            if (igSelectable_Bool(TR("None"), !cur, 0, (ImVec2){ 0, 0 })) memset(o->v, 0, sizeof o->v), ch = true;
            for (uint32_t ai = 0; ai < w->archetype_count; ai++) {
                const EcsArchetype* a = &w->archetypes[ai];
                if (!a->count || !(a->mask & COMP_BIT(COMP_NAME)) || !(a->mask & COMP_BIT(COMP_TRANSFORM)) || (a->mask & COMP_BIT(COMP_ATTACH))) continue;
                const CName* nm = ecs_arch_column(a, COMP_NAME);
                const Entity* es = ecs_arch_entities(a);
                for (uint32_t i = 0; i < a->count; i++) {
                    igPushID_Int((int)es[i]);
                    if (igSelectable_Bool(nm[i].text, es[i] == cur, 0, (ImVec2){ 0, 0 })) memset(o->v, 0, sizeof o->v), memcpy(&o->v[0], &es[i], sizeof es[i]), ch = true; // tips: none (an actor: its name)
                    igPopID();
                }
            }
            igEndCombo();
        }
        break;
    }
    default: ch |= igDragFloat("##v", &o->v[0], 0.05f, 0, 0, "%.3f", 0); break; // tips: none (a plugin component's field)
    }
    if (f->tip[0]) ui_item_tip(TR(f->tip)); // (C4) on the widget too
    igPopID();
    return ch;
}

bool plugin_comps_details(World* w, uint32_t actor, void (*before)(void* u), void* u) {
    bool ch = false;
    for (uint32_t ci = 0; ci < plugin_comp_count(); ci++) {
        uint32_t e = plugin_comp_of(w, actor, (int)ci);
        if (!e) continue;
        const PluginComp* c = plugin_comp_at(ci);
        CBlueprint* b = ecs_get(w, e, COMP_BLUEPRINT);
        if (!b) continue;
        igPushID_Int((int)ci);
        bool keep = true;
        if (igCollapsingHeader_BoolPtr(c->name, &keep, ImGuiTreeNodeFlags_DefaultOpen)) { // tips: none (a plugin's component: its name, its tooltip below)
            if (c->tooltip[0]) igSetItemTooltip("%s", c->tooltip);
            for (int k = 0; k < c->nfields && k < BP_MAX_OVERRIDES; k++) {
                if (!field_row(w, c, &c->f[k], &b->ov[k])) continue;
                if ((uint32_t)k >= b->noverrides) { // field added to a component stored in an older level
                    b->ov[k].var = c->f[k].hash;
                    b->noverrides = (uint32_t)k + 1;
                }
                ch = true;
            }
        }
        if (!keep) {
            if (before) before(u);
            ecs_destroy(w, e), ch = true;
        }
        igPopID();
    }
    if (ch) ecs_touch(w, actor);
    return ch;
}

static bool comp_name_has(const char* name, const char* find) { // (a search, letters' case ignored)
    if (!find || !find[0]) return true;
    for (const char* s = name; *s; s++) {
        size_t k = 0;
        while (find[k] && s[k] && tolower((unsigned char)s[k]) == tolower((unsigned char)find[k])) k++;
        if (!find[k]) return true;
    }
    return false;
}
bool plugin_comps_add_menu(World* w, uint32_t actor, void (*before)(void* u), void* u, const char* find, const char* header, int* shown) {
    bool made = false;
    int n = 0;
    for (uint32_t ci = 0; ci < plugin_comp_count(); ci++) {
        const PluginComp* c = plugin_comp_at(ci);
        if (plugin_comp_of(w, actor, (int)ci) || !comp_name_has(c->name, find)) continue;
        if (!n++ && header) igSeparatorText(header);
        if (ui_menu_item(ICON_PLUGIN, c->name, NULL, false, true)) { // tips: none (a plugin's component: its name)
            if (before) before(u);
            made |= plugin_comp_add(w, actor, (int)ci) != 0;
        }
        if (c->tooltip[0]) igSetItemTooltip("%s", c->tooltip);
    }
    if (shown) *shown = n;
    return made;
}

// (2026-11-26, regression) Edit > Plugins' search in the translated texts: in Portuguese "Terror" (Horror's), "Ruído" and
// "ruido" (Noise & Lure's "Terror: Ruído e Isca") found something; before, only the English texts were searched
bool plugins_ui_search_selftest(void) {
    int keep = i18n_language();
    i18n_set_language(LANG_PT_BR);
    static const char* const qs[] = { "Terror", "Ruído", "ruido", "TERROR", "Horror" };
    bool ok = true;
    for (size_t k = 0; k < sizeof qs / sizeof qs[0]; k++) {
        uint32_t n = 0;
        for (uint32_t i = 0; i < plugin_count(); i++)
            if (!plugin_at(i)->unloaded && plugin_matches(plugin_at(i), qs[k])) n++;
        printf("[RealEngine] Plugins search (pt): \"%s\" finds %u%s\n", qs[k], n, n ? "" : "  FAIL");
        if (!n) ok = false;
    }
    i18n_set_language(keep);
    return ok;
}
