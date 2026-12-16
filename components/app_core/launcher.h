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

/* Content area of the notification panel (filled by the notifications module in stage 3c). */
lv_obj_t *launcher_notif_content(void);
