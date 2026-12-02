// (2026-11-26, lote 2) The editor's Mesh Paint (Shift+4) and Modeling (Shift+5) modes: their tools in the Modes panel,
// the brush and the PolyGroup selection in the viewport, their own undo while active (modeling.h, mesh_paint.h).
#pragma once
#include <stdbool.h>

struct Editor;
struct ImDrawList;

enum { TOOL_MODE_NONE = 0, TOOL_MODE_PAINT, TOOL_MODE_MODEL };
int editor_tool_mode(void);
void editor_set_tool_mode(struct Editor* ed, int mode, double now); // (the Landscape and Foliage modes off)
void tool_mode_panel(struct Editor* ed, double now);                 // the active one's tools (the Modes panel)
// The viewport (not in the Play): the mouse's ray (world), a projector of world points to the screen, the viewport
// hovered and clicked this frame. True: it takes the mouse (no gizmo, no actor picked by this click)
typedef bool (*ToolProject)(const void* view, const float p[3], float out[2]);
bool tool_mode_viewport(struct Editor* ed, struct ImDrawList* dl, const float ro[3], const float dir[3], ToolProject proj, const void* view,
                        bool hovered, bool clicked, float dt, double now);
// Ctrl+Z / Ctrl+Y while a mode is on: its own steps first (true: one was taken)
bool tool_mode_undo(struct Editor* ed, bool redo, double now);
// (the Actor menu) Merge Actors on the selection
void tool_merge_selected(struct Editor* ed, double now);
bool tool_modes_selftest(struct Editor* ed); // (the merge_actors test's second part)
