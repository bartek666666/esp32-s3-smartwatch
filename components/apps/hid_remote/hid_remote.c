#include <stdio.h>
#include "hid_remote.h"
#include "ble_link.h"
#include "board_battery.h"
#include "tool_view.h"
#include "ui_theme.h"

#define UI_MS       500
#define BAT_EVERY   120                 /* UI ticks between battery updates (1 min) */

typedef struct {
    const char *label;
    bool consumer;                      /* usage page 0x0C, else a keyboard key */
    uint16_t code;
} key_t;

typedef struct {
    const char *name;
    const char *name_en;
    int cols[2];                        /* buttons per row */
    key_t keys[6];
} mode_t;

static const mode_t MODES[] = {
    {"MEDIA", "MEDIA", {3, 3}, {
        {LV_SYMBOL_PREV, true, 0xB6}, {LV_SYMBOL_PLAY LV_SYMBOL_PAUSE, true, 0xCD}, {LV_SYMBOL_NEXT, true, 0xB5},
        {"VOL-", true, 0xEA}, {LV_SYMBOL_MUTE, true, 0xE2}, {"VOL+", true, 0xE9},
    }},
    {"SLAJDY", "SLIDES", {2, 2}, {
        {LV_SYMBOL_LEFT, false, 0x50}, {LV_SYMBOL_RIGHT, false, 0x4F},
        {"F5", false, 0x3E}, {"ESC", false, 0x29},
    }},
};
#define MODE_CNT (sizeof(MODES) / sizeof(MODES[0]))

static int s_mode;
static lv_obj_t *s_content, *s_grid;
static lv_timer_t *s_timer;
static lv_obj_t *s_unpair_btn;
static bool s_confirm;
static int s_ticks;
static ble_hid_state_t s_shown_state = (ble_hid_state_t)-1;

static void update_battery(void)
{
    ble_link_hid_set_battery(board_battery_percent(board_battery_mv()));
}

static void key_cb(lv_event_t *e)
{
    const key_t *k = lv_event_get_user_data(e);
    const esp_err_t err = k->consumer ? ble_link_hid_consumer(k->code) : ble_link_hid_key(0, (uint8_t)k->code);
    if (err != ESP_OK) {
        tool_view_toast(TR("BRAK POŁĄCZENIA Z HOSTEM", "NO HOST CONNECTED"), TOOL_TOAST_ERR);
    }
}

static void build_grid(void)
{
    if (s_grid) {
        lv_obj_delete(s_grid);
    }
    const mode_t *m = &MODES[s_mode];
    s_grid = lv_obj_create(s_content);
    lv_obj_remove_style_all(s_grid);
    lv_obj_set_size(s_grid, 330, 230);
    lv_obj_align(s_grid, LV_ALIGN_CENTER, 0, -10);
    lv_obj_set_flex_flow(s_grid, LV_FLEX_FLOW_ROW_WRAP);
    lv_obj_set_flex_align(s_grid, LV_FLEX_ALIGN_CENTER, LV_FLEX_ALIGN_CENTER, LV_FLEX_ALIGN_CENTER);
    lv_obj_set_style_pad_gap(s_grid, 12, 0);
    lv_obj_set_scrollable(s_grid, false);

    int idx = 0;
    for (int row = 0; row < 2; row++) {
        const int n = m->cols[row];
        const int w = (330 - (n - 1) * 12) / n;
        for (int c = 0; c < n; c++, idx++) {
            const key_t *k = &m->keys[idx];
            lv_obj_t *b = lv_obj_create(s_grid);
            lv_obj_remove_style_all(b);
            lv_obj_set_size(b, w, 100);
            lv_obj_set_style_radius(b, 10, 0);
            lv_obj_set_style_border_width(b, 2, 0);
            lv_obj_set_style_border_color(b, ui_pal.main, 0);
            lv_obj_set_style_bg_color(b, ui_pal.main, LV_STATE_PRESSED);
            lv_obj_set_style_bg_opa(b, 120, LV_STATE_PRESSED);
            lv_obj_set_scrollable(b, false);
            lv_obj_add_event_cb(b, key_cb, LV_EVENT_CLICKED, (void *)k);
            lv_obj_t *l = ui_theme_label(b, &font_hud_32, ui_pal.main, k->label);
            lv_obj_center(l);
        }
    }
}

static void ui_cb(lv_timer_t *t)
{
    if (++s_ticks % BAT_EVERY == 0) {
        update_battery();
    }
    const ble_hid_state_t st = ble_link_hid_state();
    if (st == s_shown_state) {
        return;
    }
    s_shown_state = st;
    char status[64];
    snprintf(status, sizeof(status), "%s  ::  %s", TR(MODES[s_mode].name, MODES[s_mode].name_en),
             st == BLE_HID_READY ? TR("GOTOWY", "READY") : st == BLE_HID_CONNECTED ? TR("PAROWANIE...", "PAIRING...") : TR("CZEKA: \"Zegarek 2012\"", "WAITING: \"Zegarek 2012\""));
    tool_view_set_status(status);
}

static void act_mode(void)
{
    s_mode = (s_mode + 1) % MODE_CNT;
    build_grid();
    s_shown_state = (ble_hid_state_t)-1;
    ui_cb(s_timer);
}

static void act_unpair(void)
{
    if (!s_confirm) {
        s_confirm = true;
        lv_label_set_text(lv_obj_get_child(s_unpair_btn, 0), TR("NA PEWNO?", "SURE?"));
        return;
    }
    s_confirm = false;
    lv_label_set_text(lv_obj_get_child(s_unpair_btn, 0), TR("ODPARUJ", "UNPAIR"));
    ble_link_hid_unpair();
    tool_view_toast(TR("PAROWANIA SKASOWANE", "PAIRINGS CLEARED"), TOOL_TOAST_OK);
}

static void on_close(void)
{
    lv_timer_delete(s_timer);
    s_timer = NULL;
    s_grid = s_content = s_unpair_btn = NULL;
    ble_link_hid_advertise(false);
}

void hid_remote_open(void)
{
    s_content = tool_view_open_custom(TR("PILOT", "REMOTE"), on_close);
    s_grid = NULL;
    s_confirm = false;
    s_ticks = 0;
    s_shown_state = (ble_hid_state_t)-1;
    tool_view_add_action(TR("TRYB", "MODE"), act_mode);
    s_unpair_btn = tool_view_add_action(TR("ODPARUJ", "UNPAIR"), act_unpair);
    build_grid();
    update_battery();
    ble_link_hid_advertise(true);
    s_timer = lv_timer_create(ui_cb, UI_MS, NULL);
    ui_cb(s_timer);
}
