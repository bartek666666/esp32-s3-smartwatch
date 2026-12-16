#pragma once

#include <stdbool.h>
#include <time.h>
#include "driver/i2c_master.h"

/*
 * Single source of truth for time: PCF85063 (UTC) -> system time (settimeofday) -> localtime_r() in Europe/Warsaw.
 * Everything else reads time with time() + localtime_r(); no private counters.
 */
esp_err_t time_service_init(i2c_master_bus_handle_t bus);

/* Sets system time and RTC. */
esp_err_t time_service_set_utc(time_t utc);

/* Local offset from UTC in minutes for the given moment, incl. DST (CET +60, CEST +120). */
int time_service_utc_offset_min(time_t t);

/* false until a valid time came from the RTC or was set - UI should show "--:--". */
bool time_service_is_valid(void);
