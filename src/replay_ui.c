// (2026-11-26, lote 3) Tools > Replays (replay.h): record the Play, open a .rreplay of Saved/Replays and play it in the
// editor's level (pause, speed, the timeline; the editor's camera is free), the places given back when it closes.
#define CIMGUI_DEFINE_ENUMS_AND_STRUCTS
#include <cimgui.h>
#include <stdio.h>
#include <string.h>

#include "editor.h"
#include "i18n.h"
#include "platform_files.h"
#include "replay.h"
#include "theme.h"

static bool g_show;
static char g_name[64] = "Replay";
bool* replay_ui_show_flag(void) { return &g_show; }

static void list_entry(void* user, const ReDirEntry* e) {
    char* pick = user;
    const char* dot = strrchr(e->name, '.');
    if (e->is_dir || !dot || _stricmp(dot, ".rreplay")) return;
    char nm[64];
    snprintf(nm, sizeof nm, "%.*s", (int)(dot - e->name), e->name);
    if (igSelectable_Bool(nm, !strcmp(nm, g_name), 0, (ImVec2){ 0, 0 })) snprintf(pick, 64, "%s", nm);
}

void replay_ui_draw(Editor* ed, double now) {
    if (!ed->playing && replay_playing()) replay_update(&ed->world, igGetIO_Nil()->DeltaTime); // (played in the editor's level)
    if (!g_show) return;
    igSetNextWindowSize((ImVec2){ 460, 380 }, ImGuiCond_FirstUseEver);
    if (!igBegin(TR("Replays"), &g_show, 0)) {
        igEnd();
        return;
    }
    igSetNextItemWidth(-1);
    igInputTextWithHint("##rp_name", TR("Replay name"), g_name, sizeof g_name, 0, NULL, NULL);
    char path[300];
    replay_path_of(g_name, path, sizeof path);
    // recording: in the Play
    if (replay_recording()) {
        igTextColored(THV(TK_RED), "%s", TR("Recording..."));
        if (igButton(TR("Save Replay"), (ImVec2){ -1, 0 })) { // (its own tip: Stop Recording is the Movie Render's)
            bool ok = replay_record_stop();
            editor_status(ed, now, ok ? TR("Replay saved: %s (%u bytes).") : TR("Replay: nothing recorded."), path, replay_info()->bytes);
        }
    } else {
        igBeginDisabled(!ed->playing);
        if (igButton(TR("Record the Play"), (ImVec2){ -1, 0 })) replay_record_start(&ed->world, path, ed->level_path);
        igEndDisabled();
        if (!ed->playing) igTextDisabled("%s", TR("Recording starts in the Play (Alt+P), or with Start Recording Replay in a Blueprint."));
    }
    igSeparator();
    // playing
    if (!replay_playing()) {
        igTextDisabled("%s", TR("Saved replays (Saved/Replays):"));
        if (igBeginChild_Str("rp_list", (ImVec2){ 0, 120 }, ImGuiChildFlags_Borders, 0)) {
            char pick[64] = "";
            re_dir_walk("Saved/Replays", list_entry, pick);
            if (pick[0]) snprintf(g_name, sizeof g_name, "%s", pick);
        }
        igEndChild();
        if (igButton(TR("Play Replay"), (ImVec2){ -1, 0 })) {
            if (replay_open(&ed->world, path))
                editor_status(ed, now, TR("Replay: %u actors (%u in this level), %.1f s."), replay_info()->actors, replay_info()->matched, replay_info()->length);
            else
                editor_status(ed, now, TR("Replay: %s could not be read."), path);
        }
    } else {
        const ReplayInfo* ri = replay_info();
        igText(TR("%u actors moved (%u not in this level), %u frames"), ri->matched, ri->actors - ri->matched, ri->frames);
        float t = (float)replay_time();
        igSetNextItemWidth(-1);
        if (igSliderFloat("##rp_time", &t, 0.0f, (float)replay_length(), "%.2f s", 0)) replay_seek(t);
        if (igButton(replay_paused() ? TR("Play") : TR("Pause"), (ImVec2){ 90, 0 })) replay_set_paused(!replay_paused());
        igSameLine(0, 6);
        float sp = replay_speed();
        igSetNextItemWidth(160);
        if (igSliderFloat(TR("Speed"), &sp, 0.1f, 4.0f, "%.2fx", 0)) replay_set_speed(sp);
        igSameLine(0, 6);
        if (igButton(TR("Stop Replay"), (ImVec2){ -1, 0 })) replay_close(&ed->world);
        igTextDisabled("%s", TR("The editor's camera is free: fly around the replay (right button + WASD)."));
    }
    igEnd();
}
