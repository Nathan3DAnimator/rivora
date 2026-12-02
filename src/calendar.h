// Calendar and seasons (N13, notas-dev/plugins-genero.md "Lote 2, fazenda"): the days on the game clock (city.h: the hour,
// game seconds a real one), a year of four seasons (spring, summer, autumn, winter) of Days per Season each, the
// temperature by the time of year and of day (a mean by the season, warmer in the afternoon; frost below 0), the sun's
// place by the hour and the time of year at a latitude (longer days in summer; Drive Sun moves the level's directional
// light), and skipping time (sleeping): the clock and the days jump, and what grows by the days (the crop types, S2)
// grows the days skipped at once.
#pragma once
#include <stdbool.h>
#include <stdint.h>

#include "ecs.h"

enum { SEASON_SPRING = 0, SEASON_SUMMER, SEASON_AUTUMN, SEASON_WINTER };
typedef struct CalendarState {
    uint32_t day;            // days since the start (0: the first day of spring of year 1)
    uint32_t day_of_year, season, day_of_season, year;
    uint32_t days_per_season;
    float hour;              // the clock's (0-24)
    double days;             // day + hour / 24: what grows by the days reads it
    float temperature;       // degrees C now
    float sun_elevation, sun_azimuth; // degrees (azimuth from +X toward +Y)
    float daylight_hours;
    bool drive_sun;
    uint32_t skips;          // times skipped (the tests)
    double ms;               // the last update's (CPU)
} CalendarState;

void calendar_update(World* w, float dt, bool playing); // every frame (after the clock: city_update)
const CalendarState* calendar_state(void);
void calendar_set(uint32_t day, uint32_t days_per_season, float hour); // (days_per_season 0: keeps it)
void calendar_skip(float hours);                       // sleep: the clock and the days forward at once
void calendar_set_drive_sun(bool on);                  // the level's first directional light follows the sun
void calendar_set_latitude(float degrees);             // (45 by default)
float calendar_temperature_at(double days, float hour); // the model, for any time (the field weather's frost, S17)
void calendar_reset(void);                             // a Play's start: day 0 of spring, the clock as it is
const char* calendar_season_name(uint32_t season);     // "Spring"...
