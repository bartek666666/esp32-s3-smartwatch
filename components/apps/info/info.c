#include <stdio.h>
#include <time.h>
#include "info.h"
#include "ui_theme.h"
#include "board_battery.h"
#include "board_touch.h"
#include "time_service.h"
#include "qmi8658.h"
#include "gadgetbridge.h"
#include "wifi_link.h"
#include "esp_app_desc.h"
#include "esp_heap_caps.h"
#include "esp_timer.h"

#define ONE_G       9.807f
#define ROW_W       330
#define BAT_PERIOD  5       /* seconds between battery reads */

enum { ROW_BAT, ROW_TIME, ROW_RTC, ROW_BLE, ROW_IMU, ROW_MEM, ROW_TOUCH, ROW_UPTIME, ROW_FW, ROW_CNT };
static const char *const ROW_KEYS_PL[ROW_CNT] = {"BAT", "CZAS", "RTC", "BLE", "IMU", "PAMIĘĆ", "DOTYK", "UPTIME", "FW"};
static const char *const ROW_KEYS_EN[ROW_CNT] = {"BAT", "TIME", "RTC", "BLE", "IMU", "MEMORY", "TOUCH", "UPTIME", "FW"};
#define ROW_KEYS (ui_lang_en() ? ROW_KEYS_EN : ROW_KEYS_PL)

static lv_obj_t *s_val[ROW_CNT];
static lv_timer_t *s_timer;
static uint32_t s_ticks;

static void update(lv_timer_t *t)
{
    if (s_ticks++ % BAT_PERIOD == 0) {
        const uint32_t mv = board_battery_mv();
        lv_label_set_text_fmt(s_val[ROW_BAT], "%lu.%02lu V  %u%%", (unsigned long)(mv / 1000),
                              (unsigned long)(mv % 1000 / 10), board_battery_percent(mv));
    }

    const time_t now = time(NULL);
    struct tm local;
    localtime_r(&now, &local);
    char zone[8];
    strftime(zone, sizeof(zone), "%Z", &local);
    const int64_t ntp = wifi_link_last_ntp();
    if (ntp) {
        lv_label_set_text_fmt(s_val[ROW_TIME], "%s  %s  NTP %lld MIN", time_service_is_valid() ? TR("OK", "OK") : TR("NIEWAŻNY", "INVALID"), zone,
                              (long long)((now - ntp) / 60));
    } else {
        lv_label_set_text_fmt(s_val[ROW_TIME], "%s  %s", time_service_is_valid() ? TR("OK", "OK") : TR("NIEWAŻNY", "INVALID"), zone);
    }

    const int32_t diff = time_service_last_resync_diff();
    if (diff == INT32_MIN) {
        lv_label_set_text(s_val[ROW_RTC], TR("SYNC: jeszcze nie", "SYNC: not yet"));
    } else {
        lv_label_set_text_fmt(s_val[ROW_RTC], TR("SYNC: %+ld s", "SYNC: %+ld s"), (long)diff);
    }

    const int64_t gb_sync = gadgetbridge_last_time_sync();
    if (!gadgetbridge_connected()) {
        lv_label_set_text(s_val[ROW_BLE], TR("REKLAMA", "ADVERTISING"));
    } else if (gb_sync) {
        lv_label_set_text_fmt(s_val[ROW_BLE], TR("GB, CZAS %lld MIN TEMU", "GB, TIME %lld MIN AGO"), (long long)((now - gb_sync) / 60));
    } else {
        lv_label_set_text(s_val[ROW_BLE], TR("GB POŁĄCZONY", "GB CONNECTED"));
    }

    if (qmi8658_is_ready()) {
        float acc[3], gyro[3];
        qmi8658_read_xyz(acc, gyro);
        lv_label_set_text_fmt(s_val[ROW_IMU], "%.2f %.2f %.2f g", acc[0] / ONE_G, acc[1] / ONE_G, acc[2] / ONE_G);
    } else {
        lv_label_set_text(s_val[ROW_IMU], TR("KALIBRACJA", "CALIBRATING"));
    }

    lv_label_set_text_fmt(s_val[ROW_MEM], "%u K / %u K", (unsigned)(heap_caps_get_free_size(MALLOC_CAP_INTERNAL) / 1024),
                          (unsigned)(heap_caps_get_free_size(MALLOC_CAP_SPIRAM) / 1024));
    lv_label_set_text_fmt(s_val[ROW_TOUCH], TR("błędy: %lu", "errors: %lu"), (unsigned long)board_touch_err_count());

    const uint32_t up = (uint32_t)(esp_timer_get_time() / 1000000);
    lv_label_set_text_fmt(s_val[ROW_UPTIME], "%lu:%02lu:%02lu", (unsigned long)(up / 3600),
                          (unsigned long)(up / 60 % 60), (unsigned long)(up % 60));
}

static void info_create(lv_obj_t *root)
{
    ui_theme_bg_create(root, NULL, NULL);

    lv_obj_t *title = ui_theme_label(root, &font_hud_24, ui_pal.main, "// SYSTEM");
    lv_obj_align(title, LV_ALIGN_TOP_MID, 0, 42);

    lv_obj_t *col = lv_obj_create(root);
    lv_obj_remove_style_all(col);
    lv_obj_set_size(col, ROW_W, LV_SIZE_CONTENT);
    lv_obj_set_flex_flow(col, LV_FLEX_FLOW_COLUMN);
    lv_obj_set_style_pad_row(col, 6, 0);
    lv_obj_align(col, LV_ALIGN_CENTER, 0, 14);
    lv_obj_set_clickable(col, false);
    lv_obj_set_scrollable(col, false);

    for (int i = 0; i < ROW_CNT; i++) {
        lv_obj_t *row = lv_obj_create(col);
        lv_obj_remove_style_all(row);
        lv_obj_set_size(row, ROW_W, 30);
        lv_obj_set_style_border_side(row, LV_BORDER_SIDE_BOTTOM, 0);
        lv_obj_set_style_border_width(row, 1, 0);
        lv_obj_set_style_border_color(row, ui_pal.main, 0);
        lv_obj_set_style_border_opa(row, 90, 0);
        lv_obj_set_clickable(row, false);
        lv_obj_set_scrollable(row, false);

        lv_obj_t *key = ui_theme_label(row, &font_hud_18, ui_pal.main, ROW_KEYS[i]);
        lv_obj_align(key, LV_ALIGN_LEFT_MID, 0, 0);
        s_val[i] = ui_theme_label(row, &font_hud_18, ui_pal.secondary, "...");
        lv_obj_align(s_val[i], LV_ALIGN_RIGHT_MID, 0, 0);
    }
    lv_label_set_text(s_val[ROW_FW], esp_app_get_description()->version);

    s_timer = lv_timer_create(update, 1000, NULL);
    lv_timer_pause(s_timer);
}

static void info_show(void)
{
    s_ticks = 0;
    update(s_timer);
    lv_timer_resume(s_timer);
}

static void info_hide(void)
{
    lv_timer_pause(s_timer);
}

static void info_destroy(void)
{
    lv_timer_delete(s_timer);
    s_timer = NULL;
}

const app_t info_app = {
    .name = "Info",
    .on_create = info_create,
    .on_show = info_show,
    .on_hide = info_hide,
    .on_destroy = info_destroy,
};
