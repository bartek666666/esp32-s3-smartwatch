#include "time_service.h"
#include <stdlib.h>
#include <sys/time.h>
#include "freertos/FreeRTOS.h"
#include "freertos/task.h"
#include "esp_log.h"
#include "pcf85063.h"

#define TIME_ZONE           "CET-1CEST,M3.5.0,M10.5.0/3"   /* Europe/Warsaw */
#define RESYNC_PERIOD_MS    (10 * 60 * 1000)
#define RESYNC_MIN_DIFF_S   2   /* RTC has 1 s resolution - smaller corrections would make the second hand jump */

static const char *TAG = "time";
static volatile bool s_valid;
static volatile int32_t s_last_diff = INT32_MIN;

/* UTC broken-down time -> epoch (timegm() is not exposed by IDF's libc config). Days-from-civil, H. Hinnant. */
static time_t utc_to_epoch(const struct tm *t)
{
    int y = t->tm_year + 1900;
    const int m = t->tm_mon + 1;
    y -= m <= 2;
    const int era = y / 400;
    const int yoe = y - era * 400;
    const int doy = (153 * (m + (m > 2 ? -3 : 9)) + 2) / 5 + t->tm_mday - 1;
    const int doe = yoe * 365 + yoe / 4 - yoe / 100 + doy;
    const int64_t days = (int64_t)era * 146097 + doe - 719468;
    return (time_t)(days * 86400 + t->tm_hour * 3600 + t->tm_min * 60 + t->tm_sec);
}

static esp_err_t rtc_read(time_t *out)
{
    struct tm utc;
    esp_err_t err = pcf85063_get_time(&utc);
    if (err == ESP_OK) {
        *out = utc_to_epoch(&utc);
    }
    return err;
}

static void resync_task(void *arg)
{
    for (;;) {
        vTaskDelay(pdMS_TO_TICKS(RESYNC_PERIOD_MS));
        time_t rtc;
        esp_err_t err = rtc_read(&rtc);
        if (err != ESP_OK) {
            ESP_LOGW(TAG, "Resync: odczyt RTC nieudany (%s), czas systemowy bez zmian", esp_err_to_name(err));
            continue;
        }
        const long diff = (long)(time(NULL) - rtc);
        s_last_diff = diff;
        if (!s_valid || labs(diff) >= RESYNC_MIN_DIFF_S) {
            const struct timeval tv = {.tv_sec = rtc};
            settimeofday(&tv, NULL);
            s_valid = true;
            ESP_LOGI(TAG, "Resync: korekta o %ld s", -diff);
        } else {
            ESP_LOGI(TAG, "Resync: różnica ESP-RTC %ld s, bez korekty", diff);
        }
    }
}

esp_err_t time_service_init(i2c_master_bus_handle_t bus)
{
    setenv("TZ", TIME_ZONE, 1);
    tzset();

    esp_err_t err = pcf85063_init(bus);
    if (err != ESP_OK) {
        ESP_LOGE(TAG, "RTC niedostępny: %s", esp_err_to_name(err));
        return err;
    }

    time_t rtc;
    err = rtc_read(&rtc);
    if (err == ESP_OK) {
        const struct timeval tv = {.tv_sec = rtc};
        settimeofday(&tv, NULL);
        s_valid = true;
        struct tm local;
        localtime_r(&rtc, &local);
        ESP_LOGI(TAG, "Czas z RTC: %04d-%02d-%02d %02d:%02d:%02d (lokalny)", local.tm_year + 1900,
                 local.tm_mon + 1, local.tm_mday, local.tm_hour, local.tm_min, local.tm_sec);
    } else {
        ESP_LOGW(TAG, "Czas z RTC niepewny (%s) - ustaw go komendą 'time set'", esp_err_to_name(err));
    }

    /* I2C only, no flash access - internal stack anyway */
    xTaskCreate(resync_task, "time_resync", 3072, NULL, 1, NULL);
    return ESP_OK;
}

esp_err_t time_service_set_utc(time_t utc)
{
    const struct timeval tv = {.tv_sec = utc};
    settimeofday(&tv, NULL);
    s_valid = true;

    struct tm tm_utc;
    gmtime_r(&utc, &tm_utc);
    esp_err_t err = pcf85063_set_time(&tm_utc);
    if (err != ESP_OK) {
        ESP_LOGE(TAG, "Zapis do RTC nieudany: %s", esp_err_to_name(err));
    }
    return err;
}

int time_service_utc_offset_min(time_t t)
{
    struct tm local;
    localtime_r(&t, &local);
    return (int)((utc_to_epoch(&local) - t) / 60);
}

int32_t time_service_last_resync_diff(void)
{
    return s_last_diff;
}

bool time_service_is_valid(void)
{
    return s_valid;
}
