#pragma once

#include <stdint.h>

/*
 * Step counter (user decision 2026-12-18): software detector on the accelerometer (25 Hz) - the
 * QMI8658 hardware pedometer counted nothing on this board. At local midnight today moves into a
 * 7-day history. Kept in NVS "steps" (every 10 min and at midnight).
 */
void steps_init(void);                  /* after qmi8658_init_async, settings_init, time_service_init */

uint32_t steps_today(void);

/* out[0] = yesterday ... out[6] = 7 days ago */
void steps_history(uint32_t out[7]);

/* Steps not reported to the phone yet; take = read and reset, give back on a failed send. */
uint32_t steps_take_unsent(void);
void steps_give_back(uint32_t n);

/* Every accelerometer sample (m/s^2) is also passed here, in the steps task (e.g. raise to wake). */
void steps_set_sample_hook(void (*hook)(const float acc[3]));
