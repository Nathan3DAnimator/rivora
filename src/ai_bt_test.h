// (Q24.8) --bt-test: the Behavior Tree's Simple Parallel, Run Behavior, Blueprint tasks / decorators, AI MoveTo's result
#pragma once
#include <stdbool.h>

struct Editor;
bool ai_bt_test_setup(struct Editor* ed);
void ai_bt_test_tick(struct Editor* ed, float dt);
bool ai_bt_test_check(struct Editor* ed);
