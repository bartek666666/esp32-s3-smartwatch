#include <stdio.h>
#include <string.h>
#include "wifi_tools.h"
#include "wifi_link.h"
#include "tool_view.h"
#include "gauge.h"
#include "ui_theme.h"
#include "esp_wifi.h"
#include "freertos/FreeRTOS.h"
#include "freertos/task.h"

#define UI_MS           100
#define LOST_MS         2500    /* no beacon for this long = out of range */

static uint8_t s_bssid[6];
static uint8_t s_channel;
static volatile int8_t s_rssi;
static volatile uint32_t s_hits;        /* beacons heard (written by the WiFi task) */
static volatile TickType_t s_last;
static uint32_t s_shown_hits, s_rate_hits;
static int s_rate_ticks;
static lv_obj_t *s_gauge;
static lv_timer_t *s_timer;
static void (*s_on_back)(void);

/* WiFi task: beacons / probe responses of our BSSID (802.11 header: addr3 = BSSID at offset 16) */
static void rx_cb(void *buf, wifi_promiscuous_pkt_type_t type)
{
    const wifi_promiscuous_pkt_t *p = buf;
    const uint8_t fc = p->payload[0];
    if ((fc == 0x80 || fc == 0x50) && p->rx_ctrl.sig_len >= 24 && memcmp(p->payload + 16, s_bssid, 6) == 0) {
        s_rssi = p->rx_ctrl.rssi;
        s_last = xTaskGetTickCount();
        s_hits++;
    }
}

static void ui_cb(lv_timer_t *t)
{
    const uint32_t hits = s_hits;
    if (hits != s_shown_hits) {
        s_shown_hits = hits;
        gauge_set(s_gauge, s_rssi, true);
    } else if (xTaskGetTickCount() - s_last > pdMS_TO_TICKS(LOST_MS)) {
        gauge_set(s_gauge, 0, false);
    }
    if (++s_rate_ticks >= 1000 / UI_MS) {
        char status[48];
        snprintf(status, sizeof(status), wifi_link_promisc_active() ? "CH %u  ::  %lu BEACON/S" : "CH %u  ::  START...",
                 s_channel, (unsigned long)(hits - s_rate_hits));
        tool_view_set_status(status);
        s_rate_hits = hits;
        s_rate_ticks = 0;
    }
}

static void on_close(void)
{
    wifi_link_promisc_stop();
    lv_timer_delete(s_timer);
    s_timer = NULL;
    s_gauge = NULL;
    if (s_on_back) {
        s_on_back();
    }
}

void ap_finder_open(const uint8_t bssid[6], const char *ssid, uint8_t channel, void (*on_back)(void))
{
    memcpy(s_bssid, bssid, 6);
    s_channel = channel;
    s_on_back = on_back;
    s_hits = s_shown_hits = s_rate_hits = 0;
    s_rate_ticks = 0;
    s_last = xTaskGetTickCount() - pdMS_TO_TICKS(LOST_MS);

    char title[48];
    snprintf(title, sizeof(title), TR("SZUKAJ: %s", "FIND: %s"), ssid[0] ? ssid : "<ukryta>");
    lv_obj_t *c = tool_view_open_custom(title, on_close);
    s_gauge = gauge_create(c, 250);
    lv_obj_center(s_gauge);
    tool_view_set_status("START...");
    if (wifi_link_promisc_start(WIFI_PROMIS_FILTER_MASK_MGMT, channel, rx_cb) != ESP_OK) {
        tool_view_toast(TR("WIFI ZAJĘTE", "WIFI BUSY"), TOOL_TOAST_ERR);
    }
    s_timer = lv_timer_create(ui_cb, UI_MS, NULL);
}
