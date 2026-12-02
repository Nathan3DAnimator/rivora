// (2026-11-26, Q24.7) Unreal's Visual Logger for the AI (ai_vlog.c, notas-dev/ia.md "Visual Logger"): while recording,
// what each agent sees, thinks and decides goes into one ring of entries (a text, an arrow, a sphere, a path's legs),
// each with its frame, time, owner and category; nothing is kept and nothing is spent while it isn't recording. The
// Visual Logger window (Window > Visual Logger) scrolls the frames on a timeline, lists the entries and draws the
// frame's shapes in the viewport; a log is saved and opened again (.rvlog: versioned, little-endian).
#pragma once
#include <stdbool.h>
#include <stdint.h>
#include <stdio.h>

#include "ecs.h"

enum { VLOG_TEXT = 0, VLOG_ARROW, VLOG_SPHERE, VLOG_SEGMENT };
enum { VLOG_CAT_BT = 0, VLOG_CAT_BRAIN, VLOG_CAT_PERCEPTION, VLOG_CAT_MOVE, VLOG_CAT_COUNT };
#define VLOG_TEXT_LEN 72
#define VLOG_CAP 65536u // the ring: the oldest go first

typedef struct VlogEntry {
    double time;              // the play's s
    uint32_t frame;
    Entity owner;
    uint8_t kind, cat;        // VLOG_, VLOG_CAT_
    uint16_t pad;
    uint32_t color;           // ABGR (ImGui's)
    float a[3], b[3], r;      // arrow / segment: a -> b; sphere: a, r
    char text[VLOG_TEXT_LEN];
} VlogEntry;

extern bool g_vlog_on; // (read inline: the callers test it before building a text)
void vlog_set_recording(bool on);
static inline bool vlog_recording(void) { return g_vlog_on; }
void vlog_clear(void);
void vlog_frame(double time);  // a new frame (ai_update calls it each frame while recording)

void vlog_text(Entity owner, int cat, uint32_t color, const char* fmt, ...);
void vlog_arrow(Entity owner, int cat, const float a[3], const float b[3], uint32_t color, const char* label);
void vlog_sphere(Entity owner, int cat, const float c[3], float r, uint32_t color, const char* label);
void vlog_path(Entity owner, int cat, const float (*pts)[3], uint32_t n, uint32_t color); // its legs (16 at most)

// the log being shown: the recording, or one opened from a file
uint32_t vlog_count(void);
const VlogEntry* vlog_at(uint32_t i);        // 0: the oldest
uint32_t vlog_frames(uint32_t* first, uint32_t* last); // the frames it holds (count)
const char* vlog_owner_name(Entity owner);   // as saved (an opened log keeps the names), else the actor's now
double vlog_cost_ms(void);                   // the time spent logging since the recording started

bool vlog_save(const char* path, struct World* w); // .rvlog
bool vlog_load(const char* path);                 // shown instead of the recording until the next clear / record

// the window
void vlog_window_open(bool open);
bool vlog_window_is_open(void);
void vlog_window_draw(struct World* w);
// the frame the window shows (its shapes drawn in the viewport): -1 none
int64_t vlog_shown_frame(Entity* only_owner);
int vlog_selftest(void); // --vlog-selftest: the ring, the save and the load (failures)
