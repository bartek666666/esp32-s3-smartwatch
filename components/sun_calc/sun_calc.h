#pragma once

#include <stdbool.h>
#include <stdint.h>

/* Sunrise/sunset and twilights (almanac "sunrise equation", ported from smartwatch_v0.2).
 * Pure C, no LVGL/IDF - tested on host: tools/test/test_sun_calc.c */

typedef enum {
    SUN_EV_OK = 0,
    SUN_EV_ALWAYS_ABOVE,    /* sun never goes below this angle that day (e.g. no astronomical night in summer) */
    SUN_EV_ALWAYS_BELOW,    /* sun never rises above this angle (polar night) */
} sun_ev_status_t;

typedef struct {
    sun_ev_status_t status;
    int16_t minute;         /* local minutes after midnight 0..1439, valid only if status == SUN_EV_OK */
} sun_event_t;

typedef struct {
    sun_event_t rise, set;                  /* zenith 90.833 deg (refraction) */
    sun_event_t civil_dawn, civil_dusk;     /* -6 deg */
    sun_event_t naut_dawn, naut_dusk;       /* -12 deg */
    sun_event_t astro_dawn, astro_dusk;     /* -18 deg */
} sun_times_t;

/* utc_offset_min: local time offset for that day incl. DST (e.g. +60 CET, +120 CEST). */
void sun_calc(int year, int month, int day, double lat, double lon, int utc_offset_min, sun_times_t *out);
