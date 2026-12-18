#include "screen_power.h"
#include "board_display.h"
#include "settings_store.h"
#include "lvgl.h"
#include "esp_lvgl_port.h"
#include "esp_log.h"

#define CHECK_MS    500

static const char *TAG = "screen";
static bool s_on = true;
static bool s_flashlight;
static int s_hold;             /* open tool views / alerts keeping the screen on */
static lv_obj_t *s_blocker;     /* swallows the touch that wakes the screen */

static void apply_locked(void)
{
    const settings_t *s = settings_get();
    if (!s_on) {
        return;
    }
    board_display_set_brightness(s_flashlight ? 255 : s->night ? SCREEN_NIGHT_BRIGHTNESS : s->brightness);
}

static void wake_locked(void)
{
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
    board_display_set_brightness(0);
    board_display_set_on(false);

    s_blocker = lv_obj_create(lv_layer_sys());
    lv_obj_remove_style_all(s_blocker);
    lv_obj_set_size(s_blocker, LV_PCT(100), LV_PCT(100));
    lv_obj_set_scrollable(s_blocker, false);
    lv_obj_set_gesture_bubble(s_blocker, false);
    lv_obj_add_event_cb(s_blocker, blocker_cb, LV_EVENT_PRESSED, NULL);
    lv_obj_add_event_cb(s_blocker, blocker_cb, LV_EVENT_RELEASED, NULL);
    lv_obj_add_event_cb(s_blocker, blocker_cb, LV_EVENT_PRESS_LOST, NULL);
    ESP_LOGI(TAG, "Ekran wygaszony");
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
