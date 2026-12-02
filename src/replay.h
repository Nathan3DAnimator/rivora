// (2026-11-26, lote 3) Replays (Unreal's Replay System, notas-dev/online.md "Replay"): the moving actors' states (the
// replication's compact form: position, turn, velocity) recorded in a versioned .rreplay while playing, and played back
// in the editor or the game: pause, speed, seek, and a free camera (the editor's own; the game's spectator).
//   .rreplay v1: "RRPL", version, the level's name, the rate; then records: ACTOR (index, name), FRAME (time, count,
//   index + state each: only the actors that moved since the last one, everyone each second), GONE (index), END.
#pragma once
#include <stdbool.h>
#include <stdint.h>

#include "ecs.h"

#define REPLAY_VERSION 1u
#define REPLAY_RATE 30.0f // frames a second recorded

// --- Recording (while playing) ---
bool replay_record_start(World* w, const char* path, const char* level_name);
void replay_record_frame(World* w, double t); // every frame (records at REPLAY_RATE)
bool replay_record_stop(void);                 // written; false: nothing recorded or not written
bool replay_recording(void);

// --- Playing ---
bool replay_open(World* w, const char* path); // the actors matched by name in w (their places kept to give back)
void replay_close(World* w);                   // their places back
bool replay_playing(void);
void replay_set_paused(bool paused);
bool replay_paused(void);
void replay_set_speed(float speed);            // 0.1 .. 8
float replay_speed(void);
void replay_seek(double t);
double replay_time(void);
double replay_length(void);
void replay_update(World* w, float dt);        // every frame: the actors where the replay has them now
void replay_set_free_camera(bool on);          // the game: the spectator's camera instead of the player's
bool replay_free_camera(void);
typedef struct ReplayInfo { uint32_t actors, matched, frames, bytes; double length, record_ms, load_ms; } ReplayInfo;
const ReplayInfo* replay_info(void);
// The path of a named replay (the Blueprint's): Saved/Replays/<name>.rreplay
void replay_path_of(const char* name, char* out, size_t cap);
// Where the replay has an actor at t (the tests): false when it doesn't have it
bool replay_state_at(uint32_t actor, double t, float pos[3], float rot[3]);

// (replay_ui.c, the editor) Tools > Replays
struct Editor;
bool* replay_ui_show_flag(void);
void replay_ui_draw(struct Editor* ed, double now);

// --net-replay-test (the suite's net_replay): actors moved by a script, recorded, played back: the same places
bool replay_selftest(World* w);
