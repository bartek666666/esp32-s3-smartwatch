#pragma once

#include "lvgl.h"

/*
 * Value picker: a ring dragged with the finger like a dial (0 at the top, clockwise), e.g. minutes
 * of the timer or the alarm hour. Values 0..max-1 around the full circle. LVGL context.
 */
typedef void (*ring_picker_cb_t)(int value, void *user);

lv_obj_t *ring_picker_create(lv_obj_t *parent, int32_t size, int max, ring_picker_cb_t cb, void *user);
void ring_picker_set(lv_obj_t *ring, int value, int max);    /* also changes the range */
int ring_picker_get(lv_obj_t *ring);
void ring_picker_set_enabled(lv_obj_t *ring, bool enabled);  /* disabled = progress display only */
