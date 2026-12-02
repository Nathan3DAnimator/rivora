// (2026-11-26, lote 2 terror) --horror-test <hide|jumpscare|flashlight|scare|noise|dread|tablet> (horror2_test.c): the
// terror plugins T6, T8, T9, T15, T21, T24, T28 (plugins/Horror*, enabled by REALENGINE_PLUGINS_ENABLE)
#pragma once
#include <stdbool.h>

struct Editor;
bool horror2_test_setup(struct Editor* ed, const char* mode);
bool horror2_test_check(struct Editor* ed);
