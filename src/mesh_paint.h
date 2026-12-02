// (2026-11-26, lote 2) Mesh Paint (Shift+4, Unreal's Mesh Paint mode): a Static Mesh's vertex colors painted with a brush
// (radius, strength, falloff; the RGBA channels; erase; fill) on the mesh asset itself (RMESH_COLORS, every section),
// and Texture Blend: one channel painted as the weight a material's Color Attribute node mixes two textures by. Each stroke
// is undone (Ctrl+Z) and saved into the .rmesh as it ends; the GPU's copy of the colors is written while painting
// (render_mesh_colors_write: only the vertices a dab changed). notas-dev/modelagem.md "Mesh Paint".
#pragma once
#include <stdbool.h>
#include <stdint.h>

enum { PAINT_COLOR = 0, PAINT_BLEND, PAINT_MODE_COUNT };

typedef struct PaintBrush {
    float radius;    // cm, in the world
    float strength;  // 0..1: how much of the color one dab lays (at the middle)
    float falloff;   // 0..1: the share of the radius where it fades to nothing
    uint8_t color[4]; // sRGB bytes (PAINT_COLOR)
    uint32_t channels; // bits 0-3: R G B A painted (PAINT_COLOR)
    int mode;          // PAINT_
    int blend_channel; // PAINT_BLEND: 0-3 (the texture weight)
    bool erase;        // back to white (PAINT_COLOR) or to 0 (PAINT_BLEND)
} PaintBrush;

// The mesh to paint: its file (path on disk) and its renderer ids (one per section; section 0 first). False: unreadable.
// *added_colors: the file had none (written all white now: the renderer must read the meshes again before it shows them)
bool mesh_paint_begin(const char* path, const uint32_t* section_ids, uint32_t nsections, bool* added_colors);
void mesh_paint_close(void); // (saved first when a stroke changed it)
bool mesh_paint_active(const char* path); // the one open (path NULL: any)
uint32_t mesh_paint_vertices(void);
// A dab at hit (world, cm) with the mesh's object -> world rows; dt: the frame's seconds (a dab lays strength per 1/30 s).
// Returns the vertices it changed. The stroke's first dab keeps the colors for its undo
uint32_t mesh_paint_dab(const float rows[3][4], const float hit[3], const PaintBrush* b, float dt);
bool mesh_paint_stroke_end(void); // (saved; the undo step kept): false when nothing changed
bool mesh_paint_fill(const PaintBrush* b); // every vertex (one undo step, saved)
bool mesh_paint_undo(void);
bool mesh_paint_redo(void);
bool mesh_paint_save(void);
void mesh_paint_sync_gpu(void); // (every section's colors to the GPU: once the renderer has room for them)
// The surface under a ray (world): its distance (false: missed)
bool mesh_paint_trace(const float rows[3][4], const float ro[3], const float rd[3], float* t);
uint32_t mesh_paint_color(uint32_t section, uint32_t vertex); // RGBA8 (R in the low byte)
const float* mesh_paint_position(uint32_t section, uint32_t vertex);
double mesh_paint_last_ms(void); // the last dab's CPU time
// --mesh-paint-test <scratch> (the suite's mesh_paint, no GPU): prints, true: passed
bool mesh_paint_selftest(const char* scratch);
