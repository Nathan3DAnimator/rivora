// (2026-11-26, N2) --ground-field-test (ground_field_test.c): the soil's state, its file, Play's copy and save, its GPU cost
#pragma once
#include <stdbool.h>

struct Editor;
bool ground_field_test_setup(struct Editor* ed);
bool ground_field_test_check(struct Editor* ed);
// (2026-11-27) --ground-field-test rain (ground_field_rain_test.inc): the rain on the soil; done: the bench may end
bool ground_field_rain_test_setup(struct Editor* ed);
bool ground_field_rain_test_check(struct Editor* ed);
bool ground_field_rain_test_done(void);
