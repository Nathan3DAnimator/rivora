// (C4, 2026-12-02) --physics-surface-test [zero] (physics_surface_test.c): the engine's moving surfaces (physics.h
// physics_set_surface_motion) with no plugin: a still box collider whose top moves, bodies on it. Checks: a body is
// carried to the end and falls off the edge (no teleport: its move in a frame <= v x max(dt, the step) x 1.5); a body
// asleep on a still surface held by friction for a second, then the surface starts: woken, carried; a held body stays; the
// riders' lists; 0 riders dropped; 400 bodies on a surface cost PhysicsStats.surface_ms <= 0.05 ms (the mean). Mode
// "zero": the surfaces' speed 0 and the test must FAIL (the proof that it measures: ctest WILL_FAIL).
#pragma once
#include <stdbool.h>

struct Editor;
bool physics_surface_test_setup(struct Editor* ed, const char* mode);
bool physics_surface_test_check(struct Editor* ed); // at the run's end (main.c): false: failed (exit 1)
