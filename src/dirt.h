// (N15, lote 5 fazenda; notas-dev/veiculos.md "Sujeira e lama") Dirt and mud on actors, as the rain's wetness by actor:
// each followed actor's two levels (0 clean .. 1 caked: dust, mud), its parts and components with it, a table of two bytes
// a slot per frame in flight that the main pass reads in its RE_EXT variants only (mesh.frag dirt_shade, behind RE_SOIL:
// a scene with no dirty actor pays nothing). Mud sits low and in splashes, dust all over and in the creases; both by the
// world's position, so it stays put as the actor moves. What makes it dirty and what washes it is the plugins' (Farm:
// Mud & Dirt): the engine keeps the levels and draws them.
#pragma once
#include <stdbool.h>
#include <stdint.h>

#include "ecs.h"

struct VkCtx;
struct GpuFrame;
// (N23) three layers and the tires' clog, each 0..1: dust (dry, all over, more facing up and in the cavities: wear.h),
// splash (wet mud thrown by the wheels: under splash_height_cm above the actor's ground, dark, glossy), caked (the
// splash dried: lighter, matte, cracked at Epico, same low band), clog (the WEAR_TIRE materials' grooves filled).
// splash_height_cm: the wheels' reach (25 .. 375 in steps of 25; 0: 120, N15's band)
typedef struct DirtLevels { float dust, splash, caked, clog, splash_height_cm; } DirtLevels;
// The GPU's word per entity (dirt_buf: a uint32 an entity since N23, was a uint16): bits 0-7 dust, 8-15 splash, 16-23
// caked, 24-27 clog (/15), 28-31 splash height (/25 cm; 0: 120 cm). 0: none this frame (mesh.frag returns at once)
static inline uint32_t dirt_pack(const DirtLevels* l) {
#define DIRT_Q_(v, m) ((uint32_t)((v) <= 0.0f ? 0.0f : (v) >= 1.0f ? (float)(m) : (v) * (float)(m) + 0.5f))
    uint32_t h = l->splash_height_cm <= 0.0f ? 0u : (uint32_t)(l->splash_height_cm / 25.0f + 0.5f);
    if (h > 15u) h = 15u;
    if (l->splash_height_cm > 0.0f && h == 0u) h = 1u;
    uint32_t w = DIRT_Q_(l->dust, 255) | DIRT_Q_(l->splash, 255) << 8 | DIRT_Q_(l->caked, 255) << 16 | DIRT_Q_(l->clog, 15) << 24;
#undef DIRT_Q_
    return w ? w | h << 28 : 0u; // (the height alone dirties nothing)
}
void dirt_set_levels(Entity e, const DirtLevels* l); // (all four 0: forgotten). Main thread (the plugins' tick, Blueprints)
bool dirt_get_levels(Entity e, DirtLevels* l);       // (false: clean, not followed; *l zeroed)
// N15's two levels (kept: the Farm plugin, the Blueprint nodes, saved scripts): dirt is the dust, mud the wet splash; the
// caked, the clog and the height kept as they were
void dirt_set(Entity e, float dirt, float mud);  // (both 0 with no caked nor clog: forgotten)
bool dirt_get(Entity e, float* dirt, float* mud);  // (false: clean, not followed)
// The clog's next value (pure, any thread; the visual only: the traction stays as it is until after the release). It
// fills with the drive wheels' slip on wet soil (VehicleState.drive_slip, the Ground Field's wetness 0..1) and is thrown
// off by the wheel's speed on firm ground; dt in s. The vehicle code or the Farm plugin calls it and sets the level
float dirt_clog_next(float clog, float slip, float soil_wet, float speed_ms, float dt);
// splash -> caked over time (pure): the wet mud drying (dry_s: seconds to half dry, by the weather; the plugins call it)
void dirt_dry_step(DirtLevels* l, float dt, float dry_s);
uint32_t dirt_count(void);
void dirt_clear(void);                             // (the Play's end)
// this frame's table (render.c, once a frame): the followed and what they own; the meshes they draw with (their runs into
// RE_EXT) into meshes up to cap: their count. Ownership: dirt.c's host-visible buffer per frame in flight (slot), made at
// its first use at the world's capacity (a uint32 an entity: twice N15's), grown only outside the frame (never malloc in
// dirt_fill_frame), destroyed by dirt_shutdown after the GPU idles; slot's buffer is rewritten only after that slot's
// fence (the frame in flight that read it is done)
void dirt_fill_frame(struct VkCtx* vk, World* w, struct GpuFrame* fr, uint32_t slot);
uint32_t dirt_meshes(uint32_t* out, uint32_t cap);
void dirt_shutdown(struct VkCtx* vk);
