#include <stdio.h>
#include <string.h>
#include "wifi_scan.h"
#include "wifi_link.h"
#include "tool_view.h"
#include "ring_kb.h"
#include "ui_theme.h"
#include "esp_heap_caps.h"
#include "esp_lvgl_port.h"
#include "freertos/FreeRTOS.h"
#include "freertos/task.h"

#define MAX_APS         30
#define PERIOD_MS       5000
#define ROW_W           340
#define RSSI_MIN        (-95)
#define RSSI_MAX        (-35)

static lv_obj_t *s_list;                /* NULL = view closed */
static bool s_running;                  /* both guarded by the LVGL lock */
static TaskHandle_t s_task;
static wifi_ap_record_t *s_aps;         /* PSRAM; written by the task, read under the LVGL lock */
static uint16_t s_count;
static uint32_t s_scans;
static char s_target[33];               /* network being joined */
static char s_pass[65];
static bool s_use_known;                /* join with the stored password */
static bool s_joining;

static void show_status(void)
{
    char status[64];
    snprintf(status, sizeof(status), "SIECI: %u  ::  SKAN #%lu", s_count, (unsigned long)s_scans);
    tool_view_set_status(status);
}

static void ask_password(void);
static void refresh(void);

static void join_task(void *arg)
{
    const bool known = s_use_known;
    const esp_err_t err = known ? wifi_link_join_known(s_target) : wifi_link_join(s_target, s_pass);
    memset(s_pass, 0, sizeof(s_pass));
    lvgl_port_lock(0);
    s_joining = false;
    if (s_list) {
        char msg[96];
        if (err == ESP_OK) {
            snprintf(msg, sizeof(msg), "POŁĄCZONO\n%s\n%s", s_target,
                     wifi_link_last_ntp() ? "ZAPISANO, CZAS OK" : "ZAPISANO");
            tool_view_toast(msg, TOOL_TOAST_OK);
            refresh();                                  /* the star appears */
        } else if (err == ESP_ERR_INVALID_ARG) {
            tool_view_toast("ZŁE HASŁO", TOOL_TOAST_ERR);
            if (known) {
                ask_password();                         /* the password may have changed */
            }
        } else {
            tool_view_toast(err == ESP_ERR_NOT_FOUND ? "BRAK SIECI" : "BRAK ODPOWIEDZI", TOOL_TOAST_ERR);
        }
    }
    lvgl_port_unlock();
    vTaskDelete(NULL);
}

static void start_join(bool use_known)
{
    char msg[64];
    snprintf(msg, sizeof(msg), "ŁĄCZENIE\n%s", s_target);
    tool_view_toast(msg, TOOL_TOAST_BUSY);
    s_use_known = use_known;
    s_joining = true;
    xTaskCreate(join_task, "wifi_join", 4096, NULL, 3, NULL);
}

static void password_cb(const char *text, void *user)
{
    if (text && s_list) {
        strlcpy(s_pass, text, sizeof(s_pass));
        start_join(false);
    }
}

static void ask_password(void)
{
    char title[48];
    snprintf(title, sizeof(title), "HASŁO: %s", s_target);
    ring_kb_open(title, "", 63, password_cb, NULL);
}

/* Tap: known / open network connects at once, otherwise asks; long press always asks (new password) */
static void row_event_cb(lv_event_t *e)
{
    const wifi_ap_record_t *ap = &s_aps[(int)(intptr_t)lv_event_get_user_data(e)];
    if (s_joining || !ap->ssid[0]) {
        return;
    }
    strlcpy(s_target, (const char *)ap->ssid, sizeof(s_target));
    if (lv_event_get_code(e) == LV_EVENT_LONG_PRESSED) {
        ask_password();
    } else if (wifi_link_is_known(s_target)) {
        start_join(true);
    } else if (ap->authmode == WIFI_AUTH_OPEN) {
        s_pass[0] = '\0';
        start_join(false);
    } else {
        ask_password();
    }
}

static const char *auth_name(wifi_auth_mode_t a)
{
    switch (a) {
    case WIFI_AUTH_OPEN: return "OPEN";
    case WIFI_AUTH_WEP: return "WEP";
    case WIFI_AUTH_WPA_PSK: return "WPA";
    case WIFI_AUTH_WPA2_PSK: case WIFI_AUTH_WPA_WPA2_PSK: return "WPA2";
    case WIFI_AUTH_WPA2_ENTERPRISE: case WIFI_AUTH_WPA3_ENTERPRISE: return "ENT";
    case WIFI_AUTH_WPA3_PSK: case WIFI_AUTH_WPA2_WPA3_PSK: return "WPA3";
    case WIFI_AUTH_OWE: return "OWE";
    default: return "?";
    }
}

static void add_row(int idx)
{
    const wifi_ap_record_t *ap = &s_aps[idx];
    const bool open = ap->authmode == WIFI_AUTH_OPEN;
    lv_obj_t *row = lv_obj_create(s_list);
    lv_obj_remove_style_all(row);
    lv_obj_set_size(row, ROW_W, 46);
    lv_obj_set_style_bg_color(row, ui_pal.secondary, LV_STATE_PRESSED);
    lv_obj_set_style_bg_opa(row, 50, LV_STATE_PRESSED);
    lv_obj_add_event_cb(row, row_event_cb, LV_EVENT_SHORT_CLICKED, (void *)(intptr_t)idx);   /* tap = connect */
    lv_obj_add_event_cb(row, row_event_cb, LV_EVENT_LONG_PRESSED, (void *)(intptr_t)idx);
    lv_obj_set_scrollable(row, false);

    lv_obj_t *name = ui_theme_label(row, &font_hud_18, open ? ui_pal.main : ui_pal.secondary, "");
    if (!ap->ssid[0]) {
        lv_label_set_text(name, "<ukryta>");
    } else {
        lv_label_set_text_fmt(name, "%s%s", wifi_link_is_known((const char *)ap->ssid) ? LV_SYMBOL_OK " " : "",
                              (const char *)ap->ssid);
    }
    lv_label_set_long_mode(name, LV_LABEL_LONG_MODE_DOTS);
    lv_obj_set_width(name, ROW_W - 80);
    lv_obj_align(name, LV_ALIGN_TOP_LEFT, 0, 0);

    lv_obj_t *rssi = ui_theme_label(row, &font_hud_18, ui_pal.secondary, "");
    lv_label_set_text_fmt(rssi, "%d dBm", ap->rssi);
    lv_obj_align(rssi, LV_ALIGN_TOP_RIGHT, 0, 0);

    lv_obj_t *bar = lv_bar_create(row);
    lv_obj_remove_style_all(bar);
    lv_obj_set_size(bar, 150, 6);
    lv_bar_set_range(bar, RSSI_MIN, RSSI_MAX);
    lv_bar_set_value(bar, ap->rssi < RSSI_MIN ? RSSI_MIN : ap->rssi, LV_ANIM_OFF);
    lv_obj_set_style_bg_color(bar, ui_pal.secondary, LV_PART_MAIN);
    lv_obj_set_style_bg_opa(bar, 40, LV_PART_MAIN);
    lv_obj_set_style_bg_color(bar, open ? ui_pal.main : ui_pal.secondary, LV_PART_INDICATOR);
    lv_obj_set_style_bg_opa(bar, LV_OPA_COVER, LV_PART_INDICATOR);
    lv_obj_align(bar, LV_ALIGN_BOTTOM_LEFT, 0, -6);

    lv_obj_t *info = ui_theme_label(row, &font_hud_18, open ? ui_pal.main : ui_pal.secondary, "");
    lv_label_set_text_fmt(info, "CH %u  %s", ap->primary, auth_name(ap->authmode));
    lv_obj_set_style_text_opa(info, open ? LV_OPA_COVER : 170, 0);
    lv_obj_align(info, LV_ALIGN_BOTTOM_RIGHT, 0, 0);
}

static void refresh(void)
{
    const int32_t y = lv_obj_get_scroll_y(s_list);
    lv_obj_clean(s_list);
    for (int i = 0; i < s_count; i++) {
        add_row(i);
    }
    lv_obj_update_layout(s_list);
    lv_obj_scroll_to_y(s_list, y, LV_ANIM_OFF);

    show_status();
}

/* Under the LVGL lock: ends the task if the view was closed */
static void exit_if_closed(void)
{
    if (!s_running) {
        s_task = NULL;                              /* a new open() starts a fresh task */
        lvgl_port_unlock();
        vTaskDelete(NULL);
    }
}

static void scan_task(void *arg)
{
    static wifi_ap_record_t buf[MAX_APS];           /* scan here, copy under the lock */
    for (;;) {
        lvgl_port_lock(0);
        exit_if_closed();
        lvgl_port_unlock();

        uint16_t n = MAX_APS;
        wifi_link_scan(buf, &n);

        lvgl_port_lock(0);
        exit_if_closed();
        memcpy(s_aps, buf, n * sizeof(buf[0]));
        s_count = n;
        s_scans++;
        refresh();
        lvgl_port_unlock();

        ulTaskNotifyTake(pdTRUE, pdMS_TO_TICKS(PERIOD_MS));     /* close() wakes us up early */
    }
}

static void on_close(void)
{
    s_running = false;
    s_list = NULL;
    if (s_task) {
        xTaskNotifyGive(s_task);
    }
}

void wifi_scan_open(void)
{
    if (!s_aps) {
        s_aps = heap_caps_malloc(MAX_APS * sizeof(wifi_ap_record_t), MALLOC_CAP_SPIRAM);
    }
    s_list = tool_view_open("WIFI SKAN", on_close);
    tool_view_set_status("SKANOWANIE...");
    s_count = 0;
    s_scans = 0;
    s_running = true;
    if (!s_task) {
        xTaskCreate(scan_task, "wifi_scan", 4096, NULL, 3, &s_task);
    }
}
