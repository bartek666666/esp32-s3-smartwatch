#pragma once

#include <stdbool.h>
#include <stddef.h>

/*
 * Ring keyboard (user idea 2026-12-17): characters on a ring around the screen, text and control
 * buttons in the centre (aA, 123, ⌫, layout, space, OK, ✕). Two layouts switchable live:
 *   ALL    - every character is its own segment (~3.7 mm per letter)
 *   GROUPS - 8 groups (abc, def...); a tap expands the group into big segments + "back"
 * Overlay on lv_layer_top above tool_view; BOOT cancels it (launcher_home).
 * LVGL context or under lvgl_port_lock.
 */

/* text = entered string (valid only during the call), NULL = cancelled. Called after the overlay is gone. */
typedef void (*ring_kb_done_cb_t)(const char *text, void *user);

void ring_kb_open(const char *title, const char *initial, size_t max_len, ring_kb_done_cb_t done, void *user);

/* Cancels (done(NULL)); returns true if it was open. */
bool ring_kb_close(void);
bool ring_kb_is_open(void);
