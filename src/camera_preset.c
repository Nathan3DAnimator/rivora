// (N27) Camera presets: Game, Cinematic, Drone (camera_preset.h)
#include "camera_preset.h"

#include <ctype.h>
#include <math.h>
#include <string.h>

#include "components.h"

static const char* const k_names[CAMP_COUNT] = { "Custom", "Game", "Cinematic", "Drone" };
const char* camera_preset_name(int preset) { return preset >= 0 && preset < CAMP_COUNT ? k_names[preset] : "Custom"; }

static bool same(const char* a, const char* b) {
    for (; *a && *b; a++, b++)
        if (tolower((unsigned char)*a) != tolower((unsigned char)*b)) return false;
    return !*a && !*b;
}
int camera_preset_find(const char* name) {
    if (!name) return -1;
    static const struct { const char* n; int p; } k[] = { { "Game", CAMP_GAME },           { "Jogo", CAMP_GAME },      { "Juego", CAMP_GAME },
                                                         { "Cinematic", CAMP_CINEMATIC }, { "Cinematico", CAMP_CINEMATIC },
                                                         { "Cinem\xc3\xa1tico", CAMP_CINEMATIC }, { "Cinem\xc3\xa1tica", CAMP_CINEMATIC },
                                                         { "Drone", CAMP_DRONE },          { "Dron", CAMP_DRONE } };
    for (size_t i = 0; i < sizeof k / sizeof k[0]; i++)
        if (same(name, k[i].n)) return k[i].p;
    return -1;
}

void camera_apply_preset(CCamera* c, int preset, float focus_cm) {
    if (!c) return;
    uint32_t keep = c->cine & CINE_EXPOSURE;
    switch (preset) {
    case CAMP_GAME:
        c->cine = keep | CINE_SHUTTER_BLUR;
        c->focal_mm = 24.0f, c->sensor_mm = 36.0f, c->aperture = 8.0f, c->focus_cm = 0.0f; // (no depth of field)
        c->shutter_s = 1.0f / 120.0f, c->blades = 0, c->blade_rot = 0.0f;
        break;
    case CAMP_CINEMATIC:
        c->cine = keep | CINE_LENS | CINE_SHUTTER_BLUR;
        c->focal_mm = 35.0f, c->sensor_mm = 24.89f, c->aperture = 2.0f, c->focus_cm = focus_cm > 0.0f ? focus_cm : 500.0f;
        c->shutter_s = 1.0f / 48.0f, c->blades = 7, c->blade_rot = 0.0f;
        break;
    case CAMP_DRONE:
        c->cine = keep | CINE_LENS | CINE_SHUTTER_BLUR;
        c->focal_mm = 12.0f, c->sensor_mm = 17.3f, c->aperture = 2.8f, c->focus_cm = focus_cm > 0.0f ? focus_cm : 10000.0f;
        c->shutter_s = 1.0f / 50.0f, c->blades = 0, c->blade_rot = 0.0f;
        break;
    default: return;
    }
    if (c->iso <= 0.0f) c->iso = 100.0f;
    c->fov_deg = 2.0f * atanf(c->sensor_mm / (2.0f * c->focal_mm)) * (180.0f / 3.14159265f);
}
