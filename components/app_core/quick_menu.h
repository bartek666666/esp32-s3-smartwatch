#pragma once

#include <stdbool.h>
#include "lvgl.h"

/*
 * Round quick menu opened by a tap on the watch face (user decision 2026-12-16: mixed variant).
 * QUICK_MENU_SEGMENTS items clockwise from 9 o'clock: the top half = shortcuts, the bottom half = toggles.
 */
#define QUICK_MENU_SEGMENTS 6

typedef struct quick_menu_item quick_menu_item_t;
struct quick_menu_item {
    const char *label;              /* NULL = empty, dimmed segment (reserved slot) */
    const char *label_en;           /* English label (TR) */
    void (*action)(void);
    bool (*is_on)(void);            /* toggle: lit state, menu stays open; NULL = shortcut, menu closes */
    const char *(*value)(void);     /* optional second line (e.g. "75%"), NULL = none */
    const quick_menu_item_t *submenu;   /* folder: QUICK_MENU_SEGMENTS items, the centre goes back */
};

/* Items are not copied - pass static tables of QUICK_MENU_SEGMENTS entries (also for submenus). */
void quick_menu_set_items(const quick_menu_item_t *items);

/* Open / close; LVGL context (event handlers) or under lvgl_port_lock. */
void quick_menu_open(void);

/* LV_EVENT_SHORT_CLICKED handler for watch faces: opens the menu unless the touch was a swipe
 * (a vertical swipe doesn't scroll the carousel, so LVGL still reports it as a click). */
void quick_menu_tap_cb(lv_event_t *e);

/* Returns true if the menu was open. */
bool quick_menu_close(void);
