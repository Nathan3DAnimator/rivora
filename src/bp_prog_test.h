// (2026-11-26, lote 2) The tests of the Function Library, the hot reload and the conditional breakpoints (bp_prog_test.c)
#pragma once
#include <stdbool.h>

struct Editor;
enum { BP_PROG_NONE = 0, BP_PROG_FUNCLIB, BP_PROG_HOT_RELOAD, BP_PROG_BREAK_COND };
bool bp_prog_test_setup(struct Editor* ed, int mode);
void bp_prog_test_frame(struct Editor* ed); // (every frame, also while paused at a breakpoint)
bool bp_prog_test_check(struct Editor* ed);
