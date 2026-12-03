// (2026-12-02, LINK Rivora <-> Tlender, stage R5) INTERNAL to the editor: what tlink_ui.c offers editor.c / main.c /
// project_ui.c and the window's test (tlink_ui_test.c), beyond tlink.h's tlink_ui_draw / tlink_ui_show_flag /
// tlink_toolbar_button / tlink_write_prefs / tlink_read_pref. Main thread only. No GPU.
#pragma once
#include <stdbool.h>
#include <stdint.h>
#include "tlink.h"

struct Editor;

// The dev's choices (the window's gear and Edit > Editor Preferences > Tlender Link): drawn into the current window
void tlink_ui_settings_page(struct Editor* ed);
// A project being opened or the editor closing: the link ends (BYE, threads joined) before the Content it writes goes
void tlink_ui_close(void);
// The Connect button: the link made for the open project (once) and listening. False: no project, or the port is taken
bool tlink_ui_connect(struct Editor* ed);

// --- What the window does, callable by its test ---
void tlink_ui_test_override(const char* pairs_disk, int port); // (before the first connect; port 0: any free one)
void tlink_ui_select_row(uint32_t row, bool on);               // a row of the current tlink_view()
void tlink_ui_request_selected(int dir);                       // TLINK_DIR_*
void tlink_ui_open_conflict(uint32_t row);                     // the "resolve conflict" popup of that row
void tlink_ui_resolve_open(TlinkResolve choice);               // its answer (the popup closes)
void tlink_ui_open_settings(bool open);

// --- The window's test (tlink_ui_test.c; --tlink-ui-test <folder of the pictures>, ctest tlink_ui) ---
void tlink_ui_test_start(const char* out_dir);
bool tlink_ui_test_running(void);
bool tlink_ui_test_frame(struct Editor* ed, bool* ok); // each frame after editor_frame; true: finished
