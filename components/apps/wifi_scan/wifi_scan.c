#include <stdio.h>
#include <string.h>
#include "wifi_scan.h"
#include "wifi_link.h"
#include "tool_view.h"
#include "ring_kb.h"
#include "wifi_tools.h"
#include "sd_store.h"
#include "oui.h"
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
static wifi_ap_record_t s_detail;       /* network shown in the detail view */
static lv_obj_t *s_detail_saved;        /* TR("ZAPISANA", "SAVED") value label, NULL = detail closed */
static bool s_detail_replaced;          /* detail closed by opening the finder, not by the user */

static void show_status(void)
{
    char status[64];
    snprintf(status, sizeof(status), TR("SIECI: %u  ::  SKAN #%lu", "NETWORKS: %u  ::  SCAN #%lu"), s_count, (unsigned long)s_scans);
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
    if (tool_view_is_open()) {
        char msg[96];
        if (err == ESP_OK) {
            snprintf(msg, sizeof(msg), TR("POŁĄCZONO\n%s\n%s", "CONNECTED\n%s\n%s"), s_target,
                     wifi_link_last_ntp() ? TR("ZAPISANO, CZAS OK", "SAVED, TIME OK") : TR("ZAPISANO", "SAVED"));
            tool_view_toast(msg, TOOL_TOAST_OK);
            if (s_list) {
                refresh();                              /* the ✓ appears */
            }
            if (s_detail_saved) {
                lv_label_set_text(s_detail_saved, TR("TAK", "YES"));
            }
        } else if (err == ESP_ERR_INVALID_ARG) {
            tool_view_toast(TR("ZŁE HASŁO", "WRONG PASSWORD"), TOOL_TOAST_ERR);
            if (known) {
                ask_password();                         /* the password may have changed */
            }
        } else {
            tool_view_toast(err == ESP_ERR_NOT_FOUND ? TR("BRAK SIECI", "NETWORK NOT FOUND") : TR("BRAK ODPOWIEDZI", "NO RESPONSE"), TOOL_TOAST_ERR);
        }
    }
    lvgl_port_unlock();
    vTaskDelete(NULL);
}

static void start_join(bool use_known)
{
    char msg[64];
    snprintf(msg, sizeof(msg), TR("ŁĄCZENIE\n%s", "CONNECTING\n%s"), s_target);
    tool_view_toast(msg, TOOL_TOAST_BUSY);
    s_use_known = use_known;
    s_joining = true;
    xTaskCreate(join_task, "wifi_join", 4096, NULL, 3, NULL);
}

static void password_cb(const char *text, void *user)
{
    if (text && tool_view_is_open()) {
        strlcpy(s_pass, text, sizeof(s_pass));
        start_join(false);
    }
}

static void ask_password(void)
{
    char title[48];
    snprintf(title, sizeof(title), TR("HASŁO: %s", "PASSWORD: %s"), s_target);
    ring_kb_open(title, "", 63, password_cb, NULL);
}

/* Connect: known / open network at once, otherwise ask for the password */
static void connect_target(void)
{
    if (wifi_link_is_known(s_target)) {
        start_join(true);
    } else if (s_detail.authmode == WIFI_AUTH_OPEN) {
        s_pass[0] = '\0';
        start_join(false);
    } else {
        ask_password();
    }
}

static void open_detail(void);

/* Tap: detail view (connect / find); long press: type a new password right away */
static void row_event_cb(lv_event_t *e)
{
    const wifi_ap_record_t *ap = &s_aps[(int)(intptr_t)lv_event_get_user_data(e)];
    if (s_joining) {
        return;
    }
    s_detail = *ap;
    strlcpy(s_target, (const char *)ap->ssid, sizeof(s_target));
    if (lv_event_get_code(e) == LV_EVENT_LONG_PRESSED) {
        if (ap->ssid[0]) {
            ask_password();
        }
    } else {
        lv_async_call((lv_async_cb_t)open_detail, NULL);    /* not inside the event of a row we delete */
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
        lv_label_set_text(name, TR("<ukryta>", "<hidden>"));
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

/* ZAPIS: current list -> /sd/logi/wifi_*.csv */
static void act_save(void)
{
    char path[48];
    FILE *f = sd_store_csv_open("wifi", "ssid,bssid,kanal,rssi,zabezpieczenie,producent", path);
    if (!f) {
        tool_view_toast(TR("BRAK KARTY SD", "NO SD CARD"), TOOL_TOAST_ERR);
        return;
    }
    for (int i = 0; i < s_count; i++) {
        const wifi_ap_record_t *ap = &s_aps[i];
        char vendor[44];
        oui_lookup(ap->bssid, vendor, sizeof(vendor));
        fprintf(f, "\"%s\",%02X:%02X:%02X:%02X:%02X:%02X,%u,%d,%s,\"%s\"\n", (const char *)ap->ssid, ap->bssid[0],
                ap->bssid[1], ap->bssid[2], ap->bssid[3], ap->bssid[4], ap->bssid[5], ap->primary, ap->rssi,
                auth_name(ap->authmode), vendor);
    }
    fclose(f);
    char msg[80];
    snprintf(msg, sizeof(msg), TR("ZAPISANO %u\n%s", "SAVED %u\n%s"), s_count, path);
    tool_view_toast(msg, TOOL_TOAST_OK);
}

/* ---------- detail view ---------- */

static void detail_row(lv_obj_t *parent, const char *key, const char *val, lv_obj_t **val_out)
{
    lv_obj_t *row = lv_obj_create(parent);
    lv_obj_remove_style_all(row);
    lv_obj_set_size(row, lv_pct(100), 28);
    lv_obj_set_clickable(row, false);
    lv_obj_t *k = ui_theme_label(row, &font_hud_18, ui_pal.main, key);
    lv_obj_align(k, LV_ALIGN_LEFT_MID, 0, 0);
    lv_obj_t *v = ui_theme_label(row, &font_hud_18, ui_pal.secondary, val);
    lv_obj_align(v, LV_ALIGN_RIGHT_MID, 0, 0);
    if (val_out) {
        *val_out = v;
    }
}

static void back_to_scan(void)
{
    wifi_scan_open();
}

static void detail_on_close(void)
{
    s_detail_saved = NULL;
    if (!s_detail_replaced) {
        wifi_scan_open();                       /* ✕ / BOOT / swipe = back to the list */
    }
    s_detail_replaced = false;
}

static void act_connect(void)
{
    if (!s_joining && s_detail.ssid[0]) {
        connect_target();
    }
}

static void act_find(void)
{
    if (s_joining) {
        return;
    }
    s_detail_replaced = true;
    ap_finder_open(s_detail.bssid, (const char *)s_detail.ssid, s_detail.primary, back_to_scan);
}

static void open_detail(void)
{
    const wifi_ap_record_t *ap = &s_detail;
    lv_obj_t *c = tool_view_open_custom(ap->ssid[0] ? (const char *)ap->ssid : TR("<ukryta>", "<hidden>"), detail_on_close);
    lv_obj_set_flex_flow(c, LV_FLEX_FLOW_COLUMN);
    lv_obj_set_style_pad_hor(c, 30, 0);
    lv_obj_set_style_pad_top(c, 10, 0);
    tool_view_set_status(TR("SIEĆ", "NETWORK"));

    char buf[40];
    snprintf(buf, sizeof(buf), "%02X:%02X:%02X:%02X:%02X:%02X", ap->bssid[0], ap->bssid[1], ap->bssid[2],
             ap->bssid[3], ap->bssid[4], ap->bssid[5]);
    detail_row(c, "BSSID", buf, NULL);
    char vendor[44];
    oui_lookup(ap->bssid, vendor, sizeof(vendor));
    detail_row(c, TR("PRODUCENT", "VENDOR"), vendor[0] ? vendor : oui_available() ? "?" : TR("(brak oui.txt)", "(no oui.txt)"), NULL);
    snprintf(buf, sizeof(buf), "%u", ap->primary);
    detail_row(c, TR("KANAŁ", "CHANNEL"), buf, NULL);
    snprintf(buf, sizeof(buf), "%d dBm", ap->rssi);
    detail_row(c, TR("SYGNAŁ", "SIGNAL"), buf, NULL);
    detail_row(c, TR("ZABEZP.", "SECURITY"), auth_name(ap->authmode), NULL);
    snprintf(buf, sizeof(buf), "%s%s%s%s", ap->phy_11b ? "b" : "", ap->phy_11g ? "g" : "", ap->phy_11n ? "n" : "",
             ap->phy_11ax ? "ax" : "");
    detail_row(c, TR("TRYB", "MODE"), buf[0] ? buf : "?", NULL);
    snprintf(buf, sizeof(buf), "%.2s", ap->country.cc);
    detail_row(c, TR("KRAJ", "COUNTRY"), buf[0] ? buf : "?", NULL);
    detail_row(c, TR("ZAPISANA", "SAVED"), ap->ssid[0] && wifi_link_is_known((const char *)ap->ssid) ? TR("TAK", "YES") : TR("NIE", "NO"),
               &s_detail_saved);

    if (ap->ssid[0]) {
        tool_view_add_action(TR("POŁĄCZ", "CONNECT"), act_connect);
    }
    tool_view_add_action(TR("SZUKAJ", "FIND"), act_find);
}

void wifi_scan_open(void)
{
    if (!s_aps) {
        s_aps = heap_caps_malloc(MAX_APS * sizeof(wifi_ap_record_t), MALLOC_CAP_SPIRAM);
    }
    s_list = tool_view_open(TR("WIFI SKAN", "WIFI SCAN"), on_close);
    tool_view_add_action(TR("ZAPIS", "SAVE"), act_save);
    if (s_count) {
        refresh();                              /* back from a detail: last results at once */
    } else {
        tool_view_set_status(TR("SKANOWANIE...", "SCANNING..."));
    }
    s_running = true;
    if (!s_task) {
        xTaskCreate(scan_task, "wifi_scan", 4096, NULL, 3, &s_task);
    }
}
