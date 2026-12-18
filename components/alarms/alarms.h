#pragma once

#include <stdbool.h>
#include <stdint.h>
#include <time.h>

/*
 * Alarm clocks (user decision 2026-12-18): a list of up to ALARMS_MAX alarms with weekdays, snooze 9 min.
 * Checked once per minute in the "alarms" task (INTERNAL stack, also writes NVS "alarms/list");
 * nothing rings while the clock is not valid. An alarm without days rings once and switches off.
 */
#define ALARMS_MAX          10
#define ALARMS_SNOOZE_MIN   9

typedef struct {
    uint8_t hour;
    uint8_t min;
    uint8_t days;                       /* bit 0 = Monday ... bit 6 = Sunday; 0 = once */
    bool enabled;
} alarm_t;

/* Called in the alarms task when an alarm (or a snoozed one) is due; hand it over to the UI. */
typedef void (*alarms_fire_cb_t)(const alarm_t *a);

void alarms_init(alarms_fire_cb_t on_fire);     /* after settings_init (NVS) and time_service_init */

int alarms_count(void);
void alarms_get(int idx, alarm_t *out);
/* Any task; changes are saved to NVS by the alarms task. */
void alarms_set(int idx, const alarm_t *a);
int alarms_add(const alarm_t *a);               /* returns the index, -1 = list full */
void alarms_delete(int idx);

/* Next ringing moment (local time) of any enabled alarm or snooze; false = none. */
bool alarms_next(time_t now, time_t *when);

void alarms_snooze(const alarm_t *a);           /* rings again in ALARMS_SNOOZE_MIN minutes */
