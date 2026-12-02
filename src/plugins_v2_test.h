// (2026-11-26, N1) --plugins-v2-test (plugins_v2_test.c): the plugin API v2
#pragma once
#include <stdbool.h>

struct Editor;
bool plugins_v2_test_setup(struct Editor* ed);
bool plugins_v2_test_check(struct Editor* ed);
bool plugins_v2_reopen_check(struct Editor* ed); // --plugins-v2-reopen-test
