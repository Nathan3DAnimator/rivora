// (2026-11-26, lote 1 fazenda) --farm-test <mode> (farm_test.c): the farm plugins (S5 threepoint, S6 trailers, S1 fields,
// S3 tillage) and the farm scene
#pragma once
#include <stdbool.h>

struct Editor;
bool farm_test_setup(struct Editor* ed, const char* mode);
bool farm_test_check(struct Editor* ed);
bool farm_test_scene(struct Editor* ed); // --scene farm: the farm's scene for the bench (its plugins enabled by the caller)
// (N31, farm_realism_test.inc) --scene farm_realism / farm_realism_still: the realism plan's scene, built and played (its
// plugins FarmHarvester, FarmBulkCargo, FarmDust enabled by the caller; the window the caller's, undecorated); check at
// the bench's end (false: the viewport was not 2560 x 1440 or no dust), which also gives the editor's panels back
bool farm_realism_scene(struct Editor* ed, bool still);
bool farm_realism_scene_check(struct Editor* ed);
bool farm_realism_scene_ready(void); // no pipeline being made for 6 s: the bench's measure starts then
