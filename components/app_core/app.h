#pragma once

#include "lvgl.h"

/*
 * One "app" = one page of the horizontal carousel (watch face, scanner, settings...).
 * All callbacks run in the LVGL task context (LVGL lock held).
 *   on_create - build the UI once inside `root` (the carousel tile)
 *   on_show   - page became visible: start lv_timers, sensor reads (optional)
 *   on_hide   - page left: stop them so hidden pages cost nothing (optional)
 *   on_destroy- UI is about to be deleted (face switch, palette change): delete lv_timers, drop pointers (optional)
 */
typedef struct {
    const char *name;
    void (*on_create)(lv_obj_t *root);
    void (*on_show)(void);
    void (*on_hide)(void);
    void (*on_destroy)(void);
} app_t;
