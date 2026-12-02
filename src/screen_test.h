// (2026-11-26, screen emissive, builder-basic) --screen-test (screen_test.c): a Scene Capture's screen lights the room
#pragma once
#include <stdbool.h>

struct Editor;
bool screen_test_setup(struct Editor* ed);
bool screen_test_check(struct Editor* ed);
