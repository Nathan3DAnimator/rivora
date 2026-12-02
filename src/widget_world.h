// Widget Component (N7, notas-dev/umg.md "Widget Component"): Unreal's Widget Component, simpler. A Static Mesh with a
// Widget (CStaticMesh.widget: a Widget Blueprint) shows that widget live on its surface (a monitor, a control panel, a
// keypad, a sign), as a Scene Capture's screen does a camera: the widget is drawn with ImGui's draw lists (the same
// drawing as on the screen, ui_draw_world) into a picture of its own (a Scene Capture slot: render_capture_image), the
// mesh's material a screen's (Examples/M_Screen, Capture = its slot + 1). On a Plane the player's Interactor's ray is its
// pointer: hover, the Interactor's key presses a Button (On Clicked on its release), a Check Box, a Slider.
//   * the budget: drawn at Rate a second (30) only while a screen shows it (the GPU's marks: scene_capture_slot_seen) or
//     the ray is on it; its CPU and GPU ms in widget_world_stats (Debug Viewer, the tests).
//   * the frame: widget_world_frame in the ImGui frame (the widgets laid out, the pointer), widget_world_render after the
//     main view (scene_capture_render calls it): the lists drawn into the pictures. A frame late, nothing allocated.
#pragma once
#include <stdbool.h>
#include <stdint.h>

#include "ecs.h"

#define WW_MAX 8

typedef struct WidgetWorldStats {
    uint32_t widgets;       // Widget Components playing
    uint32_t drawn;         // pictures drawn this frame
    uint32_t total;         // ever (the tests)
    uint32_t vertices;      // this frame's
    Entity hovered;         // the actor the ray is on (ENTITY_NONE: none)
    float hover_px[2];      // ... where on its picture
    double cpu_ms;          // this frame's (laying out, drawing the lists)
} WidgetWorldStats;

struct VkCtx;
void widget_world_frame(World* w, float dt); // in the ImGui frame, while playing
void widget_world_render(struct VkCtx* vk, void* cmd, World* w); // after the main view, in its command buffer
void widget_world_end_play(void);
bool widget_world_active(World* w); // a Widget Component is playing (the game opens its ImGui frame for it; the actors looked for)
Entity widget_world_widget(World* w, Entity actor); // the widget an actor shows (its instance: Set Text and the rest)
// The pointer from elsewhere (a test, a VR hand that is not the Interactor's): this frame's ray, held; off: the Interactor's
void widget_world_set_pointer(bool on, const float o[3], const float d[3], bool down);
const WidgetWorldStats* widget_world_stats(void);
void widget_world_shutdown(struct VkCtx* vk);
void widget_world_prewarm(struct VkCtx* vk); // (at the start, after render_init: its pipeline made on a thread)
