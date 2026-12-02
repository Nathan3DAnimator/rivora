// (2026-11-26, N3) --vehicle-soil-test (vehicle_soil_test.c): the tire on the Ground Field's soil (sinkage, slip, ruts, digging)
#pragma once
#include <stdbool.h>

struct Editor;
bool vehicle_soil_test_setup(struct Editor* ed);
bool vehicle_soil_test_check(struct Editor* ed);
