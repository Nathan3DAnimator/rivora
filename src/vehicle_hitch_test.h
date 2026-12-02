// (2026-11-26, N4) --vehicle-hitch-test (vehicle_hitch_test.c): a trailer on a ball, a three-point plow in loam and in
// soaked clay (draft, slip, sinkage, plowed strip, raised), the PTO's load, the cost
#pragma once
#include <stdbool.h>

struct Editor;
bool vehicle_hitch_test_setup(struct Editor* ed);
bool vehicle_hitch_test_check(struct Editor* ed);
