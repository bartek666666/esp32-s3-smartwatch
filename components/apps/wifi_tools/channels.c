#include <stdio.h>
#include <string.h>
#include "wifi_tools.h"
#include "sniff.h"
#include "wifi_link.h"
#include "tool_view.h"
#include "ui_theme.h"
#include "esp_wifi.h"

#define DWELL_MS        250
#define UI_MS           500
#define MAX_BSSIDS      96
#define BAR_W           20
#define BAR_H           150
#define RATE_MAX        400     /* frames/s = full bar */

static volatile uint32_t s_frames[SNIFF_CHANNELS + 1];     /* written by the WiFi task */
static uint32_t s_rate[SNIFF_CHANNELS + 1];                /* smoothed frames/s */
static uint32_t s_seen_frames[SNIFF_CHANNELS + 1];
static struct {
    uint8_t bssid[6];
    uint8_t channel;
} s_aps[MAX_BSSIDS];
static volatile int s_ap_cnt;
static lv_obj_t *s_bar[SNIFF_CHANNELS + 1], *s_cnt[SNIFF_CHANNELS + 1];
static lv_timer_t *s_hop, *s_ui;
static uint8_t s_last_ch;

/* WiFi task: count every frame on the current channel; remember access points from beacons */
static void rx_cb(void *buf, wifi_promiscuous_pkt_type_t type)
{
    const wifi_promiscuous_pkt_t *p = buf;
    const uint8_t ch = p->rx_ctrl.channel;
    if (ch < 1 || ch > SNIFF_CHANNELS) {
        return;
    }
    s_frames[ch]++;
    if (type != WIFI_PKT_MGMT || p->payload[0] != FC_BEACON || p->rx_ctrl.sig_len < 24) {
        return;
    }
    const uint8_t *bssid = p->payload + 16;
    for (int i = 0; i < s_ap_cnt; i++) {
        if (memcmp(s_aps[i].bssid, bssid, 6) == 0) {
            return;
        }
    }
    if (s_ap_cnt < MAX_BSSIDS) {
        memcpy(s_aps[s_ap_cnt].bssid, bssid, 6);
        s_aps[s_ap_cnt].channel = ch;
        s_ap_cnt++;
    }
}

static void ui_cb(lv_timer_t *t)
{
    /* a channel's rate is updated once its dwell is over (the hopper has moved on) */
    const uint8_t now = sniff_hop_channel();
    if (now != s_last_ch && s_last_ch) {
        const uint32_t f = s_frames[s_last_ch] - s_seen_frames[s_last_ch];
        s_seen_frames[s_last_ch] = s_frames[s_last_ch];
        const uint32_t per_s = f * 1000 / DWELL_MS;
        s_rate[s_last_ch] = s_rate[s_last_ch] ? (s_rate[s_last_ch] * 2 + per_s) / 3 : per_s;
    }
    s_last_ch = now;

    int aps[SNIFF_CHANNELS + 1] = {0};
    for (int i = 0; i < s_ap_cnt; i++) {
        aps[s_aps[i].channel]++;
    }
    for (int ch = 1; ch <= SNIFF_CHANNELS; ch++) {
        lv_bar_set_value(s_bar[ch], s_rate[ch] > RATE_MAX ? RATE_MAX : (int32_t)s_rate[ch], LV_ANIM_ON);
        lv_label_set_text_fmt(s_cnt[ch], "%d", aps[ch]);
    }

    /* least busy non-overlapping channel: traffic + APs on ch-2..ch+2 */
    static const uint8_t CAND[] = {1, 6, 11};
    uint32_t best_score = UINT32_MAX;
    uint8_t best = 1;
    for (size_t i = 0; i < sizeof(CAND); i++) {
        uint32_t score = 0;
        for (int ch = CAND[i] - 2; ch <= CAND[i] + 2; ch++) {
            if (ch >= 1 && ch <= SNIFF_CHANNELS) {
                score += s_rate[ch] + aps[ch] * 50;
            }
        }
        if (score < best_score) {
            best_score = score;
            best = CAND[i];
        }
    }
    char status[48];
    snprintf(status, sizeof(status), TR("CH %u  ::  SIECI %d  ::  NAJLUŹNIEJSZY %u", "CH %u  ::  NETWORKS %d  ::  QUIETEST %u"), now, s_ap_cnt, best);
    tool_view_set_status(status);
}

static void on_close(void)
{
    wifi_link_promisc_stop();
    lv_timer_delete(s_hop);
    lv_timer_delete(s_ui);
    s_hop = s_ui = NULL;
}

void channels_open(void)
{
    memset((void *)s_frames, 0, sizeof(s_frames));
    memset(s_rate, 0, sizeof(s_rate));
    memset(s_seen_frames, 0, sizeof(s_seen_frames));
    s_ap_cnt = 0;
    s_last_ch = 0;

    lv_obj_t *c = tool_view_open_custom(TR("KANAŁY", "CHANNELS"), on_close);
    const int32_t step = (360 - BAR_W) / (SNIFF_CHANNELS - 1);
    for (int ch = 1; ch <= SNIFF_CHANNELS; ch++) {
        const bool main_ch = ch == 1 || ch == 6 || ch == 11;
        const int32_t x = (ch - 1) * step;
        lv_obj_t *bar = lv_bar_create(c);
        lv_obj_remove_style_all(bar);
        lv_obj_set_size(bar, BAR_W, BAR_H);
        lv_bar_set_range(bar, 0, RATE_MAX);
        lv_obj_set_style_bg_color(bar, ui_pal.secondary, LV_PART_MAIN);
        lv_obj_set_style_bg_opa(bar, 30, LV_PART_MAIN);
        lv_obj_set_style_bg_color(bar, main_ch ? ui_pal.main : ui_pal.secondary, LV_PART_INDICATOR);
        lv_obj_set_style_bg_opa(bar, LV_OPA_COVER, LV_PART_INDICATOR);
        lv_obj_set_pos(bar, x, 60);
        s_bar[ch] = bar;

        s_cnt[ch] = ui_theme_label(c, &font_hud_18, ui_pal.secondary, "0");
        lv_obj_align_to(s_cnt[ch], bar, LV_ALIGN_OUT_TOP_MID, 0, -4);
        lv_obj_t *n = ui_theme_label(c, &font_hud_18, main_ch ? ui_pal.main : ui_pal.secondary, "");
        lv_label_set_text_fmt(n, "%d", ch);
        lv_obj_align_to(n, bar, LV_ALIGN_OUT_BOTTOM_MID, 0, 4);
    }
    lv_obj_t *legend = ui_theme_label(c, &font_hud_18, ui_pal.secondary, TR("liczba sieci / ramki na sekundę", "networks / frames per second"));
    lv_obj_set_style_text_opa(legend, 150, 0);
    lv_obj_align(legend, LV_ALIGN_TOP_MID, 0, 8);

    tool_view_set_status("START...");
    if (wifi_link_promisc_start(WIFI_PROMIS_FILTER_MASK_ALL, 1, rx_cb) != ESP_OK) {
        tool_view_toast(TR("WIFI ZAJĘTE", "WIFI BUSY"), TOOL_TOAST_ERR);
    }
    s_hop = sniff_hop_start(DWELL_MS);
    s_ui = lv_timer_create(ui_cb, UI_MS / 4, NULL);    /* fast enough to catch every dwell end */
}
