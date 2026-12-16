#pragma once

#include "esp_err.h"

/* Side button (BOOT, GPIO0, active low). Callback runs in the button task - take the LVGL lock for UI. */
typedef void (*board_button_cb_t)(void);
esp_err_t board_button_init(board_button_cb_t on_short_press);
