// (2026-11-26, lote 4 terror) --horror4-test <sanity|grab|mask|lore|crawler|peek|lighting> (horror4_test.c): the terror
// plugins T10, T12, T16, T17, T20, T22, T25 (plugins/Horror*, enabled by REALENGINE_PLUGINS_ENABLE)
#pragma once
#include <stdbool.h>

struct Editor;
bool horror4_test_setup(struct Editor* ed, const char* mode);
bool horror4_test_check(struct Editor* ed);
