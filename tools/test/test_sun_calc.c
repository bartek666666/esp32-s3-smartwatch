/* Host test: gcc -I../../components/sun_calc test_sun_calc.c ../../components/sun_calc/sun_calc.c -lm */
#include <stdio.h>
#include <stdlib.h>
#include "sun_calc.h"

static int fails;

static void expect(const char *name, sun_event_t ev, int h, int m, int tol)
{
    const int want = h * 60 + m;
    if (ev.status != SUN_EV_OK || abs(ev.minute - want) > tol) {
        printf("FAIL %-28s got %s %02d:%02d, want %02d:%02d\n", name, ev.status == SUN_EV_OK ? "OK" : "NO-EV",
               ev.minute / 60, ev.minute % 60, h, m);
        fails++;
    } else {
        printf("ok   %-28s %02d:%02d\n", name, ev.minute / 60, ev.minute % 60);
    }
}

static void expect_status(const char *name, sun_event_t ev, sun_ev_status_t st)
{
    printf("%s %-28s status %d (want %d)\n", ev.status == st ? "ok  " : "FAIL", name, ev.status, st);
    fails += ev.status != st;
}

int main(void)
{
    sun_times_t s;
    /* Warszawa 52.23N 21.01E; reference: timeanddate.com-style almanac values, tolerance 3 min */
    sun_calc(2026, 12, 16, 52.23, 21.01, 60, &s);
    expect("2026-12-16 wschod (CET)", s.rise, 7, 41, 3);
    expect("2026-12-16 zachod", s.set, 15, 24, 3);
    expect_status("2026-12-16 noc astro jest", s.astro_dusk, SUN_EV_OK);

    sun_calc(2026, 6, 21, 52.23, 21.01, 120, &s);
    expect("2026-06-21 wschod (CEST)", s.rise, 4, 14, 3);
    expect("2026-06-21 zachod", s.set, 21, 1, 3);
    expect_status("2026-06-21 brak nocy astro", s.astro_dusk, SUN_EV_ALWAYS_ABOVE);
    expect_status("2026-06-21 zmierzch naut. jest", s.naut_dusk, SUN_EV_OK);

    sun_calc(2026, 12, 21, 78.22, 15.65, 60, &s);   /* Longyearbyen - polar night */
    expect_status("Svalbard grudzien: noc polarna", s.rise, SUN_EV_ALWAYS_BELOW);

    printf(fails ? "\n%d FAIL\n" : "\nWSZYSTKO OK\n", fails);
    return fails != 0;
}
