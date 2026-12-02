// (2026-11-26, Q24.2) The EQS editor (eqs_editor.c, the editor only)
#pragma once
#include <stdbool.h>

void eqs_editor_open(const char* vpath);           // a .rquery ("/Content/...")
void eqs_editor_draw(void);
bool eqs_editor_add_menu(const char* folder_vpath); // Content Browser > Add > Artificial Intelligence > EQS Query
