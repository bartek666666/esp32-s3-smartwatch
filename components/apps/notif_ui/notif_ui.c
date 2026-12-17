/*
 * Pull-down panel content: HUD cards, newest first. Tap a card = expand/collapse its text,
 * opening the panel marks everything as read. The store may change from any task (BLE in stage 4),
 * so refreshes are marshalled to the LVGL task with lv_async_call.
 */
#include <time.h>
#include "notif_ui.h"
#include "notifications.h"
#include "ble_link.h"
#include "launcher.h"
#include "ui_theme.h"
#include "esp_lvgl_port.h"

#define CARD_W          330
#define TEXT_LINES      2
#define EPOCH_2024      1704067200      /* timestamps before this = clock was not set */
#define BANNER_W        300
#define BANNER_H        66
#define BANNER_Y        52
#define BANNER_MS       4000
#define BANNER_ANIM_MS  220

static lv_obj_t *s_content;
static bool s_refresh_pending;
static bool s_banner_pending;
static lv_obj_t *s_banner;
static lv_timer_t *s_banner_timer;

static void card_click_cb(lv_event_t *e)
{
    lv_obj_t *text = lv_event_get_user_data(e);
    const bool collapsed = lv_label_get_long_mode(text) == LV_LABEL_LONG_MODE_DOTS;
    const int32_t line_h = lv_font_get_line_height(&font_hud_18);
    lv_label_set_long_mode(text, collapsed ? LV_LABEL_LONG_MODE_WRAP : LV_LABEL_LONG_MODE_DOTS);
    lv_obj_set_height(text, collapsed ? LV_SIZE_CONTENT : line_h * TEXT_LINES);
}

static void clear_cb(lv_event_t *e)
{
    notif_clear();
}

static void card(lv_obj_t *parent, const notif_t *n)
{
    lv_obj_t *c = lv_obj_create(parent);
    lv_obj_remove_style_all(c);
    lv_obj_set_size(c, CARD_W, LV_SIZE_CONTENT);
    lv_obj_set_style_pad_all(c, 8, 0);
    lv_obj_set_style_pad_row(c, 2, 0);
    lv_obj_set_style_bg_color(c, ui_pal.ink, 0);
    lv_obj_set_style_bg_opa(c, 160, 0);
    lv_obj_set_style_border_color(c, ui_pal.main, 0);
    lv_obj_set_style_border_width(c, 1, 0);
    lv_obj_set_style_border_side(c, n->read ? LV_BORDER_SIDE_LEFT : LV_BORDER_SIDE_FULL, 0);
    lv_obj_set_flex_flow(c, LV_FLEX_FLOW_COLUMN);
    lv_obj_set_scrollable(c, false);

    char when[8] = "--:--";
    if (n->timestamp > EPOCH_2024) {
        struct tm t;
        localtime_r(&n->timestamp, &t);
        strftime(when, sizeof(when), "%H:%M", &t);
    }
    lv_obj_t *head = ui_theme_label(c, &font_hud_18, ui_pal.main, "");
    lv_label_set_text_fmt(head, "%s // %s", n->app, when);

    lv_obj_t *title = ui_theme_label(c, &font_hud_24, ui_pal.secondary, n->title);
    lv_obj_set_width(title, LV_PCT(100));
    lv_label_set_long_mode(title, LV_LABEL_LONG_MODE_DOTS);

    if (n->text[0]) {
        lv_obj_t *text = ui_theme_label(c, &font_hud_18, lv_color_white(), n->text);
        lv_obj_set_width(text, LV_PCT(100));
        lv_label_set_long_mode(text, LV_LABEL_LONG_MODE_DOTS);
        lv_obj_set_height(text, lv_font_get_line_height(&font_hud_18) * TEXT_LINES);
        lv_obj_add_event_cb(c, card_click_cb, LV_EVENT_SHORT_CLICKED, text);
    }
}

static void build(lv_obj_t *content)
{
    s_content = content;
    lv_obj_clean(content);
    lv_obj_set_flex_flow(content, LV_FLEX_FLOW_COLUMN);
    lv_obj_set_flex_align(content, LV_FLEX_ALIGN_START, LV_FLEX_ALIGN_CENTER, LV_FLEX_ALIGN_CENTER);
    lv_obj_set_style_pad_row(content, 8, 0);
    lv_obj_set_style_pad_bottom(content, 24, 0);

    notif_t n;
    int i = 0;
    for (; notif_get(i, &n); i++) {
        card(content, &n);
    }
    if (i == 0) {
        lv_obj_t *empty = ui_theme_label(content, &font_hud_18, ui_pal.secondary, "BRAK POWIADOMIEŃ");
        lv_obj_set_style_pad_top(empty, 110, 0);
        return;
    }

    lv_obj_t *btn = lv_obj_create(content);
    lv_obj_remove_style_all(btn);
    lv_obj_set_size(btn, 160, 40);
    lv_obj_set_style_border_color(btn, ui_pal.main, 0);
    lv_obj_set_style_border_width(btn, 2, 0);
    lv_obj_set_style_bg_color(btn, ui_pal.main, LV_STATE_PRESSED);
    lv_obj_set_style_bg_opa(btn, LV_OPA_COVER, LV_STATE_PRESSED);
    lv_obj_set_scrollable(btn, false);
    lv_obj_add_event_cb(btn, clear_cb, LV_EVENT_SHORT_CLICKED, NULL);
    lv_obj_t *l = ui_theme_label(btn, &font_hud_24, ui_pal.main, "WYCZYŚĆ");
    lv_obj_center(l);
}

static void refresh_async(void *arg)
{
    s_refresh_pending = false;
    if (s_content) {
        const int32_t y = lv_obj_get_scroll_y(s_content);
        build(s_content);
        lv_obj_scroll_to_y(s_content, y, LV_ANIM_OFF);
    }
}

/* ---- banner: newest notification slides in at the top for 4 s; tap opens the panel ---- */

static void banner_hide(void)
{
    if (s_banner) {
        lv_timer_delete(s_banner_timer);
        s_banner_timer = NULL;
        lv_obj_delete(s_banner);
        s_banner = NULL;
    }
}

static void banner_timer_cb(lv_timer_t *t)
{
    banner_hide();
}

static void banner_event_cb(lv_event_t *e)
{
    const bool tap = lv_event_get_code(e) == LV_EVENT_SHORT_CLICKED;
    banner_hide();
    if (tap) {
        launcher_open_panel();
    }
}

static void banner_anim_y(void *obj, int32_t v)
{
    lv_obj_set_y(obj, v);
}

static void banner_async(void *arg)
{
    s_banner_pending = false;
    notif_t n;
    if (launcher_panel_is_open() || !notif_get(0, &n)) {
        return;
    }
    banner_hide();

    s_banner = lv_obj_create(lv_layer_top());
    lv_obj_remove_style_all(s_banner);
    lv_obj_set_size(s_banner, BANNER_W, BANNER_H);
    lv_obj_set_style_pad_hor(s_banner, 14, 0);
    lv_obj_set_style_pad_ver(s_banner, 6, 0);
    lv_obj_set_style_bg_color(s_banner, ui_pal.bg_bottom, 0);
    lv_obj_set_style_bg_opa(s_banner, 240, 0);
    lv_obj_set_style_border_color(s_banner, ui_pal.main, 0);
    lv_obj_set_style_border_width(s_banner, 2, 0);
    lv_obj_set_scrollable(s_banner, false);
    lv_obj_set_gesture_bubble(s_banner, false);     /* swipe on the banner must not move the carousel */
    lv_obj_add_event_cb(s_banner, banner_event_cb, LV_EVENT_SHORT_CLICKED, NULL);
    lv_obj_add_event_cb(s_banner, banner_event_cb, LV_EVENT_GESTURE, NULL);

    lv_obj_t *head = ui_theme_label(s_banner, &font_hud_18, ui_pal.main, "");
    lv_label_set_text_fmt(head, LV_SYMBOL_ENVELOPE "  %s", n.app);
    lv_obj_align(head, LV_ALIGN_TOP_LEFT, 0, 0);
    lv_obj_t *title = ui_theme_label(s_banner, &font_hud_24, ui_pal.secondary, n.title);
    lv_obj_set_width(title, LV_PCT(100));
    lv_label_set_long_mode(title, LV_LABEL_LONG_MODE_DOTS);
    lv_obj_align(title, LV_ALIGN_BOTTOM_LEFT, 0, 0);

    lv_obj_set_pos(s_banner, (UI_SCREEN_SIZE - BANNER_W) / 2, -BANNER_H);
    lv_anim_t a;
    lv_anim_init(&a);
    lv_anim_set_var(&a, s_banner);
    lv_anim_set_exec_cb(&a, banner_anim_y);
    lv_anim_set_values(&a, -BANNER_H, BANNER_Y);
    lv_anim_set_duration(&a, BANNER_ANIM_MS);
    lv_anim_set_path_cb(&a, lv_anim_path_ease_out);
    lv_anim_start(&a);

    s_banner_timer = lv_timer_create(banner_timer_cb, BANNER_MS, NULL);
    lv_timer_set_repeat_count(s_banner_timer, 1);
    lv_timer_set_auto_delete(s_banner_timer, false);
}

/* ---- unread badge for watch faces ---- */

lv_obj_t *notif_ui_badge_create(lv_obj_t *parent)
{
    lv_obj_t *b = ui_theme_label(parent, &font_hud_24, ui_pal.main, "");
    lv_obj_set_hidden(b, true);
    return b;
}

void notif_ui_badge_update(lv_obj_t *badge)
{
    const int unread = notif_unread();
    const bool bt = ble_link_is_connected();
    lv_obj_set_hidden(badge, unread == 0 && !bt);
    if (unread) {
        lv_label_set_text_fmt(badge, "%s" LV_SYMBOL_ENVELOPE " %d", bt ? LV_SYMBOL_BLUETOOTH "  " : "", unread);
    } else if (bt) {
        lv_label_set_text(badge, LV_SYMBOL_BLUETOOTH);
    }
}

static void on_store(notif_event_t ev, uint32_t id)
{
    lvgl_port_lock(0);                  /* recursive: fine when already in the LVGL task */
    if (!s_refresh_pending) {
        s_refresh_pending = true;
        lv_async_call(refresh_async, NULL);
    }
    if (ev == NOTIF_EV_ADDED) {
        if (launcher_panel_is_open()) {
            notif_mark_all_read();      /* arrived while the user is looking at the list */
        } else if (!s_banner_pending) {
            s_banner_pending = true;
            lv_async_call(banner_async, NULL);
        }
    }
    lvgl_port_unlock();
}

static void on_panel(bool open)
{
    if (open) {
        banner_hide();
        notif_mark_all_read();
    } else if (s_content) {
        lv_obj_scroll_to_y(s_content, 0, LV_ANIM_OFF);
    }
}

void notif_ui_init(void)
{
    launcher_set_panel_builder(build, on_panel);
    notif_subscribe(on_store);
}
