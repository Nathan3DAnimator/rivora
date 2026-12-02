// (2026-11-26, lote 1 terror) --night-test <mode> (night_test.c): Scene Capture (N7: capture), the Widget Component (N7:
// widget), the terror plugins (T1-T5) and the night_shift scene
#pragma once
#include <stdbool.h>

struct Editor;
bool night_test_setup(struct Editor* ed, const char* mode);
bool night_test_check(struct Editor* ed);
bool night_test_scene(struct Editor* ed); // --scene night_shift: the office for the bench (the Horror plugins enabled by the caller)
bool night_test_scene(struct Editor* ed); // --scene night_shift: the office for the bench (the Horror plugins enabled by the caller)
