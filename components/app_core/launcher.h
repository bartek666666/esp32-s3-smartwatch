#pragma once

#include "app.h"

void launcher_register(const app_t *app);
/* Opens app (by pointer) and closes the current one. Thread-safe (takes LVGL lock). */
void launcher_open(const app_t *app);
/* Opens the first registered app. */
void launcher_start(void);
const app_t *launcher_current(void);
