// (2026-11-26, lote 3) The particles' events, User Parameters and scalability tests (particles_lote3_test.c)
#pragma once
#include <stdbool.h>

struct Editor;
enum { PT_NONE = 0, PT_EVENTS, PT_PARAMS, PT_SCALABILITY };
bool particle_test_setup(struct Editor* ed, int mode);
void particle_test_frame(struct Editor* ed);
bool particle_test_check(struct Editor* ed);
