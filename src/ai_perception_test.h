// (Q24.4) --perception-test [N]: the AI perception played (ai_perception_test.c)
#pragma once
#include <stdbool.h>

struct Editor;
bool ai_perception_test_setup(struct Editor* ed, int n);
void ai_perception_test_tick(struct Editor* ed, float dt);
bool ai_perception_test_check(struct Editor* ed);
