#include "sun_calc.h"
#include <math.h>

#define DEG2RAD(x)  ((x) * M_PI / 180.0)
#define RAD2DEG(x)  ((x) * 180.0 / M_PI)

static double norm(double v, double range)
{
    v = fmod(v, range);
    return v < 0 ? v + range : v;
}

static int day_of_year(int year, int month, int day)
{
    const int n1 = 275 * month / 9;
    const int leap = (year % 4 == 0 && year % 100 != 0) || year % 400 == 0;
    const int n2 = (month + 9) / 12;
    return n1 - n2 * (leap ? 1 : 2) + day - 30;
}

static sun_event_t event(int n, double lat, double lng_hour, double zenith, bool rise, int utc_offset_min)
{
    sun_event_t ev = {.status = SUN_EV_OK, .minute = 0};
    const double t = n + ((rise ? 6.0 : 18.0) - lng_hour) / 24.0;
    const double m = 0.9856 * t - 3.289;                         /* mean anomaly */
    const double l = norm(m + 1.916 * sin(DEG2RAD(m)) + 0.020 * sin(DEG2RAD(2 * m)) + 282.634, 360.0);
    double ra = norm(RAD2DEG(atan(0.91764 * tan(DEG2RAD(l)))), 360.0);
    ra += floor(l / 90.0) * 90.0 - floor(ra / 90.0) * 90.0;      /* same quadrant as L */
    ra /= 15.0;

    const double sin_dec = 0.39782 * sin(DEG2RAD(l));
    const double cos_dec = cos(asin(sin_dec));
    const double cos_h = (cos(DEG2RAD(zenith)) - sin_dec * sin(DEG2RAD(lat))) / (cos_dec * cos(DEG2RAD(lat)));
    if (cos_h > 1.0) {
        ev.status = SUN_EV_ALWAYS_BELOW;
        return ev;
    }
    if (cos_h < -1.0) {
        ev.status = SUN_EV_ALWAYS_ABOVE;
        return ev;
    }

    double h = rise ? 360.0 - RAD2DEG(acos(cos_h)) : RAD2DEG(acos(cos_h));
    h /= 15.0;
    const double local_mean = h + ra - 0.06571 * t - 6.622;
    const double ut = norm(local_mean - lng_hour, 24.0);
    const double local = norm(ut + utc_offset_min / 60.0, 24.0);
    ev.minute = (int16_t)lround(local * 60.0) % 1440;
    return ev;
}

void sun_calc(int year, int month, int day, double lat, double lon, int utc_offset_min, sun_times_t *out)
{
    const int n = day_of_year(year, month, day);
    const double lng_hour = lon / 15.0;
    out->rise = event(n, lat, lng_hour, 90.833, true, utc_offset_min);
    out->set = event(n, lat, lng_hour, 90.833, false, utc_offset_min);
    out->civil_dawn = event(n, lat, lng_hour, 96.0, true, utc_offset_min);
    out->civil_dusk = event(n, lat, lng_hour, 96.0, false, utc_offset_min);
    out->naut_dawn = event(n, lat, lng_hour, 102.0, true, utc_offset_min);
    out->naut_dusk = event(n, lat, lng_hour, 102.0, false, utc_offset_min);
    out->astro_dawn = event(n, lat, lng_hour, 108.0, true, utc_offset_min);
    out->astro_dusk = event(n, lat, lng_hour, 108.0, false, utc_offset_min);
}
