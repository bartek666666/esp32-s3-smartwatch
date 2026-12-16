#pragma once

#include "esp_err.h"
#include "lvgl.h"

/* FT3168 touch as LVGL pointer indev. Requires board_i2c_init() and an LVGL display. */
esp_err_t board_touch_init(lv_display_t *disp);

/* Reads that failed even after a retry (diagnostics for the Info app). */
uint32_t board_touch_err_count(void);
