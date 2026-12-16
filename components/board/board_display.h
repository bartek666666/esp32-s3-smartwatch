#pragma once

#include <stdint.h>
#include "esp_err.h"
#include "lvgl.h"

/* Powers the panel, initializes QSPI LCD, touch and LVGL (esp_lvgl_port). Requires board_i2c_init(). */
esp_err_t board_display_init(void);
lv_display_t *board_display_get(void);
void board_display_set_brightness(uint8_t level);
