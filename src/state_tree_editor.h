// (2026-11-26, Q24.1) The State Tree editor (state_tree_editor.c, the editor only)
#pragma once
#include <stdbool.h>
#include <stddef.h>

struct Editor;
void state_tree_editor_open(const char* vpath);           // a .rstatetree ("/Content/...")
void state_tree_editor_draw(struct Editor* ed);
bool state_tree_editor_add_menu(const char* folder_vpath); // Content Browser > Add > Artificial Intelligence > State Tree
