// (2026-11-26, N12) --save-scale-test (save_scale_test.c): the save at scale
#pragma once
#include <stdbool.h>

struct Editor;
bool save_scale_test_setup(struct Editor* ed);
bool save_scale_test_check(struct Editor* ed);
