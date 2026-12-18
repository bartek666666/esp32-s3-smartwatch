#pragma once

#include <stdbool.h>
#include "esp_err.h"

/*
 * Side button (BOOT, GPIO0, active low). SHORT fires on press while no gesture is enabled (no delay);
 * with gestures it fires on release (LONG enabled) or after the double-press window (DOUBLE enabled).
 * The callback runs in the button task - take the LVGL lock for UI.
 */
typedef enum {
    BOARD_BUTTON_SHORT,
    BOARD_BUTTON_DOUBLE,
    BOARD_BUTTON_LONG,
} board_button_event_t;

typedef void (*board_button_cb_t)(board_button_event_t ev);
esp_err_t board_button_init(board_button_cb_t cb);
void board_button_set_gestures(bool long_press, bool double_press);
