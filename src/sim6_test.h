// (2026-11-26, lote 6 simulação, builder-basic) --sim6-test <logistics|tacho|traffic|forestry|soil> (sim6_test.c): the
// plugins S21, S22, S23, S24, S28 (enabled by REALENGINE_PLUGINS_ENABLE, with FarmThreePoint's tractor)
#pragma once
#include <stdbool.h>

struct Editor;
bool sim6_test_setup(struct Editor* ed, const char* mode);
bool sim6_test_check(struct Editor* ed);
