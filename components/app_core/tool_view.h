#pragma once

#include <stdbool.h>
#include "lvgl.h"

/*
 * Full-screen tool overlay on lv_layer_top (scanners and other "Flipper" tools opened from the
 * APLIKACJE menu - not carousel pages). Header "// TITLE", a status line and a vertical
 * scrollable list. Closed by a swipe right, the ✕ at the bottom or BOOT (launcher_home).
 * One tool at a time; on_close may open another view (e.g. go back from a detail to its list).
 * LVGL context or under lvgl_port_lock.
 */
typedef void (*tool_view_close_cb_t)(void);

/* Opens the view and returns the (empty) list container; on_close is called after it is deleted. */
lv_obj_t *tool_view_open(const char *title, tool_view_close_cb_t on_close);

/* Same frame without the list: an empty, non-scrolling content area (gauges, buttons, charts). */
lv_obj_t *tool_view_open_custom(const char *title, tool_view_close_cb_t on_close);

/* Up to 2 buttons at the bottom, left and right of the ✕ (e.g. ZAPIS, W TLE). Returns the button. */
typedef void (*tool_view_action_cb_t)(void);
lv_obj_t *tool_view_add_action(const char *label, tool_view_action_cb_t cb);

/* Status line under the title (e.g. "SIECI: 5 · SKAN..."). */
void tool_view_set_status(const char *text);

/* Big message in the middle of the view: BUSY stays until replaced, OK / ERR vanish after 3 s;
 * a tap closes it. text may contain '\n'. */
typedef enum {
    TOOL_TOAST_BUSY,
    TOOL_TOAST_OK,
    TOOL_TOAST_ERR,
} tool_toast_t;
void tool_view_toast(const char *text, tool_toast_t kind);

/* Returns true if a view was open. */
bool tool_view_close(void);
bool tool_view_is_open(void);
