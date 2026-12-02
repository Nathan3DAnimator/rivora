// (N27, 2026-11-26, builder-basic) Camera presets over the Cine Camera's physical lens and shutter (components.h CCamera,
// post.c: the depth of field with the iris's blades and the motion blur by the shutter's time, composite.frag RE_POST).
//   Game:      no depth of field, a short shutter (1/120 s: a light blur that keeps the action readable), 24 mm on full frame
//   Cinematic: 35 mm f/2 on Super 35, 180 degrees at 24 fps (1/48 s), 7 rounded blades, focus 5 m: the film's look
//   Drone:     a small sensor (Micro Four Thirds, 12 mm: wide), f/2.8 focused far (all sharp), 1/50 s with an ND filter
//              (the smooth blur of aerial footage)
// notas-dev/luz.md "Presets de câmera (N27)"
#pragma once
#include <stdbool.h>
#include <stdint.h>

struct CCamera;
enum { CAMP_CUSTOM = 0, CAMP_GAME, CAMP_CINEMATIC, CAMP_DRONE, CAMP_COUNT };
const char* camera_preset_name(int preset); // English (TR() it)
int camera_preset_find(const char* name);   // "Game", "Cinematic", "Drone" (any case; pt/es too); -1: none
// Sets the lens, the exposure's shutter and the flags (CINE_LENS, CINE_SHUTTER_BLUR; the exposure stays as it was) and the
// field of view from the lens. focus_cm > 0 keeps that focus (Cinematic's), else the preset's
void camera_apply_preset(struct CCamera* c, int preset, float focus_cm);
