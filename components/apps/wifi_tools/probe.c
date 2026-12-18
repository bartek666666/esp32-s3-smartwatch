#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include "wifi_tools.h"
#include "sniff.h"
#include "wifi_link.h"
#include "tool_view.h"
#include "ui_theme.h"
#include "sd_store.h"
#include "oui.h"
#include "esp_wifi.h"
#include "esp_heap_caps.h"
#include "freertos/FreeRTOS.h"
#include "freertos/queue.h"
#include "freertos/task.h"

#define DWELL_MS        300
#define UI_MS           1000
#define MAX_CLIENTS     50
#define MAX_SSIDS       4
#define ROW_W           340

typedef struct {
    uint8_t mac[6];
    int8_t rssi;
    char ssid[33];
} probe_t;

typedef struct {
    uint8_t mac[6];
    int8_t rssi;
    char vendor[24];
    char ssid[MAX_SSIDS][33];
    int ssid_cnt;
    uint32_t count;
    TickType_t last;
} client_t;

static QueueHandle_t s_queue;           /* WiFi task -> UI */
static client_t *s_clients;             /* PSRAM, LVGL task only */
static int s_client_cnt;
static uint32_t s_total;
static lv_obj_t *s_list;
static lv_timer_t *s_hop, *s_ui;

/* WiFi task: probe request with a non-empty SSID (tagged parameters start at offset 24) */
static void rx_cb(void *buf, wifi_promiscuous_pkt_type_t type)
{
    const wifi_promiscuous_pkt_t *p = buf;
    if (p->payload[0] != FC_PROBE_REQ || p->rx_ctrl.sig_len < 26) {
        return;
    }
    const uint8_t *ie = p->payload + 24;
    const uint8_t len = ie[1];
    if (ie[0] != 0 || len == 0 || len > 32 || 26 + len > p->rx_ctrl.sig_len) {
        return;                         /* wildcard probe or malformed */
    }
    probe_t pr = {.rssi = p->rx_ctrl.rssi};
    memcpy(pr.mac, p->payload + 10, 6);
    memcpy(pr.ssid, ie + 2, len);
    pr.ssid[len] = '\0';
    xQueueSend(s_queue, &pr, 0);
}

static void merge(const probe_t *pr)
{
    s_total++;
    client_t *c = NULL;
    for (int i = 0; i < s_client_cnt; i++) {
        if (memcmp(s_clients[i].mac, pr->mac, 6) == 0) {
            c = &s_clients[i];
            break;
        }
    }
    if (!c) {
        if (s_client_cnt == MAX_CLIENTS) {
            int oldest = 0;
            for (int i = 1; i < s_client_cnt; i++) {
                if (s_clients[i].last < s_clients[oldest].last) {
                    oldest = i;
                }
            }
            c = &s_clients[oldest];
        } else {
            c = &s_clients[s_client_cnt++];
        }
        memset(c, 0, sizeof(*c));
        memcpy(c->mac, pr->mac, 6);
        oui_lookup(c->mac, c->vendor, sizeof(c->vendor));
    }
    c->rssi = pr->rssi;
    c->last = xTaskGetTickCount();
    c->count++;
    for (int i = 0; i < c->ssid_cnt; i++) {
        if (strcmp(c->ssid[i], pr->ssid) == 0) {
            return;
        }
    }
    if (c->ssid_cnt < MAX_SSIDS) {
        strcpy(c->ssid[c->ssid_cnt++], pr->ssid);
    }
}

static int by_last(const void *a, const void *b)
{
    const client_t *x = a, *y = b;
    return (y->last > x->last) - (y->last < x->last);
}

static void add_row(const client_t *c)
{
    lv_obj_t *row = lv_obj_create(s_list);
    lv_obj_remove_style_all(row);
    lv_obj_set_size(row, ROW_W, 46);
    lv_obj_set_clickable(row, false);
    lv_obj_set_scrollable(row, false);

    char mac[18], head[48];
    sniff_fmt_mac(c->mac, mac);
    snprintf(head, sizeof(head), "%s%s%s", c->vendor[0] ? c->vendor : mac, c->vendor[0] ? "  " : "",
             c->vendor[0] ? mac + 9 : "");
    lv_obj_t *n = ui_theme_label(row, &font_hud_18, strcmp(c->vendor, TR("LOSOWY", "RANDOM")) ? ui_pal.main : ui_pal.secondary, head);
    lv_label_set_long_mode(n, LV_LABEL_LONG_MODE_DOTS);
    lv_obj_set_width(n, ROW_W - 80);
    lv_obj_align(n, LV_ALIGN_TOP_LEFT, 0, 0);
    lv_obj_t *r = ui_theme_label(row, &font_hud_18, ui_pal.secondary, "");
    lv_label_set_text_fmt(r, "%d dBm", c->rssi);
    lv_obj_align(r, LV_ALIGN_TOP_RIGHT, 0, 0);

    char ssids[MAX_SSIDS * 35] = "";
    for (int i = 0; i < c->ssid_cnt; i++) {
        if (i) {
            strcat(ssids, ", ");
        }
        strcat(ssids, c->ssid[i]);
    }
    lv_obj_t *s = ui_theme_label(row, &font_hud_18, ui_pal.secondary, ssids);
    lv_label_set_long_mode(s, LV_LABEL_LONG_MODE_DOTS);
    lv_obj_set_width(s, ROW_W);
    lv_obj_set_style_text_opa(s, 190, 0);
    lv_obj_align(s, LV_ALIGN_BOTTOM_LEFT, 0, 0);
}

static void ui_cb(lv_timer_t *t)
{
    probe_t pr;
    while (xQueueReceive(s_queue, &pr, 0) == pdTRUE) {
        merge(&pr);
    }
    qsort(s_clients, s_client_cnt, sizeof(client_t), by_last);     /* most recently heard first */
    const int32_t y = lv_obj_get_scroll_y(s_list);
    lv_obj_clean(s_list);
    for (int i = 0; i < s_client_cnt; i++) {
        add_row(&s_clients[i]);
    }
    lv_obj_update_layout(s_list);
    lv_obj_scroll_to_y(s_list, y, LV_ANIM_OFF);
    char status[48];
    snprintf(status, sizeof(status), TR("CH %u  ::  URZĄDZEŃ %d  ::  PROBE %lu", "CH %u  ::  DEVICES %d  ::  PROBE %lu"), sniff_hop_channel(), s_client_cnt,
             (unsigned long)s_total);
    tool_view_set_status(status);
}

static void act_save(void)
{
    char path[48];
    FILE *f = sd_store_csv_open("probe", "mac,producent,rssi,zapytania,szukane_sieci", path);
    if (!f) {
        tool_view_toast(TR("BRAK KARTY SD", "NO SD CARD"), TOOL_TOAST_ERR);
        return;
    }
    for (int i = 0; i < s_client_cnt; i++) {
        const client_t *c = &s_clients[i];
        char mac[18];
        sniff_fmt_mac(c->mac, mac);
        fprintf(f, "%s,\"%s\",%d,%lu,\"", mac, c->vendor, c->rssi, (unsigned long)c->count);
        for (int j = 0; j < c->ssid_cnt; j++) {
            fprintf(f, "%s%s", j ? ";" : "", c->ssid[j]);
        }
        fprintf(f, "\"\n");
    }
    fclose(f);
    char msg[80];
    snprintf(msg, sizeof(msg), TR("ZAPISANO %d\n%s", "SAVED %d\n%s"), s_client_cnt, path);
    tool_view_toast(msg, TOOL_TOAST_OK);
}

static void on_close(void)
{
    wifi_link_promisc_stop();
    lv_timer_delete(s_hop);
    lv_timer_delete(s_ui);
    s_hop = s_ui = NULL;
    s_list = NULL;
}

void probe_open(void)
{
    if (!s_clients) {
        s_clients = heap_caps_calloc(MAX_CLIENTS, sizeof(client_t), MALLOC_CAP_SPIRAM);
        s_queue = xQueueCreate(32, sizeof(probe_t));
    }
    xQueueReset(s_queue);
    s_client_cnt = 0;
    s_total = 0;
    s_list = tool_view_open("PROBE", on_close);
    tool_view_add_action(TR("ZAPIS", "SAVE"), act_save);
    tool_view_set_status("START...");
    if (wifi_link_promisc_start(WIFI_PROMIS_FILTER_MASK_MGMT, 1, rx_cb) != ESP_OK) {
        tool_view_toast(TR("WIFI ZAJĘTE", "WIFI BUSY"), TOOL_TOAST_ERR);
    }
    s_hop = sniff_hop_start(DWELL_MS);
    s_ui = lv_timer_create(ui_cb, UI_MS, NULL);
}
