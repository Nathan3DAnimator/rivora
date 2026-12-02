// (2026-11-26) --spawn-hitch-test (spawn_hitch_test.c): a mesh new to the renderer spawned in the middle of the Play,
// its worst frame against the median (4 ms over at most): the meshes' reload while playing doesn't wait for the GPU
#pragma once
#include <stdbool.h>

struct Editor;
bool spawn_hitch_test_setup(struct Editor* ed);
bool spawn_hitch_test_check(struct Editor* ed);
int spawn_hitch_hash_selftest(void); // (R1) --gi-hash-test: gi_mesh_hash on the CPU (0: ok)
// (2026-11-26) --spawn-churn-test: 200 actors made and removed, every 20th with a new mesh; the TLAS checked at the end
bool spawn_churn_test_setup(struct Editor* ed);
bool spawn_churn_test_check(struct Editor* ed);
// (2026-11-27, R1) --rt-fallback-test: meshes with a 25 % Fallback in a mirror, the same picture before and after a
// reload, only the new mesh's BLAS built. prepare: before render_init (the meshes there at the start)
bool rt_fallback_test_prepare(void);
bool rt_fallback_test_setup(struct Editor* ed);
bool rt_fallback_test_check(struct Editor* ed);
