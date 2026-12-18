#include <stdio.h>
#include <string.h>
#include "ble_tools.h"
#include "ble_link.h"
#include "tool_view.h"
#include "gauge.h"
#include "ui_theme.h"
#include "freertos/FreeRTOS.h"
#include "freertos/task.h"

#define UI_MS       100
#define LOST_MS     4000

static uint8_t s_addr[6];
static volatile int8_t s_rssi;
static volatile uint32_t s_hits;
static volatile TickType_t s_last;
static uint32_t s_shown, s_rate_hits;
static int s_ticks;
static lv_obj_t *s_gauge;
static lv_timer_t *s_timer;
static void (*s_on_back)(void);

static void on_adv(const ble_link_adv_t *a)
{
    if (!a->scan_rsp && memcmp(a->addr, s_addr, 6) == 0) {
        s_rssi = a->rssi;
        s_last = xTaskGetTickCount();
        s_hits++;
    }
}

static void ui_cb(lv_timer_t *t)
{
    const uint32_t hits = s_hits;
    if (hits != s_shown) {
        s_shown = hits;
        gauge_set(s_gauge, s_rssi, true);
    } else if (xTaskGetTickCount() - s_last > pdMS_TO_TICKS(LOST_MS)) {
        gauge_set(s_gauge, 0, false);
    }
    if (++s_ticks >= 1000 / UI_MS) {
        char status[40];
        snprintf(status, sizeof(status), "%02X:%02X:%02X:%02X:%02X:%02X  ::  %lu/S", s_addr[5], s_addr[4], s_addr[3],
                 s_addr[2], s_addr[1], s_addr[0], (unsigned long)(hits - s_rate_hits));
        tool_view_set_status(status);
        s_rate_hits = hits;
        s_ticks = 0;
    }
}

static void on_close(void)
{
    ble_link_scan_unsubscribe(on_adv);
    lv_timer_delete(s_timer);
    s_timer = NULL;
    s_gauge = NULL;
    if (s_on_back) {
        s_on_back();
    }
}

void ble_finder_open(const uint8_t addr[6], const char *name, void (*on_back)(void))
{
    memcpy(s_addr, addr, 6);
    s_on_back = on_back;
    s_hits = s_shown = s_rate_hits = 0;
    s_ticks = 0;
    s_last = xTaskGetTickCount() - pdMS_TO_TICKS(LOST_MS);
    char title[48];
    snprintf(title, sizeof(title), TR("SZUKAJ: %s", "FIND: %s"), name[0] ? name : "BLE");
    lv_obj_t *c = tool_view_open_custom(title, on_close);
    s_gauge = gauge_create(c, 250);
    lv_obj_center(s_gauge);
    if (ble_link_scan_subscribe(on_adv, false, 90) != ESP_OK) {     /* passive, max duty: many samples */
        tool_view_toast(TR("SKAN NIEDOSTĘPNY", "SCAN UNAVAILABLE"), TOOL_TOAST_ERR);
    }
    s_timer = lv_timer_create(ui_cb, UI_MS, NULL);
}
