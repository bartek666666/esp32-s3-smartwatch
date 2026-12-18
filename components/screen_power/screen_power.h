#pragma once

#include <stdbool.h>

/*
 * The only place that sets the panel brightness: settings (night = dim), flashlight (full, never
 * sleeps) and the screen timeout. Wake sources: touch (that touch is swallowed), BOOT, notification.
 * All functions are thread-safe (take the LVGL lock).
 */
#define SCREEN_NIGHT_BRIGHTNESS     20

/* After board_display_init() and settings_init(). */
void screen_power_init(void);

/* Re-apply the brightness from settings (after a settings change). */
void screen_power_apply(void);

/* Flashlight: brightness 255 and no timeout while on. */
void screen_power_set_flashlight(bool on);

/* Keep the screen on (no timeout, normal brightness) while a tool / alert is open; calls nest. */
void screen_power_hold(bool on);

/* Returns true if the screen was dark (the caller should then not act on the event that woke it). */
bool screen_power_wake(void);

bool screen_power_is_on(void);
