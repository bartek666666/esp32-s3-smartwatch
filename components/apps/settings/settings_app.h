#pragma once

#include "app.h"

/* Settings page: face, brightness, night mode, time/date, location, colors */
extern const app_t settings_app;

/* Names of the BOOT long / double press actions (index = settings_t.boot_long / boot_double). */
void settings_app_set_boot_actions(const char *const *names, int count);
