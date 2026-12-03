// UI tools run on the editor thread. Item capture is enabled only while a call owns it.
#include <GLFW/glfw3.h>
#define CIMGUI_DEFINE_ENUMS_AND_STRUCTS
#include <cimgui.h>

#include <float.h>
#include <math.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include "async.h"
#include "editor.h"
#include "editor_dock.h"
#include "editor_host.h"
#include "i18n.h"
#include "mcp_uictl.h"
#include "mcp_module.h"
#include "platform.h"
#include "vkctx.h"

extern int GREHighlight;
extern int re_imgui_glfw_key(int keycode);

enum { MAX_WINDOWS = 128, MAX_STEPS = 32, MAX_MATCHES = 100 };

typedef struct UiItem {
    char label[128], window[192];
    ImGuiID id, viewport;
    float rect[4];
    bool disabled, popup, protected;
} UiItem;

typedef struct UiFrame {
    int frame, items, nprotected;
    UiItem item[MCP_UI_ITEMS_MAX];
    float protected_rect[MCP_UI_PROTECT_MAX][4];
    bool protect_overflow;
} UiFrame;

typedef struct UiPoint {
    float x, y;
    ImGuiID viewport;
} UiPoint;

typedef struct UiWindow {
    ImGuiID id;
    char name[192];
} UiWindow;

typedef enum UiOp { CLICK, DRAG, WHEEL, KEY, TEXT, WINDOW } UiOp;
typedef struct UiStep {
    UiOp op;
    UiPoint from, to;
    ImGuiKey key;
    int button, mods;
    float dx, dy;
    const char* text;
    ImGuiID window;
} UiStep;

typedef struct UiPicture {
    uint8_t* pixels;
    char* b64;
    uint32_t width, height, out_width, out_height;
    bool done, detached;
} UiPicture;

typedef struct UiCall {
    McpCall* request;
    UiStep steps[MAX_STEPS];
    int count, step, phase, settled, menu_depth;
    int start_frame, prepared_frame;
    ImGuiID held_focus;
    ImGuiKey held_key;
    int held_mods, held_button;
    bool old_synthetic, input_owned, nav_check;
    unsigned dialogs;
    int old_count;
    UiWindow old[MAX_WINDOWS];
    UiPicture* picture;
    uint32_t width, height, out_width, out_height;
    ImVec2 shot_pos, shot_scale;
    const char* error;
} UiCall;

static UiFrame g_frames[2];
static UiCall* g_call;
static int g_taint_frame;
static double g_taint_until;
static const char* (*g_clipboard_get)(ImGuiContext*);
static const char k_protected[] = "That is the AI Connection window: only the user changes it.";
static const char k_refused[] = "This control is reserved for the user. Use tool_help for the editor actions available to MCP.";

static UiFrame* ui_frame(int frame) {
    UiFrame* f = &g_frames[frame & 1];
    if (f->frame != frame) {
        f->frame = frame;
        f->items = f->nprotected = 0;
        f->protect_overflow = false;
    }
    return f;
}

static bool protected_window(const ImGuiWindow* w) {
    for (; w; w = w->ParentWindowInBeginStack) {
        if (strstr(w->Name, "###mcp_window") || strstr(w->Name, "###mcp_protected_")) return true;
    }
    return false;
}

static bool protected_focus(const ImGuiContext* g) {
    return protected_window(g->NavWindow) || protected_window(g->ActiveIdWindow) ||
           protected_window(g->NavWindowingTarget);
}

bool mcp_uictl_tainted(void) {
    if (!g_taint_until) return false;
    if ((g_call && (g_call->held_key || g_call->held_button >= 0)) ||
        (igGetCurrentContext() && igGetFrameCount() <= g_taint_frame) || re_time_seconds() < g_taint_until) return true;
    g_taint_until = 0.0;
    return false;
}

static const char* clipboard_get(ImGuiContext* ctx) {
    // The user may have just copied an HTTP setup, including its token.
    return !mcp_uictl_tainted() && g_clipboard_get ? g_clipboard_get(ctx) : "";
}

static void stamp_input(void) {
    g_taint_frame = igGetFrameCount() + MCP_UI_TAINT_FRAMES + 1;
    g_taint_until = re_time_seconds() + MCP_UI_TAINT_SECONDS;
    ImGuiPlatformIO* io = igGetPlatformIO_Nil();
    if (io->Platform_GetClipboardTextFn != clipboard_get) {
        g_clipboard_get = io->Platform_GetClipboardTextFn;
        io->Platform_GetClipboardTextFn = clipboard_get;
    }
}

int mcp_uictl_glfw_key(GLFWwindow* window, int key) {
    UiCall* u = g_call;
    if (u && (u->held_key || u->held_mods)) {
        int k = re_imgui_glfw_key(key);
        if ((k && k == u->held_key) ||
            (key == GLFW_KEY_LEFT_CONTROL && (u->held_mods & ImGuiMod_Ctrl)) ||
            (key == GLFW_KEY_LEFT_SHIFT && (u->held_mods & ImGuiMod_Shift)) ||
            (key == GLFW_KEY_LEFT_ALT && (u->held_mods & ImGuiMod_Alt)) ||
            (key == GLFW_KEY_LEFT_SUPER && (u->held_mods & ImGuiMod_Super))) return GLFW_PRESS;
    }
    return glfwGetKey(window, key);
}

int mcp_uictl_glfw_button(GLFWwindow* window, int button) {
    if (g_call && g_call->held_button == button) return GLFW_PRESS;
    return glfwGetMouseButton(window, button);
}

void mcp_uictl_protect_rect(float x0, float y0, float x1, float y1) {
    if (!g_call || x0 >= x1 || y0 >= y1) return;
    UiFrame* f = ui_frame(igGetFrameCount());
    if (f->nprotected == MCP_UI_PROTECT_MAX) {
        f->protect_overflow = true;
        return;
    }
    float* r = f->protected_rect[f->nprotected++];
    r[0] = x0, r[1] = y0, r[2] = x1, r[3] = y1;
}

void mcp_uictl_protect_current_window(void) {
    if (!g_call) return;
    const ImGuiWindow* w = igGetCurrentWindow();
    if (!w->Hidden && (!w->DockIsActive || w->DockTabIsVisible))
        mcp_uictl_protect_rect(w->Pos.x, w->Pos.y, w->Pos.x + w->Size.x, w->Pos.y + w->Size.y);
    if (w->DockIsActive) {
        ImRect_c r = w->DC.DockTabItemRect;
        mcp_uictl_protect_rect(r.Min.x, r.Min.y, r.Max.x, r.Max.y);
    }
}

static bool inside(const float r[4], UiPoint p) {
    return p.x >= r[0] && p.x < r[2] && p.y >= r[1] && p.y < r[3];
}

static const char* const k_reserved[] = {
    "Quit", "Exit", "Save and Quit", "Restart", "Restart All", "Restart Now", "Check for Updates...",
    "Download and Install", "Release Page", "Publish", "Upload", "Steam", "Send Report", "Report a Bug...",
    "Send a Suggestion...", "Send Suggestion", "Open the Reports Folder", "Source Control", "Git", "Submit Content...",
    "Track Binaries with Git LFS", "Pull", "Push", "Open URL", "Language", "Editor Language", "Website", "GitHub",
    "Support Rivora Engine (Donate)", "Open in Explorer", "Create Upload Key",
};

static bool reserved_label(const char* label) {
    while (*label == ' ') label++;
    const char* end = strstr(label, "##");
    size_t n = end ? (size_t)(end - label) : strlen(label);
    while (n && (label[n-1] == ' ' || label[n-1] == '.')) n--;
    for (size_t i = 0; i < sizeof k_reserved / sizeof k_reserved[0]; i++) {
        const char* a = k_reserved[i];
        const char* b = i18n_has(a) ? TR(a) : a;
        size_t na = strlen(a), nb = strlen(b);
        while (na && a[na-1] == '.') na--;
        while (nb && b[nb-1] == '.') nb--;
        if ((n == na && !_strnicmp(label, a, n)) || (n == nb && !_strnicmp(label, b, n))) return true;
    }
    return false;
}

static void capture_item(const char* label, float x0, float y0, float x1, float y1) {
    ImGuiContext* g = igGetCurrentContext();
    ImGuiWindow* w = g->CurrentWindow;
    if (!(g->LastItemData.StatusFlags & ImGuiItemStatusFlags_Visible) || !w || !w->RootWindow ||
        (w->RootWindow->Flags & ImGuiWindowFlags_Tooltip)) return;
    x0 = fmaxf(x0, w->ClipRect.Min.x), y0 = fmaxf(y0, w->ClipRect.Min.y);
    x1 = fminf(x1, w->ClipRect.Max.x), y1 = fminf(y1, w->ClipRect.Max.y);
    if (x1 <= x0 || y1 <= y0) return;
    while (*label == ' ') label++;
    const char* cut = strstr(label, "##");
    size_t n = cut ? (size_t)(cut - label) : strlen(label);
    while (n && label[n-1] == ' ') n--;
    if (!n && (!cut || !cut[2])) return;
    UiFrame* f = ui_frame(g->FrameCount);
    if (f->items == MCP_UI_ITEMS_MAX) return;
    UiItem* it = &f->item[f->items++];
    if (n) snprintf(it->label, sizeof it->label, "%.*s", (int)n, label);
    else snprintf(it->label, sizeof it->label, "%s", cut + 1);
    snprintf(it->window, sizeof it->window, "%s", w->RootWindow->Name);
    it->rect[0] = x0, it->rect[1] = y0, it->rect[2] = x1, it->rect[3] = y1;
    it->id = g->LastItemData.ID;
    it->viewport = w->ViewportId;
    it->protected = protected_window(w);
    it->disabled = (g->LastItemData.ItemFlags & ImGuiItemFlags_Disabled) != 0;
    it->popup = (w->RootWindow->Flags & (ImGuiWindowFlags_Popup | ImGuiWindowFlags_ChildMenu)) != 0;
}

static ImVec2 frame_scale(void) {
    const ImGuiIO* io = igGetIO_Nil();
    return (ImVec2){ io->DisplayFramebufferScale.x > 0 ? io->DisplayFramebufferScale.x : 1,
                     io->DisplayFramebufferScale.y > 0 ? io->DisplayFramebufferScale.y : 1 };
}

static void write_rect(JsonWriter* w, const float r[4], ImVec2 pos, ImVec2 scale) {
    float out[4] = { (r[0] - pos.x) * scale.x, (r[1] - pos.y) * scale.y,
                     (r[2] - pos.x) * scale.x, (r[3] - pos.y) * scale.y };
    jw_kfloats(w, "rect", out, 4);
}

static void write_item(JsonWriter* w, const UiItem* it, ImVec2 pos, ImVec2 scale, int index) {
    jw_obj_begin(w);
    jw_kstr(w, "label", it->label);
    jw_kstr(w, "window", it->window);
    write_rect(w, it->rect, pos, scale);
    jw_kbool(w, "disabled", it->disabled || it->protected);
    jw_kbool(w, "detached", it->viewport != igGetMainViewport()->ID);
    if (index >= 0) jw_kint(w, "index", index);
    jw_obj_end(w);
}

static UiPoint center(const UiItem* it) {
    return (UiPoint){ (it->rect[0] + it->rect[2]) * 0.5f, (it->rect[1] + it->rect[3]) * 0.5f, it->viewport };
}

static bool window_matches(const char* name, const char* filter) {
    if (!filter[0]) return true;
    return mcp_icontains(name, filter) || (i18n_has(filter) && mcp_icontains(name, TR(filter)));
}

static int match_rank(const char* label, const char* query, const char* translated) {
    if (!strcmp(label, query)) return 1;
    if (!strcmp(label, translated)) return 2;
    if (!_stricmp(label, query) || !_stricmp(label, translated)) return 3;
    if (mcp_icontains(label, query) || mcp_icontains(label, translated)) return 4;
    return 0;
}

static int matches(const UiFrame* f, const char* query, const char* window, bool popup, int* indices, int cap) {
    int best = 5, count = 0;
    if (!query[0]) return 0;
    const char* translated = i18n_has(query) ? TR(query) : query;
    for (int i = 0; i < f->items; i++) {
        const UiItem* it = &f->item[i];
        if ((popup && !it->popup) || !window_matches(it->window, window)) continue;
        int rank = match_rank(it->label, query, translated);
        if (!rank || rank > best) continue;
        if (rank < best) best = rank, count = 0;
        if (count < cap) indices[count] = i;
        count++;
    }
    return count;
}

static void write_matches(McpCall* c, const UiFrame* f, const int* ids, int count, int limit, bool ambiguous) {
    jw_obj_begin(&c->body);
    if (ambiguous) {
        c->is_error = true;
        jw_kstr(&c->body, "error", "Several items match; pass their index or narrow the window.");
    }
    jw_kint(&c->body, "total", count);
    jw_key(&c->body, "matches");
    jw_arr_begin(&c->body);
    for (int i = 0; i < count && i < limit; i++)
        write_item(&c->body, &f->item[ids[i]], igGetMainViewport()->Pos, frame_scale(), i);
    jw_arr_end(&c->body);
    jw_obj_end(&c->body);
}

static bool get_point(McpCall* c, const UiFrame* f, const JsonValue* v, bool popup, UiPoint* point) {
    if (v && v->type == JSON_ARRAY) {
        const ImGuiViewport* vp = igGetMainViewport();
        ImVec2 scale = frame_scale();
        double x = json_num(json_at(v, 0), -1), y = json_num(json_at(v, 1), -1);
        if (json_len(v) == 2 && x >= 0 && y >= 0 && x / scale.x < vp->Size.x && y / scale.y < vp->Size.y) {
            *point = (UiPoint){ vp->Pos.x + (float)(x / scale.x), vp->Pos.y + (float)(y / scale.y), vp->ID };
            return true;
        }
        mcp_fail(c, "Use [x,y] within the main window in full framebuffer pixels.");
        return false;
    }
    const char* label = json_str(v, "");
    int ids[MCP_UI_ITEMS_MAX];
    int n = matches(f, label, json_get_str(c->args, "window", ""), popup, ids, MCP_UI_ITEMS_MAX);
    const JsonValue* ix = json_get(c->args, "index");
    int index = json_int(ix, 0);
    if (!n) mcp_fail(c, "No visible item matches '%s'. Try ui_screenshot with items:true.", label);
    else if (n > 1 && !ix) write_matches(c, f, ids, n, MAX_MATCHES, true);
    else if (index < 0 || index >= n) mcp_fail(c, "Index must be between 0 and %d.", n - 1);
    else {
        const UiItem* it = &f->item[ids[index]];
        if (it->protected) mcp_fail(c, "%s", k_protected);
        else if (it->disabled) mcp_fail(c, "That item is disabled.");
        else if (reserved_label(it->label)) mcp_fail(c, "%s", k_refused);
        else return *point = center(it), true;
    }
    return false;
}

static bool is_window(const ImGuiWindow* w) {
    return w->Active && (!w->Hidden || w->DockIsActive) && !w->IsFallbackWindow &&
           (w->DockIsActive || !(w->Flags & ImGuiWindowFlags_ChildWindow)) && // (ImGui flags a docked panel as a child)
           !(w->Flags & (ImGuiWindowFlags_Tooltip | ImGuiWindowFlags_DockNodeHost));
}

static void write_window(JsonWriter* out, const ImGuiWindow* w) {
    const ImGuiContext* g = igGetCurrentContext();
    float rect[] = { w->Pos.x, w->Pos.y, w->Pos.x + w->Size.x, w->Pos.y + w->Size.y };
    jw_obj_begin(out);
    jw_kstr(out, "name", w->Name);
    jw_kint(out, "id", w->ID);
    write_rect(out, rect, igGetMainViewport()->Pos, frame_scale());
    jw_kbool(out, "focused", g->NavWindow && g->NavWindow->RootWindow == w);
    jw_kbool(out, "docked", w->DockIsActive);
    jw_kbool(out, "protected", protected_window(w));
    jw_kbool(out, "popup", (w->Flags & ImGuiWindowFlags_Popup) != 0);
    jw_kbool(out, "detached", w->ViewportId != igGetMainViewport()->ID);
    jw_obj_end(out);
}

static void write_windows(JsonWriter* out, bool detached_only) {
    ImGuiContext* g = igGetCurrentContext();
    jw_arr_begin(out);
    for (int i = 0; i < g->Windows.Size; i++) {
        ImGuiWindow* w = g->Windows.Data[i];
        if (is_window(w) && (!detached_only || w->ViewportId != igGetMainViewport()->ID)) write_window(out, w);
    }
    jw_arr_end(out);
}

static ImGuiWindow* find_window(UiCall* u, const char* name) {
    ImGuiContext* g = igGetCurrentContext();
    int best = 5, n = 0;
    ImGuiWindow* selected = NULL;
    const char* translated = i18n_has(name) ? TR(name) : name;
    for (int i = 0; i < g->Windows.Size; i++) {
        ImGuiWindow* w = g->Windows.Data[i];
        if (!is_window(w)) continue;
        char label[192];
        const char* hash = strstr(w->Name, "##");
        snprintf(label, sizeof label, "%.*s", hash ? (int)(hash - w->Name) : (int)strlen(w->Name), w->Name);
        int rank = !strcmp(w->Name, name) ? 1 : match_rank(label, name, translated);
        if (!rank && mcp_icontains(w->Name, name)) rank = 4;
        if (rank && rank <= best) {
            if (rank < best) n = 0;
            best = rank, selected = w, n++;
        }
    }
    if (n == 1) return selected;
    u->error = n ? "Several windows match. Use the complete name from ui_windows." : "No open window matches. Use ui_windows.";
    return NULL;
}

static void snapshot_windows(UiCall* u) {
    ImGuiContext* g = igGetCurrentContext();
    for (int i = 0; i < g->Windows.Size && u->old_count < MAX_WINDOWS; i++) {
        ImGuiWindow* w = g->Windows.Data[i];
        if (!is_window(w)) continue;
        UiWindow* old = &u->old[u->old_count++];
        old->id = w->ID;
        snprintf(old->name, sizeof old->name, "%s", w->Name);
    }
}

static void gesture_result(McpCall* c, const UiCall* u, const UiFrame* f) {
    ImGuiContext* g = igGetCurrentContext();
    jw_obj_begin(&c->body);
    jw_kbool(&c->body, "done", true);
    jw_kstr(&c->body, "focused", g->NavWindow ? g->NavWindow->RootWindow->Name : "");
    jw_key(&c->body, "opened");
    jw_arr_begin(&c->body);
    for (int i = 0; i < g->Windows.Size; i++) {
        ImGuiWindow* w = g->Windows.Data[i];
        if (!is_window(w)) continue;
        int n = 0;
        while (n < u->old_count && u->old[n].id != w->ID) n++;
        if (n == u->old_count) jw_str(&c->body, w->Name);
    }
    jw_arr_end(&c->body);
    jw_key(&c->body, "closed");
    jw_arr_begin(&c->body);
    for (int i = 0; i < u->old_count; i++) {
        ImGuiWindow* w = igFindWindowByID(u->old[i].id);
        if (!w || !is_window(w)) jw_str(&c->body, u->old[i].name);
    }
    jw_arr_end(&c->body);
    if (g->HoveredId) {
        for (int i = f->items - 1; i >= 0; i--) {
            if (f->item[i].id != g->HoveredId) continue;
            jw_key(&c->body, "hovered");
            write_item(&c->body, &f->item[i], igGetMainViewport()->Pos, frame_scale(), -1);
            break;
        }
    }
    jw_obj_end(&c->body);
}

static void mouse_to(UiPoint p) {
    ImGuiIO* io = igGetIO_Nil();
    ImGuiIO_AddMouseSourceEvent(io, ImGuiMouseSource_Mouse);
    ImGuiIO_AddMouseViewportEvent(io, p.viewport);
    ImGuiIO_AddMousePosEvent(io, p.x, p.y);
}

static void key_event(ImGuiKey key, bool down) { ImGuiIO_AddKeyEvent(igGetIO_Nil(), key, down); }

static void modifier_events(int mask, bool down) {
    static const ImGuiKey mods[] = { ImGuiMod_Ctrl, ImGuiMod_Shift, ImGuiMod_Alt, ImGuiMod_Super };
    static const ImGuiKey keys[] = { ImGuiKey_LeftCtrl, ImGuiKey_LeftShift, ImGuiKey_LeftAlt, ImGuiKey_LeftSuper };
    for (int i = 0; i < 4; i++) {
        if (!(mask & mods[i])) continue;
        key_event(mods[i], down);
        key_event(keys[i], down);
    }
}

static void release_input(UiCall* u, bool cancel) {
    if (u->held_key) key_event(u->held_key, false);
    if (u->held_button >= 0) {
        if (cancel) {
            ImGuiContext* g = igGetCurrentContext();
            igClearActiveID();
            g->MovingWindow = NULL;
            mouse_to((UiPoint){ -FLT_MAX, -FLT_MAX, igGetMainViewport()->ID });
        }
        ImGuiIO_AddMouseButtonEvent(igGetIO_Nil(), u->held_button, false);
    }
    if (u->held_mods) modifier_events(u->held_mods, false);
    if (u->held_key || u->held_button >= 0 || u->held_mods) stamp_input();
    u->held_key = ImGuiKey_None;
    u->held_mods = 0;
    u->held_button = -1;
}

static void stop_input(UiCall* u, const char* why) {
    if (igGetCurrentContext()) release_input(u, true);
    u->error = why;
}

bool mcp_uictl_require_path_tool(const char* message) {
    if (!g_call || !g_call->input_owned) return false;
    stop_input(g_call, message);
    return true;
}

static void check_navigation(UiCall* u) {
    ImGuiContext* g = igGetCurrentContext();
    if (!u->nav_check || !protected_focus(g)) return;
    g->NavWindowingTarget = g->NavWindowingTargetAnim = NULL;
    g->NavWindowingToggleLayer = false;
    if (protected_window(g->NavWindow) && u->held_focus) {
        ImGuiWindow* prior = igFindWindowByID(u->held_focus);
        if (prior && prior->Active && !protected_window(prior)) igFocusWindow(prior, 0);
    }
    stop_input(u, k_protected);
}

static bool allow_mouse(UiCall* u, const UiFrame* f, UiPoint p, bool activate) {
    if (f->protect_overflow) {
        stop_input(u, k_protected);
        return false;
    }
    for (int i = 0; i < f->nprotected; i++) {
        if (!inside(f->protected_rect[i], p)) continue;
        stop_input(u, k_protected);
        return false;
    }
    if (activate) {
        const ImGuiContext* g = igGetCurrentContext();
        for (int i = f->items - 1; i >= 0; i--) {
            const UiItem* it = &f->item[i];
            if (it->viewport != p.viewport || !inside(it->rect, p)) continue;
            if (it->protected || (it->id == g->HoveredId && reserved_label(it->label))) {
                stop_input(u, it->protected ? k_protected : k_refused);
                return false;
            }
            if (it->id == g->HoveredId && it->disabled) {
                stop_input(u, "That item is disabled.");
                return false;
            }
        }
    }
    return true;
}

static void begin_input(UiCall* u) {
    if (!u->input_owned) {
        u->dialogs = g_platform_synthetic_dialogs;
        u->old_synthetic = g_platform_synthetic_input;
        u->input_owned = true;
        g_platform_synthetic_input = true;
    }
    stamp_input();
}

static void step_mouse(UiCall* u, const UiFrame* f, UiStep* s) {
    int up = s->op == DRAG ? MCP_UI_DRAG_STEPS + 2 : 2;
    UiPoint p = s->from;
    if (s->op == DRAG && u->phase > 1) {
        float t = (float)(u->phase - 1) / MCP_UI_DRAG_STEPS;
        if (t >= 1) p = s->to;
        else {
            p.x += (s->to.x - p.x) * t;
            p.y += (s->to.y - p.y) * t;
            const ImGuiViewport* source = igFindViewportByID(p.viewport);
            if (source && (p.x < source->Pos.x || p.y < source->Pos.y ||
                           p.x >= source->Pos.x + source->Size.x || p.y >= source->Pos.y + source->Size.y))
                p.viewport = s->to.viewport;
        }
    }
    if (!allow_mouse(u, f, p, u->phase > 0 || s->op == WHEEL)) return;
    if (!u->phase && s->op == DRAG && !allow_mouse(u, f, s->to, false)) return;
    begin_input(u);
    mouse_to(p);
    if (s->op == WHEEL && u->phase == 1) {
        ImGuiIO_AddMouseWheelEvent(igGetIO_Nil(), s->dx, s->dy);
        u->phase = up;
    } else if (s->op != WHEEL && u->phase == 1) {
        modifier_events(s->mods, true);
        u->held_mods = s->mods;
        ImGuiIO_AddMouseButtonEvent(igGetIO_Nil(), s->button, true);
        u->held_button = s->button;
    } else if (u->phase == up) {
        release_input(u, false);
    }
    if (++u->phase > up) u->step++, u->phase = 0;
}

enum { FOCUS_WINDOW, CLOSE_WINDOW, DOCK_WINDOW };

static void step_window(UiCall* u, const UiStep* s) {
    ImGuiWindow* w = igFindWindowByID(s->window);
    if (!w || !is_window(w)) {
        u->error = "The window closed before the action.";
        return;
    }
    if (protected_window(w)) {
        u->error = k_protected;
        return;
    }
    begin_input(u);
    if (s->button == FOCUS_WINDOW) {
        igFocusWindow(w, ImGuiFocusRequestFlags_UnlessBelowModal);
    } else if (s->button == CLOSE_WINDOW) {
        if (w->DockIsActive) w->DockTabWantClose = true;
        else if (w->ViewportOwned && w->ViewportId != igGetMainViewport()->ID)
            igFindViewportByID(w->ViewportId)->PlatformRequestClose = true;
        else {
            // The same close request as the title-bar button. Begin() applies it after the fade.
            if (w->FadeOutStart <= 0.0) w->FadeOutStart = igGetTime();
        }
    } else {
        bool doc = w->WindowClass.ClassId && w->WindowClass.ClassId == edhost_class_id();
        ImGuiDockNode* node = igDockBuilderGetNode(doc ? edhost_dockspace() : dock_space_id());
        ImGuiWindow* fallback = igFindWindowByName(dock_panel_id(DP_OUTLINER));
        if (!doc && fallback && fallback->DockNode) node = fallback->DockNode;
        if (node && protected_window(node->VisibleWindow)) {
            u->error = k_protected;
            return;
        }
        if (!node) {
            u->error = "No editor dock is available. Open a project first.";
            return;
        }
        igDockContextQueueDock(igGetCurrentContext(), node->HostWindow, node, w, ImGuiDir_None, 0.0f, false);
    }
    u->step++;
}

void mcp_uictl_input(Editor* ed) {
    UiCall* u = g_call;
    if (!u || u->error || u->step == u->count) return;
    if (mcp_call_abandoned(u->request)) {
        stop_input(u, "The client stopped waiting.");
        return;
    }
    const UiFrame* f = ui_frame(igGetFrameCount());
    ImGuiContext* g = igGetCurrentContext();
    UiStep* s = &u->steps[u->step];
    if (ed->playing && editor_pie_clients()) {
        stop_input(u, "Stop Play in the separate window before using editor input.");
        return;
    }
    if (s->op == CLICK || s->op == DRAG || s->op == WHEEL) {
        step_mouse(u, f, s);
        return;
    }
    if (s->op == WINDOW) {
        step_window(u, s);
        return;
    }
    if (protected_focus(g)) {
        stop_input(u, k_protected);
        return;
    }
    if (s->op == KEY && !u->phase && (s->key == ImGuiKey_Enter || s->key == ImGuiKey_Space || s->key == ImGuiKey_KeypadEnter)) {
        for (int i = 0; i < f->items; i++) {
            if (f->item[i].id == g->NavId && reserved_label(f->item[i].label)) {
                stop_input(u, k_refused);
                return;
            }
        }
    }
    begin_input(u);
    if (s->op == TEXT) {
        ImGuiIO_AddInputCharactersUTF8(igGetIO_Nil(), s->text);
        u->step++;
    } else if (!u->phase) {
        u->nav_check = true;
        u->held_focus = g->NavWindow ? g->NavWindow->ID : 0;
        modifier_events(s->mods, true);
        u->held_mods = s->mods;
        key_event(s->key, true);
        u->held_key = s->key;
        u->phase = 1;
    } else {
        release_input(u, false);
        u->step++, u->phase = 0;
    }
}

static int modifier(const char* name) {
    if (!_stricmp(name, "ctrl") || !_stricmp(name, "control")) return ImGuiMod_Ctrl;
    if (!_stricmp(name, "shift")) return ImGuiMod_Shift;
    if (!_stricmp(name, "alt")) return ImGuiMod_Alt;
    if (!_stricmp(name, "super") || !_stricmp(name, "cmd") || !_stricmp(name, "win")) return ImGuiMod_Super;
    return 0;
}

static bool chord(const char* in, UiStep* s) {
    char name[96];
    if (!*in || strlen(in) >= sizeof name) return false;
    snprintf(name, sizeof name, "%s", in);
    char* part = name;
    char* plus;
    while ((plus = strchr(part, '+')) != NULL) {
        *plus = 0;
        int mod = modifier(part);
        if (!mod) return false;
        s->mods |= mod;
        part = plus + 1;
    }
    if (!_stricmp(part, "esc")) part = "Escape";
    if (!_stricmp(part, "return")) part = "Enter";
    for (ImGuiKey key = ImGuiKey_NamedKey_BEGIN; key < ImGuiKey_GamepadStart; key++) {
        if (_stricmp(part, igGetKeyName(key))) continue;
        if (key == ImGuiKey_F4 && (s->mods & ImGuiMod_Alt)) return false;
        s->op = KEY, s->key = key;
        return true;
    }
    return false;
}

static bool click_point(McpCall* c, UiStep* s, const UiFrame* f, const JsonValue* v, bool popup) {
    s->op = CLICK;
    return get_point(c, f, v, popup, &s->from);
}

static bool prepare_gesture(McpCall* c, UiCall* u, const UiFrame* f) {
    const JsonValue* a = c->args;
    UiStep* s = u->steps;
    const char* tool = c->name;
    const JsonValue* label = json_get(a, "label");
    const JsonValue* at = json_get(a, "at");
    const char* button = json_get_str(a, "button", "left");
    s->button = !strcmp(button, "right") ? 1 : !strcmp(button, "middle") ? 2 : 0;
    u->count = 1;
    if (!strcmp(tool, "ui_click") || !strcmp(tool, "ui_scroll")) {
        if (!!label == !!at) {
            mcp_fail(c, "Pass one of label or at.");
            return false;
        }
        if (!click_point(c, s, f, label ? label : at, false)) return false;
        if (!strcmp(tool, "ui_scroll")) {
            double dx = json_get_num(a, "dx", 0), dy = json_get_num(a, "dy", 0);
            if (!(fabs(dx) <= 100 && fabs(dy) <= 100)) {
                mcp_fail(c, "Wheel offsets must be between -100 and 100.");
                return false;
            }
            s->op = WHEEL;
            s->dx = (float)dx, s->dy = (float)dy;
        } else {
            const JsonValue* mods = json_get(a, "modifiers");
            for (size_t i = 0; i < json_len(mods); i++) {
                int mod = modifier(json_str(json_at(mods, i), ""));
                if (!mod) {
                    mcp_fail(c, "Use ctrl, shift, alt or super as click modifiers.");
                    return false;
                }
                s->mods |= mod;
            }
            if (json_get_bool(a, "double", false)) s[1] = s[0], u->count = 2;
        }
    } else if (!strcmp(tool, "ui_drag")) {
        s->op = DRAG;
        if (!get_point(c, f, json_get(a, "from"), false, &s->from) ||
            !get_point(c, f, json_get(a, "to"), false, &s->to)) return false;
    } else if (!strcmp(tool, "ui_type")) {
        const char* in = json_get_str(a, "text", "");
        if (strlen(in) > 16384) {
            mcp_fail(c, "Type up to 16384 UTF-8 bytes per call.");
            return false;
        }
        u->count = 0;
        if (label && !click_point(c, &s[u->count++], f, label, false)) return false;
        if (json_get_bool(a, "clear", false)) {
            s[u->count++] = (UiStep){ .op = KEY, .key = ImGuiKey_A, .mods = ImGuiMod_Ctrl };
            s[u->count++] = (UiStep){ .op = KEY, .key = ImGuiKey_Delete };
        }
        s[u->count++] = (UiStep){ .op = TEXT, .text = in };
        if (json_get_bool(a, "enter", false)) s[u->count++] = (UiStep){ .op = KEY, .key = ImGuiKey_Enter };
    } else if (!strcmp(tool, "ui_key")) {
        const JsonValue* keys = json_get(a, "keys");
        size_t n = keys && keys->type == JSON_STRING ? 1 : json_len(keys);
        if (!n || n > MAX_STEPS) {
            mcp_fail(c, "Pass one shortcut or an array of up to %d shortcuts.", MAX_STEPS);
            return false;
        }
        u->count = (int)n;
        for (int i = 0; i < u->count; i++) {
            if (chord(json_str(keys->type == JSON_STRING ? keys : json_at(keys, i), ""), &s[i])) continue;
            mcp_fail(c, "Unsupported shortcut at index %d. Use an ImGui key name, optionally preceded by ctrl, shift, alt or super.", i);
            return false;
        }
    } else if (!strcmp(tool, "ui_menu")) {
        const JsonValue* path = json_get(a, "path");
        size_t n = json_len(path);
        if (!n || n > MAX_STEPS) {
            mcp_fail(c, "Pass a path of 1 to %d menu labels.", MAX_STEPS);
            return false;
        }
        for (size_t i = 0; i < n; i++) {
            if (json_str(json_at(path, i), "")[0]) continue;
            mcp_fail(c, "Each menu label must be a nonempty string.");
            return false;
        }
        return click_point(c, s, f, json_at(path, u->menu_depth), u->menu_depth > 0);
    } else {
        ImGuiWindow* w = find_window(u, json_get_str(a, "window", ""));
        if (!w) return false;
        if (protected_window(w)) return u->error = k_protected, false;
        const char* action = json_get_str(a, "action", "");
        s->op = WINDOW;
        s->window = w->ID;
        if (!strcmp(action, "close")) {
            if (!w->HasCloseButton) return u->error = "This window has no close button.", false;
            s->button = CLOSE_WINDOW;
        } else if (!strcmp(action, "dock_back")) {
            if (w->Flags & (ImGuiWindowFlags_NoDocking | ImGuiWindowFlags_Popup))
                return u->error = "This window does not support docking.", false;
            s->button = DOCK_WINDOW;
        } else s->button = FOCUS_WINDOW;
    }
    return true;
}

static void picture_free(UiPicture* p) {
    free(p->pixels);
    free(p->b64);
    free(p);
}

static void picture_work(AsyncTask* task, void* arg) {
    (void)task;
    UiPicture* p = arg;
    const uint32_t sw = p->width, sh = p->height, dw = p->out_width, dh = p->out_height;
    uint8_t* rgb = p->pixels;
    if (dw != sw || dh != sh) {
        rgb = malloc((size_t)dw * dh * 3);
        if (!rgb) return;
        for (uint32_t y = 0; y < dh; y++) {
            for (uint32_t x = 0; x < dw; x++) {
                uint32_t x0 = x * sw / dw, x1 = (x + 1) * sw / dw;
                uint32_t y0 = y * sh / dh, y1 = (y + 1) * sh / dh;
                uint64_t sum[3] = { 0, 0, 0 };
                for (uint32_t sy = y0; sy < y1; sy++) {
                    for (uint32_t sx = x0; sx < x1; sx++) {
                        const uint8_t* src = &p->pixels[((size_t)sy * sw + sx) * 3];
                        for (int k = 0; k < 3; k++) sum[k] += src[k];
                    }
                }
                uint32_t n = (x1 - x0) * (y1 - y0);
                for (int k = 0; k < 3; k++) rgb[((size_t)y * dw + x) * 3 + k] = (uint8_t)(sum[k] / n);
            }
        }
    }
    size_t n;
    uint8_t* png = vkctx_png_rgb(rgb, dw, dh, &n);
    if (rgb != p->pixels) free(rgb);
    if (png) p->b64 = mcp_base64(png, n);
    free(png);
}

static void picture_done(AsyncTask* task, void* arg, bool ok) {
    (void)task;
    UiPicture* p = arg;
    free(p->pixels);
    p->pixels = NULL;
    p->done = true;
    if (!ok || p->detached) {
        free(p->b64);
        p->b64 = NULL;
    }
    if (p->detached) picture_free(p);
}

static void ui_call_free(void* arg) {
    UiCall* u = arg;
    if (g_call == u) {
        if (igGetCurrentContext()) release_input(u, true);
        if (u->input_owned) g_platform_synthetic_input = u->old_synthetic;
        g_mcp_item_hook = NULL;
        GREHighlight &= ~RE_HL_MCP;
        g_call = NULL;
    }
    if (u->picture) {
        if (u->picture->done) picture_free(u->picture);
        else u->picture->detached = true;
    }
    free(u);
}

static void ui_reset(void) {
    if (g_call) stop_input(g_call, "The editor changed projects or stopped the MCP server during this call.");
}

static bool screenshot(McpCall* c, Editor* ed, UiCall* u) {
    VkCtx* vk = ed->vk;
    if (!vk) {
        mcp_fail(c, "No renderer.");
        return true;
    }
    if (c->stage == 1) {
        int width, height;
        glfwGetFramebufferSize(ed->window, &width, &height);
        if (width < 1 || height < 1 || vk->offscreen) {
            mcp_fail(c, "The editor window is unavailable. Restore it and try again.");
            return true;
        }
        float r[] = { 0, 0, (float)width, (float)height };
        vkctx_request_grab(vk, r);
        const ImGuiViewport* vp = igGetMainViewport();
        u->shot_pos = vp->Pos;
        u->shot_scale = frame_scale();
        u->prepared_frame = igGetFrameCount();
        c->stage = 2;
        return false;
    }
    if (c->stage == 2) {
        if (!vk->grab_ready) {
            if (++c->frames < 120) return false;
            mcp_fail(c, "The renderer did not return a picture. Restore the editor window and try again.");
            return true;
        }
        vk->grab_ready = false;
        uint32_t sw = vk->grab_w, sh = vk->grab_h;
        int max = json_get_int(c->args, "max_width", 1600);
        if (max < 64 || max > 2560 || !sw || !sh) {
            mcp_fail(c, "Use max_width between 64 and 2560 for a visible window.");
            return true;
        }
        u->width = sw, u->height = sh;
        u->out_width = sw > (uint32_t)max ? (uint32_t)max : sw;
        u->out_height = (uint32_t)((uint64_t)sh * u->out_width / sw);
        if (!u->out_height) u->out_height = 1;

        jw_obj_begin(&c->body);
        jw_kint(&c->body, "window_width", sw);
        jw_kint(&c->body, "window_height", sh);
        jw_kint(&c->body, "width", u->out_width);
        jw_kint(&c->body, "height", u->out_height);
        float scale[] = { (float)sw / u->out_width, (float)sh / u->out_height };
        jw_kfloats(&c->body, "scale", scale, 2);
        jw_key(&c->body, "detached_windows");
        write_windows(&c->body, true);
        if (json_get_bool(c->args, "items", false)) {
            const UiFrame* f = ui_frame(u->prepared_frame);
            const char* filter = json_get_str(c->args, "window", "");
            ImVec2 px = { u->shot_scale.x / scale[0], u->shot_scale.y / scale[1] };
            jw_key(&c->body, "items");
            jw_arr_begin(&c->body);
            for (int i = 0; i < f->items; i++) {
                const UiItem* it = &f->item[i];
                if (it->viewport == igGetMainViewport()->ID && window_matches(it->window, filter))
                    write_item(&c->body, it, u->shot_pos, px, -1);
            }
            jw_arr_end(&c->body);
        }
        jw_obj_end(&c->body);

        UiPicture* p = calloc(1, sizeof *p);
        if (!p || !(p->pixels = malloc((size_t)sw * sh * 3))) {
            free(p);
            mcp_fail(c, "Could not allocate the screenshot.");
            return true;
        }
        memcpy(p->pixels, vk->grab_px, (size_t)sw * sh * 3);
        p->width = sw, p->height = sh, p->out_width = u->out_width, p->out_height = u->out_height;
        u->picture = p;
        c->stage = 3;
        async_run("MCP screenshot", picture_work, picture_done, p, ASYNC_HIDDEN);
    }
    if (!u->picture->done) return false;
    if (!u->picture->b64) mcp_fail(c, "Could not encode the screenshot.");
    else c->image_b64 = u->picture->b64, u->picture->b64 = NULL;
    return true;
}

static bool run_ui(McpCall* c, Editor* ed, double now) {
    (void)now;
    UiCall* u = c->mod_state;
    if (!u) {
        u = calloc(1, sizeof *u);
        if (!u) {
            mcp_fail(c, "Could not allocate the UI call.");
            return true;
        }
        c->mod_state = g_call = u;
        u->request = c;
        c->mod_free = ui_call_free;
        c->stage = 1;
        u->held_button = -1;
        u->start_frame = igGetFrameCount();
        g_mcp_item_hook = capture_item;
        GREHighlight |= RE_HL_MCP;
        return false;
    }
    if (mcp_call_abandoned(c) && (!u->picture || u->picture->done)) return true;
    if (u->error) {
        mcp_fail(c, "%s", u->error);
        return true;
    }
    int frame = igGetFrameCount();
    if (frame == u->start_frame) return false;
    const UiFrame* f = ui_frame(frame);
    if (!strcmp(c->name, "ui_screenshot")) return screenshot(c, ed, u);
    if (!strcmp(c->name, "ui_find")) {
        int ids[MAX_MATCHES];
        int limit = json_get_int(c->args, "limit", 20);
        limit = limit < 1 ? 1 : limit > MAX_MATCHES ? MAX_MATCHES : limit;
        int count = matches(f, json_get_str(c->args, "label", ""), json_get_str(c->args, "window", ""), false, ids, limit);
        write_matches(c, f, ids, count, limit, false);
        return true;
    }
    if (!strcmp(c->name, "ui_windows")) {
        jw_obj_begin(&c->body);
        jw_key(&c->body, "windows");
        write_windows(&c->body, false);
        jw_obj_end(&c->body);
        return true;
    }
    check_navigation(u);
    if (u->input_owned && u->dialogs != g_platform_synthetic_dialogs)
        stop_input(u, "The native file dialog was cancelled. Use project, level or asset_import with a path.");
    if (u->error) {
        mcp_fail(c, "%s", u->error);
        return true;
    }
    if (u->step < u->count) return false;
    if (u->count && ++u->settled <= MCP_UI_SETTLE_FRAMES) return false;
    if (u->count && (!strcmp(c->name, "ui_menu") ? ++u->menu_depth >= (int)json_len(json_get(c->args, "path")) : true)) {
        gesture_result(c, u, f);
        return true;
    }

    if (!u->count) snapshot_windows(u);
    u->count = u->step = u->phase = u->settled = 0;
    memset(u->steps, 0, sizeof u->steps);
    if (prepare_gesture(c, u, f)) return false;
    if (u->error) mcp_fail(c, "%s", u->error);
    return true;
}

#define SCHEMA(props) "{\"type\":\"object\",\"properties\":{" props "}}"
#define REQUIRED(props, keys) "{\"type\":\"object\",\"properties\":{" props "},\"required\":[" keys "]}"
#define STR(k) "\"" k "\":{\"type\":\"string\"}"
#define INT(k) "\"" k "\":{\"type\":\"integer\"}"
#define NUM(k) "\"" k "\":{\"type\":\"number\"}"
#define BOOL(k) "\"" k "\":{\"type\":\"boolean\"}"
#define STRINGS(k) "\"" k "\":{\"type\":\"array\",\"items\":{\"type\":\"string\"}}"
#define COORD(k) "\"" k "\":{\"type\":\"array\",\"minItems\":2,\"maxItems\":2,\"items\":{\"type\":\"number\"}}"
#define UNION(k) "\"" k "\":{\"anyOf\":[{\"type\":\"string\"}," "{\"type\":\"array\"}]}"
#define BUTTON "\"button\":{\"type\":\"string\",\"enum\":[\"left\",\"right\",\"middle\"]}"
#define TARGET STR("label") "," COORD("at") "," STR("window") "," INT("index")

static const McpTool k_tools[] = {
    { "ui_screenshot", "Editor window screenshot", "Capture the full editor window as a PNG. Optional items include their rectangles in picture pixels.",
      SCHEMA(INT("max_width") "," BOOL("items") "," STR("window")), true, false, 0, run_ui,
      "[{\"items\":true,\"max_width\":1280}]", "Multiply picture coordinates by scale before using at. Detached panels are listed separately.",
      "ui_find, ui_windows, ui_click, screenshot", "Use ui_find for labels, or multiply picture coordinates by scale and call ui_click." },
    { "ui_find", "Find visible UI items", "Find visible controls by label or its translation. Narrow by window and use the returned index for duplicates.",
      REQUIRED(STR("label") "," STR("window") "," INT("limit"), "\"label\""), true, false, 0, run_ui,
      "[{\"label\":\"File\"}]", "Open the panel or menu that owns the control and search again.",
      "ui_screenshot, ui_click, ui_menu", "Pass the label, window and index to ui_click." },
    { "ui_windows", "List editor windows", "List open panels and popups with their focus, docking and protection status.",
      SCHEMA(""), true, false, 0, run_ui, "[{}]", NULL, "ui_window, ui_find, ui_screenshot", NULL },
    { "ui_click", "Click an editor control", "Click a visible label or full-size framebuffer point. Supports mouse buttons, double-click and modifiers.",
      SCHEMA(TARGET "," BUTTON "," BOOL("double") "," STRINGS("modifiers")), false, false, MCP_TOOL_UI_INPUT, run_ui,
      "[{\"label\":\"File\"},{\"at\":[320,240],\"button\":\"right\"}]", "Use one of label or at. Disabled and protected controls reject clicks.",
      "ui_find, ui_screenshot, ui_menu, ui_drag", NULL },
    { "ui_drag", "Drag in the editor", "Drag between two labels or full-size framebuffer points over several frames.",
      REQUIRED(UNION("from") "," UNION("to") "," STR("window") "," INT("index") "," BUTTON, "\"from\",\"to\""),
      false, false, MCP_TOOL_UI_INPUT, run_ui, "[{\"from\":[320,240],\"to\":[480,320]}]",
      "A drag into a protected window stops and releases the button.", "ui_screenshot, ui_find, ui_click", NULL },
    { "ui_type", "Type in an editor field", "Type UTF-8 into the focused field or click a labeled field first. Clear selects and deletes the existing text.",
      REQUIRED(STR("text") "," STR("label") "," STR("window") "," INT("index") "," BOOL("clear") "," BOOL("enter"), "\"text\""),
      false, false, MCP_TOOL_UI_INPUT, run_ui, "[{\"text\":\"New name\",\"clear\":true,\"enter\":true}]",
      "Protected fields reject text. Use a dedicated tool for paths that require a native dialog.", "ui_click, ui_key, ui_find", NULL },
    { "ui_key", "Press editor shortcuts", "Send a key chord or a sequence of chords using ImGui key names with optional ctrl, shift, alt or super.",
      REQUIRED(UNION("keys"), "\"keys\""), false, false, MCP_TOOL_UI_INPUT, run_ui,
      "[{\"keys\":\"ctrl+s\"},{\"keys\":[\"ctrl+a\",\"escape\"]}]", "Check window focus with ui_windows. Protected focus rejects keyboard input.",
      "ui_type, ui_windows, ui_window", NULL },
    { "ui_scroll", "Scroll in the editor", "Scroll at a visible label or full-size framebuffer point. Positive dy scrolls up.",
      REQUIRED(TARGET "," NUM("dy") "," NUM("dx"), "\"dy\""), false, false, MCP_TOOL_UI_INPUT, run_ui,
      "[{\"at\":[320,240],\"dy\":-3}]", "Use one of label or at. Scroll a clipped item into view before clicking it.",
      "ui_find, ui_click, ui_screenshot", NULL },
    { "ui_menu", "Use an editor menu", "Click each level of the menu path in order, waiting for the submenu to appear.",
      REQUIRED(STRINGS("path"), "\"path\""), false, false, MCP_TOOL_UI_INPUT, run_ui,
      "[{\"path\":[\"File\",\"Save All\"]}]", "Use labels as shown or their English names. Native dialogs require dedicated tools with a path.",
      "ui_find, ui_click, ui_screenshot, save_all", NULL },
    { "ui_window", "Manage an editor panel", "Focus, close or dock an editor panel back in the editor.",
      REQUIRED(STR("window") ",\"action\":{\"type\":\"string\",\"enum\":[\"focus\",\"close\",\"dock_back\"]}", "\"window\",\"action\""),
      false, false, MCP_TOOL_UI_INPUT, run_ui, "[{\"window\":\"Outliner\",\"action\":\"focus\"}]",
      "Use the complete name from ui_windows when an abbreviated name matches several panels.", "ui_windows, ui_screenshot", NULL },
};

static const char k_guide[] =
    "\n## Drive the editor interface\n"
    "When there is no dedicated tool, use the UI to do the same work a user would do in the editor. "
    "Start with ui_screenshot (items:true) for a picture of the whole client area, or use ui_find and ui_windows. "
    "Match labels in English or as displayed. Pass window and index to disambiguate. "
    "Multiply screenshot coordinates by its scale values before sending them to ui_click, ui_drag or ui_scroll. "
    "Use ui_menu for menu paths, ui_type for text, ui_key for shortcuts and ui_window for panels. "
    "Detached panels are listed and can be docked back. Gestures report focus, opened and closed windows, and the hovered item when available. "
    "Native dialogs cancel synthetic input. For files, pass paths to the project, level or asset tools. "
    "Only the user changes AI Connection settings, chooses full disk access and copies or replaces the token. "
    "Use the editor UI for in-app work and leave external actions such as publication and update installation to the user.\n";

const McpModule g_mcp_module_ui = { "ui", k_tools, sizeof k_tools / sizeof k_tools[0], k_guide, ui_reset };
