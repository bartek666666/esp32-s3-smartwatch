#include <math.h>
#include <stdio.h>
#include <string.h>
#include "steps.h"
#include "qmi8658.h"
#include "time_service.h"
#include "cli.h"
#include "esp_log.h"
#include "nvs.h"
#include "freertos/FreeRTOS.h"
#include "freertos/task.h"

#define SAMPLE_MS   40                  /* 25 Hz accelerometer polling */
#define DAY_POLLS   125                 /* date check every 5 s */
#define SAVE_POLLS  15000               /* 10 min */
#define STEP_MIN_MS 250                 /* fastest step (running) */
#define STEP_MAX_MS 2000                /* longer pause = the walk ended */
#define STEP_THR    1.2f                /* m/s^2 above the baseline, minimum peak */
#define STEP_START  6                   /* steps in a row before a walk is counted */
#define NVS_NS      "steps"
#define NVS_KEY     "state"

static const char *TAG = "steps";

typedef struct {
    uint32_t day;                       /* local date YYYYMMDD the "today" count belongs to, 0 = unknown */
    uint32_t today;
    uint32_t hist[7];
    uint32_t unsent;
} state_t;

static state_t s_st;
static portMUX_TYPE s_lock = portMUX_INITIALIZER_UNLOCKED;
/* detector state (steps task only) */
static float s_base = 9.81f, s_smooth, s_peak_avg = 2.5f;
static bool s_above;
static TickType_t s_last_step;
static int s_pending;                   /* steps of a walk not confirmed yet */
static float s_last_mag;
static void (*s_hook)(const float acc[3]);
static volatile bool s_paused;           /* "steps off": diagnostics of the shared I2C bus */

static void save(void)
{
    state_t copy;
    taskENTER_CRITICAL(&s_lock);
    copy = s_st;
    taskEXIT_CRITICAL(&s_lock);
    nvs_handle_t h;
    if (nvs_open(NVS_NS, NVS_READWRITE, &h) == ESP_OK) {
        if (nvs_set_blob(h, NVS_KEY, &copy, sizeof(copy)) == ESP_OK) {
            nvs_commit(h);
        }
        nvs_close(h);
    }
}

static uint32_t local_day(void)
{
    const time_t now = time(NULL);
    struct tm t;
    localtime_r(&now, &t);
    return (uint32_t)((t.tm_year + 1900) * 10000 + (t.tm_mon + 1) * 100 + t.tm_mday);
}

/* days between two YYYYMMDD dates (0 if unknown / backwards) */
static int days_between(uint32_t from, uint32_t to)
{
    struct tm a = {.tm_year = from / 10000 - 1900, .tm_mon = from / 100 % 100 - 1, .tm_mday = from % 100, .tm_hour = 12};
    struct tm b = {.tm_year = to / 10000 - 1900, .tm_mon = to / 100 % 100 - 1, .tm_mday = to % 100, .tm_hour = 12};
    const double d = difftime(mktime(&b), mktime(&a)) / 86400.0;
    return d > 0 ? (int)(d + 0.5) : 0;
}

/* The date changed: shift today (and empty days in between) into the history. With no known day
   yet (first run, clock was not set) the steps counted so far stay as today's. */
static void roll(uint32_t day)
{
    int n = s_st.day ? days_between(s_st.day, day) : 0;
    if (n > 7) {
        n = 7;
    }
    taskENTER_CRITICAL(&s_lock);
    for (int i = 0; i < n; i++) {
        memmove(&s_st.hist[1], &s_st.hist[0], 6 * sizeof(uint32_t));
        s_st.hist[0] = i == 0 ? s_st.today : 0;   /* later shifts push it back by the empty days */
    }
    if (n) {
        s_st.today = 0;
    }
    s_st.day = day;
    taskEXIT_CRITICAL(&s_lock);
    ESP_LOGI(TAG, "dzień %lu (przesunięcie o %d)", (unsigned long)day, n);
}

static void count(uint32_t n)
{
    taskENTER_CRITICAL(&s_lock);
    s_st.today += n;
    s_st.unsent += n;
    taskEXIT_CRITICAL(&s_lock);
}

/*
 * Software step detector: |a| minus a slow baseline (gravity), lightly smoothed; a step is a peak
 * above an adaptive threshold, 250 ms .. 2 s after the previous one. A walk counts from STEP_START
 * regular steps on (then the waiting ones are added), so waving or typing doesn't add up.
 */
static void sample(void)
{
    float acc[3], gyro[3];
    qmi8658_read_xyz(acc, gyro);
    if (s_hook) {
        s_hook(acc);
    }
    const float mag = sqrtf(acc[0] * acc[0] + acc[1] * acc[1] + acc[2] * acc[2]);
    s_last_mag = mag;
    s_base += (mag - s_base) * 0.04f;
    s_smooth += (mag - s_base - s_smooth) * 0.5f;
    const float thr = fmaxf(STEP_THR, s_peak_avg * 0.45f);
    const TickType_t now = xTaskGetTickCount();
    if (s_pending && now - s_last_step > pdMS_TO_TICKS(STEP_MAX_MS)) {
        s_pending = 0;                  /* too few steps in a row: not a walk */
    }
    if (!s_above && s_smooth > thr) {
        s_above = true;
        const TickType_t gap = now - s_last_step;
        if (gap >= pdMS_TO_TICKS(STEP_MIN_MS)) {
            const bool walking = s_pending >= STEP_START && gap <= pdMS_TO_TICKS(STEP_MAX_MS);
            s_last_step = now;
            if (walking) {
                count(1);
            } else if (++s_pending == STEP_START) {
                count(STEP_START);
            }
        }
    } else if (s_above && s_smooth < thr * 0.4f) {
        s_above = false;
    }
    if (s_above) {
        s_peak_avg += (s_smooth - s_peak_avg) * 0.05f;      /* follow how hard the steps are */
    }
}

static void task(void *arg)
{
    TickType_t wake = xTaskGetTickCount();
    for (uint32_t n = 1;; n++) {
        vTaskDelayUntil(&wake, pdMS_TO_TICKS(SAMPLE_MS));
        if (qmi8658_is_ready() && !s_paused) {
            sample();
        }
        if (n % DAY_POLLS == 0 && time_service_is_valid()) {
            const uint32_t day = local_day();
            if (day != s_st.day) {
                roll(day);
                save();
            }
        }
        if (n % SAVE_POLLS == 0) {
            save();
        }
    }
}

static int cmd_steps(int argc, char **argv)
{
    if (argc >= 2) {
        s_paused = strcmp(argv[1], "off") == 0;
        printf("akcelerometr %s\n", s_paused ? "wstrzymany" : "działa");
    }
    uint32_t h[7];
    steps_history(h);
    printf("dziś %lu (dzień %lu, do wysłania %lu)\n|a| %.2f, baza %.2f, sygnał %.2f, szczyt %.2f, seria %d\nhistoria:",
           (unsigned long)steps_today(), (unsigned long)s_st.day, (unsigned long)s_st.unsent, s_last_mag, s_base,
           s_smooth, s_peak_avg, s_pending);
    for (int i = 0; i < 7; i++) {
        printf(" %lu", (unsigned long)h[i]);
    }
    printf("\n");
    return 0;
}

void steps_init(void)
{
    nvs_handle_t h;
    if (nvs_open(NVS_NS, NVS_READONLY, &h) == ESP_OK) {
        size_t len = sizeof(s_st);
        if (nvs_get_blob(h, NVS_KEY, &s_st, &len) != ESP_OK || len != sizeof(s_st)) {
            memset(&s_st, 0, sizeof(s_st));
        }
        nvs_close(h);
    }
    xTaskCreate(task, "steps", 3072, NULL, 2, NULL);
    static const esp_console_cmd_t cmd = {.command = "steps", .help = "Kroki: dziś i 7 dni; steps off|on", .func = cmd_steps};
    cli_register(&cmd);
}

uint32_t steps_today(void)
{
    return s_st.today;
}

void steps_history(uint32_t out[7])
{
    taskENTER_CRITICAL(&s_lock);
    memcpy(out, s_st.hist, sizeof(s_st.hist));
    taskEXIT_CRITICAL(&s_lock);
}

uint32_t steps_take_unsent(void)
{
    taskENTER_CRITICAL(&s_lock);
    const uint32_t n = s_st.unsent;
    s_st.unsent = 0;
    taskEXIT_CRITICAL(&s_lock);
    return n;
}

void steps_give_back(uint32_t n)
{
    taskENTER_CRITICAL(&s_lock);
    s_st.unsent += n;
    taskEXIT_CRITICAL(&s_lock);
}

void steps_set_sample_hook(void (*hook)(const float acc[3]))
{
    s_hook = hook;
}
