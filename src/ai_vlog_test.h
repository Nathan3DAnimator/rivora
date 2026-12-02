// (Q24.7) --vlog-test: the AI's Visual Logger and Gameplay Debugger played (ai_vlog_test.c)
#pragma once
#include <stdbool.h>

struct Editor;
bool ai_vlog_test_setup(struct Editor* ed);
void ai_vlog_test_tick(struct Editor* ed, float dt);
bool ai_vlog_test_check(struct Editor* ed);
