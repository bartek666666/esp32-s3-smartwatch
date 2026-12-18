#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include "ble_scan.h"
#include "ble_link.h"
#include "tool_view.h"
#include "sd_store.h"
#include "ui_theme.h"
#include "esp_heap_caps.h"
#include "freertos/FreeRTOS.h"
#include "freertos/task.h"

#define MAX_DEV         40
#define SHOWN_MAX       25
#define EXPIRE_MS       30000
#define REFRESH_MS      1000
#define ROW_W           340
#define RSSI_MIN        (-100)
#define RSSI_MAX        (-40)

typedef struct {
    uint8_t addr[6];
    int8_t rssi;
    char name[32];
    int32_t company;
    TickType_t seen;
} dev_t;

static dev_t *s_devs;                   /* PSRAM; written in the NimBLE host task */
static int s_dev_cnt;
static portMUX_TYPE s_lock = portMUX_INITIALIZER_UNLOCKED;
static lv_obj_t *s_list;
static lv_timer_t *s_timer;

static const char *company_name(int32_t id)
{
    static const struct {
        uint16_t id;
        const char *name;
    } known[] = {
        {0x004C, "APPLE"}, {0x0006, "MICROSOFT"}, {0x0075, "SAMSUNG"}, {0x00E0, "GOOGLE"},
        {0x038F, "XIAOMI"}, {0x027D, "HUAWEI"}, {0x0087, "GARMIN"}, {0x0059, "NORDIC"},
        {0x02E5, "ESPRESSIF"}, {0x012D, "SONY"}, {0x009E, "BOSE"}, {0x0157, "HUAMI"},
    };
    static char buf[12];
    if (id < 0) {
        return "";
    }
    for (size_t i = 0; i < sizeof(known) / sizeof(known[0]); i++) {
        if (known[i].id == id) {
            return known[i].name;
        }
    }
    snprintf(buf, sizeof(buf), "0x%04X", (unsigned)(id & 0xFFFF));
    return buf;
}

/* NimBLE host task: merge the report into the table (scan responses add the name) */
static void on_adv(const ble_link_adv_t *a)
{
    const TickType_t now = xTaskGetTickCount();
    portENTER_CRITICAL(&s_lock);
    int i = 0;
    while (i < s_dev_cnt && memcmp(s_devs[i].addr, a->addr, 6) != 0) {
        i++;
    }
    if (i == s_dev_cnt) {
        if (s_dev_cnt == MAX_DEV) {
            int oldest = 0;                     /* table full: replace the longest silent one */
            for (int j = 1; j < s_dev_cnt; j++) {
                if (s_devs[j].seen < s_devs[oldest].seen) {
                    oldest = j;
                }
            }
            i = oldest;
        } else {
            s_dev_cnt++;
        }
        memset(&s_devs[i], 0, sizeof(s_devs[i]));
        memcpy(s_devs[i].addr, a->addr, 6);
        s_devs[i].company = -1;
    }
    dev_t *d = &s_devs[i];
    if (!a->scan_rsp) {
        d->rssi = a->rssi;
    }
    if (a->name[0]) {
        strcpy(d->name, a->name);
    }
    if (a->company >= 0) {
        d->company = a->company;
    }
    d->seen = now;
    portEXIT_CRITICAL(&s_lock);
}

static int by_rssi(const void *a, const void *b)
{
    return ((const dev_t *)b)->rssi - ((const dev_t *)a)->rssi;
}

static void add_row(const dev_t *d)
{
    lv_obj_t *row = lv_obj_create(s_list);
    lv_obj_remove_style_all(row);
    lv_obj_set_size(row, ROW_W, 46);
    lv_obj_set_clickable(row, false);
    lv_obj_set_scrollable(row, false);

    char mac[18];
    snprintf(mac, sizeof(mac), "%02X:%02X:%02X:%02X:%02X:%02X", d->addr[5], d->addr[4], d->addr[3], d->addr[2],
             d->addr[1], d->addr[0]);
    const bool named = d->name[0] != '\0';
    lv_obj_t *name = ui_theme_label(row, &font_hud_18, named ? ui_pal.secondary : ui_pal.main, named ? d->name : mac);
    lv_label_set_long_mode(name, LV_LABEL_LONG_MODE_DOTS);
    lv_obj_set_width(name, ROW_W - 80);
    lv_obj_align(name, LV_ALIGN_TOP_LEFT, 0, 0);

    lv_obj_t *rssi = ui_theme_label(row, &font_hud_18, ui_pal.secondary, "");
    lv_label_set_text_fmt(rssi, "%d dBm", d->rssi);
    lv_obj_align(rssi, LV_ALIGN_TOP_RIGHT, 0, 0);

    lv_obj_t *bar = lv_bar_create(row);
    lv_obj_remove_style_all(bar);
    lv_obj_set_size(bar, 120, 6);
    lv_bar_set_range(bar, RSSI_MIN, RSSI_MAX);
    lv_bar_set_value(bar, d->rssi < RSSI_MIN ? RSSI_MIN : d->rssi, LV_ANIM_OFF);
    lv_obj_set_style_bg_color(bar, ui_pal.secondary, LV_PART_MAIN);
    lv_obj_set_style_bg_opa(bar, 40, LV_PART_MAIN);
    lv_obj_set_style_bg_color(bar, ui_pal.secondary, LV_PART_INDICATOR);
    lv_obj_set_style_bg_opa(bar, LV_OPA_COVER, LV_PART_INDICATOR);
    lv_obj_align(bar, LV_ALIGN_BOTTOM_LEFT, 0, -6);

    /* second line: manufacturer, or the MAC tail when the name took the first line */
    lv_obj_t *info = ui_theme_label(row, &font_hud_18, ui_pal.secondary, "");
    const char *maker = company_name(d->company);
    lv_label_set_text_fmt(info, "%s%s%s", maker, *maker && named ? "  " : "", named ? mac + 9 : "");
    lv_obj_set_style_text_opa(info, 170, 0);
    lv_obj_align(info, LV_ALIGN_BOTTOM_RIGHT, 0, 0);
}

static void refresh_cb(lv_timer_t *t)
{
    static dev_t snap[MAX_DEV];
    const TickType_t now = xTaskGetTickCount();
    int n = 0;
    portENTER_CRITICAL(&s_lock);
    for (int i = 0; i < s_dev_cnt;) {
        if (now - s_devs[i].seen > pdMS_TO_TICKS(EXPIRE_MS)) {
            s_devs[i] = s_devs[--s_dev_cnt];    /* expired: drop */
        } else {
            snap[n++] = s_devs[i++];
        }
    }
    portEXIT_CRITICAL(&s_lock);
    qsort(snap, n, sizeof(snap[0]), by_rssi);

    const int32_t y = lv_obj_get_scroll_y(s_list);
    lv_obj_clean(s_list);
    for (int i = 0; i < n && i < SHOWN_MAX; i++) {
        add_row(&snap[i]);
    }
    lv_obj_update_layout(s_list);
    lv_obj_scroll_to_y(s_list, y, LV_ANIM_OFF);

    char status[48];
    snprintf(status, sizeof(status), "URZĄDZENIA: %d", n);
    tool_view_set_status(status);
}

/* ZAPIS: devices currently in the table -> /sd/logi/ble_*.csv */
static void act_save(void)
{
    char path[48];
    FILE *f = sd_store_csv_open("ble", "adres,nazwa,producent,rssi", path);
    if (!f) {
        tool_view_toast("BRAK KARTY SD", TOOL_TOAST_ERR);
        return;
    }
    static dev_t snap[MAX_DEV];
    portENTER_CRITICAL(&s_lock);
    const int n = s_dev_cnt;
    memcpy(snap, s_devs, n * sizeof(dev_t));
    portEXIT_CRITICAL(&s_lock);
    for (int i = 0; i < n; i++) {
        const dev_t *d = &snap[i];
        fprintf(f, "%02X:%02X:%02X:%02X:%02X:%02X,\"%s\",%s,%d\n", d->addr[5], d->addr[4], d->addr[3], d->addr[2],
                d->addr[1], d->addr[0], d->name, company_name(d->company), d->rssi);
    }
    fclose(f);
    char msg[80];
    snprintf(msg, sizeof(msg), "ZAPISANO %d\n%s", n, path);
    tool_view_toast(msg, TOOL_TOAST_OK);
}

static void on_close(void)
{
    ble_link_scan_stop();
    lv_timer_delete(s_timer);
    s_timer = NULL;
    s_list = NULL;
}

void ble_scan_open(void)
{
    if (!s_devs) {
        s_devs = heap_caps_calloc(MAX_DEV, sizeof(dev_t), MALLOC_CAP_SPIRAM);
    }
    s_dev_cnt = 0;
    s_list = tool_view_open("BLE SKAN", on_close);
    tool_view_add_action("ZAPIS", act_save);
    if (ble_link_scan_start(on_adv) != ESP_OK) {
        tool_view_toast("SKAN NIEDOSTĘPNY", TOOL_TOAST_ERR);
        return;
    }
    tool_view_set_status("SKANOWANIE...");
    s_timer = lv_timer_create(refresh_cb, REFRESH_MS, NULL);
}
