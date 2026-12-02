// (2026-11-26, Q24.2) --eqs-test (eqs_test.c): cover, flight and the EQS's cost
#pragma once
#include <stdbool.h>

struct Editor;
bool eqs_test_setup(struct Editor* ed);
bool eqs_test_check(struct Editor* ed);
