#pragma once

/* STOPER and MINUTNIK (NARZĘDZIA). Both keep counting with the view closed; the timer end rings
 * through alert_show (screen + phone). */
void stopwatch_open(void);
void timer_open(void);
void alarm_app_open(void);              /* BUDZIK: list of the alarms + editor */
