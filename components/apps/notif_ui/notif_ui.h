#pragma once

/* Notification list inside the launcher's pull-down panel. Call before launcher_start(). */
void notif_ui_init(void);

#include "lvgl.h"

/* Status for watch faces: BLE link + unread counter ("ᛒ  ✉ N"), hidden when neither. Update from the face's 1 s timer. */
lv_obj_t *notif_ui_badge_create(lv_obj_t *parent);
void notif_ui_badge_update(lv_obj_t *badge);
