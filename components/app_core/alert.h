#pragma once

#include <stdbool.h>

/*
 * Full-screen alarm (timer end, alarm clock): wakes the screen, blinks, keeps the screen on and
 * makes the phone ring through the sound hook (the watch has no buzzer or vibration motor).
 * STOP / BOOT closes it; DRZEMKA (only with on_snooze) closes it and calls on_snooze.
 * Unanswered for 5 minutes: closes itself and reports through the missed hook.
 * LVGL context or under lvgl_port_lock.
 */
typedef struct {
    void (*sound)(bool on);             /* e.g. Gadgetbridge "find phone" */
    void (*missed)(const char *title);  /* e.g. a notification "Przegapiony: ..." */
} alert_hooks_t;

void alert_set_hooks(const alert_hooks_t *hooks);   /* once at start-up */
void alert_show(const char *title, const char *text, void (*on_snooze)(void));
bool alert_close(void);                 /* STOP; returns true if an alert was open */
bool alert_is_open(void);
