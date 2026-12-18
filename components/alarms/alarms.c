#include <string.h>
#include "alarms.h"
#include "time_service.h"
#include "esp_log.h"
#include "nvs.h"
#include "freertos/FreeRTOS.h"
#include "freertos/task.h"

#define NVS_NS      "alarms"
#define NVS_KEY     "list"
#define CHECK_MS    1000

static const char *TAG = "alarms";
static alarm_t s_alarms[ALARMS_MAX];
static int s_cnt;
static portMUX_TYPE s_lock = portMUX_INITIALIZER_UNLOCKED;
static alarms_fire_cb_t s_on_fire;
static TaskHandle_t s_task;
static volatile bool s_dirty;
static volatile time_t s_snooze_at;     /* 0 = none */
static alarm_t s_snooze_alarm;

static void load(void)
{
    nvs_handle_t h;
    if (nvs_open(NVS_NS, NVS_READONLY, &h) == ESP_OK) {
        size_t len = sizeof(s_alarms);
        if (nvs_get_blob(h, NVS_KEY, s_alarms, &len) == ESP_OK) {
            s_cnt = (int)(len / sizeof(alarm_t));
        }
        nvs_close(h);
    }
}

static void save(void)
{
    alarm_t copy[ALARMS_MAX];
    taskENTER_CRITICAL(&s_lock);
    const int cnt = s_cnt;
    memcpy(copy, s_alarms, sizeof(copy));
    taskEXIT_CRITICAL(&s_lock);
    nvs_handle_t h;
    esp_err_t err = nvs_open(NVS_NS, NVS_READWRITE, &h);
    if (err == ESP_OK) {
        err = cnt ? nvs_set_blob(h, NVS_KEY, copy, cnt * sizeof(alarm_t)) : nvs_erase_key(h, NVS_KEY);
        if (err == ESP_ERR_NVS_NOT_FOUND) {
            err = ESP_OK;
        }
        if (err == ESP_OK) {
            err = nvs_commit(h);
        }
        nvs_close(h);
    }
    if (err != ESP_OK) {
        ESP_LOGE(TAG, "zapis NVS: %s", esp_err_to_name(err));
    }
}

/* tm_wday: 0 = Sunday -> bit 6; Monday -> bit 0 */
static uint8_t day_bit(const struct tm *t)
{
    return 1u << ((t->tm_wday + 6) % 7);
}

static void check_minute(const struct tm *t)
{
    for (int i = 0; i < alarms_count(); i++) {
        alarm_t a;
        alarms_get(i, &a);
        if (!a.enabled || a.hour != t->tm_hour || a.min != t->tm_min || (a.days && !(a.days & day_bit(t)))) {
            continue;
        }
        ESP_LOGI(TAG, "budzik %d: %02u:%02u", i, a.hour, a.min);
        if (!a.days) {
            taskENTER_CRITICAL(&s_lock);
            s_alarms[i].enabled = false;        /* one-off */
            taskEXIT_CRITICAL(&s_lock);
            save();
        }
        s_on_fire(&a);
    }
}

static void task(void *arg)
{
    int last_min = -1;
    for (;;) {
        ulTaskNotifyTake(pdTRUE, pdMS_TO_TICKS(CHECK_MS));
        if (s_dirty) {
            s_dirty = false;
            save();
        }
        if (!time_service_is_valid()) {
            continue;
        }
        const time_t now = time(NULL);
        struct tm t;
        localtime_r(&now, &t);
        const int minute = t.tm_hour * 60 + t.tm_min;
        if (minute != last_min) {
            if (last_min >= 0) {                /* not on the first pass after boot */
                check_minute(&t);
            }
            last_min = minute;
        }
        if (s_snooze_at && now >= s_snooze_at) {
            s_snooze_at = 0;
            s_on_fire(&s_snooze_alarm);
        }
    }
}

void alarms_init(alarms_fire_cb_t on_fire)
{
    s_on_fire = on_fire;
    load();
    xTaskCreate(task, "alarms", 3072, NULL, 3, &s_task);
}

int alarms_count(void)
{
    return s_cnt;
}

void alarms_get(int idx, alarm_t *out)
{
    taskENTER_CRITICAL(&s_lock);
    *out = s_alarms[idx];
    taskEXIT_CRITICAL(&s_lock);
}

void alarms_set(int idx, const alarm_t *a)
{
    taskENTER_CRITICAL(&s_lock);
    if (idx >= 0 && idx < s_cnt) {
        s_alarms[idx] = *a;
    }
    taskEXIT_CRITICAL(&s_lock);
    s_dirty = true;
    xTaskNotifyGive(s_task);
}

int alarms_add(const alarm_t *a)
{
    int idx = -1;
    taskENTER_CRITICAL(&s_lock);
    if (s_cnt < ALARMS_MAX) {
        idx = s_cnt++;
        s_alarms[idx] = *a;
    }
    taskEXIT_CRITICAL(&s_lock);
    if (idx >= 0) {
        s_dirty = true;
        xTaskNotifyGive(s_task);
    }
    return idx;
}

void alarms_delete(int idx)
{
    taskENTER_CRITICAL(&s_lock);
    if (idx >= 0 && idx < s_cnt) {
        memmove(&s_alarms[idx], &s_alarms[idx + 1], (s_cnt - idx - 1) * sizeof(alarm_t));
        s_cnt--;
    }
    taskEXIT_CRITICAL(&s_lock);
    s_dirty = true;
    xTaskNotifyGive(s_task);
}

void alarms_snooze(const alarm_t *a)
{
    s_snooze_alarm = *a;
    s_snooze_at = time(NULL) + ALARMS_SNOOZE_MIN * 60;
}

bool alarms_next(time_t now, time_t *when)
{
    struct tm t;
    localtime_r(&now, &t);
    t.tm_sec = 0;
    time_t best = s_snooze_at ? s_snooze_at : 0;
    for (int i = 0; i < alarms_count(); i++) {
        alarm_t a;
        alarms_get(i, &a);
        if (!a.enabled) {
            continue;
        }
        for (int d = 0; d < 8; d++) {           /* today .. a week ahead */
            struct tm c = t;
            c.tm_mday += d;
            c.tm_hour = a.hour;
            c.tm_min = a.min;
            c.tm_isdst = -1;
            const time_t at = mktime(&c);
            if (at <= now) {
                continue;
            }
            struct tm ct;
            localtime_r(&at, &ct);
            if (a.days && !(a.days & day_bit(&ct))) {
                continue;
            }
            if (!best || at < best) {
                best = at;
            }
            break;
        }
    }
    if (best) {
        *when = best;
    }
    return best != 0;
}
