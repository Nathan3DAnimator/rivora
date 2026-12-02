// Scene Capture (N7, notas-dev/render.md "Scene Capture"): a camera renders into a picture of its own (a security
// camera, a monitor, a mirror, a minimap), shown on a screen: any mesh whose material has a parameter named "Capture"
// (the engine's Examples/M_Screen: Capture, Static). Unreal's Scene Capture 2D + Render Target, simpler:
//   * the camera (CCamera) captures with Capture Width > 0 (the height 9/16 of it) at Capture Rate a second;
//   * a screen shows the camera whose slot + 1 is its material's "Capture" (scene_capture_show sets it per actor; 0: no
//     signal, snow); "Static" (0-1) mixes snow in (a camera cut, a switch);
//   * the budget: only the captures a screen showed in the last frames (the GPU marks them as it shades them), no more
//     than Per Frame of them a frame, each at its rate; the rest wait. SCAP_ALWAYS renders one whoever looks;
//   * rendered by ray tracing after the main view (view2.comp: the same scene, lights and sky; none of the main view's
//     state), into an image in the materials' bindless set (its last 16 places). A GPU without ray queries: no signal.
#pragma once
#include <stdbool.h>
#include <stdint.h>

#include "ecs.h"

#define SCAP_MAX 16
#define SCAP_ALWAYS 1u // CCamera.capture_flags: rendered even when no screen shows it

typedef struct SceneCaptureStats {
    uint32_t cameras;          // capturing cameras (a slot each)
    uint32_t wanted;           // ... a screen showed (or ALWAYS)
    uint32_t rendered;         // this frame
    uint32_t pixels;           // this frame's
    uint32_t total;            // rendered ever (the tests)
    uint32_t per_frame;        // the budget
    double cpu_ms;             // this frame's (choosing, recording)
    uint32_t renders[SCAP_MAX]; // each slot's pictures (the tests; let go with the slot)
    uint32_t seen;             // the screens' marks read this frame (a bit a slot)
} SceneCaptureStats;

// After render_scene, in its command buffer (the frame's TLAS and data): the cameras gathered, the wanted ones within
// the budget rendered into their pictures
struct VkCtx;
void scene_capture_render(struct VkCtx* vk, void* cmd, World* w);
void scene_capture_end_play(void); // (the slots let go: the editor's level again)
// A camera's slot (0..SCAP_MAX-1; -1: it does not capture); a camera set to capture (width px, 0: off; rate a second)
int scene_capture_slot(World* w, Entity camera);
void scene_capture_set_camera(World* w, Entity camera, uint32_t width, float hz);
// A screen (an actor whose material has "Capture") shows camera (ENTITY_NONE: no signal); its snow (0-1). The camera
// captures from then if it did not (320 px, 15 a second). False: no screen material there (or not compiled yet: again later)
bool scene_capture_show(World* w, Entity screen, Entity camera);
bool scene_capture_static(World* w, Entity screen, float amount); // (negative: the screen off, dark)
void scene_capture_set_budget(uint32_t per_frame); // (0: back to 2)
const SceneCaptureStats* scene_capture_stats(void);
// (N7) A slot held by something that is not a camera (a Widget Component, widget_world.c): -1 when all are taken; let go;
// a screen showed it in the last frames (its picture worth drawing)
int scene_capture_claim(Entity owner);
void scene_capture_release(int slot);
void scene_capture_set_widget(int slot, Entity widget); // (the widget a Widget Component's slot shows)
Entity scene_capture_widget(Entity owner);             // ... by its actor (ENTITY_NONE: none)
bool scene_capture_slot_seen(int slot);
// A capturing camera watches (the AI's Observed sense, N8) while a screen shows it (seen in the last frames)
bool scene_capture_watched(Entity camera);
// (widget_world.c, ImGui's side: in the executables) its pictures drawn after the cameras', its slots let go at the end
void scene_capture_set_widget_hooks(void (*render)(struct VkCtx* vk, void* cmd, World* w), void (*end_play)(void));
