#include <stdio.h>
#include <string.h>
#include <time.h>
#include "wifi_tools.h"
#include "sniff.h"
#include "wifi_link.h"
#include "tool_view.h"
#include "ui_theme.h"
#include "notifications.h"
#include "oui.h"
#include "esp_wifi.h"
#include "freertos/FreeRTOS.h"
#include "freertos/task.h"

#define DWELL_MS        200
#define WINDOW_S        5
#define DEAUTH_ALARM    10      /* deauth/disassoc frames in WINDOW_S */
#define DEAUTH_CALM     2
#define NEW_AP_ALARM    20      /* new BSSIDs in WINDOW_S (after the learning period) */
#define LEARN_S         20      /* first seconds: just learn the existing networks */
#define MAX_BSSIDS      256
#define MAX_INCIDENTS   8

typedef enum { INC_DEAUTH, INC_BEACON } inc_type_t;

static volatile uint32_t s_deauth, s_new_aps;      /* totals, written by the WiFi task */
static volatile uint8_t s_last_src[6], s_last_dst[6], s_last_ch;
static uint8_t s_bssids[MAX_BSSIDS][6];
static volatile int s_bssid_cnt;
static uint32_t s_hist_deauth[WINDOW_S], s_hist_new[WINDOW_S];
static uint32_t s_prev_deauth, s_prev_new;
static int s_sec;
static bool s_deauth_active, s_beacon_active;
static lv_obj_t *s_state, *s_counters, *s_list;
static lv_timer_t *s_hop, *s_ui;

static void rx_cb(void *buf, wifi_promiscuous_pkt_type_t type)
{
    const wifi_promiscuous_pkt_t *p = buf;
    if (p->rx_ctrl.sig_len < 24) {
        return;
    }
    const uint8_t fc = p->payload[0];
    if (fc == FC_DEAUTH || fc == FC_DISASSOC) {
        memcpy((void *)s_last_dst, p->payload + 4, 6);
        memcpy((void *)s_last_src, p->payload + 10, 6);
        s_last_ch = p->rx_ctrl.channel;
        s_deauth++;
    } else if (fc == FC_BEACON) {
        const uint8_t *bssid = p->payload + 16;
        for (int i = 0; i < s_bssid_cnt; i++) {
            if (memcmp(s_bssids[i], bssid, 6) == 0) {
                return;
            }
        }
        if (s_bssid_cnt < MAX_BSSIDS) {
            memcpy(s_bssids[s_bssid_cnt++], bssid, 6);
        }
        s_new_aps++;
    }
}

static void add_incident(inc_type_t type, uint32_t count)
{
    const time_t now = time(NULL);
    struct tm t;
    localtime_r(&now, &t);
    char mac[18], vendor[24], line[96], title[48];
    uint8_t src[6];
    memcpy(src, (const void *)s_last_src, 6);
    sniff_fmt_mac(src, mac);
    oui_lookup(src, vendor, sizeof(vendor));
    if (type == INC_DEAUTH) {
        snprintf(line, sizeof(line), TR("%02d:%02d DEAUTH CH%u  %lu/%ds\nod %s %s", "%02d:%02d DEAUTH CH%u  %lu/%ds\nfrom %s %s"), t.tm_hour, t.tm_min, s_last_ch,
                 (unsigned long)count, WINDOW_S, mac, vendor);
        snprintf(title, sizeof(title), "Deauth na kanale %u", s_last_ch);
    } else {
        snprintf(line, sizeof(line), TR("%02d:%02d BEACON SPAM  %lu nowych AP/%ds", "%02d:%02d BEACON SPAM  %lu new APs/%ds"), t.tm_hour, t.tm_min,
                 (unsigned long)count, WINDOW_S);
        snprintf(title, sizeof(title), "Beacon spam: %lu nowych sieci", (unsigned long)count);
    }
    if (lv_obj_get_child_count(s_list) >= MAX_INCIDENTS) {
        lv_obj_delete(lv_obj_get_child(s_list, -1));
    }
    lv_obj_t *l = ui_theme_label(s_list, &font_hud_18, ui_pal.main, line);
    lv_obj_move_to_index(l, 0);                         /* newest on top */
    notif_add(NOTIF_TYPE_OTHER, TR("ATAKI", "ATTACKS"), title, line);  /* banner + wake */
}

static void ui_cb(lv_timer_t *t)
{
    const uint32_t d = s_deauth, n = s_new_aps;
    s_hist_deauth[s_sec % WINDOW_S] = d - s_prev_deauth;
    s_hist_new[s_sec % WINDOW_S] = n - s_prev_new;
    s_prev_deauth = d;
    s_prev_new = n;
    s_sec++;
    uint32_t dw = 0, nw = 0;
    for (int i = 0; i < WINDOW_S; i++) {
        dw += s_hist_deauth[i];
        nw += s_hist_new[i];
    }

    if (!s_deauth_active && dw >= DEAUTH_ALARM) {
        s_deauth_active = true;
        add_incident(INC_DEAUTH, dw);
    } else if (s_deauth_active && dw <= DEAUTH_CALM) {
        s_deauth_active = false;
    }
    const bool learning = s_sec < LEARN_S;
    if (!learning && !s_beacon_active && nw >= NEW_AP_ALARM) {
        s_beacon_active = true;
        add_incident(INC_BEACON, nw);
    } else if (s_beacon_active && nw < NEW_AP_ALARM / 4) {
        s_beacon_active = false;
    }

    const bool alarm = s_deauth_active || s_beacon_active;
    lv_label_set_text(s_state, alarm ? (s_deauth_active ? TR(LV_SYMBOL_WARNING " DEAUTH!", LV_SYMBOL_WARNING " DEAUTH!") : TR(LV_SYMBOL_WARNING " BEACON SPAM!", LV_SYMBOL_WARNING " BEACON SPAM!"))
                      : learning ? TR("UCZĘ SIĘ OKOLICY...", "LEARNING THE AREA...") : TR(LV_SYMBOL_OK " SPOKÓJ", LV_SYMBOL_OK " ALL QUIET"));
    lv_obj_set_style_text_color(s_state, alarm ? ui_pal.main : ui_pal.secondary, 0);
    lv_obj_set_style_opa(s_state, alarm && (s_sec % 2) ? LV_OPA_50 : LV_OPA_COVER, 0);
    lv_label_set_text_fmt(s_counters, TR("DEAUTH %lu/%ds   NOWE AP %lu/%ds", "DEAUTH %lu/%ds   NEW AP %lu/%ds"), (unsigned long)dw, WINDOW_S,
                          (unsigned long)(learning ? 0 : nw), WINDOW_S);
    char status[48];
    snprintf(status, sizeof(status), TR("CH %u  ::  ZNANE SIECI %d  ::  RAZEM DEAUTH %lu", "CH %u  ::  KNOWN NETWORKS %d  ::  TOTAL DEAUTH %lu"), sniff_hop_channel(),
             s_bssid_cnt, (unsigned long)d);
    tool_view_set_status(status);
}

static void on_close(void)
{
    wifi_link_promisc_stop();
    lv_timer_delete(s_hop);
    lv_timer_delete(s_ui);
    s_hop = s_ui = NULL;
}

void attacks_open(void)
{
    s_deauth = s_new_aps = s_prev_deauth = s_prev_new = 0;
    s_bssid_cnt = 0;
    s_sec = 0;
    s_deauth_active = s_beacon_active = false;
    memset(s_hist_deauth, 0, sizeof(s_hist_deauth));
    memset(s_hist_new, 0, sizeof(s_hist_new));

    lv_obj_t *c = tool_view_open_custom(TR("ATAKI", "ATTACKS"), on_close);
    s_state = ui_theme_label(c, &font_hud_32, ui_pal.secondary, "");
    lv_obj_align(s_state, LV_ALIGN_TOP_MID, 0, 6);
    s_counters = ui_theme_label(c, &font_hud_18, ui_pal.secondary, "");
    lv_obj_align(s_counters, LV_ALIGN_TOP_MID, 0, 52);
    s_list = lv_obj_create(c);
    lv_obj_remove_style_all(s_list);
    lv_obj_set_size(s_list, 320, 190);
    lv_obj_align(s_list, LV_ALIGN_TOP_MID, 0, 86);
    lv_obj_set_flex_flow(s_list, LV_FLEX_FLOW_COLUMN);
    lv_obj_set_style_pad_row(s_list, 8, 0);
    lv_obj_set_scroll_dir(s_list, LV_DIR_VER);
    lv_obj_set_scrollbar_mode(s_list, LV_SCROLLBAR_MODE_OFF);
    lv_obj_set_gesture_bubble(s_list, true);

    tool_view_set_status("START...");
    if (wifi_link_promisc_start(WIFI_PROMIS_FILTER_MASK_MGMT, 1, rx_cb) != ESP_OK) {
        tool_view_toast(TR("WIFI ZAJĘTE", "WIFI BUSY"), TOOL_TOAST_ERR);
    }
    s_hop = sniff_hop_start(DWELL_MS);
    s_ui = lv_timer_create(ui_cb, 1000, NULL);
}
