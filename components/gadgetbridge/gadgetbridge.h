#pragma once

#include <stdbool.h>
#include <stdint.h>

/*
 * Gadgetbridge link (Bangle.js protocol over ble_link). Phone -> watch: time, notifications,
 * calls, music; watch -> phone: music commands, battery, firmware version.
 * Lines are handled in the "gb" task (the NimBLE host task never waits for LVGL).
 */
void gadgetbridge_init(void);           /* after settings_init / notif_init / music_remote_init */

bool gadgetbridge_connected(void);

/* Unix time of the last time sync from the phone; 0 = none */
int64_t gadgetbridge_last_time_sync(void);

/* Phone rings like "find my phone" until called with false (alarms: the watch has no buzzer). Any task. */
void gadgetbridge_find_phone(bool ring);
