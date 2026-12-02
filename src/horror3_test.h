// (2026-11-26, lote 3 terror) --horror3-test <shapeshift|shifter|servo|puzzle|chase> (horror3_test.c): N9 and the terror
// plugins T7, T14, T11, T13 (plugins/Horror*, enabled by REALENGINE_PLUGINS_ENABLE)
#pragma once
#include <stdbool.h>

struct Editor;
bool horror3_test_setup(struct Editor* ed, const char* mode);
bool horror3_test_check(struct Editor* ed);
