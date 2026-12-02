// (2026-11-26, Q24.1) --statetree-test (statetree_test.c): the State Tree's guard and its cost
#pragma once
#include <stdbool.h>

struct Editor;
bool statetree_test_setup(struct Editor* ed);
bool statetree_test_check(struct Editor* ed);
