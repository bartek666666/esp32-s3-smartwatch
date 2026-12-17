#pragma once

#include "app.h"

/* Register in carousel order; the first one is "home" (the active watch face). */
void launcher_register(const app_t *app);

/* Builds the carousel and the pull-down notification panel. Call once, after board_display_init(). */
void launcher_start(void);

/* Side button: closes the notification panel, otherwise scrolls back home. Thread-safe. */
void launcher_home(void);

const app_t *launcher_current(void);

/* Replace the home page (watch face). Deferred with lv_async_call - safe from event handlers. */
void launcher_set_home(const app_t *face);

/* Rebuild every page and the notification panel (after a palette change). Deferred like above. */
void launcher_rebuild_all(void);

/* Animated scroll to carousel page idx. Thread-safe. */
void launcher_scroll_to(int idx);

/* Animated scroll to the page of a registered app. Thread-safe. */
void launcher_show(const app_t *app);

/* Content area of the notification panel (scrollable vertically). */
lv_obj_t *launcher_notif_content(void);

/* The panel is recreated on every launcher_rebuild_all(), so its content comes from a builder
 * (called with the empty content area); on_open(true/false) when the panel opens/closes.
 * Call before launcher_start(). */
typedef void (*launcher_panel_build_t)(lv_obj_t *content);
typedef void (*launcher_panel_open_t)(bool open);
void launcher_set_panel_builder(launcher_panel_build_t build, launcher_panel_open_t on_open);

/* Thread-safe. */
void launcher_open_panel(void);
bool launcher_panel_is_open(void);
