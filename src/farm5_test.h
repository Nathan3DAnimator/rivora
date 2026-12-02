// (2026-11-26, lote 5 fazenda, builder-basic) --farm5-test <lights|spraying|gps|winch> (farm5_test.c): the farm plugins
// S20, S25, S26, S30 (with FarmThreePoint's tractor; enabled by REALENGINE_PLUGINS_ENABLE)
#pragma once
#include <stdbool.h>

struct Editor;
bool farm5_test_setup(struct Editor* ed, const char* mode);
bool farm5_test_check(struct Editor* ed);
