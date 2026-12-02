// (N23) --wear-test's scene part (wear_test.c; wear_selftest, wear.h, is the part without frames): "machine_wear", run in
// the editor after wear_selftest passed. setup builds it and hooks the editor's test step; check runs at the bench's end
#pragma once
#include <stdbool.h>

struct Editor;
bool wear_scene_setup(struct Editor* ed);
bool wear_scene_check(struct Editor* ed);

// (N31) the same dirty tractor of four materials in another test's scene (farm_test.c's farm_realism), built facing +x
// around its origin (its wheels on z = 0). assets: its meshes and materials in Content/WearTest (render_meshes_reload:
// before the world's actors). spawn: its actors at `at` (cm) turned by yaw (degrees), the wear on. dirt: dust, splash,
// caked mud and the tires' clog (again after a Play began or ended: dirt_clear). drop: its files removed
struct World;
bool wear_test_tractor_assets(struct Editor* ed);
bool wear_test_tractor_spawn(struct World* w, const float at[3], float yaw);
void wear_test_tractor_dirt(void);
void wear_test_tractor_drop(void);
