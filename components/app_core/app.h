#pragma once

#include "lvgl.h"

/*
 * One "app" = one full-screen tool (watch face, WiFi scanner, settings...).
 * on_enter builds the UI inside root; everything created there is deleted by the launcher on exit.
 * Both callbacks run in the LVGL task context (LVGL lock held).
 */
typedef struct {
    const char *name;
    void (*on_enter)(lv_obj_t *root);
    void (*on_exit)(void);   /* optional: stop timers/tasks owned by the app */
} app_t;
