#pragma once

#include <stdbool.h>
#include "lvgl.h"

/*
 * "Geiger" signal finder: 270° arc for RSSI -100..-30 dBm, big dBm value, trend arrow and a dot
 * pulsing faster with a stronger signal (no buzzer on the watch). Values are smoothed (EMA).
 */
lv_obj_t *gauge_create(lv_obj_t *parent, int32_t size);

/* New sample; valid = false shows "--" (target not heard for a while). */
void gauge_set(lv_obj_t *gauge, int rssi, bool valid);
