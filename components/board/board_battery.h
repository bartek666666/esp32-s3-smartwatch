#pragma once

#include <stdint.h>
#include "esp_err.h"

/* Battery voltage on ADC1 channel 3 through a 1:3 divider (port of smartwatch_v0.2 adc_bsp). */
esp_err_t board_battery_init(void);

/* Averaged battery voltage in mV, 0 on error. */
uint32_t board_battery_mv(void);

/* Rough LiPo state of charge 0..100 from voltage (no load compensation). */
uint8_t board_battery_percent(uint32_t mv);
