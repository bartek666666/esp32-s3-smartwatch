#pragma once

#include <stdint.h>
#include "esp_err.h"
#include "lvgl.h"

/* Powers the panel, initializes QSPI LCD, LVGL (esp_lvgl_port) and touch. Requires board_i2c_init(). */
esp_err_t board_display_init(void);
lv_display_t *board_display_get(void);
void board_display_set_brightness(uint8_t level);

/* Panel output on/off (0x29/0x28) - the AMOLED draws nothing and saves power while off. */
void board_display_set_on(bool on);
