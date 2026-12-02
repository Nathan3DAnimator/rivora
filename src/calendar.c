// Calendar and seasons (N13): calendar.h.
#include "calendar.h"

#include <math.h>
#include <string.h>

#include "city.h"
#include "components.h"
#include "platform.h"

#define PI_F 3.14159265f

static CalendarState K = { .days_per_season = 30, .hour = 8.0f };
static float g_prev_hour = -1.0f, g_lat = 45.0f;

const CalendarState* calendar_state(void) { return &K; }
const char* calendar_season_name(uint32_t s) {
    static const char* const n[4] = { "Spring", "Summer", "Autumn", "Winter" };
    return n[s & 3u];
}
void calendar_set_drive_sun(bool on) { K.drive_sun = on; }
void calendar_set_latitude(float degrees) { g_lat = fminf(fmaxf(degrees, -80.0f), 80.0f); }
void calendar_reset(void) {
    uint32_t dps = K.days_per_season ? K.days_per_season : 30;
    bool sun = K.drive_sun;
    memset(&K, 0, sizeof K);
    K.days_per_season = dps, K.drive_sun = sun, K.hour = city_hour();
    g_prev_hour = -1.0f;
}

// the year's phase (0: the spring's first day; 0.125 its middle, the equinox; 0.375 midsummer, the solstice)
static double year_phase(double days) {
    double len = 4.0 * (double)(K.days_per_season ? K.days_per_season : 30);
    double p = fmod(days, len) / len;
    return p < 0.0 ? p + 1.0 : p;
}
float calendar_temperature_at(double days, float hour) {
    double ph = year_phase(days);
    float mean = 11.0f + 13.0f * (float)sin(2.0 * 3.14159265 * (ph - 0.17)); // (late summer warmest, late winter coldest)
    float swing = 5.5f * cosf((hour - 15.0f) / 24.0f * 2.0f * PI_F);        // (the afternoon warmest, the dawn coldest)
    return mean + swing;
}
static void sun_at(double days, float hour, float* elev, float* azim, float* daylight) {
    double ph = year_phase(days);
    float dec = 23.44f * (float)sin(2.0 * 3.14159265 * (ph - 0.125)) * PI_F / 180.0f, lat = g_lat * PI_F / 180.0f; // (each season's middle: the equinoxes and solstices)
    float H = (hour - 12.0f) * 15.0f * PI_F / 180.0f;
    float se = sinf(lat) * sinf(dec) + cosf(lat) * cosf(dec) * cosf(H);
    float el = asinf(fminf(fmaxf(se, -1.0f), 1.0f));
    float ca = (sinf(dec) - sinf(el) * sinf(lat)) / fmaxf(cosf(el) * cosf(lat), 1e-4f); // (from the north)
    float az = acosf(fminf(fmaxf(ca, -1.0f), 1.0f));
    if (H > 0.0f) az = 2.0f * PI_F - az;
    *elev = el * 180.0f / PI_F;
    *azim = 90.0f - az * 180.0f / PI_F; // (north is +Y: from +X toward +Y)
    float c = -tanf(lat) * tanf(dec);
    *daylight = c <= -1.0f ? 24.0f : c >= 1.0f ? 0.0f : 2.0f * acosf(c) * 180.0f / PI_F / 15.0f;
}
static void derive(void) {
    uint32_t dps = K.days_per_season ? K.days_per_season : 30;
    K.days = (double)K.day + K.hour / 24.0;
    K.day_of_year = K.day % (4u * dps);
    K.season = K.day_of_year / dps;
    K.day_of_season = K.day_of_year % dps;
    K.year = K.day / (4u * dps) + 1u;
    K.temperature = calendar_temperature_at(K.days, K.hour);
    sun_at(K.days, K.hour, &K.sun_elevation, &K.sun_azimuth, &K.daylight_hours);
}
void calendar_set(uint32_t day, uint32_t days_per_season, float hour) {
    K.day = day;
    if (days_per_season) K.days_per_season = days_per_season;
    city_set_time(hour, 0.0f);
    K.hour = city_hour(), g_prev_hour = K.hour;
    derive();
}
void calendar_skip(float hours) {
    if (hours <= 0.0f) return;
    float h = city_hour() + hours;
    K.day += (uint32_t)floorf(h / 24.0f);
    city_set_time(fmodf(h, 24.0f), 0.0f);
    K.hour = city_hour(), g_prev_hour = K.hour;
    K.skips++;
    derive();
}

void calendar_update(World* w, float dt, bool playing) {
    (void)dt;
    double t0 = re_time_seconds();
    float h = city_hour();
    if (playing && g_prev_hour >= 0.0f && h + 12.0f < g_prev_hour) K.day++; // (past midnight)
    g_prev_hour = h, K.hour = h;
    derive();
    K.ms = (re_time_seconds() - t0) * 1000.0;
    if (!K.drive_sun || !w) return;
    // the level's first directional light: its pitch the sun's elevation (down), its yaw toward where the light goes
    for (uint32_t ai = 0; ai < w->archetype_count; ai++) {
        EcsArchetype* ar = &w->archetypes[ai];
        if (!(ar->mask & COMP_BIT(COMP_LIGHT)) || !(ar->mask & COMP_BIT(COMP_TRANSFORM)) || !ar->count) continue;
        CLight* l = ecs_arch_column(ar, COMP_LIGHT);
        CTransform* t = ecs_arch_column(ar, COMP_TRANSFORM);
        for (uint32_t r = 0; r < ar->count; r++)
            if (l[r].type == LIGHT_DIRECTIONAL) {
                t[r].rotation[0] = -fmaxf(K.sun_elevation, -8.0f); // (below the horizon: just under it, the night's)
                t[r].rotation[1] = K.sun_azimuth + 180.0f;
                ecs_touch(w, ecs_arch_entities(ar)[r]);
                return;
            }
    }
}
