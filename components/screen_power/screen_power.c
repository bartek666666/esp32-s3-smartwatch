#include "screen_power.h"
#include "board_display.h"
#include "settings_store.h"
#include "lvgl.h"
#include "esp_lvgl_port.h"
#include "esp_log.h"
#include "ui_theme.h"
#include <math.h>
#include <time.h>
#include "freertos/FreeRTOS.h"
#include "freertos/task.h"

#define G               9.81f
#define RAISE_LOW       0.35f       /* face-up share of gravity: arm down / sideways */
#define RAISE_HIGH      0.70f       /* face towards the eyes */
#define RAISE_WINDOW_MS 1500        /* low -> high within this time */
#define RAISE_HOLD_MS   200         /* high and steady this long */
#define AOD_HAND_R0     40          /* the hand starts off-centre: no pixel lit all day */
#define AOD_HAND_R1     218

#define CHECK_MS    500

static const char *TAG = "screen";
static bool s_on = true;
static bool s_flashlight;
static int s_hold;             /* open tool views / alerts keeping the screen on */
static lv_obj_t *s_blocker;     /* swallows the touch that wakes the screen */
static lv_obj_t *s_aod;         /* always-on overlay while asleep */
static lv_obj_t *s_aod_hand;
static lv_point_precise_t s_aod_pts[2];
static lv_timer_t *s_aod_timer;
static int s_aod_min = -1;
static TickType_t s_low_at, s_up_since;

static void apply_locked(void)
{
    const settings_t *s = settings_get();
    if (!s_on) {
        return;
    }
    board_display_set_brightness(s_flashlight ? 255 : s->night ? SCREEN_NIGHT_BRIGHTNESS : s->brightness);
}

/* AOD: a single 24 h hand (noon at the top, midnight at the bottom, like the sun dial). It moves
   0.25 deg a minute, so no pixel stays lit for long - better against burn-in than a moved clock. */
static void aod_tick(lv_timer_t *t)
{
    const time_t now = time(NULL);
    struct tm l;
    localtime_r(&now, &l);
    const int minute = l.tm_hour * 60 + l.tm_min;
    if (minute == s_aod_min) {
        return;
    }
    s_aod_min = minute;
    const float deg = minute / 4.0f + 180.0f;           /* ui_polar: 0 = top, clockwise */
    const lv_point_t a = ui_polar(AOD_HAND_R0, deg), b = ui_polar(AOD_HAND_R1, deg);
    s_aod_pts[0] = (lv_point_precise_t){a.x, a.y};
    s_aod_pts[1] = (lv_point_precise_t){b.x, b.y};
    lv_line_set_points(s_aod_hand, s_aod_pts, 2);
}

static void aod_show(void)
{
    s_aod = lv_obj_create(lv_layer_sys());
    lv_obj_remove_style_all(s_aod);
    lv_obj_set_size(s_aod, LV_PCT(100), LV_PCT(100));
    lv_obj_set_style_bg_color(s_aod, lv_color_black(), 0);
    lv_obj_set_style_bg_opa(s_aod, LV_OPA_COVER, 0);
    lv_obj_remove_flag(s_aod, LV_OBJ_FLAG_CLICKABLE);
    for (int i = 0; i < 4; i++) {                       /* 0, 6, 12, 18 h: very dim reference dots */
        const lv_point_t p = ui_polar(AOD_HAND_R1 + 4, i * 90.0f);
        lv_obj_t *dot = lv_obj_create(s_aod);
        lv_obj_remove_style_all(dot);
        lv_obj_set_size(dot, 6, 6);
        lv_obj_set_style_radius(dot, LV_RADIUS_CIRCLE, 0);
        lv_obj_set_style_bg_color(dot, ui_pal.secondary, 0);
        lv_obj_set_style_bg_opa(dot, 90, 0);
        lv_obj_set_pos(dot, p.x - 3, p.y - 3);
    }
    s_aod_hand = lv_line_create(s_aod);
    lv_obj_set_size(s_aod_hand, LV_PCT(100), LV_PCT(100));
    lv_obj_set_style_line_width(s_aod_hand, 6, 0);
    lv_obj_set_style_line_rounded(s_aod_hand, true, 0);
    lv_obj_set_style_line_color(s_aod_hand, ui_pal.main, 0);
    s_aod_min = -1;
    aod_tick(NULL);
    s_aod_timer = lv_timer_create(aod_tick, 1000, NULL);
    board_display_set_brightness(settings_get()->night ? SCREEN_AOD_NIGHT_BRIGHTNESS : SCREEN_AOD_BRIGHTNESS);
}

static void aod_hide(void)
{
    if (s_aod) {
        lv_timer_delete(s_aod_timer);
        s_aod_timer = NULL;
        lv_obj_delete(s_aod);
        s_aod = NULL;
    }
}

static void wake_locked(void)
{
    aod_hide();
    s_on = true;
    lv_display_trigger_activity(lv_display_get_default());
    board_display_set_on(true);
    apply_locked();
    ESP_LOGI(TAG, "Ekran włączony");
}

static void blocker_cb(lv_event_t *e)
{
    const lv_event_code_t code = lv_event_get_code(e);
    if (code == LV_EVENT_PRESSED) {
        if (!s_on) {
            wake_locked();
        }
    } else if (s_blocker) {             /* RELEASED / PRESS_LOST: the waking touch is over */
        lv_obj_delete_async(s_blocker);
        s_blocker = NULL;
    }
}

static void sleep_locked(void)
{
    s_on = false;
    if (settings_get()->aod) {
        aod_show();                     /* panel stays on, dim, only the time */
    } else {
        board_display_set_brightness(0);
        board_display_set_on(false);
    }

    s_blocker = lv_obj_create(lv_layer_sys());
    lv_obj_remove_style_all(s_blocker);
    lv_obj_set_size(s_blocker, LV_PCT(100), LV_PCT(100));
    lv_obj_set_scrollable(s_blocker, false);
    lv_obj_set_gesture_bubble(s_blocker, false);
    lv_obj_add_event_cb(s_blocker, blocker_cb, LV_EVENT_PRESSED, NULL);
    lv_obj_add_event_cb(s_blocker, blocker_cb, LV_EVENT_RELEASED, NULL);
    lv_obj_add_event_cb(s_blocker, blocker_cb, LV_EVENT_PRESS_LOST, NULL);
    ESP_LOGI(TAG, "Ekran wygaszony%s", s_aod ? " (AOD)" : "");
}

static void check_cb(lv_timer_t *t)
{
    const uint8_t timeout = settings_get()->screen_timeout;
    if (s_on && !s_flashlight && !s_hold && timeout && lv_display_get_inactive_time(NULL) > timeout * 1000U) {
        sleep_locked();
    }
}

void screen_power_init(void)
{
    lvgl_port_lock(0);
    apply_locked();
    lv_timer_create(check_cb, CHECK_MS, NULL);
    lvgl_port_unlock();
}

void screen_power_apply(void)
{
    lvgl_port_lock(0);
    apply_locked();
    lvgl_port_unlock();
}

void screen_power_set_flashlight(bool on)
{
    lvgl_port_lock(0);
    s_flashlight = on;
    if (!s_on) {
        wake_locked();
    }
    apply_locked();
    lvgl_port_unlock();
}

void screen_power_hold(bool on)
{
    lvgl_port_lock(0);
    if (on) {
        s_hold++;
    } else if (s_hold > 0) {
        s_hold--;
    }
    lv_display_trigger_activity(lv_display_get_default());     /* the timeout restarts when the tool closes */
    lvgl_port_unlock();
}

bool screen_power_wake(void)
{
    lvgl_port_lock(0);
    const bool was_off = !s_on;
    if (was_off) {
        wake_locked();
        if (s_blocker) {                /* woken by BOOT / notification: no touch to swallow */
            lv_obj_delete(s_blocker);
            s_blocker = NULL;
        }
    } else {
        lv_display_trigger_activity(lv_display_get_default());
    }
    lvgl_port_unlock();
    return was_off;
}

bool screen_power_is_on(void)
{
    return s_on;
}

void screen_power_motion(const float acc[3])
{
    if (s_on || !settings_get()->raise_wake) {
        s_low_at = s_up_since = 0;
        return;
    }
    const TickType_t now = xTaskGetTickCount();
    const float face = -acc[2] / G;
    const float mag = sqrtf(acc[0] * acc[0] + acc[1] * acc[1] + acc[2] * acc[2]);
    if (face < RAISE_LOW) {
        s_low_at = now;
        s_up_since = 0;
        return;
    }
    const bool steady = fabsf(mag - G) < 0.25f * G;
    if (face > RAISE_HIGH && steady && s_low_at && now - s_low_at < pdMS_TO_TICKS(RAISE_WINDOW_MS + RAISE_HOLD_MS)) {
        if (!s_up_since) {
            s_up_since = now;
        } else if (now - s_up_since >= pdMS_TO_TICKS(RAISE_HOLD_MS)) {
            s_low_at = s_up_since = 0;
            ESP_LOGI(TAG, "podniesienie nadgarstka");
            screen_power_wake();
        }
    } else {
        s_up_since = 0;
    }
}
