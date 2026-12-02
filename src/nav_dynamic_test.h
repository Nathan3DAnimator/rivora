// (2026-11-26, Q24.5) --nav-dynamic-test (nav_dynamic_test.c): the NavMesh that changes while playing
#pragma once
#include <stdbool.h>

struct Editor;
bool nav_dynamic_test_setup(struct Editor* ed);
bool nav_dynamic_test_check(struct Editor* ed);
