// (2026-12-02, Contrato B3) The MCP drives the editor's interface like a user (mcp_uictl.c, module "ui" in
// g_mcp_modules; mcp_module.h): a picture of the whole window, the labeled items found by their label, clicks, drags,
// typing and shortcuts on any menu or panel. The AI never gets more access through the UI: the AI Connection window
// (and anything else that changes the MCP's access) refuses input that came from the MCP.
//
// HOW IT WORKS (no ImGui Test Engine: the project's cimgui is built without IMGUI_ENABLE_TEST_ENGINE; the patched
// ItemAdd in external/cimgui/imgui/imgui.cpp already offers every labeled item to re_imgui_highlight_item while
// GREHighlight is on — the same hook the Assistant's "Show me where" and ui_sweep.c use):
//  1. Items. While a ui_* call is pending, the RE_HL_MCP bit of GREHighlight is on and g_mcp_item_hook receives
//     every labeled item drawn (label as shown, translated, with its "##" part; rect in ImGui coordinates). Inside the
//     hook igGetCurrentWindow() is the window drawing it: its Name, RootWindow->Name, Flags, and disabled =
//     (GImGui->CurrentItemFlags & ImGuiItemFlags_Disabled) — copy ui_sweep.c's way. Two static buffers (the frame
//     being drawn, the last whole frame), MCP_UI_ITEMS_MAX each: no malloc. Bit off = zero cost (one int test).
//     GREHighlight becomes a bit mask (the implementer changes assistant_ui.c and ui_sweep.c to set/clear only their
//     bit): RE_HL_ASSISTANT 1, RE_HL_SWEEP 2, RE_HL_MCP 4. imgui_hooks.c calls g_ui_sweep_item_hook and g_mcp_item_hook.
//  2. Finding by label: the query matches (in this order) the label as shown without its "##" part, exactly; then
//     the query passed through TR() (so English works in a Portuguese / Spanish editor); then case-insensitive; then
//     contains. `window` narrows by the window's name (contains, any case). Several matches: the answer lists them
//     (label, window, rect, disabled) and the call needs `index`. A disabled item is never clicked (the answer says so).
//  3. Input: injected into ImGui's queue right before igNewFrame (mcp_uictl_input, next to ui_sweep_input in main.c):
//     ImGuiIO_AddMouseSourceEvent / AddMouseViewportEvent(main viewport) / AddMousePosEvent / AddMouseButtonEvent /
//     AddMouseWheelEvent / AddKeyEvent (+ the ImGuiMod_* keys for modifiers) / AddInputCharactersUTF8 — as
//     ui_sweep.c. A click = move (frame 1), down (frame 2), up (frame 3); a drag = down, MCP_UI_DRAG_STEPS moves, up;
//     the mouse position is re-sent each frame of a gesture (the user's real mouse between gestures wins).
//     g_platform_synthetic_input (platform.h) is true while a ui_* call runs: native dialogs answer "cancelled" and the
//     AI is told to use the tool with a path (level / project / asset_import).
//     After the gesture the call waits MCP_UI_SETTLE_FRAMES frames and answers what changed: windows and popups that
//     opened or closed, the focused window, the item under the mouse.
//  4. Coordinates the AI uses: pixels of the editor's main window as in ui_screenshot at full size (0,0 = the client
//     area's top-left). ImGui coordinates = main viewport Pos + p / FramebufferScale. ui_screenshot answers the window
//     size and the picture size (scale = window / picture) so a point read on a smaller picture can be scaled.
//
// PROTECTION (the AI can't widen its own access). Three layers, all required:
//  A. Refused before queuing. Protected rects are registered each frame by the code that draws them
//     (mcp_uictl_protect_current_window inside igBegin..igEnd, and inside every popup/combo/modal they open; when the
//     window is docked, its tab rect too). An injected mouse event (move with a button down, down, up, wheel, a drag's
//     start or end) inside any protected rect of the LAST frame is refused: the call fails with "that is the AI
//     Connection window: only the user changes it". Key and text events are refused when the focused window
//     (GImGui->NavWindow, its RootWindow) or the active item's window is protected, and the gesture stops at the first
//     refused event (Ctrl+Tab / Tab can't walk focus into it: after each injected key frame the focus is checked again).
//     What registers: mcp_ui.c's window ("###mcp_window"), its full-access confirmation modal and its empty-trash popup
//     (all in mcp_ui_draw; Editor Preferences has no MCP page).
//  B. Taint. mcp_uictl_tainted() is true from the first injected event of a call until MCP_UI_TAINT_FRAMES frames AND
//     MCP_UI_TAINT_SECONDS after the last injected event (and while any injected button is held). mcp_ui.c draws every
//     control that changes access between igBeginDisabled(mcp_uictl_tainted()) / igEndDisabled: on/off, port, full disk
//     access (and its confirm), copy setup, new token, empty trash. mcp_files_set_full_access() and
//     mcp_server_new_token() themselves refuse while tainted. The user's own click right after the AI's input waits
//     half a second: accepted cost.
//  C. No other road: no script node, cvar, console command, editor_command (mcp_editor.h), project key or editor.ini
//     write by the AI reaches those settings (mcp_files.h section 5). run_script can't inject input (no node does).
//
// REFUSED CLICKS (the label list in mcp_uictl.c, the base is ui_sweep.c's never-clicked list): quit / exit / restart,
// check / install update, publish / upload (stores, Steam, rpak), send report, Git, open URL, language. The answer says
// why and, when there is one, the tool to use instead.
//
// THREADS: main thread only (the hook runs inside ImGui's frame; mcp_uictl_input before igNewFrame; the tools inside
// mcp_server_frame). One ui_* call at a time (the server runs calls in order; a second waits in the queue).
// MEMORY: static buffers in mcp_uictl.c (items, protected rects, the gesture); McpCall.mod_state holds the call's
// gesture (malloc'd once per call, freed by mod_free). No allocation in a frame without a ui_* call.
//
// THE TOOLS (none batchable; MCP_TOOL_UI_INPUT on the ones that inject)
//   ui_screenshot {max_width=1600, items=false, window}  the whole editor window (the main framebuffer: vkctx_request_grab
//                 with the full rect, as screenshot full_window). items:true adds the labeled items (label, window, rect
//                 in the picture's pixels, disabled), optionally of one window. Windows dragged out of the editor (their own
//                 viewports) are listed (title, rect) but not in the picture; ui_window dock_back brings one in.
//   ui_find       {label, window, limit=20}  the matches (no input)
//   ui_windows    {}  open windows and popups: name, rect, focused, docked, protected
//   ui_click      {label | at:[x,y], window, index, button:"left"|"right"|"middle", double=false, modifiers:[...]}
//   ui_drag       {from: label | [x,y], to: label | [x,y], window, button="left"}
//   ui_type       {text, label (clicked first), clear=false, enter=false}  clear = Ctrl+A then Delete
//   ui_key        {keys: "ctrl+s" | ["ctrl+shift+s", "escape"]}  key names: ImGuiKey names without the prefix, any case
//   ui_scroll     {label | at:[x,y], window, dy, dx=0}
//   ui_menu       {path: ["File", "Save All"]}  clicks each level, waiting for each popup to open
//   ui_window     {window, action: "focus"|"close"|"dock_back"}
// Known limit to test first: a shortcut the editor reads with glfwGetKey (not ImGui) doesn't see injected keys; the
// implementer lists those and either moves them to ImGui's keys or ui_key answers which shortcuts are not injectable.
#pragma once
#include <stdbool.h>

struct McpModule;

#define MCP_UI_ITEMS_MAX 6144      // labeled items per frame kept (ui_sweep's IT_MAX)
#define MCP_UI_PROTECT_MAX 16      // protected rects per frame
#define MCP_UI_DRAG_STEPS 8
#define MCP_UI_SETTLE_FRAMES 3
#define MCP_UI_TAINT_FRAMES 30
#define MCP_UI_TAINT_SECONDS 0.5

// GREHighlight bits (external/cimgui/cimconfig.h declares GREHighlight; the users set and clear only their own bit)
enum { RE_HL_ASSISTANT = 1, RE_HL_SWEEP = 2, RE_HL_MCP = 4 };

// Defined in imgui_hooks.c (the small test programs link it without the MCP): NULL unless a ui_* call is pending.
extern void (*g_mcp_item_hook)(const char* label, float x0, float y0, float x1, float y1);

struct Editor;
struct GLFWwindow;

// Editor-only polling. Physical input is the fallback outside a gesture.
int mcp_uictl_glfw_key(struct GLFWwindow* window, int key);
int mcp_uictl_glfw_button(struct GLFWwindow* window, int button);

// In-app path workflows with a dedicated tool must apply its file policy.
bool mcp_uictl_require_path_tool(const char* message);

// main.c, each frame right before igNewFrame (beside ui_sweep_input): the pending gesture's events for this frame,
// each checked against layer A. Nothing to do: returns at once.
void mcp_uictl_input(struct Editor* ed);

// Layer A: the window being drawn (call between igBegin and igEnd, popups and modals included) is protected this
// frame. Its rect (and its dock tab's) is kept for the next frame's checks.
void mcp_uictl_protect_current_window(void);
void mcp_uictl_protect_rect(float x0, float y0, float x1, float y1); // ImGui coordinates

// Layer B: injected input is in flight or just ended. Main thread; cheap (two compares).
bool mcp_uictl_tainted(void);

extern const struct McpModule g_mcp_module_ui;
