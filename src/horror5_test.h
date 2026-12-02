// (2026-11-26, lotes 5-6 terror) --horror5-test <survival|saveroom|arcade|coop|weakspots> (horror5_test.c): the terror
// plugins T18, T19, T23, T26, T27 (plugins/Horror*, enabled by REALENGINE_PLUGINS_ENABLE)
#pragma once
#include <stdbool.h>

struct Editor;
bool horror5_test_setup(struct Editor* ed, const char* mode);
bool horror5_test_check(struct Editor* ed);
