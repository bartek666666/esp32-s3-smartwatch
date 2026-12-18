#include <stdio.h>
#include <string.h>
#include "ble_tools.h"
#include "ble_decode.h"
#include "ble_link.h"
#include "tool_view.h"
#include "ui_theme.h"
#include "notifications.h"
#include "nvs.h"
#include "esp_log.h"
#include "freertos/FreeRTOS.h"
#include "freertos/task.h"

#define MAX_TRK         20
#define GAP_MS          (5 * 60 * 1000)     /* silent longer = gone (next sighting starts anew) */
#define ALERT_MS        (15 * 60 * 1000)    /* around for longer = "following you" */
#define CHECK_MS        10000
#define BG_DUTY         10                  /* % - passive background scan */
#define ROW_W           340

typedef struct {
    uint8_t addr[6];
    ble_tracker_t kind;
    int8_t rssi;
    TickType_t first, last;
    bool alerted;
} trk_t;

static const char *TAG = "trk";
static trk_t s_trk[MAX_TRK];
static int s_cnt;
static portMUX_TYPE s_lock = portMUX_INITIALIZER_UNLOCKED;
static bool s_bg;                       /* background mode (NVS) */
static bool s_view;                     /* view open */
static TaskHandle_t s_task;
static volatile bool s_save_pending;
static lv_obj_t *s_list, *s_bg_btn;
static lv_timer_t *s_timer;

/* NimBLE host task */
static void on_adv(const ble_link_adv_t *a)
{
    if (a->scan_rsp) {
        return;
    }
    const ble_tracker_t kind = ble_tracker_kind(a->data, a->len);
    if (kind == BLE_TRACKER_NONE) {
        return;
    }
    const TickType_t now = xTaskGetTickCount();
    portENTER_CRITICAL(&s_lock);
    int i = 0;
    while (i < s_cnt && memcmp(s_trk[i].addr, a->addr, 6) != 0) {
        i++;
    }
    if (i == s_cnt) {
        if (s_cnt == MAX_TRK) {
            i = -1;                     /* full: ignore until something expires */
        } else {
            s_cnt++;
            memcpy(s_trk[i].addr, a->addr, 6);
            s_trk[i].first = now;
            s_trk[i].alerted = false;
        }
    }
    if (i >= 0) {
        s_trk[i].kind = kind;
        s_trk[i].rssi = a->rssi;
        s_trk[i].last = now;
    }
    portEXIT_CRITICAL(&s_lock);
}

/* Scan mode: active + faster with the view open, passive + slow in the background, off otherwise */
static void apply_scan(void)
{
    if (s_view) {
        ble_link_scan_subscribe(on_adv, true, 40);
    } else if (s_bg) {
        ble_link_scan_subscribe(on_adv, false, BG_DUTY);
    } else {
        ble_link_scan_unsubscribe(on_adv);
    }
}

/* Expire, raise alerts, save the setting - in its own task (INTERNAL stack: NVS) */
static void task(void *arg)
{
    while (!ble_link_ready()) {
        vTaskDelay(pdMS_TO_TICKS(500));
    }
    apply_scan();
    for (;;) {
        ulTaskNotifyTake(pdTRUE, pdMS_TO_TICKS(CHECK_MS));
        if (s_save_pending) {
            s_save_pending = false;
            nvs_handle_t h;
            if (nvs_open("tools", NVS_READWRITE, &h) == ESP_OK) {
                nvs_set_u8(h, "trk_bg", s_bg);
                nvs_commit(h);
                nvs_close(h);
            }
        }
        const TickType_t now = xTaskGetTickCount();
        trk_t alert = {0};
        bool raise = false;
        portENTER_CRITICAL(&s_lock);
        for (int i = 0; i < s_cnt;) {
            trk_t *t = &s_trk[i];
            if (now - t->last > pdMS_TO_TICKS(GAP_MS)) {
                *t = s_trk[--s_cnt];
                continue;
            }
            /* a Find My tag near its owner (short payload) is normal - only separated ones count */
            if (!raise && !t->alerted && t->kind != BLE_TRACKER_FINDMY && now - t->first > pdMS_TO_TICKS(ALERT_MS)) {
                t->alerted = true;
                alert = *t;
                raise = true;
            }
            i++;
        }
        portEXIT_CRITICAL(&s_lock);
        if (raise) {
            char title[48], text[96];
            snprintf(title, sizeof(title), TR("%s obok od 15 min", "%s nearby for 15 min"), ble_tracker_name(alert.kind));
            snprintf(text, sizeof(text), "Ten sam tracker jest przy Tobie od kwadransa.\n%02X:%02X:%02X:%02X:%02X:%02X  %d dBm",
                     alert.addr[5], alert.addr[4], alert.addr[3], alert.addr[2], alert.addr[1], alert.addr[0],
                     alert.rssi);
            ESP_LOGW(TAG, "%s", title);
            notif_add(NOTIF_TYPE_OTHER, TR("TRACKERY", "TRACKERS"), title, text);
        }
    }
}

void trackers_init(void)
{
    nvs_handle_t h;
    uint8_t bg = 0;
    if (nvs_open("tools", NVS_READONLY, &h) == ESP_OK) {
        nvs_get_u8(h, "trk_bg", &bg);
        nvs_close(h);
    }
    s_bg = bg;
    xTaskCreate(task, "trackers", 3072, NULL, 3, &s_task);
}

/* ---------- view ---------- */

static void add_row(const trk_t *t, TickType_t now)
{
    lv_obj_t *row = lv_obj_create(s_list);
    lv_obj_remove_style_all(row);
    lv_obj_set_size(row, ROW_W, 46);
    lv_obj_set_clickable(row, false);
    lv_obj_set_scrollable(row, false);
    const bool warn = t->kind != BLE_TRACKER_FINDMY;
    lv_obj_t *n = ui_theme_label(row, &font_hud_18, warn ? ui_pal.main : ui_pal.secondary, ble_tracker_name(t->kind));
    lv_obj_align(n, LV_ALIGN_TOP_LEFT, 0, 0);
    lv_obj_t *r = ui_theme_label(row, &font_hud_18, ui_pal.secondary, "");
    lv_label_set_text_fmt(r, "%d dBm", t->rssi);
    lv_obj_align(r, LV_ALIGN_TOP_RIGHT, 0, 0);
    lv_obj_t *i = ui_theme_label(row, &font_hud_18, ui_pal.secondary, "");
    lv_label_set_text_fmt(i, TR("od %lu min  ::  %02X:%02X:%02X:%02X:%02X:%02X", "for %lu min  ::  %02X:%02X:%02X:%02X:%02X:%02X"),
                          (unsigned long)((now - t->first) / pdMS_TO_TICKS(60000)), t->addr[5], t->addr[4], t->addr[3],
                          t->addr[2], t->addr[1], t->addr[0]);
    lv_obj_set_style_text_opa(i, 170, 0);
    lv_obj_align(i, LV_ALIGN_BOTTOM_LEFT, 0, 0);
}

static void refresh_cb(lv_timer_t *timer)
{
    trk_t snap[MAX_TRK];
    portENTER_CRITICAL(&s_lock);
    const int n = s_cnt;
    memcpy(snap, s_trk, n * sizeof(trk_t));
    portEXIT_CRITICAL(&s_lock);
    const TickType_t now = xTaskGetTickCount();
    lv_obj_clean(s_list);
    for (int i = 0; i < n; i++) {
        add_row(&snap[i], now);
    }
    char status[48];
    snprintf(status, sizeof(status), n ? TR("TRACKERÓW: %d", "TRACKERS: %d") : TR("BRAK TRACKERÓW W POBLIŻU", "NO TRACKERS NEARBY"), n);
    tool_view_set_status(status);
}

static void show_bg(void)
{
    lv_label_set_text(lv_obj_get_child(s_bg_btn, 0), s_bg ? TR("TŁO: WŁ", "BG: ON") : TR("TŁO: WYŁ", "BG: OFF"));
}

static void act_bg(void)
{
    s_bg = !s_bg;
    s_save_pending = true;
    xTaskNotifyGive(s_task);            /* NVS write in the tracker task */
    show_bg();
}

static void on_close(void)
{
    s_view = false;
    apply_scan();
    lv_timer_delete(s_timer);
    s_timer = NULL;
    s_list = NULL;
}

void trackers_open(void)
{
    s_list = tool_view_open(TR("TRACKERY", "TRACKERS"), on_close);
    s_bg_btn = tool_view_add_action(TR("TŁO", "BG"), act_bg);
    show_bg();
    s_view = true;
    apply_scan();
    refresh_cb(NULL);
    s_timer = lv_timer_create(refresh_cb, 1000, NULL);
}
